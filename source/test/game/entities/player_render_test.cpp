#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.anchorable_entity;
import star.armor_wearer;
import star.armors;
import star.asset_path;
import star.assets;
import star.audio;
import star.buffer;
import star.byte_array;
import star.casting;
import star.collision_block;
import star.color;
import star.directives;
import star.drawable;
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.humanoid;
import star.image;
import star.inventory_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.json;
import star.list;
import star.logging;
import star.lua;
import star.lua_root;
import star.material_types;
import star.matrix3;
import star.mixer;
import star.monster;
import star.monster_database;
import star.movement_controller;
import star.net_compatibility;
import star.npc;
import star.npc_database;
import star.object;
import star.object_database;
import star.particle;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.player_lua_bindings;
import star.poly;
import star.random;
import star.statistics;
import star.status_controller;
import star.status_controller_lua_bindings;
import star.status_types;
import star.rect;
import star.root;
import star.root_base;
import star.string;
import star.string_view;
import star.test_assets;
import star.test_player_world;
import star.vector;
import star.world_server;
import star.world_tiles;

using namespace Star;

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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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
        auto equippedError =
            with_entity_context(EntityException("equipment probe", false), player, "update");
        auto const& detail = equippedError.diagnostic_summary()->entity;
        if (!fixture
                 .check(detail && detail->species == player.species().utf8() &&
                            detail->configPath == "/player.config" &&
                            !detail->configProvider.empty() && detail->uniqueId.empty() &&
                            detail->name.empty() &&
                            equippedError.what().contains("apextier1head") &&
                            !equippedError.what().contains(inventoryMarker.utf8()),
                        "diagnostics show the worn item without its parameters or player identity"))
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

const GameTestRegistration PLAYER_LUA_IMAGE_SOURCES(
    "HumanoidRenderTest", "LuaImageErrorsKeepLocalPlayerAndScaledParentCallsOffTheWire",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(
            write_test_assets(overlay, {{"_metadata", R"({"name":"player_image_owner"})"},
                                        // The probe is the sole primary writer during tick_master.
                                        {"player.config.patch", R"([
                        {"op":"replace","path":"/genericScriptContexts","value":{}},
                        {"op":"replace","path":"/statusControllerSettings/primaryScriptSources","value":[]}
                      ])"},
                                        {"player-image.lua", R"LUA(function paint()
  player.setBodyDirectives("?replace;010=373737;110=1c1d1c.2")
  player.setHairDirectives("?hueshift=20")
end
function tint()
  player.setBodyDirectives("")
  status.setPrimaryDirectives("?scalenearest=2?replace;010=373737;110=1c1d1c.2")
end)LUA"}}));
        auto settings = fixture.root_settings();
        settings.assetsSettings.missingImage = {};
        auto root = create_private_overlay_root(std::move(settings), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        PlayerWorldContext setup;
        auto entered = setup.init(**root);
        ASSERT_TRUE(entered) << entered.error().what();
        auto& player = *setup.player;
        struct Body final : NullRenderCallback {
            AssetPath path;
            std::expected<void, StarException> add_drawable(Drawable drawable,
                                                            EntityRenderLayer) override {
                if (drawable.is_image()) {
                    auto& image = drawable.image_part().image;
                    if (image.render.part && image.render.part->name == "body")
                        path = std::move(image);
                }
                return {};
            }
        } painted, tinted;
        AssetPath replicaPath;
        {
            auto lua = LuaRoot::create(**root);
            ASSERT_TRUE(lua);
            auto context = (*lua)->create_context(StringList{"/player-image.lua"});
            ASSERT_TRUE(context) << context.error().what();
            auto callbacks = lua_bindings::make_player_callbacks(**root, player);
            ASSERT_TRUE(callbacks);
            ASSERT_TRUE(context->set_callbacks("player", *callbacks));
            auto status =
                lua_bindings::make_status_controller_callbacks(player.status_controller());
            ASSERT_TRUE(status);
            ASSERT_TRUE(context->set_callbacks("status", *status));
            auto applied = context->eval<void>("paint()");
            ASSERT_TRUE(applied) << applied.error().what();
            auto rendered = player.render(painted);
            ASSERT_TRUE(rendered) << rendered.error().what();
            ASSERT_FALSE(painted.path.basePath.empty());

            NetCompatibilityRules rules(OPEN_PROTOCOL_VERSION);
            auto stored = player.net_store(rules);
            ASSERT_TRUE(stored);
            auto replica = setup.factory->net_load_player(*stored, rules);
            ASSERT_TRUE(replica) << replica.error().what();
            auto const& remote = (*replica)->identity().bodyDirectives;
            EXPECT_EQ(player.identity().bodyDirectives, remote);
            EXPECT_FALSE(remote.script_source());
            auto portrait = (*replica)->humanoid()->render_portrait(PortraitMode::FullNude);
            ASSERT_TRUE(portrait) << portrait.error().what();
            for (auto const& drawable : *portrait) {
                if (!drawable.is_image())
                    continue;
                auto const& path = drawable.image_part().image;
                if (path.render.part && path.render.part->name == "body")
                    replicaPath = path;
            }
            ASSERT_EQ(replicaPath, painted.path);

            auto replaced = context->eval<void>("tint()");
            ASSERT_TRUE(replaced) << replaced.error().what();
            auto updated = player.update(1.f / 60, 0);
            ASSERT_TRUE(updated) << updated.error().what();
            auto drawn = player.render(tinted);
            ASSERT_TRUE(drawn) << drawn.error().what();
            ASSERT_FALSE(tinted.path.basePath.empty());
            EXPECT_FALSE(AssetPath::join(tinted.path).utf8().contains("scalenearest"));
            ASSERT_TRUE(AssetPath::join(tinted.path).utf8().contains("1c1d1c.2"))
                << AssetPath::join(tinted.path).utf8();
        }
        // The Lua state is gone; even a cache hit on the exact same image
        // must use the submitting layer's call site, not the first failure's.
        auto check = [&](AssetPath const& path, std::string_view api, int line) {
            SCOPED_TRACE(api);
            auto failed = (*assets)->image(path);
            ASSERT_FALSE(failed);
            EXPECT_TRUE(exception_summary(failed.error()).contains("Invalid hex digit"));
            auto const& call = failed.error().diagnostic_summary()->imageCall;
            ASSERT_TRUE(call);
            EXPECT_EQ(call->api, api);
            EXPECT_TRUE(call->source.ends_with("/player-image.lua"));
            EXPECT_TRUE(call->provider.contains("player_image_owner"));
            EXPECT_EQ(call->line, line);
        };
        check(painted.path, "setBodyDirectives", 2);
        auto failed = (*assets)->image(replicaPath);
        ASSERT_FALSE(failed);
        EXPECT_FALSE(failed.error().diagnostic_summary()->imageCall);
        check(tinted.path, "setPrimaryDirectives", 7);
    });

const GameTestRegistration PLAYER_WEARABLE_SOURCES(
    "HumanoidRenderTest", "PlayerAndPortraitKeepDistinctSlotsForSharedArmorImages",
    [](GameTest& fixture) {
        PlayerWorldContext setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto& player = *setup.player;
        auto items = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        auto descriptor =
            ItemDescriptor::create("apextier1head", 1, JsonObject{{"hideInVanillaSlots", false}});
        ASSERT_TRUE(descriptor);
        String helmet;
        for (auto slot : {EquipmentSlot::HeadCosmetic, EquipmentSlot::Cosmetic12}) {
            auto item = (*items)->item(*descriptor);
            ASSERT_TRUE(item && *item);
            auto head = as_ref<HeadArmor>(**item);
            ASSERT_TRUE(head);
            helmet = AssetPath::split(head->get().frameset(player.humanoid()->identity().gender))
                         .basePath;
            ASSERT_EQ(player.inventory()->set_item(slot, *item), true);
            player.inventory()->set_equipment_visibility(slot, true);
        }
        ASSERT_TRUE(player.refresh_armor());
        ASSERT_TRUE(player.refresh_humanoid());
        auto body = player.humanoid()->get_body_from_identity();
        auto check = [&](List<Drawable> const& drawables) {
            bool sawBody = false;
            std::vector<std::string> slots;
            for (auto const& drawable : drawables) {
                if (!drawable.is_image())
                    continue;
                auto const& image = drawable.image_part().image;
                auto const& part = image.render.part;
                if (image.basePath == helmet) {
                    ASSERT_TRUE(part);
                    EXPECT_EQ(part->item, "apextier1head");
                    slots.push_back(part->slot);
                } else if (image.basePath == body) {
                    ASSERT_TRUE(part);
                    EXPECT_EQ(part->name, "body");
                    EXPECT_TRUE(part->slot.empty());
                    EXPECT_TRUE(part->item.empty());
                    sawBody = true;
                }
            }
            EXPECT_TRUE(sawBody);
            std::sort(slots.begin(), slots.end());
            EXPECT_EQ(slots, (std::vector<std::string>{"cosmetic12", "headCosmetic"}));
        };
        struct Sink final : NullRenderCallback {
            List<Drawable> drawables;
            std::expected<void, StarException> add_drawable(Drawable drawable,
                                                            EntityRenderLayer) override {
                drawables.push_back(std::move(drawable));
                return {};
            }
        } sink;
        auto rendered = player.render(sink);
        ASSERT_TRUE(rendered) << rendered.error().what();
        check(sink.drawables);
        auto portrait = player.portrait(PortraitMode::Full);
        ASSERT_TRUE(portrait) << portrait.error().what();
        check(*portrait);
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
            ASSERT_TRUE((*humanoid)->set_wearable_from_chest(std::to_underlying(
                                                                 EquipmentSlot::ChestCosmetic),
                                                             chest->get(), identity.gender));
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
                            auto const& part = drawable.image_part().image.render.part;
                            ASSERT_TRUE(part);
                            EXPECT_EQ(part->name, "backSleeve");
                            EXPECT_EQ(part->slot, "chestCosmetic");
                            EXPECT_EQ(part->item, chestName.utf8());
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto writeAsset = [&](String const& name, String const& source) {
            return File::write_file(source, File::relative_to(overlay, name));
        };
        Buffer png;
        ASSERT_TRUE(Image::filled(Vec2U(88, 8), {255, 255, 255, 255})
                        .write_png(fixture.root().logger(), png));
        ASSERT_TRUE(
            File::write_file(png.take_data(), File::relative_to(overlay, "tech-layer-probe.png")));
        ASSERT_TRUE(writeAsset("tech-layer-probe.frames", R"({
          "frameGrid":{"size":[8,8],"dimensions":[11,1],"names":[
            ["a-back-low","a-back-high","a-zero","a-front-0","a-front-1","b-back","b-front",
             "rear-0","rear-1","fore-0","fore-1"]
          ]}
        })"));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "player")));
        ASSERT_TRUE(writeAsset("player/stat_primary.animation.patch", R"({
          "version":1,
          "animatedParts":{
            "stateTypes":{"pose":{"default":"on","states":{"on":{"frames":2,"cycle":0.025}}}},
            "parts":{
              "rear":{"properties":{"image":"/tech-layer-probe.png:rear-<frameIndex>","zLevel":-1},
                      "partStates":{"pose":{"on":{}}}},
              "fore":{"properties":{"image":"/tech-layer-probe.png:fore-<frameIndex>","zLevel":0},
                      "partStates":{"pose":{"on":{}}}}
            }
          }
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

        auto root = headless_player_root(fixture, *directory,
                                         {JsonObject{{"op", "add"},
                                                     {"path", "/statusControllerSettings/"
                                                              "primaryAnimationIncludeBack"},
                                                     {"value", true}}});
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
        StringList expected{"rear-0", "a-back-low", "a-back-high", "b-back", "rig",
                            "a-zero", "a-front-0",  "b-front",     "fore-0"};
        auto before = render(0.f);
        ASSERT_TRUE(before) << before.error().what();
        EXPECT_EQ(sink.frames, expected);
        expected[0] = "rear-1";
        expected[6] = "a-front-1";
        expected[8] = "fore-1";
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
        EXPECT_EQ(sink.frames, (StringList{"rear-1", "a-back-low", "a-back-high", "b-back",
                                           "a-zero", "a-front-1", "b-front", "fore-1"}));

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

const GameTestRegistration PLAYER_EVENT_RECOVERY(
    "HumanoidRenderTest", "PlayerEventFailuresRespectPickupAndSinkProgress", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto isolated = effect_test_root(fixture, *directory,
            {{"player.config.patch", R"([
              {"op":"replace","path":"/genericScriptContexts","value":{}},
              {"op":"replace","path":"/effectsAnimator","value":"/no-pickup.animation"},
              {"op":"replace","path":"/footstepSensor","value":[0,4]}
            ])"},
             {"no-pickup.animation", "{}"},
             {"client.config.patch", R"([
              {"op":"replace","path":"/defaultFootstepSound","value":"/missing-step.wav"}
            ])"}}, true);
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;
        PlayerWorldContext setup;
        auto entered = setup.init(root, Vec2F(1024, 1030));
        ASSERT_TRUE(entered) << entered.error().what();
        auto& player = *setup.player;
        auto statistics = Statistics::create(root, *directory);
        ASSERT_TRUE(statistics);
        player.set_statistics(*statistics);
        auto items = root.content().get<ItemDatabase>();
        auto descriptor = ItemDescriptor::create("perfectlygenericitem", 2);
        ASSERT_TRUE(items && descriptor);
        auto item = (*items)->item(*descriptor);
        ASSERT_TRUE(item && *item);
        auto before = player.has_count_of_item(*descriptor);
        auto pickup = player.pickup_items(*item, false);
        ASSERT_TRUE(pickup) << pickup.error().what();
        EXPECT_FALSE(*pickup);
        EXPECT_EQ(player.has_count_of_item(*descriptor), before + 2);
        auto messages = player.pull_queued_item_drops();
        ASSERT_EQ(messages.size(), 1u);
        EXPECT_EQ(messages.front()->name(), "perfectlygenericitem");

        class Warnings final : public LogSink {
        public:
            std::expected<void, StarException> log(std::string_view text, LogLevel level) override {
                if (level != LogLevel::Warn)
                    return {};
                if (text.contains("Skipping player callback sound") &&
                    std::exchange(rejectFirst, false))
                    return std::unexpected(JsonException("warning sink rejected callback"));
                if (text.contains("Skipping player footstep") && text.contains("/missing-step.wav"))
                    ++footsteps;
                return {};
            }
            bool rejectFirst = true;
            unsigned footsteps = 0;
        };
        auto warnings = std::make_shared<Warnings>();
        warnings->set_level(LogLevel::Warn);
        root.logger().add_sink(warnings);
        auto removeSink = make_scope_exit([&] { root.logger().remove_sink(warnings); });

        EffectEventSink sink;
        ASSERT_TRUE(player.add_sound("/loop.wav"));
        ASSERT_TRUE(player.add_sound("/missing-callback.wav"));
        ASSERT_TRUE(player.add_sound("/loop.wav"));
        ASSERT_TRUE(player.add_sound("/loop.wav"));
        Particle first;
        first.position = {1, 2};
        Particle second;
        second.position = {3, 4};
        ASSERT_TRUE(player.add_particles({first, second}));
        auto rejected = player.collect_render_events(sink);
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(rejected.error().has_related_error());
        ASSERT_EQ(sink.accepted, "a");
        sink.failAt = 1;
        ASSERT_FALSE(player.collect_render_events(sink));
        ASSERT_TRUE(sink.rejectedAudio);
        sink.failAt = 4;
        ASSERT_FALSE(player.collect_render_events(sink));
        ASSERT_EQ(sink.accepted, "aaap");
        EXPECT_EQ(sink.sounds[1], sink.rejectedAudio);
        EXPECT_EQ(sink.rejectedParticle, second.position);
        ASSERT_TRUE(player.collect_render_events(sink));
        ASSERT_TRUE(player.collect_render_events(sink));
        EXPECT_EQ(sink.accepted, "aaapp");
        EXPECT_EQ(sink.particles, (List<Vec2F>{first.position, second.position}));

        auto& world = *setup.world;
        ASSERT_TRUE(world.generate_region(RectI::with_size({1016, 1016}, {20, 28})));
        ASSERT_TRUE(world.set_dungeon_gravity(NO_DUNGEON_ID, 60.f));
        for (int x = 1020; x <= 1028; ++x) {
            auto tile = world.modify_server_tile({x, 1023});
            ASSERT_TRUE(tile && *tile);
            (*tile)->get().foreground = STRUCTURE_MATERIAL_ID;
            (*tile)->get().update_collision(CollisionKind::Block);
        }
        player.movement_controller().set_velocity({0, -12});
        // The motor consumes the collision from the previous tick. A contact
        // alone is not yet the Fall -> Idle transition that emits the sound.
        bool fell = false;
        for (unsigned tick = 1; tick <= 60; ++tick) {
            auto update = player.update(1.f / 60.f, tick);
            ASSERT_TRUE(update) << update.error().what();
            fell |= player.current_state() == Player::State::Fall;
            if (fell && player.current_state() == Player::State::Idle)
                break;
        }
        ASSERT_TRUE(fell);
        ASSERT_EQ(player.current_state(), Player::State::Idle);
        ASSERT_TRUE(player.movement_controller().on_ground());
        ASSERT_TRUE(player.add_sound("/loop.wav"));
        ASSERT_TRUE(player.collect_render_events(sink));
        ASSERT_TRUE(player.collect_render_events(sink));
        EXPECT_EQ(warnings->footsteps, 1u);
        EXPECT_EQ(sink.accepted, "aaappa");
    });

const GameTestRegistration PLAYER_DEATH_PARTICLE_BURST(
    "HumanoidRenderTest", "PlayerLuaSelectsAndClearsDeathParticles", [](GameTest& fixture) {
        PlayerWorldContext setup;
        ASSERT_TRUE(setup.init(fixture.root()));
        auto& player = *setup.player;
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua);
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context);
        auto callbacks = lua_bindings::make_player_callbacks(fixture.root(), player);
        ASSERT_TRUE(callbacks);
        ASSERT_TRUE(context->set_callbacks("player", *callbacks));

        struct Sink final : NullRenderCallback {
            StringList particles;
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                particles.push_back(std::move(particle.string));
                return {};
            }
        };
        auto checkBurst = [&](String const& script, StringList const& expected) {
            auto result = context->eval<void>(script);
            ASSERT_TRUE(result) << result.error().what();
            Sink sink;
            ASSERT_TRUE(player.destroy(sink));
            EXPECT_EQ(sink.particles, expected);
        };
        checkBurst(R"LUA(
          local function emitter(text)
            return {particles = {{particle = {type = "text", text = text}}}}
          end
          player.setHumanoidParameters({
            deathParticles = "normal",
            particleEmitters = {normal = emitter("default"), custom = emitter("override")}
          })
          player.refreshHumanoidParameters()
          player.setDeathParticleBurst("custom")
          assert(not pcall(player.setDeathParticleBurst, {}))
        )LUA",
                   {"override"});
        checkBurst("player.setDeathParticleBurst(nil)", {});
        checkBurst("player.refreshHumanoidParameters()", {"default"});
        checkBurst("player.setDeathParticleBurst()", {});
        checkBurst(R"LUA(
          player.setHumanoidParameters({particleEmitters = {mixed = {particles = {
            {particle = {type = "text", text = "first"}},
            {particle = "missing-death-particle"},
            {particle = {type = "text", text = "last"}}
          }}}})
          player.refreshHumanoidParameters()
          player.setDeathParticleBurst("mixed")
        )LUA", {"first", "last"});
        EXPECT_FALSE(player.humanoid()->particles("mixed"));
        struct Reject final : NullRenderCallback {
            std::expected<void, StarException> add_particle(Particle&&) override {
                return std::unexpected(JsonException("death sink unavailable"));
            }
        } reject;
        auto failed = player.destroy(reject);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().what().contains("death sink unavailable"));
    });

const GameTestRegistration STATUS_EFFECT_DRAWABLE_LAYERS(
    "HumanoidRenderTest", "StatusPartsWrapActorsAndDowngradeOnRemotePlayers",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        Buffer png;
        ASSERT_TRUE(Image::filled(Vec2U(8, 8), {255, 255, 255, 255})
                        .write_png(fixture.root().logger(), png));
        ASSERT_TRUE(File::write_file(png.take_data(), File::relative_to(overlay, "wrap.png")));
        auto asset = [&](String const& name, String const& data) {
            return File::write_file(data, File::relative_to(overlay, name));
        };
        // The high-Z child must stay behind the body with its negative-Z parent.
        ASSERT_TRUE(asset("wrap.animation", R"({
          "version":1,"animatedParts":{"parts":{
            "behind":{"properties":{"image":"wrap.png","zLevel":-1,
              "imageParts":{"rim":{"image":"wrap.png","zLevel":12}}}},
            "ahead":{"properties":{"image":"wrap.png","fullbright":true}}
          }}
        })"));
        ASSERT_TRUE(asset(
            "wrap.statuseffect",
            R"({"name":"wrap-probe","animationConfig":"wrap.animation","includeBack":true})"));
        ASSERT_TRUE(asset("old.statuseffect",
                          R"({"name":"old-probe","animationConfig":"wrap.animation"})"));
        ASSERT_TRUE(asset("broken.statuseffect",
                          R"({"name":"broken-probe","animationConfig":"broken.animation"})"));
        ASSERT_TRUE(asset("broken.animation", R"({"animatedParts":{"stateTypes":false}})"));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        ASSERT_TRUE(setup.init(**root));
        auto& player = *setup.player;
        struct Sink final : NullRenderCallback {
            std::string order;
            AssetRenderContext source;
            std::expected<void, StarException> add_drawable(Drawable drawable,
                                                            EntityRenderLayer layer) override {
                if (drawable.is_image()) {
                    auto const& image = drawable.image_part().image;
                    if (image.basePath == "/wrap.png") {
                        EXPECT_EQ(image.render.id, source.id);
                        EXPECT_EQ(image.render.master, source.master);
                        EXPECT_EQ(image.render.type, source.type);
                        EXPECT_EQ(image.render.layer, layer);
                        EXPECT_TRUE(image.render.part);
                        order += drawable.fullbright ? 'F' : 'B';
                    } else if (order.empty() || order.back() != 'R')
                        order += 'R';
                }
                return {};
            }
        };
        auto check = [](auto& actor, std::string_view expected) {
            Sink sink;
            sink.source = entity_render_context(actor);
            auto rendered = actor.render(sink);
            ASSERT_TRUE(rendered) << rendered.error().what();
            EXPECT_EQ(sink.order, expected);
        };

        auto npcs = (*root)->content().get<NpcDatabase>();
        auto monsters = (*root)->content().get<MonsterDatabase>();
        ASSERT_TRUE(npcs && monsters);
        auto villager = (*npcs)->generate_npc_variant("human", "villager", 1, 1234, JsonObject{});
        ASSERT_TRUE(villager);
        villager->scripts.clear();
        auto npc = (*npcs)->create_npc(std::move(*villager));
        auto variant =
            (*monsters)->monster_variant("poptop", 1234, JsonObject{{"scripts", JsonArray{}}});
        ASSERT_TRUE(variant);
        auto monster = (*monsters)->create_monster(std::move(*variant), 1);
        ASSERT_TRUE(npc && monster);
        ASSERT_TRUE(setup.world->add_entity(*npc, 71));
        ASSERT_TRUE(setup.world->add_entity(*monster, 72));
        auto wrap = [&](auto& actor) {
            auto added = actor.status_controller().add_ephemeral_effect({"broken-probe", 60});
            ASSERT_TRUE(added) << added.error().what();
            EXPECT_TRUE(actor.status_controller().unique_status_effect_active("broken-probe"));
            ASSERT_TRUE(actor.status_controller().add_ephemeral_effect({"wrap-probe", 60}));
            check(actor, "BBRF");
        };
        wrap(**npc);
        wrap(**monster);
        wrap(player);

        constexpr std::array RULES{
            NetCompatibilityRules(LEGACY_VERSION), NetCompatibilityRules(18u),
            NetCompatibilityRules(19u), NetCompatibilityRules(21u),
            NetCompatibilityRules(OPEN_PROTOCOL_VERSION).with_status_effect_names(true)};
        std::array<std::shared_ptr<Player>, RULES.size()> remotes;
        std::array<std::uint64_t, RULES.size()> versions{};
        auto cleanup = make_scope_exit([&] {
            for (auto const& remote : remotes)
                if (remote)
                    EXPECT_TRUE(remote->uninit());
        });
        for (std::size_t i = 0; i < RULES.size(); ++i) {
            auto stored = player.net_store(RULES[i]);
            ASSERT_TRUE(stored);
            auto loaded = setup.factory->net_load_player(*stored, RULES[i]);
            ASSERT_TRUE(loaded) << loaded.error().what();
            remotes[i] = *loaded;
            ASSERT_TRUE(remotes[i]->init(*setup.world, 101 + i, EntityMode::Slave));
        }
        auto replicate = [&](bool withLegacyEffect) {
            for (std::size_t i = 0; i < RULES.size(); ++i) {
                SCOPED_TRACE(RULES[i].version());
                auto packet = player.write_net_state(versions[i], RULES[i]);
                ASSERT_TRUE(packet) << packet.error().what();
                versions[i] = packet->second;
                ASSERT_TRUE(remotes[i]->read_net_state(packet->first, 0.f, RULES[i]));
                EXPECT_EQ(remotes[i]->status_controller().unique_status_effect_active("broken-probe"),
                          RULES[i].supports_status_effect_names());
                auto expected = RULES[i].version() < 19 ? "RBBF" : "BBRF";
                check(*remotes[i], std::string(expected) + (withLegacyEffect ? "BBF" : ""));
            }
        };
        replicate(false);
        ASSERT_TRUE(player.status_controller().add_ephemeral_effect({"old-probe", 60}));
        check(player, "BBRFBBF");
        replicate(true);
    });

const GameTestRegistration PLAYER_COMPONENT_FAILURES(
    "ActorRegistration", "PlayerRetiresOnlyFaultedSessionsAndFinishesTeleport",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto asset = [&](String const& name, String const& data) {
            return File::write_file(data, File::relative_to(overlay, name));
        };
        ASSERT_TRUE(asset("player.config.patch", R"([
          {"op":"replace","path":"/genericScriptContexts","value":{
            "brokenInit":"/init.lua","brokenTurn":"/turn.lua","brokenPost":"/post.lua",
            "brokenMessage":"/message.lua","brokenRefresh":"/refresh.lua",
            "brokenExit":"/exit.lua","healthy":"/healthy.lua"}}
        ])"));
        ASSERT_TRUE(asset("init.lua", R"(
            function init() storage.started = true; error("init probe") end
        )"));
        ASSERT_TRUE(asset("turn.lua", R"(
            function init() script.setUpdateDelta(1) end
            function update()
              storage.ticks = (storage.ticks or 0) + 1
              mcontroller.setAutoClearControls(false)
              mcontroller.controlAcceleration({80,0})
              error("turn probe")
            end
        )"));
        ASSERT_TRUE(asset("post.lua", R"(
            function postUpdate() storage.post = true; error("post probe") end
        )"));
        ASSERT_TRUE(asset("message.lua", R"(
            function init()
              message.setHandler("failProbe", function()
                storage.seen = true
                error("message probe")
              end)
            end
        )"));
        ASSERT_TRUE(asset("refresh.lua", R"(
            function refreshHumanoidParameters()
              storage.refresh = true
              error("refresh probe")
            end
        )"));
        ASSERT_TRUE(asset("exit.lua", R"(
            function uninit() storage.exited = true; error("exit probe") end
        )"));
        ASSERT_TRUE(asset("healthy.lua", R"(
            function init()
              message.setHandler("healthyProbe", function() return "alive" end)
            end
            function postUpdate()
              player.setProperty("posts", player.getProperty("posts", 0) + 1)
            end
        )"));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        auto entered = setup.init(**root, Vec2F{1024, 1024});
        ASSERT_TRUE(entered) << entered.error().what();
        auto& player = *setup.player;
        auto connection = setup.world->connection();
        auto failed = player.receive_message(connection, "failProbe", {});
        ASSERT_TRUE(failed) << failed.error().what();
        EXPECT_FALSE(*failed);
        ASSERT_TRUE(player.refresh_humanoid_parameters());
        for (int n = 1; n <= 3; ++n) {
            auto updated = setup.world->update(0.125f);
            ASSERT_TRUE(updated) << updated.error().what();
            EXPECT_EQ(player.get_generic_property("posts"), Json(n));
            EXPECT_FLOAT_EQ(player.movement_controller().x_velocity(), 0.f);
        }
        auto response = player.receive_message(connection, "healthyProbe", {});
        ASSERT_TRUE(response && *response);
        ASSERT_TRUE(player.teleport_out("absent-probe"));
        ASSERT_TRUE(player.teleport_in());
        for (int tick = 0; tick < 60 && player.is_teleporting(); ++tick)
            ASSERT_TRUE(setup.world->update(0.125f));
        EXPECT_FALSE(player.is_teleporting());
        ASSERT_TRUE(setup.world->remove_entity(player.entity_id(), false));
        setup.initialized = false;
        auto saved = player.disk_store();
        ASSERT_TRUE(saved) << saved.error().what();
        EXPECT_EQ(saved->query("genericScriptStorage.brokenInit.started"), Json(true));
        EXPECT_EQ(saved->query("genericScriptStorage.brokenTurn.ticks"), Json(1));
        EXPECT_EQ(saved->query("genericScriptStorage.brokenPost.post"), Json(true));
        EXPECT_EQ(saved->query("genericScriptStorage.brokenMessage.seen"), Json(true));
        EXPECT_EQ(saved->query("genericScriptStorage.brokenRefresh.refresh"), Json(true));
        EXPECT_EQ(saved->query("genericScriptStorage.brokenExit.exited"), Json(true));
    });

const GameTestRegistration REGISTERED_PLAYER_MOTION(
    "ActorRegistration", "PlayerPredictsWrappedAimBeforeScriptsAndPublishesPoseOnce",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"([
            {"op":"replace","path":"/genericScriptContexts","value":{"turn":"/turn.lua"}}
        ])"),
                                     File::relative_to(overlay, "player.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
            function init() script.setUpdateDelta(1) end
            function update()
              player.setProperty("movedX", mcontroller.position()[1])
              player.controlMovementState("duck")
              if player.getProperty("posts") then
                local x = mcontroller.position()
                player.controlAimPosition({x[1]+3, x[2]+2})
              end
            end
            function postUpdate()
              player.setProperty("posts", player.getProperty("posts", 0) + 1)
              player.controlMovementState("run")
            end
        )LUA"),
                                     File::relative_to(overlay, "turn.lua")));
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        PlayerWorldContext setup;
        auto entered = setup.init(**root, Vec2F{2047.5f, 1024});
        ASSERT_TRUE(entered) << entered.error().what();
        auto& player = *setup.player;
        auto& movement = player.movement_controller();
        ActorMovementParameters params;
        params.gravityEnabled = false;
        params.collisionEnabled = false;
        params.frictionEnabled = false;
        ASSERT_TRUE(movement.update_base_parameters(params));
        movement.set_velocity({12, 0});
        player.aim({0.5f, 1026});
        for (int n = 1; n <= 2; ++n) {
            auto updated = setup.world->update(0.125f);
            ASSERT_TRUE(updated) << updated.error().what();
            auto pos = player.position();
            EXPECT_EQ(player.get_generic_property("posts"), Json(n));
            EXPECT_EQ(player.get_generic_property("movedX"), Json(pos.x()));
            auto aim = player.aim_position();
            ASSERT_TRUE(aim);
            EXPECT_NE(pos.x(), 2047.5f);
            EXPECT_EQ(*aim - pos, Vec2F(n == 1 ? 1.f : 3.f, 2.f));
            EXPECT_EQ(player.humanoid()->state(), Humanoid::Duck);
            EXPECT_FALSE(movement.crouching());
            EXPECT_NE(player.current_state(), Player::State::Crouch);
        }
    });

const GameTestRegistration TRANSIENT_MOVEMENT_ANIMATION(
    "HumanoidRenderTest", "PlayerMovementRequestIsTransientRotatedAndNetworked",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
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
