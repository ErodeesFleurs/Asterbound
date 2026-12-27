import std;
import star.algorithm;
import star.asset_changes;
import star.asset_dependencies;
import star.audio;
import star.assets;
import star.asset_path;
import star.buffer;
import star.byte_array;
import star.directives;
import star.drawable;
import star.color;
import star.file;
import star.format;
import star.game_test;
import star.font;
import star.image;
import star.image_metadata_database;
import star.io_device;
import star.json;
import star.line;
import star.list;
import star.logging;
import star.matrix3;
import star.poly;
import star.rect;
import star.resource_budget;
import star.root;
import star.content_runtime;
import star.set;
import star.string;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

namespace {
Assets::Settings reference_cache_settings(std::uint64_t budget = 8, float referenceTtl = 300) {
    Assets::Settings settings{};
    settings.assetTimeToLive = -1;
    settings.workerPoolSize = 0;
    settings.referenceImageTimeToLive = referenceTtl;
    settings.referenceImagePixelBudget = budget;
    return settings;
}

std::expected<void, StarException> write_reference_cache_assets(GameTest& fixture,
                                                                String const& directory) {
    auto preload = File::write_file(String("[]"), File::relative_to(directory, "preload.config"));
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    struct PngFixture {
        std::string_view name;
        Vec2U size;
        Vec4B color;
    };
    for (auto const& png : std::array{PngFixture{"base.png", {2, 2}, {255, 255, 255, 255}},
                                      PngFixture{"ordinary.png", {1, 1}, {0, 0, 255, 255}},
                                      PngFixture{"red.png", {2, 2}, {255, 0, 0, 255}},
                                      PngFixture{"green.png", {2, 2}, {0, 255, 0, 255}},
                                      PngFixture{"mask.png", {2, 2}, {0, 0, 0, 128}},
                                      PngFixture{"large.png", {3, 2}, {0, 0, 255, 255}}}) {
        Buffer buffer;
        auto written =
            Image::filled(png.size, png.color).write_png(fixture.root().logger(), buffer);
        if (!written)
            return std::unexpected(std::move(written.error()));
        auto stored = File::write_file(buffer.take_data(), File::relative_to(directory, png.name));
        if (!stored)
            return std::unexpected(std::move(stored.error()));
    }
    return {};
}

std::expected<std::shared_ptr<Assets>, StarException>
reference_cache_assets(GameTest& fixture, String const& directory,
                       Assets::Settings const& settings) {
    return Assets::create(fixture.root().logger(), fixture.root().random(),
                          fixture.root().log_map(), settings, {directory});
}

std::expected<std::unique_ptr<Root>, StarException> metadata_root(GameTest& fixture,
                                                                  String const& directory) {
    if (auto written = write_reference_cache_assets(fixture, directory); !written)
        return std::unexpected(std::move(written.error()));
    auto settings = private_root_settings(fixture.root_settings(), directory);
    settings.logDirectory = fixture.root_settings().logDirectory;
    settings.assetDirectories.clear();
    settings.assetSources = {directory};
    settings.assetsSettings.missingImage = {};
    return Root::create(std::move(settings));
}

// No decoded strong handle escapes this helper, including the expected result.
void observe_image(Assets& assets, String const& path, Vec2U size, Vec4B color,
                   std::weak_ptr<Image const>& lifetime) {
    SCOPED_TRACE(path.utf8());
    auto image = assets.image(path);
    ASSERT_TRUE(image) << image.error().what();
    ASSERT_TRUE(*image);
    lifetime = *image;
    ASSERT_EQ((*image)->size(), size);
    for (unsigned y = 0; y < size[1]; ++y) {
        for (unsigned x = 0; x < size[0]; ++x) {
            auto pixel = (*image)->get(x, y);
            ASSERT_TRUE(pixel) << pixel.error().what();
            EXPECT_EQ(*pixel, color);
        }
    }
}

void expect_independent_image(std::weak_ptr<Image const> const& result,
                              std::weak_ptr<Image const> const& source) {
    ASSERT_FALSE(result.expired());
    ASSERT_FALSE(source.expired());
    EXPECT_NE(result.lock().get(), source.lock().get());
}
}  // namespace

const GameTestRegistration ASSETS_CACHE_RETIRE_BATCHES(
    "AssetsTest", "ZeroBudgetDrainsAcrossBatchesAndPreservesHeldDocuments", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        StringList paths;
        for (unsigned i = 0; i < 300; ++i) {
            String name(Star::format("part-{}.json", i));
            ASSERT_TRUE(
                File::write_file(String(R"({"n":42})"), File::relative_to(*directory, name)));
            paths.push_back("/" + name);
        }
        auto settings = reference_cache_settings();
        settings.assetTimeToLive = 3600;
        settings.budget.jsonBytes = 0;
        auto service = reference_cache_assets(fixture, *directory, settings);
        ASSERT_TRUE(service);
        auto& cache = **service;
        cache.cleanup();
        {
            auto held = cache.json(paths.front());
            ASSERT_TRUE(held);
            auto one = cache.cache_usage().jsonBytes;
            for (auto const& path : paths)
                ASSERT_EQ(cache.json(path + ":n"), Json(42));
            cache.cleanup();
            EXPECT_EQ(cache.cache_usage().jsonBytes, one);
            auto misses = cache.cache_usage().misses;
            EXPECT_EQ(cache.json(paths.front()), *held);
            EXPECT_EQ(cache.cache_usage().misses, misses);
            EXPECT_EQ(cache.json(paths.back() + ":n"), Json(42));
            EXPECT_EQ(cache.cache_usage().misses, misses + 1);
        }
        cache.cleanup();
        EXPECT_EQ(cache.cache_usage().jsonBytes, 0u);
    });

const GameTestRegistration METADATA_DIRECTIVE_BUDGET(
    "ImageMetadataTest", "BudgetMatchesLoadedPixelsWithAndWithoutPlaceholder",
    [](GameTest& fixture) {
        for (bool fallback : {false, true}) {
            TestDirectory directory(fixture.root().random());
            ASSERT_TRUE(directory);
            ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
            auto settings = private_root_settings(fixture.root_settings(), *directory);
            settings.assetDirectories.clear();
            settings.assetSources = {*directory};
            settings.assetsSettings.missingImage = {};
            if (fallback)
                settings.assetsSettings.missingImage = "/ordinary.png";
            auto root = Root::create(std::move(settings));
            ASSERT_TRUE(root) << root.error().what();
            auto assets = (*root)->assets();
            ASSERT_TRUE(assets);
            ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());
            AssetPath cropped("/base.png?scale=1000000?crop=10;10;13;14");
            EXPECT_EQ(metadata.image_size(cropped), Vec2U(3, 4));
            AssetPath rejected("/base.png?scalenearest=128;1?scale=65;1?setcolor=112233");
            for (int pass = 0; pass < 2; ++pass) {
                auto size = metadata.image_size(rejected);
                auto region = metadata.non_empty_region(rejected);
                auto image = (*assets)->image(rejected);
                if (fallback) {
                    ASSERT_TRUE(image);
                    EXPECT_EQ((*image)->get32(0, 0), Vec4B(0, 0, 255, 255));
                    EXPECT_EQ(size, Vec2U(1, 1));
                    EXPECT_EQ(region, RectU::with_size({0, 0}, {1, 1}));
                } else {
                    EXPECT_FALSE(size);
                    EXPECT_FALSE(region);
                    EXPECT_FALSE(image);
                }
            }
        }
    });

const GameTestRegistration METADATA_DIRECTIVE_ALPHA(
    "ImageMetadataTest", "DirectiveAlphaMatchesLoadedPixels", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = metadata_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();

        AssetPath const base("/base.png");  // 2x2 opaque white; all four pixels occupy one tile.
        AssetPath const tinted("/base.png?setcolor=112233");
        AssetPath const padded("/base.png?border=2;ffffff00?setcolor=445566");
        AssetPath const replaced("/base.png?setcolor=ff0000?replace;ff0000=ffffff00");
        AssetPath split("/base.png?setcolor=ff0000");
        split.directives.append(Directives("prefix??replace;ff0000=ffffff00"));
        auto trailing = split;
        trailing.directives.append(Directives("?brightness=10?setcolor=abcdef"));
        auto partial = AssetPath("/base.png?setcolor=ff0000");
        partial.directives.append(Directives("prefix??replace;ff0000=ffffff00?setcolor=abcdef"));

        std::array paths{base, tinted, padded, replaced, split, trailing, partial};
        for (bool reverse : {false, true}) {
            ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());
            if (reverse)
                std::ranges::reverse(paths);
            for (auto const& path : paths) {
                SCOPED_TRACE(AssetPath::join(path).utf8());
                auto image = (*assets)->image(path);
                ASSERT_TRUE(image) << image.error().what();
                ASSERT_EQ((*image)->size(), path == padded ? Vec2U(6, 6) : Vec2U(2, 2));
                RectU expectedRegion = RectU::null();
                List<Vec2I> expectedSpaces;
                for (unsigned y = 0; y < (*image)->height(); ++y) {
                    for (unsigned x = 0; x < (*image)->width(); ++x) {
                        auto pixel = (*image)->get(x, y);
                        ASSERT_TRUE(pixel);
                        if ((*pixel)[3]) {
                            expectedRegion.combine(RectU::with_size({x, y}, {1, 1}));
                            if (expectedSpaces.empty())
                                expectedSpaces.push_back({0, 0});
                        }
                    }
                }
                EXPECT_EQ(expectedSpaces.empty(),
                          !(path == base || path == tinted || path == padded));
                EXPECT_EQ(metadata.non_empty_region(path), expectedRegion);
                EXPECT_EQ(metadata.image_spaces(path, {}, 1.0f / 64, false), expectedSpaces);
            }
        }

        ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());
        ASSERT_EQ(metadata.non_empty_region(split), RectU::null());
        ASSERT_EQ(metadata.image_spaces(split, {}, 1.0f / 64, false), List<Vec2I>{});
        AssetPath invalid = split;
        invalid.directives.append(Directives("?badoperation?setcolor=abcdef"));
        ASSERT_FALSE((*assets)->image(invalid));
        EXPECT_FALSE(metadata.non_empty_region(invalid));
        EXPECT_FALSE(metadata.image_spaces(invalid, {}, 1.0f / 64, false));

        // A cache clear cannot expose an edit made outside this generation.
        ASSERT_TRUE(File::write_file(String("not PNG"), File::relative_to(*directory, "base.png")));
        (*assets)->clear_cache();
        EXPECT_EQ(metadata.non_empty_region(partial), RectU::null());
        EXPECT_EQ(metadata.image_spaces(trailing, {}, 1.0f / 64, false), List<Vec2I>{});

        // Neither the normalized key nor its color aliases survive a content change.
        ASSERT_TRUE((*root)->hot_reload());
        EXPECT_FALSE(metadata.non_empty_region(partial));
        EXPECT_FALSE(metadata.image_spaces(trailing, {}, 1.0f / 64, false));
        EXPECT_FALSE(metadata.non_empty_region(split));
        EXPECT_FALSE(metadata.image_spaces(split, {}, 1.0f / 64, false));
    });

const GameTestRegistration
    DRAWABLE_LOCAL_BOUNDS("DrawableTest", "LocalBoundsAndCenteredHighlight", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = metadata_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ImageMetadataDatabase metadata((*root)->content(), (*root)->presentation_random());

        Drawable sprite;
        sprite.position = {16, -8};
        sprite.part =
            Drawable::ImagePart{"/large.png?border=1;ffffff00", Mat3F(-2, 0, 8, 0, 3, -7, 0, 0, 1)};
        // A mirrored 5x4 image with an opaque 3x2 interior.
        EXPECT_EQ(sprite.local_bound_box(metadata, false), RectF(-2, -7, 8, 5));
        EXPECT_EQ(sprite.local_bound_box(metadata, true), RectF(0, -4, 6, 2));
        EXPECT_EQ(sprite.bound_box(metadata, false), RectF(14, -15, 24, -3));

        // Neither extreme is on the original min/max diagonal after this shear.
        sprite.image_part().transformation = Mat3F(-2, 1, 8, 2, -3, -7, 0, 0, 1);
        sprite.position = {0x1p29f, -0x1p29f};
        EXPECT_EQ(sprite.local_bound_box(metadata, false), RectF(-2, -19, 12, 3));
        sprite.color = Color::rgba(37, 69, 91, 173);
        sprite.fullbright = true;
        sprite.spriteEmission = Drawable::SpriteEmission::LightSource;
        auto const original = sprite;
        auto highlighted = sprite.with_directives(metadata, Directives("?border=2;ff3344"));
        ASSERT_TRUE(highlighted) << highlighted.error().what();
        EXPECT_EQ(AssetPath::join(highlighted->image_part().image),
                  "/large.png?border=1;ffffff00?border=2;ff3344");
        EXPECT_EQ(highlighted->image_part().transformation.transform_point(Vec2F(4.5f, 4)),
                  Vec2F(5, -8));
        EXPECT_EQ(highlighted->position, original.position);
        EXPECT_EQ(highlighted->color, original.color);
        EXPECT_EQ(highlighted->fullbright, original.fullbright);
        EXPECT_EQ(highlighted->spriteEmission, original.spriteEmission);
        EXPECT_FALSE(sprite.with_directives(metadata, Directives("?border=4294967295;ffffff")));
        EXPECT_EQ(sprite, original);

        sprite.image_part().image = "/base.png?replace;ffffff=ffffff00";
        EXPECT_EQ(sprite.local_bound_box(metadata, true), RectF::null());
        EXPECT_EQ(sprite.bound_box(metadata, true), RectF::null());
        sprite.image_part().image = "/missing.png";
        EXPECT_FALSE(sprite.local_bound_box(metadata, false));
        EXPECT_FALSE(sprite.bound_box(metadata, true));
        EXPECT_EQ(sprite.with_directives(metadata, Directives{}), sprite);

        auto line = Drawable::make_line({{5, -2}, {1, 4}}, 1, sprite.color, {2, 3});
        EXPECT_EQ(line.local_bound_box(metadata, false), RectF(1, -2, 5, 4));
        auto poly = Drawable::make_poly(PolyF(RectF(-1, 2, 6, 7)), sprite.color, {2, 3});
        EXPECT_EQ(poly.local_bound_box(metadata, false), RectF(-1, 2, 6, 7));
        EXPECT_EQ(poly.bound_box(metadata, false), RectF(1, 5, 8, 10));
    });

const GameTestRegistration ASSETS_INHERIT_FRAME_INPUTS(
    "AssetsTest", "InheritedImagesTrackFrameProbesReferencesAndFallbacks", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        ASSERT_TRUE(
            File::write_file(String(R"({"frameList":{"all":[0,0,2,2]},"aliases":{"part":"all"}})"),
                             File::relative_to(*directory, "default.frames")));
        auto& host = fixture.root();
        auto settings = reference_cache_settings();
        settings.missingImage = "/ordinary.png";
        Logger logger;
        logger.remove_stdout_sink();
        auto discover = [&] {
            return Assets::create_discovered(logger, host.random(), host.log_map(), settings, {},
                                             {*directory}, true);
        };
        auto first = discover();
        ASSERT_TRUE(first) << first.error().what();
        AssetPath const path("/base.png:part?blendmult=/red.png");
        auto red = (*first)->image(path);
        ASSERT_TRUE(red);
        EXPECT_EQ((*red)->get32(0, 0), Vec4B(255, 0, 0, 255));
        auto missing = (*first)->image("/missing.png");
        ASSERT_TRUE(missing);
        EXPECT_EQ((*missing)->size(), Vec2U(1, 1));
        auto second = discover();
        ASSERT_TRUE(second);
        auto unchanged = AssetChanges::between(**first, **second, {});
        ASSERT_TRUE(unchanged);
        auto reused = (*second)->inherit_cache(**first, *unchanged);
        EXPECT_GT(reused.reusedImages, 0u);
        AssetReads inputs;
        {
            AssetReadScope capture(inputs);
            EXPECT_EQ((*second)->try_image(path), *red);
        }
        EXPECT_TRUE(inputs.paths.contains("/default.frames"));
        EXPECT_TRUE(inputs.paths.contains("/base.frames"));
        EXPECT_TRUE(inputs.paths.contains("/red.frames"));
        EXPECT_TRUE(inputs.paths.contains("/red.png"));
        auto fallback = (*second)->try_image("/missing.png");
        ASSERT_TRUE(fallback);
        EXPECT_FALSE(*fallback);
        ASSERT_TRUE((*second)->image("/missing.png"));

        auto green = File::read_file(File::relative_to(*directory, "green.png"));
        ASSERT_TRUE(green);
        for (auto const& name : {String("red.png"), String("missing.png")})
            ASSERT_TRUE(File::write_file(*green, File::relative_to(*directory, name)));
        auto third = discover();
        ASSERT_TRUE(third);
        auto changed = AssetChanges::between(**second, **third, {});
        ASSERT_TRUE(changed);
        (*third)->inherit_cache(**second, *changed);
        auto result = (*third)->image(path);
        ASSERT_TRUE(result);
        EXPECT_EQ((*result)->get32(1, 1), Vec4B(0, 255, 0, 255));
        auto repaired = (*third)->image("/missing.png");
        ASSERT_TRUE(repaired);
        EXPECT_EQ((*repaired)->size(), Vec2U(2, 2));
        EXPECT_EQ((*red)->get32(1, 1), Vec4B(255, 0, 0, 255));

        ASSERT_TRUE(File::write_file(String(R"({"frameList":{"part":[0,0,1,2]}})"),
                                     File::relative_to(*directory, "base.frames")));
        auto fourth = discover();
        ASSERT_TRUE(fourth);
        auto addedFrame = AssetChanges::between(**third, **fourth, {});
        ASSERT_TRUE(addedFrame);
        (*fourth)->inherit_cache(**third, *addedFrame);
        auto narrower = (*fourth)->image(path);
        ASSERT_TRUE(narrower);
        EXPECT_EQ((*narrower)->size(), Vec2U(1, 2));
        EXPECT_EQ((*result)->size(), Vec2U(2, 2));
    });

const GameTestRegistration ASSETS_INHERIT_PRELOAD_POLICY(
    "AssetsTest", "InheritedCacheKeepsDestinationPreloadsAndPendingRequests",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto& host = fixture.root();
        auto settings = reference_cache_settings();
        settings.assetTimeToLive = 3600;
        settings.budget.imageBytes = 0;
        auto discover = [&] {
            return Assets::create_discovered(host.logger(), host.random(), host.log_map(), settings,
                                             {}, {*directory}, true);
        };
        auto preload = File::relative_to(*directory, "preload.config");
        ASSERT_TRUE(
            File::write_file(String(R"([{"type":"image","path":"/ordinary.png"}])"), preload));
        auto previous = discover();
        ASSERT_TRUE(previous);
        ASSERT_TRUE((*previous)->image("/base.png"));
        ASSERT_TRUE((*previous)->image("/red.png"));
        ASSERT_TRUE(File::write_file(String(R"([{"type":"image","path":"/base.png"}])"), preload));
        auto current = discover();
        ASSERT_TRUE(current);
        auto base = (*current)->try_image("/base.png");
        ASSERT_TRUE(base && *base);
        ASSERT_TRUE((*current)->queue_images(StringList{"/red.png"}));
        auto changes = AssetChanges::between(**previous, **current, {});
        ASSERT_TRUE(changes);
        (*current)->inherit_cache(**previous, *changes);
        EXPECT_EQ((*current)->try_image("/base.png"), *base);
        auto pending = (*current)->try_image("/red.png");
        ASSERT_TRUE(pending);
        EXPECT_FALSE(*pending);
        auto inherited = (*current)->try_image("/ordinary.png");
        ASSERT_TRUE(inherited && *inherited);
        EXPECT_EQ((*previous)->try_image("/ordinary.png"), *inherited);
        std::weak_ptr<Image const> oldPin = *inherited;
        std::weak_ptr<Image const> newPin = *base;
        inherited->reset();
        base->reset();
        previous->reset();
        (*current)->cleanup();
        EXPECT_TRUE(oldPin.expired());
        EXPECT_FALSE(newPin.expired());
        EXPECT_EQ((*current)->cache_usage().imageBytes, 16u);
    });

const GameTestRegistration ASSETS_FRAME_ALIAS_RETIREMENT(
    "AssetsTest", "FrameAliasesReleaseBackingInOnePassButRespectExternalPins",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        String frames = R"({"frameList":{"all":[0,0,2,2]},"aliases":{"a":"all","b":"all")";
        for (unsigned i = 0; i < 300; ++i)
            frames += Star::format(R"(,"alias{}":"all")", i);
        ASSERT_TRUE(File::write_file(frames + "}}", File::relative_to(*directory, "base.frames")));
        auto service = reference_cache_assets(fixture, *directory, reference_cache_settings());
        ASSERT_TRUE(service);
        auto& cache = **service;
        for (bool explicitClear : {false, true}) {
            auto purge = [&] {
                if (explicitClear)
                    cache.clear_cache();
                else
                    cache.cleanup();
            };
            std::weak_ptr<Image const> target;
            observe_image(cache, "/base.png:a", {2, 2}, Vec4B::filled(255), target);
            EXPECT_EQ(cache.image("/base.png:b"), target.lock());
            for (unsigned i = 0; i < 300; ++i) {
                String path = Star::format("/base.png:alias{}", i);
                EXPECT_EQ(cache.image(path), target.lock());
            }
            EXPECT_EQ(cache.image("/base.png:all"), target.lock());
            purge();
            EXPECT_TRUE(target.expired());
            EXPECT_EQ(cache.cache_usage().imageBytes, 0u);

            auto held = cache.image("/base.png:b");
            ASSERT_TRUE(held);
            purge();
            EXPECT_EQ(cache.cache_usage().imageBytes, 16u);
            EXPECT_EQ(cache.image("/base.png:all"), *held);
            held->reset();
            purge();
            EXPECT_EQ(cache.cache_usage().imageBytes, 0u);
        }
    });

const GameTestRegistration ASSETS_CACHE_PRESSURE(
    "AssetsTest", "CachePressureTrimsLeastRecentAndRespectsPreloads", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto preload = File::relative_to(*directory, "preload.config");
        ASSERT_TRUE(
            File::write_file(String(R"([{"type":"image","path":"/ordinary.png"}])"), preload));
        auto settings = reference_cache_settings();
        settings.assetTimeToLive = 3600;
        settings.budget.imageBytes = 20;
        auto assets = reference_cache_assets(fixture, *directory, settings);
        ASSERT_TRUE(assets) << assets.error().what();
        auto& cache = **assets;
        auto before = cache.cache_usage();
        EXPECT_EQ(before.imageBytes, 4u);
        std::weak_ptr<Image const> first, second;
        observe_image(cache, "/red.png", {2, 2}, {255, 0, 0, 255}, first);
        observe_image(cache, "/green.png", {2, 2}, {0, 255, 0, 255}, second);
        EXPECT_EQ(cache.image("/red.png"), first.lock());
        auto loaded = cache.cache_usage();
        EXPECT_EQ(loaded.hits, before.hits + 1);
        EXPECT_EQ(loaded.misses, before.misses + 2);
        EXPECT_EQ(loaded.imageBytes, 36u);
        cache.cleanup();
        EXPECT_TRUE(second.expired());
        EXPECT_FALSE(first.expired());
        EXPECT_EQ(cache.cache_usage().imageBytes, 20u);
        EXPECT_EQ(cache.cache_usage().evictions, loaded.evictions + 1);
        auto held = cache.image("/large.png");
        ASSERT_TRUE(held);
        cache.cleanup();
        EXPECT_TRUE(first.expired());
        EXPECT_EQ(cache.cache_usage().imageBytes, 28u);
        EXPECT_EQ(cache.try_image("/large.png"), *held);
        held->reset();
        cache.cleanup();
        EXPECT_EQ(cache.cache_usage().imageBytes, 4u);
        auto ordinary = cache.try_image("/ordinary.png");
        ASSERT_TRUE(ordinary && *ordinary);
    });

const GameTestRegistration ASSETS_JSON_SELECTOR_RESIDENCY(
    "AssetsTest", "SelectorsShareOneDocumentAndSurviveItsEviction", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto preload = File::relative_to(*directory, "preload.config");
        ASSERT_TRUE(File::write_file(String("[]"), preload));
        ASSERT_TRUE(File::write_file(String(R"({"items":[{"id":7}]})"),
                                     File::relative_to(*directory, "data.json")));
        auto settings = reference_cache_settings();
        settings.assetTimeToLive = 3600;
        settings.budget.jsonBytes = 0;
        auto service = reference_cache_assets(fixture, *directory, settings);
        ASSERT_TRUE(service);
        auto& cache = **service;
        cache.cleanup();
        auto selected = cache.json("/data.json:items[0]");
        ASSERT_TRUE(selected);
        auto loaded = cache.cache_usage();
        EXPECT_FALSE(cache.json("/data.json:items[1]"));
        EXPECT_EQ(cache.json("/data.json:items[0].id"), Json(7));
        EXPECT_TRUE(cache.json("/data.json"));
        auto queried = cache.cache_usage();
        EXPECT_EQ(queried.misses, loaded.misses);
        EXPECT_EQ(queried.hits, loaded.hits + 3);
        EXPECT_EQ(queried.jsonBytes, loaded.jsonBytes);
        cache.cleanup();
        EXPECT_EQ(cache.cache_usage().jsonBytes, 0u);
        EXPECT_EQ(selected->get("id"), Json(7));

        ASSERT_TRUE(
            File::write_file(String(R"([{"type":"json","path":"/data.json:items[0]"}])"), preload));
        auto pinned = reference_cache_assets(fixture, *directory, settings);
        ASSERT_TRUE(pinned);
        (*pinned)->cleanup();
        EXPECT_EQ((*pinned)->cache_usage().jsonBytes, loaded.jsonBytes);
        ASSERT_TRUE(
            File::write_file(String(R"([{"type":"json","path":"/data.json:items[1]"}])"), preload));
        EXPECT_FALSE(reference_cache_assets(fixture, *directory, settings));
    });

const GameTestRegistration
    ASSETS_CACHE_HOT_SET("AssetsTest", "RepeatedAccessSurvivesAColdScanAndCanBeDemoted",
                         [](GameTest& fixture) {
                             TestDirectory directory(fixture.root().random());
                             ASSERT_TRUE(directory);
                             ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
                             auto settings = reference_cache_settings();
                             settings.assetTimeToLive = 3600;
                             settings.budget.imageBytes = 32;
                             auto service = reference_cache_assets(fixture, *directory, settings);
                             ASSERT_TRUE(service);
                             auto& cache = **service;
                             std::weak_ptr<Image const> red, green, mask;
                             observe_image(cache, "/red.png", {2, 2}, {255, 0, 0, 255}, red);
                             EXPECT_EQ(cache.image("/red.png"), red.lock());
                             observe_image(cache, "/green.png", {2, 2}, {0, 255, 0, 255}, green);
                             observe_image(cache, "/mask.png", {2, 2}, {0, 0, 0, 128}, mask);
                             cache.cleanup();
                             EXPECT_FALSE(red.expired());
                             EXPECT_TRUE(green.expired());
                             EXPECT_FALSE(mask.expired());
                             EXPECT_EQ(cache.image("/mask.png"), mask.lock());
                             ASSERT_TRUE(cache.image("/green.png"));
                             cache.cleanup();
                             EXPECT_TRUE(red.expired());
                             EXPECT_FALSE(mask.expired());
                             EXPECT_EQ(cache.cache_usage().imageBytes, 32u);
                         });

const GameTestRegistration ASSETS_JSON_OVERCOMMITTED(
    "AssetsTest", "PinnedJsonDoesNotFlushTheWorkingSetEveryCleanup", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(File::write_file(String(R"([{"type":"json","path":"/pinned.json"}])"),
                                     File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String("[\"" + std::string(8192, 'x') + "\"]"),
                                     File::relative_to(*directory, "pinned.json")));
        ASSERT_TRUE(File::write_file(String(R"({"nested":{"value":3}})"),
                                     File::relative_to(*directory, "hot.json")));
        auto settings = reference_cache_settings();
        settings.assetTimeToLive = 3600;
        settings.budget.jsonBytes = 4096;
        auto service = reference_cache_assets(fixture, *directory, settings);
        ASSERT_TRUE(service);
        auto& cache = **service;
        cache.clear_cache();
        auto pinned = cache.cache_usage().jsonBytes;
        ASSERT_GT(pinned, settings.budget.jsonBytes);
        EXPECT_EQ(cache.json("/hot.json:nested.value"), Json(3));
        auto loaded = cache.cache_usage();
        for (int i = 0; i < 4; ++i) {
            cache.cleanup();
            EXPECT_EQ(cache.json("/hot.json:nested.value"), Json(3));
        }
        EXPECT_EQ(cache.cache_usage().misses, loaded.misses);
        cache.clear_cache();
        EXPECT_EQ(cache.cache_usage().jsonBytes, pinned);
    });

const GameTestRegistration ASSETS_ZERO_BUDGET_PINS(
    "AssetsTest", "ZeroBudgetsReleaseRawJsonAudioAndFontAfterLastPin", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto& host = fixture.root();
        auto source = host.assets();
        ASSERT_TRUE(source);
        auto fontBytes = (*source)->bytes("/font/unifont.woff2");
        ASSERT_TRUE(fontBytes);
        ASSERT_TRUE(File::write_file(**fontBytes, File::relative_to(*directory, "sample.woff2")));
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"value":{"n":123}})"),
                                     File::relative_to(*directory, "data.json")));
        constexpr std::array<unsigned char, 48> WAV{'R',  'I',  'F', 'F', 40,   0,    0,    0,
                                                    'W',  'A',  'V', 'E', 'f',  'm',  't',  ' ',
                                                    16,   0,    0,   0,   1,    0,    1,    0,
                                                    0x40, 0x1f, 0,   0,   0x80, 0x3e, 0,    0,
                                                    2,    0,    16,  0,   'd',  'a',  't',  'a',
                                                    4,    0,    0,   0,   0x34, 0x12, 0xfe, 0xff};
        auto wave = std::bit_cast<std::array<char, WAV.size()>>(WAV);
        ASSERT_TRUE(File::write_file(std::span<char const>(wave),
                                     File::relative_to(*directory, "sample.wav")));
        Assets::Settings settings{};
        settings.assetTimeToLive = 3600;
        settings.budget.rawBytes = settings.budget.jsonBytes = settings.budget.audioBytes =
            settings.budget.fontBytes = 0;
        auto assets = Assets::create_discovered(host.logger(), host.random(), host.log_map(),
                                                settings, {}, {*directory}, true);
        ASSERT_TRUE(assets) << assets.error().what();
        auto& cache = **assets;
        cache.cleanup();
        {
            auto raw = cache.bytes("/data.json");
            auto json = cache.json("/data.json");
            auto audio = cache.audio("/sample.wav");
            auto font = cache.font("/sample.woff2");
            ASSERT_TRUE(raw);
            ASSERT_TRUE(json);
            ASSERT_TRUE(audio);
            ASSERT_TRUE(font);
            auto clone = (*font)->clone();
            ASSERT_TRUE(clone);
            font->reset();
            cache.cleanup();
            auto held = cache.cache_usage();
            EXPECT_EQ(held.rawBytes, (*raw)->capacity());
            EXPECT_GT(held.jsonBytes, (*raw)->size());
            EXPECT_GE(held.audioBytes, 4u);
            EXPECT_GE(held.fontBytes, (*fontBytes)->size());
            EXPECT_EQ(cache.bytes("/data.json"), *raw);
            EXPECT_EQ(cache.audio("/sample.wav"), *audio);
            EXPECT_EQ(cache.json("/data.json:value.n"), Json(123));
            EXPECT_TRUE((*clone)->exists('A'));
        }
        cache.cleanup();
        auto released = cache.cache_usage();
        EXPECT_EQ(released.rawBytes, 0u);
        EXPECT_EQ(released.jsonBytes, 0u);
        EXPECT_EQ(released.audioBytes, 0u);
        EXPECT_EQ(released.fontBytes, 0u);
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_RETAINS_BLEND_AND_MASK(
    "AssetsTest", "ReferenceCacheRetainsBlendAndMask", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto assets = reference_cache_assets(fixture, *directory, reference_cache_settings());
        ASSERT_TRUE(assets) << assets.error().what();
        std::weak_ptr<Image const> ordinary, base, blendReference, maskReference, blend, mask;
        observe_image(**assets, "/ordinary.png", {1, 1}, {0, 0, 255, 255}, ordinary);
        observe_image(**assets, "/base.png", {2, 2}, {255, 255, 255, 255}, base);
        observe_image(**assets, "/red.png", {2, 2}, {255, 0, 0, 255}, blendReference);
        observe_image(**assets, "/mask.png", {2, 2}, {0, 0, 0, 128}, maskReference);
        observe_image(**assets, "/base.png?blendmult=/red.png", {2, 2}, {255, 0, 0, 255}, blend);
        observe_image(**assets, "/base.png?addmask=/mask.png", {2, 2}, {255, 255, 255, 128}, mask);
        expect_independent_image(blend, blendReference);
        expect_independent_image(blend, base);
        expect_independent_image(mask, maskReference);
        expect_independent_image(mask, base);

        (*assets)->cleanup();
        EXPECT_TRUE(ordinary.expired());
        EXPECT_TRUE(base.expired());
        EXPECT_TRUE(blend.expired());
        EXPECT_TRUE(mask.expired());
        EXPECT_FALSE(blendReference.expired());
        EXPECT_FALSE(maskReference.expired());
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_EXTENSION_CAN_BE_DISABLED(
    "AssetsTest", "ReferenceCacheExtensionCanBeDisabled", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        for (auto const& settings :
             std::array{reference_cache_settings(0), reference_cache_settings(4, -1),
                        reference_cache_settings(4, -2)}) {
            SCOPED_TRACE(::testing::Message()
                         << "budget=" << settings.referenceImagePixelBudget
                         << " reference TTL=" << settings.referenceImageTimeToLive);
            auto assets = reference_cache_assets(fixture, *directory, settings);
            ASSERT_TRUE(assets) << assets.error().what();
            std::weak_ptr<Image const> reference, result;
            observe_image(**assets, "/red.png", {2, 2}, {255, 0, 0, 255}, reference);
            observe_image(**assets, "/base.png?blendmult=/red.png", {2, 2}, {255, 0, 0, 255},
                          result);
            expect_independent_image(result, reference);
            (*assets)->cleanup();
            EXPECT_TRUE(result.expired());
            EXPECT_TRUE(reference.expired());
        }
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_SKIPS_OVERSIZED_CANDIDATES(
    "AssetsTest", "ReferenceCacheSkipsOversizedCandidates", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto assets = reference_cache_assets(fixture, *directory, reference_cache_settings(4));
        ASSERT_TRUE(assets) << assets.error().what();
        std::weak_ptr<Image const> small, large, smallResult, largeResult;
        observe_image(**assets, "/red.png", {2, 2}, {255, 0, 0, 255}, small);
        observe_image(**assets, "/large.png", {3, 2}, {0, 0, 255, 255}, large);
        observe_image(**assets, "/base.png?blendmult=/red.png", {2, 2}, {255, 0, 0, 255},
                      smallResult);
        // The newest candidate cannot fit, but must not prevent the older one fitting exactly.
        observe_image(**assets, "/base.png?blendmult=/large.png", {2, 2}, {0, 0, 255, 255},
                      largeResult);
        expect_independent_image(smallResult, small);
        expect_independent_image(largeResult, large);
        (*assets)->cleanup();
        EXPECT_FALSE(small.expired());
        EXPECT_TRUE(large.expired());
        EXPECT_TRUE(smallResult.expired());
        EXPECT_TRUE(largeResult.expired());
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_RECENT_REFERENCE_HIT_WINS_BUDGET(
    "AssetsTest", "ReferenceCacheRecentReferenceHitWinsBudget", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto assets = reference_cache_assets(fixture, *directory, reference_cache_settings(4));
        ASSERT_TRUE(assets) << assets.error().what();
        std::weak_ptr<Image const> red, green, first, second, recent;
        observe_image(**assets, "/red.png", {2, 2}, {255, 0, 0, 255}, red);
        observe_image(**assets, "/green.png", {2, 2}, {0, 255, 0, 255}, green);
        observe_image(**assets, "/base.png?blendmult=/red.png", {2, 2}, {255, 0, 0, 255}, first);
        observe_image(**assets, "/base.png?blendmult=/green.png", {2, 2}, {0, 255, 0, 255}, second);
        // A new generated path must resolve red again, hitting its cached reference wrapper.
        observe_image(**assets, "/base.png?flipx?blendmult=/red.png", {2, 2}, {255, 0, 0, 255},
                      recent);
        expect_independent_image(first, red);
        expect_independent_image(second, green);
        expect_independent_image(recent, red);
        expect_independent_image(recent, first);
        (*assets)->cleanup();
        EXPECT_FALSE(red.expired());
        EXPECT_TRUE(green.expired());
        EXPECT_TRUE(first.expired());
        EXPECT_TRUE(second.expired());
        EXPECT_TRUE(recent.expired());
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_CLEAR_DISREGARDS_EXTENDED_TTL(
    "AssetsTest", "ReferenceCacheClearDisregardsExtendedTtl", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        auto assets = reference_cache_assets(fixture, *directory, reference_cache_settings(4));
        ASSERT_TRUE(assets) << assets.error().what();
        std::weak_ptr<Image const> reference, result;
        observe_image(**assets, "/red.png", {2, 2}, {255, 0, 0, 255}, reference);
        observe_image(**assets, "/base.png?blendmult=/red.png", {2, 2}, {255, 0, 0, 255}, result);
        expect_independent_image(result, reference);
        (*assets)->cleanup();
        EXPECT_TRUE(result.expired());
        ASSERT_FALSE(reference.expired());
        (*assets)->clear_cache();
        EXPECT_TRUE(reference.expired());
    });

const GameTestRegistration ASSETS_REFERENCE_CACHE_EXTERNAL_HANDLES_PERSIST(
    "AssetsTest", "ReferenceCacheExternalHandlesPersist", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(write_reference_cache_assets(fixture, *directory));
        for (std::uint64_t budget : {0u, 4u}) {
            SCOPED_TRACE(::testing::Message() << "budget=" << budget);
            auto assets =
                reference_cache_assets(fixture, *directory, reference_cache_settings(budget));
            ASSERT_TRUE(assets) << assets.error().what();
            auto ordinary = (*assets)->image("/ordinary.png");
            auto reference = (*assets)->image("/large.png");
            ASSERT_TRUE(ordinary) << ordinary.error().what();
            ASSERT_TRUE(reference) << reference.error().what();
            std::weak_ptr<Image const> ordinaryLifetime = *ordinary;
            std::weak_ptr<Image const> referenceLifetime = *reference;
            std::weak_ptr<Image const> result;
            observe_image(**assets, "/base.png?blendmult=/large.png", {2, 2}, {0, 0, 255, 255},
                          result);
            expect_independent_image(result, referenceLifetime);
            (*assets)->cleanup();
            EXPECT_TRUE(result.expired());
            EXPECT_FALSE(ordinaryLifetime.expired());
            EXPECT_FALSE(referenceLifetime.expired());
            (*assets)->clear_cache();
            auto ordinaryAgain = (*assets)->image("/ordinary.png");
            auto referenceAgain = (*assets)->image("/large.png");
            ASSERT_TRUE(ordinaryAgain) << ordinaryAgain.error().what();
            ASSERT_TRUE(referenceAgain) << referenceAgain.error().what();
            EXPECT_EQ(ordinaryAgain->get(), ordinary->get());
            EXPECT_EQ(referenceAgain->get(), reference->get());
            EXPECT_EQ((*ordinary)->get32(0, 0), Vec4B(0, 0, 255, 255));
            EXPECT_EQ((*reference)->get32(2, 1), Vec4B(0, 0, 255, 255));
            ordinaryAgain->reset();
            referenceAgain->reset();
            ordinary->reset();
            reference->reset();
            (*assets)->cleanup();
            EXPECT_TRUE(ordinaryLifetime.expired());
            EXPECT_TRUE(referenceLifetime.expired());
        }
    });

const GameTestRegistration ASSETS_FONT_CLONES_RETAIN_CACHE(
    "AssetsTest", "FontClonesRetainCacheUntilLastFaceIsReleased", [](GameTest& fixture) {
        auto sourceAssets = fixture.root().assets();
        ASSERT_TRUE(sourceAssets);
        auto bytes = (*sourceAssets)->bytes("/font/unifont.woff2");
        ASSERT_TRUE(bytes) << bytes.error().what();
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(**bytes, File::relative_to(*directory, "sample.woff2")));
        auto assets = reference_cache_assets(fixture, *directory, reference_cache_settings(0));
        ASSERT_TRUE(assets) << assets.error().what();
        std::weak_ptr<Font const> lifetime;
        std::shared_ptr<Font> clone;
        {
            auto source = (*assets)->font("/sample.woff2");
            ASSERT_TRUE(source) << source.error().what();
            lifetime = *source;
            auto copied = (*source)->clone();
            ASSERT_TRUE(copied) << copied.error().what();
            clone = std::move(*copied);
        }
        (*assets)->cleanup();
        EXPECT_FALSE(lifetime.expired());
        {
            auto retained = (*assets)->font("/sample.woff2");
            ASSERT_TRUE(retained) << retained.error().what();
            EXPECT_EQ(retained->get(), lifetime.lock().get());
        }
        clone.reset();
        (*assets)->cleanup();
        EXPECT_TRUE(lifetime.expired());
    });

const GameTestRegistration FONT_CLONES_RETAIN_INDEPENDENT_FACES(
    "FontTest", "ClonesKeepGlyphsAndIndependentSizesAfterOwnersAreReleased", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto bytes = (*assets)->bytes("/font/twemoji.woff2");
        ASSERT_TRUE(bytes) << bytes.error().what();
        std::shared_ptr<Font> first, second;
        {
            auto library = FontLibrary::create();
            ASSERT_TRUE(library) << library.error().what();
            auto source = Font::load(*library, *bytes);
            ASSERT_TRUE(source) << source.error().what();
            auto a = (*source)->clone();
            auto b = (*source)->clone();
            ASSERT_TRUE(a) << a.error().what();
            ASSERT_TRUE(b) << b.error().what();
            first = std::move(*a);
            second = std::move(*b);
        }
        ASSERT_TRUE(first->set_pixel_size(24));
        auto before = first->render(U'\U0001F600');
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_TRUE(second->set_pixel_size(48));
        auto large = second->render(U'\U0001F600');
        ASSERT_TRUE(large) << large.error().what();
        EXPECT_NE(before->image.size(), large->image.size());
        second.reset();
        auto after = first->render(U'\U0001F600');
        ASSERT_TRUE(after) << after.error().what();
        ASSERT_EQ(before->image.size(), after->image.size());
        EXPECT_TRUE(std::ranges::equal(before->image.span(), after->image.span()));
        EXPECT_EQ(before->offset, after->offset);
        EXPECT_EQ(before->colored, after->colored);
        EXPECT_EQ(first->height(), 24u);
    });

const GameTestRegistration FONT_RENDER_SEEDS_ADVANCES(
    "FontTest", "RenderedAdvancesPreserveActiveSizeIncludingMissingGlyphs", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto source = (*assets)->font("/font/spacemono/spacemono.woff2");
        ASSERT_TRUE(source) << source.error().what();
        auto face = (*source)->clone();
        auto reference = (*source)->clone();
        ASSERT_TRUE(face);
        ASSERT_TRUE(reference);
        for (auto c : {U'A', U'\U0010ff41', U' '}) {
            EXPECT_EQ((*face)->exists(c), c != U'\U0010ff41');
            ASSERT_TRUE((*face)->set_pixel_size(23));
            auto glyph = (*face)->render(c);
            ASSERT_TRUE(glyph) << glyph.error().what();
            auto measured = (*reference)->width(c, 23);
            ASSERT_TRUE(measured);
            ASSERT_TRUE((*face)->set_pixel_size(37));
            auto cached = (*face)->width(c, 23);
            ASSERT_TRUE(cached);
            EXPECT_EQ(*cached, *measured);
            EXPECT_EQ((*face)->height(), 37u);
        }
        EXPECT_TRUE((*face)->exists(U'A'));
    });

const GameTestRegistration FONT_CLONE_THRESHOLD_AND_CACHED_SIZE(
    "FontTest", "ClonedThresholdIsIndependentAndCachedWidthsPreserveRenderSize",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto source = (*assets)->font("/font/spacemono/spacemono.woff2");
        ASSERT_TRUE(source) << source.error().what();
        auto face = (*source)->clone();
        ASSERT_TRUE(face) << face.error().what();

        // Size zero and size one name the same advance cache entry. A hit must
        // not disturb the active raster size, even when querying another size.
        auto small = (*face)->width(U'A', 0);
        ASSERT_TRUE(small) << small.error().what();
        EXPECT_EQ((*face)->height(), 1u);
        auto large = (*face)->width(U'A', 23);
        ASSERT_TRUE(large) << large.error().what();
        ASSERT_GT(*large, *small);
        auto cached = (*face)->width(U'A', 1);
        ASSERT_TRUE(cached) << cached.error().what();
        EXPECT_EQ(*cached, *small);
        EXPECT_EQ((*face)->height(), 23u);

        (*face)->set_alpha_threshold(128);
        auto clone = (*face)->clone();
        ASSERT_TRUE(clone) << clone.error().what();
        EXPECT_EQ((*clone)->height(), 23u);
        (*face)->set_alpha_threshold(0);
        EXPECT_EQ((*clone)->alpha_threshold(), 128);
        EXPECT_EQ((*face)->alpha_threshold(), 0);
        auto smooth = (*face)->render(U'A');
        auto binary = (*clone)->render(U'A');
        ASSERT_TRUE(smooth) << smooth.error().what();
        ASSERT_TRUE(binary) << binary.error().what();
        ASSERT_FALSE(smooth->colored);
        ASSERT_EQ(smooth->image.size(), binary->image.size());
        EXPECT_EQ(smooth->offset, binary->offset);
        bool foundAntialiasing = false;
        for (unsigned y = 0; y < smooth->image.height(); ++y) {
            for (unsigned x = 0; x < smooth->image.width(); ++x) {
                auto pixel = smooth->image.get32(x, y);
                foundAntialiasing |= pixel[3] != 0 && pixel[3] != 255;
                pixel[3] = pixel[3] >= 128 ? 255 : 0;
                EXPECT_EQ(binary->image.get32(x, y), pixel);
            }
        }
        EXPECT_TRUE(foundAntialiasing);
    });
