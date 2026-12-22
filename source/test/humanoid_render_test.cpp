#include "gtest/gtest-spi.h"
#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.animated_part_set;
import star.anchorable_entity;
import star.color;
import star.algorithm;
import star.armor_wearer;
import star.armors;
import star.asset_path;
import star.buffer;
import star.byte_array;
import star.assets;
import star.casting;
import star.client_context;
import star.chat_action;
import star.damage;
import star.directives;
import star.drawable;
import star.file;
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.format;
import star.force_regions;
import star.list;
import star.light_source;
import star.mixer;
import star.monster;
import star.monster_database;
import star.movement_controller;
import star.movement_controller_lua_bindings;
import star.particle;
import star.species_database;
import star.status_controller;
import star.status_controller_lua_bindings;
import star.status_types;
import star.game_test;
import star.game_types;
import star.humanoid;
import star.interaction_types;
import star.inspectable_entity;
import star.interactive_entity;
import star.image;
import star.image_metadata_database;
import star.inspection_tool;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.line;
import star.logging;
import star.matrix3;
import star.networked_animator;
import star.lua;
import star.lua_root;
import star.net_compatibility;
import star.object;
import star.object_database;
import star.physics_entity;
import star.player;
import star.player_companions;
import star.player_deployment;
import star.player_inventory;
import star.player_log;
import star.inventory_types;
import star.poly;
import star.player_factory;
import star.player_lua_bindings;
import star.projectile;
import star.projectile_database;
import star.quest_descriptor;
import star.quest_manager;
import star.quests;
import star.rect;
import star.root;
import star.random;
import star.string;
import star.string_view;
import star.liquid_types;
import star.material_types;
import star.collision_block;
import star.tool_user;
import star.type_identity;
import star.uuid;
import star.vector;
import star.world_geometry;
import star.world_server;
import star.world_tiles;

using namespace Star;

namespace {
TEST(EntityRenderingTypes, LayerSpellingsAndUnsignedPacking) {
    EXPECT_EQ(parse_render_layer("pReViEwObJeCt"), RENDER_LAYER_PREVIEW_OBJECT);
    EXPECT_EQ(parse_render_layer("Player+3"), RENDER_LAYER_PLAYER + 3u);
    EXPECT_EQ(parse_render_layer("Player-3"), RENDER_LAYER_PLAYER - 3u);
    EXPECT_EQ(parse_render_layer("Player+-3"), RENDER_LAYER_PLAYER - 3u);
    EXPECT_EQ(parse_render_layer("Player--3"), RENDER_LAYER_PLAYER + 3u);
    EXPECT_EQ(parse_render_layer("Player--2147483648"), RENDER_LAYER_PLAYER + 0x80000000u);
    EXPECT_EQ(parse_render_layer("Player+-2147483648"), RENDER_LAYER_PLAYER - 0x80000000u);
    EXPECT_FALSE(parse_render_layer("Player-3+2"));
    EXPECT_FALSE(parse_render_layer("Player++3"));
    EXPECT_FALSE(parse_render_layer("Player-"));
    EXPECT_FALSE(parse_render_layer("unknown"));
    EXPECT_EQ(vehicle_layer_offset(std::numeric_limits<EntityId>::min(), 1), 1u);
    EXPECT_EQ(vehicle_layer_offset(std::numeric_limits<EntityId>::max(), 2),
              RENDER_LAYER_LOWER_MASK - 1u);
    EXPECT_EQ(vehicle_layer_offset(-1, 0), RENDER_LAYER_LOWER_MASK - 3u);
}

TEST(EntityRenderingTypes, PreviewDefaultsAndBarSchema) {
    PreviewTile blank;
    EXPECT_FALSE(blank.foreground);
    EXPECT_FALSE(blank.updateMatId);
    EXPECT_FALSE(blank.updateLight);
    EXPECT_EQ(blank.matId, NULL_MATERIAL_ID);
    EXPECT_EQ(blank.liqId, EMPTY_LIQUID_ID);
    EXPECT_EQ(blank.hueShift, 0);
    EXPECT_EQ(blank.colorVariant, DEFAULT_MATERIAL_COLOR_VARIANT);
    PreviewTile liquid(Vec2I(2, 3), LiquidId{5});
    EXPECT_TRUE(liquid.foreground);
    EXPECT_EQ(liquid.liqId, 5);
    EXPECT_EQ(liquid.matId, NULL_MATERIAL_ID);

    auto bar = OverheadBar::create(JsonObject{{"percentage", .25f},
                                              {"color", JsonArray{12, 34, 56}},
                                              {"position", JsonArray{4, 5}},
                                              {"detailOnly", true}});
    ASSERT_TRUE(bar) << bar.error().what();
    EXPECT_EQ(bar->entityPosition, Vec2F(4, 5));
    EXPECT_EQ(bar->percentage, .25f);
    EXPECT_TRUE(bar->detailOnly);
    EXPECT_FALSE(bar->icon);
}

struct PlayerWorldContext {
    PlayerWorldContext() = default;
    PlayerWorldContext(PlayerWorldContext const&) = delete;
    PlayerWorldContext& operator=(PlayerWorldContext const&) = delete;

    ~PlayerWorldContext() {
        if (initialized)
            EXPECT_TRUE(registered ? world->remove_entity(player->entity_id(), false)
                                   : player->uninit());
        player.reset();
        client.reset();
        if (world)
            EXPECT_TRUE(world->close());
    }

    std::expected<void, StarException> init(Root& root, std::optional<Vec2F> indexedPosition = {}) {
        auto opened = File::ephemeral_file(root.random());
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*opened));
        if (!created)
            return std::unexpected(std::move(created.error()));
        world = std::move(*created);
        world->set_spawning_enabled(false);
        auto acquired = root.content().get<PlayerFactory>();
        if (!acquired)
            return std::unexpected(std::move(acquired.error()));
        factory = std::move(*acquired);
        auto made = factory->create();
        if (!made)
            return std::unexpected(std::move(made.error()));
        player = std::move(*made);
        if (auto finalized = player->finalize_creation(); !finalized)
            return std::unexpected(std::move(finalized.error()));
        auto uuid = player->uuid();
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        auto connected = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        if (!connected)
            return std::unexpected(std::move(connected.error()));
        client = std::move(*connected);
        player->set_client_context(client);
        if (indexedPosition)
            player->movement_controller().set_position(*indexedPosition);
        auto entered = indexedPosition ? world->add_entity(player)
                                       : player->init(*world, 100, EntityMode::Master);
        if (!entered)
            return std::unexpected(std::move(entered.error()));
        registered = indexedPosition.has_value();
        initialized = true;
        return player->refresh_humanoid();
    }

    std::shared_ptr<WorldServer> world;
    std::shared_ptr<PlayerFactory const> factory;
    std::shared_ptr<ClientContext> client;
    std::shared_ptr<Player> player;
    bool initialized = false;
    bool registered = false;
};

// Vanilla species use the legacy renderer; opt in through the real builder,
// which supplies the state tables and attachment points for animator rendering.
std::expected<std::unique_ptr<Root>, StarException> human_animation_root(GameTest& fixture,
                                                                         String const& directory) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto made = File::create_directories(File::relative_to(overlay, "species")); !made)
        return std::unexpected(std::move(made.error()));
    if (auto wrote = File::write_file(String(R"([
    {"op":"add","path":"/buildScripts","value":["/humanoid/asterbound/build.lua"]}
  ])"),
                                      File::relative_to(overlay, "species/human.species.patch"));
        !wrote)
        return std::unexpected(std::move(wrote.error()));
    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}
}  // namespace

namespace {
std::expected<std::unique_ptr<Root>, StarException>
headless_player_root(GameTest& fixture, String const& directory, JsonArray patches = {}) {
    auto overlay = File::relative_to(directory, "assets");
    // Standalone WorldServer fixtures have no client-only input callbacks.
    patches.push_back(
        JsonObject{{"op", "replace"}, {"path", "/genericScriptContexts"}, {"value", JsonObject{}}});
    auto encoded = Json(std::move(patches)).print_json();
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    auto patch = File::write_file(*encoded, File::relative_to(overlay, "player.config.patch"));
    if (!patch)
        return std::unexpected(std::move(patch.error()));
    // Skip the vanilla tutorial, which automatically seats the player at a nearby object.
    auto quests = File::relative_to(overlay, "quests");
    if (auto made = File::create_directory(quests); !made)
        return std::unexpected(std::move(made.error()));
    auto initialQuests =
        File::write_file(String(R"([{"op":"replace","path":"/initialquests/human","value":[]}])"),
                         File::relative_to(quests, "quests.config.patch"));
    if (!initialQuests)
        return std::unexpected(std::move(initialQuests.error()));
    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

const GameTestRegistration DEPLOYMENT_CONFIG_LIMITS(
    "PlayerDeployment", "RejectsUnrepresentableScriptPeriods", [](GameTest& fixture) {
        auto parse = [](Json delta) {
            return DeploymentConfig::parse(JsonObject{{"scriptDelta", std::move(delta)}});
        };
        auto zero = parse(0);
        auto max = parse(std::uint64_t(std::numeric_limits<unsigned>::max()));
        auto defaults = DeploymentConfig::parse(JsonObject{});
        fixture.check(zero && zero->update_delta() == 0 && max &&
                          max->update_delta() == std::numeric_limits<unsigned>::max(),
                      "zero and the full unsigned period remain representable");
        fixture.check(defaults && defaults->update_delta() == 10 && defaults->scripts().empty(),
                      "legacy absent fields");
        fixture.check(!parse(-1) && !parse(1.5) &&
                          !parse(std::uint64_t(std::numeric_limits<unsigned>::max()) + 1),
                      "invalid periods are not silently truncated or wrapped");
    });

const GameTestRegistration DEPLOYMENT_LIFECYCLE(
    "PlayerDeployment", "RetriesAdmissionAndRetiresAnimationOutput", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private deployment directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove deployment directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create deployment overlay"))
            return;
        auto script = File::relative_to(overlay, "deployment-test.lua");
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      arrived = player.isDeployed()
    end
    function canDeploy()
      return arrived and config.getParameter("probe")
    end
    function update(dt)
      if storage.dt == nil then
        storage.dt = dt
        script.setUpdateDelta(99)
      end
    end
    function teleportOut()
      localAnimator.addJsonDrawable({line={{0,0},{1,1}}, width=1})
      localAnimator.addLightSource({position={1,2}, color={255,255,255}})
      for i = 1, 3 do
        localAnimator.spawnParticle({type="text", text=tostring(i)}, {i,0})
        localAnimator.playAudio("/sfx/interface/voice_on.ogg", i)
      end
    end
  )LUA"),
                                                 script)),
                           "write real deployment script"))
            return;
        Json raw = JsonObject{{"scripts", JsonArray{"/deployment-test.lua"}},
                              {"scriptDelta", 2},
                              {"probe", true}};
        auto root = headless_player_root(fixture, *directory,
                                         {JsonObject{{"op", "add"},
                                                     {"path", "/deploymentConfig"},
                                                     {"value", raw}}});
        if (!fixture.check(bool(root), "open deployment root"))
            return;
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        if (!fixture.check(bool(entered),
                           entered ? "initialize master player" : entered.error().what()))
            return;
        auto& player = *setup.player;
        auto backing = File::ephemeral_file((*root)->random());
        if (!fixture.check(bool(backing), "create destination world storage"))
            return;
        auto otherWorld = WorldServer::create(**root, Vec2U(512, 512), std::move(*backing));
        if (!fixture.check(bool(otherWorld), "create distinct destination world"))
            return;
        auto closeOther = make_scope_exit(
            [&] { fixture.check(bool((*otherWorld)->close()), "close inactive world"); });
        auto changeWorld = [&] {
            if (!player.uninit())
                return false;
            setup.initialized = false;
            setup.world.swap(*otherWorld);
            setup.initialized = bool(player.init(*setup.world, 100, EntityMode::Master));
            return setup.initialized;
        };
        if (!fixture.check(player.can_deploy() == false && player.teleport_out("default", true) &&
                               player.is_deploying(),
                           "outgoing deployment is pending, not already arrived"))
            return;
        if (!fixture.check(changeWorld(), "transfer master player to the destination world"))
            return;
        if (!fixture.check(player.is_deployed() && !player.is_deploying() &&
                               player.can_deploy() == true,
                           "Lua init observes the arrived state and retains access to custom "
                           "config keys"))
            return;

        auto config = DeploymentConfig::parse(raw);
        if (!fixture.check(bool(config), "parse deployment config"))
            return;
        PlayerDeployment deployment(**root, *config);
        deployment.set_deploying(true);
        auto worldLua = setup.world->lua_root();
        if (!fixture.check(bool(worldLua->shutdown()), "stop private world Lua root"))
            return;
        auto admitted = deployment.init(player, *setup.world);
        if (!fixture.check(bool(worldLua->restart()), "repair private world Lua root"))
            return;
        if (!fixture.check(!admitted && deployment.is_deploying() && !deployment.is_deployed(),
                           "native init failure preserves pending arrival"))
            return;
        if (!fixture.check(bool(deployment.init(player, *setup.world)) &&
                               deployment.is_deployed() && !deployment.is_deploying(),
                           "same instance admits the pending deployment on retry"))
            return;
        auto shutdown = make_scope_exit(
            [&] { fixture.check(bool(deployment.uninit()), "retire deployment script"); });

        struct Sink final : NullRenderCallback {
            unsigned drawables = 0;
            unsigned lights = 0;
            bool rejectParticle = true;
            bool rejectAudio = true;
            std::function<std::expected<void, StarException>()> onParticle;
            StringList particles;
            List<int> sounds;
            List<Vec2F> positions;
            std::expected<void, StarException> add_drawable(Drawable, EntityRenderLayer) override {
                ++drawables;
                return {};
            }
            std::expected<void, StarException> add_light_source(LightSource) override {
                ++lights;
                return {};
            }
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (auto action = std::exchange(onParticle, {}))
                    if (auto result = action(); !result)
                        return result;
                if (particle.string == "2" && std::exchange(rejectParticle, false))
                    return std::unexpected(StarException("rejected before particle acceptance"));
                particles.push_back(std::move(particle.string));
                return {};
            }
            std::expected<void, StarException>
            add_audio(std::shared_ptr<AudioInstance> audio) override {
                sounds.push_back(audio->loops());
                positions.push_back(audio->position().value_or(Vec2F{}));
                if (audio->loops() == 2 && std::exchange(rejectAudio, false))
                    return std::unexpected(StarException("reported after audio acceptance"));
                return {};
            }
        } sink;
        Vec2F position{12, 34};
        if (!fixture.check(bool(deployment.teleport_out()) && deployment.render(sink, position) &&
                               deployment.render_light_sources(sink) && sink.drawables == 1 &&
                               sink.lights == 1,
                           "script produced persistent geometry and light"))
            return;
        if (!fixture.check(!deployment.collect_render_events(sink, position) &&
                               sink.particles == StringList{"1"} && sink.sounds.empty(),
                           "particle rejection retains rejected item and does not begin audio "
                           "dispatch"))
            return;
        if (!fixture.check(!deployment.collect_render_events(sink, position) &&
                               sink.particles == StringList{"1", "2", "3"} &&
                               sink.sounds == List<int>{1, 2},
                           "retry completes particles then stops after attempted audio"))
            return;
        if (!fixture.check(bool(deployment.collect_render_events(sink, position)) &&
                               sink.sounds == List<int>{1, 2, 3} &&
                               sink.positions == List<Vec2F>{position, position, position},
                           "only unattempted audio retries at absolute player position"))
            return;
        auto checkPeriod = [&] {
            for (unsigned i = 0; i != 3; ++i)
                if (!deployment.update(.25f))
                    return false;
            auto save = deployment.disk_store();
            return save && save->query<float>("scriptStorage.dt") == .5f;
        };
        if (!fixture.check(checkPeriod(),
                           "first update receives configured period before Lua changes it"))
            return;
        if (!fixture.check(bool(deployment.teleport_out()) && deployment.uninit(),
                           "retire context with queued output"))
            return;
        if (!fixture.check(changeWorld(), "return player to original world"))
            return;
        if (!fixture.check(bool(deployment.disk_load(JsonObject{})) &&
                               deployment.init(player, *setup.world),
                           "enter clean successor context"))
            return;
        if (!fixture.check(checkPeriod() && deployment.render(sink, position) &&
                               deployment.render_light_sources(sink) &&
                               deployment.collect_render_events(sink, position) &&
                               sink.drawables == 1 && sink.lights == 1 &&
                               sink.particles == StringList{"1", "2", "3"} &&
                               sink.sounds == List<int>{1, 2, 3},
                           "successor resets script-modified period and receives no retired "
                           "particles, sounds, geometry or lights"))
            return;
        sink.particles.clear();
        sink.sounds.clear();
        sink.onParticle = [&]() -> std::expected<void, StarException> {
            if (auto stopped = deployment.uninit(); !stopped)
                return stopped;
            if (auto started = deployment.init(player, *setup.world); !started)
                return started;
            return deployment.teleport_out();
        };
        if (!fixture.check(bool(deployment.teleport_out()) &&
                               deployment.collect_render_events(sink, position) &&
                               sink.particles == StringList{"1"} && sink.sounds.empty(),
                           "in-flight particle survives reentrant retirement; old suffix stops"))
            return;
        fixture.check(bool(deployment.collect_render_events(sink, position)) &&
                          sink.particles == StringList{"1", "1", "2", "3"} &&
                          sink.sounds == List<int>{1, 2, 3},
                      "successor's reentrantly queued output survives retirement of the old batch");
    });

const GameTestRegistration DEPLOYMENT_DRAWABLE_MOTION(
    "PlayerDeployment", "SamplesRelativePositionsByTableAcrossTicks", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create deployment directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove deployment directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        auto script = File::relative_to(overlay, "motion-test.lua");
        if (!fixture.check(bool(File::create_directory(overlay)) && File::write_file(String(R"LUA(
    local function part()
      return {line={{0,0},{1,1}}, width=1}
    end
    local fixed, moving, scratch, jumping = part(), part(), part(), part()
    local function draw(d, x)
      d.position = {x, 0}
      localAnimator.addDrawable(d)
    end
    local step = 0
    function update()
      step = step + 1
      localAnimator.clearDrawables()
      if step == 1 then
        draw(fixed, 1)
        draw(moving, 5)
        draw(scratch, 3)
        draw(jumping, 4)
      elseif step == 2 then
        draw(moving, 99)
        localAnimator.clearDrawables()
        coroutine.wrap(function() draw(moving, 3) end)()
        draw(part(), 6)
        draw(fixed, 1)
        draw(scratch, 2)
        draw(scratch, 4)
        draw(jumping, 13)
      elseif step == 3 then
        draw(scratch, 1)
      else
        draw(moving, 2)
      end
    end
  )LUA"),
                                                                                     script),
                           "write deployment movement script"))
            return;
        auto root = headless_player_root(fixture, *directory, {});
        auto config = DeploymentConfig::parse(
            JsonObject{{"scripts", JsonArray{"/motion-test.lua"}}, {"scriptDelta", 1}});
        PlayerWorldContext setup;
        if (!fixture.check(root && config && setup.init(**root), "initialize deployment world"))
            return;
        PlayerDeployment deployment(**root, *config);
        if (!fixture.check(bool(deployment.init(*setup.player, *setup.world)), "start deployment"))
            return;
        auto shutdown =
            make_scope_exit([&] { fixture.check(bool(deployment.uninit()), "retire deployment"); });
        struct Sink final : NullRenderCallback {
            float alpha = 1.f;
            List<float> positions;
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_drawable(Drawable d,
                                                            EntityRenderLayer) override {
                positions.push_back(d.position[0]);
                return {};
            }
        } sink;
        auto tick = [&] {
            return deployment.update(1.f / 60) && deployment.collect_render_events(sink, {});
        };
        auto sample = [&](float alpha, List<float> expected) {
            sink.alpha = alpha;
            sink.positions.clear();
            // Equivalent to the world's sampled parent translation, from x=10 to 12.
            return deployment.render(sink, Vec2F{10.f + alpha * 2.f, 0}) &&
                   sink.positions == expected;
        };
        fixture.check(tick() && tick() && sample(.5f, {15, 17, 12, 13, 15, 24}) &&
                          sample(0, {15, 16, 11, 12, 14, 23}) &&
                          sample(1, {15, 18, 13, 14, 16, 25}),
                      "world-locked part stays still, attachment follows, ambiguous and new parts "
                      "snap");
        fixture.check(tick() && sample(.5f, {12}) && tick() && sample(.5f, {13}),
                      "neither a reused scratch table nor an absent tick supplies a stale pose");
    });

const GameTestRegistration COMPANION_LOAD(
    "PlayerCompanions", "LiveScriptAndCategoriesCommitTogether", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private companion directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove companion directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create companion assets"))
            return;
        auto script = File::relative_to(overlay, "companion-probe.lua");
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      storage.missingCount = #playerCompanions.getCompanions("absent")
      playerCompanions.setCompanions("empty", {})
    end
    function dismissCompanion(category, podUuid)
      storage.observed = playerCompanions.getCompanions(category)[1].opaque
    end
  )LUA"),
                                                 script)),
                           "write real companion script"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), "open companion root"))
            return;
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        if (!fixture.check(bool(entered), entered ? "initialize player" : entered.error().what()))
            return;
        PlayerCompanions companions(**root,
                                    JsonObject{{"scripts", JsonArray{"/companion-probe.lua"}}});
        auto state = [](int version) -> Json {
            return JsonObject{{"scriptStorage", JsonObject{{"version", version}}},
                              {"companions",
                               JsonObject{{"crew", JsonArray{JsonObject{{"opaque", version}}}}}}};
        };
        if (!fixture.check(bool(companions.disk_load(state(1))), "load initial companion state"))
            return;
        auto installed = companions.init(*setup.player, *setup.world);
        if (!fixture.check(bool(installed),
                           installed ? "install companion script" : installed.error().what()))
            return;
        auto shutdown = make_scope_exit(
            [&] { fixture.check(bool(companions.uninit()), "shut down companion script"); });
        Uuid podUuid((*root)->random());
        if (!fixture.check(bool(companions.dismiss_companion("crew", podUuid)),
                           "inspect active crew from Lua"))
            return;
        auto before = companions.disk_store();
        Json const original =
            JsonObject{{"scriptStorage",
                        JsonObject{{"version", 1}, {"missingCount", 0}, {"observed", 1}}},
                       {"companions", JsonObject{{"crew", JsonArray{JsonObject{{"opaque", 1}}}},
                                                 {"empty", JsonArray{}}}}};
        if (!fixture
                 .check(before && *before == original,
                        "Lua reads do not create absent groups; explicitly empty groups persist"))
            return;
        auto retained = companions.category_snapshot("crew");
        Json const broken =
            JsonObject{{"scriptStorage", JsonObject{{"version", 2}}},
                       {"companions",
                        JsonObject{{"crew",
                                    JsonArray{JsonObject{{"opaque", 2}},
                                              JsonObject{{"portrait", JsonArray{JsonObject{
                                                                          {"image", false}}}}}}}}}};
        if (!fixture.check(!companions.disk_load(broken),
                           "reject invalid portrait after a valid companion"))
            return;
        if (!fixture
                 .check(companions.category_snapshot("crew") == retained &&
                            companions.disk_store() == original,
                        "failed live load leaves script storage and category snapshots untouched"))
            return;
        if (!fixture.check(bool(companions.disk_load(state(2))), "retry repaired companion load"))
            return;
        if (!fixture.check(bool(companions.dismiss_companion("crew", podUuid)),
                           "inspect replacement from active Lua"))
            return;
        auto expected = state(2).set("scriptStorage", JsonObject{{"version", 2}, {"observed", 2}});
        auto saved = companions.disk_store();
        fixture.check(expected && saved && *saved == *expected && retained->size() == 1 &&
                          (*retained)[0]->to_json() == Json(JsonObject{{"opaque", 1}}),
                      "retry publishes both new values; previously retained snapshot still owns "
                      "the old companion");
    });

const GameTestRegistration COMPANION_PORTRAIT_RELOAD(
    "PlayerCompanions", "LuaPublicationKeepsExactJsonAndRefreshesCenteredPortrait",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private companion portrait directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove companion portrait directory");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)),
                           "create companion portrait overlay"))
            return;
        auto imagePath = File::relative_to(overlay, "companion-reload-probe.png");
        auto writeImage = [&](Vec2U size) -> std::expected<void, StarException> {
            Buffer png;
            auto encoded =
                Image::filled(size, {255, 255, 255, 255}).write_png(fixture.root().logger(), png);
            if (!encoded)
                return encoded;
            return File::write_file(png.take_data(), imagePath);
        };
        if (!fixture.check(bool(writeImage({8, 4})), "write original portrait image"))
            return;
        auto script = File::relative_to(overlay, "companion-reload-probe.lua");
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function dismissCompanion(category, podUuid)
      local value = podUuid == "00000000000000000000000000000000" and 1 or 1.0
      playerCompanions.setCompanions(category, {{
        portrait = {{image = "/companion-reload-probe.png"}},
        opaque = {nested = {value = value}}
      }})
      storage.publications = (storage.publications or 0) + 1
    end
  )LUA"),
                                                 script)),
                           "write companion publication script"))
            return;

        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), "open portrait fixture Root"))
            return;
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        if (!fixture.check(bool(entered), entered ? "initialize player" : entered.error().what()))
            return;
        PlayerCompanions companions(**root, JsonObject{{"scripts",
                                                        JsonArray{"/companion-reload-probe.lua"}}});
        auto installed = companions.init(*setup.player, *setup.world);
        if (!fixture.check(bool(installed),
                           installed ? "install companion script" : installed.error().what()))
            return;
        auto shutdown = make_scope_exit([&] {
            fixture.check(bool(companions.uninit()), "shut down companion publication script");
        });
        auto integerPod = Uuid::nil();
        auto floatPod = Uuid::from_hex("00000000000000000000000000000001");
        if (!fixture.check(bool(floatPod), "construct distinct companion argument"))
            return;

        if (!fixture.check(bool(companions.dismiss_companion("crew", integerPod)),
                           "publish centered portrait from Lua"))
            return;
        auto original = companions.category_snapshot("crew");
        if (!fixture.check(original->size() == 1 && original->front()->portrait().size() == 1 &&
                               original->front()->portrait().front().is_image(),
                           "original snapshot contains one image"))
            return;
        auto origin = [](Companion const& companion) {
            return companion.portrait().front().image_part().transformation.transform_point(
                Vec2F());
        };
        if (!fixture.check(origin(*original->front()) == Vec2F(-4, -2),
                           "original portrait is centered on the original dimensions"))
            return;
        if (!fixture.check(bool(companions.dismiss_companion("crew", integerPod)) &&
                               companions.category_snapshot("crew") == original,
                           "identical Lua publication retains the original centered portrait "
                           "snapshot"))
            return;

        if (!fixture.check(bool(companions.dismiss_companion("crew", *floatPod)),
                           "publish a float in the opaque nested field"))
            return;
        auto floating = companions.category_snapshot("crew");
        if (!fixture.check(floating->size() == 1 && floating->front()->portrait().size() == 1 &&
                               floating->front()->portrait().front().is_image() &&
                               floating != original &&
                               floating->front()->to_json() == original->front()->to_json(),
                           "ordinary JSON equality does not suppress changes to the source "
                           "representation"))
            return;
        auto oldValue = original->front()->to_json().query("opaque.nested.value");
        auto newValue = floating->front()->to_json().query("opaque.nested.value");
        if (!fixture.check(oldValue && oldValue->type() == Json::Type::Int && newValue &&
                               newValue->type() == Json::Type::Float,
                           "retained and current snapshots preserve their exact opaque Lua numeric "
                           "values"))
            return;

        if (!fixture.check(bool(writeImage({14, 10})) && bool((*root)->reload()),
                           "replace the same image path and reload Root"))
            return;
        if (!fixture.check(bool(companions.dismiss_companion("crew", *floatPod)),
                           "republish identical Lua state after Root reload"))
            return;
        auto refreshed = companions.category_snapshot("crew");
        fixture.check(refreshed->size() == 1 && refreshed != floating &&
                          refreshed->front()->to_json() == floating->front()->to_json() &&
                          refreshed->front()->portrait().size() == 1 &&
                          refreshed->front()->portrait().front().is_image() &&
                          origin(*refreshed->front()) == Vec2F(-7, -5) &&
                          origin(*floating->front()) == Vec2F(-4, -2),
                      "same JSON picks up new image dimensions while the old snapshot retains its "
                      "geometry");
        auto saved = companions.disk_store();
        fixture.check(saved && saved->query<std::int64_t>("scriptStorage.publications") == 4,
                      "all Lua publications completed");
    });

struct UseTarget final : InteractiveEntity, PhysicsEntity {
    UseTarget(Root& root, Player& player, Vec2F position)
        : Entity(root),
          player(player),
          targetPosition(position) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<UseTarget, InteractiveEntity, PhysicsEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<UseTarget>();
    }
    EntityType entity_type() const override {
        return EntityType::Object;
    }
    Vec2F position() const override {
        return targetPosition;
    }
    RectF meta_bound_box() const override {
        return {-2, -2, 2, 2};
    }

    void press() const {
        player.end_trigger();
        player.begin_trigger();
    }

    std::expected<List<PhysicsForceRegion>, StarException> force_regions() const override {
        if (std::exchange(pressDuringMovement, false))
            press();
        if (std::exchange(failMovement, false))
            return std::unexpected(StarException("before use dispatch"));
        return List<PhysicsForceRegion>{};
    }

    std::expected<InteractAction, StarException> interact(InteractRequest const& request) override {
        ++deliveries;
        if (std::exchange(pressDuringInteraction, false))
            press();
        if (std::exchange(failInteraction, false))
            return std::unexpected(StarException("after use dispatch"));
        return InteractAction{InteractActionType::Message, request.targetId, request.sourceId};
    }

    Player& player;
    Vec2F targetPosition;
    mutable bool pressDuringMovement = false;
    mutable bool failMovement = false;
    bool pressDuringInteraction = false;
    bool failInteraction = false;
    unsigned deliveries = 0;
};

const GameTestRegistration
    USE_EDGES("PlayerUse", "EdgeRetriesAndDispatchesOnce", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private use fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private use fixture");
        });
        if (!fixture.check(bool(File::create_directory(File::relative_to(*directory, "assets"))),
                           "create use asset overlay"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root);
        if (!initialized) {
            fixture.check(false, initialized.error().what());
            return;
        }
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters parameters;
        parameters.gravityEnabled = false;
        parameters.collisionEnabled = false;
        if (!fixture.check(bool(movement.update_base_parameters(parameters)), "configure movement"))
            return;
        movement.set_position({1024, 1024});
        player.aim(player.position());

        auto target = std::make_shared<UseTarget>(**root, player, player.position());
        if (!fixture.check(bool(setup.world->add_entity(target, 101)), "insert use target"))
            return;
        auto remove = make_scope_exit([&] {
            fixture.check(bool(setup.world->remove_entity(target->entity_id(), false)),
                          "remove use target");
        });

        std::uint64_t step = 0;
        auto tick = [&](unsigned deliveries, std::string_view failure = {},
                        std::source_location at = std::source_location::current()) {
            auto result = player.update(1.0f / 60, ++step);
            if (failure.empty()) {
                if (!result)
                    return fixture.check(false, result.error().what(), at);
            } else if (!fixture.check(!result &&
                                          std::string_view(result.error().what()).contains(failure),
                                      failure, at)) {
                return false;
            }
            return fixture.check(target->deliveries == deliveries, "interaction delivery count",
                                 at);
        };

        // A press from movement is too late for this tick, and holding it does not repeat.
        target->pressDuringMovement = true;
        if (!tick(0) || !tick(1))
            return;
        player.begin_trigger();
        if (!tick(1))
            return;

        // Neither the retry nor the later press from the failed tick may be lost.
        target->press();
        target->pressDuringMovement = true;
        target->failMovement = true;
        if (!tick(1, "before use dispatch") || !tick(2) || !tick(3) || !tick(3))
            return;

        // A failing handler has already received its press but can enqueue another one.
        target->press();
        target->pressDuringInteraction = true;
        target->failInteraction = true;
        if (!tick(4, "after use dispatch") || !tick(5) || !tick(5))
            return;

        auto actions = player.pull_interact_actions();
        if (!fixture.check(actions && actions->size() == 4,
                           "four successful interactions returned exactly four actions"))
            return;
        for (auto const& action : *actions)
            fixture.check(action.type == InteractActionType::Message &&
                              action.entityId == target->entity_id() &&
                              action.data == Json(player.entity_id()),
                          "action preserves source and target");
    });

const GameTestRegistration QUEST_FOCUS(
    "PlayerQuestFocus", "RetainsPublishesAndSnapshotsHighlights", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private quest fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private quest fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create quest asset overlay"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      message.setHandler("interestingObjects", function()
        local mode = player.getProperty("zzFocusMode")
        if mode == "clear" then return jarray() end
        local template = quest.templateId()
        if template == "zz-focus-peer" then return {"peer"} end
        if template == "zz-focus-replacement" then return {"replacement"} end
        if mode == "invalid" then return {"replacement", false} end
        if mode == "repaired" then return {"replacement"} end
        if mode == "replaceQuest" then
          assert(player.startQuest({quests = {{
            questId = quest.questId(), templateId = "zz-focus-replacement", parameters = jobject()
          }}}) == "zz-focus-driver")
        end
        return {"original"}
      end)
    end
  )LUA"),
                                                 File::relative_to(overlay, "zz-focus.lua"))),
                           "write quest message handler"))
            return;
        for (auto const& id : {String("zz-focus-original"), String("zz-focus-peer"),
                               String("zz-focus-replacement")}) {
            auto config = Json(JsonObject{{"id", id},
                                          {"script", "/zz-focus.lua"},
                                          {"showAcceptDialog", false}})
                              .print_json();
            if (!fixture.check(config && File::write_file(*config,
                                                          File::relative_to(overlay,
                                                                            id + ".questtemplate")),
                               "write quest template"))
                return;
        }
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root, Vec2F(1024, 1024));
        if (!initialized) {
            fixture.check(false, initialized.error().what());
            return;
        }
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters movementParameters;
        movementParameters.gravityEnabled = false;
        movementParameters.collisionEnabled = false;
        if (!fixture.check(bool(movement.update_base_parameters(movementParameters)),
                           "configure stationary player"))
            return;
        player.aim({1030, 1024});

        auto itemDatabase = (*root)->content().get<ItemDatabase>();
        auto scannerDescriptor =
            ItemDescriptor::create("scanmode", 1,
                                   JsonObject{{"requireLineOfSight", false},
                                              {"inspectionAngles", JsonArray{3.2, 3.3}}});
        if (!fixture.check(itemDatabase && scannerDescriptor, "resolve scan tool descriptor"))
            return;
        auto scanner = (*itemDatabase)->item(*scannerDescriptor);
        if (!fixture.check(scanner && *scanner, "create scan tool"))
            return;
        auto inventory = player.inventory();
        inventory->set_essential_item(EssentialItem::InspectionTool, std::move(*scanner));
        if (!fixture.check(bool(inventory->select_action_bar_location(
                               EssentialItem::InspectionTool)),
                           "select scan tool"))
            return;

        auto objectDatabase = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(objectDatabase), "load object assets"))
            return;
        constexpr std::array<std::string_view, 3> PROBE_NAMES{"original", "replacement", "peer"};
        std::array<std::shared_ptr<InspectableEntity>, PROBE_NAMES.size()> probes;
        std::array<EntityId, PROBE_NAMES.size()> probeIds{};
        auto& world = *setup.world;
        auto removeProbes = make_scope_exit([&] {
            for (auto id : probeIds)
                if (id != NULL_ENTITY_ID)
                    fixture.check(bool(world.remove_entity(id, false)),
                                  "remove inspectable object");
        });
        Vec2I const firstProbe(1027, 1024);
        if (!fixture.check(bool(world.generate_region(
                               RectI::with_size(firstProbe - Vec2I(4, 4), {17, 8}))),
                           "generate scan probe region"))
            return;
        for (int x = -2; x <= 9; ++x) {
            auto floor = world.modify_server_tile(firstProbe + Vec2I(x, -1));
            if (!fixture.check(floor && *floor, "load support tile under scan probe"))
                return;
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        for (std::size_t i = 0; i < probes.size(); ++i) {
            auto object =
                (*objectDatabase)
                    ->create_object("woodenchair",
                                    JsonObject{{"inspectionLogName", String(PROBE_NAMES[i])}});
            if (!fixture.check(object && *object &&
                                   (*object)->set_tile_position(
                                       firstProbe + Vec2I(3 * static_cast<int>(i), 0)) &&
                                   world.add_entity(*object),
                               "place inspectable object"))
                return;
            probeIds[i] = (*object)->entity_id();
            if (!fixture.check((*object)->inspectable(), "placed object is scannable") ||
                !fixture.check(!(*object)->spaces().empty(),
                               "placed object has an anchored orientation"))
                return;
            probes[i] = std::move(*object);
        }

        std::uint64_t step = 0;
        auto warm = player.update(1.0f / 60, ++step);
        if (!fixture.check(bool(warm), warm ? "equip the scanner" : warm.error().what()) ||
            !fixture.check(player.inspecting() && player.can_use_tool() && !player.lounging_in(),
                           "standing player can use the scanner"))
            return;
        for (std::size_t i = 0; i < probes.size(); ++i) {
            auto name = probes[i]->inspection_log_name();
            if (!fixture.check(name && *name && **name == String(PROBE_NAMES[i]),
                               "scan probe has its authored log name"))
                return;
            auto highlight = player.inspection_highlight(probes[i]);
            if (!fixture.check(bool(highlight), highlight ? "read baseline scan highlight"
                                                          : highlight.error().what()) ||
                !fixture.check(highlight->level > 0 &&
                                   highlight->type == EntityHighlightEffectType::Inspectable,
                               std::format("baseline scan for {} has level {} and type {}",
                                           PROBE_NAMES[i], highlight->level,
                                           std::to_underlying(highlight->type))))
                return;
        }

        auto manager = player.quest_manager();
        auto offer = [&](String id, String templateId) -> std::expected<void, StarException> {
            auto arc =
                QuestArcDescriptor::from_json(**root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", std::move(id)},
                                                                  {"templateId",
                                                                   std::move(templateId)},
                                                                  {"parameters", JsonObject{}}}}}});
            if (!arc)
                return std::unexpected(std::move(arc.error()));
            auto quest = Quest::create(**root, *arc, 0, player);
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            return manager->offer(*quest);
        };
        auto offered = offer("zz-focus-driver", "zz-focus-original").and_then([&] {
            return offer("zz-focus-peer", "zz-focus-peer");
        });
        if (!offered) {
            fixture.check(false, offered.error().what());
            return;
        }

        auto checkTick = [&](String const& mode, std::array<bool, PROBE_NAMES.size()> interesting,
                             bool bad = false,
                             std::source_location at = std::source_location::current()) {
            player.set_generic_property("zzFocusMode", mode);
            auto result = player.update(1.0f / 60, ++step);
            if (bad) {
                if (!fixture.check(!result && result.error().is<JsonException>(),
                                   result ? "expected malformed quest focus to fail"
                                          : result.error().what(),
                                   at))
                    return false;
            } else if (!fixture.check(bool(result),
                                      result ? "publish quest focus" : result.error().what(), at)) {
                return false;
            }
            for (std::size_t i = 0; i < probes.size(); ++i) {
                auto highlight = player.inspection_highlight(probes[i]);
                auto expected = interesting[i] ? EntityHighlightEffectType::Interesting
                                               : EntityHighlightEffectType::Inspectable;
                if (!fixture.check(bool(highlight),
                                   highlight ? "read scan highlight" : highlight.error().what(),
                                   at) ||
                    !fixture.check(highlight->level > 0 && highlight->type == expected,
                                   std::format("{}: {} highlight type {}, expected {} (level {})",
                                               mode.utf8(), PROBE_NAMES[i],
                                               std::to_underlying(highlight->type),
                                               std::to_underlying(expected), highlight->level),
                                   at))
                    return false;
            }
            return true;
        };
        if (!checkTick("initial", {true, false, true}) ||
            !checkTick("invalid", {true, false, true}, true) ||
            !checkTick("repaired", {false, true, true}) ||
            !checkTick("clear", {false, false, false}))
            return;

        // The callback replaces its own quest while the pass holds the old quest.
        // Its old result and the peer's result both land; the replacement waits a tick.
        if (!checkTick("replaceQuest", {true, false, true}))
            return;
        auto replacement = manager->get_quest("zz-focus-driver");
        if (!fixture.check(replacement && (*replacement)->template_id() == "zz-focus-replacement",
                           "Lua replaced the active quest"))
            return;
        checkTick("replaceQuest", {false, true, true});
    });

const GameTestRegistration
    SCAN_BATCH("PlayerScanDelivery", "QuestFailureRetainsBatchAfterUnequip", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private scan fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)), "remove private scan fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create scan asset overlay"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"LUA(
    function init()
      message.setHandler("objectScanned", function(messageName, isLocal, name, id)
        assert(messageName == "objectScanned" and isLocal)
        if id == player.getProperty("zzScanFail") then sb.logInfo("scan delivery midpoint") end
        local seen = player.getProperty("zzScanSeen", jarray())
        seen[#seen + 1] = {name, id}
        player.setProperty("zzScanSeen", seen)
      end)
    end
  )LUA"),
                                                 File::relative_to(overlay, "zz-scan.lua"))),
                           "write scan quest handler"))
            return;
        if (!fixture.check(
                bool(File::write_file(
                    String(R"({"id":"zz-scan","script":"/zz-scan.lua","showAcceptDialog":false})"),
                    File::relative_to(overlay, "zz-scan.questtemplate"))),
                "write scan quest template"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "create private asset root" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto initialized = setup.init(**root, Vec2F(1024, 1024));
        if (!fixture.check(bool(initialized),
                           initialized ? "initialize scan world" : initialized.error().what()))
            return;
        auto& player = *setup.player;
        auto& world = *setup.world;
        ActorMovementParameters movement;
        movement.gravityEnabled = false;
        movement.collisionEnabled = false;
        if (!fixture.check(bool(player.movement_controller().update_base_parameters(movement)),
                           "configure stationary scanner owner"))
            return;

        auto itemDatabase = (*root)->content().get<ItemDatabase>();
        auto descriptor =
            ItemDescriptor::create("scanmode", 1,
                                   JsonObject{{"allowScanning", true},
                                              {"requireLineOfSight", false},
                                              {"inspectionAngles", JsonArray{3.2, 3.3}},
                                              {"inspectionRanges", JsonArray{24, 32}},
                                              {"minimumInspectionLevel", 0.5}});
        if (!fixture.check(itemDatabase && descriptor, "resolve scan tool descriptor"))
            return;
        auto item = (*itemDatabase)->item(*descriptor);
        if (!fixture.check(item && *item, "create scan tool"))
            return;
        auto scanner = as<InspectionTool>(*item);
        if (!fixture.check(bool(scanner), "item is an inspection tool"))
            return;
        auto inventory = player.inventory();
        inventory->set_essential_item(EssentialItem::InspectionTool, std::move(*item));
        if (!fixture.check(bool(inventory->select_action_bar_location(
                               EssentialItem::InspectionTool)),
                           "select scanner"))
            return;
        player.aim({1030, 1024});

        auto objectDatabase = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(bool(objectDatabase), "load scan probe object assets"))
            return;
        StringList const names{"shared-scan-name", "middle-scan-name", "shared-scan-name"};
        StringList const messages{"first scan", "middle scan", "tail scan"};
        std::array<EntityId, 3> ids{};
        std::array<Vec2F, 3> aims{};
        auto removeProbes = make_scope_exit([&] {
            for (auto id : ids)
                if (id != NULL_ENTITY_ID)
                    fixture.check(bool(world.remove_entity(id, false)), "remove scan probe");
        });
        Vec2I const firstProbe(1027, 1024);
        if (!fixture.check(bool(world.generate_region(
                               RectI::with_size(firstProbe - Vec2I(4, 4), {17, 8}))),
                           "generate scan probe region"))
            return;
        for (int x = -2; x <= 9; ++x) {
            auto floor = world.modify_server_tile(firstProbe + Vec2I(x, -1));
            if (!fixture.check(floor && *floor, "load support tile under scan probe"))
                return;
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        for (std::size_t i = 0; i < ids.size(); ++i) {
            auto probe = (*objectDatabase)
                             ->create_object("woodenchair",
                                             JsonObject{{"inspectionLogName", names[i]},
                                                        {"inspectionDescription", messages[i]}});
            if (!fixture.check(probe && *probe, "create scan probe") ||
                !fixture.check(bool((*probe)->set_tile_position(firstProbe +
                                                                Vec2I(3 * static_cast<int>(i), 0))),
                               "position scan probe") ||
                !fixture.check(bool(world.add_entity(*probe)), "insert scan probe"))
                return;
            ids[i] = (*probe)->entity_id();
            if (!fixture.check(!(*probe)->spaces().empty(),
                               "scan probe has an occupied tile to aim at"))
                return;
            aims[i] = center_of_tile((*probe)->tile_position() + (*probe)->spaces()[0]);
        }

        auto arc =
            QuestArcDescriptor::from_json(**root,
                                          JsonObject{
                                              {"quests",
                                               JsonArray{
                                                   JsonObject{{"questId", "zz-scan"},
                                                              {"templateId", "zz-scan"},
                                                              {"parameters", JsonObject{}}}}}});
        if (!fixture.check(bool(arc), arc ? "decode scan quest arc" : arc.error().what()))
            return;
        auto offer = [&]() -> std::expected<void, StarException> {
            auto quest = Quest::create(**root, *arc, 0, player);
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            return player.quest_manager()->offer(*quest);
        };
        auto offered = offer();
        if (!fixture.check(bool(offered), offered ? "offer scan quest" : offered.error().what()))
            return;
        player.set_generic_property("zzScanFail", ids[1]);
        std::uint64_t step = 0;
        auto tick = [&] { return player.update(1.0f / 60, ++step); };
        auto warm = tick();
        if (!fixture.check(bool(warm), warm ? "tick to equip scanner" : warm.error().what()) ||
            !fixture.check(player.inspecting() && scanner->initialized(),
                           "scanner is attached to player"))
            return;
        for (auto const& aim : aims) {
            player.aim(aim);
            auto fire = scanner->update(1.0f / 60, FireMode::Primary, false, {});
            if (!fixture.check(bool(fire), fire ? "fire at scan probe" : fire.error().what()) ||
                !fixture.check(bool(scanner->update(1.0f / 60, FireMode::None, false, {})),
                               "release scanner fire edge"))
                return;
        }
        auto staged = tick();
        if (!fixture.check(bool(staged),
                           staged ? "stage three scans in player tick" : staged.error().what()) ||
            !fixture.check(player.pull_pending_chat_actions().empty(),
                           "staging does not immediately publish chat"))
            return;

        // The player, not the item, owns the suffix when a native error escapes Lua.
        if (!fixture.check(bool(inventory->select_action_bar_location({})),
                           "holster scanner before delivery"))
            return;
        class ScanLogSink final : public LogSink {
        public:
            ScanLogSink() {
                set_level(LogLevel::Info);
            }
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Info && message.contains("scan delivery midpoint"))
                    return std::unexpected(StarException("scan quest sink unavailable"));
                return {};
            }
        };
        auto failed = [&] {
            auto sink = std::make_shared<ScanLogSink>();
            auto& logger = (*root)->logger();
            logger.add_sink(sink);
            auto removeSink = make_scope_exit([&] { logger.remove_sink(sink); });
            testing::TestPartResultArray errors;
            testing::ScopedFakeTestPartResultReporter
                suppressExpectedErrors(testing::ScopedFakeTestPartResultReporter::
                                           INTERCEPT_ONLY_CURRENT_THREAD,
                                       &errors);
            return tick();
        }();
        if (!fixture.check(!failed, "tick must surface the middle quest delivery failure"))
            return;
        fixture
            .check(std::string_view(failed.error().what()).contains("scan quest sink unavailable"),
                   failed.error().what());
        fixture.check(!player.inspecting(), "player no longer holds an inspection tool");
        fixture.check(!scanner->initialized(), "scanner has been detached");
        fixture.check(player.log().has_scanned_object(names[0]), "first scan reached the log");
        fixture.check(!player.log().has_scanned_object(names[1]),
                      "unacknowledged middle scan is not yet logged");
        fixture.check(player.get_generic_property("zzScanSeen") ==
                          Json(JsonArray{JsonArray{names[0], ids[0]}}),
                      "only the first quest event completed");
        auto checkChat = [&](StringList const& expected) {
            auto actions = player.pull_pending_chat_actions();
            if (!fixture.check(actions.size() == expected.size(),
                               "chat published exactly the expected batch segment"))
                return;
            for (std::size_t i = 0; i < actions.size(); ++i) {
                if (!fixture.check(std::holds_alternative<SayChatAction>(actions[i]),
                                   "scan output is a say action"))
                    return;
                auto const& say = std::get<SayChatAction>(actions[i]);
                fixture.check(say.text == expected[i],
                              "chat preserves scan order and message text");
                fixture.check(say.entity == player.entity_id(), "scan speaker is the player");
                fixture.check(say.config ==
                                  JsonObject{
                                      {"message",
                                       JsonObject{{"context", JsonObject{{"mode", "RadioMessage"}}},
                                                  {"fromConnection", world.connection()},
                                                  {"text", expected[i]}}}},
                              "scan preserves legacy chat payload");
            }
        };
        checkChat({messages[0]});

        // A failed Lua session is retired. A replacement quest receives the retry.
        offered = offer();
        if (!fixture.check(bool(offered),
                           offered ? "replace retired scan quest" : offered.error().what()))
            return;
        auto retried = tick();
        if (!fixture.check(bool(retried), retried ? "retry scan delivery" : retried.error().what()))
            return;
        fixture.check(player.get_generic_property("zzScanSeen") ==
                          Json(JsonArray{JsonArray{names[0], ids[0]}, JsonArray{names[1], ids[1]},
                                         JsonArray{names[2], ids[2]}}),
                      "middle and duplicate-name tail events complete without replaying the first");
        fixture.check(player.log().has_scanned_object(names[1]),
                      "acknowledged middle scan reached the log");
        checkChat({messages[1], messages[2]});
        auto idle = tick();
        if (!fixture.check(bool(idle), idle ? "tick after draining scans" : idle.error().what()))
            return;
        checkChat({});
    });

const GameTestRegistration SCAN_CHAT_RETRY(
    "PlayerScanDelivery", "ChatFailureRetriesOnlyUnacknowledgedStages", [](GameTest& fixture) {
        using ScanEvent = InspectionTool::ScanEvent;
        InspectionDelivery delivery;
        delivery.append({{"first", ScanEvent{"shared", 1}},
                         {"middle", ScanEvent{"shared", 2}},
                         {"tail", std::nullopt}});
        List<EntityId> events;
        StringList recorded;
        StringList attemptedChat;
        StringList publishedChat;
        auto dispatch = [&](ScanEvent const& event) -> std::expected<void, StarException> {
            events.push_back(event.entityId);
            return {};
        };
        auto record = [&](String const& name) { recorded.push_back(name); };
        bool failChat = true;
        auto chat = [&](String const& message) -> std::expected<void, StarException> {
            attemptedChat.push_back(message);
            if (message == "middle" && std::exchange(failChat, false)) {
                auto nested =
                    delivery.deliver(dispatch, record,
                                     [](String const&) -> std::expected<void, StarException> {
                                         return std::unexpected(
                                             StarException("recursive delivery must not run"));
                                     });
                fixture.check(nested == true, "nested delivery leaves the in-flight result alone");
                return std::unexpected(StarException("chat publication failed"));
            }
            publishedChat.push_back(message);
            return {};
        };

        auto failed = delivery.deliver(dispatch, record, chat);
        if (!fixture.check(!failed, "delivery must surface the middle chat failure"))
            return;
        fixture.check(std::string_view(failed.error().what()).contains("chat publication failed"),
                      failed.error().what());
        fixture.check(events == List<EntityId>{1, 2},
                      "two distinct same-name scans reach the quest before chat fails");
        fixture.check(recorded == StringList{"shared", "shared"},
                      "both quest acknowledgements reached the log consumer");
        fixture.check(publishedChat == StringList{"first"}, "only the first chat completed");

        fixture.check(delivery.deliver(dispatch, record, chat) == true,
                      "retry finishes the retained suffix");
        fixture.check(events == List<EntityId>{1, 2},
                      "retry sends neither acknowledged quest events nor a chat-only event");
        fixture.check(recorded == StringList{"shared", "shared"},
                      "retry does not repeat acknowledged log commits");
        fixture.check(attemptedChat == StringList{"first", "middle", "middle", "tail"},
                      "retry starts at failed chat and preserves FIFO");
        fixture.check(publishedChat == StringList{"first", "middle", "tail"},
                      "each chat publishes exactly once");
        fixture.check(delivery.deliver(dispatch, record, chat) == true, "empty delivery succeeds");
        fixture.check(publishedChat.size() == 3, "drained batch does not publish again");

        delivery.append({{"old world", ScanEvent{"retired", 2}}, {"old suffix"}});
        auto retire = [&](ScanEvent const&) -> std::expected<void, StarException> {
            delivery.clear();
            delivery.append({{"new world", ScanEvent{"fresh", 2}}});
            return {};
        };
        fixture.check(delivery.deliver(retire, record, chat) == false,
                      "retiring the world terminates in-flight delivery");
        fixture.check(recorded.size() == 2, "retired event never reaches the log");
        fixture.check(publishedChat.size() == 3, "retired batch never publishes chat");
        fixture.check(delivery.deliver(dispatch, record, chat) == true,
                      "new world can deliver on the same queue");
        fixture.check(recorded == StringList{"shared", "shared", "fresh"},
                      "new world gets only its own log entry");
        fixture.check(publishedChat == StringList{"first", "middle", "tail", "new world"},
                      "new world gets only its own chat");
    });
}  // namespace

const GameTestRegistration HANDHELD_LIGHT_UNITS(
    "LightSourceTest", "EquippedToolsKeepTheirAuthoredOffsetUnits", [](GameTest& fixture) {
        PlayerWorldContext setup;
        auto& root = fixture.root();
        if (!fixture.check(bool(setup.init(root)), "initialize player world"))
            return;
        auto& player = *setup.player;
        if (!fixture.check(bool(player.move_to(Vec2F(100, 100))), "position player"))
            return;
        player.aim(player.position() + Vec2F(20, 0));
        auto tools = ToolUser::create(root);
        if (!fixture.check(tools && (*tools)->init(player), "initialize tool hands"))
            return;
        auto cleanup =
            make_scope_exit([&] { fixture.check(bool((*tools)->uninit()), "release tool hands"); });
        auto database = root.content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load item database"))
            return;

        using ToolScale = std::pair<std::string_view, float>;
        for (auto const& [name, unitsPerTile] :
             {ToolScale{"flashlight", TILE_PIXELS}, ToolScale{"scanmode", 1.f}}) {
            auto descriptor = ItemDescriptor::create(name, 1,
                                                     JsonObject{{"handPosition", JsonArray{1, 2}},
                                                                {"lightPosition", JsonArray{5, 3}},
                                                                {"beamLevel", .75},
                                                                {"beamAmbience", .125}});
            if (!fixture.check(bool(descriptor), "create tool descriptor"))
                return;
            auto item = (*database)->item(*descriptor);
            if (!fixture.check(item && (*tools)->set_items(*item, {}), "equip tool"))
                return;
            List<LightSource> lights;
            if (!fixture.check(bool((*tools)->append_light_sources(lights)) && lights.size() == 1,
                               name))
                return;
            auto expectedHand = player.hand_position(ToolHand::Primary, Vec2F(4, 1) / unitsPerTile);
            if (!fixture.check(bool(expectedHand), "resolve hand anchor"))
                return;
            auto const& light = lights.front();
            fixture.check(light.position == player.position() + *expectedHand, name);
            fixture.check(light.type == LightType::Point && light.pointBeam == .75f &&
                              light.beamAmbience == .125f && light.beamAngle == 0.f,
                          "keep authored beam and aim");
        }
    });

const GameTestRegistration SELF_DAMAGE_HISTORY(
    "StatusControllerTest", "SelfDamageRecordedOnceForObserversAndPendingDelivery",
    [](GameTest& fixture) {
        PlayerWorldContext setup;
        auto initialized = setup.init(fixture.root());
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& player = *setup.player;
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_status_controller_callbacks(player.status_controller());
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("status", *callbacks));
        ASSERT_TRUE(context->set_path("player_id", player.entity_id()));

        // Use the same request as the primary player script's fall-damage path.
        auto observed = context->eval<Json>(R"LUA(
      local _, before = status.damageTakenSince()
      local _, hits_before = status.inflictedHitsSince()
      local _, dealt_before = status.inflictedDamageSince()
      status.applySelfDamageRequest({
        damageType = "IgnoresDef", damage = 1, damageSourceKind = "falling", sourceEntityId = player_id
      })
      local events, after = status.damageTakenSince(before)
      assert(#events == 1 and after == before + 1)
      local unseen, cursor = status.damageTakenSince(after)
      assert(#unseen == 0 and cursor == after)
      local hits, hits_after = status.inflictedHitsSince(hits_before)
      local dealt, dealt_after = status.inflictedDamageSince(dealt_before)
      assert(#hits == 0 and hits_after == hits_before and #dealt == 0 and dealt_after == dealt_before)
      return events[1]
    )LUA");
        ASSERT_TRUE(observed) << observed.error().what();
        EXPECT_EQ(observed->get<std::int64_t>("targetEntityId"), player.entity_id());
        EXPECT_EQ(observed->get<String>("damageSourceKind"), "falling");
        auto pending = player.self_damage_notifications();
        ASSERT_TRUE(pending) << pending.error().what();
        ASSERT_EQ(pending->size(), 1u);
        EXPECT_EQ(pending->front().to_json(), *observed);
        auto drained = player.self_damage_notifications();
        ASSERT_TRUE(drained) << drained.error().what();
        EXPECT_TRUE(drained->empty());

        auto request = DamageRequest::create(JsonObject{{"damage", 3}});
        ASSERT_TRUE(request) << request.error().what();
        ASSERT_TRUE(player.hit_other(41, *request));
        ASSERT_TRUE(player.hit_other(42, *request));
        ASSERT_TRUE(player.damaged_other(pending->front()));
        auto inflicted = context->eval<Json>(R"LUA(
      local hits, cursor = status.inflictedHitsSince()
      assert(#hits == 2 and hits[1].targetEntityId == 41 and hits[2].targetEntityId == 42)
      assert(hits[1].damage == 3 and hits[2].hitType == "Hit")
      local unseen, next_cursor = status.inflictedHitsSince(cursor)
      assert(#unseen == 0 and next_cursor == cursor)
      local events, after = status.inflictedDamageSince()
      assert(#events == 1 and #status.inflictedDamageSince(after) == 0)
      return events[1]
    )LUA");
        ASSERT_TRUE(inflicted) << inflicted.error().what();
        EXPECT_EQ(*inflicted, *observed);
    });

const GameTestRegistration STATUS_PARENT_DIRECTIVES(
    "StatusControllerTest", "ParentDirectivesPublishAtTickEndAcrossReentrantReplacement",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private effect directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove effect directory"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create effect overlay"))
            return;
        if (!fixture.check(bool(
                               File::write_file(String(R"({
      "name": "directive-probe", "defaultDuration": 10, "scripts": ["/directive-probe.lua"]
    })"),
                                                File::relative_to(overlay,
                                                                  "directive-probe.statuseffect"))),
                           "write directive effect"))
            return;
        if (!fixture.check(bool(
                               File::write_file(String(R"LUA(
      function init()
        local replacement = status.statusProperty("directiveReplacement", false)
        effect.setParentDirectives(replacement and "?saturation=30" or "?brightness=20")
        message.setHandler("directiveEdit", function(_, _, text)
          effect.setParentDirectives(text)
          return true
        end)
        message.setHandler("directiveReplace", function() replace_on_update = true end)
      end

      function update()
        if not replace_on_update then return end
        status.removeEphemeralEffect(effect.name())
        effect.setParentDirectives("?hueshift=99")
        status.setStatusProperty("detachedDirectiveCallbackReturned", true)
      end

      function onExpire()
        if not replace_on_update then return end
        status.setStatusProperty("directiveReplacement", true)
        status.addEphemeralEffect(effect.name())
      end
    )LUA"),
                                                File::relative_to(overlay, "directive-probe.lua"))),
                           "write directive effect callbacks"))
            return;
        auto root = headless_player_root(fixture, *directory);
        if (!fixture.check(bool(root), root ? "open effect assets" : root.error().what()))
            return;
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        if (!fixture.check(bool(entered),
                           entered ? "initialize master player" : entered.error().what()))
            return;
        auto created =
            StatusController::create(**root,
                                     JsonObject{{"minimumLiquidStatusEffectPercentage", 1},
                                                {"appliesEnvironmentStatusEffects", false},
                                                {"appliesWeatherStatusEffects", false},
                                                {"environmentStatusEffectUpdateTimer", 100}});
        if (!fixture.check(bool(created),
                           created ? "create status controller" : created.error().what()))
            return;
        auto& status = **created;
        auto initialized = status.init(*setup.player, setup.player->movement_controller());
        if (!fixture.check(bool(initialized), initialized ? "initialize status controller"
                                                          : initialized.error().what()))
            return;
        auto stop = make_scope_exit(
            [&] { fixture.check(bool(status.uninit()), "uninitialize status controller"); });
        auto tick = [&] {
            auto updated = status.tick_master(.1f);
            return fixture.check(bool(updated),
                                 updated ? "tick master status" : updated.error().what());
        };
        auto published = [&](std::string_view expected, std::string_view message) {
            return fixture.check(status.parent_directives().to_string() == expected, message);
        };

        if (!tick() || !published("", "initial tick publishes no directives"))
            return;
        status.set_primary_directives("?hueshift=10");
        if (!published("", "primary mutation remains unpublished before tick") || !tick() ||
            !published("?hueshift=10", "tick publishes primary directives"))
            return;
        if (!fixture.check(bool(status.add_ephemeral_effect({"directive-probe", {}})),
                           "add effect") ||
            !published("?hueshift=10",
                       "initial effect directives remain unpublished before tick") ||
            !tick() ||
            !published("?hueshift=10?brightness=20", "primary directives precede the effect"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveEdit", true,
                                                       JsonArray{"?brightness=40"})),
                           "mutate effect directives") ||
            !published("?hueshift=10?brightness=20",
                       "effect mutation remains unpublished before tick") ||
            !tick() ||
            !published("?hueshift=10?brightness=40", "tick publishes changed effect directives"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveEdit", true)),
                           "clear effect directives with nil") ||
            !published("?hueshift=10?brightness=40", "clearing remains unpublished before tick") ||
            !tick() || !published("?hueshift=10", "tick publishes cleared effect directives"))
            return;
        if (!fixture.check(bool(status.receive_message("directiveReplace", true)),
                           "arm reentrant replacement during update") ||
            !tick() ||
            !fixture.check(status.status_property("detachedDirectiveCallbackReturned") ==
                               Json(true),
                           "detached callback finished") ||
            !published("?hueshift=10?saturation=30",
                       "tick publishes the replacement, not the detached effect's last write"))
            return;
        auto removed = status.remove_ephemeral_effect("directive-probe");
        if (!fixture.check(removed && *removed, "remove replacement") ||
            !published("?hueshift=10?saturation=30", "removal remains unpublished before tick") ||
            !tick())
            return;
        published("?hueshift=10", "tick removes the detached effect's directives");
    });

const GameTestRegistration
    ARMOR_RETRY("ArmorWearerTest", "BadLegacyCosmeticCanRetrySameRevision", [](GameTest& fixture) {
        PlayerWorldContext setup;
        if (!fixture.check(bool(setup.init(fixture.root())), "create player world"))
            return;
        auto& sender = *setup.player;
        NetCompatibilityRules rules(LEGACY_VERSION);
        auto initial = sender.net_store(rules);
        if (!fixture.check(bool(initial), "serialize master"))
            return;
        auto replica = setup.factory->net_load_player(*initial, rules);
        if (!fixture.check(replica && (*replica)->init(*setup.world, 101, EntityMode::Slave),
                           "initialize legacy replica"))
            return;
        auto cleanup =
            make_scope_exit([&] { fixture.check(bool((*replica)->uninit()), "release replica"); });
        std::uint64_t cursor = 0;
        auto sync = [&]() -> std::expected<void, StarException> {
            auto packet = sender.write_net_state(cursor, rules);
            if (!packet)
                return std::unexpected(std::move(packet.error()));
            cursor = packet->second;
            return (*replica)->read_net_state(packet->first, 0, rules);
        };
        auto database = fixture.root().content().get<ItemDatabase>();
        if (!fixture.check(bool(database), "load catalog"))
            return;
        String armor;
        for (auto const& name : (*database)->all_items()) {
            if ((*database)->item_type(name) == ItemType::HeadArmor) {
                armor = name;
                break;
            }
        }
        if (!fixture.check(!armor.empty(), "find real head armor"))
            return;
        auto descriptor = ItemDescriptor::create(armor);
        if (!fixture.check(bool(descriptor), "create armor descriptor"))
            return;
        auto item = (*database)->item(*descriptor);
        if (!fixture.check(item && *item, "instantiate head armor"))
            return;
        auto stored = (*database)->disk_store(*item);
        if (!fixture.check(stored && sender.set_secret_property("armorWearer.replicating", true) &&
                               sender.set_secret_property("armorWearer.cosmetic1.version", 1) &&
                               sender.set_secret_property("armorWearer.cosmetic1.data", *stored) &&
                               sync(),
                           "apply first cosmetic packet"))
            return;
        auto readSlot = [&] { return (*replica)->inventory()->items_at(EquipmentSlot::Cosmetic1); };
        auto previous = readSlot();
        if (!fixture.check(previous && *previous, "replica received armor"))
            return;
        if (!fixture.check(sender.set_secret_property("armorWearer.cosmetic1.version", 2) &&
                               sender.set_secret_property("armorWearer.cosmetic1.data",
                                                          JsonObject{{"bad", true}}),
                           "set bad save"))
            return;
        fixture.check(!sync(), "bad cosmetic save rejected");
        fixture.check(readSlot() == *previous, "bad save preserves previous cosmetic");
        if (!fixture.check(sender.set_secret_property("armorWearer.cosmetic1.data", Json()) &&
                               sync(),
                           "retry same revision"))
            return;
        fixture.check(readSlot() == nullptr, "corrected revision clears cosmetic");
    });

const GameTestRegistration PLAYER_LOUNGE_COSMETICS(
    "HumanoidRenderTest", "PlayerLoungeCosmeticsRestoreAndKeepEmitting", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create an isolated lounge asset directory"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove lounge assets"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directory(overlay)), "create lounge asset overlay"))
            return;
        // The headless WorldServer has no input callbacks for generic client scripts.
        if (!fixture.check(bool(
                               File::write_file(String(R"([
          {"op":"replace","path":"/genericScriptContexts","value":{}}
        ])"),
                                                File::relative_to(overlay, "player.config.patch"))),
                           "exclude client scripts from lounge fixture"))
            return;
        // The Protectorate tutorial automatically seats the player in the nearest chair.
        auto quests = File::relative_to(overlay, "quests");
        if (!fixture.check(bool(File::create_directory(quests)) &&
                               File::write_file(String(R"([
            {"op":"replace","path":"/initialquests/human","value":[]}
          ])"),
                                                File::relative_to(quests, "quests.config.patch")),
                           "exclude the auto-seating tutorial"))
            return;
        if (!fixture.check(bool(File::write_file(String(R"({
          "kind":"player-lounge-probe",
          "definition":{"duration":0.001,"particles":[["player-lounge-probe"]],
                        "start":{"particles":[["player-lounge-probe"]]}}
        })"),
                                                 File::relative_to(overlay,
                                                                   "lounge.effectsource"))) &&
                               File::write_file(String(R"({
          "kind":"player-lounge-probe","definition":{"type":"text","text":"player-lounge-probe"}
        })"),
                                                File::relative_to(overlay, "lounge.particle")),
                           "write a looping lounge effect"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), root ? "create lounge root" : root.error().what()))
            return;

        Vec2I firstSeat(1024, 1024);
        PlayerWorldContext setup;
        auto initialized = setup.init(**root, Vec2F(firstSeat) + Vec2F(0, 2));
        if (!fixture.check(bool(initialized),
                           initialized ? "initialize player" : initialized.error().what()))
            return;
        auto& player = *setup.player;
        auto& world = *setup.world;
        if (!fixture.check(bool(world.generate_region(
                               RectI::with_size(firstSeat - Vec2I(4, 4), {24, 16}))),
                           "generate chair region"))
            return;
        for (int x = -2; x <= 14; ++x) {
            auto floor = world.modify_server_tile(firstSeat + Vec2I(x, -1));
            if (!fixture.check(floor && *floor, "load support tile under chair"))
                return;
            (*floor)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*floor)->get().update_collision(CollisionKind::Block);
        }
        auto items = (*root)->content().get<ItemDatabase>();
        auto objects = (*root)->content().get<ObjectDatabase>();
        if (!fixture.check(items && objects, "load armor and chair catalogs"))
            return;
        String const inventoryMarker = "lounge-inventory-head";
        String const overrideMarker = "lounge-override-head";
        auto descriptor = [](String const& marker) {
            return ItemDescriptor::create("apextier1head", 1,
                                          JsonObject{{"humanoidConfig",
                                                      JsonObject{{"deathParticles", marker}}},
                                                     {"hideInVanillaSlots", false},
                                                     {"bypassNude", true},
                                                     {"effectSources",
                                                      JsonArray{"player-lounge-probe"}}});
        };
        auto inventoryDescriptor = descriptor(inventoryMarker);
        auto overrideDescriptor = descriptor(overrideMarker);
        if (!fixture.check(inventoryDescriptor && overrideDescriptor,
                           "create cosmetic head descriptions"))
            return;
        auto inventoryArmor = (*items)->item(*inventoryDescriptor);
        if (!fixture.check(inventoryArmor && *inventoryArmor &&
                               player.inventory()->set_item(EquipmentSlot::HeadCosmetic,
                                                            *inventoryArmor) == true,
                           "equip the inventory cosmetic"))
            return;

        std::array<JsonObject, 4> overrides{{{{"head", overrideDescriptor->to_json()}},
                                             {},
                                             {{"unrelated", false}},
                                             {{"head", "apextier1chest"}}}};
        std::array<EntityId, overrides.size()> seats{};
        auto removeChairs = make_scope_exit([&] {
            for (auto id : seats)
                if (id != NULL_ENTITY_ID)
                    fixture.check(bool(world.remove_entity(id, false)), "remove test chair");
        });
        for (std::size_t i = 0; i != overrides.size(); ++i) {
            auto chair =
                (*objects)->create_object("woodenchair",
                                          JsonObject{{"sitArmorCosmeticOverrides",
                                                      std::move(overrides[i])},
                                                     {"sitEffectEmitters",
                                                      JsonArray{"player-lounge-probe"}},
                                                     {"sitStatusEffects",
                                                      JsonArray{JsonObject{{"stat", "loungeProbe"},
                                                                           {"amount", 2}}}}});
            if (!fixture.check(chair && *chair &&
                                   (*chair)->set_tile_position(firstSeat +
                                                               Vec2I(4 * static_cast<int>(i), 0)) &&
                                   world.add_entity(*chair),
                               "place a real loungeable chair"))
                return;
            seats[i] = (*chair)->entity_id();
        }

        struct Events : NullRenderCallback {
            unsigned particles = 0;
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (particle.string == "player-lounge-probe")
                    ++particles;
                return {};
            }
        } events;
        if (!fixture.check(bool(player.collect_render_events(events)),
                           "enable player effect collection"))
            return;
        std::uint64_t step = 0;
        auto tick = [&] {
            events.particles = 0;
            ++step;
            auto updated = player.update(1.f / 60, step);
            if (!fixture.check(bool(updated), updated ? "update player" : updated.error().what()))
                return false;
            auto collected = player.collect_render_events(events);
            return fixture.check(bool(collected),
                                 collected ? "collect player effects" : collected.error().what());
        };
        auto checkCosmetic = [&](std::string_view phase, EntityId seat, String const& marker) {
            auto anchor = player.lounging_in();
            EntityId actualSeat = anchor ? anchor->entityId : NULL_ENTITY_ID;
            if (!fixture.check(actualSeat == seat,
                               std::format("{}: expected seat {}, anchored to {}", phase, seat,
                                           actualSeat)))
                return false;
            auto equipped = player.inventory()->equipment(EquipmentSlot::HeadCosmetic);
            auto presented = player.humanoid()->default_death_particles();
            return fixture.check(equipped &&
                                     equipped->descriptor() == (*inventoryArmor)->descriptor(),
                                 "lounge must not replace the inventory cosmetic") &&
                   fixture.check(presented == marker,
                                 std::format("{}: tick {}, seat {}: expected '{}', presented '{}'; "
                                             "seat stat={}, particles={}",
                                             phase, step, actualSeat, marker.utf8(),
                                             presented.utf8(),
                                             player.status_controller().stat("loungeProbe"),
                                             events.particles));
        };
        auto sit = [&](std::string_view phase, EntityId seat, String const& marker) {
            if (!fixture.check(player.lounge(seat, 0) == true, "enter or switch to chair"))
                return false;
            for (unsigned i = 0; i != 2; ++i)
                if (!tick() || !checkCosmetic(phase, seat, marker) ||
                    !fixture.check(player.status_controller().stat("loungeProbe") == 2.f &&
                                       events.particles == 2,
                                   "submit seat and armor effects on every lounge tick"))
                    return false;
            return true;
        };

        if (!fixture.check(!player.lounging_in(), "begin standing before any gameplay tick"))
            return;
        if (!tick() || !checkCosmetic("standing", NULL_ENTITY_ID, inventoryMarker) ||
            !fixture.check(events.particles == 1, "emit equipped armor effect while standing"))
            return;
        constexpr std::array<std::string_view, 3> SWITCH_PHASES{"switch to empty",
                                                                "switch to unknown",
                                                                "switch to incompatible"};
        for (std::size_t i = 0; i != SWITCH_PHASES.size(); ++i)
            if (!sit("override", seats.front(), overrideMarker) ||
                !sit(SWITCH_PHASES[i], seats[i + 1], inventoryMarker))
                return;
        if (!sit("override before leaving", seats.front(), overrideMarker) ||
            !fixture.check(bool(player.stop_lounging()), "leave the override chair") || !tick() ||
            !checkCosmetic("leave override", NULL_ENTITY_ID, inventoryMarker) ||
            !fixture.check(player.status_controller().stat("loungeProbe") == 0.f,
                           "clear persistent lounge status on leave") ||
            !tick() || !tick())
            return;
        fixture.check(events.particles == 1,
                      "retire the seat emitter while keeping the restored armor emitter");
    });

const GameTestRegistration ARMOR_VISIBILITY_TRANSITIONS(
    "ArmorWearerTest", "CosmeticBoundsMaskingNudityAndConfigRetry", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        auto humanoid = Humanoid::create(root, *config);
        ASSERT_TRUE(humanoid);
        ASSERT_TRUE((*humanoid)->set_identity(HumanoidIdentity{}));
        auto owner = ArmorWearer::create(root);
        ASSERT_TRUE(owner);
        auto& wearer = **owner;
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        String name;
        for (auto const& candidate : (*database)->all_items()) {
            auto type = (*database)->item_type(candidate);
            ASSERT_TRUE(type);
            if (*type == ItemType::HeadArmor) {
                name = candidate;
                break;
            }
        }
        ASSERT_FALSE(name.empty());
        auto makeArmor = [&](JsonObject overrides) -> std::shared_ptr<ArmorItem> {
            auto descriptor = ItemDescriptor::create(name, 1, std::move(overrides));
            if (!descriptor)
                return {};
            auto item = (*database)->item(*descriptor);
            return item ? as<ArmorItem>(std::move(*item)) : std::shared_ptr<ArmorItem>{};
        };
        auto base = (*humanoid)->default_movement_parameters();
        auto functional = makeArmor(
            {{"hideInVanillaSlots", false},
             {"bypassNude", false},
             {"humanoidConfig", JsonObject{{"movementParameters", JsonObject{{"armorProbe", 1}}},
                                           {"mouthOffset", JsonArray{8, 16}},
                                           {"deathParticles", "equipped-a"}}}});
        auto cosmetic =
            makeArmor({{"armorTypesToHide", JsonArray{"Head"}}, {"humanoidConfig", JsonObject{}}});
        ASSERT_TRUE(functional);
        ASSERT_TRUE(cosmetic);
        ASSERT_TRUE(wearer.set_item(0, functional));
        for (unsigned invalid : {12u, 248u, 255u})
            EXPECT_FALSE(wearer.set_cosmetic_item(invalid, cosmetic));
        EXPECT_EQ(wearer.item_descriptor(0), functional->descriptor());
        auto refresh = [&](bool nude = false) { return wearer.setup_humanoid(**humanoid, nude); };
        ASSERT_EQ(refresh(), true);
        auto equipped = (*humanoid)->default_movement_parameters();
        ASSERT_NE(equipped, base);
        EXPECT_EQ(refresh(), false);
        for (unsigned relative : {0u, 11u}) {
            ASSERT_TRUE(wearer.set_cosmetic_item(relative, cosmetic));
            EXPECT_EQ(wearer.item_descriptor(8 + relative), cosmetic->descriptor());
            ASSERT_EQ(refresh(), true);
            EXPECT_EQ((*humanoid)->default_movement_parameters(), base);
            ASSERT_TRUE(wearer.set_cosmetic_item(relative, {}));
            ASSERT_EQ(refresh(), true);
            EXPECT_EQ((*humanoid)->default_movement_parameters(), equipped);
        }
        ASSERT_EQ(refresh(true), true);
        EXPECT_EQ((*humanoid)->default_movement_parameters(), base);
        ASSERT_EQ(refresh(), true);
        auto equippedConfig = (*humanoid)->humanoid_config(true);
        ASSERT_TRUE(equippedConfig);
        auto broken = makeArmor(
            {{"hideInVanillaSlots", false},
             {"humanoidConfig", JsonObject{{"mouthOffset", JsonArray{32, 48}},
                                           {"deathParticles", "rejected-b"},
                                           {"movementParameters", JsonObject{{"armorProbe", 2}}},
                                           {"headRotationCenter", JsonArray{1}}}}});
        ASSERT_TRUE(broken);
        ASSERT_TRUE(wearer.set_item(0, broken));
        for (unsigned attempt = 0; attempt != 2; ++attempt) {
            EXPECT_FALSE(refresh().has_value());
            EXPECT_EQ((*humanoid)->mouth_offset(true), Vec2F(1, 2));
            EXPECT_EQ((*humanoid)->default_death_particles(), "equipped-a");
            EXPECT_EQ((*humanoid)->humanoid_config(true), *equippedConfig);
            EXPECT_EQ((*humanoid)->default_movement_parameters(), equipped);
        }
        ASSERT_TRUE(wearer.set_item(0, functional));
        EXPECT_EQ(refresh(), false);
        ASSERT_TRUE(wearer.set_item(0, {}));
        EXPECT_EQ(refresh(), true);
        EXPECT_EQ((*humanoid)->default_movement_parameters(), base);

        // A parameter failure must not publish either its base config or its network map,
        // and a later successful base edit must still merge the previously accepted overlay.
        auto net = NetHumanoid::create(root);
        ASSERT_TRUE(net) << net.error().what();
        auto& wrapper = **net;
        auto& model = *wrapper.humanoid();
        JsonObject accepted{{"deathParticles", "base-a"},
                            {"playerMovementParameters", JsonObject{{"probe", 1}}}};
        ASSERT_TRUE(wrapper.set_humanoid_parameters(accepted));
        Json overlay = JsonObject{{"mouthOffset", JsonArray{16, -8}},
                                  {"movementParameters", JsonObject{{"armorProbe", 7}}}};
        ASSERT_EQ(model.load_config(overlay), true);
        auto acceptedBase = model.humanoid_config(false);
        auto acceptedConfig = model.humanoid_config(true);
        ASSERT_TRUE(acceptedBase);
        ASSERT_TRUE(acceptedConfig);
        auto acceptedMovement = model.default_movement_parameters();
        auto acceptedPlayerMovement = model.player_movement_parameters();
        JsonObject invalid{{"deathParticles", "base-b"},
                           {"playerMovementParameters", JsonObject{{"probe", 2}}},
                           {"headRotationCenter", JsonArray{1}}};
        for (unsigned attempt = 0; attempt != 2; ++attempt) {
            EXPECT_FALSE(wrapper.set_humanoid_parameters(invalid).has_value());
            EXPECT_EQ(wrapper.humanoid_parameters(), accepted);
            EXPECT_EQ(model.humanoid_config(false), *acceptedBase);
            EXPECT_EQ(model.humanoid_config(true), *acceptedConfig);
            EXPECT_EQ(model.default_death_particles(), "base-a");
            EXPECT_EQ(model.mouth_offset(true), Vec2F(2, -1));
            EXPECT_EQ(model.default_movement_parameters(), acceptedMovement);
            EXPECT_EQ(model.player_movement_parameters(), acceptedPlayerMovement);
        }
        ASSERT_TRUE(wrapper.set_humanoid_parameters({{"deathParticles", "base-c"}}));
        EXPECT_EQ(model.default_death_particles(), "base-c");
        EXPECT_EQ(model.mouth_offset(true), Vec2F(2, -1));
        EXPECT_EQ(model.default_movement_parameters(), acceptedMovement);
        EXPECT_EQ(model.load_config(overlay), false);
    });

const GameTestRegistration SLEEVE_LIGHTING(
    "HumanoidRenderTest", "BackSleeveRetainsArmorLightingWhileHolding", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        // Exercise the legacy humanoid path still used by species without an animator.
        auto legacy = config->erase("animation");
        ASSERT_TRUE(legacy);
        auto humanoid = Humanoid::create(fixture.root(), *legacy);
        ASSERT_TRUE(humanoid) << humanoid.error().what();
        HumanoidIdentity identity;
        ASSERT_TRUE((*humanoid)->set_identity(identity));
        auto database = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(database) << database.error().what();
        auto names = (*database)->all_items();
        std::sort(names.begin(), names.end());
        String chestName;
        for (auto const& name : names) {
            auto type = (*database)->item_type(name);
            ASSERT_TRUE(type);
            if (*type != ItemType::ChestArmor)
                continue;
            auto descriptor = ItemDescriptor::create(name, 1);
            ASSERT_TRUE(descriptor);
            auto item = (*database)->item(*descriptor);
            ASSERT_TRUE(item);
            auto chest = as_ref<ChestArmor>(**item);
            ASSERT_TRUE(chest);
            if (!chest->get().back_sleeve_frameset(identity.gender).empty()) {
                chestName = name;
                break;
            }
        }
        ASSERT_FALSE(chestName.empty());
        for (bool fullbright : {false, true}) {
            auto descriptor =
                ItemDescriptor::create(chestName, 1, JsonObject{{"fullbright", fullbright}});
            ASSERT_TRUE(descriptor);
            auto item = (*database)->item(*descriptor);
            ASSERT_TRUE(item);
            auto chest = as_ref<ChestArmor>(**item);
            ASSERT_TRUE(chest);
            ASSERT_EQ(chest->get().fullbright(), fullbright);
            ASSERT_TRUE((*humanoid)->set_wearable_from_chest(0, chest->get(), identity.gender));
            auto sleeve =
                AssetPath::split(chest->get().back_sleeve_frameset(identity.gender)).basePath;
            for (auto direction : {Direction::Left, Direction::Right}) {
                (*humanoid)->set_facing_direction(direction);
                for (bool holding : {false, true}) {
                    (*humanoid)->set_hand_parameters(ToolHand::Primary, holding, 0, 0, false, false,
                                                     false);
                    (*humanoid)->set_hand_parameters(ToolHand::Alt, holding, 0, 0, false, false,
                                                     false);
                    auto drawables = (*humanoid)->render();
                    ASSERT_TRUE(drawables) << drawables.error().what();
                    unsigned sleeves = 0;
                    for (auto const& drawable : *drawables) {
                        if (drawable.is_image() && drawable.image_part().image.basePath == sleeve) {
                            ++sleeves;
                            EXPECT_EQ(drawable.fullbright, fullbright)
                                << "holding=" << holding << ", armor fullbright=" << fullbright;
                        }
                    }
                    EXPECT_EQ(sleeves, 1u);
                }
            }
        }
    });

const GameTestRegistration PLAYER_TECH_DRAWABLE_LAYERS(
    "HumanoidRenderTest", "PlayerKeepsTechDrawableLayersAndAnimatorOrder", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto writeAsset = [&](String const& name, String const& source) {
            return File::write_file(source, File::relative_to(overlay, name));
        };
        Buffer png;
        ASSERT_TRUE(Image::filled(Vec2U(56, 8), {255, 255, 255, 255})
                        .write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "tech-layer-probe.png")));
        ASSERT_TRUE(writeAsset("tech-layer-probe.frames", R"({
          "frameGrid":{"size":[8,8],"dimensions":[7,1],"names":[
            ["a-back-low","a-back-high","a-zero","a-front-0","a-front-1","b-back","b-front"]
          ]}
        })"));
        ASSERT_TRUE(writeAsset("tech-layer-a.animation", R"({
          "version":1,
          "animatedParts":{
            "stateTypes":{"pose":{"default":"on","states":{"on":{"frames":2,"cycle":0.025}}}},
            "parts":{
              "backHigh":{"properties":{"image":"tech-layer-probe.png:a-back-high","zLevel":-1}},
              "backLow":{"properties":{"image":"tech-layer-probe.png:a-back-low","zLevel":-2}},
              "zero":{"properties":{"image":"tech-layer-probe.png:a-zero","zLevel":0}},
              "front":{
                "properties":{"image":"tech-layer-probe.png:a-front-<frameIndex>","zLevel":4},
                "partStates":{"pose":{"on":{}}}
              }
            }
          }
        })"));
        ASSERT_TRUE(writeAsset("tech-layer-b.animation", R"({
          "animatedParts":{"parts":{
            "back":{"properties":{"image":"tech-layer-probe.png:b-back","zLevel":-10}},
            "front":{"properties":{"image":"tech-layer-probe.png:b-front","zLevel":1}}
          }}
        })"));
        ASSERT_TRUE(writeAsset("tech-layer-bad.animation", R"({
          "animatedParts":{"parts":{
            "bad":{"properties":{"image":"tech-layer-probe.png:b-front","zLevel":"invalid"}}
          }}
        })"));
        ASSERT_TRUE(writeAsset("tech-layer-a.lua", R"LUA(
          function init()
            message.setHandler("techLayerProbeHideParent", function(_, _, hidden)
              tech.setParentHidden(hidden)
              return true
            end)
          end
        )LUA"));
        ASSERT_TRUE(writeAsset("tech-layer-bad.lua", R"LUA(
          function init()
            message.setHandler("techLayerProbeShowBad", function()
              tech.setVisible(true)
              return true
            end)
          end
        )LUA"));
        auto writeTech = [&](String const& name, String const& type, JsonArray scripts,
                             bool visible = true) {
            return Json(JsonObject{{"name", name},
                                   {"type", type},
                                   {"description", name},
                                   {"shortDescription", name},
                                   {"rarity", "common"},
                                   {"icon", "/tech-layer-probe.png:a-zero"},
                                   {"scripts", std::move(scripts)},
                                   {"animator", name + ".animation"},
                                   {"visible", visible}})
                .repr()
                .and_then([&](String const& source) { return writeAsset(name + ".tech", source); });
        };
        ASSERT_TRUE(writeTech("tech-layer-a", "Body", {"tech-layer-a.lua"}));
        ASSERT_TRUE(writeTech("tech-layer-b", "Head", {}));
        ASSERT_TRUE(writeTech("tech-layer-bad", "Legs", {"tech-layer-bad.lua"}, false));

        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        ASSERT_TRUE(entered) << entered.error().what();
        auto& player = *setup.player;
        auto equipped =
            player.override_tech(StringList{"tech-layer-a", "tech-layer-b", "tech-layer-bad"});
        ASSERT_TRUE(equipped) << equipped.error().what();
        constexpr float DT = 1.f / 60;
        auto firstTick = player.update(DT, 0);
        ASSERT_TRUE(firstTick) << firstTick.error().what();

        struct Sink final : NullRenderCallback {
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_drawable(Drawable drawable,
                                                            EntityRenderLayer) override {
                if (drawable.is_image()) {
                    auto const& path = drawable.image_part().image;
                    if (path.basePath == "/tech-layer-probe.png")
                        frames.push_back(path.subPath.value_or(String{}));
                    else if (path.basePath.utf8().starts_with("/humanoid/") &&
                             (frames.empty() || frames.back() != "rig"))
                        frames.push_back("rig");
                }
                return {};
            }
            StringList frames;
            float alpha = 1.f;
        } sink;
        auto render = [&](float alpha) {
            sink.frames.clear();
            sink.alpha = alpha;
            return player.render(sink);
        };
        // Preserve per-animator order, not global Z order; zero belongs in front.
        StringList expected{"a-back-low", "a-back-high", "b-back", "rig",
                            "a-zero",     "a-front-0",   "b-front"};
        auto before = render(0.f);
        ASSERT_TRUE(before) << before.error().what();
        EXPECT_EQ(sink.frames, expected);
        expected[5] = "a-front-1";
        auto current = render(1.f);
        ASSERT_TRUE(current) << current.error().what();
        EXPECT_EQ(sink.frames, expected);
        auto stable = render(1.f);
        ASSERT_TRUE(stable) << stable.error().what();
        EXPECT_EQ(sink.frames, expected);

        auto hideParent =
            player.receive_message(setup.world->connection(), "techLayerProbeHideParent", {true});
        ASSERT_TRUE(hideParent && *hideParent);
        auto hidden = render(1.f);
        ASSERT_TRUE(hidden) << hidden.error().what();
        EXPECT_EQ(sink.frames, (StringList{"a-back-low", "a-back-high", "b-back", "a-zero",
                                           "a-front-1", "b-front"}));

        auto showBad =
            player.receive_message(setup.world->connection(), "techLayerProbeShowBad", {});
        ASSERT_TRUE(showBad && *showBad);
        auto nextTick = player.update(DT, 1);
        ASSERT_TRUE(nextTick) << nextTick.error().what();
        auto failed = render(1.f);
        ASSERT_FALSE(failed);
        EXPECT_NE(std::string_view(failed.error().what()).find("Improper conversion to double"),
                  std::string_view::npos);
        EXPECT_TRUE(sink.frames.empty());

        ASSERT_TRUE(player.teleport_out());
        ASSERT_TRUE(player.is_teleporting());
        auto teleporting = render(1.f);
        ASSERT_TRUE(teleporting) << teleporting.error().what();
        EXPECT_TRUE(sink.frames.empty());
    });

const GameTestRegistration TRANSIENT_MOVEMENT_ANIMATION(
    "HumanoidRenderTest", "PlayerMovementRequestIsTransientRotatedAndNetworked",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
      {"op":"replace","path":"/genericScriptContexts","value":{"movementPoseFixture":"/pose.lua"}}
    ])"),
                                     File::relative_to(overlay, "player.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
      function update()
        local state = player.getProperty("poseFixture")
        if state then player.controlMovementState(state) end
        if player.getProperty("poseRevoke") then player.controlMovementState(nil) end
      end
      function postUpdate()
        if player.getProperty("poseLate") then player.controlMovementState("duck") end
      end
    )LUA"),
                                     File::relative_to(overlay, "pose.lua")));
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        auto initialized = setup.init(**root);
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters parameters;
        parameters.gravityEnabled = false;
        parameters.collisionEnabled = false;
        parameters.frictionEnabled = false;
        ASSERT_TRUE(movement.update_base_parameters(parameters));
        movement.set_position(Vec2F(1024, 1024));
        auto nativeCollisionPoly = movement.collision_poly();

        // The real Lua callback rejects other humanoid states, not just unknown
        // names, and accepts nil. No fixture implementation stands in for it.
        auto lua = LuaRoot::create(**root);
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context);
        auto callbacks = lua_bindings::make_player_callbacks(**root, player);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("player", *callbacks));
        auto valid = context->eval<bool>(R"LUA(
      for _, state in ipairs({"idle", "walk", "run", "jump", "fall", "duck"}) do
        assert(pcall(player.controlMovementState, state))
      end
      for _, state in ipairs({"swim", "crouch", "sit", "lay", "RUN", "invalid"}) do
        assert(not pcall(player.controlMovementState, state))
      end
      assert(pcall(player.controlMovementState, nil))
      return true
    )LUA");
        ASSERT_TRUE(valid) << valid.error().what();
        EXPECT_TRUE(*valid);

        std::uint64_t step = 0;
        constexpr float DT = 1.f / 60;
        auto tick = [&] { return player.update(DT, step++); };
        std::array rules{NetCompatibilityRules(LEGACY_VERSION),
                         NetCompatibilityRules(OPEN_PROTOCOL_VERSION)};
        std::array<std::shared_ptr<Player>, 2> remotes;
        std::array<std::uint64_t, 2> versions{};
        auto uninitRemotes = make_scope_exit([&] {
            for (auto const& remote : remotes)
                if (remote)
                    EXPECT_TRUE(remote->uninit());
        });
        for (std::size_t i = 0; i != remotes.size(); ++i) {
            auto store = player.net_store(rules[i]);
            ASSERT_TRUE(store);
            auto remote = setup.factory->net_load_player(*store, rules[i]);
            ASSERT_TRUE(remote) << remote.error().what();
            remotes[i] = *remote;
            ASSERT_TRUE(remotes[i]->init(*setup.world, 101 + i, EntityMode::Slave));
        }
        // This tests the actual legacy compatibility filter, not a custom animation
        // parameter or a new tech state. It is not a vanilla-executable smoke test.
        auto sync = [&](Humanoid::State state, Direction networkDirection, bool full = false) {
            for (std::size_t i = 0; i != remotes.size(); ++i) {
                SCOPED_TRACE(rules[i].version());
                auto packet = player.write_net_state(full ? 0 : versions[i], rules[i]);
                ASSERT_TRUE(packet);
                versions[i] = packet->second;
                ASSERT_TRUE(remotes[i]->read_net_state(packet->first, 0.f, rules[i]));
                ASSERT_TRUE(remotes[i]->update(DT, step));
                EXPECT_EQ(remotes[i]->humanoid()->state(), state);
                EXPECT_EQ(remotes[i]->humanoid()->facing_direction(),
                          player.humanoid()->facing_direction());
                EXPECT_EQ(remotes[i]->humanoid()->moving_backwards(),
                          player.humanoid()->moving_backwards());
                EXPECT_EQ(remotes[i]->movement_controller().moving_direction(), networkDirection);
                EXPECT_NEAR(remotes[i]->movement_controller().rotation(), movement.rotation(),
                            .011f);
                EXPECT_FALSE(remotes[i]->movement_controller().on_ground());
                EXPECT_FALSE(remotes[i]->movement_controller().crouching());
                EXPECT_EQ(remotes[i]->movement_controller().collision_poly(), nativeCollisionPoly);
                auto rendered = remotes[i]->humanoid()->render();
                ASSERT_TRUE(rendered) << rendered.error().what();
                EXPECT_FALSE(rendered->empty());
            }
        };
        std::array states{Humanoid::Idle, Humanoid::Walk, Humanoid::Run,
                          Humanoid::Jump, Humanoid::Fall, Humanoid::Duck};
        std::array<std::string_view, 6> names{"idle", "walk", "run", "jump", "fall", "duck"};
        auto nativeDirection = movement.moving_direction();
        for (float rotation : {0.f, std::numbers::pi_v<float> / 2, std::numbers::pi_v<float>,
                               -std::numbers::pi_v<float> / 2}) {
            movement.set_rotation(rotation);
            auto tangent = Vec2F::with_angle(rotation);
            for (std::size_t i = 0; i != states.size(); ++i) {
                player.set_generic_property("poseFixture", Json(String(names[i])));
                for (auto facing : {Direction::Left, Direction::Right}) {
                    for (auto direction : {Direction::Left, Direction::Right}) {
                        movement.control_face(facing);
                        movement.set_velocity(tangent *
                                              (direction == Direction::Left ? -14.f : 14.f));
                        ASSERT_TRUE(tick());
                        EXPECT_EQ(player.humanoid()->state(), states[i]);
                        EXPECT_EQ(player.humanoid()->facing_direction(), facing);
                        EXPECT_EQ(player.humanoid()->moving_backwards(), facing != direction);
                        EXPECT_EQ(movement.moving_direction(), nativeDirection);
                        EXPECT_FALSE(movement.on_ground());
                        EXPECT_TRUE(movement.zero_g());
                        EXPECT_FALSE(movement.crouching());
                        EXPECT_EQ(movement.collision_poly(), nativeCollisionPoly);
                        sync(states[i], direction);
                        // Exercise Duck both on the existing incremental stream and a
                        // complete legacy/current packet, without a new presentation field.
                        if (states[i] == Humanoid::Duck)
                            sync(states[i], direction, true);
                    }
                }
            }
        }

        // Native direction must keep updating underneath an active wire override.
        // In particular ceiling rightward motion has negative world-X velocity.
        movement.set_rotation(std::numbers::pi_v<float>);
        player.set_generic_property("poseFixture", "run");
        for (auto direction : {Direction::Right, Direction::Left}) {
            movement.control_move(direction);
            movement.control_face(Direction::Right);
            movement.set_velocity(Vec2F(-14.f, 0.f));
            ASSERT_TRUE(tick());
            EXPECT_EQ(movement.moving_direction(), direction);
            sync(Humanoid::Run, Direction::Right);
        }
        nativeDirection = movement.moving_direction();
        movement.set_velocity(Vec2F());
        ASSERT_TRUE(tick());
        EXPECT_FALSE(player.humanoid()->moving_backwards());
        sync(Humanoid::Run, player.humanoid()->facing_direction());
        player.set_generic_property("poseFixture", "duck");
        ASSERT_TRUE(tick());
        sync(Humanoid::Duck, player.humanoid()->facing_direction());

        player.set_generic_property("poseFixture", Json());
        ASSERT_TRUE(tick());
        EXPECT_EQ(player.humanoid()->state(), Humanoid::SwimIdle);
        EXPECT_EQ(movement.moving_direction(), nativeDirection);
        sync(Humanoid::SwimIdle, nativeDirection);
        player.set_generic_property("poseFixture", "duck");
        player.set_generic_property("poseRevoke", true);
        ASSERT_TRUE(tick());
        EXPECT_EQ(player.humanoid()->state(), Humanoid::SwimIdle);
        sync(Humanoid::SwimIdle, nativeDirection);
        player.set_generic_property("poseFixture", Json());
        player.set_generic_property("poseRevoke", false);
        player.set_generic_property("poseLate", true);
        ASSERT_TRUE(tick());
        ASSERT_TRUE(tick());
        EXPECT_EQ(player.humanoid()->state(), Humanoid::SwimIdle);
        sync(Humanoid::SwimIdle, nativeDirection);
        player.set_generic_property("poseLate", false);
        player.set_generic_property("poseFixture", "duck");
        ASSERT_TRUE(tick());
        player.set_generic_property("poseFixture", Json());
        ASSERT_TRUE(player.uninit());
        ASSERT_TRUE(player.init(*setup.world, 100, EntityMode::Master));
        ASSERT_TRUE(player.refresh_humanoid());
        ASSERT_TRUE(movement.update_base_parameters(parameters));
        ASSERT_TRUE(tick());
        EXPECT_EQ(player.humanoid()->state(), Humanoid::SwimIdle);
        sync(Humanoid::SwimIdle, movement.moving_direction());
        player.set_generic_property("poseFixture", "duck");
        movement.set_velocity(Vec2F());
        movement.control_face(Direction::Right);
        ASSERT_TRUE(tick());
        sync(Humanoid::Duck, Direction::Right);
        ASSERT_TRUE(player.teleport_out());
        // A higher-priority state can start between update and packet generation.
        for (std::size_t i = 0; i != remotes.size(); ++i) {
            auto packet = player.write_net_state(versions[i], rules[i]);
            ASSERT_TRUE(packet);
            versions[i] = packet->second;
            ASSERT_TRUE(remotes[i]->read_net_state(packet->first, 0.f, rules[i]));
            EXPECT_TRUE(remotes[i]->is_teleporting());
            EXPECT_EQ(remotes[i]->movement_controller().moving_direction(),
                      movement.moving_direction());
        }
        ASSERT_TRUE(tick());
        EXPECT_TRUE(player.is_teleporting());
        // Teleport freezes the previous humanoid cycle, but must send its native
        // teleport state and restore native movingDirection, not the request.
        sync(player.humanoid()->state(), movement.moving_direction());
        for (auto const& remote : remotes)
            EXPECT_TRUE(remote->is_teleporting());
        ASSERT_TRUE(player.teleport_abort());
        // Abort starts TeleportIn; it does not end teleportation immediately.
        // Finish its real configured timer before testing the independent death
        // transition, otherwise the native teleport freeze retains the old cycle.
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        auto abortTime = (*assets)->json("/player.config:teleportInTime");
        ASSERT_TRUE(abortTime);
        auto abortSeconds = abortTime->as<float>();
        ASSERT_TRUE(abortSeconds);
        auto abortTicks = static_cast<unsigned>(std::ceil(*abortSeconds / DT)) + 1;
        for (unsigned i = 0; i < abortTicks && player.is_teleporting(); ++i)
            ASSERT_TRUE(tick());
        ASSERT_FALSE(player.is_teleporting());
        ASSERT_EQ(player.humanoid()->state(), Humanoid::Duck);
        sync(Humanoid::Duck, Direction::Right);
        ASSERT_TRUE(player.kill());
        ASSERT_TRUE(player.is_dead());
        ASSERT_TRUE(tick());
        ASSERT_TRUE(player.is_dead());
        EXPECT_NE(player.humanoid()->state(), Humanoid::Duck);
        sync(player.humanoid()->state(), movement.moving_direction());
    });

const GameTestRegistration REFRESHED_MOVEMENT_CYCLES(
    "HumanoidRenderTest", "RefreshedRotatedWalkRunAdvanceVisibleFrames", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        auto legacy = config->erase("animation");
        ASSERT_TRUE(legacy);
        for (auto const& mode : {*legacy, *config}) {
            auto made = Humanoid::create(fixture.root(), mode);
            ASSERT_TRUE(made) << made.error().what();
            auto humanoid = *made;
            ASSERT_TRUE(humanoid->set_identity(HumanoidIdentity{}));
            for (auto state : {Humanoid::Walk, Humanoid::Run}) {
                for (float rotation : {std::numbers::pi_v<float> / 2, std::numbers::pi_v<float>}) {
                    humanoid->set_rotation(rotation);
                    for (bool backwards : {false, true}) {
                        ASSERT_TRUE(humanoid->set_moving_backwards(backwards));
                        std::set<String> frames;
                        for (int frame = 0; frame != 60; ++frame) {
                            ASSERT_TRUE(humanoid->set_state(state));
                            ASSERT_TRUE(humanoid->animate(1.f / 60, {}));
                            auto drawables = humanoid->render();
                            ASSERT_TRUE(drawables) << drawables.error().what();
                            String renderedFrames;
                            for (auto const& drawable : *drawables) {
                                if (drawable.is_image() && drawable.image_part().image.subPath)
                                    renderedFrames += AssetPath::join(drawable.image_part().image);
                            }
                            frames.insert(std::move(renderedFrames));
                        }
                        EXPECT_GT(frames.size(), 1u)
                            << "state=" << state << ", backwards=" << backwards;
                    }
                }
            }
        }
    });

const GameTestRegistration SEMANTIC_PART_SAMPLING(
    "HumanoidRenderTest", "PartSamplingWrapsAndResetsWithoutChangingLogicalFrames", [](GameTest&) {
        auto config = Json::parse(R"({
      "stateTypes":{"movement":{"default":"walk","states":{
        "walk":{"frames":2,"cycle":1,"mode":"loop"},
        "stop":{"frames":1,"cycle":1,"mode":"end"},
        "change":{"frames":2,"cycle":0.1,"mode":"transition","transition":"stop"}
      }}},
      "parts":{"body":{"partStates":{"movement":{"walk":{
        "properties":{"interpolated":true},
        "frameProperties":{"transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]]}
      }}}}}
    })");
        ASSERT_TRUE(config);
        auto parts = AnimatedPartSet::create(*config, 1);
        ASSERT_TRUE(parts);
        ASSERT_TRUE(parts->update(.4f));
        auto logical = parts->active_state("movement");
        ASSERT_TRUE(logical);
        EXPECT_FLOAT_EQ(logical->get().timer, .4f);
        AnimatedPartSet::Sample sample;
        parts->prepare_sample(sample, .5f);
        auto sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_FLOAT_EQ(sampled->get().timer, .2f);
        auto body = parts->active_part("body", sample);
        ASSERT_TRUE(body);
        EXPECT_NEAR(body->get().animation_affine_transform().transform_point(Vec2F{})[0], 3.2f,
                    1e-5f);
        logical = parts->active_state("movement");
        ASSERT_TRUE(logical);
        EXPECT_FLOAT_EQ(logical->get().timer, .4f);
        ASSERT_TRUE(parts->update(.5f));
        ASSERT_TRUE(parts->update(.2f));
        parts->prepare_sample(sample, .25f);
        sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_NEAR(sampled->get().timer, .95f, 1e-5f);
        parts->prepare_sample(sample, .75f);
        sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_NEAR(sampled->get().timer, .05f, 1e-5f);
        ASSERT_TRUE(parts->restart_state("movement"));
        parts->prepare_sample(sample, 0);
        sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_FLOAT_EQ(sampled->get().timer, 0);
        ASSERT_TRUE(parts->set_active_state("movement", "change"));
        ASSERT_TRUE(parts->update(.2f));
        parts->prepare_sample(sample, .5f);
        sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_EQ(sampled->get().stateName, "stop");
        EXPECT_FLOAT_EQ(sampled->get().timer, 0);
        ASSERT_TRUE(parts->set_active_state("movement", "walk", true, true));
        ASSERT_TRUE(parts->update(.4f));
        parts->prepare_sample(sample, .5f);
        sampled = parts->active_state("movement", sample);
        ASSERT_TRUE(sampled);
        EXPECT_EQ(sampled->get().frame, 1u);
        EXPECT_EQ(sampled->get().nextFrame, 0u);
        EXPECT_NEAR(sampled->get().frameProgress, .4f, 1e-5f);
    });

const GameTestRegistration
    ADDITIVE_PART_SAMPLING("HumanoidRenderTest",
                           "AdditivePartSamplingKeepsIndependentVisualAndLogicalPoses",
                           [](GameTest&) {
                               auto config = Json::parse(R"({
      "stateTypes":{"movement":{"states":{"walk":{"frames":2,"cycle":1,"mode":"loop"}}}},
      "parts":{"body":{"partStates":{"movement":{"walk":{
        "properties":{"interpolated":true},
        "frameProperties":{"transforms":[[["translate",[0,0]]],[["translate",[8,0]]]]}
      }}}}}
    })");
                               ASSERT_TRUE(config);
                               auto parts = AnimatedPartSet::create(*config, 1);
                               ASSERT_TRUE(parts);
                               AnimatedPartSet::Sample early;
                               AnimatedPartSet::Sample late;
                               auto check = [](auto const& result, float x) {
                                   ASSERT_TRUE(result) << result.error().what();
                                   EXPECT_NEAR(result->get().xTranslationAnimation, x, 1e-5f);
                               };
                               ASSERT_TRUE(parts->update(.4f));
                               parts->prepare_sample(early, .25f);
                               parts->prepare_sample(late, .75f);
                               check(parts->active_part("body", early), 1.6f);
                               check(parts->active_part("body"), 6.4f);
                               check(parts->active_part("body", late), 4.8f);
                               parts->prepare_sample(early, .5f);
                               check(parts->active_part("body", early), 3.2f);
                               check(parts->active_part("body"), 6.4f);

                               ASSERT_TRUE(parts->update(.05f));
                               parts->prepare_sample(early, .5f);
                               check(parts->active_part("body", early), 13.2f);
                               check(parts->active_part("body"), 13.6f);
                               parts->prepare_sample(late, 1.f);
                               check(parts->active_part("body", late), 13.6f);
                               check(parts->active_part("body", early), 13.2f);
                           });

const GameTestRegistration SAMPLE_LAYOUT_BOUNDARIES(
    "HumanoidRenderTest", "PartSampleRebindsAfterOwnerAssignmentAndRetainedLayoutEdits",
    [](GameTest&) {
        auto firstConfig = Json::parse(R"({"parts":{"body":{"properties":{"value":1}},
                                                     "head":{"properties":{"value":2}}}})");
        auto secondConfig = Json::parse(R"({"parts":{"body":{"properties":{"value":3}},
                                                      "feet":{"properties":{"value":4}}}})");
        ASSERT_TRUE(firstConfig && secondConfig);
        auto first = AnimatedPartSet::create(*firstConfig, 1);
        auto second = AnimatedPartSet::create(*secondConfig, 1);
        ASSERT_TRUE(first && second);
        AnimatedPartSet::Sample sample;
        auto check = [&](AnimatedPartSet const& parts, String const& name, int value) {
            auto result = parts.active_part(name, sample);
            ASSERT_TRUE(result) << result.error().what();
            EXPECT_EQ(result->get().partName, name);
            auto property = result->get().properties.get("value");
            ASSERT_TRUE(property);
            EXPECT_EQ(property->get(), Json(value));
        };
        first->prepare_sample(sample, 0);
        check(*first, "body", 1);
        check(*first, "head", 2);

        auto copy = *first;
        EXPECT_FALSE(copy.active_part("body", sample));
        copy.prepare_sample(sample, 0);
        check(copy, "head", 2);
        copy = *second;
        EXPECT_FALSE(copy.active_part("body", sample));
        copy.prepare_sample(sample, 0);
        check(copy, "body", 3);
        check(copy, "feet", 4);
        EXPECT_FALSE(copy.active_part("head", sample));

        auto& retained = copy.parts();
        copy = std::move(*first);
        copy.prepare_sample(sample, 0);
        check(copy, "body", 1);
        auto replacement = retained.get("body");
        ASSERT_TRUE(replacement);
        auto part = replacement->get();
        retained.clear();
        retained["hand"] = part;
        retained["tail"] = std::move(part);
        retained["hand"].partProperties["value"] = 5;
        copy.prepare_sample(sample, 0);
        check(copy, "hand", 5);
        check(copy, "tail", 1);
        EXPECT_FALSE(copy.active_part("body", sample));

        retained.clear();
        copy.prepare_sample(sample, 0);
        EXPECT_FALSE(copy.active_part("hand", sample));
        retained["wing"].partProperties["value"] = 6;
        copy.prepare_sample(sample, 0);
        check(copy, "wing", 6);
    });

const GameTestRegistration ANIMATOR_INCLUDE_CHAIN(
    "HumanoidRenderTest", "AnimatorAllowsSharedIncludesAndRejectsCycles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create private include fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { fixture.check(bool(File::remove_all(*directory)), "remove include fixture"); });
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(overlay)),
                           "create include asset directory"))
            return;
        auto asset = [&](String const& file, String const& contents) {
            return fixture.check(bool(File::write_file(contents, File::relative_to(overlay, file))),
                                 "write animator include");
        };
        if (!asset("cycle-a.config", R"({"includes":["cycle-b.config"]})") ||
            !asset("cycle-b.config", R"({"includes":["cycle-a.config"]})") ||
            !asset("shared.config", R"({"transformationGroups":{"inherited":{}}})") ||
            !asset("left.config", R"({"includes":["shared.config"]})") ||
            !asset("right.config", R"({"includes":["shared.config"]})"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!fixture.check(bool(root), "open private include root"))
            return;
        auto cyclic =
            NetworkedAnimator::create(**root,
                                      JsonObject{{"version", 1},
                                                 {"includes", JsonArray{"cycle-a.config"}}});
        if (!fixture.check(!cyclic &&
                               std::string_view(cyclic.error().what())
                                   .contains(
                                       "/cycle-a.config -> /cycle-b.config -> /cycle-a.config"),
                           "report the active include chain"))
            return;
        auto shared =
            NetworkedAnimator::create(**root, JsonObject{{"version", 1},
                                                         {"includes", JsonArray{"left.config",
                                                                                "right.config"}}});
        fixture.check(shared && (*shared)->has_transformation_group("inherited"),
                      "shared includes contribute their groups");
    });

const GameTestRegistration ANIMATOR_SEMANTIC_SAMPLING(
    "HumanoidRenderTest", "AnimatorSampleDrivesGeometryLightsAndScopedOverrides",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"moving":{}},
      "rotationGroups":{"aim":{"angularVelocity":2,"rotationCenter":[1,2]}},
      "animatedParts":{
        "stateTypes":{"movement":{"default":"walk","states":{
          "walk":{"frames":2,"cycle":1,"mode":"loop"},
          "stop":{"frames":1,"cycle":1}
        }}},
        "parts":{"body":{
          "properties":{"transformationGroups":["moving"],"testPoint":[0,0]},
          "partStates":{"movement":{"walk":{
            "properties":{"interpolated":true},
            "frameProperties":{"transforms":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[4,0]]]]}
          }}}
        }}
      },
      "lights":{
        "glow":{"position":[0,0],"color":[255,255,255],"anchorPart":"body"},
        "beam":{"position":[2,1],"pointLight":true,"pointAngle":-30,"pointBeam":0.75,"beamAmbience":0.25,
                "rotationGroup":"aim","rotationCenter":[2,0]},
        "rim":{"position":[2,2],"pointLight":true,"pointAngle":30,"rotationGroup":"aim"},
        "zBroken":{"active":false,"anchorPart":"missing"}
      }
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
        animator.set_part_drawables("body", {line});
        NetworkedAnimator::DynamicTarget events;
        ASSERT_TRUE(animator.update(.1f, std::ref(events)));
        ASSERT_TRUE(animator.translate_transformation_group("moving", {2, 0}));
        ASSERT_TRUE(animator.rotate_group("aim", 1.f));
        ASSERT_TRUE(animator.update(.25f, std::ref(events)));
        auto logicalTimer = animator.state_timer("movement");
        ASSERT_TRUE(logicalTimer);
        animator.set_local_tag("pose", "logical");
        for (int repeat = 0; repeat != 3; ++repeat) {
            auto sample = animator.sample(.5f);
            auto other = animator.sample(.1f);
            auto otherPoint = other.part_point("body", "testPoint");
            ASSERT_TRUE(otherPoint);
            ASSERT_TRUE(*otherPoint);
            EXPECT_NEAR((**otherPoint)[0], 1.2f, 1e-5f);
            auto timer = sample.state_timer("movement");
            ASSERT_TRUE(timer);
            EXPECT_NEAR(*timer, .225f, 1e-5f);
            auto angle = sample.current_rotation_angle("aim");
            ASSERT_TRUE(angle);
            EXPECT_NEAR(*angle, .25f, 1e-5f);
            auto point = sample.part_point("body", "testPoint");
            ASSERT_TRUE(point);
            ASSERT_TRUE(*point);
            EXPECT_NEAR((**point)[0], 2.8f, 1e-5f);
            auto drawables = sample.drawables();
            ASSERT_TRUE(drawables) << drawables.error().what();
            ASSERT_EQ(drawables->size(), 1u);
            auto expected = line;
            expected.transform(Mat3F::translation({2.8f, 0}));
            EXPECT_NEAR((*drawables)[0].position[0], expected.position[0], 1e-5f);
            constexpr float PI = std::numbers::pi_v<float>;
            Vec2F const translation{3, -4};
            auto lights = sample.light_sources(translation);
            if (!fixture.check(bool(lights), "sampled animator lights") ||
                !fixture.check(lights->size() == 3u, "three active lights in animator order"))
                return;
            auto const& beam = (*lights)[0];
            auto checkNear = [&](float actual, float expected, std::string_view what,
                                 std::source_location at = std::source_location::current()) {
                fixture.check(std::abs(actual - expected) <= 1e-5f, what, at);
            };
            fixture.check(beam.type == LightType::Point, "beam is a point light");
            fixture.check(beam.pointBeam == .75f, "configured beam strength");
            fixture.check(beam.beamAmbience == .25f, "configured beam ambience");
            checkNear(beam.position[0], 5.f - std::sin(.25f), "beam x uses the overridden pivot");
            checkNear(beam.position[1], -4.f + std::cos(.25f), "beam y uses the overridden pivot");
            checkNear(beam.beamAngle, -PI / 6 + .25f, "beam angle includes sampled rotation");
            checkNear((*lights)[1].position[0], 5.8f, "glow tracks the animated anchor");
            checkNear((*lights)[2].position[0], 4.f + std::cos(.25f),
                      "rim x uses the inherited pivot");
            checkNear((*lights)[2].position[1], -2.f + std::sin(.25f),
                      "rim y uses the inherited pivot");
            checkNear((*lights)[2].beamAngle, PI / 6 + .25f, "rim angle includes sampled rotation");

            animator.set_zoom(2);
            animator.set_flipped(true, 1);
            List<LightSource> appended{beam};
            if (!fixture.check(bool(sample.append_light_sources(appended, translation)),
                               "append flipped sampled lights") ||
                !fixture.check(appended.size() == 4u, "three lights were appended"))
                return;
            fixture.check(appended[0].position == beam.position,
                          "append preserves the existing light");
            checkNear(appended[1].position[0], 1.f + 2.f * std::sin(.25f),
                      "flipped beam x uses the global center and zoom");
            checkNear(appended[1].position[1], -4.f + 2.f * std::cos(.25f),
                      "flipped beam y uses global zoom");
            checkNear(appended[1].beamAngle, -PI - beam.beamAngle, "flipped negative beam angle");
            checkNear(appended[2].position[0], -.6f,
                      "flipped glow still tracks the animated anchor");
            checkNear(appended[3].beamAngle, PI - (*lights)[2].beamAngle,
                      "flipped positive beam angle");
            auto logicalLights = animator.light_sources(translation);
            if (!fixture.check(bool(logicalLights), "logical animator lights") ||
                !fixture.check(logicalLights->size() == 3u, "three active logical lights"))
                return;
            checkNear((*logicalLights)[0].position[0], 1.f + 2.f * std::sin(.5f),
                      "logical beam uses current rather than sampled rotation");
            checkNear((*logicalLights)[0].beamAngle, -PI + PI / 6 - .5f,
                      "logical flipped beam angle");
            if (!fixture.check(bool(animator.set_light_active("zBroken", true)),
                               "enable the invalid light"))
                return;
            fixture.check(!sample.append_light_sources(appended, translation),
                          "invalid anchor fails the append");
            fixture.check(appended.size() == 4u, "failed append rolls back new lights");
            fixture.check(!appended.empty() && appended[0].position == beam.position,
                          "failed append preserves the original light");
            if (!fixture.check(bool(animator.set_light_active("zBroken", false)),
                               "disable the invalid light"))
                return;
            animator.set_flipped(false);
            animator.set_zoom(1);
            ASSERT_TRUE(sample.set_local_state("movement", "stop"));
            EXPECT_FALSE(sample.set_local_state("movement", "missing"));
            sample.set_local_tag("pose", "sampled");
            auto sampledTag = sample.apply_part_tags("body", "<pose>");
            auto otherTag = other.apply_part_tags("body", "<pose>");
            auto logicalTag = animator.apply_part_tags("body", "<pose>");
            ASSERT_TRUE(sampledTag);
            ASSERT_TRUE(otherTag);
            ASSERT_TRUE(logicalTag);
            EXPECT_EQ(*sampledTag, "sampled");
            EXPECT_EQ(*otherTag, "logical");
            EXPECT_EQ(*logicalTag, "logical");
            ASSERT_TRUE(sample.translate_local_transformation_group("moving", {10, 0}));
            auto state = sample.state("movement");
            ASSERT_TRUE(state);
            EXPECT_EQ(*state, "stop");
            {
                auto nested = sample;
                auto inherited = nested.state("movement");
                ASSERT_TRUE(inherited);
                EXPECT_EQ(*inherited, "stop");
                EXPECT_FLOAT_EQ(nested.interpolation(), .5f);
            }
            auto untouched = other.part_point("body", "testPoint");
            ASSERT_TRUE(untouched);
            ASSERT_TRUE(*untouched);
            EXPECT_NEAR((**untouched)[0], 1.2f, 1e-5f);
            auto logicalState = animator.state("movement");
            auto logicalLocal = animator.get_local_transformation_group("moving");
            ASSERT_TRUE(logicalState);
            ASSERT_TRUE(logicalLocal);
            EXPECT_EQ(*logicalState, "walk");
            EXPECT_EQ(*logicalLocal, Mat3F::identity());
            sample.set_part_drawables("body", std::nullopt);
            auto hidden = sample.drawables();
            auto untouchedDrawables = other.drawables();
            ASSERT_TRUE(hidden);
            ASSERT_TRUE(untouchedDrawables);
            EXPECT_TRUE(hidden->empty());
            EXPECT_EQ(untouchedDrawables->size(), 1u);
        }
        auto timer = animator.state_timer("movement");
        ASSERT_TRUE(timer);
        EXPECT_FLOAT_EQ(*timer, *logicalTimer);
        auto state = animator.state("movement");
        ASSERT_TRUE(state);
        EXPECT_EQ(*state, "walk");
        auto local = animator.get_local_transformation_group("moving");
        ASSERT_TRUE(local);
        EXPECT_FLOAT_EQ(local->transform_point(Vec2F{})[0], 0);
        EXPECT_TRUE(events.pull_new_audios().empty());
        EXPECT_TRUE(events.pull_new_particles().empty());
        ASSERT_TRUE(animator.rotate_group("aim", -2.f, true));
        auto sample = animator.sample(0);
        auto angle = sample.current_rotation_angle("aim");
        ASSERT_TRUE(angle);
        EXPECT_FLOAT_EQ(*angle, -2.f);
    });

const GameTestRegistration SAMPLED_PART_TRANSFORM_OVERRIDES(
    "HumanoidRenderTest", "SharedSampleTransformOverridesReachAnchorsAndConsumers",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"moving":{}},
      "animatedParts":{
        "stateTypes":{"pose":{"default":"idle","states":{
          "idle":{"frames":1,"cycle":1,"properties":{"moving":[["reset"],["translate",[1,0]]]}},
          "shifted":{"frames":1,"cycle":1,"properties":{"moving":[["reset"],["translate",[3,0]]]}},
          "badGroup":{"frames":1,"cycle":1},
          "badAnchor":{"frames":1,"cycle":1}
        }}},
        "parts":{
          "parent":{
            "properties":{"offset":[2,0],"transformationGroups":["moving"]},
            "partStates":{"pose":{
              "idle":{},
              "shifted":{"properties":{"offset":[4,0]}},
              "badGroup":{"properties":{"transformationGroups":["missing"]}},
              "badAnchor":{}
            }}
          },
          "child":{
            "properties":{"anchorPart":"parent","offset":[0,3],"point":[1,0],"poly":[[0,0],[1,0],[0,1]]},
            "partStates":{"pose":{
              "idle":{},"shifted":{},"badGroup":{},
              "badAnchor":{"properties":{"anchorPart":"missing"}}
            }}
          }
        }
      },
      "lights":{"glow":{"active":true,"position":[0,0],"color":[255,255,255],"anchorPart":"child"}}
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        ASSERT_TRUE(animator.update(0, {}));
        auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
        animator.set_part_drawables("child", {line});
        auto expectVec = [](Vec2F const& actual, Vec2F const& expected) {
            EXPECT_NEAR(actual[0], expected[0], 1e-5f);
            EXPECT_NEAR(actual[1], expected[1], 1e-5f);
        };
        auto expectPose = [&](NetworkedAnimator::Sample const& view, Mat3F const& parent,
                              Mat3F const& global = Mat3F::identity()) {
            auto child = parent * Mat3F::translation({0, 3});
            // Query the child first so the parent's transformation is also reached recursively.
            auto childTransform = view.part_transformation("child");
            auto parentTransform = view.part_transformation("parent");
            ASSERT_TRUE(childTransform);
            ASSERT_TRUE(parentTransform);
            for (auto point : {Vec2F{}, Vec2F{1, 0}, Vec2F{0, 1}}) {
                expectVec(childTransform->transform_point(point), child.transform_point(point));
                expectVec(parentTransform->transform_point(point), parent.transform_point(point));
            }
            auto final = global * child;
            auto point = view.part_point("child", "point");
            auto poly = view.part_poly("child", "poly");
            auto lights = view.light_sources();
            auto drawables = view.drawables();
            ASSERT_TRUE(point);
            ASSERT_TRUE(*point);
            ASSERT_TRUE(poly);
            ASSERT_TRUE(*poly);
            ASSERT_TRUE(lights);
            ASSERT_EQ(lights->size(), 1u);
            ASSERT_TRUE(drawables);
            ASSERT_EQ(drawables->size(), 1u);
            expectVec(**point, final.transform_point(Vec2F{1, 0}));
            ASSERT_EQ((**poly).sides(), 3u);
            expectVec((**poly)[0], final.transform_point(Vec2F{0, 0}));
            expectVec((**poly)[1], final.transform_point(Vec2F{1, 0}));
            expectVec((**poly)[2], final.transform_point(Vec2F{0, 1}));
            expectVec((*lights)[0].position, final.transform_point(Vec2F{0, 0}));
            auto expectedLine = line;
            expectedLine.transform(final);
            ASSERT_TRUE((*drawables)[0].is_line());
            expectVec((*drawables)[0].position, expectedLine.position);
            expectVec((*drawables)[0].line_part().line.min(), expectedLine.line_part().line.min());
            expectVec((*drawables)[0].line_part().line.max(), expectedLine.line_part().line.max());
        };
        auto idle = Mat3F::translation({3, 0});
        for (int reuse = 0; reuse != 2; ++reuse) {
            auto sample = animator.sample(.5f);
            auto independent = animator.sample(.5f);
            expectPose(sample, idle);
            expectPose(independent, idle);
            {
                auto shared = sample;
                ASSERT_TRUE(shared.translate_local_transformation_group("moving", {5, 2}));
                auto translated = Mat3F::translation({5, 2}) * idle;
                expectPose(sample, translated);
                expectPose(shared, translated);
                ASSERT_TRUE(
                    shared.rotate_local_transformation_group("moving",
                                                             std::numbers::pi_v<float> / 2));
                expectPose(sample, Mat3F::rotation(std::numbers::pi_v<float> / 2) * translated);
                ASSERT_TRUE(shared.reset_local_transformation_group("moving"));
                expectPose(sample, idle);
                ASSERT_TRUE(shared.set_local_state("pose", "shifted"));
                expectPose(sample, Mat3F::translation({7, 0}));
                EXPECT_FALSE(shared.set_local_state("pose", "missing"));
                EXPECT_FALSE(shared.translate_local_transformation_group("missing", {5, 2}));
                EXPECT_FALSE(shared.rotate_local_transformation_group("missing", 1));
                EXPECT_FALSE(shared.reset_local_transformation_group("missing"));
                EXPECT_FALSE(shared.part_transformation("missing"));
                expectPose(sample, Mat3F::translation({7, 0}));
                ASSERT_TRUE(shared.set_local_state("pose", "badGroup"));
                EXPECT_FALSE(sample.part_transformation("child"));
                ASSERT_TRUE(shared.set_local_state("pose", "badAnchor"));
                EXPECT_FALSE(sample.part_transformation("child"));
                ASSERT_TRUE(shared.set_local_state("pose", "idle"));
                expectPose(sample, idle);
            }
            expectPose(independent, idle);
            auto logical = animator.part_transformation("child");
            auto logicalState = animator.state("pose");
            auto logicalGroup = animator.get_local_transformation_group("moving");
            ASSERT_TRUE(logical);
            ASSERT_TRUE(logicalState);
            ASSERT_TRUE(logicalGroup);
            expectVec(logical->transform_point(Vec2F{0, 0}), {3, 3});
            EXPECT_EQ(*logicalState, "idle");
            EXPECT_EQ(*logicalGroup, Mat3F::identity());
            animator.set_zoom(2);
            animator.set_flipped(true);
            auto global = Mat3F::scaling(Vec2F{-1, 1}) * Mat3F::scaling(2.f);
            expectPose(sample, idle, global);
            expectPose(independent, idle, global);
            animator.set_flipped(false);
            animator.set_zoom(1);
            // Leave both state and local group overrides behind before the slot is reused.
            ASSERT_TRUE(sample.set_local_state("pose", "shifted"));
            ASSERT_TRUE(sample.translate_local_transformation_group("moving", {20, 0}));
            expectPose(sample, Mat3F::translation({27, 0}));
        }
    });

const GameTestRegistration ANIMATOR_ANCHOR_CYCLES(
    "HumanoidRenderTest", "DynamicAnimatorAnchorsDetectOnlyActiveCyclesAndRetry",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "animatedParts":{
        "stateTypes":{"pose":{"default":"idle","states":{
          "idle":{"frames":1,"cycle":1},
          "self":{"frames":1,"cycle":1},
          "looping":{"frames":2,"cycle":1,"mode":"loop"}
        }}},
        "parts":{
          "root":{"properties":{"offset":[3,0]}},
          "pivot":{"properties":{"offset":[1,0],"anchorPart":"root"},"partStates":{"pose":{
            "self":{"properties":{"anchorPart":"pivot"}},
            "looping":{"frameProperties":{"anchorPart":["root","tail"]}}
          }}},
          "tail":{"properties":{"offset":[0,2],"anchorPart":"pivot","point":[0,0]}},
          "sibling":{"properties":{"offset":[0,4],"anchorPart":"pivot"}}
        }
      },
      "lights":{"glow":{"active":true,"position":[0,0],"color":[255,255,255],"anchorPart":"tail"}}
    })");
        if (!fixture.check(bool(config), "parse dynamic anchor animation"))
            return;
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        if (!fixture.check(bool(made), "create dynamic anchor animator"))
            return;
        auto& animator = **made;
        auto checkPosition = [&](std::expected<Mat3F, StarException> const& transform,
                                 Vec2F expected, std::string_view context) {
            if (fixture.check(bool(transform), context))
                EXPECT_EQ(transform->transform_point(Vec2F{}), expected) << context;
        };
        {
            std::optional<NetworkedAnimator::Sample> shared;
            {
                auto sample = animator.sample(1.f);
                shared.emplace(sample);
                checkPosition(sample.part_transformation("tail"), {4, 2}, "cache acyclic tail");
                checkPosition(sample.part_transformation("sibling"), {4, 4},
                              "shared parent is not a cycle");
                if (!fixture.check(shared->set_local_state("pose", "self") == true,
                                   "enter self anchor through sample copy"))
                    return;
                auto failed = sample.part_transformation("tail");
                fixture.check(!failed && std::string_view(failed.error().what())
                                             .contains("tail -> pivot -> pivot"),
                              "self cycle invalidates cached descendant and reports the full path");
            }
            auto independent = animator.sample(1.f);
            checkPosition(independent.part_transformation("tail"), {4, 2},
                          "independent sample remains acyclic");
            auto failed = shared->part_transformation("tail");
            fixture.check(!failed && std::string_view(failed.error().what())
                                         .contains("tail -> pivot -> pivot"),
                          "copied sample keeps its slot after the original is destroyed");
            if (!fixture.check(shared->set_local_state("pose", "idle") == true,
                               "restore acyclic sampled pose"))
                return;
            checkPosition(shared->part_transformation("tail"), {4, 2},
                          "same sample retries self cycle successfully");
        }
        if (!fixture.check(animator.set_state("pose", "looping") == true,
                           "start frame-driven anchor animation") ||
            !fixture.check(bool(animator.update(.6f, {})), "advance to cyclic frame"))
            return;
        auto logicalFailed = animator.part_transformation("tail");
        fixture.check(!logicalFailed && std::string_view(logicalFailed.error().what())
                                            .contains("tail -> pivot -> tail"),
                      "logical frame reports the mutual anchor cycle");
        {
            auto previous = animator.sample(.25f);
            auto cyclic = animator.sample(1.f);
            checkPosition(previous.part_transformation("tail"), {4, 2},
                          "earlier sampled frame is acyclic");
            auto failed = cyclic.part_point("tail", "point");
            fixture.check(!failed && std::string_view(failed.error().what())
                                         .contains("tail -> pivot -> tail"),
                          "sample point query reports its cyclic frame");
            auto lights = cyclic.light_sources();
            fixture.check(!lights && std::string_view(lights.error().what())
                                         .contains("tail -> pivot -> tail"),
                          "light query retries and reports the same path");
            if (!fixture.check(cyclic.set_local_state("pose", "idle") == true,
                               "restore acyclic sampled frame"))
                return;
            checkPosition(cyclic.part_transformation("sibling"), {4, 4},
                          "valid sibling after sampled cycle");
            checkPosition(cyclic.part_transformation("tail"), {4, 2},
                          "valid descendant after sampled cycle");
            fixture.check(!animator.part_transformation("tail"),
                          "sample repair does not rewrite logical pose");
        }
        if (!fixture.check(animator.set_state("pose", "idle") == true,
                           "restore acyclic logical pose"))
            return;
        checkPosition(animator.part_transformation("tail"), {4, 2},
                      "same animator retries cycle successfully");
        checkPosition(animator.sample(1.f).part_transformation("tail"), {4, 2},
                      "reused sample slot remains valid");
    });

const GameTestRegistration HUMANOID_SEMANTIC_SAMPLING(
    "HumanoidRenderTest", "LegacyAndAnimatorHumanoidsSamplePoseWithoutAdvancing",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(config);
        auto legacy = config->erase("animation");
        ASSERT_TRUE(legacy);
        for (auto const& mode : {*legacy, *config}) {
            auto made = Humanoid::create(fixture.root(), mode);
            ASSERT_TRUE(made);
            auto& humanoid = **made;
            ASSERT_TRUE(humanoid.set_identity(HumanoidIdentity{}));
            ASSERT_TRUE(humanoid.animate(1.f / 60, {}));
            humanoid.set_rotation(1.f);
            ASSERT_TRUE(humanoid.animate(1.f / 60, {}));
            auto previous = humanoid.render(false, true, 0);
            auto middle = humanoid.render(false, true, .5f);
            auto current = humanoid.render(false, true, 1);
            auto repeated = humanoid.render(false, true, .5f);
            ASSERT_TRUE(previous);
            ASSERT_TRUE(middle);
            ASSERT_TRUE(current);
            ASSERT_TRUE(repeated);
            EXPECT_EQ(*middle, *repeated);
            EXPECT_NE(*previous, *current);
            // Compare with a semantic rotation of the same fixed idle pose, not a
            // drawable-by-index blend. Sprite identity remains authored by the pose.
            Drawable::rotate_all(*previous, .5f);
            Drawable::rebase_all(*previous);
            ASSERT_EQ(previous->size(), middle->size());
            for (std::size_t i = 0; i != previous->size(); ++i) {
                if ((*previous)[i].is_image() && (*middle)[i].is_image()) {
                    EXPECT_EQ((*previous)[i].image_part().image, (*middle)[i].image_part().image);
                    EXPECT_NEAR((*previous)[i].position[0], (*middle)[i].position[0], 1e-5f);
                    EXPECT_NEAR((*previous)[i].position[1], (*middle)[i].position[1], 1e-5f);
                }
            }
            EXPECT_EQ(humanoid.state(), Humanoid::Idle);
            EXPECT_EQ(humanoid.emote_state(), HumanoidEmote::Idle);
        }
    });

const GameTestRegistration PLAYER_PRESENTATION_EVENTS(
    "HumanoidRenderTest", "PlayerEventsAreTickOwnedAndInvisibleEventsAreDiscarded",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        PlayerWorldContext setup;
        auto initialized = setup.init(root);
        ASSERT_TRUE(initialized) << initialized.error().what();
        auto& player = *setup.player;
        ASSERT_TRUE(player.move_to(Vec2F(1024, 1024)));

        struct Events : NullRenderCallback {
            unsigned particles = 0;
            unsigned audios = 0;
            float alpha = 1.0f;
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (particle.string == "presentation-event-fixture")
                    ++particles;
                return {};
            }
            std::expected<void, StarException> add_audio(std::shared_ptr<AudioInstance>) override {
                ++audios;
                return {};
            }
        } events;
        NullRenderCallback discard;
        ASSERT_TRUE(player.collect_render_events(discard));
        Particle particle;
        particle.string = "presentation-event-fixture";
        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto sounds = (*assets)->scan("/sfx/", ".ogg");
        ASSERT_TRUE(sounds);
        ASSERT_FALSE(sounds->empty());
        std::sort(sounds->begin(), sounds->end());
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        constexpr std::uint64_t GAMEPLAY_SEED = 0x50524553454e54;
        root.random().seed(GAMEPLAY_SEED);
        RandomSource untouchedGameplay(GAMEPLAY_SEED);
        for (float alpha : {0.0f, 0.25f, 0.75f, 1.0f, 0.5f}) {
            events.alpha = alpha;
            auto geometry = player.render(events);
            ASSERT_TRUE(geometry) << geometry.error().what();
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "geometry alpha=" << alpha;
            auto lighting = player.render_light_sources(events);
            ASSERT_TRUE(lighting) << lighting.error().what();
            ASSERT_EQ(root.random().next_u64(), untouchedGameplay.next_u64())
                << "lighting alpha=" << alpha;
        }
        EXPECT_EQ(events.particles, 0u);
        EXPECT_EQ(events.audios, 0u);
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 1u);
        EXPECT_EQ(events.audios, 1u);
        ASSERT_TRUE(player.render(events));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 1u);
        EXPECT_EQ(events.audios, 1u);

        // A tick with no display render still delivers its effects exactly once.
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);
        ASSERT_TRUE(
            player.status_controller()
                .set_persistent_effects("presentationFixture",
                                        {StatModifier{StatValueModifier{"invisible", 1.0f}}}));
        ASSERT_TRUE(player.invisible());
        ASSERT_TRUE(player.add_particles({particle}));
        ASSERT_TRUE(player.add_sound(sounds->front()));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);
        ASSERT_TRUE(player.status_controller().clear_persistent_effects("presentationFixture"));
        ASSERT_FALSE(player.invisible());
        ASSERT_TRUE(player.render(events));
        ASSERT_TRUE(player.collect_render_events(events));
        EXPECT_EQ(events.particles, 2u);
        EXPECT_EQ(events.audios, 2u);

        auto lua = LuaRoot::create(root);
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context);
        auto callbacks =
            lua_bindings::make_movement_controller_callbacks(player.movement_controller());
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("mcontroller", *callbacks));
        auto epoch = player.presentation_epoch();
        auto moved = context->eval<bool>(R"LUA(
      mcontroller.translate({0.1, 0})
      mcontroller.setXPosition(mcontroller.xPosition() + 0.1)
      return true
    )LUA");
        ASSERT_TRUE(moved);
        EXPECT_TRUE(*moved);
        EXPECT_EQ(player.presentation_epoch(), epoch);
        auto reset = context->eval<bool>("mcontroller.resetPresentation(); return true");
        ASSERT_TRUE(reset);
        EXPECT_TRUE(*reset);
        EXPECT_GT(player.presentation_epoch(), epoch);
        epoch = player.presentation_epoch();
        ASSERT_TRUE(player.move_to(Vec2F(1200, 1100)));
        EXPECT_GT(player.presentation_epoch(), epoch);
    });

const GameTestRegistration
    HIDDEN_LOOPING_PRESENTATION_AUDIO("HumanoidRenderTest",
                                      "HiddenPresentationDiscardsOneShotsButRetainsLoops",
                                      [](GameTest& fixture) {
                                          auto assets = fixture.root().assets();
                                          ASSERT_TRUE(assets);
                                          auto sounds = (*assets)->scan("/sfx/", ".ogg");
                                          ASSERT_TRUE(sounds);
                                          ASSERT_FALSE(sounds->empty());
                                          std::sort(sounds->begin(), sounds->end());
                                          auto sample = (*assets)->audio(sounds->front());
                                          ASSERT_TRUE(sample);
                                          auto oneShot = AudioInstance::create(**sample);
                                          auto loop = AudioInstance::create(**sample);
                                          ASSERT_TRUE(oneShot);
                                          ASSERT_TRUE(loop);
                                          (*loop)->set_loops(-1);
                                          List<std::shared_ptr<AudioInstance>> retained;
                                          NullRenderCallback hidden(retained);
                                          EXPECT_FALSE((*oneShot)->position());
                                          ASSERT_TRUE(hidden.add_audios({*oneShot}));
                                          ASSERT_TRUE((*oneShot)->position());
                                          EXPECT_EQ(*(*oneShot)->position(), Vec2F());
                                          EXPECT_TRUE(retained.empty());
                                          ASSERT_TRUE(hidden.add_audio(*loop));
                                          ASSERT_EQ(retained.size(), 1u);
                                          EXPECT_EQ(retained[0], *loop);
                                          // The original instance survives so animator position/volume/stop updates
                                          // while hidden still affect the instance eventually submitted on reveal.
                                          (*loop)->set_position(Vec2F(7, 9));
                                          EXPECT_EQ(*retained[0]->position(), Vec2F(7, 9));
                                          (*loop)->stop();
                                      });

const GameTestRegistration ARM_ROTATION_GROUP_ORDER(
    "HumanoidRenderTest", "ArmRotationPreservesGroupsOnBothSides", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto base = (*assets)->json("/humanoid.config");
        ASSERT_TRUE(base) << base.error().what();
        auto animation = Json::parse(R"({
      "version":1,
      "transformationGroups":{"before":{},"after":{},"frontArmRotation":{},"backArmRotation":{}},
      "animatedParts":{
        "stateTypes":{
          "frontArm":{"default":"rotation","states":{"rotation":{},"plain":{},"broken":{}}},
          "backArm":{"default":"rotation","states":{"rotation":{}}}
        },
        "parts":{
          "anchor":{"properties":{"offset":[5,7]}},
          "frontHandItem":{"properties":{"offset":[5,9]},
            "partStates":{"frontArm":{"plain":{"properties":{"offset":[8,9]}}}}},
          "backHandItem":{"properties":{"offset":[-4,6]}},
          "frontArm":{"properties":{"anchorPart":"anchor","rotationCenter":[1,2]},
            "partStates":{"frontArm":{
              "rotation":{"properties":{"transformationGroups":["before","frontArmRotation","after"]}},
              "plain":{"properties":{"transformationGroups":["before","after"]}},
              "broken":{"properties":{"transformationGroups":["before","frontArmRotation","missing"]}}
            }}},
          "backArm":{"properties":{"anchorPart":"anchor","rotationCenter":[-1,1]},
            "partStates":{"backArm":{
              "rotation":{"properties":{"transformationGroups":["before","backArmRotation","after"]}}
            }}}
        }
      }
    })");
        ASSERT_TRUE(animation) << animation.error().what();
        auto config = base->set("animation", *animation);
        ASSERT_TRUE(config) << config.error().what();
        auto made = Humanoid::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& humanoid = **made;
        auto animator = humanoid.networked_animator();
        ASSERT_TRUE(animator);
        ASSERT_TRUE(animator->get().translate_transformation_group("before", {2, 3}));
        ASSERT_TRUE(animator->get().scale_transformation_group("after", Vec2F(2, 3)));
        // The supplied angle replaces each arm's stored transform rather than composing with it.
        ASSERT_TRUE(animator->get().translate_transformation_group("frontArmRotation", {100, 0}));
        ASSERT_TRUE(animator->get().translate_transformation_group("backArmRotation", {0, 100}));

        constexpr float ANGLE = std::numbers::pi_v<float> / 2;
        auto expectPosition = [&](ToolHand hand, Direction facing, Vec2F expected) {
            auto actual = humanoid.arm_position(hand, facing, ANGLE, {3, 4});
            ASSERT_TRUE(actual) << actual.error().what();
            EXPECT_NEAR((*actual)[0], expected[0], 1e-5f);
            EXPECT_NEAR((*actual)[1], expected[1], 1e-5f);
        };
        // Offset + pre-translation gives (5,7) relative to either center.
        // Quarter-turn to (-7,5), restore the center, scale, translate by anchor, then mirror.
        expectPosition(ToolHand::Primary, Direction::Left, {7, 28});
        expectPosition(ToolHand::Alt, Direction::Right, {-7, 28});
        expectPosition(ToolHand::Primary, Direction::Right, {-11, 25});
        expectPosition(ToolHand::Alt, Direction::Left, {11, 25});

        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "plain");
        expectPosition(ToolHand::Alt, Direction::Right, {17, 34});  // No rotation marker.
        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "broken");
        EXPECT_FALSE(humanoid.arm_position(ToolHand::Alt, Direction::Right, ANGLE, {3, 4}));

        auto expectOffset = [&](ToolHand hand, Direction facing, Vec2F expected) {
            EXPECT_EQ(humanoid.hand_offset(hand, facing), expected);
        };
        expectOffset(ToolHand::Primary, Direction::Right, {-3, 5});
        expectOffset(ToolHand::Alt, Direction::Right, {4, 7});
        ASSERT_TRUE(animator->get().set_local_state("frontArm", "plain"));
        expectOffset(ToolHand::Alt, Direction::Right, {7, 7});
        humanoid.set_hand_parameters(ToolHand::Primary, true, 0, 0, true, false, false);
        expectOffset(ToolHand::Primary, Direction::Right, {7, 7});
        expectOffset(ToolHand::Alt, Direction::Right, {-3, 5});
    });

const GameTestRegistration AUTHORED_ANIMATION_GROUP_SAMPLING(
    "HumanoidRenderTest", "SampledGroupCurvesRespectDiscreteAndInterpolatedFrames",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "transformationGroups":{"discrete":{"interpolated":false},"smooth":{"interpolated":true}},
      "animatedParts":{
        "stateTypes":{"body":{"default":"walk","states":{
          "walk":{"frames":2,"cycle":1,"mode":"loop","frameProperties":{
            "discrete":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]],
            "smooth":[[["reset"],["translate",[0,0]]],[["reset"],["translate",[8,0]]]]
          }}
        }}},
        "parts":{"body":{"properties":{"transformationGroups":["discrete"],"point":[0,0]},
          "partStates":{"body":{"walk":{}}}}}
      }
    })");
        ASSERT_TRUE(config);
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        ASSERT_TRUE(made) << made.error().what();
        auto& animator = **made;
        ASSERT_TRUE(animator.update(.4f, {}));
        ASSERT_TRUE(animator.update(.2f, {}));
        std::array const smoothGroups{String("smooth")};
        for (float alpha : {.25f, .75f, .25f}) {
            auto sample = animator.sample(alpha);
            auto opposite = animator.sample(1.f - alpha);
            auto otherFrame = opposite.state_frame("body");
            ASSERT_TRUE(otherFrame);
            EXPECT_EQ(*otherFrame, alpha < .5f ? 1 : 0);
            auto frame = sample.state_frame("body");
            ASSERT_TRUE(frame);
            EXPECT_EQ(*frame, alpha < .5f ? 0 : 1);
            auto discrete = sample.part_point("body", "point");
            ASSERT_TRUE(discrete);
            ASSERT_TRUE(*discrete);
            EXPECT_FLOAT_EQ((**discrete)[0], alpha < .5f ? 0 : 8);
            auto smooth = sample.group_transformation(smoothGroups);
            ASSERT_TRUE(smooth);
            EXPECT_NEAR(smooth->transform_point(Vec2F{})[0], 7.2f, 1e-5f);
        }
        auto logical = animator.group_transformation(std::array{String("discrete")});
        ASSERT_TRUE(logical);
        EXPECT_FLOAT_EQ(logical->transform_point(Vec2F{})[0], 8);
        auto timer = animator.state_timer("body");
        ASSERT_TRUE(timer);
        EXPECT_NEAR(*timer, .6f, 1e-5f);
    });

const GameTestRegistration ANIMATOR_DRAWABLE_CACHE(
    "HumanoidRenderTest", "AnimatorDrawableCacheRespectsCenterAndLiteralDirectivesInBothOrders",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "version":1,
      "animatedParts":{
        "stateTypes":{"pose":{"default":"center","states":{
          "center":{"frames":1,"cycle":1},
          "corner":{"frames":1,"cycle":1,"properties":{"processingDirectives":"?flipy"}},
          "tagged":{"frames":1,"cycle":1,"properties":{"processingDirectives":"?<frame>"}}
        }}},
        "parts":{"sprite":{
          "properties":{"image":"<sheet>","zLevel":3},
          "partStates":{"pose":{
            "center":{"properties":{"centered":true,"processingDirectives":"?flipx"}},
            "corner":{"properties":{"centered":false}},
            "tagged":{"properties":{"centered":false}}
          }}
        }}
      }
    })");
        if (!GameTest::check(bool(config), "parse animator fixture"))
            return;
        auto metadata = fixture.root().content().get<ImageMetadataDatabase>();
        if (!GameTest::check(bool(metadata), "load image metadata"))
            return;
        String const path = "/humanoid/human/malehead.png";
        auto size = (*metadata)->image_size(AssetPath(path));
        if (!GameTest::check(bool(size) && (*size)[0] > 0 && (*size)[1] > 0,
                             "load actual sprite dimensions"))
            return;
        Vec2F const extent = Vec2F(*size) / static_cast<float>(TILE_PIXELS);

        for (bool centerFirst : {true, false}) {
            auto made = NetworkedAnimator::create(fixture.root(), *config);
            if (!GameTest::check(bool(made), "create animator"))
                return;
            auto& animator = **made;
            animator.set_global_tag("sheet", path);
            animator.set_local_tag("frame", "flipx");
            animator.set_part_tag("sprite", "frame", "flipy");
            auto sample = animator.sample(1);
            for (bool centered : {centerFirst, !centerFirst, centerFirst}) {
                if (!GameTest::check(bool(sample.set_local_state("pose",
                                                                 centered ? "center" : "corner")),
                                     "switch sample state"))
                    return;
                auto tags = sample.apply_part_tags("sprite", "<frame>/<frameIndex>/<pose_state>");
                GameTest::check(bool(tags) && *tags == (centered ? "1/0/center" : "1/0/corner"),
                                "image frame tags use the active frame");

                auto plain = sample.drawables();
                if (!GameTest::check(bool(plain) && plain->size() == 1 && (*plain)[0].is_image(),
                                     "render one sprite"))
                    return;
                auto layered = sample.drawables_with_z_level();
                if (!GameTest::check(bool(layered) && layered->size() == 1,
                                     "render one sprite with a Z level"))
                    return;
                auto const& sprite = (*plain)[0];
                GameTest::check((*layered)[0].first == sprite && (*layered)[0].second == 3.f,
                                "plain and Z output retain the same sprite");
                auto const& image = sprite.image_part();
                GameTest::check(AssetPath::join(image.image) ==
                                    path + (centered ? "?flipx" : "?flipy"),
                                "part and state literal directives survive independently");
                Vec2F const low = centered ? -extent / 2.f : Vec2F{};
                EXPECT_EQ(image.transformation.transform_point(Vec2F{}) + sprite.position, low)
                    << "lower image vertex, centered=" << centered
                    << ", center first=" << centerFirst;
                EXPECT_EQ(image.transformation.transform_point(Vec2F(*size)) + sprite.position,
                          low + extent)
                    << "upper image vertex, centered=" << centered
                    << ", center first=" << centerFirst;
            }
            if (!GameTest::check(bool(sample.set_local_state("pose", "tagged")),
                                 "switch to a directive using the frame tag"))
                return;
            for (bool removeLocal : {false, true}) {
                if (removeLocal)
                    sample.set_local_tag("frame", std::nullopt);
                auto rendered = sample.drawables();
                if (!GameTest::check(bool(rendered) && rendered->size() == 1 &&
                                         (*rendered)[0].is_image(),
                                     "render sprite with a tagged directive"))
                    return;
                GameTest::check(AssetPath::join((*rendered)[0].image_part().image) ==
                                    path + (removeLocal ? "?flipy" : "?flipx"),
                                "directive frame tags follow normal precedence, including sample "
                                "removal");
            }
        }
    });

static void exercise_movement_transitions(Root& root, Json const& config) {
    auto bobConfig = config.set_path("runBob", JsonArray{0, 1, 2, 3, 4, 5, 6, 7});
    ASSERT_TRUE(bobConfig);
    for (bool breakBody : {true, false}) {
        JsonObject broken{{"body",
                           JsonArray{breakBody ? Json("missing") : Json("walk"), true, true}},
                          {"bodyHighPriority",
                           JsonArray{breakBody ? Json("walk") : Json("missing"), true, true}}};
        auto forward = bobConfig->set_path("stateAnimations.jump", broken);
        ASSERT_TRUE(forward);
        auto both = forward->set_path("stateAnimationsBackwards.run", broken);
        ASSERT_TRUE(both);
        auto made = Humanoid::create(root, *both);
        ASSERT_TRUE(made) << made.error().what();
        auto& model = **made;
        ASSERT_TRUE(model.set_state(Humanoid::Run));
        {
            auto& animator = model.networked_animator().value().get();
            auto cycle = animator.state_cycle("body", {}).value();
            ASSERT_TRUE(model.animate(cycle * .26f, {}));
            ASSERT_TRUE(model.animate(cycle * .28f, {}));
            auto previous = animator.sample(0.f).state_timer("body").value();
            auto current = animator.state_timer("body").value();
            auto previousBob = model.bob_y_offset(0.f).value();
            auto currentBob = model.bob_y_offset(1.f).value();
            ASSERT_NE(previous, current);
            ASSERT_NE(previousBob, currentBob);
            for (int attempt = 0; attempt < 2; ++attempt) {
                for (bool backwards : {false, true}) {
                    EXPECT_FALSE(backwards ? model.set_moving_backwards(true)
                                           : model.set_state(Humanoid::Jump));
                    EXPECT_EQ(model.state(), Humanoid::Run);
                    EXPECT_FALSE(model.moving_backwards());
                    EXPECT_EQ(model.bob_y_offset(0.f).value(), previousBob);
                    EXPECT_EQ(model.bob_y_offset(1.f).value(), currentBob);
                    for (auto const& type : {String("body"), String("bodyHighPriority")}) {
                        EXPECT_EQ(animator.state(type).value(), "run");
                        EXPECT_FALSE(animator.state_reverse(type).value());
                        EXPECT_EQ(animator.sample(0.f).state_timer(type).value(), previous);
                        EXPECT_EQ(animator.state_timer(type).value(), current);
                    }
                }
            }
            EXPECT_FALSE(model.set_state(Humanoid::state_size));
        }
        JsonObject repaired{{"body", JsonArray{"run", false, false}},
                            {"bodyHighPriority", JsonArray{"run", true, false}}};
        ASSERT_TRUE(model.set_humanoid_parameters(
            JsonObject{{"stateAnimations", JsonObject{{"jump", repaired}}},
                       {"stateAnimationsBackwards", JsonObject{{"run", repaired}}}}));
        ASSERT_TRUE(model.load_animation());
        auto& animator = model.networked_animator().value().get();
        ASSERT_TRUE(animator.set_local_state("body", "run"));
        ASSERT_TRUE(animator.set_local_state("bodyHighPriority", "run"));
        ASSERT_TRUE(model.animate(.05f, {}));
        auto timer = animator.state_timer("body").value();
        ASSERT_GT(timer, 0.f);
        ASSERT_TRUE(model.set_moving_backwards(true));
        EXPECT_EQ(animator.state_timer("body").value(), timer);
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), 0.f);
        ASSERT_TRUE(model.animate(.04f, {}));
        timer = animator.state_timer("body").value();
        auto highTimer = animator.state_timer("bodyHighPriority").value();
        ASSERT_GT(highTimer, 0.f);
        ASSERT_TRUE(model.set_moving_backwards(true));  // Same direction never restarts.
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), highTimer);
        ASSERT_TRUE(model.set_state(Humanoid::Jump));  // No backwards group: use forward.
        EXPECT_EQ(animator.state_timer("body").value(), timer);
        EXPECT_EQ(animator.state_timer("bodyHighPriority").value(), 0.f);
    }
}

static void exercise_dummy_preview(Root& root, Json const& config) {
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    String headName, backName;
    for (auto const& name : (*database)->all_items()) {
        auto type = (*database)->item_type(name);
        ASSERT_TRUE(type);
        if (*type == ItemType::HeadArmor && headName.empty())
            headName = name;
        if (*type == ItemType::BackArmor && backName.empty())
            backName = name;
        if (!headName.empty() && !backName.empty())
            break;
    }
    ASSERT_FALSE(headName.empty() || backName.empty());
    auto item = [&](String const& name, JsonObject parameters) {
        auto descriptor = ItemDescriptor::create(name, 1, std::move(parameters));
        return (*database)->item(descriptor.value()).value();
    };
    auto back = as<BackArmor>(item(backName, {}));
    ASSERT_TRUE(back);
    auto gender = Gender::Male;
    auto backImage = AssetPath::split(back->frameset(gender)).basePath;
    auto showsBack = [&](List<Drawable> const& drawables) {
        return std::ranges::any_of(drawables, [&](Drawable const& d) {
            return d.is_image() && d.image_part().image.basePath == backImage;
        });
    };
    auto legacy = config.erase("animation");
    ASSERT_TRUE(legacy);
    for (bool animated : {true, false}) {
        auto made = Humanoid::create(root, animated ? config : *legacy);
        ASSERT_TRUE(made) << made.error().what();
        auto& model = **made;
        ASSERT_TRUE(model.set_identity(HumanoidIdentity{}));
        auto animator = model.networked_animator();
        ASSERT_TRUE(animator);
        // Legacy humanoids own an empty animator for the shared network path.
        ASSERT_EQ(animator->get().parts().contains("frontArm"), animated);
        auto headA = as<HeadArmor>(item(headName, {{"mask", "?multiply=ffbbbb"}}));
        JsonObject tags;
        if (animated)
            tags = JsonObject{{"previewProbe", "preview"}};
        auto headB = as<HeadArmor>(
            item(headName, {{"mask", "?multiply=bbbbff"}, {"humanoidAnimationTags", tags}}));
        auto bad = as<HeadArmor>(item(headName, {{"mask", ""}, {"humanoidAnimationTags", false}}));
        ASSERT_TRUE(headA && headB && bad);
        ASSERT_TRUE(model.set_wearable_from_head(3, *headA, gender));
        ASSERT_TRUE(model.set_wearable_from_back(0, *back, gender));
        ASSERT_TRUE(model.set_state(Humanoid::Walk));
        model.set_head_rotation(.21f);
        ASSERT_TRUE(model.animate(.08f, {}));
        auto real = model.render();
        ASSERT_TRUE(real) << real.error().what();
        ASSERT_TRUE(showsBack(*real));
        String realTags;
        String tagsQuery = "<backCosmetic1Frameset>|<headCosmetic4Frameset>|<helmetMaskDirectives>"
                           "|<hairFrameset>|<previewProbe>";
        if (animated) {
            animator->get().set_local_tag("previewProbe", String("real"));
            realTags = animator->get().apply_part_tags("body", tagsQuery).value();
        }
        auto checkRestored = [&] {
            EXPECT_EQ(model.state(), Humanoid::Walk);
            EXPECT_EQ(model.back_armor_frameset(), back->frameset(gender));
            if (animated)  // Observe logical tags before a render could repair them.
                EXPECT_EQ(animator->get().apply_part_tags("body", tagsQuery).value(), realTags);
            EXPECT_EQ(model.render().value(), *real);
        };
        auto previewA = [&] {
            return model.render_dummy(gender, std::cref(*headA), {}, {}, std::cref(*back));
        };
        auto a = previewA();
        ASSERT_TRUE(a) << a.error().what();
        EXPECT_TRUE(showsBack(*a));
        checkRestored();
        auto b = model.render_dummy(gender, std::cref(*headB));
        ASSERT_TRUE(b) << b.error().what();
        EXPECT_FALSE(showsBack(*b));
        checkRestored();
        EXPECT_EQ(previewA().value(), *a);
        checkRestored();
        EXPECT_FALSE(model.render_dummy(gender, std::cref(*bad)));
        checkRestored();
        if (animated) {
            // Fail after the sample received B's tags, not during armor parsing.
            auto& props = animator->get().parts().get("frontArm").value().get().partProperties;
            auto center = props.get("rotationCenter").value().get();
            props.set("rotationCenter", false);
            EXPECT_FALSE(model.render_dummy(gender, std::cref(*headB)));
            props.set("rotationCenter", center);
            checkRestored();
            EXPECT_EQ(previewA().value(), *a);
        }
    }
}

const GameTestRegistration EMOTE_TRANSACTION(
    "HumanoidRenderTest", "EmoteTransitionsAndForcedResetAreRetryable", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = human_animation_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto built =
            Humanoid::create(**root, HumanoidIdentity{}, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(built) << built.error().what();
        auto config = (*built)->humanoid_config(false);
        ASSERT_TRUE(config);
        exercise_movement_transitions(**root, *config);
        exercise_dummy_preview(**root, *config);
        // Try both targets as the broken one: iteration order is not a contract.
        for (bool breakBody : {false, true}) {
            JsonObject group{{"body",
                              JsonArray{breakBody ? Json("missing") : Json("walk"), true, true}},
                             {"emote",
                              JsonArray{breakBody ? Json("happy") : Json("missing"), true, false}}};
            auto broken = config->set_path("emoteAnimations.happy", group);
            ASSERT_TRUE(broken);
            auto made = Humanoid::create(**root, *broken);
            ASSERT_TRUE(made) << made.error().what();
            auto& model = **made;
            ASSERT_TRUE(model.set_identity(HumanoidIdentity{}));
            ASSERT_TRUE(model.set_state(Humanoid::Run));
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Laugh));
            ASSERT_TRUE(model.animate(.05f, {}));
            ASSERT_TRUE(model.animate(.06f, {}));
            auto handle = model.networked_animator();
            ASSERT_TRUE(handle);
            {
                auto& animator = handle->get();
                auto before = animator.sample(0.f).state_timer("emote");
                auto after = animator.state_timer("emote");
                auto body = animator.state_timer("body");
                ASSERT_TRUE(before && after && body);
                EXPECT_GT(*before, 0.f);
                EXPECT_GT(*after, *before);
                for (int attempt = 0; attempt < 2; ++attempt) {
                    EXPECT_FALSE(model.set_emote_state(HumanoidEmote::Happy));
                    EXPECT_EQ(model.emote_state(), HumanoidEmote::Laugh);
                    EXPECT_EQ(animator.state("emote").value(), "laugh");
                    EXPECT_EQ(animator.state("body").value(), "run");
                    EXPECT_EQ(animator.sample(0.f).state_timer("emote").value(), *before);
                    EXPECT_EQ(animator.state_timer("emote").value(), *after);
                    EXPECT_EQ(animator.state_timer("body").value(), *body);
                }
                EXPECT_FALSE(model.set_emote_state(static_cast<HumanoidEmote>(-1)));
            }

            JsonObject repaired{{"body", JsonArray{"run", false, false}},
                                {"emote", JsonArray{"laugh", false, false}}};
            ASSERT_TRUE(model.set_humanoid_parameters(
                JsonObject{{"emoteAnimations", JsonObject{{"happy", repaired}}}}));
            ASSERT_TRUE(model.load_animation());
            auto& animator = model.networked_animator().value().get();
            ASSERT_TRUE(animator.set_local_state("emote", "laugh"));
            ASSERT_TRUE(model.animate(.05f, {}));
            auto timer = animator.state_timer("emote").value();
            ASSERT_GT(timer, 0.f);
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Happy));
            EXPECT_EQ(model.emote_state(), HumanoidEmote::Happy);
            EXPECT_EQ(animator.state_timer("emote").value(), timer);  // Authored startNew=false.

            // A late pose error follows both state groups and local transform writes.
            // It must not finish or restart any logical cursor, or clear a transform.
            ASSERT_TRUE(animator.translate_local_transformation_group("headRotation", {2, 3}));
            auto transform = animator.get_local_transformation_group("headRotation").value();
            auto arm = animator.parts().get("frontArm");
            ASSERT_TRUE(arm);
            auto& properties = arm->get().partProperties;
            auto center = properties.get("rotationCenter").value().get();
            properties.set("rotationCenter", false);
            EXPECT_FALSE(model.reset_animation());
            EXPECT_EQ(animator.state_timer("emote").value(), timer);
            EXPECT_EQ(animator.get_local_transformation_group("headRotation").value(), transform);
            properties.set("rotationCenter", center);
            ASSERT_TRUE(model.reset_animation());
            EXPECT_EQ(animator.sample(0.f).state_timer("emote").value(), 0.f);
            EXPECT_EQ(animator.state_timer("emote").value(),
                      0.f);  // Forced restart even for the same state.
        }
    });

const GameTestRegistration HUMANOID_ANIMATED_PORTRAITS(
    "HumanoidRenderTest", "AnimatedPortraitModesMatchIsolatedZeroTickAndPreserveLivePose",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto created = human_animation_root(fixture, *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& root = **created;
        HumanoidIdentity identity;
        identity.personality = {"idle.2", "idle.3", {3, -2}, {-1, 2}};
        auto built = Humanoid::create(root, identity, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(built) << built.error().what();
        auto config = (*built)->humanoid_config(false);
        ASSERT_TRUE(config);
        auto species = root.content().get<SpeciesDatabase>();
        ASSERT_TRUE(species);
        auto human = (*species)->species(identity.species);
        ASSERT_TRUE(human);
        ASSERT_FALSE((*human)->personalities().empty());
        auto const& neutral = (*human)->personalities().front();

        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        String backName;
        for (auto const& name : (*items)->all_items()) {
            if ((backName.empty() || name < backName) &&
                (*items)->item_type(name) == ItemType::BackArmor)
                backName = name;
        }
        ASSERT_FALSE(backName.empty());
        auto descriptor = ItemDescriptor::create(backName, 1, JsonObject{{"rotateWithHead", true}});
        ASSERT_TRUE(descriptor);
        auto item = (*items)->item(std::move(*descriptor));
        ASSERT_TRUE(item);
        auto back = as<BackArmor>(std::move(*item));
        ASSERT_TRUE(back);

        // The custom group accumulates once per update, including update(0). Only the
        // head portrait references a missing light, after all local pose overrides.
        auto custom = Json::parse(R"({
          "animation":{"animatedParts":{"stateTypes":{
            "body":{"properties":{"globalTransformation":[["translate",[0.5,0]]]}},
            "portraitMode":{"states":{"head":{"properties":{"lightsOn":["missingProbe"]}}}}
          }}}
        })");
        ASSERT_TRUE(custom);
        for (bool authored : {false, true}) {
            SCOPED_TRACE(authored ? "accumulating transform" : "standard builder");
            auto made = Humanoid::create(root, authored ? json_merge(*config, *custom) : *config);
            ASSERT_TRUE(made) << made.error().what();
            auto& model = **made;
            ASSERT_TRUE(model.set_identity(identity));
            model.set_facing_direction(Direction::Left);
            ASSERT_TRUE(model.set_wearable_from_back(0, *back, identity.gender));
            ASSERT_TRUE(model.set_state(Humanoid::Run));
            ASSERT_TRUE(model.set_emote_state(HumanoidEmote::Laugh));
            model.set_head_rotation(.4f);
            for (auto hand : {ToolHand::Primary, ToolHand::Alt}) {
                model.set_hand_frame_overrides(hand, "rotation", "rotation");
                model.set_hand_parameters(hand, true, .6f, .3f, false, false, false);
            }
            ASSERT_TRUE(model.animate(.07f, {}));
            ASSERT_TRUE(model.animate(.09f, {}));
            auto handle = model.networked_animator();
            ASSERT_TRUE(handle);
            auto& animator = handle->get();
            auto line = Drawable::make_line(Line2F({0, 0}, {1, 0}), 1, Color::PALETTE_WHITE);
            animator.set_part_drawables("frontHandItem", {line});
            animator.set_part_drawables("backHandItem", {line});
            auto live = animator.drawables();
            ASSERT_TRUE(live) << live.error().what();
            ASSERT_EQ(std::ranges::count_if(*live, &Drawable::is_line), 2);
            auto other = animator.sample(.375f);
            auto interpolated = other.drawables();
            ASSERT_TRUE(interpolated);
            auto timer = animator.state_timer("body");
            ASSERT_TRUE(timer);

            for (auto mode : {PortraitMode::Full, PortraitMode::FullNeutralNude, PortraitMode::Bust,
                              PortraitMode::FullNude, PortraitMode::FullNeutral, PortraitMode::Head,
                              PortraitMode::Full}) {
                SCOPED_TRACE(static_cast<int>(mode));
                // Reference the builder's known states on a separate logical animator, not
                // the presentation sample or a second invocation of render_portrait().
                auto copy = NetworkedAnimator::create(animator);
                ASSERT_TRUE(copy);
                auto& reference = **copy;
                reference.set_flipped(false);
                reference.set_part_drawables("frontHandItem", {});
                reference.set_part_drawables("backHandItem", {});
                for (auto const& group :
                     std::array<String, 4>{"headRotation", "frontArmRotation", "backArmRotation",
                                           "backCosmetic1Rotation"})
                    ASSERT_TRUE(reference.reset_local_transformation_group(group));
                ASSERT_TRUE(reference.set_local_state("frontArm", "idle"));
                ASSERT_TRUE(reference.set_local_state("backArm", "idle"));
                ASSERT_TRUE(reference.set_local_state("body", "idle", true));
                if (mode == PortraitMode::Head || mode == PortraitMode::Bust) {
                    String state = mode == PortraitMode::Head ? "head" : "bust";
                    ASSERT_TRUE(reference.set_local_state("portraitMode", state, true));
                }
                if (mode == PortraitMode::FullNeutral || mode == PortraitMode::FullNeutralNude) {
                    reference.set_local_tag("personalityIdle", neutral.idle);
                    reference.set_local_tag("personalityArmIdle", neutral.armIdle);
                    ASSERT_TRUE(reference.set_local_transformation_group("personalityHeadOffset",
                                                                         Mat3F::translation(
                                                                             neutral.headOffset /
                                                                             TILE_PIXELS)));
                    ASSERT_TRUE(reference.set_local_transformation_group("personalityArmOffset",
                                                                         Mat3F::translation(
                                                                             neutral.armOffset /
                                                                             TILE_PIXELS)));
                }
                if (mode == PortraitMode::FullNude || mode == PortraitMode::FullNeutralNude) {
                    reference.set_local_tag("helmetMaskDirectives");
                    reference.set_local_tag("backCosmetic1Frameset");
                    reference.set_local_tag("backCosmetic1Directives");
                }
                auto tick = reference.update(0, {});
                auto actual = model.render_portrait(mode);
                if (authored && mode == PortraitMode::Head) {
                    ASSERT_FALSE(tick);
                    ASSERT_FALSE(actual);
                    EXPECT_EQ(actual.error().what(), tick.error().what());
                } else {
                    ASSERT_TRUE(tick) << tick.error().what();
                    ASSERT_TRUE(actual) << actual.error().what();
                    auto expected = reference.drawables();
                    ASSERT_TRUE(expected) << expected.error().what();
                    Drawable::scale_all(*expected, TILE_PIXELS);
                    EXPECT_EQ(*actual, *expected);
                }
                EXPECT_TRUE(animator.flipped());
                EXPECT_EQ(animator.state_timer("body"), *timer);
                EXPECT_EQ(animator.drawables(), *live);
                EXPECT_EQ(other.drawables(), *interpolated);
                EXPECT_EQ(animator.sample(.375f).drawables(), *interpolated);
            }
        }
    });

const GameTestRegistration MONSTER_ANIMATED_PORTRAITS(
    "HumanoidRenderTest", "MonsterPortraitFlipsGeometryImageAndLayerOrderOnlyForPortrait",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto monsters = root.content().get<MonsterDatabase>();
        ASSERT_TRUE(monsters);
        auto config = Json::parse(R"({
          "version":1,
          "transformationGroups":{"step":{}},
          "animatedParts":{
            "stateTypes":{"motion":{"default":"idle","states":{"idle":{
              "frames":1,"cycle":1,"properties":{"step":[["translate",[4,0]]]}
            }}}},
            "parts":{
              "face":{"properties":{"image":"/humanoid/human/malehead.png",
                "flippedImage":"/humanoid/human/femalehead.png","centered":false,
                "offset":[2,-1],"transformationGroups":["step"],"zLevel":0,"flippedZLevel":2}},
              "mask":{"properties":{"image":"/humanoid/portraitMask.png","zLevel":1}}
            }
          }
        })");
        ASSERT_TRUE(config);
        struct Sink final : NullRenderCallback {
            List<Drawable> layers;
            std::expected<void, StarException> add_drawable(Drawable layer,
                                                            EntityRenderLayer) override {
                layers.push_back(std::move(layer));
                return {};
            }
        };
        for (bool reversed : {false, true}) {
            SCOPED_TRACE(reversed);
            auto variant = (*monsters)->monster_variant("poptop", 53);
            ASSERT_TRUE(variant) << variant.error().what();
            variant->animatorConfig = *config;
            variant->animatorPartTags.clear();
            variant->portraitIcon.reset();
            variant->reversed = reversed;
            variant->scale = 1.5f;
            auto monster = Monster::create(root, std::move(*variant), 1.f);
            ASSERT_TRUE(monster) << monster.error().what();
            Sink before;
            ASSERT_TRUE((*monster)->render(before));
            ASSERT_EQ(before.layers.size(), 2u);
            for (auto mode : {PortraitMode::Full, PortraitMode::Head}) {
                auto portrait = (*monster)->portrait(mode);
                ASSERT_TRUE(portrait) << portrait.error().what();
                ASSERT_EQ(portrait->size(), 2u);
                auto const& face = (*portrait)[reversed ? 0 : 1];
                ASSERT_TRUE(face.is_image());
                auto const& image = face.image_part();
                std::string_view path =
                    reversed ? "/humanoid/human/malehead.png" : "/humanoid/human/femalehead.png";
                EXPECT_EQ(image.image.basePath, path);
                // No zero tick for monsters: the authored step must not move the face.
                float xScale = reversed ? 1.5f : -1.5f;
                auto origin = face.position + image.transformation.transform_point(Vec2F{});
                EXPECT_EQ(origin, Vec2F(2 * xScale, -1.5f) * TILE_PIXELS);
                EXPECT_EQ(face.position + image.transformation.transform_point(Vec2F{1, 0}),
                          origin + Vec2F(xScale, 0));
                Sink after;
                ASSERT_TRUE((*monster)->render(after));
                EXPECT_EQ(after.layers, before.layers);
            }
        }
    });

const GameTestRegistration HUMANOID_TICK_OWNED_POSE(
    "HumanoidRenderTest", "TickPoseAndFreshLightSamplesDoNotDependOnPreviousRender",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto createdRoot = human_animation_root(fixture, *directory);
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto baseHumanoid =
            Humanoid::create(root, HumanoidIdentity{}, JsonObject{{"useAnimation", true}});
        ASSERT_TRUE(baseHumanoid) << baseHumanoid.error().what();
        auto config = (*baseHumanoid)->humanoid_config(false);
        ASSERT_TRUE(config) << config.error().what();
        auto animation = config->get("animation");
        ASSERT_TRUE(animation) << animation.error().what();
        auto lights = Json::parse(R"({
      "headProbe":{"position":[1,0],"anchorPart":"head","color":[255,255,255]},
      "armProbe":{"position":[1,0],"anchorPart":"frontArm","color":[255,255,255]}
    })");
        ASSERT_TRUE(lights);
        auto augmentedAnimation = animation->set("lights", *lights);
        ASSERT_TRUE(augmentedAnimation);
        auto augmentedConfig = config->set("animation", *augmentedAnimation);
        ASSERT_TRUE(augmentedConfig);
        auto made = Humanoid::create(root, *augmentedConfig);
        ASSERT_TRUE(made) << made.error().what();
        auto& humanoid = **made;
        ASSERT_TRUE(humanoid.set_identity(HumanoidIdentity{}));
        humanoid.set_facing_direction(Direction::Right);
        humanoid.set_hand_frame_overrides(ToolHand::Primary, "rotation", "rotation");
        humanoid.set_hand_parameters(ToolHand::Primary, true, 0, 0, true, false, false);
        auto firstTick = humanoid.animate(1.f / 60, {});
        ASSERT_TRUE(firstTick) << firstTick.error().what();
        auto beforeMouth = humanoid.mouth_offset();
        auto beforeArmor = humanoid.head_armor_offset();
        ASSERT_TRUE(beforeMouth);
        ASSERT_TRUE(beforeArmor);
        humanoid.set_head_rotation(1.f);
        humanoid.set_hand_parameters(ToolHand::Primary, true, 1.f, 1.f, true, false, false);
        auto secondTick = humanoid.animate(1.f / 60, {});
        ASSERT_TRUE(secondTick) << secondTick.error().what();
        auto mouth = humanoid.mouth_offset();
        auto armor = humanoid.head_armor_offset();
        ASSERT_TRUE(mouth);
        ASSERT_TRUE(armor);
        EXPECT_NE(*mouth, *beforeMouth);
        EXPECT_NE(*armor, *beforeArmor);
        auto animatorRef = humanoid.networked_animator();
        ASSERT_TRUE(animatorRef);
        auto& animator = animatorRef->get();
        auto logicalHead = animator.get_local_transformation_group("headRotation");
        auto logicalArm = animator.get_local_transformation_group("frontArmRotation");
        ASSERT_TRUE(logicalHead);
        ASSERT_TRUE(logicalArm);
        for (float alpha : {0.f, .5f, 1.f, .5f}) {
            List<LightSource> sampledLights;
            {
                auto sample = animator.sample(alpha);
                ASSERT_TRUE(humanoid.prepare_animator_pose(sample));
                if (!fixture.check(bool(sample.append_light_sources(sampledLights)),
                                   "append lights before rendering") ||
                    !fixture.check(sampledLights.size() == 2u, "two lights before rendering"))
                    return;
            }
            {
                auto sample = animator.sample(alpha);
                auto drawables = humanoid.render(sample, true, true);
                ASSERT_TRUE(drawables) << drawables.error().what();
                auto afterGeometry = sample.light_sources();
                if (!fixture.check(bool(afterGeometry), "query lights after rendering") ||
                    !fixture.check(afterGeometry->size() == sampledLights.size(),
                                   "rendering preserves the light count"))
                    return;
                for (std::size_t i = 0; i != sampledLights.size(); ++i) {
                    fixture.check(std::abs((*afterGeometry)[i].position[0] -
                                           sampledLights[i].position[0]) <= 1e-5f,
                                  "rendering preserves the light x position");
                    fixture.check(std::abs((*afterGeometry)[i].position[1] -
                                           sampledLights[i].position[1]) <= 1e-5f,
                                  "rendering preserves the light y position");
                }
            }
            auto preservedMouth = humanoid.mouth_offset();
            auto preservedArmor = humanoid.head_armor_offset();
            auto preservedHead = animator.get_local_transformation_group("headRotation");
            auto preservedArm = animator.get_local_transformation_group("frontArmRotation");
            ASSERT_TRUE(preservedMouth);
            ASSERT_TRUE(preservedArmor);
            ASSERT_TRUE(preservedHead);
            ASSERT_TRUE(preservedArm);
            EXPECT_EQ(*preservedMouth, *mouth);
            EXPECT_EQ(*preservedArmor, *armor);
            EXPECT_EQ(*preservedHead, *logicalHead);
            EXPECT_EQ(*preservedArm, *logicalArm);
        }
    });

const GameTestRegistration HUMANOID_DANCE_PLAYBACK(
    "HumanoidRenderTest", "DancePoseItemsTimingAndReloadOnBothRenderers", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directories(overlay));
        auto dancePath = File::relative_to(overlay, "renderprobe.dance");
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"renderprobe","states":["idle"],"cycle":1,"duration":2,"cyclic":false,
      "steps":[{"bodyFrame":"idle.2","frontArmFrame":"idle.3","backArmFrame":"rotation?flipx",
                "headOffset":[5,-3],"frontArmOffset":[2,3],"backArmOffset":[-3,2],
                "frontArmRotation":0.5,"backArmRotation":-0.25},{}]
    })"),
                                     dancePath));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"emptyprobe","states":["idle"],"cycle":1,"duration":1,"cyclic":true,"steps":[]
    })"),
                                     File::relative_to(overlay, "emptyprobe.dance")));
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"loopprobe","states":["idle"],"cycle":1,"duration":4,"cyclic":true,
      "steps":[{"bodyFrame":"idle.2"},{"bodyFrame":"idle.3"}]
    })"),
                                     File::relative_to(overlay, "loopprobe.dance")));
        auto root = human_animation_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto metadata = (*root)->content().get<ImageMetadataDatabase>();
        ASSERT_TRUE(metadata);
        HumanoidIdentity identity;
        identity.personality.headOffset = {1, 2};
        std::array<std::shared_ptr<Humanoid>, 2> models;
        auto findSprite = [](List<Drawable> const& drawables, String const& path)
            -> std::optional<std::reference_wrapper<Drawable::ImagePart const>> {
            for (auto const& drawable : drawables)
                if (drawable.is_image() && drawable.image_part().image.basePath == path)
                    return std::cref(drawable.image_part());
            return {};
        };
        auto checkPose = [&](List<Drawable> const& drawables, String const& bodyFrame, bool held) {
            auto body = findSprite(drawables, "/humanoid/human/malebody.png");
            ASSERT_TRUE(body);
            EXPECT_EQ(body->get().image.subPath, bodyFrame);
            EXPECT_EQ(std::ranges::count_if(drawables, &Drawable::is_line), held ? 2 : 0);
        };
        auto near = [](Vec2F actual, Vec2F expected) {
            EXPECT_NEAR(actual[0], expected[0], 1e-5f);
            EXPECT_NEAR(actual[1], expected[1], 1e-5f);
        };
        for (std::size_t i = 0; i != models.size(); ++i) {
            bool animated = i != 0;
            SCOPED_TRACE(animated ? "animator" : "legacy");
            auto made = Humanoid::create(**root, identity, JsonObject{{"useAnimation", animated}});
            ASSERT_TRUE(made) << made.error().what();
            models[i] = std::move(*made);
            auto& model = *models[i];
            auto config = model.humanoid_config(false);
            ASSERT_TRUE(config);
            EXPECT_EQ(config->contains("animation"), animated);
            ASSERT_TRUE(model.set_state(Humanoid::Walk));
            for (String key : {String("armWalkSeq"), String("walkBob")}) {
                ASSERT_TRUE(model.load_config(JsonObject{{key, JsonArray{}}}));
                auto drawn = model.render(false);
                if (animated) {
                    ASSERT_TRUE(drawn) << drawn.error().what();
                    EXPECT_TRUE(findSprite(*drawn, "/humanoid/human/malebody.png"));
                } else {
                    EXPECT_FALSE(drawn) << key.utf8();
                }
            }
            if (!animated) {
                // Reverse arms use the arm sequence's length, but body and bob use stateFrames.
                ASSERT_TRUE(model.load_config(
                    JsonObject{{"armWalkSeq", JsonArray{1, 1, 1, 1, 1, 1, 1, 2, 3}},
                               {"walkBob", JsonArray{0, 0, 0, 0, 0, 0, 0, 5}}}));
                ASSERT_TRUE(model.set_moving_backwards(true));
                auto backwards = model.render(false);
                ASSERT_TRUE(backwards) << backwards.error().what();
                auto arm = findSprite(*backwards, "/humanoid/human/frontarm.png");
                auto body = findSprite(*backwards, "/humanoid/human/malebody.png");
                ASSERT_TRUE(arm);
                ASSERT_TRUE(body);
                EXPECT_EQ(arm->get().image.subPath, "walk.3");
                EXPECT_EQ(body->get().image.subPath, "walk.8");
                EXPECT_EQ(model.bob_y_offset(), 5.f / TILE_PIXELS);
                ASSERT_TRUE(model.set_moving_backwards(false));
            }
            ASSERT_TRUE(model.set_state(Humanoid::Idle));
            ASSERT_TRUE(model.load_config(JsonObject{{"globalOffset", JsonArray{2, -3}}}));
            model.set_facing_direction(Direction::Left);
            model.set_scale({2, 3});
            model.set_rotation(.4f);
            auto unprefixed = model.render(true);
            ASSERT_TRUE(unprefixed) << unprefixed.error().what();
            auto alt = Drawable::make_line(Line2F({0, 0}, {1, 0}), 2, Color::PALETTE_WHITE, {1, 2});
            auto primary =
                Drawable::make_line(Line2F({0, 0}, {0, 1}), 3, Color::PALETTE_WHITE, {3, 4});
            model.set_hand_non_rotated_drawables(ToolHand::Alt, {alt});
            model.set_hand_non_rotated_drawables(ToolHand::Primary, {primary});
            auto prefixed = model.render(true);
            ASSERT_TRUE(prefixed) << prefixed.error().what();
            ASSERT_EQ(prefixed->size(), unprefixed->size() + 2);
            EXPECT_TRUE(std::equal(prefixed->begin() + 2, prefixed->end(), unprefixed->begin()));
            for (auto& expected : {std::ref(alt), std::ref(primary)}) {
                auto& layer = expected.get();
                if (!animated) {
                    layer.translate(Vec2F(2, -3) / TILE_PIXELS);
                    layer.scale(Vec2F(2, 3));
                    layer.rotate(.4f);
                }
                layer.rebase();
            }
            EXPECT_EQ((*prefixed)[0], alt);
            EXPECT_EQ((*prefixed)[1], primary);
            model.set_hand_non_rotated_drawables(ToolHand::Alt, {});
            model.set_hand_non_rotated_drawables(ToolHand::Primary, {});
            model.set_rotation(0);
            model.set_scale({1, 1});
            ASSERT_TRUE(model.load_config(JsonObject{}));
            model.set_facing_direction(Direction::Right);
            for (auto hand : {ToolHand::Primary, ToolHand::Alt}) {
                model.set_hand_frame_overrides(hand, "rotation", "rotation");
                model.set_hand_parameters(hand, true, 0, 0, false, false, false);
                model.set_hand_drawables(hand, {Drawable::make_line(Line2F({0, 0}, {1, 0}), 1,
                                                                    Color::PALETTE_WHITE)});
            }
            auto idle = model.render();
            ASSERT_TRUE(idle) << idle.error().what();
            checkPose(*idle, "idle.1", true);
            auto idleHead = findSprite(*idle, "/humanoid/human/malehead.png");
            ASSERT_TRUE(idleHead);

            ASSERT_TRUE(model.set_dance("renderprobe"));
            ASSERT_TRUE(model.animate(.25f, {}));
            auto animator = model.networked_animator();
            if (animated) {
                ASSERT_TRUE(animator);
                EXPECT_EQ(animator->get().state("bodyDance"), "idle.2");    // exact authored state
                EXPECT_EQ(animator->get().state("backArmDance"), "dance");  // custom frame tag
            }
            ASSERT_TRUE(model.animate(.75f, {}));  // presentation spans [.25, 1]
            for (float alpha : {.25f, .75f, .25f}) {
                auto shown = model.render(true, true, alpha);
                ASSERT_TRUE(shown) << shown.error().what();
                bool first = alpha == .25f;
                checkPose(*shown, first ? "idle.2" : "idle.1", false);
                auto head = findSprite(*shown, "/humanoid/human/malehead.png");
                ASSERT_TRUE(head);
                auto delta = head->get().transformation.transform_point(Vec2F{}) -
                             idleHead->get().transformation.transform_point(Vec2F{});
                near(delta, ((first ? Vec2F(5, -3) : Vec2F{}) - identity.personality.headOffset) /
                                TILE_PIXELS);
                if (first) {
                    auto body = findSprite(*shown, "/humanoid/human/malebody.png");
                    ASSERT_TRUE(body);
                    auto bodySize = (*metadata)->image_size(body->get().image);
                    ASSERT_TRUE(bodySize);
                    auto bodyCenter =
                        body->get().transformation.transform_point(Vec2F(*bodySize) / 2);
                    for (bool front : {false, true}) {
                        auto arm =
                            findSprite(*shown, front ? String("/humanoid/human/frontarm.png")
                                                     : String("/humanoid/human/backarm.png"));
                        ASSERT_TRUE(arm);
                        EXPECT_EQ(arm->get().image.subPath,
                                  front ? String("idle.3") : String("rotation"));
                        auto const& matrix = arm->get().transformation;
                        float rotation = front ? .5f : -.25f;
                        near(matrix.transform_direction(Vec2F(1, 0)),
                             Vec2F(1.f / TILE_PIXELS, 0).rotate(rotation));
                        auto armSize = (*metadata)->image_size(arm->get().image);
                        ASSERT_TRUE(armSize);
                        // The offset is translated before the arm is rotated about the origin.
                        auto offset = (front ? Vec2F(2, 3) : Vec2F(-3, 2)) / TILE_PIXELS;
                        near(matrix.transform_point(Vec2F(*armSize) / 2) - bodyCenter,
                             offset.rotate(rotation));
                    }
                }
                if (animated) {
                    auto sample = animator->get().sample(alpha);
                    ASSERT_TRUE(model.prepare_animator_pose(sample));
                    EXPECT_EQ(sample.apply_part_tags("body", "<bodyDanceFrame>|<frontArmDanceFrame>"
                                                             "|<backArmDanceFrame>"),
                              first ? String("idle.2|idle.3|rotation?flipx")
                                    : String("default|default|default"));
                    EXPECT_EQ(sample.state("bodyDance"), first ? String("idle.2") : String("idle"));
                    EXPECT_EQ(sample.state("frontArmDance"),
                              first ? String("idle.3") : String("idle"));
                    EXPECT_EQ(sample.state("backArmDance"),
                              first ? String("dance") : String("idle"));
                    EXPECT_EQ(animator->get().state("bodyDance"), "idle");
                }
            }
            ASSERT_TRUE(model.set_dance("renderprobe"));  // same name preserves phase
            ASSERT_TRUE(model.animate(1.f, {}));
            EXPECT_EQ(model.dance_cyclic_or_ended(), false);  // duration, not cycle
            ASSERT_TRUE(model.animate(.25f, {}));
            EXPECT_EQ(model.dance_cyclic_or_ended(), true);
            auto finalPose = model.render();
            ASSERT_TRUE(finalPose);
            checkPose(*finalPose, "idle.1", false);  // last step, not wrapped
            ASSERT_TRUE(model.set_state(Humanoid::Duck));
            ASSERT_TRUE(model.animate(0.f, {}));
            auto filtered = model.render();
            ASSERT_TRUE(filtered);
            checkPose(*filtered, "duck.1", true);
            ASSERT_TRUE(model.set_state(Humanoid::Idle));
            ASSERT_TRUE(model.set_dance("emptyprobe"));
            ASSERT_TRUE(model.animate(0.f, {}));
            auto empty = model.render();
            ASSERT_TRUE(empty);
            checkPose(*empty, "idle.1", true);
            ASSERT_TRUE(model.set_dance("loopprobe"));
            ASSERT_TRUE(model.animate(.5f, {}));
            auto second = model.render();
            ASSERT_TRUE(second);
            checkPose(*second, "idle.3", false);
            ASSERT_TRUE(model.animate(.5f, {}));
            auto wrapped = model.render();
            ASSERT_TRUE(wrapped);
            checkPose(*wrapped, "idle.2", false);
            ASSERT_TRUE(model.set_dance("renderprobe"));
            ASSERT_TRUE(model.animate(.25f, {}));
        }
        // The selected name stays unchanged across a Root reload. Both models have
        // already cached and played the old definition; do not call set_dance again.
        ASSERT_TRUE(File::write_file(String(R"({
      "name":"renderprobe","states":["idle"],"cycle":1,"duration":2,"cyclic":false,
      "steps":[{"bodyFrame":"idle.4"}]
    })"),
                                     dancePath));
        ASSERT_TRUE((*root)->reload());
        for (auto& model : models) {
            ASSERT_TRUE(model->animate(0.f, {}));
            auto replaced = model->render();
            ASSERT_TRUE(replaced) << replaced.error().what();
            checkPose(*replaced, "idle.4", false);
            ASSERT_TRUE(model->set_dance({}));
            auto stopped = model->render();
            ASSERT_TRUE(stopped);
            checkPose(*stopped, "idle.1", true);
        }
    });

const GameTestRegistration ANIMATOR_SOUND_RETRY(
    "HumanoidRenderTest", "AnimatorSoundSwitchesAndSignalOrderSurviveFailedLoads",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(bool(directory), "create private sound fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { GameTest::check(bool(File::remove_all(*directory)), "remove sound fixture"); });
        auto overlay = File::relative_to(*directory, "assets");
        auto soundDirectory = File::relative_to(overlay, "eventprobe");
        if (!GameTest::check(bool(File::create_directories(soundDirectory)),
                             "create sound overlay"))
            return;
        auto writeWave = [&](String const& name, std::uint32_t frames) {
            ByteArray bytes;
            auto text = [&](std::string_view value) { bytes.append(std::span(value)); };
            auto littleEndian = [&](std::uint32_t value, unsigned width) {
                for (unsigned i = 0; i < width; ++i)
                    bytes.push_back(static_cast<char>(value >> (8 * i)));
            };
            text("RIFF");
            littleEndian(36 + frames * 2, 4);
            text("WAVEfmt ");
            littleEndian(16, 4);
            littleEndian(1, 2);
            littleEndian(1, 2);
            littleEndian(8000, 4);
            littleEndian(16000, 4);
            littleEndian(2, 2);
            littleEndian(16, 2);
            text("data");
            littleEndian(frames * 2, 4);
            for (std::uint32_t frame = 0; frame < frames; ++frame)
                littleEndian(12000, 2);
            return File::write_file(bytes, File::relative_to(soundDirectory, name));
        };
        if (!GameTest::check(writeWave("base.wav", 64) && writeWave("long.wav", 128),
                             "write distinct PCM sounds"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.assetsSettings.missingAudio.reset();
        // The expected stream mirrors every sound draw; maintenance must not reseed it.
        settings.mixRandomEntropy = false;
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!GameTest::check(bool(root), "open private asset root"))
            return;
        if (!GameTest::check(bool((*root)->assets()),
                             "warm the asset source before seeding sound randomness"))
            return;

        auto config = Json::parse(R"({
      "animatedParts":{"stateTypes":{"motion":{"default":"old","states":{
        "old":{"properties":{
          "persistentSound":["base.wav","long.wav"],"immediateSound":["base.wav","long.wav"],
          "persistentSoundRangeMultiplier":2,"immediateSoundRangeMultiplier":3}},
        "replacement":{"properties":{
          "persistentSound":"replacement.wav","immediateSound":"late.wav",
          "persistentSoundRangeMultiplier":4,"immediateSoundRangeMultiplier":5}},
        "invalid":{"properties":{"persistentSound":"base.wav","persistentSoundStopTime":"invalid"}}
      }}}}
    })");
        if (!GameTest::check(bool(config), "parse state sound fixture"))
            return;
        auto made = NetworkedAnimator::create(**root, *config, "/eventprobe/animator.animation");
        if (!GameTest::check(bool(made), made ? "load state sound fixture" : made.error().what()))
            return;
        auto& animator = **made;
        NetworkedAnimator::DynamicTarget target;
        auto tick = [&] { return animator.update(0, std::ref(target)); };
        auto mix = [&](std::shared_ptr<AudioInstance> const& audio) {
            Mixer mixer((*root)->logger(), 8000, 1);
            std::array<std::int16_t, 8> output{};
            return mixer.play(audio) && mixer.read(output, output.size());
        };
        auto& random = (*root)->random();
        constexpr std::uint64_t SEED = 0x534f554e44504f4f;
        random.seed(SEED);
        RandomService expected(SEED);
        StringList pool{"base.wav", "long.wav"};
        auto checkDuration = [](AudioInstance const& audio, String const& selected) {
            auto total = audio.total_time();
            ASSERT_TRUE(total) << total.error().what();
            EXPECT_NEAR(*total, (selected == "base.wav" ? 64.0 : 128.0) / 8000, 1e-8)
                << selected.utf8();
        };
        auto persistent = expected.sample_value(pool);
        auto immediate = expected.sample_value(pool);
        if (!GameTest::check(persistent && immediate && tick(), "start both state sounds"))
            return;
        auto first = target.pull_new_audios();
        ASSERT_EQ(first.size(), 2u);
        EXPECT_EQ(first[0]->loops(), -1);
        EXPECT_EQ(first[1]->loops(), 0);
        EXPECT_EQ(first[0]->range_multiplier(), 2);
        EXPECT_EQ(first[1]->range_multiplier(), 3);
        checkDuration(*first[0], *persistent);
        checkDuration(*first[1], *immediate);
        GameTest::check(random.next_u64() == expected.next_u64(),
                        "initial sound selection uses the original RNG stream");
        auto stablePersistent = expected.sample_value(pool);
        auto stableImmediate = expected.sample_value(pool);
        if (!GameTest::check(stablePersistent && stableImmediate && tick() &&
                                 target.pull_new_audios().empty(),
                             "unchanged pools do not publish replacements"))
            return;
        GameTest::check(random.next_u64() == expected.next_u64(),
                        "stable sound pools still consume the legacy draws");

        if (!GameTest::
                check(animator.set_state("motion", "replacement") && !tick() &&
                          target.pull_new_audios().empty() && mix(first[0]) &&
                          !first[0]->finished(),
                      "failed persistent load keeps the running voice and publishes nothing"))
            return;
        if (!GameTest::check(writeWave("replacement.wav", 64) && (*root)->reload() && !tick(),
                             "same state retries persistent but still lacks immediate audio"))
            return;
        auto replacement = target.pull_new_audios();
        if (!GameTest::check(replacement.size() == 1 && replacement[0]->loops() == -1 &&
                                 replacement[0]->range_multiplier() == 4 && mix(first[0]) &&
                                 first[0]->finished(),
                             "committed replacement stops the original once"))
            return;
        if (!GameTest::
                check(!tick() && target.pull_new_audios().empty() && writeWave("late.wav", 64) &&
                          (*root)->reload() && tick(),
                      "unchanged failed immediate sound retries without replaying persistent"))
            return;
        auto late = target.pull_new_audios();
        if (!GameTest::check(late.size() == 1 && late[0]->loops() == 0 &&
                                 late[0]->range_multiplier() == 5 && tick() &&
                                 target.pull_new_audios().empty(),
                             "same immediate identity publishes only after successful preparation"))
            return;
        GameTest::check(animator.set_state("motion", "invalid") && !tick() &&
                            target.pull_new_audios().empty() && mix(replacement[0]) &&
                            !replacement[0]->finished() &&
                            animator.set_state("motion", "replacement") && tick() &&
                            target.pull_new_audios().empty(),
                        "invalid stop-time cannot publish or replace a prepared live voice");

        auto independent =
            NetworkedAnimator::create(**root,
                                      JsonObject{
                                          {"sounds",
                                           JsonObject{
                                               {"voice", JsonArray{"/eventprobe/base.wav"}}}}});
        if (!GameTest::check(bool(independent), "create independent-only animator"))
            return;
        auto& sounds = **independent;
        NetworkedAnimator::DynamicTarget soundTarget;
        if (!GameTest::check(sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "start existing independent loop"))
            return;
        auto existing = soundTarget.pull_new_audios();
        StringList interruptedPool{"/eventprobe/base.wav", "/eventprobe/missing.wav"};
        std::optional<std::uint64_t> interruptedSeed;
        for (std::uint64_t candidate = 1; candidate <= 64; ++candidate) {
            RandomService probe(candidate);
            auto firstPick = probe.sample_value(interruptedPool);
            auto secondPick = probe.sample_value(interruptedPool);
            if (firstPick && secondPick && *firstPick == interruptedPool.front() &&
                *secondPick == interruptedPool.back()) {
                interruptedSeed = candidate;
                break;
            }
        }
        if (!GameTest::check(existing.size() == 1 && interruptedSeed &&
                                 sounds.set_sound_pool("voice", interruptedPool),
                             "choose a stream where the first play works and the next fails"))
            return;
        random.seed(*interruptedSeed);
        if (!GameTest::check(sounds.stop_all_sounds("voice") && sounds.play_sound("voice", -1) &&
                                 sounds.play_sound("voice", -1) &&
                                 sounds.stop_all_sounds("voice") &&
                                 sounds.play_sound("voice", -1) &&
                                 !sounds.update(0, std::ref(soundTarget)) && mix(existing[0]) &&
                                 existing[0]->finished(),
                             "deliver the stop and play prefix; hold the failed play and suffix"))
            return;
        auto prefix = soundTarget.pull_new_audios();
        if (!GameTest::
                check(prefix.size() == 1 && mix(prefix[0]) && !prefix[0]->finished(),
                      "the successful prefix is published without applying the retained stop"))
            return;
        if (!GameTest::check(sounds.set_sound_pool("voice", {"/eventprobe/base.wav"}) &&
                                 sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "retry the undelivered signals before the new play"))
            return;
        auto played = soundTarget.pull_new_audios();
        if (!GameTest::check(played.size() == 3 && mix(prefix[0]) && prefix[0]->finished() &&
                                 mix(played[0]) && played[0]->finished() && mix(played[1]) &&
                                 !played[1]->finished() && mix(played[2]) && !played[2]->finished(),
                             "only the voices before the retained stop are stopped, with no "
                             "duplicate prefix"))
            return;
        played[1]->stop();
        if (!GameTest::check(mix(played[1]) && played[1]->finished(),
                             "finish a still-tracked independent sound"))
            return;
        std::weak_ptr<AudioInstance> finished = played[1];
        played[1].reset();
        if (!GameTest::check(sounds.set_sound_position("voice", {3, 5}) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "update the remaining independent voice"))
            return;
        soundTarget.update_position({7, 11});
        if (!GameTest::
                check(finished.expired() && played[2]->position() == Vec2F(10, 16) &&
                          soundTarget.pull_new_audios().empty(),
                      "position update releases finished voices and still tracks active ones"))
            return;
        played[2]->stop();
        if (!GameTest::check(mix(played[2]) && played[2]->finished(),
                             "finish another independent voice"))
            return;
        finished = played[2];
        played[2].reset();
        if (!GameTest::check(sounds.play_sound("voice", -1) &&
                                 sounds.update(0, std::ref(soundTarget)),
                             "queue another voice without a position update"))
            return;
        GameTest::check(soundTarget.pull_new_audios().size() == 1 && finished.expired(),
                        "event-only consumers release finished voices when publishing new audio");
    });

const GameTestRegistration ANIMATOR_PARTICLE_BURSTS(
    "HumanoidRenderTest", "AnimatorParticleBurstsPreserveShuffleOrderAndCheckCycleOverflow",
    [](GameTest& fixture) {
        auto config = Json::parse(R"({
      "particleEmitters":{
        "picked":{"burstCount":2,"randomSelectCount":2,"particles":[
          {"particle":{"type":"text","text":"a"}},
          {"particle":{"type":"text","text":"b"},"count":2},
          {"particle":{"type":"text","text":"c"}}
        ]},
        "silent":{"randomSelectCount":0,"particles":[
          {"particle":{"type":"text","text":"d"}},
          {"particle":{"type":"text","text":"e"}}
        ]}
      }
    })");
        if (!GameTest::check(bool(config), "parse particle burst fixture"))
            return;
        auto made = NetworkedAnimator::create(fixture.root(), *config);
        if (!GameTest::check(bool(made),
                             made ? "load particle burst fixture" : made.error().what()))
            return;
        auto& animator = **made;
        NetworkedAnimator::DynamicTarget target;
        constexpr std::uint64_t SEED = 0x4255525354494458;
        auto& random = fixture.root().random();
        random.seed(SEED);
        RandomService expected(SEED);
        std::array<String, 3> ids{"a", "b", "c"};
        for (unsigned bursts : {2u, 1u}) {
            for (unsigned i = 0; i < bursts; ++i) {
                if (!GameTest::check(bool(animator.burst_particle_emitter("picked")),
                                     "queue a particle burst"))
                    return;
            }
            if (!GameTest::check(animator.burst_particle_emitter("silent") &&
                                     animator.update(0, std::ref(target)),
                                 "deliver accumulated bursts in emitter order"))
                return;
            StringList expectedIds;
            for (unsigned i = 0; i < 2 * bursts; ++i) {
                auto order = ids;
                expected.shuffle(order);
                for (auto const& id : std::span(order).first(2)) {
                    for (unsigned copies = id == "b" ? 2 : 1; copies > 0; --copies) {
                        expectedIds.push_back(id);
                        std::array<float, 11> varianceDraws;
                        expected.fill_uniform(varianceDraws);
                    }
                }
            }
            std::array<unsigned, 2> silent{0, 1};
            expected.shuffle(silent);
            StringList actualIds;
            for (auto const& emitted : target.pull_new_particles())
                actualIds.push_back(emitted.string);
            GameTest::
                check(actualIds == expectedIds,
                      "each cycle shuffles a fresh authored order and preserves multiplicity");
            GameTest::check(random.next_u64() == expected.next_u64(),
                            "shuffle including zero picks and particle creation preserve RNG");
        }

        constexpr unsigned MAX_CYCLES = std::numeric_limits<unsigned>::max();
        if (!GameTest::check(animator.set_particle_emitter_burst_count("picked",
                                                                       MAX_CYCLES / 2 + 1) &&
                                 animator.burst_particle_emitter("picked") &&
                                 animator.burst_particle_emitter("picked"),
                             "queue a burst product that would wrap to zero"))
            return;
        auto overflow = animator.update(0, std::ref(target));
        if (!GameTest::check(!overflow && overflow.error().is<NetworkedAnimatorException>() &&
                                 target.pull_new_particles().empty(),
                             "reject burst product overflow without publishing particles"))
            return;
        if (!GameTest::check(animator.set_particle_emitter_active("picked", true) &&
                                 animator.set_particle_emitter_burst_count("picked", MAX_CYCLES) &&
                                 animator.burst_particle_emitter("picked"),
                             "queue a burst whose addition to the first timer cycle would wrap"))
            return;
        overflow = animator.update(0, std::ref(target));
        if (!GameTest::check(!overflow && overflow.error().is<NetworkedAnimatorException>() &&
                                 target.pull_new_particles().empty(),
                             "reject burst plus timer overflow"))
            return;
        if (!GameTest::check(animator.set_particle_emitter_active("picked", false) &&
                                 animator.set_particle_emitter_burst_count("picked", 1) &&
                                 animator.burst_particle_emitter("picked") &&
                                 animator.update(0, std::ref(target)),
                             "schedule a valid burst after two errors"))
            return;
        auto count = target.pull_new_particles().size();
        GameTest::check(count == 2 || count == 3,
                        "a later valid burst is not affected by a dropped overflow");
    });

namespace {

const GameTestRegistration PROJECTILE_PRESENTATION(
    "ProjectileLifecycle", "SamplesAnimationPhasesAndReloadsDisplayedFrameGeometry",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!GameTest::check(bool(directory), "create private projectile fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            GameTest::check(bool(File::remove_all(*directory)), "remove projectile fixture");
        });
        auto overlay = File::relative_to(*directory, "assets");
        if (!GameTest::check(bool(File::create_directory(overlay)), "create projectile overlay"))
            return;
        Buffer png;
        if (!GameTest::check(Image::filled(Vec2U(8, 8), {255, 255, 255, 255})
                                     .write_png(fixture.root().logger(), png) &&
                                 File::write_file(png.take_data(),
                                                  File::relative_to(overlay,
                                                                    "projectile-render-probe.png")),
                             "write real projectile spritesheet"))
            return;
        auto writeFrames = [&](bool repaired) {
            return File::write_file(repaired ? String(R"({"frameList":{
          "0fx":[0,0,3,2],"1fx":[2,0,6,2],"2fx":[6,0,8,2],"3fx":[0,2,2,4],"4fx":[2,2,4,4],
          "7fx":[4,2,6,4],"2147483647fx":[6,2,8,4]}})")
                                             : String(R"({"frameList":{
          "0fx":[0,0,2,2],"1fx":[2,0,6,2],"2fx":[6,0,8,2],"4fx":[2,2,4,4],
          "7fx":[4,2,6,4],"2147483647fx":[6,2,8,4]}})"),
                                    File::relative_to(overlay, "projectile-render-probe.frames"));
        };
        auto writeType = [&](String const& name, JsonObject data) {
            data["projectileName"] = name;
            data["image"] = "projectile-render-probe.png";
            data["speed"] = 0;
            data["movementSettings"] = JsonObject{{"collisionEnabled", false},
                                                  {"gravityEnabled", false},
                                                  {"frictionEnabled", false}};
            auto encoded = Json(std::move(data)).print_json();
            return encoded &&
                   File::write_file(*encoded, File::relative_to(overlay, name + ".projectile"));
        };
        constexpr auto FRAME_LIMIT = std::int64_t(std::numeric_limits<int>::max()) + 1;
        if (!GameTest::check(writeFrames(false) &&
                                 writeType("display-stages", {{"frameNumber", 2},
                                                              {"animationCycle", 2.0},
                                                              {"windupFrames", 1},
                                                              {"winddownFrames", 2},
                                                              {"intangibleWindup", true},
                                                              {"intangibleWinddown", true},
                                                              {"timeToLive", 1.0}}) &&
                                 writeType("display-single", {{"animationCycle", 0}}) &&
                                 writeType("display-static", {{"frameNumber", 2},
                                                              {"animationCycle", -1},
                                                              {"animationLoops", false},
                                                              {"timeToLive", 0.5}}) &&
                                 writeType("display-loop", {{"frameNumber", 2},
                                                            {"animationCycle", 0.5},
                                                            {"intangibleWinddown", true}}) &&
                                 writeType("display-edge", {{"frameNumber", FRAME_LIMIT},
                                                            {"animationCycle", 1e-12},
                                                            {"animationLoops", false}}) &&
                                 writeType("display-float",
                                           {{"frameNumber", 10}, {"animationLoops", false}}) &&
                                 writeType("display-zero", {{"frameNumber", 0}}) &&
                                 writeType("display-fraction", {{"windupFrames", 1.5}}) &&
                                 writeType("display-negative", {{"winddownFrames", -1}}) &&
                                 writeType("display-out-of-range",
                                           {{"frameNumber", FRAME_LIMIT}, {"winddownFrames", 1}}) &&
                                 writeType("display-overflow",
                                           {{"winddownFrames", 2}, {"animationCycle", 3e38}}) &&
                                 writeType("display-underflow",
                                           {{"frameNumber", 2}, {"animationCycle", 1e-45}}),
                             "write valid and invalid catalog entries"))
            return;
        auto settings = fixture.root_settings();
        settings.assetSources.push_back(overlay);
        settings.assetsSettings.missingImage.reset();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.includeUGC = false;
        auto root = Root::create(std::move(settings));
        if (!GameTest::check(bool(root),
                             root ? "open projectile fixture Root" : root.error().what()))
            return;
        auto database = (*root)->content().get<ProjectileDatabase>();
        if (!GameTest::check(bool(database),
                             database ? "load projectile catalog" : database.error().what()))
            return;
        for (String const& name : std::array<String, 6>{"display-zero", "display-fraction",
                                                        "display-negative", "display-out-of-range",
                                                        "display-overflow", "display-underflow"}) {
            if (!GameTest::check(!(*database)->is_projectile(name),
                                 Star::format("invalid animation entry '{}' is not published",
                                              name)))
                return;
        }
        auto rejectsCycle = [&](double cycle) {
            auto invalid = (*database)->create_projectile("display-stages",
                                                          JsonObject{{"animationCycle", cycle}});
            ASSERT_FALSE(invalid);
            auto error = std::string_view(invalid.error().what());
            EXPECT_TRUE(error.contains("display-stages")) << error;
            EXPECT_TRUE(error.contains("animationCycle")) << error;
        };
        for (double cycle : {1e100, -1e100, 1e-45, 1e-100})
            rejectsCycle(cycle);
        for (auto bits : {0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000001ULL}) {
            volatile std::uint64_t input = bits;
            rejectsCycle(std::bit_cast<double>(static_cast<std::uint64_t>(input)));
        }

        auto backing = File::ephemeral_file((*root)->random());
        if (!GameTest::check(bool(backing), "create projectile world storage"))
            return;
        auto world = WorldServer::create(**root, Vec2U(512, 512), std::move(*backing));
        if (!GameTest::check(bool(world),
                             world ? "create projectile test world" : world.error().what()))
            return;
        auto closeWorld = make_scope_exit(
            [&] { GameTest::check(bool((*world)->close()), "close projectile test world"); });
        List<std::shared_ptr<Projectile>> initialized;
        auto uninitProjectiles = make_scope_exit([&] {
            for (auto const& projectile : initialized)
                GameTest::check(bool(projectile->uninit()), "uninitialize test projectile");
        });
        Vec2F position{64.5f, 64.5f};
        auto makeProjectile = [&](String const& name, EntityMode mode, JsonObject parameters = {})
            -> std::expected<std::shared_ptr<Projectile>, StarException> {
            parameters["processing"] = "fx?scalenearest=2;1";
            auto projectile = (*database)->create_projectile(name, std::move(parameters));
            if (!projectile)
                return std::unexpected(std::move(projectile.error()));
            (*projectile)->set_initial_position(position);
            if (auto entered = (*projectile)->init(**world, EntityId(initialized.size() + 1), mode);
                !entered)
                return std::unexpected(std::move(entered.error()));
            initialized.push_back(*projectile);
            return projectile;
        };
        struct Sink final : NullRenderCallback {
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_drawable(Drawable next,
                                                            EntityRenderLayer nextLayer) override {
                drawable = std::move(next);
                layer = nextLayer;
                return {};
            }
            std::optional<Drawable> drawable;
            EntityRenderLayer layer = 0;
            float alpha = 1.0f;
        } sink;
        auto draws = [&](Projectile& projectile, float alpha, int frame, Vec2F size) {
            sink.alpha = alpha;
            sink.drawable.reset();
            auto result = projectile.render(sink);
            if (!GameTest::check(result && sink.drawable && sink.drawable->is_image(),
                                 result ? "submit a projectile image" : result.error().what()))
                return false;
            auto const& image = sink.drawable->image_part();
            return GameTest::
                check(AssetPath::join(image.image) ==
                              Star::format("/projectile-render-probe.png:{}fx?scalenearest=2;1",
                                           frame) &&
                          image.transformation * (size / 2.0f) == Vec2F() &&
                          sink.drawable->position == position &&
                          sink.layer == RENDER_LAYER_PROJECTILE,
                      "sample the expected processed frame centered at the projectile");
        };
        auto damageEnabled = [](Projectile const& projectile, bool expected) {
            auto damage = projectile.damage_sources();
            return GameTest::check(damage && damage->empty() != expected,
                                   "damage follows the logical animation phase");
        };

        auto held = makeProjectile("display-static", EntityMode::Master);
        ASSERT_TRUE(held) << held.error().what();
        ASSERT_TRUE((*held)->update(0.25f, 1));
        ASSERT_TRUE(draws(**held, 1, 0, {4, 2}));
        EXPECT_EQ((*held)->should_destroy(), false);
        ASSERT_TRUE((*held)->update(0.25f, 2));
        EXPECT_EQ((*held)->should_destroy(), true);

        // The wire carries the instance override, not the receiving catalog's frame layout.
        for (auto rules : {NetCompatibilityRules(LEGACY_VERSION),
                           NetCompatibilityRules(OPEN_PROTOCOL_VERSION)}) {
            auto donor =
                makeProjectile("display-stages", EntityMode::Master, {{"animationCycle", 0}});
            ASSERT_TRUE(donor) << donor.error().what();
            auto store = (*donor)->net_store(rules);
            ASSERT_TRUE(store) << store.error().what();
            auto remote = (*database)->net_load_projectile(*store, rules);
            ASSERT_TRUE(remote) << remote.error().what();
            (*remote)->set_initial_position(position);
            ASSERT_TRUE(
                (*remote)->init(**world, EntityId(initialized.size() + 1), EntityMode::Slave));
            initialized.push_back(*remote);
            for (unsigned step = 1; step <= 3; ++step) {
                ASSERT_TRUE((*remote)->update(0.375f, step));
                ASSERT_TRUE(draws(**remote, 0.5f, 0, {4, 2}));
                ASSERT_TRUE(draws(**remote, 1, 0, {4, 2}));
                ASSERT_TRUE(damageEnabled(**remote, step < 3));
            }
        }

        auto single = makeProjectile("display-single", EntityMode::Master);
        auto stages =
            makeProjectile("display-stages", EntityMode::Master, {{"animationCycle", 0.5}});
        auto initialOverride =
            makeProjectile("display-loop", EntityMode::Slave, {{"timeToLive", -0.125}});
        auto negativeTtl =
            makeProjectile("display-loop", EntityMode::Slave, {{"timeToLive", 0.125}});
        auto edge = makeProjectile("display-edge", EntityMode::Slave);
        auto legacyFloat = makeProjectile("display-float", EntityMode::Slave);
        if (!GameTest::
                check(single && stages && initialOverride && negativeTtl && edge && legacyFloat,
                      "initialize static, phased, overridden, looping, and non-looping animations"))
            return;
        if (!GameTest::check(bool((*single)->update(0.375f, 1)),
                             "advance a single-frame projectile") ||
            !draws(**single, 0.5f, 0, {4, 2}) || !draws(**single, 1, 0, {4, 2}) ||
            !draws(**initialOverride, 0.5f, 0, {4, 2}) ||
            !GameTest::check(bool((*initialOverride)->update(0.125f, 1)),
                             "advance past the stored spawn frame") ||
            !draws(**initialOverride, 0, 0, {4, 2}) || !draws(**initialOverride, 1, 1, {8, 2}))
            return;

        // A non-interpolated packet arrives before the replica's tick. Its
        // controller already contains the new rotation when update starts.
        auto sender = makeProjectile("display-loop", EntityMode::Master);
        auto replica = makeProjectile("display-loop", EntityMode::Slave);
        ASSERT_TRUE(sender && replica);
        auto& shot = **replica;
        std::uint64_t version = 0;
        auto receive = [&](float rotation, std::uint64_t step) {
            (*sender)->movement_controller().set_rotation(rotation);
            auto packet = (*sender)->write_net_state(version);
            if (!packet)
                return false;
            version = packet->second;
            return shot.read_net_state(packet->first) && shot.update(0.125f, step);
        };
        ASSERT_TRUE(receive(3.f, 1));
        ASSERT_TRUE(receive(-3.f, 2));
        auto const before = shot.snapshot_net_state();
        ASSERT_TRUE(before);
        auto checkPose = [&](float alpha, int frame, float angle) {
            sink.alpha = alpha;
            sink.drawable.reset();
            ASSERT_TRUE(shot.render(sink));
            ASSERT_TRUE(sink.drawable && sink.drawable->is_image());
            EXPECT_EQ(sink.drawable->position, position);
            auto const& image = sink.drawable->image_part();
            EXPECT_EQ(AssetPath::join(image.image),
                      Star::format("/projectile-render-probe.png:{}fx?scalenearest=2;1", frame));
            auto const& matrix = image.transformation;
            auto center = matrix.transform_point(frame == 0 ? Vec2F(2, 1) : Vec2F(4, 1));
            EXPECT_NEAR(center[0], 0.f, 1e-6f);
            EXPECT_NEAR(center[1], 0.f, 1e-6f);
            auto axis =
                matrix.transform_point(Vec2F(TILE_PIXELS, 0)) - matrix.transform_point(Vec2F{});
            EXPECT_NEAR(axis[0], std::cos(angle), 1e-5f);
            EXPECT_NEAR(axis[1], std::sin(angle), 1e-5f);
        };
        checkPose(0.f, 0, 3.f);
        checkPose(.5f, 0, std::numbers::pi_v<float>);
        checkPose(1.f, 1, -3.f);
        checkPose(.5f, 0, std::numbers::pi_v<float>);
        auto const after = shot.snapshot_net_state();
        ASSERT_TRUE(after);
        EXPECT_EQ(before->first, after->first);
        EXPECT_FLOAT_EQ(shot.movement_controller().rotation(), -3.f);
        shot.movement_controller().reset_presentation();
        checkPose(0.f, 1, -3.f);
        ASSERT_TRUE(receive(1.f, 3));
        ASSERT_TRUE(receive(2.f, 4));
        checkPose(.5f, 1, 1.5f);
        shot.reset_presentation();
        checkPose(0.f, 0, 2.f);

        if (!GameTest::check(bool((*stages)->update(0.125f, 1)), "advance inside windup") ||
            !damageEnabled(**stages, false) || !draws(**stages, 1, 0, {4, 2}) ||
            !GameTest::check(bool((*stages)->update(0.25f, 2)),
                             "enter the loop using the overridden cycle") ||
            !damageEnabled(**stages, true) || !draws(**stages, 1, 2, {4, 2}) ||
            !draws(**stages, 0, 0, {4, 2}) || !draws(**stages, 0.5f, 2, {4, 2}) ||
            !GameTest::check((*stages)->update(0.125f, 3) && (*stages)->update(0.125f, 4),
                             "wrap the cycle and enter winddown") ||
            !damageEnabled(**stages, false) || !draws(**stages, 0, 1, {8, 2}))
            return;
        sink.alpha = 1.0f;
        sink.drawable.reset();
        if (!GameTest::check(!(*stages)->render(sink) && !sink.drawable,
                             "a missing displayed frame publishes nothing"))
            return;
        if (!GameTest::check(writeFrames(true) && (*root)->reload(),
                             "reload a repaired frame and replace old frame geometry") ||
            !draws(**stages, 1, 3, {4, 2}) || !draws(**single, 1, 0, {6, 2}) ||
            !GameTest::check(bool((*stages)->update(0.25f, 5)),
                             "advance to the last winddown frame") ||
            !draws(**stages, 1, 4, {4, 2}))
            return;
        if (!GameTest::check(bool((*negativeTtl)->update(0.5f, 1)),
                             "advance the slave past zero TTL") ||
            !draws(**negativeTtl, 1, 1, {8, 2}) || !damageEnabled(**negativeTtl, false) ||
            !GameTest::check(bool((*edge)->update(0.125f, 1)),
                             "age beyond a non-looping animation with the maximum final index") ||
            !draws(**edge, 1, std::numeric_limits<int>::max(), {4, 2}) ||
            !GameTest::check(bool((*legacyFloat)->update(0.7f, 1)),
                             "sample a non-looping float rounding boundary"))
            return;
        draws(**legacyFloat, 1, 7, {4, 2});
    });

}  // namespace
