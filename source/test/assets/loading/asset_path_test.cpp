import std;
import star.asset_path;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.directives;
import star.format;
import star.hash;
import star.string;
import star.text_formatter;

#include "gtest/gtest.h"

using namespace Star;
using namespace std::literals;

namespace {
struct FilenameCase {
    std::string_view path;
    std::string_view directory;
    std::string_view filename;
    std::string_view extension;
};

struct SplitCase {
    std::string_view path;
    std::string_view basePath;
    std::optional<std::string_view> subPath;
    std::string_view canonical;
};
}  // namespace

TEST(AssetPathTest, FilenameRangesExcludeSubPathsAndDirectiveSlashes) {
    FilenameCase const cases[] = {
        {"/a/b.png:x", "/a/", "b.png", "png"},
        {"/a/b.png:x:y?replace=/other/file.jpg", "/a/", "b.png", "png"},
        {"/a/b.png?replace=/other/file.jpg", "/a/", "b.png", "png"},
        {"b.png:x?flipx", "", "b.png", "png"},
        {"/a.ext/noext:x?flipx", "/a.ext/", "noext", ""},
        {"/a/.hidden", "/a/", ".hidden", "hidden"},
        {"/a/archive.tar.gz:x", "/a/", "archive.tar.gz", "gz"},
        {"/a/file.:x", "/a/", "file.", ""},
        {"/a\\b.png:x", "/", "a\\b.png", "png"},
        {"/é/\0名.p\0ng:x?flipx"sv, "/é/", "\0名.p\0ng"sv, "p\0ng"sv},
        {"", "", "", ""},
        {"/", "/", "", ""},
        {"/a/", "/a/", "", ""},
        {"/a.ext/:x?replace=/b.png", "/a.ext/", "", ""},
        {":x?flipx", "", "", ""},
        {"?replace=/a/b.png", "", "", ""},
    };
    for (auto const& testCase : cases) {
        SCOPED_TRACE(std::string(testCase.path));
        String const path(testCase.path);
        EXPECT_EQ(AssetPath::directory(path).utf8(), testCase.directory);
        EXPECT_EQ(AssetPath::filename(path).utf8(), testCase.filename);
        EXPECT_EQ(AssetPath::extension(path).utf8(), testCase.extension);
    }
}

TEST(AssetPathTest, SplitNormalizesEmptySubPathsAndDirectiveSeparators) {
    SplitCase const cases[] = {
        {"", "", {}, ""},
        {"/a:", "/a", {}, "/a"},
        {"/a:?", "/a", {}, "/a"},
        {"/a:??flipx???flipy??", "/a", {}, "/a?flipx?flipy"},
        {"/a:x", "/a", "x", "/a:x"},
        {"/a::", "/a", ":", "/a::"},
        {"/a:x:y:z??flipx???flipy??", "/a", "x:y:z", "/a:x:y:z?flipx?flipy"},
        {"/a???", "/a", {}, "/a"},
        {"/a?unknown:x:y??flipx", "/a", {}, "/a?unknown:x:y?flipx"},
    };
    for (auto const& testCase : cases) {
        SCOPED_TRACE(std::string(testCase.path));
        auto const path = AssetPath::split(String(testCase.path));
        EXPECT_EQ(path.basePath.utf8(), testCase.basePath);
        ASSERT_EQ(path.subPath.has_value(), testCase.subPath.has_value());
        if (testCase.subPath)
            EXPECT_EQ(path.subPath->utf8(), *testCase.subPath);
        EXPECT_EQ(AssetPath::join(path).utf8(), testCase.canonical);
        EXPECT_EQ(AssetPath::join(AssetPath(testCase.path)).utf8(), testCase.canonical);
    }
}

TEST(AssetPathTest, ViewConstructionOwnsOnlyTheSuppliedByteExtent) {
    auto const locator = "/é/a\0b.png:x\0y?flipx"sv;
    std::string const prefix = "ignored:";
    std::string owner = prefix + std::string(locator) + "?flipy/ignored";
    auto const view = std::string_view(owner).substr(prefix.size(), locator.size());
    AssetPath const path(view);
    auto const split = AssetPath::split(String(view));
    owner.assign(owner.size(), '#');
    EXPECT_EQ(path, split);
    EXPECT_EQ(path.basePath.utf8(), "/é/a\0b.png"sv);
    ASSERT_TRUE(path.subPath);
    EXPECT_EQ(path.subPath->utf8(), "x\0y"sv);
    EXPECT_EQ(AssetPath::join(path).utf8(), locator);
}

TEST(AssetPathTest, SubPathEditsNormalizeExistingDirectivesButKeepReplacementRaw) {
    String const path = "/a.png:old:frame??flipx???flipy??";
    EXPECT_EQ(AssetPath::set_sub_path(path, ""), "/a.png:?flipx?flipy");
    EXPECT_EQ(AssetPath::set_sub_path("/a.png", ""), "/a.png:");
    EXPECT_EQ(AssetPath::set_sub_path(path, "new:part?raw"), "/a.png:new:part?raw?flipx?flipy");
    EXPECT_EQ(AssetPath::set_sub_path("/a.png:old???", "new"), "/a.png:new");
    EXPECT_EQ(AssetPath::remove_sub_path(path), "/a.png?flipx?flipy");
    EXPECT_EQ(AssetPath::remove_sub_path("/a.png:??flipx??"), "/a.png?flipx");
    EXPECT_EQ(AssetPath::remove_sub_path("/a.png???flipx??"), "/a.png?flipx");
    EXPECT_EQ(AssetPath::remove_sub_path("/a.png:"), "/a.png");

    AssetPath components("/a.png");
    components.subPath.emplace();
    EXPECT_EQ(AssetPath::join(components), "/a.png:");
    EXPECT_FALSE(components == AssetPath("/a.png"));
}

TEST(AssetPathTest, DirectiveEditsPreserveExactQuestionMarkBoundaries) {
    struct BoundaryCase {
        std::string_view path;
        std::string_view directives;
        std::string_view expected;
    };
    BoundaryCase const cases[] = {
        {"", "?flipx", "?flipx"},
        {"", "", ""},
        {"/a??", "", "/a??"},
        {"/a", "flipx", "/a?flipx"},
        {"/a?", "flipx", "/a?flipx"},
        {"/a", "?flipx", "/a?flipx"},
        {"/a?", "?flipx", "/a?flipx"},
        {"/a??", "??flipx??", "/a???flipx??"},
        {"/a", "?", "/a?"},
        {"/a?", "?", "/a?"},
        {"/a:x\0y"sv, "flipx", "/a:x\0y?flipx"sv},
    };
    for (auto const& testCase : cases) {
        SCOPED_TRACE(std::string(testCase.path));
        EXPECT_EQ(AssetPath::add_directives(String(testCase.path), String(testCase.directives))
                      .utf8(),
                  testCase.expected);
    }
    EXPECT_EQ(AssetPath::get_directives("/a:x??flipx???flipy??"), "?flipx???flipy??");
    EXPECT_EQ(AssetPath::get_directives("/a:x"), "");
    EXPECT_EQ(AssetPath::remove_directives("/a:x??flipx???flipy??"), "/a:x");
    EXPECT_EQ(AssetPath::remove_directives("/a:x"), "/a:x");
}

TEST(AssetPathTest, RelativeResolutionConcatenatesWithoutFilesystemNormalization) {
    EXPECT_EQ(AssetPath::relative_to("/a/b.png:x?replace=/ignored/", "../c//d\\e.png:y?flipx"),
              "/a/../c//d\\e.png:y?flipx");
    EXPECT_EQ(AssetPath::relative_to("/a/b/", "./c"), "/a/b/./c");
    EXPECT_EQ(AssetPath::relative_to("/a/b.png:x", ""), "/a/");
    EXPECT_EQ(AssetPath::relative_to("/a/b.png:x", "/c/../d//e:??flipx"), "/c/../d//e:??flipx");
    EXPECT_EQ(AssetPath::relative_to("b.png:x", "c.png"), "c.png");
    String const source("/é\0/a.png:x"sv);
    String const given("../名\0.png:f?flipx"sv);
    EXPECT_EQ(AssetPath::relative_to(source, given).utf8(), "/é\0/../名\0.png:f?flipx"sv);
}

TEST(AssetPathTest, EmbeddedRecognitionIsStrictAndIdentityIsByteSensitive) {
    for (std::string_view path :
         {"/opensb_data;", "/opensb_data;text;AbC", "/opensb_data;text;aBc:frame?flipx"}) {
        EXPECT_TRUE(AssetPath::is_embedded(String(path)));
        EXPECT_TRUE(AssetPath::is_remote(String(path)));
    }
    for (std::string_view path :
         {"", "/opensb_data", "/opensb_datax;text;AbC", "/OpenSB_data;text;AbC",
          "opensb_data;text;AbC", "https://example.test/a.png"}) {
        EXPECT_FALSE(AssetPath::is_embedded(String(path)));
        EXPECT_FALSE(AssetPath::is_remote(String(path)));
    }

    std::unordered_set<AssetPath, Star::ValueHash<AssetPath>> paths;
    for (std::string_view locator :
         {"/opensb_data;text;AbC", "/opensb_data;text;aBc", "/A.png:x?flipx", "/a.png:x?flipx",
          "/a.png:X?flipx", "/a.png:x?FLIPX"}) {
        AssetPath const path(locator);
        AssetPath const copy = path;
        EXPECT_EQ(path, copy);
        EXPECT_EQ(Star::ValueHash<AssetPath>{}(path), Star::ValueHash<AssetPath>{}(copy));
        EXPECT_TRUE(paths.insert(path).second);
        EXPECT_FALSE(paths.insert(copy).second);
    }
    AssetPath const noSubPath("/a.png");
    AssetPath emptySubPath = noSubPath;
    emptySubPath.subPath.emplace();
    EXPECT_TRUE(paths.insert(noSubPath).second);
    EXPECT_TRUE(paths.insert(emptySubPath).second);
}

TEST(AssetPathTest, MovesResetSourceComponentsAndPreserveSelfAssignment) {
    AssetPath original("/a.png:frame?flipx?flipy");
    auto const expected = AssetPath::join(original);
    auto const expectedHash = Star::ValueHash<AssetPath>{}(original);
    AssetPath moved(std::move(original));
    EXPECT_EQ(AssetPath::join(moved), expected);
    EXPECT_EQ(Star::ValueHash<AssetPath>{}(moved), expectedHash);
    EXPECT_FALSE(original.subPath);
    EXPECT_TRUE(original.directives.empty());
    EXPECT_EQ(original.directives, DirectivesGroup{});
    EXPECT_EQ(original.directives.hash(), DirectivesGroup{}.hash());

    AssetPath assigned("/discard.png:discard?flipx");
    assigned = std::move(moved);
    EXPECT_EQ(AssetPath::join(assigned), expected);
    EXPECT_FALSE(moved.subPath);
    EXPECT_EQ(moved.directives, DirectivesGroup{});
    auto& samePath = assigned;
    assigned = std::move(samePath);
    EXPECT_EQ(AssetPath::join(assigned), expected);
    EXPECT_EQ(Star::ValueHash<AssetPath>{}(assigned), expectedHash);

    assigned = AssetPath("/no-sub.png");
    EXPECT_FALSE(assigned.subPath);
    EXPECT_TRUE(assigned.directives.empty());
    original = AssetPath("/reused.png:next?flipy");
    EXPECT_EQ(AssetPath::join(original), "/reused.png:next?flipy");
}

TEST(AssetPathTest, ComponentMoveConsumesOptionalAndDirectiveArguments) {
    String basePath("/a.png");
    std::optional<String> subPath("frame");
    DirectivesGroup directives(String("??flipx???flipy??"));
    AssetPath const path(std::move(basePath), std::move(subPath), std::move(directives));
    EXPECT_EQ(AssetPath::join(path), "/a.png:frame?flipx?flipy");
    EXPECT_FALSE(subPath);
    EXPECT_EQ(directives, DirectivesGroup{});
    EXPECT_EQ(directives.hash(), DirectivesGroup{}.hash());

    String emptyBase("/empty.png");
    std::optional<String> emptySubPath(std::in_place);
    DirectivesGroup emptyDirectives;
    AssetPath const emptyPath(std::move(emptyBase), std::move(emptySubPath),
                              std::move(emptyDirectives));
    ASSERT_TRUE(emptyPath.subPath);
    EXPECT_TRUE(emptyPath.subPath->empty());
    EXPECT_FALSE(emptySubPath);
    EXPECT_EQ(AssetPath::join(emptyPath), "/empty.png:");
}

TEST(AssetPathTest, ImageAttributionFollowsNestedScopesButNotNewThreads) {
    AssetPath captured;
    {
        ImageScriptScope script(std::make_shared<ExceptionSummary::ImageCall const>(
            ExceptionSummary::ImageCall{"/draw.lua", 7, "probe", "addDrawable"}));
        AssetRenderContext player;
        player.type = "player";
        player.id = 23;
        player.part = asset_render_part("head", "cosmetic1", "hat");
        AssetRenderScope renderer(std::move(player));
        {
            AssetRenderScope held(asset_render_part("heldItem", "alt", "sword"));
            captured = AssetPath("/item.png?flipx");
            AssetRenderScope::capture(captured.render);
            ImageScriptScope native(nullptr);
            EXPECT_FALSE(AssetPath("/native.png").script);
        }
        std::thread worker([] {
            AssetPath path("/worker.png");
            AssetRenderScope::capture(path.render);
            EXPECT_FALSE(path.script);
            EXPECT_TRUE(path.render.type.empty());
            EXPECT_FALSE(path.render.part);
        });
        worker.join();
        EXPECT_EQ(Directives("?flipx").script_source(), captured.script);
        ASSERT_TRUE(AssetRenderScope::current().part);
        EXPECT_EQ(AssetRenderScope::current().part->item, "hat");
    }
    ASSERT_TRUE(captured.script);
    EXPECT_EQ(captured.script->source, "/draw.lua");
    EXPECT_EQ(captured.render.id, 23);
    ASSERT_TRUE(captured.render.part);
    EXPECT_EQ(captured.render.part->item, "sword");
    EXPECT_FALSE(ImageScriptScope::current());
    EXPECT_TRUE(AssetRenderScope::current().type.empty());
    EXPECT_FALSE(AssetRenderScope::current().part);
}

TEST(AssetPathTest, JoinTextAndWireUseTheSameCanonicalDirectiveEntries) {
    for (std::string_view locator :
         {"/a.png:x??flipx???flipy??"sv, "/a.png:???"sv, "/é/a\0.png:x\0y??flipx???"sv, ""sv}) {
        AssetPath const path(locator);
        auto const canonical = AssetPath::join(path);
        TextBuffer output;
        output.append("prefix:");
        write_text(output, path);
        EXPECT_EQ(output.view(), std::string("prefix:") + canonical.utf8());
        auto const pathWire = DataStreamBuffer::serialize(path);
        auto const stringWire = DataStreamBuffer::serialize(canonical);
        ASSERT_TRUE(pathWire);
        ASSERT_TRUE(stringWire);
        EXPECT_EQ(*pathWire, *stringWire);
        AssetPath decoded("/discard.png:old?flipx");
        ASSERT_TRUE(DataStreamBuffer::deserialize(decoded, pathWire->span()));
        EXPECT_EQ(AssetPath::join(decoded), canonical);
    }
}

TEST(AssetPathTest, TruncatedWireLeavesEveryDestinationComponentUnchanged) {
    auto const wire = DataStreamBuffer::serialize(AssetPath("/replacement.png:new?flipx?flipy"));
    ASSERT_TRUE(wire);
    AssetPath const original("/original.png:old:frame?flipy");
    auto const originalHash = Star::ValueHash<AssetPath>{}(original);
    for (std::size_t extent = 0; extent < wire->size(); ++extent) {
        SCOPED_TRACE(extent);
        AssetPath destination = original;
        auto const read = DataStreamBuffer::deserialize(destination, wire->span().first(extent));
        EXPECT_FALSE(read);
        EXPECT_EQ(destination, original);
        EXPECT_EQ(AssetPath::join(destination), "/original.png:old:frame?flipy");
        EXPECT_EQ(Star::ValueHash<AssetPath>{}(destination), originalHash);
    }
}

TEST(AssetsTest, All) {
    EXPECT_EQ(AssetPath::remove_directives("/foo/bar/baz??::?:??:asdfasdf??D?"), "/foo/bar/baz");
    EXPECT_EQ(AssetPath::directory("/foo/bar/baz"), "/foo/bar/");
    EXPECT_EQ(AssetPath::directory("foo/bar/baz"), "foo/bar/");
    EXPECT_EQ(AssetPath::directory("foo"), "");
    EXPECT_EQ(AssetPath::directory("/foo"), "/");
    EXPECT_EQ(AssetPath::filename(""), "");
    EXPECT_EQ(AssetPath::filename("foo"), "foo");
    EXPECT_EQ(AssetPath::filename("/foo"), "foo");
    EXPECT_EQ(AssetPath::filename("/foo/"), "");
    EXPECT_EQ(AssetPath::filename("/foo/bar"), "bar");

    EXPECT_EQ(AssetPath::relative_to("/foo/bar/baz:baf?whoa?there", "thing:sub?directive"),
              "/foo/bar/thing:sub?directive");
}
