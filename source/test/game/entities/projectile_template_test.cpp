import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.entity;
import star.file;
import star.force_regions;
import star.format;
import star.game_test;
import star.game_types;
import star.hash;
import star.json;
import star.list;
import star.movement_controller;
import star.net_compatibility;
import star.physics_entity;
import star.player_types;
import star.player_universe_map;
import star.poly;
import star.projectile;
import star.projectile_database;
import star.rect;
import star.root;
import star.status_types;
import star.string;
import star.test_world_server;
import star.tile_damage;
import star.tile_entity;
import star.uuid;
import star.vector;
import star.warping;
import star.world;
import star.world_storage;
import star.world_server;
#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration PROJECTILE_SOURCE_TRACE(
    "ProjectileLifecycle", "DelayedChildKeepsOriginalShooterAndGenerator", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        auto shooter = (*database)->create_projectile("grenade");
        auto alternate = (*database)->create_projectile("grenade");
        ASSERT_TRUE(shooter && alternate);
        auto ids = connection_entity_space(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(ids);
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        SpawnTarget const start = SpawnTargetPosition(Vec2F{1024, 1024});
        ASSERT_EQ((*world)->add_client(CLIENT, start, true), true);
        auto session = (*world)->connection_origin(CLIENT);
        auto first = session.for_player(ids->first);
        auto second = session.for_player(ids->first + 1);
        {
            OperationScope scope(**world, first);
            ASSERT_TRUE((*world)->add_entity(*shooter, 101));
        }
        {
            OperationScope scope(**world, second);
            ASSERT_TRUE((*world)->add_entity(*alternate, 102));
        }
        // A sender-only packet can identify a secondary player via the shooter.
        // A nested script cannot switch actors, nor can a reused connection ID.
        ASSERT_TRUE((*world)->remove_client(CLIENT));
        ASSERT_EQ((*world)->add_client(CLIENT, start, true), true);
        auto reconnected = (*world)->connection_origin(CLIENT);
        for (auto const& [sender, actor] : {std::pair{session, second}, std::pair{first, first},
                                            std::pair{reconnected, reconnected}}) {
            OperationScope scope(**world, sender);
            auto replica = (*database)->create_projectile("grenade");
            ASSERT_TRUE(replica);
            (*replica)->set_source_entity(102, false);
            ASSERT_TRUE((*replica)->init(**world, 104, EntityMode::Slave));
            EXPECT_EQ((*replica)->source_entity(), 102);
            EXPECT_EQ((*replica)->operation_origin(), actor);
            ASSERT_TRUE((*replica)->uninit());
        }
        auto excessive = Json::parse(R"({
          "actionOnReap":[{"action":"projectile","type":"grenade","delaySteps":4294967296}],
          "actionOnHit":[], "actionOnTimeout":[]
        })");
        ASSERT_TRUE(excessive);
        auto invalid = (*database)->create_projectile("grenade", *excessive);
        ASSERT_TRUE(invalid);
        ASSERT_TRUE((*world)->add_entity(*invalid, 104));
        auto rejected = (*invalid)->destroy({});
        ASSERT_FALSE(rejected);
        EXPECT_TRUE(std::string_view(rejected.error().what()).contains("delaySteps"));
        ASSERT_TRUE((*world)->remove_entity(104, false));
        auto parameters = Json::parse(R"({
          "actionOnReap":[{"action":"projectile","type":"grenade","delaySteps":1,
                           "config":{"periodicActions":[{"time":"invalid"}]}}],
          "actionOnHit":[], "actionOnTimeout":[]
        })");
        ASSERT_TRUE(parameters);
        auto parent = (*database)->create_projectile("grenade", *parameters);
        ASSERT_TRUE(parent);
        (*parent)->set_source_entity(101, false);
        {
            EntityTraceScope launcher("launcher");
            ASSERT_TRUE((*world)->add_entity(*parent, 103));
        }
        auto has = [](EntityTrace const& trace, std::string_view operation,
                      std::optional<EntityId> id = {}) {
            return trace && std::ranges::any_of(trace->frames, [&](auto const& frame) {
                       return frame.operation == operation && (!id || frame.id == id);
                   });
        };
        EXPECT_TRUE(has((*parent)->spawn_trace(), "shooter", 101));
        EXPECT_EQ((*parent)->operation_origin(), first);
        (*parent)->set_source_entity(102, true);
        EXPECT_EQ((*parent)->source_entity(), 102);
        EXPECT_EQ((*parent)->operation_origin(), first);
        EXPECT_TRUE(has((*parent)->spawn_trace(), "shooter", 102));
        EXPECT_FALSE(has((*parent)->spawn_trace(), "shooter", 101));
        (*parent)->set_source_entity(NULL_ENTITY_ID, false);
        EXPECT_EQ((*parent)->operation_origin(), first);
        EXPECT_FALSE(has((*parent)->spawn_trace(), "shooter"));
        EXPECT_TRUE(has((*parent)->spawn_trace(), "launcher"));
        (*parent)->set_source_entity(101, false);

        std::weak_ptr<Projectile> retiredParent = *parent;
        std::weak_ptr<Projectile> retiredShooter = *shooter;
        ASSERT_TRUE((*world)->remove_entity(103, true));
        ASSERT_TRUE((*world)->remove_entity(101, false));
        parent->reset();
        shooter->reset();
        EXPECT_TRUE(retiredParent.expired());
        EXPECT_TRUE(retiredShooter.expired());
        {
            EntityTraceScope unrelated("replacement");
            auto replacement = (*database)->create_projectile("grenade");
            ASSERT_TRUE(replacement);
            ASSERT_TRUE((*world)->add_entity(*replacement, 101));
        }
        // The delayed child fails during init, after resolving the gameplay source.
        // Retrying its timer must report the same history, not the current ID owner.
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto result = (*world)->update(0.05f);
            ASSERT_FALSE(result);
            auto const& summary = *result.error().diagnostic_summary();
            ASSERT_TRUE(summary.entity);
            EXPECT_EQ(summary.entity->stage, "init");
            EXPECT_EQ(summary.entity->name, "grenade");
            EXPECT_TRUE(has(summary.triggers, "launcher"));
            EXPECT_TRUE(has(summary.triggers, "shooter", 101));
            EXPECT_TRUE(has(summary.triggers, "spawnProjectile", 103));
            EXPECT_FALSE(has(summary.triggers, "replacement"));
        }
    });

const GameTestRegistration PROJECTILE_ACTION_ORIGIN(
    "ProjectileLifecycle", "RetriedChildrenAndExplosionsKeepTheLaunchingActor",
    [](GameTest& fixture) {
        struct Target final : TileEntity {
            explicit Target(Root& root) : Entity(root) {
                set_persistent(false);
            }
            EntityType entity_type() const override {
                return EntityType::Object;
            }
            Vec2I tile_position() const override {
                return tile;
            }
            std::expected<void, StarException> set_tile_position(Vec2I const& next) override {
                tile = next;
                return {};
            }
            List<Vec2I> spaces() const override {
                return {{0, 0}};
            }
            RectF meta_bound_box() const override {
                return {0, 0, 1, 1};
            }
            std::expected<bool, StarException> check_broken() override {
                return false;
            }
            std::expected<bool, StarException> damage_tiles(List<Vec2I> const&, Vec2F const&,
                                                            TileDamage const&) override {
                hits.push_back(world().value().get().operation_origin());
                return false;
            }
            Vec2I tile{1024, 1024};
            List<OperationOrigin> hits;
        };

        auto& root = fixture.root();
        auto database = root.content().get<ProjectileDatabase>();
        ASSERT_TRUE(database);
        auto ids = connection_entity_space(MIN_CLIENT_CONNECTION_ID);
        ASSERT_TRUE(ids);
        constexpr ConnectionId CLIENT = MIN_CLIENT_CONNECTION_ID;
        constexpr ConnectionId OTHER = CLIENT + 1;
        SpawnTarget const start = SpawnTargetPosition(Vec2F{1024, 1024});
        auto parameters = Json::parse(R"({
          "uniqueId":"delayed", "actionOnHit":[], "actionOnTimeout":[],
          "actionOnReap":[
            {"action":"projectile","type":"grenade","delaySteps":1,"config":{
              "uniqueId":"delayed","speed":0,"scripts":[],"periodicActions":[],
              "movementSettings":{"gravityEnabled":false,"collisionEnabled":false},
              "actionOnHit":[],"actionOnTimeout":[],"actionOnReap":[
                {"action":"explosion","foregroundRadius":1,"backgroundRadius":0,
                 "explosiveDamageAmount":1,"delaySteps":1}]}},
            {"action":"projectile","type":"grenade","config":{
              "uniqueId":"immediate","speed":0,"scripts":[],"periodicActions":[],
              "movementSettings":{"gravityEnabled":false,"collisionEnabled":false},
              "actionOnHit":[],"actionOnTimeout":[],"actionOnReap":[
                {"action":"explosion","foregroundRadius":1,"backgroundRadius":0,
                 "explosiveDamageAmount":1}]}}
          ]
        })");
        ASSERT_TRUE(parameters);
        enum class Launch { Reuse, Retire, Server, Revoke, Reconnect };
        for (auto launch :
             {Launch::Reuse, Launch::Retire, Launch::Server, Launch::Revoke, Launch::Reconnect}) {
            SCOPED_TRACE(static_cast<int>(launch));
            auto created = create_scheduling_world(root);
            ASSERT_TRUE(created);
            auto& world = **created;
            auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });
            ASSERT_EQ(world.add_client(CLIENT, start, true), true);
            ASSERT_EQ(world.add_client(OTHER, start, true), true);
            auto origin = launch == Launch::Server
                              ? OperationOrigin{}
                              : world.connection_origin(CLIENT).for_player(ids->first);
            auto replacement = world.connection_origin(OTHER);
            bool const reuse = launch != Launch::Retire;
            auto target = std::make_shared<Target>(root);
            ASSERT_TRUE(world.add_entity(target, 100));
            auto shooter = (*database)->create_projectile("grenade");
            auto blocker =
                (*database)->create_projectile("grenade", JsonObject{{"uniqueId", "immediate"}});
            auto parent = (*database)->create_projectile("grenade", *parameters);
            ASSERT_TRUE(shooter && blocker && parent);
            {
                OperationScope shooterScope(world, origin);
                ASSERT_TRUE(world.add_entity(*shooter, 101));
            }
            ASSERT_TRUE(world.add_entity(*blocker, 102));
            (*parent)->set_initial_position({1024.5f, 1024.5f});
            (*parent)->set_source_entity(101, false);
            ASSERT_TRUE(world.add_entity(*parent, 103));
            ASSERT_EQ((*parent)->operation_origin(), origin);
            if (launch == Launch::Revoke)
                world.set_connection_has_permission(CLIENT, WorldPermissionType::Build, false);
            if (launch == Launch::Reconnect) {
                ASSERT_TRUE(world.remove_client(CLIENT));
                ASSERT_EQ(world.add_client(CLIENT, start, true), true);
            }

            // Duplicate unique IDs force both dispatch paths to resume. The timer
            // fires while the parent still holds the delayed child's unique ID.
            OperationScope unrelated(world, replacement);
            ASSERT_FALSE(world.remove_entity(103, true));
            ASSERT_TRUE(world.remove_entity(101, false));
            if (reuse) {
                auto next = (*database)->create_projectile("grenade");
                ASSERT_TRUE(next);
                (*next)->set_initial_position({1020, 1024});
                ASSERT_TRUE(world.add_entity(*next, 101));
            }
            ASSERT_FALSE(world.update(0.05f));
            ASSERT_TRUE(world.remove_entity(102, false));
            ASSERT_TRUE(world.remove_entity(103, true));
            ASSERT_TRUE(world.update(0.05f));
            EXPECT_EQ(world.operation_origin(), replacement);
            unsigned children = 0;
            for (auto id : world.entity_ids()) {
                if (id == 101)
                    continue;
                if (auto child = world.get<Projectile>(id)) {
                    ++children;
                    EXPECT_EQ(child->source_entity(), reuse ? 101 : NULL_ENTITY_ID);
                    EXPECT_EQ(child->operation_origin(), origin);
                    ASSERT_TRUE(world.remove_entity(id, true));
                }
            }
            ASSERT_EQ(children, 2u);
            bool const denied = launch == Launch::Revoke || launch == Launch::Reconnect;
            ASSERT_EQ(target->hits.size(), denied ? 0u : 1u);
            ASSERT_TRUE(world.update(0.05f));
            ASSERT_EQ(target->hits.size(), denied ? 0u : 2u);
            for (auto const& hit : target->hits)
                EXPECT_EQ(hit, origin);
            EXPECT_EQ(world.operation_origin(), replacement);
        }
    });

const GameTestRegistration PROJECTILE_TEMPLATE_CONTRACTS(
    "ProjectileLifecycle", "NormalizedTemplatesPreserveCatalogAndWire", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!GameTest::check(File::create_directory(overlay).has_value(),
                             "create an isolated asset source") ||
            !GameTest::check(File::create_directory(File::relative_to(overlay, "projectiles"))
                                 .has_value(),
                             "create the projectile fixture directory"))
            return;

        constexpr std::pair<std::string_view, std::string_view> FILES[] = {
            {"_metadata", R"({"name":"projectile_template_fixture"})"},
            {"projectiles/physics.config.patch",
             R"({"templateFixture":{"gravityMultiplier":0.25,"mass":2},
                  "badGravity":{"gravityMultiplier":"inherited"}})"},
            {"invalid-gravity.projectile",
             R"({"projectileName":"templateBadGravity","image":"unused.png",
                 "movementSettings":{"gravityMultiplier":"normal"}})"},
            {"inherited-gravity.projectile",
             R"({"projectileName":"templateInheritedGravity","image":"unused.png",
                 "physics":"badGravity","movementSettings":{"gravityMultiplier":null}})"},
            {"projectiles/templates.projectile", R"({
      "projectileName":"templateFixture", "image":"unused.png", "damageKindImage":"fixture-damage.png",
      "physics":"templateFixture", "damagePoly":[[0,0],[8,0],[0,8]],
      "statusEffects":["fixtureBaseEffect"], "piercing":true, "knockback":2, "power":3,
      "physicsForces":{
        "z":{"type":"DirectionalForceRegion","rectRegion":[4,0,5,1],"controlForce":1,"enabled":false},
        "a":{"type":"DirectionalForceRegion","rectRegion":[1,0,2,1],"controlForce":1}
      },
      "physicsCollisions":{
        "z":{"position":[3,0],"collision":[[0,0],[1,0],[0,1]]},
        "a":{"position":[1,0],"collision":[[0,0],[1,0],[0,1]],"enabled":false}
      }
    })"},
            {"invalid-movement.projectile",
             R"({"projectileName":"templateBadMovement","image":"unused.png",
      "physics":"templateFixture","movementSettings":{"mass":"broken"}})"},
            {"invalid-damage-type.projectile",
             R"({"projectileName":"templateBadDamageType","image":"unused.png",
      "damageType":"invalid"})"},
            {"invalid-physics.projectile",
             R"({"projectileName":"templateBadPhysics","image":"unused.png",
      "physicsForces":{"broken":{}}})"},
            {"duplicate-a.projectile",
             R"({"projectileName":"templateDuplicate","image":"unused.png","description":"a"})"},
            {"duplicate-b.projectile",
             R"({"projectileName":"templateDuplicate","image":"unused.png","description":"b"})"},
        };
        for (auto const& [name, contents] : FILES) {
            if (!GameTest::check(File::write_file(String(contents),
                                                  File::relative_to(overlay, String(name)))
                                     .has_value(),
                                 "write the projectile fixture asset"))
                return;
        }

        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
        settings.logDirectory = fixture.root_settings().logDirectory;
        settings.mixRandomEntropy = false;
        auto isolated = Root::create(std::move(settings));
        if (!GameTest::check(isolated.has_value(), "create the isolated projectile Root"))
            return;
        auto& root = **isolated;
        auto database = root.content().get<ProjectileDatabase>();
        auto assets = root.assets();
        if (!GameTest::check(database && assets, "load the native projectile catalog and assets"))
            return;
        auto const& catalog = **database;
        auto scanned = (*assets)->scan_extension("projectile");
        if (!GameTest::check(scanned.has_value(), "read the catalog's source scan order"))
            return;
        String firstDuplicate;
        for (auto const& name : scanned->get()) {
            if (name.string() == "/duplicate-a.projectile") {
                firstDuplicate = "a";
                break;
            }
            if (name.string() == "/duplicate-b.projectile") {
                firstDuplicate = "b";
                break;
            }
        }
        auto duplicate = catalog.projectile_config("templateDuplicate");
        GameTest::check(!firstDuplicate.empty() && duplicate &&
                            duplicate->get<String>("description") == firstDuplicate,
                        "a duplicate does not replace the first asset in scan order");
        auto raw = catalog.projectile_config("templateFixture");
        GameTest::
            check(raw && raw->get<String>("damageKindImage") == String("fixture-damage.png") &&
                      catalog.damage_kind_image("templateFixture") ==
                          String("/projectiles/fixture-damage.png"),
                  "catalog returns unmodified asset JSON and the separately resolved damage image");
        GameTest::check(catalog.gravity_multiplier("templateFixture") == 0.25f &&
                            catalog.gravity_multiplier("templateBadMovement") == 0.25f,
                        "gravity can be queried independently of an invalid movement field");
        auto badGravity = catalog.gravity_multiplier("templateBadGravity");
        ASSERT_FALSE(badGravity);
        auto badSummary = badGravity.error().diagnostic_summary();
        ASSERT_TRUE(badSummary->json);
        EXPECT_EQ(badSummary->json->path(), "movementSettings.gravityMultiplier");
        EXPECT_EQ(badSummary->json->expected, "float");
        EXPECT_EQ(badSummary->json->actual, "string");
        EXPECT_EQ(badSummary->json->value, R"("normal")");
        EXPECT_EQ(badSummary->asset, "/invalid-gravity.projectile");
        EXPECT_TRUE(badSummary->assetProvider.contains("projectile_template_fixture"));
        auto inherited = catalog.gravity_multiplier("templateInheritedGravity");
        ASSERT_FALSE(inherited);
        auto inheritedSummary = inherited.error().diagnostic_summary();
        ASSERT_TRUE(inheritedSummary->json);
        EXPECT_EQ(inheritedSummary->asset, "/projectiles/physics.config:badGravity");
        EXPECT_EQ(inheritedSummary->json->path(), "gravityMultiplier");
        EXPECT_EQ(inheritedSummary->json->value, R"("inherited")");
        EXPECT_TRUE(exception_summary(inherited.error()).contains("projectile_template_fixture"));
        auto movement = catalog.create_projectile("templateBadMovement");
        ASSERT_FALSE(movement);
        ASSERT_TRUE(movement.error().diagnostic_summary()->json);
        EXPECT_EQ(movement.error().diagnostic_summary()->json->path(), "movementSettings.mass");
        auto badPhysics = catalog.create_projectile("templateBadPhysics");
        GameTest::
            check(catalog.is_projectile("templateBadPhysics") && !badPhysics &&
                      badPhysics.error().diagnostic_summary()->asset ==
                          "/invalid-physics.projectile",
                  "a bad physics template stays cataloged and retains asset provenance when used");
        auto repaired =
            catalog.create_projectile("templateBadMovement",
                                      JsonObject{{"movementSettings", JsonObject{{"mass", 4}}}});
        GameTest::check(catalog.is_projectile("templateBadMovement") &&
                            !catalog.create_projectile("templateBadMovement") && repaired &&
                            (*repaired)->movement_controller().parameters().mass == 4.0f,
                        "malformed default movement is still overrideable without changing catalog "
                        "availability");
        GameTest::check(catalog.is_projectile("templateBadDamageType") &&
                            !catalog.create_projectile("templateBadDamageType") &&
                            catalog.create_projectile("templateBadDamageType",
                                                      JsonObject{{"damageType", "damage"}}),
                        "invalid default damage type fails only at spawn unless overridden");

        auto master = catalog.create_projectile("templateFixture");
        auto override =
            catalog.create_projectile("templateFixture",
                                      JsonObject{
                                          {"movementSettings",
                                           JsonObject{{"gravityMultiplier", Json()},
                                                      {"physicsEffectCategories", JsonArray{}}}}});
        auto nullOverride =
            catalog.create_projectile("templateFixture", JsonObject{{"movementSettings", Json()}});
        if (!GameTest::check(master && override && nullOverride,
                             "default and override projectiles spawn"))
            return;
        auto failure = with_entity_context(inherited.error(), **master, "update");
        auto const& diagnostic = *failure.diagnostic_summary();
        ASSERT_TRUE(diagnostic.entity);
        EXPECT_EQ(diagnostic.entity->name, "templateFixture");
        EXPECT_EQ(diagnostic.entity->configPath, "/projectiles/templates.projectile");
        EXPECT_TRUE(diagnostic.entity->configProvider.contains("projectile_template_fixture"));
        EXPECT_EQ(diagnostic.asset, inheritedSummary->asset);
        EXPECT_EQ(diagnostic.assetProvider, inheritedSummary->assetProvider);
        EXPECT_EQ(diagnostic.json, inheritedSummary->json);
        auto const& defaultMovement = (*master)->movement_controller().parameters();
        auto const& overrideMovement = (*override)->movement_controller().parameters();
        auto const& nullMovement = (*nullOverride)->movement_controller().parameters();
        GameTest::check(defaultMovement.mass == 2.0f &&
                            defaultMovement.gravityMultiplier == 0.25f &&
                            defaultMovement.physicsEffectCategories == StringSet{"projectile"},
                        "cached default movement includes asset values and the default projectile "
                        "category");
        GameTest::check(overrideMovement.mass == 2.0f &&
                            overrideMovement.gravityMultiplier == 0.25f &&
                            overrideMovement.physicsEffectCategories &&
                            overrideMovement.physicsEffectCategories->empty(),
                        "raw merge preserves nested null inheritance and an explicitly empty "
                        "category override");
        GameTest::check(nullMovement.physicsEffectCategories ==
                            defaultMovement.physicsEffectCategories,
                        "null movement override takes the same settings as the default path");

        auto const& projectile = *master;
        projectile->movement_controller().set_position({10, 12});
        auto forces = projectile->force_regions();
        auto disabled = projectile->moving_collision(0);
        auto enabled = projectile->moving_collision(1);
        if (!GameTest::check(forces && forces->size() == 1 && disabled && !*disabled && enabled &&
                                 *enabled && projectile->moving_collision_count() == 2 &&
                                 !projectile->moving_collision(2),
                             "sorted physics lookups retain disabled slots and reject an "
                             "out-of-range index"))
            return;
        GameTest::check(std::get<DirectionalForceRegion>(forces->front()).bounding_box().min() ==
                                Vec2F(11, 12) &&
                            (*enabled)->position == Vec2F(13, 12),
                        "borrowed physics templates are translated only in the returned values");

        auto spawn = projectile->net_store();
        if (!GameTest::check(spawn.has_value(), "encode the projectile spawn payload"))
            return;
        auto replica = catalog.net_load_projectile(*spawn);
        auto snapshot = projectile->snapshot_net_state();
        if (!GameTest::check(replica && snapshot,
                             "spawn a replica and obtain the legacy full-state layout"))
            return;
        auto& bytes = snapshot->first;
        if (!GameTest::check(bytes.size() > 5 && bytes[0] == 1 && bytes[1] == 1 && bytes[2] == 0 &&
                                 bytes[3] == 0 && bytes[4] == 1,
                             "wire header is followed by sorted force booleans, then sorted "
                             "collision booleans"))
            return;
        bytes[1] = 0;
        bytes[2] = 1;
        bytes[3] = 1;
        bytes[4] = 0;
        if (!GameTest::check((*replica)->read_net_state(bytes).has_value(),
                             "replica accepts the legacy enabled-element sequence"))
            return;
        auto replicaForces = (*replica)->force_regions();
        auto replicaCollision = (*replica)->moving_collision(0);
        auto replicaDisabled = (*replica)->moving_collision(1);
        GameTest::check(replicaForces && replicaForces->size() == 1 &&
                            std::get<DirectionalForceRegion>(replicaForces->front())
                                    .bounding_box()
                                    .min() == Vec2F(14, 12) &&
                            replicaCollision && *replicaCollision &&
                            (*replicaCollision)->position == Vec2F(11, 12) && replicaDisabled &&
                            !*replicaDisabled,
                        "replica changes only its own enabled flags, and preserves ordered "
                        "template identity");
        auto unchanged = projectile->moving_collision(1);
        GameTest::
            check(unchanged && *unchanged && (*unchanged)->position == Vec2F(13, 12),
                  "replica network input cannot mutate the master's physics templates or flags");

        auto directional =
            catalog.create_projectile("templateFixture",
                                      JsonObject{{"statusEffects",
                                                  JsonArray{
                                                      JsonObject{{"effect", "fixtureAddedEffect"},
                                                                 {"duration", 2}}}},
                                                 {"knockbackDirectional", true},
                                                 {"knockback", 4}});
        auto malformed = catalog.create_projectile("templateFixture",
                                                   JsonObject{{"statusEffects", JsonArray{true}},
                                                              {"knockback", "broken"},
                                                              {"piercing", "broken"}});
        auto terrainOnly = catalog.create_projectile("templateFixture",
                                                     JsonObject{{"statusEffects", JsonArray{true}},
                                                                {"onlyHitTerrain", true}});
        if (!GameTest::check(directional && malformed && terrainOnly,
                             "malformed query-only overrides do not affect spawn"))
            return;
        auto suppressed = (*terrainOnly)->damage_sources();
        GameTest::check(suppressed && suppressed->empty() &&
                            !(*malformed)->hit_other(NULL_ENTITY_ID, DamageRequest{}),
                        "terrain-only suppresses bad damage overrides, while hit still reports an "
                        "invalid piercing override");

        auto storage = File::ephemeral_file(root.random());
        if (!GameTest::check(storage.has_value(), "create an isolated damage test world file"))
            return;
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        if (!GameTest::check(world.has_value(), "create the damage test world"))
            return;
        auto closeWorld = make_scope_exit(
            [&] { GameTest::check((*world)->close().has_value(), "close the damage test world"); });
        if (!GameTest::check((*world)->add_entity(projectile).has_value() &&
                                 (*world)->add_entity(*directional).has_value() &&
                                 (*world)->add_entity(*malformed).has_value(),
                             "attach the live damage sources to the world"))
            return;
        GameTest::check(projectile->hit_other(NULL_ENTITY_ID, DamageRequest{}).has_value() &&
                            projectile->should_destroy() == false,
                        "a projectile with the type's piercing default does not expire on hit");
        auto defaultSources = projectile->damage_sources();
        if (!GameTest::check(defaultSources && defaultSources->size() == 1,
                             "default projectile emits a polygon source"))
            return;
        auto const& baseline = defaultSources->front();
        GameTest::check(std::holds_alternative<PolyF>(baseline.damageArea) &&
                            std::holds_alternative<float>(baseline.knockback) &&
                            std::get<float>(baseline.knockback) == 2.0f &&
                            baseline.statusEffects.size() == 1 &&
                            baseline.statusEffects.front().uniqueEffect == "fixtureBaseEffect",
                        "default source borrows the type's effects and retains scalar knockback");

        (*directional)->set_power_multiplier(2);
        EntityDamageTeam team(TeamType::Enemy, 7);
        (*directional)->set_damage_team(team);
        (*directional)->movement_controller().set_rotation(std::numbers::pi_v<float> / 2);
        auto sources = (*directional)->damage_sources();
        if (!GameTest::check(sources && sources->size() == 1,
                             "directional projectile emits a polygon source"))
            return;
        auto const& source = sources->front();
        GameTest::check(source.damage == 6.0f && source.team == team &&
                            std::holds_alternative<Vec2F>(source.knockback) &&
                            std::abs(std::get<Vec2F>(source.knockback)[0]) < 0.001f &&
                            std::abs(std::get<Vec2F>(source.knockback)[1] - 4.0f) < 0.001f,
                        "damage uses live team, power multiplier and heading");
        GameTest::check(source.statusEffects.size() == 2 &&
                            source.statusEffects[0].uniqueEffect == "fixtureBaseEffect" &&
                            source.statusEffects[1].uniqueEffect == "fixtureAddedEffect" &&
                            source.statusEffects[1].duration == 2.0f,
                        "instance status effects append to the unmodified type defaults");
        GameTest::
            check(!(*malformed)->damage_sources(),
                  "an active damage query still reports its malformed instance status effect");
    });
