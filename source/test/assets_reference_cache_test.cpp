import std;
import star.algorithm;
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
import star.line;
import star.list;
import star.logging;
import star.matrix3;
import star.poly;
import star.rect;
import star.root;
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

std::expected<std::unique_ptr<Root>, StarException>
metadata_root(GameTest& fixture, String const& directory) {
    if (auto written = write_reference_cache_assets(fixture, directory); !written)
        return std::unexpected(std::move(written.error()));
    auto settings = fixture.root_settings();
    settings.assetDirectories.clear();
    settings.assetSources = {directory};
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logFile = {};
    settings.includeUGC = false;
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

const GameTestRegistration METADATA_DIRECTIVE_ALPHA(
    "ImageMetadataTest", "DirectiveAlphaMatchesLoadedPixels", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
            ImageMetadataDatabase metadata(**root);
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

        ImageMetadataDatabase metadata(**root);
        ASSERT_EQ(metadata.non_empty_region(split), RectU::null());
        ASSERT_EQ(metadata.image_spaces(split, {}, 1.0f / 64, false), List<Vec2I>{});
        AssetPath invalid = split;
        invalid.directives.append(Directives("?badoperation?setcolor=abcdef"));
        ASSERT_FALSE((*assets)->image(invalid));
        EXPECT_FALSE(metadata.non_empty_region(invalid));
        EXPECT_FALSE(metadata.image_spaces(invalid, {}, 1.0f / 64, false));

        // Fresh color suffixes can still borrow the primed geometry after the
        // source becomes unavailable; flattening the prefix groups loses this key.
        ASSERT_TRUE(File::write_file(String("not PNG"), File::relative_to(*directory, "base.png")));
        (*assets)->clear_cache();
        EXPECT_EQ(metadata.non_empty_region(partial), RectU::null());
        EXPECT_EQ(metadata.image_spaces(trailing, {}, 1.0f / 64, false), List<Vec2I>{});

        // Neither the normalized key nor its color aliases survive a content change.
        (*assets)->hot_reload();
        EXPECT_FALSE(metadata.non_empty_region(partial));
        EXPECT_FALSE(metadata.image_spaces(trailing, {}, 1.0f / 64, false));
        EXPECT_FALSE(metadata.non_empty_region(split));
        EXPECT_FALSE(metadata.image_spaces(split, {}, 1.0f / 64, false));
    });

const GameTestRegistration DRAWABLE_LOCAL_BOUNDS(
    "DrawableTest", "LocalBoundsAndCenteredHighlight", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = metadata_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        ImageMetadataDatabase metadata(**root);

        Drawable sprite;
        sprite.position = {16, -8};
        sprite.part = Drawable::ImagePart{"/large.png?border=1;ffffff00",
                                          Mat3F(-2, 0, 8, 0, 3, -7, 0, 0, 1)};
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

const GameTestRegistration ASSETS_REFERENCE_CACHE_RETAINS_BLEND_AND_MASK(
    "AssetsTest", "ReferenceCacheRetainsBlendAndMask", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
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
