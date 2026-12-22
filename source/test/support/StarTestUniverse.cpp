import star.json;
import star.xx_hash;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.file;
import star.id_map;
import star.casting;
import star.rpc_promise;
import star.strong_typedef;
import star.game_types;
import star.vector;
import star.rect;
import star.a_star;
import star.ordered_set;
import star.audio;
import star.map;
import star.set;
import star.color;
import star.string;
import star.random;
import star.periodic_function;
import star.image;
import star.weighted_pool;
import star.net_compatibility;
import std;
import star.format;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.lua;

import star.test_universe;
import star.universe_client;
import star.universe_server;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.statistics_service;
import star.uuid;
import star.item_descriptor;
import star.drawable;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.liquid_types;
import star.tile_sector_array;
import star.weather_types;
import star.sky_types;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.celestial_types;
import star.chat_types;
import star.warping;
import star.wiring;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;
import star.world_server;
import star.scripted_entity;
import star.stagehand;

import star.player_storage;
import star.statistics;
import star.client_context;
import star.player_factory;

namespace Star {

std::expected<std::shared_ptr<Player>, StarException> create_test_player(Root& root) {
    auto factory = root.content().get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto finalized = (*player)->finalize_creation(); !finalized)
        return std::unexpected(std::move(finalized.error()));
    return player;
}

TestUniverse::TestUniverse(Vec2U clientWindowSize) : clientWindowSize_(clientWindowSize) {}

std::expected<std::unique_ptr<TestUniverse>, StarException>
TestUniverse::create(Root& root, Vec2U clientWindowSize, bool forceLegacy,
                     String const& savedChunks) {
    auto fixture = std::unique_ptr<TestUniverse>(new TestUniverse(clientWindowSize));
    auto storagePath = File::temporary_directory(root.random());
    if (!storagePath)
        return std::unexpected(std::move(storagePath.error()));
    fixture->storagePath_ = std::move(*storagePath);
    auto playerStorage =
        PlayerStorage::create(root, File::relative_to(fixture->storagePath_, "player"));
    if (!playerStorage)
        return std::unexpected(std::move(playerStorage.error()));
    auto statistics =
        Statistics::create(root, File::relative_to(fixture->storagePath_, "statistics"));
    if (!statistics)
        return std::unexpected(std::move(statistics.error()));
    auto universePath = File::relative_to(fixture->storagePath_, "universe");
    if (!savedChunks.empty()) {
        auto created = File::create_directory(universePath);
        if (!created)
            return std::unexpected(std::move(created.error()));
        auto copied = File::copy(savedChunks, File::relative_to(universePath, "universe.chunks"));
        if (!copied)
            return std::unexpected(std::move(copied.error()));
    }
    auto server = UniverseServer::create(root, universePath);
    if (!server)
        return std::unexpected(std::move(server.error()));
    fixture->server_ = std::move(*server);
    auto client =
        UniverseClient::create(root, *playerStorage, *statistics,
                               File::relative_to(fixture->storagePath_, "universeclient"));
    if (!client)
        return std::unexpected(std::move(client.error()));
    fixture->client_ = std::move(*client);
    auto started = fixture->server_->start();
    if (!started)
        return std::unexpected(std::move(started.error()));
    auto player = create_test_player(root);
    if (!player)
        return std::unexpected(std::move(player.error()));
    fixture->mainPlayer_ = std::move(*player);
    // A player only carries a ship species once it has been saved and loaded
    // (Player::diskStore falls back to the identity species, Player's save/load
    // ctor reads it back), which is what the real client always does
    // (StarClientApplication::load_player).  The connect packet sends the ship
    // species and the server builds the ship world from it, so a player that was
    // only created in memory cannot connect: the server fails to create its ship
    // world and drops the connection.
    fixture->mainPlayer_->set_ship_species(fixture->mainPlayer_->species());
    fixture->mainPlayer_->set_admin(true);
    auto mode = fixture->mainPlayer_->set_mode_type(PlayerMode::Survival);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto mainPlayer = fixture->client_->set_main_player(fixture->mainPlayer_);
    if (!mainPlayer)
        return std::unexpected(std::move(mainPlayer.error()));
    // The real client supplies input callbacks bound to its explicit Input owner.
    // This headless fixture has no input device or client Input, so provide
    // callbacks where nothing is ever bound. OpenStarbound's player
    // scripts (e.g. /scripts/asterbound/player/copy_paste.lua) call input.bindDown
    // from update() and would otherwise log a Lua error every frame.
    LuaCallbacks inputCallbacks;
    auto bindState = [](String const&, String const&) -> std::optional<unsigned> { return {}; };
    auto noKey = [](String const&) -> std::optional<unsigned> { return {}; };
    auto noButton = [](String const&) -> std::optional<List<Vec2F>> { return {}; };
    auto bindDown = inputCallbacks.register_callback("bindDown", bindState);
    if (!bindDown)
        return std::unexpected(std::move(bindDown.error()));
    auto bindUp = inputCallbacks.register_callback("bindUp", bindState);
    if (!bindUp)
        return std::unexpected(std::move(bindUp.error()));
    auto bindHeld =
        inputCallbacks.register_callback("bindHeld", [](String const&, String const&) -> bool {
            return false;
        });
    if (!bindHeld)
        return std::unexpected(std::move(bindHeld.error()));
    auto bind = inputCallbacks.register_callback("bind", [](String const&, String const&) -> bool {
        return false;
    });
    if (!bind)
        return std::unexpected(std::move(bind.error()));
    auto keyDown = inputCallbacks.register_callback("keyDown", noKey);
    if (!keyDown)
        return std::unexpected(std::move(keyDown.error()));
    auto keyUp = inputCallbacks.register_callback("keyUp", noKey);
    if (!keyUp)
        return std::unexpected(std::move(keyUp.error()));
    auto keyHeld =
        inputCallbacks.register_callback("keyHeld", [](String const&) -> bool { return false; });
    if (!keyHeld)
        return std::unexpected(std::move(keyHeld.error()));
    auto key = inputCallbacks.register_callback("key", [](String const&) -> bool { return false; });
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto mouseDown = inputCallbacks.register_callback("mouseDown", noButton);
    if (!mouseDown)
        return std::unexpected(std::move(mouseDown.error()));
    auto mouseUp = inputCallbacks.register_callback("mouseUp", noButton);
    if (!mouseUp)
        return std::unexpected(std::move(mouseUp.error()));
    auto mouseHeld =
        inputCallbacks.register_callback("mouseHeld", [](String const&) -> bool { return false; });
    if (!mouseHeld)
        return std::unexpected(std::move(mouseHeld.error()));
    auto mouse =
        inputCallbacks.register_callback("mouse", [](String const&) -> bool { return false; });
    if (!mouse)
        return std::unexpected(std::move(mouse.error()));
    auto mousePosition =
        inputCallbacks.register_callback("mousePosition", []() -> Vec2F { return {}; });
    if (!mousePosition)
        return std::unexpected(std::move(mousePosition.error()));
    auto getTag =
        inputCallbacks.register_callback("getTag", [](String const&) -> unsigned { return 0; });
    if (!getTag)
        return std::unexpected(std::move(getTag.error()));
    auto events = inputCallbacks.register_callback("events", []() -> Json { return JsonArray(); });
    if (!events)
        return std::unexpected(std::move(events.error()));
    auto resetBinds =
        inputCallbacks.register_callback("resetBinds", [](String const&, String const&) {});
    if (!resetBinds)
        return std::unexpected(std::move(resetBinds.error()));
    auto setBinds = inputCallbacks.register_callback("setBinds", [](String const&, String const&,
                                                                    Json const&) {});
    if (!setBinds)
        return std::unexpected(std::move(setBinds.error()));
    auto getDefaultBinds =
        inputCallbacks.register_callback("getDefaultBinds",
                                         [](String const&, String const&) -> Json {
                                             return JsonObject();
                                         });
    if (!getDefaultBinds)
        return std::unexpected(std::move(getDefaultBinds.error()));
    auto getBinds =
        inputCallbacks.register_callback("getBinds", [](String const&, String const&) -> Json {
            return JsonObject();
        });
    if (!getBinds)
        return std::unexpected(std::move(getBinds.error()));
    auto callbacks = fixture->client_->set_lua_callbacks("input", inputCallbacks);
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    auto localClient = fixture->server_->add_local_client();
    if (!localClient)
        return std::unexpected(std::move(localClient.error()));
    auto connected = fixture->client_->connect(std::move(*localClient), true, "", "", forceLegacy);
    if (!connected)
        return std::unexpected(std::move(connected.error()));
    if (*connected)
        return std::unexpected(
            StarException(Star::format("Test universe login rejected: {}", **connected)));
    // LocalPacketSocket forwards the original packet, not its version-filtered wire image.
    auto uuid = fixture->mainPlayer_->uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto id = fixture->server_->client_for_uuid(*uuid);
    auto context = fixture->client_->client_context();
    if (!id || !context)
        return std::unexpected(TestUniverseException("Missing peer after local handshake"));
    if (context->connection_id() != *id)
        return std::unexpected(
            TestUniverseException("Handshake published a different client ID before WorldStart"));
    auto serverVersion = fixture->server_->client_connection_version(*id);
    if (!serverVersion)
        return std::unexpected(std::move(serverVersion.error()));
    auto clientVersion = context->net_compatibility_rules().version();
    auto expectedVersion = forceLegacy ? LEGACY_VERSION : OPEN_PROTOCOL_VERSION;
    if (*serverVersion != expectedVersion || clientVersion != expectedVersion)
        return std::unexpected(
            TestUniverseException::
                format("Local handshake expected {}, got client {} and server {}", expectedVersion,
                       clientVersion, *serverVersion));
    return fixture;
}

TestUniverse::~TestUniverse() {
    auto closed = close();
    if (!closed)
        EmergencyLog::log(LogLevel::Error, closed.error().what());
}

std::expected<void, StarException> TestUniverse::close() {
    std::optional<StarException> error;
    if (client_) {
        auto disconnected = client_->disconnect();
        if (!disconnected)
            error = std::move(disconnected.error());
        client_.reset();
    }
    if (server_) {
        auto stopped = server_->stop();
        if (!stopped && !error)
            error = std::move(stopped.error());
        auto joined = server_->join();
        if (!joined && !error)
            error = std::move(joined.error());
        server_.reset();
    }
    mainPlayer_.reset();
    if (!storagePath_.empty()) {
        auto removed = File::remove_all(storagePath_);
        if (removed)
            storagePath_.clear();
        else if (!error)
            error = std::move(removed.error());
    }
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<void, StarException> TestUniverse::warp_player(WorldId worldId) {
    // The client context only exists once the server has answered the connect
    // handshake, and both the warp call and the caller's expectations read it, so
    // let the client settle first.
    auto connectStart = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    while (!client_->client_context() &&
           std::chrono::time_point_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() + std::chrono::microseconds(500)) -
                   connectStart <
               std::chrono::milliseconds(60000)) {
        auto updated = client_->update(0.016f);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (!client_->client_context())
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    if (!client_->client_context())
        return std::unexpected(
            StarException("Timed out waiting for the test universe login handshake"));
    auto warped = client_->warp_player(WarpToWorld(worldId), true);
    if (!warped)
        return std::unexpected(std::move(warped.error()));
    // Bounded by wall clock: if the world cannot be loaded the player stays
    // teleporting forever, so give up after five minutes and let the caller's
    // expectations report the failure instead of hanging the test.  A ship flight
    // to a celestial world legitimately takes tens of seconds, and a sanitizer
    // build several times that, so the runner's per-case timeout
    // (ASTERBOUND_TEST_TIMEOUT) is the practical limit.
    auto startTime = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    while (mainPlayer_->is_teleporting() ||
           std::holds_alternative<std::monostate>(client_->player_world())) {
        auto updated = client_->update(0.016f);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (!mainPlayer_->is_teleporting() &&
            !std::holds_alternative<std::monostate>(client_->player_world()))
            break;
        if (std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) -
                startTime >
            std::chrono::milliseconds(300000))
            return std::unexpected(
                StarException("Timed out waiting for the test player to finish warping"));
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return {};
}

WorldId TestUniverse::current_player_world() const {
    if (auto clientContext = client_->client_context())
        return clientContext->player_world_id();

    return {};
}

std::expected<void, StarException> TestUniverse::update(unsigned times) {
    for (unsigned i = 0; i < times; ++i) {
        auto updated = client_->update(0.016f);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return {};
}

std::shared_ptr<WorldClient> TestUniverse::world_client() const {
    return client_ ? client_->world_client() : nullptr;
}

std::expected<List<Drawable>, StarException> TestUniverse::current_client_drawables() {
    WorldRenderData renderData;
    auto worldClient = client_->world_client();
    if (!worldClient)
        return std::unexpected(StarException("Test player has no world to render"));
    worldClient->center_client_window_on_player(clientWindowSize_);
    auto rendered = worldClient->render(renderData, 0, std::nullopt, PresentationContext());
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));

    List<Drawable> drawables;
    for (auto& ed : renderData.entityDrawables) {
        for (auto& p : ed.layers)
            drawables.append_range(std::move(p.second));
    }

    return drawables;
}

std::expected<TestUniverse::ReadyWorld, StarException>
TestUniverse::wait_for_world_ready(std::int64_t timeoutMilliseconds) {
    if (!client_ || !server_ || !client_->client_context())
        return std::unexpected(
            TestUniverseException("Cannot wait for a closed or disconnected test universe"));

    struct Observation {
        std::uint64_t firstStep;
        bool present = false;
    };
    std::unordered_map<EntityId, Observation> observedEntities;
    std::unordered_map<std::string, Observation> observedWorldScripts;
    ReadyWorld ready{{}, 0, 0, 0, 0};
    std::optional<RpcPromise<Json>> barrier;
    auto worldId = current_player_world();
    auto connectionId = client_->client_context()->connection_id();
    auto start = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    auto timeout = std::chrono::milliseconds(timeoutMilliseconds);
    bool sampled = false;
    auto assets = mainPlayer_->root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto contexts = (*assets)->json("/worldserver.config:scriptContexts");
    if (!contexts)
        return std::unexpected(std::move(contexts.error()));
    auto configuredContexts = contexts->as<JsonObject>();
    if (!configuredContexts)
        return std::unexpected(std::move(configuredContexts.error()));

    while (true) {
        // Preserve update()'s real client cadence; the independent server/world
        // threads continue advancing throughout this bounded wait.
        auto updated = update(1);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (std::chrono::time_point_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() + std::chrono::microseconds(500)) -
                start >=
            timeout)
            return std::unexpected(TestUniverseTimeoutException(
                Star::format("Timed out waiting for test world readiness (server steps {}..{}, "
                             "scripted NPCs {}, coordinators {})",
                             ready.firstServerStep, ready.readyServerStep,
                             ready.observedScriptedNpcs, ready.observedCoordinators)));
        if (current_player_world() != worldId)
            return std::unexpected(
                StarException("Test player left the world while waiting for readiness"));

        if (barrier) {
            auto result = barrier->result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (!*result) {
                auto error = barrier->error();
                if (!error)
                    return std::unexpected(std::move(error.error()));
                if (*error)
                    return std::unexpected(StarException(
                        Star::format("Test world readiness message failed: {}", **error)));
                continue;
            }
            // WorldServerThread settles messages only after WorldServer::update
            // succeeds, including spawner, all entities and world-script updates.
            auto drawables = current_client_drawables();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            if (drawables->empty())
                continue;
            ready.drawables = std::move(*drawables);
            return ready;
        }

        bool schedulesReady = true;
        float expiryTime = 0;
        for (auto& [id, observation] : observedEntities)
            observation.present = false;
        auto executed = server_->execute_for_client(
            connectionId,
            [&](WorldServer& world,
                std::shared_ptr<Player> player) -> std::expected<void, StarException> {
                auto step = world.current_step();
                ready.readyServerStep = step;
                if (!sampled) {
                    ready.firstServerStep = step;
                    sampled = true;
                }
                // A rendered player does not imply its surrounding sectors have
                // finished activation/generation (and thus instantiated their NPCs).
                auto active = world.region_active(
                    RectI::with_center(Vec2I::floor(player->position()), Vec2I(clientWindowSize_)));
                if (!active)
                    return std::unexpected(std::move(active.error()));
                schedulesReady = *active && step > ready.firstServerStep;
                expiryTime = world.expiry_time();
                auto const& timing = world.root().timing();
                float dt = timing.server_time_step() * timing.time_scale();

                auto settled = [&](Observation& observation, double period) {
                    observation.present = true;
                    // LuaScriptUpdate::update_dt() is the tick interval times the last
                    // tick duration, not wall time. Periodic(0) disables updates; otherwise
                    // wait a full observed scheduling period after first seeing it.
                    if (dt <= 0 || step == observation.firstStep ||
                        (period > 0 && step - observation.firstStep < std::ceil(period / dt)))
                        schedulesReady = false;
                };
                for (auto const& [name, scripts] : *configuredContexts) {
                    auto context = world.script_context(name);
                    if (!context || context->error() || !context->context())
                        return std::unexpected(StarException(
                            Star::format("Test world script context is not healthy: {}", name)));
                    auto& observation =
                        observedWorldScripts.try_emplace(name.utf8(), Observation{step})
                            .first->second;
                    settled(observation, context->update_dt());
                }
                for (auto id : world.entity_ids()) {
                    auto entity = world.entity(id);
                    if (!entity || (entity->entity_type() != EntityType::Npc &&
                                    entity->entity_type() != EntityType::Stagehand))
                        continue;
                    auto scripted = as<ScriptedEntity>(entity);
                    if (!scripted)
                        continue;
                    auto period = scripted->eval_script("return script.updateDt()");
                    if (!period)
                        return std::unexpected(std::move(period.error()));
                    if (!*period)
                        continue;  // A stagehand may legitimately have no scripts.
                    double seconds;
                    if (auto value = std::get_if<LuaFloat>(&**period))
                        seconds = *value;
                    else if (auto value = std::get_if<LuaInt>(&**period))
                        seconds = *value;
                    else
                        return std::unexpected(StarException(
                            "Test entity script did not report its scheduling period"));
                    auto [entry, inserted] = observedEntities.try_emplace(id, Observation{step});
                    if (inserted) {
                        if (entity->entity_type() == EntityType::Npc) {
                            ++ready.observedScriptedNpcs;
                        } else {
                            auto type = as<Stagehand>(entity)->type_name();
                            if (!type)
                                return std::unexpected(std::move(type.error()));
                            if (*type == "coordinator")
                                ++ready.observedCoordinators;
                        }
                    }
                    settled(entry->second, seconds);
                }
                return {};
            });
        if (!executed)
            return std::unexpected(std::move(executed.error()));
        if (!*executed)
            return std::unexpected(
                StarException("Test server no longer has the player in a world"));
        // Retired entities must not hold the wait open; their absence is observed
        // under the same server-world lock as the scheduling samples.
        std::erase_if(observedEntities, [](auto const& pair) { return !pair.second.present; });
        if (!schedulesReady)
            continue;
        // Reuse a real handler without altering its expiry setting. Its response
        // proves a *successful* later world update, not merely currentStep++, which
        // happens before entity/script execution and can precede a failure.
        auto message = server_->send_world_message(worldId, "keepAlive", JsonArray{expiryTime});
        if (!message)
            return std::unexpected(std::move(message.error()));
        barrier = std::move(*message);
    }
}
}  // namespace Star
