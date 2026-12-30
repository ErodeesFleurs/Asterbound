import std;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.image_metadata_database;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.text_box_widget;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.assets;
import star.asset_path;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.color;
import star.drawable;
import star.interface_cursor;
import star.canvas_widget;
import star.widget_lua_bindings;
import star.unicode;
import star.directives;
import star.image;
import star.image_processing;
import star.text;
import star.font;
import star.font_texture_group;
import star.string_view;
import star.anchor_types;
import star.text_painter;
import star.renderer;
import star.audio;
import star.buffer;
import star.widget_parsing;
#if defined(__linux__)
import star.application;
import star.application_controller;
import star.gui_reader;
import star.gui_types;
#endif
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

std::expected<std::shared_ptr<Font>, StarException> clone_test_font(Assets const& assets,
                                                                    String const& path) {
    auto source = assets.font(path);
    if (!source)
        return std::unexpected(std::move(source.error()));
    return (*source)->clone();
}

const GameTestRegistration REPLACE_NAMED_FONT(
    "FontTextureGroup", "NamedSelectionSurvivesReplacementAndRejectedCandidate",
    [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto hobo = clone_test_font(**assets, "/hobo.ttf");
        auto mono = clone_test_font(**assets, "/font/unifont.woff2");
        ASSERT_TRUE(hobo) << hobo.error().what();
        ASSERT_TRUE(mono) << mono.error().what();
        auto narrow = (*hobo)->width(U'i', 32);
        auto wide = (*mono)->width(U'i', 32);
        ASSERT_TRUE(narrow);
        ASSERT_TRUE(wide);
        ASSERT_NE(*narrow, *wide);

        FontTextureGroup group(fixture.root(), {});
        FontTextureGroup::FontSet first;
        ASSERT_TRUE(first.insert_or_assign("base", *hobo));
        ASSERT_TRUE(first.insert_or_assign("chosen", *hobo));
        ASSERT_TRUE(group.replace_fonts(std::move(first), "base", "", ""));
        ASSERT_TRUE(group.select_font("cHoSeN"));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);

        FontTextureGroup::FontSet second;
        ASSERT_TRUE(second.insert_or_assign("base", *hobo));
        ASSERT_TRUE(second.insert_or_assign("CHOSEN", *hobo));
        ASSERT_TRUE(second.insert_or_assign("chosen", *mono));
        ASSERT_TRUE(group.replace_fonts(std::move(second), "BASE", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
        ASSERT_TRUE(group.select_font("cHoSeN"));  // Must not skip a required rebinding.
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);

        FontTextureGroup::FontSet rejected;
        ASSERT_TRUE(rejected.insert_or_assign("chosen", *hobo));
        EXPECT_FALSE(group.replace_fonts(std::move(rejected), "no-default", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
        ASSERT_TRUE(group.select_font(""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);
        ASSERT_TRUE(group.select_font("chosen"));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);

        FontTextureGroup::FontSet removed;
        ASSERT_TRUE(removed.insert_or_assign("base", *hobo));
        ASSERT_TRUE(group.replace_fonts(std::move(removed), "base", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *narrow);
        FontTextureGroup::FontSet restored;
        ASSERT_TRUE(restored.insert_or_assign("base", *hobo));
        ASSERT_TRUE(restored.insert_or_assign("chosen", *mono));
        ASSERT_TRUE(group.replace_fonts(std::move(restored), "base", "", ""));
        EXPECT_EQ(group.glyph_width(U'i', 32).value_or(0), *wide);
    });

const GameTestRegistration REPLACE_FIXED_FONTS(
    "FontTextureGroup", "AbsentFixedRolesNeverUsePreviousFaces", [](GameTest& fixture) {
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto base = clone_test_font(**assets, "/hobo.ttf");
        ASSERT_TRUE(base) << base.error().what();
        ASSERT_FALSE((*base)->exists(U'中'));
        FontTextureGroup group(fixture.root(), {});
        std::weak_ptr<Font> fallbackLifetime, emojiLifetime;
        {
            auto fallback = clone_test_font(**assets, "/font/unifont.woff2");
            auto emoji = clone_test_font(**assets, "/font/twemoji.woff2");
            ASSERT_TRUE(fallback) << fallback.error().what();
            ASSERT_TRUE(emoji) << emoji.error().what();
            ASSERT_TRUE((*fallback)->exists(U'中'));
            ASSERT_TRUE((*emoji)->exists(U'☀'));
            fallbackLifetime = *fallback;
            emojiLifetime = *emoji;
            FontTextureGroup::FontSet first;
            ASSERT_TRUE(first.insert_or_assign("base", *base));
            ASSERT_TRUE(first.insert_or_assign("fallback", *fallback));
            ASSERT_TRUE(first.insert_or_assign("emoji", *emoji));
            ASSERT_TRUE(group.replace_fonts(std::move(first), "base", "fallback", "emoji"));
            auto fallbackWidth = (*fallback)->width(U'中', 32);
            auto emojiWidth = (*emoji)->width(U'☀', 32);
            ASSERT_TRUE(fallbackWidth);
            ASSERT_TRUE(emojiWidth);
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallbackWidth);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emojiWidth);
            FontTextureGroup::FontSet invalid;
            ASSERT_TRUE(invalid.insert_or_assign("base", *base));
            EXPECT_FALSE(group.replace_fonts(std::move(invalid), "base", "fallback",
                                             String(std::string_view("\xff", 1))));
            EXPECT_EQ(group.glyph_width(U'中', 32).value_or(0), *fallbackWidth);
            EXPECT_EQ(group.glyph_width(U'☀', 32).value_or(0), *emojiWidth);
        }
        ASSERT_FALSE(fallbackLifetime.expired());
        ASSERT_FALSE(emojiLifetime.expired());
        FontTextureGroup::FontSet second;
        ASSERT_TRUE(second.insert_or_assign("base", *base));
        ASSERT_TRUE(group.replace_fonts(std::move(second), "base", "fallback", "emoji"));
        EXPECT_TRUE(fallbackLifetime.expired());
        EXPECT_TRUE(emojiLifetime.expired());
        auto missing = (*base)->width(U'中', 32);
        ASSERT_TRUE(missing);
        EXPECT_EQ(group.glyph_width(U'中', 32).value_or(~0u), *missing);
        EXPECT_FALSE(group.glyph_width(U'☀', 32));  // Cold-start missing-emoji behavior.
    });

const GameTestRegistration TEXT_FONT_RELOAD_RETRY(
    "TextPainter", "RetriesFailedFontReloadAcrossPublications", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto patch = File::relative_to(overlay, "interface.config.patch");
        auto face = File::relative_to(overlay, "replacement.woff2");
        auto original = fixture.root().assets();
        ASSERT_TRUE(original);
        auto replacement = (*original)->bytes("/font/unifont.woff2");
        ASSERT_TRUE(replacement) << replacement.error().what();
        ASSERT_TRUE(File::write_file(**replacement, face));
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"hobo"}})"), patch));
        auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                 "font-reload.config");
        ASSERT_TRUE(owned) << owned.error().what();
        auto& root = **owned;
        auto painter = TextPainter::create(root, {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        (*painter)->set_font_size(32);
        auto before = (*painter)->glyph_width(U'i');
        auto after = (*painter)->string_width("^font=replacement;i");
        ASSERT_TRUE(before);
        ASSERT_TRUE(after);
        ASSERT_NE(*before, *after);

        auto old = root.content().capture();
        auto revision = (*painter)->font_revision();
        ASSERT_TRUE(revision);
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"missing"}})"), patch));
        {
            auto binding = old.bind();
            ASSERT_TRUE(root.hot_reload());
            EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *before);
            EXPECT_EQ((*painter)->font_revision().value_or(0), *revision);
        }
        EXPECT_FALSE((*painter)->glyph_width(U'i'));
        EXPECT_FALSE((*painter)->determine_text_size("i", {}));
        {
            auto binding = old.bind();
            EXPECT_EQ((*painter)->font_revision().value_or(0), *revision);
        }

        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":false}})"), patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->string_width("i"));
        ASSERT_TRUE(File::write_file(String(R"({"font":{"defaultFont":"replacement"}})"), patch));
        ASSERT_TRUE(File::write_file(String("invalid font"), face));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->determine_line_size("i", {}));
        ASSERT_TRUE(File::write_file(**replacement, face));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"font":{"defaultFont":"replacement","replacement":{"alphaThreshold":256}}})"),
            patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_FALSE((*painter)->glyph_width(U'i'));
        ASSERT_TRUE(File::write_file(
            String(
                R"({"font":{"defaultFont":"replacement","replacement":{"alphaThreshold":255}}})"),
            patch));
        ASSERT_TRUE(root.hot_reload());
        EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *after);
        {
            auto binding = old.bind();
            EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *before);
        }
        EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *after);
    });

const GameTestRegistration TEXT_VISIBLE_ALIGNMENT(
    "TextPainter", "VisibleLimitAlignsRichTextWithSavedAndSwitchedFonts", [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(32);
        ASSERT_TRUE(text.set_font("hobo"));
        ASSERT_TRUE(text.apply_commands("set"));
        auto narrow = text.glyph_width(U'i');
        ASSERT_TRUE(text.set_font("unifont"));
        auto wide = text.glyph_width(U'i');
        auto ideograph = text.glyph_width(U'界');
        ASSERT_TRUE(narrow);
        ASSERT_TRUE(wide);
        ASSERT_TRUE(ideograph);
        ASSERT_NE(*narrow, *wide);
        StringView rich("^red;i^reset;i\x1b"
                        "font=unifont,set;界^font=hobo,reset;iWWW");
        int width = *narrow + 2 * *wide + *ideograph;
        for (auto anchor : {HorizontalAnchor::HMidAnchor, HorizontalAnchor::RightAnchor}) {
            TextPositioning position({200, 40}, anchor, VerticalAnchor::BottomAnchor, {}, 4);
            auto line = text.determine_line_size(rich, position);
            ASSERT_TRUE(line) << line.error().what();
            int offset = anchor == HorizontalAnchor::RightAnchor ? width : width / 2;
            EXPECT_EQ(*line, RectF::with_size(Vec2F(200 - offset, 40), Vec2F(width, 32)));
            position.charLimit = 0;
            auto empty = text.determine_line_size(rich, position);
            ASSERT_TRUE(empty);
            EXPECT_EQ(*empty, RectF(position.pos, position.pos));
        }
    });

const GameTestRegistration TEXT_EXPLICIT_BREAKS(
    "TextPainter", "UnwrappedLayoutValidatesHiddenTextAndRespectsCommandBoundaries",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_line_spacing(1.0f);
        auto block = text.determine_text_size("A^ignored\ncommand;\v\nA\n", {});
        auto line = text.determine_line_size("A", {});
        ASSERT_TRUE(block) << block.error().what();
        ASSERT_TRUE(line);
        EXPECT_EQ(block->width(), line->width());
        EXPECT_EQ(block->height(), 3 * line->height());

        TextPositioning position;
        position.charLimit = 1;
        EXPECT_FALSE(text.determine_text_size("AB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\rB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\nB\xff", position));
        EXPECT_FALSE(text.determine_text_size("A\n^font=\xff;B", position));
        auto stopped = text.process_wrap_text("A\nB\xff", {}, [](StringView line, unsigned index) {
            EXPECT_EQ(line.utf8(), "A");
            EXPECT_EQ(index, 0u);
            return false;
        });
        ASSERT_TRUE(stopped) << stopped.error().what();
        EXPECT_FALSE(*stopped);
    });

const GameTestRegistration TEXT_OVERSIZED_GLYPHS(
    "TextPainter", "OversizedFirstGlyphKeepsCommandsWithoutAddingBlankLines",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(16);
        text.set_line_spacing(1);
        auto width = text.glyph_width(U'界');
        ASSERT_TRUE(width);
        ASSERT_GT(*width, 1);
        for (unsigned limit : {0u, static_cast<unsigned>(*width - 1)}) {
            auto lines = text.wrap_text_views("\n^red;界界", limit);
            ASSERT_TRUE(lines) << lines.error().what();
            ASSERT_EQ(lines->size(), 3u);
            EXPECT_TRUE((*lines)[0].empty());
            EXPECT_EQ((*lines)[1].utf8(), "^red;界");
            EXPECT_EQ((*lines)[2].utf8(), "界");
            TextPositioning pos({100, 80}, HorizontalAnchor::RightAnchor,
                                VerticalAnchor::VMidAnchor, limit);
            auto bounds = text.determine_text_size("^red;界界", pos);
            ASSERT_TRUE(bounds) << bounds.error().what();
            EXPECT_EQ(*bounds, RectF::with_size(Vec2F(100 - *width, 64), Vec2F(*width, 32)));
        }

        unsigned limit = 0;
        unsigned visits = 0;
        auto wrapped =
            text.process_wrap_text("界界界", std::ref(limit), [&](StringView line, unsigned index) {
                EXPECT_EQ(index, visits++);
                EXPECT_EQ(line.utf8(), index == 0 ? "界" : "界界");
                limit = 2 * *width;
                return true;
            });
        ASSERT_TRUE(wrapped);
        EXPECT_TRUE(*wrapped);
        EXPECT_EQ(visits, 2u);
    });

const GameTestRegistration
    TEXT_CRLF("TextPainter", "CarriageReturnsTakeNeitherWidthNorVisibleBudget",
              [](GameTest& fixture) {
                  auto painter = TextPainter::create(fixture.root(), {}, {});
                  ASSERT_TRUE(painter) << painter.error().what();
                  auto& text = **painter;
                  auto width = text.string_width("AB");
                  ASSERT_TRUE(width);
                  EXPECT_EQ(text.string_width("A\rB", 2).value_or(-1), *width);
                  TextPositioning pos({400, 300}, HorizontalAnchor::RightAnchor,
                                      VerticalAnchor::TopAnchor, *width);
                  auto expected = text.determine_text_size("AB\nAB", pos);
                  auto block = text.determine_text_size("A\rB\r\nAB", pos);
                  ASSERT_TRUE(expected);
                  ASSERT_TRUE(block) << block.error().what();
                  EXPECT_EQ(*block, *expected);
                  auto views = text.wrap_text_views("AB\r\n\r\n", *width);
                  auto owned = text.wrap_text("AB\r\n\r\n", *width);
                  ASSERT_TRUE(views);
                  ASSERT_TRUE(owned);
                  ASSERT_EQ(views->size(), 2u);
                  EXPECT_EQ((*views)[0].utf8(), "AB");
                  EXPECT_TRUE((*views)[1].empty());
                  ASSERT_EQ(owned->size(), 1u);
                  EXPECT_EQ((*owned)[0], "AB");

                  pos.charLimit = 2;
                  auto line = text.determine_line_size("AB", pos);
                  auto prefix = text.determine_text_size("A\rB\r\nAB", pos);
                  ASSERT_TRUE(line);
                  ASSERT_TRUE(prefix);
                  EXPECT_EQ(*prefix, *line);
              });

const GameTestRegistration TEXT_WRAPPED_WIDTHS(
    "TextPainter", "WrappedAlignmentExcludesSeparatorsAndUnrevealedSuffixes",
    [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto& text = **painter;
        text.set_font_size(32);
        text.set_line_spacing(0.5f);
        ASSERT_TRUE(text.set_font("hobo"));
        auto width = text.string_width("^font=unifont;iii");
        ASSERT_TRUE(width);
        for (auto anchor : {HorizontalAnchor::RightAnchor, HorizontalAnchor::HMidAnchor}) {
            TextPositioning pos({400, 300}, anchor, VerticalAnchor::BottomAnchor, *width);
            StringView rich("^font=unifont,set;iii ^font=hobo;i^reset;i");
            auto wrapped = text.determine_text_size(rich, pos);
            ASSERT_TRUE(wrapped) << wrapped.error().what();
            auto explicitBreak = pos;
            explicitBreak.wrapWidth.reset();
            auto expected = text.determine_text_size("^font=unifont,set;iii\n^font=hobo;i^reset;i",
                                                     explicitBreak);
            ASSERT_TRUE(expected);
            EXPECT_EQ(*wrapped, *expected);
            EXPECT_EQ(wrapped->height(), 48);
            pos.charLimit = 1;
            auto limited = text.determine_text_size(rich, pos);
            auto first = text.determine_line_size("^font=unifont;i", pos.translated({0, 16}));
            ASSERT_TRUE(limited);
            ASSERT_TRUE(first);
            EXPECT_EQ(*limited, *first);
        }
    });

const GameTestRegistration
    TEXT_LAYOUT_RANGE("TextPainter", "RejectsInvalidSpacingAndUnrepresentableHeight",
                      [](GameTest& fixture) {
                          auto painter = TextPainter::create(fixture.root(), {}, {});
                          ASSERT_TRUE(painter) << painter.error().what();
                          auto& text = **painter;
                          text.set_font_size(16);
                          for (float spacing : {-0.5f, std::numeric_limits<float>::quiet_NaN(),
                                                std::numeric_limits<float>::infinity(),
                                                std::numeric_limits<float>::max(), 1.0e9f}) {
                              text.set_line_spacing(spacing);
                              EXPECT_FALSE(text.determine_text_size("A\nB", {}));
                          }
                          text.set_line_spacing(0.0f);
                          auto overlap = text.determine_text_size("A\nB", {});
                          ASSERT_TRUE(overlap);
                          EXPECT_EQ(overlap->height(), 16);
                          text.set_font_size(std::numeric_limits<unsigned>::max());
                          EXPECT_FALSE(text.determine_text_size("A", {}));
                      });

const GameTestRegistration TRAILING_WRAP_SEPARATOR(
    "TextPainter", "TrailingWrapSeparatorDoesNotAddALine", [](GameTest& fixture) {
        auto painter = TextPainter::create(fixture.root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        auto width = (*painter)->string_width("Tip");
        ASSERT_TRUE(width);
        TextPositioning position;
        position.wrapWidth = *width;
        auto singleLine = (*painter)->determine_line_size("Tip", position);
        ASSERT_TRUE(singleLine);
        for (StringView text : {StringView("Tip "), StringView("Tip\t")}) {
            auto block = (*painter)->determine_text_size(text, position);
            ASSERT_TRUE(block) << block.error().what();
            EXPECT_EQ(*block, *singleLine);
        }
        auto lines = (*painter)->wrap_text_views("Tip\n\nTip ", position.wrapWidth);
        ASSERT_TRUE(lines);
        ASSERT_EQ(lines->size(), 3u);
        EXPECT_TRUE((*lines)[1].empty());
        EXPECT_EQ(lines->back().utf8(), "Tip");
    });

const GameTestRegistration
    MEASUREMENT_FONTS("TextPainter", "MeasurementCommandsDoNotMutateTheActiveOrSavedStyle",
                      [](GameTest& fixture) {
                          // No renderer or texture group: even layered directives may only measure.
                          auto painter = TextPainter::create(fixture.root(), {}, {});
                          ASSERT_TRUE(painter) << painter.error().what();
                          TextStyle style;
                          style.font = "hobo";
                          style.fontSize = 32;
                          style.backDirectives = String("?border=1;ff0000");
                          auto active = (*painter)->set_text_style(style);
                          ASSERT_TRUE(active);
                          ASSERT_TRUE((*painter)->apply_commands("set"));
                          auto primary = (*painter)->glyph_width(U'i');
                          ASSERT_TRUE(primary);
                          auto other = (*painter)->string_width("^font=unifont;i");
                          ASSERT_TRUE(other);
                          ASSERT_NE(*primary, *other);
                          StringView text("^font=unifont,set;i^font=hobo;i^reset;i");
                          auto line = (*painter)->determine_line_size(text, TextPositioning{});
                          ASSERT_TRUE(line) << line.error().what();
                          EXPECT_EQ(line->width(), 2 * *other + *primary);
                          auto block = (*painter)->determine_text_size(text, TextPositioning{});
                          ASSERT_TRUE(block) << block.error().what();
                          EXPECT_EQ(block->width(), line->width());
                          EXPECT_EQ(active->get().font, "hobo");
                          ASSERT_TRUE((*painter)->set_font("unifont"));
                          ASSERT_TRUE((*painter)->reload_fonts());
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->set_font("unifont"));
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *other);
                          ASSERT_TRUE((*painter)->apply_commands("reset"));
                          EXPECT_EQ(active->get().font, "hobo");
                          EXPECT_EQ((*painter)->glyph_width(U'i').value_or(-1), *primary);
                      });

const GameTestRegistration TEXT_DIRECTIVE_ALIASES(
    "TextDirectives", "ApplyingStylesDoesNotMutateSharedBorderSyntax", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        // Style installation and measurement use real asset-backed fonts without a
        // renderer. Pixel/cache policy is exercised separately in the native GUI gate.
        auto painter = TextPainter::create((*context)->root(), {}, {});
        ASSERT_TRUE(painter) << painter.error().what();
        TextStyle style;
        style.directives = String("?border=1;ff0000");
        style.backDirectives = String("?outline=2;00ff00");
        TextStyle alias = style;
        auto const& frontEntries = style.directives.entries();
        auto const& backEntries = style.backDirectives.entries();
        ASSERT_FALSE(frontEntries.empty());
        ASSERT_FALSE(backEntries.empty());
        auto const& front = style.directives.entry_operation(frontEntries.back());
        auto const& back = style.backDirectives.entry_operation(backEntries.back());
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(front));
        ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(back));
        EXPECT_FALSE(std::get<BorderImageOperation>(front).includeTransparent);
        EXPECT_FALSE(std::get<BorderImageOperation>(back).includeTransparent);
        Image before = Image::filled({2, 2}, {200, 100, 50, 128});
        ASSERT_TRUE(process_image_operation(front, before));

        auto applied = (*painter)->set_text_style(style);
        ASSERT_TRUE(applied) << applied.error().what();
        auto measured = (*painter)->determine_text_size("Aliased style", TextPositioning{});
        ASSERT_TRUE(measured) << measured.error().what();
        for (auto const& candidate :
             {std::cref(style), std::cref(alias), std::cref(applied->get())}) {
            for (auto const& directives : {std::cref(candidate.get().directives),
                                           std::cref(candidate.get().backDirectives)}) {
                for (auto const& entry : directives.get().entries()) {
                    auto const& operation = directives.get().entry_operation(entry);
                    if (std::holds_alternative<BorderImageOperation>(operation))
                        EXPECT_FALSE(std::get<BorderImageOperation>(operation).includeTransparent);
                }
            }
        }
        Image after = Image::filled({2, 2}, {200, 100, 50, 128});
        ASSERT_TRUE(
            process_image_operation(alias.directives.entry_operation(frontEntries.back()), after));
        EXPECT_EQ(before.size(), after.size());
        EXPECT_TRUE(std::ranges::equal(before.span(), after.span()));

        ASSERT_TRUE((*painter)->set_processing_directives("?border=3;0000ff"));
        ASSERT_TRUE((*painter)->set_processing_directives("?outline=4;ffffff", true));
        for (auto const& directives :
             {std::cref(applied->get().directives), std::cref(applied->get().backDirectives)}) {
            auto const& entry = directives.get().entries().back();
            auto const& operation = directives.get().entry_operation(entry);
            ASSERT_TRUE(std::holds_alternative<BorderImageOperation>(operation));
            EXPECT_FALSE(std::get<BorderImageOperation>(operation).includeTransparent);
        }
        EXPECT_TRUE(style.directives.equals(alias.directives));
        EXPECT_FALSE(std::get<BorderImageOperation>(front).includeTransparent);
        EXPECT_FALSE(std::get<BorderImageOperation>(back).includeTransparent);
    });

const GameTestRegistration PANE_POSITION_QUERY_FAILURE(
    "PaneAnchor", "LuaPositionQueriesFailBeforeChangingAnyAnchorPosition", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto pane = Pane::create(**context);
        ASSERT_TRUE(pane) << pane.error().what();
        auto callbacks = (*pane)->make_pane_callbacks();
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine) << engine.error().what();
        auto lua = (*engine)->create_context();
        ASSERT_TRUE(lua) << lua.error().what();
        ASSERT_TRUE(lua->set_callbacks("pane", *callbacks));
        for (auto anchor : {PaneAnchor::None, PaneAnchor::BottomLeft, PaneAnchor::BottomRight,
                            PaneAnchor::TopLeft, PaneAnchor::TopRight, PaneAnchor::CenterBottom,
                            PaneAnchor::CenterTop, PaneAnchor::CenterLeft, PaneAnchor::CenterRight,
                            PaneAnchor::Center}) {
            SCOPED_TRACE(std::to_underlying(anchor));
            (*pane)->set_anchor(anchor);
            (*pane)->set_size({102, 204});
            (*pane)->set_anchor_offset({-23, -17});
            (*pane)->set_position({-7, 11});
            // Even the zero-base Lua anchors require a live window query.
            EXPECT_FALSE(lua->eval<Json>("return pane.getScreenPosition()"));
            EXPECT_FALSE(lua->eval<Json>("pane.setScreenPosition({-111, -53})"));
            EXPECT_EQ((*pane)->relative_position(), (Vec2I{-7, 11}));
            EXPECT_EQ((*pane)->anchor_offset(), (Vec2I{-23, -17}));
            EXPECT_EQ((*pane)->anchor(), anchor);
        }
    });

const GameTestRegistration GUI_HEADLESS_SERVICES(
    "GuiContext", "HeadlessInputAndUnavailableServices", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto& gui = **context;
        EXPECT_FLOAT_EQ(gui.get_display_scale(), 1.0f);
        EXPECT_EQ(gui.mouse_position(MouseMoveEvent{{}, {7.5f, -2.5f}}), (Vec2I{7, -2}));
        EXPECT_TRUE(gui.get_clipboard().empty());
        EXPECT_FALSE(gui.set_clipboard("test"));
        EXPECT_FALSE(gui.set_clipboard_image(Image::filled({1, 1}, Vec4B::filled(255)), {}));
        EXPECT_FALSE(gui.set_clipboard_file("/test.png"));

        auto cursor = InterfaceCursor::create(gui);
        ASSERT_TRUE(cursor) << cursor.error().what();
        auto drawable = (*cursor)->drawable();
        ASSERT_TRUE(drawable) << drawable.error().what();
        EXPECT_FALSE(gui.try_set_cursor(*drawable, (*cursor)->offset(), 1).value_or(true));

        String const sound = "/sfx/interface/voice_on.ogg";
        auto assets = fixture.root().assets();
        ASSERT_TRUE(assets);
        auto audio = (*assets)->audio(sound);
        ASSERT_TRUE(audio) << audio.error().what();
        auto instance = AudioInstance::create(**audio);
        ASSERT_TRUE(instance) << instance.error().what();
        EXPECT_FALSE(gui.play_audio(*instance));
        EXPECT_FALSE(gui.play_audio(sound));
        EXPECT_TRUE(gui.play_optional_audio(sound));
    });

#if defined(__linux__)
void exercise_gui_cursor_reload(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    auto writeCursor = [&](Vec2U size) {
        Buffer png;
        return Image::filled(size, Vec4B::filled(255)).write_png(fixture.root().logger(), png) &&
               File::write_file(png.data(), File::relative_to(overlay, "gui-cursor.png"));
    };
    ASSERT_TRUE(writeCursor({8, 8}));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "gui-cursor.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration && (*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(root, {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    Drawable cursor;
    cursor.part.emplace<Drawable::ImagePart>().image = "/gui-cursor.png";
    auto hardware = [&](Vec2I hotspot, float scale, bool expected) {
        auto result = gui.try_set_cursor(cursor, hotspot, scale);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(*result, expected);
    };
    hardware({4, 2}, 1, true);
    cursor.image_part().image = "/gui-cursor.png?flipx";
    hardware({4, 2}, 1, true);
    hardware({8, 2}, 1, false);
    hardware({4, 2}, 0, false);
    hardware({4, 2}, 1, true);
    application.app_controller()->set_cursor_hardware(false);
    hardware({4, 2}, 1, false);
    application.app_controller()->set_cursor_hardware(true);
    hardware({4, 2}, 1, true);

    // The same ID, scale and hotspot no longer fit the reloaded image.
    ASSERT_TRUE(writeCursor({3, 8}));
    ASSERT_TRUE(root.hot_reload());
    hardware({4, 2}, 1, false);
    hardware({2, 2}, 1, true);
}

const GameTestRegistration GUI_CURSOR_RELOAD(
    "GuiContext", "CursorRechecksPlatformStateAndReloadedImage",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_gui_cursor_reload); });
#endif

const GameTestRegistration GUI_READER_COMMON(
    "GuiReader", "RectOverridesInvalidGeometryAndExplicitNullIsNotMissing", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        GuiReader reader(**context);
        auto spec = Json::parse(R"({
            "type":"widget", "rect":[-3,5,8,12], "size":null, "position":"invalid",
            "children":{"inside":{"type":"widget","position":[4,1],"visible":false}}
        })");
        ASSERT_TRUE(spec);
        auto outer = reader.make_single("outer", *spec);
        ASSERT_TRUE(outer) << outer.error().what();
        EXPECT_EQ((*outer)->relative_position(), Vec2I(-3, 5));
        EXPECT_EQ((*outer)->size(), Vec2I(11, 7));
        auto inside = (*outer)->require_child("inside");
        ASSERT_TRUE(inside);
        EXPECT_EQ((*inside)->relative_position(), Vec2I(4, 1));
        EXPECT_FALSE((*inside)->visibility());

        for (auto key : {"rect", "size", "position", "visible"}) {
            SCOPED_TRACE(key);
            auto invalid =
                reader.make_single("outer", JsonObject{{"type", "widget"},
                                                       {String(std::string_view(key)), Json{}}});
            ASSERT_FALSE(invalid);
            EXPECT_TRUE(invalid.error().is<JsonException>()) << invalid.error().what();
        }
    });

const GameTestRegistration GUI_MOUSE_POSITION(
    "GuiContext", "OnlyFourMouseEventsConvertFractionalPixels", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        for (InputEvent const& event :
             {InputEvent{MouseMoveEvent{{999, -999}, {-12.9f, 8.9f}}},
              InputEvent{MouseButtonDownEvent{MouseButton::Left, {-12.9f, 8.9f}}},
              InputEvent{MouseButtonUpEvent{MouseButton::Right, {-12.9f, 8.9f}}},
              InputEvent{MouseWheelEvent{MouseWheel::Down, {-12.9f, 8.9f}}}}) {
            EXPECT_EQ((*context)->mouse_position(event, 1.25f), (Vec2I{-10, 7}));
        }
        for (InputEvent const& event :
             {InputEvent{KeyDownEvent{Key::A, KeyMod::NoMod}}, InputEvent{KeyUpEvent{Key::A}},
              InputEvent{TextInputEvent{"中"}},
              InputEvent{ControllerAxisEvent{0, ControllerAxis::LeftX, 0.5f}},
              InputEvent{ControllerButtonDownEvent{0, ControllerButton::A}},
              InputEvent{ControllerButtonUpEvent{0, ControllerButton::A}}}) {
            EXPECT_FALSE((*context)->mouse_position(event, 1.25f));
        }
    });

#if defined(__linux__)
void exercise_editor_metrics(GameTest& fixture, Application const& application) {
    auto configuration = fixture.root().configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto context = GuiContext::create(fixture.root(), {}, application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    auto& gui = **context;
    ASSERT_TRUE(gui.render_init(application.renderer()));
    gui.set_interface_scale(1.5f);
    TextStyle style;
    for (auto [ratio, pixels] : {std::pair{1.5f, 12u}, std::pair{1.2f, 9u}}) {
        style.fontSize = 8;
        auto scaled = gui.set_text_style(style, ratio);
        ASSERT_TRUE(scaled);
        EXPECT_EQ(scaled->get().fontSize, pixels);
    }
    style.fontSize = 0;
    style.shadow = Vec4B(0, 0, 0, 255);
    style.backDirectives = "?border=1;000000";
    for (float ratio : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN()}) {
        EXPECT_FALSE(gui.set_font_size(0, ratio));
        EXPECT_FALSE(gui.set_text_style(style, ratio));
    }
    ASSERT_TRUE(gui.set_font_size(0, 0.01f));
    auto zero = gui.set_text_style(style);
    ASSERT_TRUE(zero);
    EXPECT_EQ(zero->get().fontSize, 0u);
    auto& renderer = *application.renderer();
    ASSERT_TRUE(renderer.flush());
    for (auto const& caption : {String("WWW"), String("^red;WWW\n^reset;WWW")}) {
        auto measured = gui.determine_text_size(caption, TextPositioning(Vec2F{}));
        auto rendered = gui.render_text(caption, TextPositioning(Vec2F{}));
        ASSERT_TRUE(measured && rendered);
        EXPECT_EQ(*measured, *rendered);
        EXPECT_EQ(rendered->height(), 0);
        EXPECT_TRUE(renderer.immediate_primitives().empty());
    }
    auto width = gui.string_width("WWWW");
    ASSERT_TRUE(width);
    ASSERT_TRUE(gui.set_font_size(1, 1.f));
    EXPECT_EQ(gui.string_width("WWWW").value_or(-1), *width);
    style = TextStyle{};
    style.fontSize = 16;
    style.font = "hobo";
    ASSERT_TRUE(gui.set_text_style(style));
    auto initial = gui.string_width("iii");
    ASSERT_TRUE(initial);
    TextStyle other = style;
    other.font = "unifont";
    for (float ratio :
         {0.f, -1.f, 0.01f, std::numeric_limits<float>::infinity(),
          std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::max()}) {
        EXPECT_FALSE(gui.set_font_size(16, ratio));
        EXPECT_FALSE(gui.set_text_style(other, ratio));
        EXPECT_EQ(gui.string_width("iii").value_or(-1), *initial);
    }
    String const prefix = "界^font=unifont;";
    auto start = prefix.length();
    ASSERT_TRUE(start);
    auto before = gui.string_width(prefix);
    auto full = gui.string_width("界^font=unifont;iii");
    ASSERT_TRUE(before);
    ASSERT_TRUE(full);
    auto created = text_editor(gui, "界^font=unifont;iii");
    ASSERT_TRUE(created);
    auto& editor = **created;
    ASSERT_TRUE(editor.set_text_style(style));
    editor.set_text_align(HorizontalAnchor::HMidAnchor);
    ASSERT_TRUE(editor.set_selection(*start + 3, *start));
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-999), *before - *full / 2);
    RectI region(Vec2I{}, Vec2I(640, 480));
    // Warm glyphs before inspecting the selection: texture creation can flush quads.
    ASSERT_TRUE(editor.render(region));
    ASSERT_TRUE(editor.set_selection(*start, *start + 3));
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-999), *full - *full / 2);
    ASSERT_TRUE(editor.render(region));
    auto const& draws = application.renderer()->immediate_primitives();
    auto selected = std::ranges::find_if(draws, [](auto const& primitive) {
        return std::holds_alternative<RenderQuad>(primitive) &&
               std::get<RenderQuad>(primitive).a.color == Vec4B(70, 100, 180, 160);
    });
    ASSERT_NE(selected, draws.end());
    auto const& quad = std::get<RenderQuad>(*selected);
    EXPECT_FLOAT_EQ(quad.c.screenCoordinate[0] - quad.a.screenCoordinate[0],
                    std::floor((*full - *before) / 1.5f) * 1.5f);

    auto multiline = text_editor(gui, "界\né\v");
    ASSERT_TRUE(multiline);
    auto state = (*multiline)->editor_state();
    ASSERT_TRUE(state);
    EXPECT_EQ(state->get<String>("displayText").value_or(String()), "界↵é↵");
    (*multiline)->set_hidden(true);
    ASSERT_TRUE((*multiline)->set_cursor_position(3));
    ASSERT_TRUE((*multiline)->set_text_style(style));
    auto masked = (*multiline)->editor_state();
    ASSERT_TRUE(masked);
    EXPECT_EQ(masked->get<String>("displayText").value_or(String()), "****");
    ASSERT_TRUE(gui.set_text_style(style));
    auto stars = gui.string_width("***");
    ASSERT_TRUE(stars);
    EXPECT_FLOAT_EQ(masked->get<float>("cursorOffset").value_or(-1), *stars / 1.5f);

    ASSERT_TRUE(editor.focus());
    editor.set_max_width(4);
    editor.set_text_align(HorizontalAnchor::LeftAnchor);
    auto area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 6);
    editor.set_text_align(HorizontalAnchor::RightAnchor);
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 15);
    ASSERT_TRUE(editor.set_cursor_position(0));
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, 9);
    editor.set_text_align(HorizontalAnchor::HMidAnchor);
    editor.set_overfill_mode(false);
    auto offset = editor.get_cursor_draw_offset();
    ASSERT_TRUE(offset);
    area = editor.keyboard_capture_area();
    ASSERT_TRUE(area && *area);
    EXPECT_EQ((*area)->second, std::round(7.5 + *offset));
    EXPECT_EQ((*area)->first, editor.screen_bound_rect());
    auto const previousPosition = editor.relative_position();
    editor.set_position({std::numeric_limits<int>::min() / 2 - 1, 0});
    gui.set_interface_scale(2.f);
    EXPECT_FALSE(editor.keyboard_capture_area());
    editor.set_position(previousPosition);
    gui.set_interface_scale(1.f);
    ASSERT_TRUE(editor.set_cursor_position(999));
    editor.set_text_align(HorizontalAnchor::LeftAnchor);
    ASSERT_TRUE(gui.set_text_style(style));
    auto resized = gui.string_width(editor.get_text());
    ASSERT_TRUE(resized);
    EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-1), *resized);
    auto invalid = style;
    for (auto size : {0u, static_cast<unsigned>(std::numeric_limits<int>::max() - 1)}) {
        invalid.fontSize = size;
        EXPECT_FALSE(editor.set_text_style(invalid));
        EXPECT_EQ(editor.get_cursor_draw_offset().value_or(-1), *resized);
    }
    editor.set_font_size(8);
    EXPECT_EQ(editor.size().y(), 10);
    EXPECT_LT(editor.get_cursor_draw_offset().value_or(*resized), *resized);
    editor.set_size({100, 31});
    editor.set_font_size(12);
    EXPECT_EQ(editor.size(), Vec2I(100, 31));
}

const GameTestRegistration TEXT_EDITOR_METRICS(
    "TextEditor", "ScaledRichSelectionMaskAndInvalidFontRatios",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_editor_metrics); });
#endif

const GameTestRegistration
    TEXT_EDITOR_UNICODE("TextEditor", "CommittedUnicodeReplacesSelectionWithoutDrawing",
                        [](GameTest& fixture) {
                            auto context = text_editor_context(fixture);
                            ASSERT_TRUE(context) << context.error().what();
                            auto created = text_editor(**context, "A中🙂Z");
                            ASSERT_TRUE(created) << created.error().what();
                            auto& editor = **created;
                            editor.set_editor_rendering(false);
                            ASSERT_TRUE(editor.focus());
                            auto capture = editor.keyboard_capture_mode();
                            ASSERT_TRUE(capture) << capture.error().what();
                            EXPECT_EQ(*capture, KeyboardCaptureMode::TextInput);
                            EXPECT_EQ(editor.get_cursor_position(), 4);

                            // Reversed endpoints are codepoint positions, not UTF-8 byte offsets.
                            ASSERT_TRUE(editor.set_selection(3, 1));
                            send_editor_event(editor, TextInputEvent{"é界"});
                            EXPECT_EQ(editor.get_text(), String("Aé界Z"));
                            EXPECT_EQ(editor.get_cursor_position(), 3);
                            // A second commit inserts rather than replacing the former selection.
                            send_editor_event(editor, TextInputEvent{"🙂"});
                            EXPECT_EQ(editor.get_text(), String("Aé界🙂Z"));
                            EXPECT_EQ(editor.get_cursor_position(), 4);
                        });

const GameTestRegistration TEXT_EDITOR_WORD_NAVIGATION(
    "TextEditor", "ControlArrowsCrossBomWhitespaceByCodepoint", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "中a\ufeff🙂b");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        for (int expected : {3, 5, 5}) {
            send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
        // Backward navigation stops at the preceding word's end, before the separator.
        for (int expected : {2, 0, 0}) {
            send_editor_event(editor, KeyDownEvent{Key::Left, KeyMod::LCtrl});
            EXPECT_EQ(editor.get_cursor_position(), expected);
        }
    });

const GameTestRegistration TEXT_EDITOR_SELECTION_DELETE(
    "TextEditor", "RealShiftNavigationAndBothDeletionKeys", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "A中🙂Z");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        send_editor_event(editor, KeyDownEvent{Key::Right, KeyMod::LShift});
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"界"});
        EXPECT_EQ(editor.get_text(), String("A界Z"));

        auto reset = editor.set_text("A中🙂Z");
        ASSERT_TRUE(reset) << reset.error().what();
        ASSERT_TRUE(*reset);
        ASSERT_TRUE(editor.set_selection(3, 1));
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AZ"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"🙂"});
        EXPECT_EQ(editor.get_text(), String("A🙂Z"));
    });

const GameTestRegistration TEXT_EDITOR_REJECTED_EDIT(
    "TextEditor", "RejectedInputAndDeletionRetainSelection", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "A中🙂Z");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        ASSERT_TRUE(editor.focus());
        editor.set_regex("[A-Z中🙂]*");
        ASSERT_TRUE(editor.set_selection(3, 1));
        send_editor_event(editor, TextInputEvent{"1"});
        EXPECT_EQ(editor.get_text(), String("A中🙂Z"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        // This succeeds only if the rejected commit retained both selection endpoints.
        send_editor_event(editor, TextInputEvent{"Q"});
        EXPECT_EQ(editor.get_text(), String("AQZ"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        editor.set_regex("[A-Z中🙂]{3}");
        ASSERT_TRUE(editor.set_selection(1, 2));
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("AQZ"));
        EXPECT_EQ(editor.get_cursor_position(), 2);
        // A rejected deletion must not turn this replacement into an insertion.
        send_editor_event(editor, TextInputEvent{"中"});
        EXPECT_EQ(editor.get_text(), String("A中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        // A rejected whole-field removal must not create a phantom selection.
        // The renderer-free fixture has no platform clipboard controller.
        editor.set_regex("[A-Z中🙂]{3,4}");
        ASSERT_TRUE(editor.set_cursor_position(1));
        auto rejected = editor.set_text("");
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_FALSE(*rejected);
        EXPECT_EQ(editor.get_text(), String("A中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, TextInputEvent{"Q"});
        EXPECT_EQ(editor.get_text(), String("AQ中Z"));
        EXPECT_EQ(editor.get_cursor_position(), 2);

        editor.set_regex("(?:abc)?");
        ASSERT_TRUE(editor.set_text("abc").value_or(false));
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::LCtrl});
        EXPECT_EQ(editor.get_text(), "abc");
        editor.set_regex("[a-z]*");
        ASSERT_TRUE(editor.set_selection(3, 0));
        send_editor_event(editor, TextInputEvent{"abc"});
        EXPECT_EQ(editor.get_cursor_position(), 3);
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::LCtrl});
        EXPECT_TRUE(editor.get_text().empty());
        editor.set_regex("[");
        EXPECT_FALSE(editor.set_text("abc").has_value());
        editor.set_regex("[\\s\\S]*");
        ASSERT_TRUE(editor.set_text("abc").value_or(false));
        ASSERT_TRUE(editor.set_cursor_position(0));
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::LCtrl});
        EXPECT_TRUE(editor.get_text().empty());
    });

const GameTestRegistration TEXT_EDITOR_LEGACY(
    "TextEditor", "UnselectedEditingFocusAndSubmitRemainUnchanged", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context) << context.error().what();
        auto created = text_editor(**context, "ab");
        ASSERT_TRUE(created) << created.error().what();
        auto& editor = **created;
        auto unfocused = editor.send_event(TextInputEvent{"ignored"});
        ASSERT_TRUE(unfocused) << unfocused.error().what();
        EXPECT_FALSE(*unfocused);
        EXPECT_EQ(editor.get_text(), String("ab"));
        ASSERT_TRUE(editor.focus());

        send_editor_event(editor, TextInputEvent{"中"});
        send_editor_event(editor, KeyDownEvent{Key::Left, KeyMod::NoMod});
        send_editor_event(editor, KeyDownEvent{Key::Backspace, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a中"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, KeyDownEvent{Key::Delete, KeyMod::NoMod});
        EXPECT_EQ(editor.get_text(), String("a"));
        EXPECT_EQ(editor.get_cursor_position(), 1);
        send_editor_event(editor, KeyDownEvent{Key::Home, KeyMod::NoMod});
        send_editor_event(editor, TextInputEvent{"b"});
        EXPECT_EQ(editor.get_text(), String("ba"));
        send_editor_event(editor, KeyDownEvent{Key::End, KeyMod::NoMod});
        EXPECT_EQ(editor.get_cursor_position(), 2);

        int submitted = 0;
        editor.set_on_enter_key_callback([&](Widget&) -> std::expected<void, StarException> {
            ++submitted;
            return {};
        });
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::NoMod});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba"));
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::LShift});
        EXPECT_EQ(submitted, 1);
        EXPECT_EQ(editor.get_text(), String("ba\n"));
        EXPECT_EQ(editor.get_cursor_position(), 3);

        editor.set_on_enter_key_callback([&](Widget&) -> std::expected<void, StarException> {
            editor.set_on_enter_key_callback({});
            return editor.set_cursor_position(0);
        });
        send_editor_event(editor, KeyDownEvent{Key::Return, KeyMod::NoMod});
        EXPECT_EQ(editor.get_cursor_position(), 0);
        EXPECT_EQ(editor.send_event(KeyDownEvent{Key::Return, KeyMod::NoMod}), false);

        TextBoxWidget::Batch batch;
        auto make = [&] { return TextBoxWidget::create(**context, "", "", {}, std::ref(batch)); };
        auto first = make();
        ASSERT_TRUE(first);
        auto size = (*first)->size();
        (*first)->set_max_width(3);
        (*first)->set_font_size(21);
        auto second = make();
        ASSERT_TRUE(second);
        EXPECT_EQ((*second)->size(), size);
    });

}  // namespace
