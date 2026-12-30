import star.json;
import star.set;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.data_stream_extra;
import star.data_stream_devices;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.drawable;
import star.item;
import star.item_descriptor;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;

#include "gtest/gtest.h"

import star.item_database;
import star.armors;
import star.status_types;
import star.net_compatibility;
import star.map;
import star.byte_array;
import star.format;
import star.game_test;
import star.algorithm;
import star.file;
import star.random;
import star.entity;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.player_log;
import star.statistics;
import star.status_controller;
import star.test_item;
import star.test_player_world;
import star.test_universe;
import star.instrument_item;
import star.damage;
import star.damage_manager;
import star.damage_types;
import star.beam_item;
import star.active_item;
import star.light_source;
import star.humanoid;
import star.force_regions;
import star.poly;
import star.actor_movement_controller;
import star.client_context;
import star.casting;
import star.entity_rendering;
import star.fireable_item;
import star.activatable_item;
import star.type_identity;
import star.game_types;
import star.particle;
import star.line;
import star.tools;
import star.tool_user;
import star.uuid;
import star.vector;
import star.rect;
import star.world_server;
import star.world;
import star.world_client;
import star.universe_client;
import star.lua;
import star.net_packets;
import star.warping;
import star.entity_rendering_types;
import star.rpc_promise;

using namespace Star;

namespace {

const GameTestRegistration ARMOR_EFFECT_ARRAYS(
    "ArmorEffects", "PreservesOverridesAugmentOrderAndCosmeticIsolation", [](GameTest& fixture) {
        String const icon = "/interface/inventory/portrait.png";
        Json const config = JsonObject{{"itemName", "fixture-armor-effects"},
                                       {"rarity", "common"},
                                       {"shortdescription", "Effects"},
                                       {"inventoryIcon", icon},
                                       {"maleFrames", icon},
                                       {"femaleFrames", icon},
                                       {"mask", ""},
                                       {"statusEffects", JsonArray{"base"}},
                                       {"cosmeticStatusEffects", JsonArray{"cosmetic"}}};
        auto armor =
            HeadArmor::create(fixture.root(), config, "/",
                              JsonObject{{"statusEffects", JsonArray{"override", "override"}},
                                         {"currentAugment",
                                          JsonObject{
                                              {"effects", JsonArray{JsonObject{{"stat", "power"},
                                                                               {"amount", 2}},
                                                                    "augment"}}}}});
        if (!fixture.check(bool(armor), "construct armor with parameter overrides and an augment"))
            return;
        auto effects = (*armor)->status_effects();
        List<PersistentStatusEffect> const expected{String("override"), String("override"),
                                                    StatModifier{StatValueModifier{"power", 2}},
                                                    String("augment")};
        fixture.check(effects && *effects == expected,
                      "overrides replace the base list; augment entries follow in source order");
        fixture.check((*armor)->cosmetic_status_effects() ==
                          List<PersistentStatusEffect>{String("cosmetic")},
                      "cosmetic effects remain separate");
        for (Json const& augment : {Json(JsonObject{}), Json(JsonObject{{"effects", Json{}}})}) {
            auto plain = HeadArmor::create(fixture.root(), config, "/",
                                           JsonObject{{"currentAugment", augment}});
            if (!fixture.check(bool(plain), "missing or null augment effects are permitted"))
                return;
            auto base = (*plain)->status_effects();
            fixture.check(base && *base == List<PersistentStatusEffect>{String("base")},
                          "empty augment preserves base effects");
        }
        auto malformed = HeadArmor::create(fixture.root(), config, "/",
                                           JsonObject{{"currentAugment",
                                                       JsonObject{{"effects", "not an array"}}}});
        fixture.check(!malformed && malformed.error().is<JsonException>(),
                      "wrong augment effects type remains a JSON error");
    });

const GameTestRegistration
    TOOL_HAND_EFFECTS("ToolUserTest", "HandEffectsKeepOrderAndDuplicates", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto tools = ToolUser::create(root);
        ASSERT_TRUE(tools);
        Json config = JsonObject{{"itemName", "handinstrument"},
                                 {"rarity", "common"},
                                 {"image", "/interface/inventory/portrait.png"},
                                 {"activeImage", "/interface/inventory/portrait.png"},
                                 {"activeAngle", 0},
                                 {"kind", "piano"}};
        auto primary = InstrumentItem::create(root, config, "/",
                                              JsonObject{{"inactiveStatusEffects",
                                                          JsonArray{"main", "shared"}}});
        auto alt = InstrumentItem::create(root, config, "/",
                                          JsonObject{{"inactiveStatusEffects",
                                                      JsonArray{"shared", "alt"}}});
        ASSERT_TRUE(primary && alt);
        ASSERT_TRUE((*tools)->set_items(*primary, *alt));
        auto effects = (*tools)->status_effects();
        ASSERT_TRUE(effects);
        List<PersistentStatusEffect> expected{String("main"), String("shared"), String("shared"),
                                              String("alt")};
        EXPECT_EQ(*effects, expected);
        (*tools)->suppress_items(true);
        auto suppressed = (*tools)->status_effects();
        ASSERT_TRUE(suppressed);
        EXPECT_TRUE(suppressed->empty());
    });

}  // namespace

const GameTestRegistration BEAM_PRESENTATION_BOUNDARY(
    "ItemTest", "BeamTransitionsBelongToTicksNotDisplaySampling", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        auto createdRoot = Root::create(std::move(settings));
        ASSERT_TRUE(createdRoot);
        auto& root = **createdRoot;
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        (*world)->set_spawning_enabled(false);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto made = (*factory)->create();
        ASSERT_TRUE(made);
        auto& player = **made;
        ASSERT_TRUE(player.finalize_creation());
        auto uuid = player.uuid();
        ASSERT_TRUE(uuid);
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        player.set_client_context(*context);
        Entity& entity = player;
        ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
        auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
        ASSERT_TRUE(player.refresh_humanoid());
        Vec2F const origin(1024, 1024);
        ASSERT_TRUE(player.move_to(origin));
        auto tools = ToolUser::create(root);
        ASSERT_TRUE(tools);
        ASSERT_TRUE((*tools)->init(player));
        auto uninitTools = make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
        auto database = root.content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto paint = (*database)->item_config("painttool", JsonObject{});
        ASSERT_TRUE(paint);
        for (auto const& key : {String("blockRadius"), String("altBlockRadius"),
                                String("minBeamLines"), String("maxBeamLines")}) {
            auto invalid = paint->config.set_all(JsonObject{{key, 0x1p31}});
            ASSERT_TRUE(invalid);
            EXPECT_FALSE(
                PaintingBeamTool::create(root, *invalid, paint->directory, paint->parameters));
        }
        for (auto const& overrides :
             {JsonObject{{"colorIndex", -1}}, JsonObject{{"colorIndex", std::int64_t{1} << 32}},
              JsonObject{{"colorKeys", JsonArray{}}}}) {
            auto invalid = paint->config.set_all(overrides);
            ASSERT_TRUE(invalid);
            EXPECT_FALSE(
                PaintingBeamTool::create(root, *invalid, paint->directory, paint->parameters));
        }
        // Keep the genuine asset and item implementation; make the cubic overshoot
        // its endpoint, and remove display noise so its geometry is observable.
        auto config = paint->config.set_all(JsonObject{{"nearControlPointElasticity", 1},
                                                       {"farControlPointElasticity", 1},
                                                       {"nearControlPointDistance", 3},
                                                       {"targetSegmentRun", 1},
                                                       {"minBeamLines", 1},
                                                       {"maxBeamLines", 1},
                                                       {"maxBeamJitter", 0},
                                                       {"minBeamTrans", 0},
                                                       {"maxBeamTrans", 1},
                                                       {"beamTransDev", 0}});
        ASSERT_TRUE(config);
        auto item = PaintingBeamTool::create(root, *config, paint->directory, paint->parameters);
        ASSERT_TRUE(item);
        BeamItem& beam = **item;
        auto pointAt = [](Vec2F const& start, Vec2F const& end, float t) {
            float u = 1 - t;
            // Independent Bernstein form for controls {start, 3*(end-start), end, end}.
            return start * (u * u * u) + (end - start) * (9 * u * u * t) +
                   end * ((3 * u + t) * t * t);
        };

        struct Events : NullRenderCallback {
            std::vector<std::tuple<Vec2F, Vec2F, Color>> particles;
            std::expected<void, StarException> add_particle(Particle&& particle) override {
                if (particle.type == Particle::Type::Ember && particle.timeToLive == 0.25f)
                    particles.emplace_back(particle.position, particle.velocity, particle.color);
                return {};
            }
        };
        NullRenderCallback discard;
        std::vector<std::tuple<Vec2F, Vec2F, Color>> baseline;
        std::uint64_t baselineRandom = 0;
        constexpr float DT = 1.f / 60;
        for (unsigned displayCalls : {0u, 1u, 7u}) {
            SCOPED_TRACE(displayCalls);
            ASSERT_TRUE((*tools)->set_items({}, {}));
            ASSERT_TRUE((*tools)->set_items(*item, {}));
            constexpr float RANGE = 25;
            beam.set_range(RANGE);
            player.aim(origin + Vec2F(5, 0));
            // Equipping deliberately triggers the real item's cooldown. Advance
            // fixed ticks through it before requiring a visible painting beam.
            unsigned equipTicks = (unsigned)std::ceil((*item)->cooldown_time() / DT) + 1;
            for (unsigned i = 0; i != equipTicks; ++i)
                ASSERT_TRUE((*tools)->tick(DT, false, {}));
            auto warm = beam.non_rotated_drawables();
            ASSERT_TRUE(warm);
            ASSERT_FALSE(warm->empty());
            auto first = std::find_if(warm->begin(), warm->end(),
                                      [](Drawable const& d) { return d.is_line(); });
            ASSERT_NE(first, warm->end());
            auto const start = first->line_part().line.min();
            auto const end = center_of_tile(origin + Vec2F(5, 0)) - player.position();
            float length = 0;
            Vec2F previous = start;
            for (int i = 1; i <= 512; ++i) {
                auto point = pointAt(start, end, static_cast<float>(i) / 512);
                length += (point - previous).magnitude();
                previous = point;
            }
            auto opacity = beam.get_appropriate_opacity();
            ASSERT_TRUE(opacity);
            EXPECT_NEAR(*opacity, 1 - length / RANGE, .002f);
            // Three stripes per segment, no jitter. The first display vertex is
            // uniformly spaced in parameter even though the cubic doubles back.
            auto const stripes = std::distance(first, warm->end());
            ASSERT_EQ(stripes % 3, 0);
            ASSERT_GT(stripes, 3);
            auto const vertex = pointAt(start, end, 1.f / static_cast<float>(stripes / 3 + 1));
            EXPECT_LT((first->line_part().line.max() - vertex).magnitude(), .001f);
            ASSERT_TRUE(player.collect_render_events(discard));

            // This private Root has no UniverseServer/background simulation threads.
            constexpr std::uint64_t SEED = 0x4245414d5449434b;
            root.random().seed(SEED);
            RandomSource untouched(SEED);
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_FALSE(sampled->empty());
            }
            EXPECT_EQ(root.random().next_u64(), untouched.next_u64());

            // Changing input is not itself a beam tick. Display sampling must neither
            // observe the future transition nor enqueue its leftovers.
            player.aim(origin + Vec2F(20, 0));
            auto const farEnd = center_of_tile(origin + Vec2F(20, 0)) - player.position();
            ASSERT_LT(farEnd.magnitude(), RANGE);
            auto hand =
                player.hand_position(ToolHand::Primary,
                                     (beam.fire_position() - beam.hand_position()) / TILE_PIXELS);
            ASSERT_TRUE(hand);
            ASSERT_LT((farEnd - *hand).magnitude(), RANGE);  // the chord alone would stay in range
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_FALSE(sampled->empty());
            }
            Events events;
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_TRUE(events.particles.empty());
            EXPECT_EQ(root.random().next_u64(), untouched.next_u64());

            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            for (unsigned i = 0; i != displayCalls; ++i) {
                auto sampled = beam.non_rotated_drawables();
                ASSERT_TRUE(sampled);
                EXPECT_TRUE(sampled->empty());
            }
            ASSERT_TRUE(player.collect_render_events(events));
            ASSERT_GT(events.particles.size(), 4u);
            // At targetSegmentRun=1 the broken beam deposits approximately two
            // particles per tile of arc. Chords may shorten across the turnaround.
            auto previousParticle = player.position() + *hand;
            float furthestX = previousParticle[0];
            for (auto const& particle : events.particles) {
                auto const& point = std::get<0>(particle);
                EXPECT_LE((point - previousParticle).magnitude(), .53f);
                furthestX = std::max(furthestX, point[0]);
                previousParticle = point;
            }
            EXPECT_NEAR((std::get<0>(events.particles.front()) - (player.position() + *hand))
                            .magnitude(),
                        .5f, .03f);
            EXPECT_GT(furthestX, player.position()[0] + farEnd[0] + 4);
            EXPECT_NEAR((previousParticle - (player.position() + farEnd)).magnitude(), 1.f, .05f);
            auto count = events.particles.size();
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_EQ(events.particles.size(), count);
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            ASSERT_TRUE(player.collect_render_events(events));
            EXPECT_EQ(events.particles.size(), count);
            auto nextRandom = root.random().next_u64();
            if (displayCalls == 0) {
                baseline = events.particles;
                baselineRandom = nextRandom;
            } else {
                EXPECT_EQ(events.particles, baseline);
                EXPECT_EQ(nextRandom, baselineRandom);
            }

            // A hidden tick clears the prior visible range state, not a deferred
            // transition waiting for a later display/reveal.
            player.aim(origin + Vec2F(2, 0));
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            (*tools)->suppress_items(true);
            player.aim(origin + Vec2F(20, 0));
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            (*tools)->suppress_items(false);
            ASSERT_TRUE((*tools)->tick(DT, false, {}));
            Events revealed;
            ASSERT_TRUE(player.collect_render_events(revealed));
            EXPECT_TRUE(revealed.particles.empty());
        }
    });

namespace {
void with_scripted_item_owner(GameTest& fixture, String const& script,
                              std::invocable<Root&, Player&> auto&& test) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directories(overlay));
    ASSERT_TRUE(File::write_file(script, File::relative_to(overlay, "active-item-test.lua")));
    auto settings = private_root_settings(fixture.root_settings(), *directory, overlay);
    settings.logLevel = LogLevel::Error;
    auto createdRoot = Root::create(std::move(settings));
    ASSERT_TRUE(createdRoot);
    auto& root = **createdRoot;
    auto storage = File::ephemeral_file(root.random());
    ASSERT_TRUE(storage);
    auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
    ASSERT_TRUE(world) << world.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
    (*world)->set_spawning_enabled(false);
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto made = (*factory)->create();
    ASSERT_TRUE(made);
    auto& player = **made;
    ASSERT_TRUE(player.finalize_creation());
    auto uuid = player.uuid();
    ASSERT_TRUE(uuid);
    auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
    ASSERT_TRUE(context);
    player.set_client_context(*context);
    Entity& entity = player;
    ASSERT_TRUE(entity.init(**world, 100, EntityMode::Master));
    auto uninitPlayer = make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
    ASSERT_TRUE(player.refresh_humanoid());
    ASSERT_TRUE(player.move_to(Vec2F(1024, 1024)));
    test(root, player);
}
}  // namespace

const GameTestRegistration HELD_ITEM_RENDER_PART(
    "ToolUserTest", "HeldImageTracksSlotAcrossReequipAndSuppression", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, "function init() end", [](Root& root, Player& player) {
            auto tools = ToolUser::create(root);
            ASSERT_TRUE(tools);
            ASSERT_TRUE((*tools)->init(player));
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
            auto config = Json::parse(R"({
              "itemName":"probe", "rarity":"common", "twoHanded":false,
              "scripts":["/active-item-test.lua"],
              "animation":{"animatedParts":{"parts":{"edge":{"properties":{
                "image":"/interface/inventory/portrait.png"
              }}}}}
            })");
            ASSERT_TRUE(config);
            auto item = ActiveItem::create(root, *config, "/");
            ASSERT_TRUE(item);
            auto model = player.humanoid();
            auto sample = [&](AssetRenderPartPtr& part) {
                ASSERT_TRUE((*tools)->setup_humanoid_hand_items(*model, {}, {1, 0}));
                ASSERT_TRUE(model->animate(1.f / 60, {}));
                ASSERT_TRUE((*tools)->setup_humanoid_hand_item_drawables(*model));
                auto rendered = model->render(true, true, 1.f);
                ASSERT_TRUE(rendered);
                for (auto const& drawable : *rendered) {
                    if (!drawable.is_image() ||
                        drawable.image_part().image.basePath != "/interface/inventory/portrait.png")
                        continue;
                    ASSERT_FALSE(part);
                    part = drawable.image_part().image.render.part;
                    ASSERT_TRUE(part);
                }
            };
            ASSERT_TRUE((*tools)->set_items(*item, {}));
            AssetRenderPartPtr primary, repeated, alternate, hidden;
            sample(primary);
            ASSERT_TRUE(primary);
            sample(repeated);
            EXPECT_EQ(repeated, primary);
            ASSERT_TRUE((*tools)->set_items({}, *item));
            sample(alternate);
            ASSERT_TRUE(alternate);
            EXPECT_EQ(primary->slot, "primary");
            EXPECT_EQ(alternate->slot, "alt");
            EXPECT_EQ(alternate->name, "heldItem");
            EXPECT_EQ(alternate->item, "probe");
            (*tools)->suppress_items(true);
            sample(hidden);
            EXPECT_FALSE(hidden);
        });
    });

const GameTestRegistration HAND_POSE_PRESENTATION(
    "ToolUserTest", "HandAndBeamShareActionBoundaries", [](GameTest& fixture) {
        String const script = R"(
function init() step = 0 end
function update()
  step = step + 1
  local angles = {0, 0.05, 0.1, 0.15, -1.0, 0.9, 0.95, 1.0, 1.05, 1.1, 1.15}
  activeItem.setArmAngle(angles[step])
  animator.resetTransformationGroup("blade")
  animator.rotateTransformationGroup("blade", step * 0.05)
  local hit = {{damage=3, line={{0,0},{0,2}}, damageSourceKind="slash"}}
  activeItem.setItemDamageSources(step >= 2 and step <= 4 and hit or {})
  if step == 3 or step == 4 or step == 7 then
    animator.setAnimationState("fx", "swing", true)
  elseif step == 9 then
    world.spawnProjectile("woodenarrow", mcontroller.position(), activeItem.ownerEntityId(), {1,0})
  elseif step == 10 then
    world.spawnProjectile("nonexistent-pose-test-projectile", mcontroller.position(),
                          activeItem.ownerEntityId(), {1,0})
  end
end
)";
        with_scripted_item_owner(fixture, script, [](Root& root, Player& player) {
            auto tools = ToolUser::create(root);
            ASSERT_TRUE(tools);
            ASSERT_TRUE((*tools)->init(player));
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
            auto config = Json::parse(R"({
              "itemName":"blade", "rarity":"common", "twoHanded":true,
              "scripts":["/active-item-test.lua"],
              "animation":{
                "transformationGroups":{"blade":{}},
                "lights":{"beam":{"position":[2,0],"pointLight":true,"transformationGroups":["blade"]}},
                "animatedParts":{"stateTypes":{"fx":{"default":"idle","states":{"idle":{},"swing":{}}}},
                  "parts":{"edge":{"properties":{
                  "image":"/interface/inventory/portrait.png","transformationGroups":["blade"]
                }}}}
              }
            })");
            ASSERT_TRUE(config);
            auto item = ActiveItem::create(root, *config, "/");
            ASSERT_TRUE(item) << item.error().what();
            ASSERT_TRUE((*tools)->set_items(*item, {}));
            auto model = player.humanoid();
            constexpr float DT = 1.f / 60;
            for (int step = 1; step <= 11; ++step) {
                SCOPED_TRACE(step);
                ASSERT_TRUE((*tools)->tick(DT, false, {}));
                ASSERT_TRUE((*tools)->setup_humanoid_hand_items(*model, {}, {1, 0}));
                ASSERT_TRUE(model->animate(DT, {}));
                if (step == 1)
                    continue;
                bool const boundary = (step >= 3 && step <= 7) || step == 9;
                List<LightSource> endpointLights;
                ASSERT_TRUE((*item)->append_light_sources(endpointLights));
                ASSERT_EQ(endpointLights.size(), 1u);
                auto current = (*item)->hand_drawables(1.f);
                ASSERT_TRUE(current);
                ASSERT_EQ(current->size(), 1u);
                auto render = [&](float alpha) {
                    EXPECT_TRUE((*tools)->setup_humanoid_hand_item_drawables(*model, alpha));
                    return model->render(true, true, alpha);
                };
                auto endpoint = render(1.f);
                ASSERT_TRUE(endpoint);
                for (float alpha : {0.f, .5f, .25f}) {
                    auto local = (*item)->hand_drawables(alpha);
                    ASSERT_TRUE(local);
                    EXPECT_EQ(*local == *current, boundary);
                    List<LightSource> lights;
                    ASSERT_TRUE((*item)->append_light_sources(lights, alpha));
                    ASSERT_EQ(lights.size(), 1u);
                    auto const& beam = lights.front();
                    EXPECT_EQ(beam.position == endpointLights.front().position, boundary);
                    auto const direction =
                        player.facing_direction() == Direction::Left ? -1.f : 1.f;
                    auto const lag = boundary ? 0.f : direction * (1.f - alpha) * .1f;
                    EXPECT_NEAR(beam.beamAngle, endpointLights.front().beamAngle - lag, .0001f);
                    auto sampled = render(alpha);
                    ASSERT_TRUE(sampled);
                    auto weapon = [](Drawable const& d) {
                        return d.is_image() &&
                               d.image_part().image.basePath == "/interface/inventory/portrait.png";
                    };
                    auto a = std::ranges::find_if(*sampled, weapon);
                    auto b = std::ranges::find_if(*endpoint, weapon);
                    ASSERT_NE(a, sampled->end());
                    ASSERT_NE(b, endpoint->end());
                    auto const& part = a->image_part().image.render.part;
                    ASSERT_TRUE(part);
                    EXPECT_EQ(part->slot, "primary");
                    EXPECT_EQ(part->item, "blade");
                    EXPECT_EQ(*a == *b, boundary);
                }
            }
        });
    });

const GameTestRegistration TOOL_HAND_GEOMETRY(
    "ToolUserTest", "DamageAndShieldGeometryFollowEquippedHands", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  local hand = activeItem.hand()
  local x = hand == "primary" and 0 or 8
  activeItem.setDamageSources({{damage=3, line={{x,0},{x,2}}, damageSourceKind=hand}})
  activeItem.setShieldPolys({{{x,0},{x+2,0},{x+2,2},{x,2}}})
end
)",
                                 [](Root& root, Player& player) {
                                     auto tools = ToolUser::create(root);
                                     ASSERT_TRUE(tools);
                                     EXPECT_FALSE((*tools)->beam_gun_radius());
                                     ASSERT_TRUE((*tools)->init(player));
                                     auto cleanup =
                                         make_scope_exit([&] { EXPECT_TRUE((*tools)->uninit()); });
                                     EXPECT_TRUE((*tools)->beam_gun_radius());

                                     Json config = JsonObject{{"itemName", "handgeometry"},
                                                              {"rarity", "common"},
                                                              {"animation", JsonObject{}},
                                                              {"scripts",
                                                               JsonArray{"/active-item-test.lua"}}};
                                     auto primary =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     auto alt = ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(primary && alt);
                                     ASSERT_TRUE((*tools)->set_items(*primary, *alt));
                                     auto sources = (*tools)->damage_sources();
                                     ASSERT_TRUE(sources);
                                     ASSERT_EQ(sources->size(), 2u);
                                     EXPECT_EQ((*sources)[0].damageSourceKind, "primary");
                                     EXPECT_EQ((*sources)[1].damageSourceKind, "alt");

                                     auto checkHit = [&](float x, bool expected) {
                                         auto origin = player.position() + Vec2F(x, 0);
                                         DamageSource source;
                                         source.damageArea =
                                             Line2F(origin + Vec2F(0, -1), origin + Vec2F(0, 3));
                                         auto hit = (*tools)->query_shield_hit(source);
                                         ASSERT_TRUE(hit) << hit.error().what();
                                         EXPECT_EQ(*hit, expected);
                                     };
                                     checkHit(1, true);
                                     checkHit(9, true);
                                     checkHit(5, false);
                                     ASSERT_TRUE((*tools)->set_items({}, *alt));
                                     checkHit(1, false);
                                     checkHit(9, true);
                                     (*tools)->suppress_items(true);
                                     checkHit(9, false);
                                     ASSERT_TRUE((*tools)->uninit());
                                     cleanup.release();
                                     EXPECT_FALSE((*tools)->beam_gun_radius());
                                 });
    });

const GameTestRegistration ACTIVE_ITEM_REMOTE_DUEL(
    "ToolUserTest", "ReplicatedActiveItemBlocksThenHitsOnceAfterCooldown", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        // Send every tick without interpolation so a released guard reaches the
        // server during the cooldown, not after it. Keep the stock player status script.
        String const cadence = R"([{"op":"replace","path":"/interpolationSettings/local",
                                     "value":{"entityUpdateDelta":1,"interpolationEnabled":false}}])";
        ASSERT_TRUE(write_test_assets(overlay, {{"client.config.patch", cadence},
                                                {"worldserver.config.patch", cadence},
                                                {"duel.activeitem", R"({
                "itemName":"testduelblade", "rarity":"common", "twoHanded":true,
                "inventoryIcon":"/assetmissing.png", "animation":{}, "scripts":["/duel.lua"]
              })"},
                                                {"duel.lua", R"LUA(
local function edge(y, damage)
  return {line={{0,y},{5,y}}, damage=damage, damageSourceKind="broadsword",
          damageRepeatGroup="testduelblade", damageRepeatTimeout=0.04}
end
local swing = {edge(0, 3), edge(0.25, 9)}
local guard = {{{-2,-2},{-1,-2},{-1,2},{-2,2}}}
function update(dt, mode)
  activeItem.setDamageSources(mode == "primary" and swing or {})
  activeItem.setShieldPolys(mode == "alt" and guard or {})
end
)LUA"}}));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto database = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(database);
        auto storage = File::ephemeral_file((*root)->random());
        ASSERT_TRUE(storage);
        auto created = WorldServer::create(**root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(created) << created.error().what();
        auto& server = **created;
        server.set_spawning_enabled(false);

        struct Peer {
            ConnectionId id;
            std::shared_ptr<UniverseClient> universe;
            std::shared_ptr<Player> player;
            std::shared_ptr<WorldClient> world;
        };
        Peer attacker{MIN_CLIENT_CONNECTION_ID, {}, {}, {}};
        Peer defender{MIN_CLIENT_CONNECTION_ID + 1, {}, {}, {}};
        auto peers = {std::ref(attacker), std::ref(defender)};
        auto close = make_scope_exit([&] {
            for (Peer& peer : peers)
                if (peer.world)
                    EXPECT_TRUE(peer.world->close());
            for (auto id : server.client_ids())
                EXPECT_TRUE(server.remove_client(id));
            EXPECT_TRUE(server.close());
        });
        for (Peer& peer : peers) {
            auto path = (*root)->to_storage_path(Star::format("duel-{}", peer.id));
            auto statistics = Statistics::create(**root, File::relative_to(path, "statistics"));
            ASSERT_TRUE(statistics) << statistics.error().what();
            auto universe = UniverseClient::create(**root, {}, *statistics, path);
            ASSERT_TRUE(universe) << universe.error().what();
            peer.universe = std::move(*universe);
            auto player = create_test_player(**root);
            ASSERT_TRUE(player) << player.error().what();
            peer.player = std::move(*player);
            peer.player->set_statistics(*statistics);
            peer.player->log().set_intro_complete(true);
            auto uuid = peer.player->uuid();
            ASSERT_TRUE(uuid);
            auto context =
                ClientContext::create((*root)->logger(), Uuid::nil(), *uuid, peer.id, {});
            ASSERT_TRUE(context);
            peer.player->set_client_context(*context);
            peer.player->set_team(EntityDamageTeam(TeamType::PVP, solo_pvp_team(peer.id)));
            auto client =
                WorldClient::create(**root, peer.player, peer.universe->lua_root(), *peer.universe);
            ASSERT_TRUE(client) << client.error().what();
            peer.world = std::move(*client);
            Vec2F const position(peer.id == attacker.id ? 1024 : 1027, 1024);
            auto joined = server.add_client(peer.id, SpawnTargetPosition(position), true, false,
                                            peer.world->net_compatibility_rules());
            ASSERT_TRUE(joined && *joined);
            auto start = server.get_outgoing_packets(peer.id);
            ASSERT_TRUE(start);
            auto entered = peer.world->handle_incoming_packets(*start);
            ASSERT_TRUE(entered) << entered.error().what();
            ASSERT_TRUE(peer.player->is_master());
            peer.world->set_client_window(RectI(1016, 1016, 1036, 1036));
            auto item = item_test::inventory_test_item(**database, "testduelblade");
            ASSERT_TRUE(item && as<ActiveItem>(*item));
            ASSERT_TRUE(peer.player->inventory()->set_swap_slot_item(*item));
            ASSERT_TRUE(peer.player->refresh_items());
        }

        auto const source = attacker.player->entity_id();
        auto const target = defender.player->entity_id();
        auto const health = defender.player->health();
        unsigned wounds = 0;
        constexpr float DT = 1.f / 60;
        // Tick 0 publishes idle owners. Both blade edges overlap the body on
        // ticks 1-4; the guard wins on 1, and 40 ms first expires on 4.
        // Stay idle past a second expiry to catch a stale replicated swing.
        for (int tick = 0; tick <= 8; ++tick) {
            SCOPED_TRACE(tick);
            if (tick == 1) {
                attacker.player->begin_primary_fire();
                defender.player->begin_alt_fire();
            } else if (tick == 2) {
                defender.player->end_alt_fire();
            } else if (tick == 5) {
                attacker.player->end_primary_fire();
            }
            for (Peer& peer : peers) {
                auto updated = peer.world->update(DT);
                ASSERT_TRUE(updated) << updated.error().what();
                auto received =
                    server.handle_incoming_packets(peer.id, peer.world->get_outgoing_packets());
                ASSERT_TRUE(received) << received.error().what();
            }
            auto updated = server.update(DT);
            ASSERT_TRUE(updated) << updated.error().what();
            auto replica = server.entity(source);
            ASSERT_TRUE(replica && replica->is_slave());
            auto sources = replica->damage_sources();
            ASSERT_TRUE(sources);
            EXPECT_EQ(sources->size(), tick >= 1 && tick <= 4 ? 2u : 0u);

            unsigned hits = 0, requests = 0;
            auto check = [&](auto const& event) {
                EXPECT_EQ(event.causingEntityId, source);
                EXPECT_EQ(event.targetEntityId, target);
                auto const& damage = event.damageRequest;
                EXPECT_EQ(damage.sourceEntityId, source);
                EXPECT_EQ(damage.damageSourceKind, "broadsword");
                EXPECT_EQ(damage.damage, 3.f);
                EXPECT_EQ(damage.hitType, tick == 1 ? HitType::ShieldHit : HitType::Hit);
            };
            for (Peer& peer : peers) {
                auto packets = server.get_outgoing_packets(peer.id);
                ASSERT_TRUE(packets);
                for (auto const& packet : *packets) {
                    if (auto hit = as<HitRequestPacket>(packet)) {
                        EXPECT_EQ(peer.id, attacker.id);
                        check(hit->remoteHitRequest);
                        ++hits;
                    } else if (auto request = as<DamageRequestPacket>(packet)) {
                        EXPECT_EQ(peer.id, defender.id);
                        check(request->remoteDamageRequest);
                        ++requests;
                    } else if (auto notice = as<DamageNotificationPacket>(packet)) {
                        auto const& event = notice->remoteDamageNotification;
                        if (event.damageNotification.healthLost > 0) {
                            EXPECT_EQ(tick, 5);
                            EXPECT_EQ(peer.id, attacker.id);
                            EXPECT_EQ(event.sourceEntityId, source);
                            EXPECT_EQ(event.damageNotification.targetEntityId, target);
                            ++wounds;
                        }
                    }
                }
                auto received = peer.world->handle_incoming_packets(*packets);
                ASSERT_TRUE(received) << received.error().what();
            }
            unsigned const expected = tick == 1 || tick == 4 ? 1u : 0u;
            EXPECT_EQ(hits, expected);
            EXPECT_EQ(requests, expected);
            if (tick < 4)
                EXPECT_EQ(defender.player->health(), health);
        }

        // Read both histories after the defender's notification has made the
        // return trip. A hit request alone must not count as inflicted damage.
        auto hits = attacker.player->status_controller().inflicted_hits_since();
        ASSERT_TRUE(hits);
        ASSERT_EQ(hits->first.size(), 2u);
        EXPECT_EQ(hits->first[0].get<String>("hitType"), "ShieldHit");
        EXPECT_EQ(hits->first[1].get<String>("hitType"), "Hit");
        auto given = attacker.player->status_controller().inflicted_damage_since();
        auto taken = defender.player->status_controller().damage_taken_since();
        ASSERT_TRUE(given && taken);
        EXPECT_EQ(given->first, taken->first);
        EXPECT_EQ(wounds, 1u);
        auto const lost = health - defender.player->health();
        ASSERT_GT(lost, 0.f);
        ASSERT_FALSE(given->first.empty());
        auto const& wound = given->first.back();
        EXPECT_EQ(wound.get<std::int64_t>("sourceEntityId"), source);
        EXPECT_EQ(wound.get<std::int64_t>("targetEntityId"), target);
        EXPECT_EQ(wound.get<String>("damageSourceKind"), "broadsword");
        auto reported = wound.get<float>("healthLost");
        ASSERT_TRUE(reported);
        EXPECT_NEAR(*reported, lost, 0.0001f);
    });

const GameTestRegistration ACTIVE_ITEM_SHIELD_DEBUG(
    "ItemTest", "ActiveItemShieldDebugRequiresObservedClient", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  activeItem.setShieldPolys({{{0,0},{2,0},{0,3}}})
end
)",
                                 [](Root& root, Player& player) {
                                     Json const config =
                                         JsonObject{{"itemName", "shielddebug"},
                                                    {"rarity", "common"},
                                                    {"animation", JsonObject{}},
                                                    {"scripts",
                                                     JsonArray{"/active-item-test.lua"}}};
                                     auto master =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(master);
                                     ASSERT_TRUE((*master)->init(player, ToolHand::Primary));
                                     auto releaseMaster =
                                         make_scope_exit([&] { EXPECT_TRUE((*master)->uninit()); });

                                     auto& logger = root.spatial_logger();
                                     auto wasObserved = logger.observed();
                                     auto restoreLogger =
                                         make_scope_exit([&] { logger.set_observed(wasObserved); });
                                     logger.get_lines("world", true);
                                     logger.set_observed(true);
                                     ASSERT_TRUE((*master)->update(0, FireMode::None, false, {}));
                                     EXPECT_TRUE(logger.get_lines("world", true).empty());

                                     // Join the existing server with a headless client and transfer the item's
                                     // real network state to a replica held by a client-world player.
                                     auto world = player.world();
                                     ASSERT_TRUE(world);
                                     auto server = as_ref<WorldServer>(world->get());
                                     ASSERT_TRUE(server);
                                     auto universe =
                                         UniverseClient::create(root, {}, {},
                                                                root.to_storage_path("client"));
                                     ASSERT_TRUE(universe) << universe.error().what();
                                     auto client = WorldClient::create(root, MAIN_CLIENT_WORLD_ID,
                                                                       **universe);
                                     ASSERT_TRUE(client) << client.error().what();
                                     auto closeClient =
                                         make_scope_exit([&] { EXPECT_TRUE((*client)->close()); });
                                     auto accepted =
                                         server->get().add_client(MIN_CLIENT_CONNECTION_ID,
                                                                  SpawnTargetPosition(
                                                                      Vec2F(31, 42)),
                                                                  true);
                                     ASSERT_TRUE(accepted && *accepted);
                                     auto start = server->get().get_outgoing_packets(
                                         MIN_CLIENT_CONNECTION_ID);
                                     ASSERT_TRUE(start);
                                     ASSERT_TRUE((*client)->handle_incoming_packets(*start));

                                     auto factory = root.content().get<PlayerFactory>();
                                     ASSERT_TRUE(factory);
                                     auto owner = (*factory)->create();
                                     ASSERT_TRUE(owner);
                                     ASSERT_TRUE((*owner)->finalize_creation());
                                     Entity& entity = **owner;
                                     ASSERT_TRUE(entity.init(**client, 101, EntityMode::Slave));
                                     auto releaseOwner =
                                         make_scope_exit([&] { EXPECT_TRUE(entity.uninit()); });
                                     ASSERT_TRUE((*owner)->move_to(Vec2F(31, 42)));
                                     auto replica =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(replica);
                                     ASSERT_TRUE((*replica)->init(**owner, ToolHand::Primary));
                                     auto releaseReplica = make_scope_exit(
                                         [&] { EXPECT_TRUE((*replica)->uninit()); });
                                     DataStreamBuffer wire;
                                     ASSERT_TRUE((*master)->net_store(wire));
                                     ASSERT_TRUE(wire.seek(0));
                                     ASSERT_TRUE((*replica)->net_load(wire, {}));

                                     PolyF expected{{0, 0}, {2, 0}, {0, 3}};
                                     expected.translate((*owner)->position());
                                     for (bool observed : {false, true, false, true}) {
                                         logger.set_observed(observed);
                                         auto updated =
                                             (*replica)->update(0, FireMode::None, false, {});
                                         ASSERT_TRUE(updated) << updated.error().what();
                                         auto lines = logger.get_lines("world", true);
                                         ASSERT_EQ(lines.size(), observed ? expected.sides() : 0u);
                                         for (std::size_t i = 0; i < lines.size(); ++i) {
                                             auto side = expected.side(i);
                                             EXPECT_EQ(lines[i].begin, side.min());
                                             EXPECT_EQ(lines[i].end, side.max());
                                             EXPECT_EQ(lines[i].color, Vec4B(255, 255, 0, 255));
                                         }
                                     }
                                 });
    });

const GameTestRegistration
    ITEM_FORCE_GEOMETRY("ItemTest", "ActiveItemForceRegions", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function init()
  local radial = {type="RadialForceRegion", center={2,3}, innerRadius=1, outerRadius=4,
                  targetRadialVelocity=9, controlForce=2}
  local area = {{1,2},{5,2},{1,6}}
  activeItem.setArmAngle(0.7)
  activeItem.setForceRegions({radial})
  activeItem.setItemForceRegions({
    {type="DirectionalForceRegion", polyRegion=area, xTargetVelocity=7, controlForce=2},
    radial,
    {type="GradientForceRegion", polyRegion=area, gradient={{2,3},{4,5}}, baseTargetVelocity=8, baseControlForce=3}
  })
  message.setHandler("clearLocal", function() activeItem.setItemForceRegions(nil) return true end)
end
)",
                                 [](Root& root, Player& player) {
                                     Json config = JsonObject{{"itemName", "forcetest"},
                                                              {"rarity", "common"},
                                                              {"animation", JsonObject{}},
                                                              {"scripts",
                                                               JsonArray{"/active-item-test.lua"}}};
                                     auto item =
                                         ActiveItem::create(root, config, "/", JsonObject{});
                                     ASSERT_TRUE(item);
                                     auto empty = (*item)->force_regions();
                                     ASSERT_TRUE(empty);
                                     EXPECT_TRUE(empty->empty());
                                     ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                     auto cleanup = make_scope_exit([&] {
                                         if ((*item)->initialized())
                                             EXPECT_TRUE((*item)->uninit());
                                     });
                                     auto& movement = player.movement_controller();
                                     for (Direction facing : {Direction::Right, Direction::Left}) {
                                         auto state = movement.store_state();
                                         ASSERT_TRUE(state);
                                         auto directed =
                                             state->set("facingDirection", facing == Direction::Left
                                                                               ? Json("left")
                                                                               : Json("right"));
                                         ASSERT_TRUE(directed);
                                         ASSERT_TRUE(movement.load_state(*directed));
                                         ASSERT_EQ(player.facing_direction(), facing);
                                         auto offset =
                                             player.hand_offset(ToolHand::Primary, facing);
                                         ASSERT_TRUE(offset);
                                         auto arm = player.arm_position(ToolHand::Primary, facing,
                                                                        0.7f, *offset);
                                         ASSERT_TRUE(arm);
                                         Vec2F origin = player.position() + *arm;
                                         auto expectedPoint = [&](Vec2F point) {
                                             point = point.rotate(0.7f);
                                             if (facing == Direction::Left)
                                                 point[0] = -point[0];
                                             return origin + point;
                                         };
                                         auto expectedArea = PolyF{{1, 2}, {5, 2}, {1, 6}};
                                         expectedArea.rotate(0.7f);
                                         if (facing == Direction::Left)
                                             expectedArea.flip_horizontal();
                                         expectedArea.translate(origin);
                                         auto regions = (*item)->force_regions();
                                         ASSERT_TRUE(regions) << regions.error().what();
                                         ASSERT_EQ(regions->size(), 4u);
                                         ASSERT_TRUE(std::holds_alternative<RadialForceRegion>(
                                             (*regions)[0]));
                                         EXPECT_EQ(std::get<RadialForceRegion>((*regions)[0])
                                                       .center,
                                                   Vec2F(2, 3));
                                         ASSERT_TRUE(std::holds_alternative<DirectionalForceRegion>(
                                             (*regions)[1]));
                                         auto const& directional =
                                             std::get<DirectionalForceRegion>((*regions)[1]);
                                         EXPECT_EQ(directional.region, expectedArea);
                                         EXPECT_EQ(directional.xTargetVelocity, 7.f);
                                         ASSERT_TRUE(std::holds_alternative<RadialForceRegion>(
                                             (*regions)[2]));
                                         EXPECT_EQ(std::get<RadialForceRegion>((*regions)[2])
                                                       .center,
                                                   expectedPoint({2, 3}));
                                         ASSERT_TRUE(std::holds_alternative<GradientForceRegion>(
                                             (*regions)[3]));
                                         auto const& gradient =
                                             std::get<GradientForceRegion>((*regions)[3]);
                                         EXPECT_EQ(gradient.region, expectedArea);
                                         EXPECT_EQ(gradient.gradient.min(), expectedPoint({2, 3}));
                                         EXPECT_EQ(gradient.gradient.max(), expectedPoint({4, 5}));
                                     }
                                     auto cleared =
                                         (*item)->receive_message("clearLocal", true, {});
                                     ASSERT_TRUE(cleared);
                                     ASSERT_TRUE(*cleared);
                                     ASSERT_TRUE((*item)->uninit());
                                     // World-space data remains available without a hand or owner.
                                     auto detached = (*item)->force_regions();
                                     ASSERT_TRUE(detached) << detached.error().what();
                                     ASSERT_EQ(detached->size(), 1u);
                                     EXPECT_EQ(std::get<RadialForceRegion>(detached->front())
                                                   .center,
                                               Vec2F(2, 3));
                                 });
    });

const GameTestRegistration ACTIVE_ITEM_SCRIPT_RECOVERY(
    "ItemTest", "ActiveItemScriptErrorsStayLocalAndAllowCleanReequip", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
local function visit(hook)
  activeItem.setInstanceValue("lastHook", hook)
  storage.lastHook = hook
  if root.getConfiguration("recoveryItemFailure") == hook then
    error("active-item-recovery:" .. hook)
  end
end
function init()
  message.setHandler("recoveryProbe", function()
    visit("message")
    return true
  end)
  visit("init")
end
function activate() visit("activate") end
function update() visit("update") end
function uninit() visit("uninit") end
)",
                                 [](Root& root, Player& player) {
                                     class RecoveryLogSink final : public LogSink {
                                     public:
                                         std::vector<std::string> records;
                                         std::expected<void, StarException>
                                         log(std::string_view message, LogLevel) override {
                                             records.emplace_back(message);
                                             return {};
                                         }
                                     };
                                     auto sink = std::make_shared<RecoveryLogSink>();
                                     sink->set_level(LogLevel::Error);
                                     root.logger().add_sink(sink);
                                     Json config =
                                         JsonObject{{"itemName", "activeitemrecovery"},
                                                    {"rarity", "common"},
                                                    {"animation", JsonObject{}},
                                                    {"scripts", JsonArray{"/active-item-test.lua"}},
                                                    {"retainScriptStorageInItem", true}};
                                     constexpr float DT = 1.f / 60;
                                     for (String failure :
                                          {String("init"), String("activate"), String("update"),
                                           String("message"), String("uninit")}) {
                                         SCOPED_TRACE(failure.utf8());
                                         auto configuration = root.configuration();
                                         ASSERT_TRUE(configuration);
                                         ASSERT_TRUE(
                                             (*configuration)->set("recoveryItemFailure", failure));
                                         auto item =
                                             ActiveItem::create(root, config, "/", JsonObject{});
                                         ASSERT_TRUE(item);
                                         ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                         auto uninitItem = make_scope_exit([&] {
                                             if ((*item)->initialized())
                                                 EXPECT_TRUE((*item)->uninit());
                                         });
                                         if (failure == "message") {
                                             auto response =
                                                 (*item)->receive_message("recoveryProbe", true,
                                                                          {});
                                             ASSERT_TRUE(response);
                                             EXPECT_FALSE(*response);
                                         }
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         String expectedHook =
                                             failure == "uninit" ? "update" : failure;
                                         EXPECT_EQ((*item)
                                                       ->instance_value("lastHook")
                                                       .and_then(&Json::as<String>),
                                                   expectedHook);
                                         // Storage retention is host work after activate/update. A failed script
                                         // must not prevent it, and the second tick must not re-enter that script.
                                         auto retained = (*item)->instance_value("scriptStorage");
                                         ASSERT_TRUE(retained);
                                         EXPECT_EQ(retained->get<String>("lastHook"), expectedHook);
                                         ASSERT_TRUE((*item)->uninit());
                                         EXPECT_FALSE((*item)->initialized());
                                         EXPECT_EQ((*item)
                                                       ->instance_value("lastHook")
                                                       .and_then(&Json::as<String>),
                                                   failure);
                                         std::string marker =
                                             "active-item-recovery:" + failure.utf8();
                                         EXPECT_EQ(std::ranges::
                                                       count_if(sink->records,
                                                                [&](std::string const& record) {
                                                                    return record.contains(
                                                                               marker) &&
                                                                           record.contains(
                                                                               "activeItem "
                                                                               "\"activeitemrecover"
                                                                               "y\"");
                                                                }),
                                                   1);
                                         sink->records.clear();

                                         // Reusing the same item proves uninit removed every callback group even
                                         // after a failed hook; duplicate registration remains a real error.
                                         ASSERT_TRUE(
                                             (*configuration)->set("recoveryItemFailure", "none"));
                                         ASSERT_TRUE((*item)->init(player, ToolHand::Primary));
                                         ASSERT_TRUE(
                                             (*item)->update(DT, FireMode::Primary, false, {}));
                                         auto response =
                                             (*item)->receive_message("recoveryProbe", true, {});
                                         ASSERT_TRUE(response);
                                         EXPECT_TRUE(*response);
                                         ASSERT_TRUE((*item)->uninit());
                                         EXPECT_FALSE((*item)->initialized());
                                     }

                                     auto invalid =
                                         ActiveItem::create(root, config, "/",
                                                            JsonObject{{"scriptDelta", "invalid"}});
                                     ASSERT_TRUE(invalid);
                                     EXPECT_FALSE((*invalid)->init(player, ToolHand::Primary));
                                     EXPECT_TRUE((*invalid)->uninit());
                                     EXPECT_FALSE((*invalid)->initialized());
                                 });
    });

namespace {
enum class DispatchHook { Update, Fire, End, Activate };

struct DispatchEvent {
    char item;
    DispatchHook hook;
    FireMode mode = FireMode::None;
    bool edge = false;

    bool operator==(DispatchEvent const&) const = default;
};

class ToolDispatchItem final : public Item, public FireableItem, public ActivatableItem {
    using Result = std::expected<void, StarException>;
public:
    ToolDispatchItem(Root& root, char id, std::vector<DispatchEvent>& events)
        : Item(root),
          id_(id),
          events_(events) {}

    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ToolDispatchItem, Item, FireableItem, ActivatableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ToolDispatchItem>();
    }
    std::expected<std::shared_ptr<Item>, StarException> clone() const override {
        return std::make_shared<ToolDispatchItem>(*this);
    }

    Result configure(bool twoHanded) {
        auto item = initialize(JsonObject{{"itemName", "dispatchprobe"},
                                          {"rarity", "common"},
                                          {"inventoryIcon", "/interface/inventory/portrait.png"},
                                          {"maxStack", 4},
                                          {"twoHanded", twoHanded}},
                               "/");
        if (!item)
            return item;
        set_count(4);
        return initialize_fireable(JsonObject{{"fireTime", 0},
                                              {"edgeTrigger", true},
                                              {"fireOnRelease", true},
                                              {"scripts", JsonArray{"/active-item-test.lua"}}});
    }

    Result update(float dt, FireMode fireMode, bool shifting,
                  HashSet<MoveControlType> const& moves) override {
        EXPECT_TRUE(shifting);
        if (auto recorded = record_(DispatchHook::Update, fireMode); !recorded)
            return recorded;
        return FireableItem::update(dt, fireMode, shifting, moves);
    }
    Result fire(FireMode fireMode, bool shifting, bool edge) override {
        EXPECT_TRUE(shifting);
        if (auto fired = FireableItem::fire(fireMode, shifting, edge); !fired)
            return fired;
        return record_(DispatchHook::Fire, fireMode, edge);
    }
    Result end_fire(FireMode fireMode, bool shifting) override {
        EXPECT_TRUE(shifting);
        if (auto ended = FireableItem::end_fire(fireMode, shifting); !ended)
            return ended;
        return record_(DispatchHook::End, fireMode);
    }
    std::expected<bool, StarException> active() const override {
        return active_;
    }
    void set_active(bool active) override {
        active_ = active;
    }
    bool usable() const override {
        return !empty();
    }
    Result activate() override {
        active_ = true;
        return record_(DispatchHook::Activate);
    }

    std::optional<DispatchHook> failOn;
    std::function<Result(DispatchHook)> onHook;
private:
    Result record_(DispatchHook hook, FireMode fireMode = FireMode::None, bool edge = false) {
        events_.get().emplace_back(id_, hook, fireMode, edge);
        if (failOn == hook)
            return std::unexpected(ItemException("dispatch callback failed"));
        if (onHook)
            return onHook(hook);
        return {};
    }

    char id_;
    std::reference_wrapper<std::vector<DispatchEvent>> events_;
    bool active_ = false;
};
}  // namespace

const GameTestRegistration TOOL_USER_FIRING_DISPATCH(
    "ToolUserTest", "FiringDispatchPreservesCallbacksAndEdges", [](GameTest& fixture) {
        with_scripted_item_owner(fixture, R"(
function fireTriggered()
  assert(item.consume(1))
end
)",
                                 [](Root& root, Player& player) {
                                     using enum DispatchHook;
                                     using enum FireMode;
                                     std::vector<DispatchEvent> events;
                                     auto primary =
                                         std::make_shared<ToolDispatchItem>(root, 'p', events);
                                     auto alt =
                                         std::make_shared<ToolDispatchItem>(root, 'a', events);
                                     auto twoHanded =
                                         std::make_shared<ToolDispatchItem>(root, 't', events);
                                     auto replacement =
                                         std::make_shared<ToolDispatchItem>(root, 'r', events);
                                     ASSERT_TRUE(primary->configure(false));
                                     ASSERT_TRUE(alt->configure(false));
                                     ASSERT_TRUE(twoHanded->configure(true));
                                     ASSERT_TRUE(replacement->configure(false));

                                     auto created = ToolUser::create(root);
                                     ASSERT_TRUE(created);
                                     auto& tools = **created;
                                     ASSERT_TRUE(tools.init(player));
                                     auto uninit =
                                         make_scope_exit([&] { EXPECT_TRUE(tools.uninit()); });
                                     auto expectTick =
                                         [&](std::initializer_list<DispatchEvent> expected,
                                             bool fails = false) {
                                             auto ticked = tools.tick(1.f / 60, true, {});
                                             if (fails) {
                                                 ASSERT_FALSE(ticked);
                                                 EXPECT_TRUE(ticked.error().is<ItemException>());
                                             } else {
                                                 ASSERT_TRUE(ticked) << ticked.error().what();
                                             }
                                             EXPECT_EQ(events,
                                                       std::vector<DispatchEvent>(expected));
                                             events.clear();
                                         };

                                     ASSERT_TRUE(tools.set_items(primary, alt));
                                     tools.begin_primary_fire();
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt, true},
                                                 {'a', Activate}});
                                     tools.end_primary_fire();
                                     expectTick({{'p', Update, None},
                                                 {'a', Update, Primary},
                                                 {'p', End, Primary},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.begin_primary_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.end_primary_fire();
                                     tools.end_alt_fire();
                                     expectTick({{'p', Update, None},
                                                 {'a', Update, None},
                                                 {'p', End, Primary}});
                                     EXPECT_EQ(primary->count(), 2u);
                                     EXPECT_EQ(alt->count(), 4u);

                                     ASSERT_TRUE(tools.set_items(twoHanded, alt));
                                     tools.begin_primary_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.begin_alt_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.end_primary_fire();
                                     expectTick(
                                         {{'t', Update, Alt}, {'t', Fire, Alt}, {'t', Activate}});
                                     tools.end_alt_fire();
                                     expectTick({{'t', Update, None}, {'t', End, Primary}});
                                     EXPECT_EQ(twoHanded->count(), 3u);

                                     tools.begin_primary_fire();
                                     expectTick({{'t', Update, Primary},
                                                 {'t', Fire, Primary, true},
                                                 {'t', Activate}});
                                     tools.begin_alt_fire();
                                     tools.cancel_firing();
                                     expectTick({{'t', Update, None}});

                                     ASSERT_TRUE(tools.set_items(primary, alt));
                                     tools.begin_primary_fire();
                                     tools.begin_alt_fire();
                                     alt->failOn = Update;
                                     expectTick({{'p', Update, Primary}, {'a', Update, Primary}},
                                                true);
                                     alt->failOn.reset();
                                     primary->failOn = Fire;
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary, true}},
                                                true);
                                     primary->failOn.reset();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt},
                                                 {'a', Activate}});
                                     tools.end_alt_fire();
                                     alt->failOn = End;
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'a', End, Alt}},
                                                true);
                                     alt->failOn.reset();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate}});
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate},
                                                 {'a', Fire, Alt, true},
                                                 {'a', Activate}});
                                     tools.end_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, None},
                                                 {'a', End, Alt},
                                                 {'p', Fire, Primary},
                                                 {'p', Activate}});

                                     // Replacement cancels held input, but activation still runs for the new item.
                                     // The old item must survive both the replacement and the activation callbacks.
                                     std::weak_ptr<ToolDispatchItem> oldPrimary = primary;
                                     primary->onHook = [&tools, replacement, alt,
                                                        oldPrimary](DispatchHook hook)
                                         -> std::expected<void, StarException> {
                                         if (hook != Fire)
                                             return {};
                                         auto equipped = tools.set_items(replacement, alt);
                                         EXPECT_FALSE(oldPrimary.expired());
                                         return equipped;
                                     };
                                     replacement->onHook = [oldPrimary](DispatchHook hook)
                                         -> std::expected<void, StarException> {
                                         if (hook == Activate)
                                             EXPECT_FALSE(oldPrimary.expired());
                                         return {};
                                     };
                                     primary.reset();
                                     tools.begin_alt_fire();
                                     expectTick({{'p', Update, Primary},
                                                 {'a', Update, Primary},
                                                 {'p', Fire, Primary},
                                                 {'r', Activate}});
                                     EXPECT_TRUE(oldPrimary.expired());
                                 });
    });
