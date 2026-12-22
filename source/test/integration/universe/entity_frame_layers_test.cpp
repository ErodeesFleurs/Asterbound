#include "gtest/gtest.h"

import std;
import star.cellular_lighting;
import star.drawable;
import star.entity_rendering;
import star.entity_rendering_types;
import star.format;
import star.game_types;
import star.list;
import star.particle;
import star.simulation_boundary;
import star.vector;
import star.world_geometry;
import star.world_render_data;
import star.world_tiles;

using namespace Star;

namespace {

TEST(EntityFrameLayers, PublicationRetainsReadersAndCarriesOnlyValidLighting) {
    WorldFrames frames;
    WorldSnapshot world{};
    auto publish = [&](unsigned step, bool fresh, bool fail = false) {
        world.currentStep = step;
        return frames.publish(world, {},
                              [&](WorldRenderData& data) -> std::expected<void, StarException> {
                                  data.prepare_frame();
                                  data.entityDrawables.resize(1);
                                  data.entityDrawables.front().highlightEffect.level = float(step);
                                  data.tileMinPosition = Vec2I(step, 0);
                                  if (fresh) {
                                      data.lightMap = Lightmap(1, 1);
                                      if (auto set = data.lightMap.set(0, 0, float(step)); !set)
                                          return set;
                                      data.lightMapRevision = LightmapRevision{1, step};
                                      data.lightMinPosition = data.tileMinPosition;
                                  }
                                  if (fail)
                                      return std::unexpected(
                                          StarException("discard partial frame"));
                                  return {};
                              });
    };
    auto first = publish(1, true);
    ASSERT_TRUE(first);
    ASSERT_TRUE(publish(2, true));
    ASSERT_TRUE(publish(3, true));
    ASSERT_FALSE(publish(4, true, true));
    auto retained = frames.snapshot();
    ASSERT_TRUE(retained);
    EXPECT_EQ(retained->world.currentStep, 3u);
    ASSERT_TRUE(publish(5, false));
    auto latest = frames.snapshot();
    EXPECT_EQ(latest->publication, 4u);
    EXPECT_EQ(latest->data().lightMinPosition, Vec2I(3, 0));
    EXPECT_EQ(latest->data().lightMap.get(0, 0), Vec3F::filled(3));
    EXPECT_EQ((*first)->data().entityDrawables.front().highlightEffect.level, 1.f);
    EXPECT_EQ((*first)->data().tileMinPosition, Vec2I(1, 0));
    EXPECT_EQ((*first)->data().lightMap.get(0, 0), Vec3F::filled(1));
    frames.reset();
    EXPECT_FALSE(frames.snapshot());
    ASSERT_TRUE(publish(6, false));
    EXPECT_FALSE(frames.snapshot()->data().lightMapRevision);
    EXPECT_EQ(retained->data().lightMap.get(0, 0), Vec3F::filled(3));
}

TEST(EntityFrameLayers, LateReadersReturnBoundedBuffersOnlyToTheirWorld) {
    WorldFrames frames;
    auto publish = [&](unsigned step, unsigned& reused) {
        WorldSnapshot world{};
        world.currentStep = step;
        return frames.publish(world, {},
                              [&](WorldRenderData& data) -> std::expected<void, StarException> {
                                  reused = data.particles.empty()
                                               ? 0u
                                               : unsigned(data.particles.front().position[0]);
                                  data.prepare_frame();
                                  data.entityDrawables.resize(1);
                                  data.entityDrawables.front().highlightEffect.level = float(step);
                                  if (auto resized = data.tiles.set_size({1, 1}); !resized)
                                      return std::unexpected(StarException(resized.error().what()));
                                  data.tiles(0, 0).liquidLevel = step;
                                  data.particles.resize(1);
                                  data.particles.front().position = Vec2F(float(step), 0);
                                  data.lightMap = Lightmap(1, 1);
                                  if (auto set = data.lightMap.set(0, 0, float(step)); !set)
                                      return set;
                                  data.lightMapRevision = LightmapRevision{1, step};
                                  return {};
                              });
    };

    unsigned reused = 0;
    ASSERT_TRUE(publish(1, reused));
    std::latch release(1);
    auto read = [&release](WorldFrames::Snapshot held) {
        release.wait();
        auto const& data = held->data();
        EXPECT_EQ(data.entityDrawables.front().highlightEffect.level, 1.f);
        EXPECT_EQ(data.tiles(0, 0).liquidLevel, 1u);
        EXPECT_EQ(data.particles.front().position, Vec2F(1, 0));
        EXPECT_EQ(data.lightMap.get(0, 0), Vec3F::filled(1));
    };
    std::jthread readerA(read, frames.snapshot());
    std::jthread readerB(read, frames.snapshot());
    auto second = publish(2, reused);
    auto third = publish(3, reused);
    auto fourth = publish(4, reused);
    release.count_down();
    readerA.join();
    readerB.join();
    ASSERT_TRUE(second && third && fourth);
    second->reset();
    third->reset();

    // Three retired frames returned together; only two are kept. Hold all
    // new publications so they cannot replenish the pool during the check.
    auto fifth = publish(5, reused);
    ASSERT_TRUE(fifth);
    auto firstReuse = reused;
    auto sixth = publish(6, reused);
    ASSERT_TRUE(sixth);
    EXPECT_TRUE((firstReuse == 1 && reused == 2) || (firstReuse == 2 && reused == 1));
    ASSERT_TRUE(publish(7, reused));
    EXPECT_EQ(reused, 0u);

    frames.reset();
    fourth->reset();
    fifth->reset();
    ASSERT_TRUE(publish(8, reused));
    EXPECT_EQ(reused, 0u);
    EXPECT_EQ((*sixth)->data().particles.front().position, Vec2F(6, 0));
}

TEST(EntityFrameLayers, FailedWriterReusesStorageButCannotRelabelPartialLighting) {
    WorldFrames frames;
    auto initial =
        frames.publish({}, {}, [](WorldRenderData& data) -> std::expected<void, StarException> {
            data.lightMap = Lightmap(1, 1);
            data.lightMinPosition = Vec2I(3, 4);
            data.lightMapRevision = LightmapRevision{7, 1};
            return data.lightMap.set(0, 0, 5.f);
        });
    ASSERT_TRUE(initial);
    auto failed =
        frames.publish({}, {}, [](WorldRenderData& data) -> std::expected<void, StarException> {
            data.particles.resize(3);
            data.lightMap = Lightmap(1, 1);
            data.lightMinPosition = Vec2I(9, 9);
            if (auto set = data.lightMap.set(0, 0, 9.f); !set)
                return set;
            return std::unexpected(StarException("partial lighting"));
        });
    ASSERT_FALSE(failed);
    EXPECT_EQ(frames.snapshot(), *initial);
    auto retry =
        frames.publish({}, {}, [&](WorldRenderData& data) -> std::expected<void, StarException> {
            EXPECT_EQ(data.particles.size(), 3u);
            EXPECT_EQ(data.lightMapRevision, (*initial)->data().lightMapRevision);
            data.particles.clear();
            return {};
        });
    ASSERT_TRUE(retry);
    EXPECT_EQ((*retry)->publication, 2u);
    EXPECT_EQ((*retry)->data().lightMinPosition, Vec2I(3, 4));
    EXPECT_EQ((*retry)->data().lightMap.get(0, 0), Vec3F::filled(5));
}

TEST(EntityFrameLayers, StableAndChurningKeysReuseStorageAndKeepEntityOrder) {
    WorldRenderData frame;
    frame.entityDrawables.resize(2);
    FrameLayers<EntityDrawableGroup> routes;
    constexpr EntityRenderLayer SHARED_LAYER = 0;
    Drawable firstMarker, nextMarker, secondMarker;
    firstMarker.position = {1, 2};
    nextMarker.position = {3, 4};
    secondMarker.position = {5, 6};
    std::array<std::uintptr_t, 4> stableStorage{};
    std::array<std::array<std::uintptr_t, 4>, 2> vehicleStorage{};
    for (EntityRenderLayer i = 0; i < 1024; ++i) {
        // Stable first, then change one simulated vehicle layer every frame.
        auto const vehicleLayer = i < 16 ? 1u : i;
        frame.prepare_frame();
        auto& first = frame.entityDrawables[0];
        auto& second = frame.entityDrawables[1];
        first.highlightEffect.level = 0.25f;
        second.highlightEffect.level = 0.75f;
        first.layers.append(vehicleLayer, {});
        first.layers.append_range(SHARED_LAYER, {firstMarker, nextMarker});
        second.layers.append_range(SHARED_LAYER, {secondMarker});
        route_entity_drawables(routes, frame.entityDrawables);

        auto const bucketCount = i < 16 ? 2 : 3;
        ASSERT_EQ(std::ranges::distance(first.layers), bucketCount);
        ASSERT_EQ(std::ranges::distance(second.layers), 1);
        ASSERT_EQ(std::ranges::distance(routes), bucketCount);
        auto const& shared = *routes.begin();
        auto const& vehicle = *std::prev(routes.end());
        ASSERT_EQ(vehicle.first, vehicleLayer);
        ASSERT_EQ(shared.first, SHARED_LAYER);
        ASSERT_EQ(vehicle.second.size(), 1u);
        ASSERT_EQ(shared.second.size(), 2u);
        EXPECT_EQ(shared.second[0].highlightEffect.level, 0.25f);
        EXPECT_EQ(shared.second[1].highlightEffect.level, 0.75f);
        EXPECT_EQ(&shared.second[0].drawables.get(), &first.layers.begin()->second);
        EXPECT_EQ(&shared.second[1].drawables.get(), &second.layers.begin()->second);
        auto const& firstGroup = shared.second[0].drawables.get();
        auto const& secondGroup = shared.second[1].drawables.get();
        ASSERT_EQ(firstGroup.size(), 2u);
        ASSERT_EQ(secondGroup.size(), 1u);
        EXPECT_EQ(firstGroup[0].position, firstMarker.position);
        EXPECT_EQ(firstGroup[1].position, nextMarker.position);
        EXPECT_EQ(secondGroup.front().position, secondMarker.position);
        auto const& source = *std::prev(first.layers.end());
        ASSERT_EQ(source.first, vehicleLayer);
        EXPECT_EQ(&vehicle.second.front().drawables.get(), &source.second);
        // Nodes and list buffers survive, including the stable key encountered
        // *after* a new key. Churn needs only two alternating vehicle buckets.
        std::array const changing{reinterpret_cast<std::uintptr_t>(&source),
                                  reinterpret_cast<std::uintptr_t>(source.second.data()),
                                  reinterpret_cast<std::uintptr_t>(&vehicle),
                                  reinterpret_cast<std::uintptr_t>(vehicle.second.data())};
        std::array const stable{reinterpret_cast<std::uintptr_t>(&shared),
                                reinterpret_cast<std::uintptr_t>(shared.second.data()),
                                reinterpret_cast<std::uintptr_t>(
                                    shared.second[0].drawables.get().data()),
                                reinterpret_cast<std::uintptr_t>(
                                    shared.second[1].drawables.get().data())};
        if (i == 0) {
            stableStorage = stable;
            vehicleStorage.fill(changing);
        }
        if (i == 16)
            vehicleStorage[0] = changing;
        EXPECT_EQ(stable, stableStorage);
        ASSERT_EQ(changing, vehicleStorage[i % 2]);
    }
    // When a layer disappears and stays absent, release its node and buffer.
    for (int i = 0; i < 3; ++i) {
        frame.prepare_frame();
        route_entity_drawables(routes, frame.entityDrawables);
    }
    EXPECT_TRUE(std::ranges::empty(routes));
    EXPECT_TRUE(std::ranges::empty(frame.entityDrawables[0].layers));
}

TEST(EntityFrameLayers, DefaultDrawableBatchStopsAtTheFirstSinkError) {
    struct RejectSecondDrawable : NullRenderCallback {
        std::expected<void, StarException> add_drawable(Drawable drawable,
                                                        EntityRenderLayer layer) override {
            positions.push_back(drawable.position);
            layers.push_back(layer);
            if (positions.size() == 2)
                return std::unexpected(StarException("Rejected second drawable"));
            return {};
        }
        List<Vec2F> positions;
        List<EntityRenderLayer> layers;
    } sink;
    RenderCallback& callback = sink;
    constexpr auto LAYER = RENDER_LAYER_NPC;
    ASSERT_TRUE(callback.add_drawables({}, LAYER));
    EXPECT_TRUE(sink.positions.empty());
    Drawable first, second, third;
    first.position = {1, 2};
    second.position = {3, 4};
    third.position = {5, 6};
    auto result = callback.add_drawables({first, second, third}, LAYER, {8, -2});
    ASSERT_FALSE(result);
    EXPECT_NE(std::string_view(result.error().what()).find("Rejected second drawable"),
              std::string_view::npos);
    EXPECT_EQ(sink.positions, (List<Vec2F>{{9, 0}, {11, 2}}));
    EXPECT_EQ(sink.layers, (List<EntityRenderLayer>{LAYER, LAYER}));
}

}  // namespace
