#include "gtest/gtest.h"

import std;
import star.actor_movement_controller;
import star.algorithm;
import star.asset_path;
import star.assets;
import star.buffer;
import star.byte_array;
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
import star.image;
import star.json;
import star.light_source;
import star.list;
import star.logging;
import star.lua_root;
import star.matrix3;
import star.mixer;
import star.movement_controller;
import star.particle;
import star.player;
import star.player_companions;
import star.player_deployment;
import star.player_factory;
import star.random;
import star.root;
import star.string;
import star.string_view;
import star.test_player_world;
import star.uuid;
import star.vector;
import star.world_server;

using namespace Star;

namespace {

const GameTestRegistration DEPLOYMENT_LIFECYCLE(
    "PlayerDeployment", "RetriesAdmissionAndRetiresAnimationOutput", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
                if (!deployment.update(.25f, player.position()))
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

const GameTestRegistration DEPLOYMENT_LUA_IMAGE_CALLS(
    "PlayerDeployment", "DeferredLuaImagesKeepSubmissionSitesAfterUninit", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"({"name":"layer_probe"})"),
                                     File::relative_to(overlay, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"LUA(function update()
  local path = "/objects/protectorate/objects/protectoratetentacle2/protectoratetentacle2.png"
  local sprite = {image = path .. "?replace;110=1c1d1c.2", centered = false}
  localAnimator.addDrawable(sprite)
  localAnimator.addJsonDrawable(sprite)
end)LUA"),
                                     File::relative_to(overlay, "layer.lua")));
        auto root = headless_player_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto config = DeploymentConfig::parse(
            JsonObject{{"scripts", JsonArray{"/layer.lua"}}, {"scriptDelta", 1}});
        ASSERT_TRUE(config);
        PlayerWorldContext setup;
        ASSERT_TRUE(setup.init(**root));
        struct Sink final : NullRenderCallback {
            List<AssetPath> paths;
            std::expected<void, StarException> add_drawable(Drawable d,
                                                            EntityRenderLayer) override {
                if (d.is_image())
                    paths.push_back(d.image_part().image);
                return {};
            }
        } sink;
        PlayerDeployment deployment(**root, *config);
        ASSERT_TRUE(deployment.init(*setup.player, *setup.world));
        ASSERT_TRUE(deployment.update(1.f / 60, {}));
        ASSERT_TRUE(deployment.collect_render_events(sink, {}));
        ASSERT_TRUE(deployment.render(sink, {}));
        ASSERT_TRUE(deployment.uninit());
        ASSERT_EQ(sink.paths.size(), 2u);
        EXPECT_EQ(sink.paths[0], sink.paths[1]);
        for (auto const& path : sink.paths) {
            ASSERT_TRUE(path.script);
            EXPECT_EQ(path.script->source, "/layer.lua");
            EXPECT_TRUE(path.script->provider.contains("layer_probe"));
        }
        EXPECT_EQ(sink.paths[0].script->api, "addDrawable");
        EXPECT_EQ(sink.paths[0].script->line, 4);
        EXPECT_EQ(sink.paths[1].script->api, "addJsonDrawable");
        EXPECT_EQ(sink.paths[1].script->line, 5);
    });

const GameTestRegistration DEPLOYMENT_DRAWABLE_MOTION(
    "PlayerDeployment", "SamplesRelativePositionsByTableAcrossTicks", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        auto script = File::relative_to(overlay, "motion-test.lua");
        if (!fixture.check(bool(File::create_directory(overlay)) && File::write_file(String(R"LUA(
    local function part()
      return {line={{0,0},{1,1}}, width=1}
    end
    local fixed, moving, scratch, jumping = part(), part(), part(), part()
    local late = part()
    local function draw(d, x)
      d.position = {x, 0}
      localAnimator.addDrawable(d)
    end
    -- Invoke the same animator from another callback after player movement.
    function canDeploy()
      draw(part(), 2)
      draw(late, 15 - entity.position()[1])
      return true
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
      elseif step == 4 then
        draw(moving, 2)
      elseif step >= 15 then
        local x = entity.position()[1]
        local left, right = 42, 47
        if step == 16 then left, right = right, left end
        if step == 17 then right = 42.25 end
        draw(part(), left - x)
        draw(part(), right - x)
      else
        local p = entity.position()
        local fresh = part()
        fresh.position = {15 - p[1], 30 - p[2]}
        localAnimator.addDrawable(fresh, "overlay")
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
            Vec2F lastPosition{};
            PresentationContext presentation() const override {
                return PresentationContext(alpha);
            }
            std::expected<void, StarException> add_drawable(Drawable d,
                                                            EntityRenderLayer) override {
                lastPosition = d.position;
                positions.push_back(d.position[0]);
                return {};
            }
        } sink;
        auto& movement = setup.player->movement_controller();
        movement.set_position(Vec2F{});
        auto tick = [&] {
            return deployment.update(1.f / 60, {}) && deployment.collect_render_events(sink, {});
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

        Vec2F before{10, 20};
        movement.set_position(before);
        for (float height : {20.f, 22.f, 23.f, 23.f, 22.f, 20.f}) {
            ASSERT_TRUE(deployment.update(1.f / 60, setup.player->position()));
            Vec2F after{10, height};
            movement.set_position(after);
            ASSERT_TRUE(deployment.collect_render_events(sink, after));
            for (float alpha : {0.f, .25f, .5f, .75f, 1.f}) {
                sink.alpha = alpha;
                ASSERT_TRUE(deployment.render(sink, after));
                // ClientRenderCallback applies the player's presentation offset last.
                EXPECT_EQ(sink.lastPosition + (before - after) * (1.f - alpha), Vec2F(15, 30));
            }
            before = after;
        }

        for (float x : {10.f, 12.f, 11.f, 40.f}) {
            ASSERT_TRUE(deployment.update(1.f / 60, before));
            Vec2F after{x, 20};
            movement.set_position(after);
            ASSERT_TRUE(deployment.can_deploy().value_or(false));
            ASSERT_TRUE(deployment.collect_render_events(sink, after));
            for (float alpha : {0.f, .5f, 1.f}) {
                sink.alpha = alpha;
                sink.positions.clear();
                ASSERT_TRUE(deployment.render(sink, after));
                ASSERT_EQ(sink.positions.size(), 3u);
                // The client snaps parent motion on the final teleport.
                auto shift = x == 40.f ? 0.f : (before[0] - x) * (1.f - alpha);
                EXPECT_EQ(sink.positions[0] + shift, x == 40.f ? 44.f : 15.f);
                EXPECT_EQ(sink.positions[1] + shift, x + shift + 2.f);
                EXPECT_EQ(sink.positions[2] + shift, 15.f);
            }
            before = after;
        }

        // Fresh identical parts reverse order, then compete for the same old anchor.
        for (float x : {40.f, 41.f, 42.f}) {
            movement.set_position({x, 20});
            ASSERT_TRUE(deployment.update(1.f / 60, setup.player->position()));
            ASSERT_TRUE(deployment.collect_render_events(sink, setup.player->position()));
            sink.alpha = .5f;
            sink.positions.clear();
            ASSERT_TRUE(deployment.render(sink, {(x + before[0]) * .5f, 20}));
            if (x == 41.f)
                EXPECT_EQ(sink.positions, (List<float>{47.f, 42.f}));
            if (x == 42.f)
                EXPECT_EQ(sink.positions, (List<float>{41.5f, 41.75f}));
            before = setup.player->position();
        }
    });

const GameTestRegistration COMPANION_LOAD(
    "PlayerCompanions", "LiveScriptAndCategoriesCommitTogether", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
}  // namespace
