import star.json;
import star.json_extra;
import star.ordered_map;
import star.thread;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.sha256;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.algorithm;

#include "gtest/gtest.h"

import star.test_assets;

using namespace Star;

namespace {
void expect_batch_matches_scalar(AssetSource& source, std::span<String const> paths) {
    std::vector<std::reference_wrapper<String const>> requests;
    requests.reserve(paths.size());
    for (auto const& path : paths)
        requests.emplace_back(path);
    auto batch = source.file_sizes(requests);
    ASSERT_EQ(batch.size(), paths.size());
    for (std::size_t i = 0; i != paths.size(); ++i) {
        SCOPED_TRACE(paths[i].utf8());
        auto scalar = source.file_size(paths[i]);
        ASSERT_EQ(batch[i].has_value(), scalar.has_value());
        if (scalar)
            EXPECT_EQ(*batch[i], *scalar);
        else
            EXPECT_EQ(batch[i].error().what(), scalar.error().what());
    }
    EXPECT_TRUE(source.file_sizes({}).empty());
}
}  // namespace


const GameTestRegistration DIRECTORY_IGNORE_ORDER(
    "AssetsTest", "DirectoryIgnoreCompilesOnlyReachedCaseInsensitivePartialPatterns",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto branch = File::relative_to(*directory, "branch");
        ASSERT_TRUE(File::create_directory(branch));
        StringList patterns{"^/branch$", "IXE", "[", "("};
        auto build = [&] {
            return DirectoryAssetSource::create(fixture.root().logger(), *directory, patterns);
        };
        auto empty = build();
        ASSERT_TRUE(empty) << empty.error().what();
        EXPECT_EQ((*empty)->size(), 0u);

        ASSERT_TRUE(File::write_file(String("x"), File::relative_to(branch, "mixed.txt")));
        auto masked = build();
        ASSERT_TRUE(masked) << masked.error().what();
        EXPECT_EQ((*masked)->size(), 0u);
        // A directory matching the first pattern must still be descended into.
        ASSERT_TRUE(File::write_file(String("y"), File::relative_to(branch, "keep.txt")));
        auto rejected = build();
        ASSERT_FALSE(rejected);
        auto expectedError = String("/branch/keep.txt").regex_match("[", false, false);
        ASSERT_FALSE(expectedError);
        EXPECT_TRUE(rejected.error().is<StringException>());
        EXPECT_EQ(rejected.error().what(), expectedError.error().what());

        // Built-in metadata exclusions run after user patterns, not before them.
        ASSERT_TRUE(File::remove(File::relative_to(branch, "keep.txt")));
        ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(*directory, "_metadata")));
        auto metadataRejected = build();
        ASSERT_FALSE(metadataRejected);
        EXPECT_EQ(metadataRejected.error().what(), expectedError.error().what());
    });

const GameTestRegistration DIRECTORY_INDEX_AND_METADATA(
    "AssetsTest", "DirectoryBorrowsSortedPathsAndUpdatesPreferredMetadataFile",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto preferred = File::relative_to(*directory, "_metadata");
        auto fallback = File::relative_to(*directory, ".metadata");
        ASSERT_TRUE(File::write_file(String(R"({"version":1})"), preferred));
        ASSERT_TRUE(File::write_file(String(R"({"version":0})"), fallback));
        ASSERT_TRUE(File::write_file(String("last"), File::relative_to(*directory, "z")));
        ASSERT_TRUE(File::write_file(String("first"), File::relative_to(*directory, "a")));
        auto created = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& source = **created;
        AssetSource const& base = source;
        static_assert(std::same_as<decltype(base.metadata()), JsonObject const&>);
        static_assert(std::same_as<decltype(source.path_view()), std::span<String const>>);

        auto const& metadata = base.metadata();
        EXPECT_EQ(metadata, (JsonObject{{"version", 1}}));
        auto paths = source.path_view();
        ASSERT_EQ(base.size(), 2u);
        ASSERT_EQ(paths.size(), base.size());
        EXPECT_EQ(paths[0], "/a");
        EXPECT_EQ(paths[1], "/z");
        auto snapshot = base.asset_paths();
        ASSERT_EQ(snapshot, (StringList{"/a", "/z"}));
        snapshot.clear();
        std::size_t visited = 0;
        auto visit =
            base.for_each_path([&](String const& path) -> std::expected<void, StarException> {
                EXPECT_LT(visited, paths.size());
                if (visited < paths.size())
                    EXPECT_EQ(std::addressof(path), std::addressof(paths[visited]));
                ++visited;
                return {};
            });
        ASSERT_TRUE(visit) << visit.error().what();
        EXPECT_EQ(visited, paths.size());

        ASSERT_TRUE(source.set_metadata({{"version", 2}}));
        EXPECT_EQ(metadata, (JsonObject{{"version", 2}}));
        auto updated = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(updated) << updated.error().what();
        EXPECT_EQ((*updated)->metadata(), metadata);
        ASSERT_TRUE(source.set_metadata({}));
        auto remaining = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(remaining) << remaining.error().what();
        EXPECT_EQ((*remaining)->metadata(), (JsonObject{{"version", 0}}));
        EXPECT_EQ(source.missing_file_path("/_metadata"), std::optional<String>(preferred));
        EXPECT_FALSE(source.missing_file_path("/.metadata"));
        EXPECT_FALSE(source.missing_file_path("relative"));
    });

const GameTestRegistration DIRECTORY_METADATA_NUMERIC_TYPES(
    "AssetsTest", "DirectoryMetadataDistinguishesDiskRepresentationFromMemoryEquality",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto metadataPath = File::relative_to(*directory, "_metadata");
        ASSERT_TRUE(File::write_file(String(R"({"count":1})"), metadataPath));
        ASSERT_TRUE(File::write_file(String("x"), File::relative_to(*directory, "x")));
        auto created = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(created) << created.error().what();
        auto& source = **created;
        auto const& metadata = source.metadata();
        EXPECT_EQ(metadata, (JsonObject{{"count", 1}}));

        // 1 and 1.0 have identical disk representation in print_json(2, true).
        ASSERT_TRUE(source.set_metadata({{"count", 1.0}}));
        ASSERT_EQ(metadata.get("count")->get().type(), Json::Type::Float);
        auto diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        EXPECT_EQ(*diskContent, String(R"({"count":1})"));

        // Large integer and scientific notation differ in disk representation.
        ASSERT_TRUE(source.set_metadata({{"large", std::int64_t{1000000000000000}}}));
        diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        auto parsed = Json::parse_json(*diskContent);
        ASSERT_TRUE(parsed);
        ASSERT_EQ(parsed->get("large")->type(), Json::Type::Int);

        ASSERT_TRUE(source.set_metadata({{"large", 1e15}}));
        diskContent = File::read_file_string(metadataPath);
        ASSERT_TRUE(diskContent) << diskContent.error().what();
        parsed = Json::parse_json(*diskContent);
        ASSERT_TRUE(parsed);
        ASSERT_EQ(parsed->get("large")->type(), Json::Type::Float);

        // Borrowing metadata() reference before update preserves reference stability.
        auto const& borrowed = source.metadata();
        ASSERT_TRUE(source.set_metadata({{"after", "borrow"}}));
        EXPECT_EQ(std::addressof(borrowed), std::addressof(source.metadata()));
        EXPECT_EQ(borrowed, (JsonObject{{"after", "borrow"}}));

        // Write failure preserves old metadata.
        EXPECT_TRUE(File::remove(metadataPath));
        EXPECT_TRUE(File::create_directory(metadataPath));
        auto writeFailure = source.set_metadata({{"fail", true}});
        EXPECT_FALSE(writeFailure);
        EXPECT_EQ(source.metadata(), (JsonObject{{"after", "borrow"}}));
    });

const GameTestRegistration DIRECTORY_ANCESTOR_WARNINGS(
    "AssetsTest", "DirectoryCyclesWarnForEachLexicalAliasAndPropagateLoggingFailure",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto real = File::relative_to(*directory, "real");
        auto deep = File::relative_to(real, "deep");
        ASSERT_TRUE(File::create_directory(real));
        ASSERT_TRUE(File::create_directory(deep));
        ASSERT_TRUE(File::write_file(String("payload"), File::relative_to(deep, "leaf")));
        std::error_code ec;
        std::filesystem::create_directory_symlink(fs_path(real),
                                                  fs_path(File::relative_to(deep, "back")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();
        std::filesystem::create_directory_symlink(fs_path(real),
                                                  fs_path(File::relative_to(*directory, "alias")),
                                                  ec);
        ASSERT_FALSE(ec) << ec.message();

        struct Warnings : LogSink {
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                EXPECT_EQ(level, LogLevel::Warn);
                messages.emplace_back(message);
                if (fail)
                    return std::unexpected(IOException("Directory warning could not be written"));
                return {};
            }
            std::vector<std::string> messages;
            bool fail = false;
        };
        Logger logger;
        logger.remove_stdout_sink();
        auto warnings = std::make_shared<Warnings>();
        logger.add_sink(warnings);
        auto source = DirectoryAssetSource::create(logger, *directory);
        ASSERT_TRUE(source) << source.error().what();
        EXPECT_EQ((*source)->asset_paths(), (StringList{"/alias/deep/leaf", "/real/deep/leaf"}));
        ASSERT_EQ(warnings->messages.size(), 2u);
        for (std::string_view path : {"/alias/deep/back", "/real/deep/back"})
            EXPECT_EQ(std::ranges::count_if(warnings->messages,
                                            [&](auto const& warning) {
                                                return warning.contains(path);
                                            }),
                      1);
        warnings->messages.clear();
        warnings->fail = true;
        auto failed = DirectoryAssetSource::create(logger, *directory);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<IOException>());
        EXPECT_EQ(warnings->messages.size(), 1u);
    });

const GameTestRegistration ASSETS_SYMLINK_LOOP_IS_NOT_FOLLOWED(
    "AssetsTest", "SymlinkLoopIsNotFollowed", [](GameTest& fixture) {
        // A link back to an ancestor must not make asset scanning fail with ELOOP.
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto tempDir = std::move(*directory);
        auto finallyGuard =
            make_scope_exit([&tempDir]() { EXPECT_TRUE(File::remove_all(tempDir)); });

        std::error_code ec;
        std::filesystem::create_directories(fs_path(File::relative_to(tempDir, "real")), ec);
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(
            File::write_file(String("data"),
                             File::relative_to(File::relative_to(tempDir, "real"), "asset.txt")));
        std::filesystem::create_directory_symlink(fs_path(File::relative_to(tempDir, "real")),
                                                  fs_path(File::relative_to(tempDir, "link")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();
        std::filesystem::create_directory_symlink(fs_path(tempDir),
                                                  fs_path(File::relative_to(tempDir, "loop")), ec);
        if (ec)
            GTEST_SKIP() << "cannot create directory symlinks here: " << ec.message();

        auto source = DirectoryAssetSource::create(fixture.root().logger(), tempDir);
        ASSERT_TRUE(source);
        auto paths = (*source)->asset_paths();
        auto real = paths.contains("/real/asset.txt");
        ASSERT_TRUE(real);
        EXPECT_TRUE(*real);
        auto sibling = paths.contains("/link/asset.txt");
        ASSERT_TRUE(sibling);
        EXPECT_TRUE(*sibling);
        auto loopReal = paths.contains("/loop/real/asset.txt");
        ASSERT_TRUE(loopReal);
        EXPECT_FALSE(*loopReal);
        auto loopSibling = paths.contains("/loop/link/asset.txt");
        ASSERT_TRUE(loopSibling);
        EXPECT_FALSE(*loopSibling);
    });

const GameTestRegistration ASSET_METADATA_LENGTHS(
    "AssetsTest", "MetadataLengthsStayFreshAndRejectMissingOrReplacedFiles", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "mutable.json");
        ASSERT_TRUE(File::write_file(String("{}"), path));
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source);
        auto size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 2);
        EXPECT_FALSE((*source)->file_size("/MUTABLE.json"));
        EXPECT_FALSE((*source)->file_size("/../mutable.json"));
        EXPECT_FALSE((*source)->file_size("/"));
        auto added = File::relative_to(*directory, "unindexed.txt");
        ASSERT_TRUE(File::write_file(String("not enumerated"), added));
        EXPECT_FALSE((*source)->file_size("/unindexed.txt"));
        EXPECT_EQ((*source)->read("/unindexed.txt"), ByteArray::from_string("not enumerated"));
        std::array<String, 7> requests{"/mutable.json", "/missing",         "/mutable.json",
                                       "/MUTABLE.json", "/../mutable.json", "/",
                                       "/unindexed.txt"};
        expect_batch_matches_scalar(**source, requests);

        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        auto assets = Assets::create(fixture.root().logger(), fixture.root().random(),
                                     fixture.root().log_map(), settings, {*directory});
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE((*assets)->json("/mutable.json"));
        String replacement(R"({"recovered":42})");
        ASSERT_TRUE(File::write_file(replacement, path));
        (*assets)->hot_reload();
        size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, static_cast<StreamOffset>(replacement.utf8_size()));
        expect_batch_matches_scalar(**source, requests);
        auto recovered = (*assets)->json("/mutable.json");
        ASSERT_TRUE(recovered);
        EXPECT_EQ(recovered->get<std::int64_t>("recovered"), 42);

        ASSERT_TRUE(File::remove(path));
        auto missing = (*source)->file_size("/mutable.json");
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().is<IOException>());
        expect_batch_matches_scalar(**source, requests);
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(path), ec));
        ASSERT_FALSE(ec) << ec.message();
        auto replaced = (*source)->file_size("/mutable.json");
        ASSERT_FALSE(replaced);
        EXPECT_TRUE(replaced.error().is<IOException>());
        EXPECT_FALSE((*source)->open("/mutable.json"));
        expect_batch_matches_scalar(**source, requests);
        ASSERT_TRUE(std::filesystem::remove(fs_path(path), ec));
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String("{}"), path));
        size = (*source)->file_size("/mutable.json");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 2);
        expect_batch_matches_scalar(**source, requests);
        (*assets)->hot_reload();
        EXPECT_TRUE((*assets)->json("/mutable.json"));

        MemoryAssetSource memory("metadata-test");
        memory.set("/bytes", ByteArray(std::span("one\0two", 7)));
        memory.set("/image", Image(3, 2, PixelFormat::RGBA32));
        auto bytesSize = memory.file_size("/bytes");
        ASSERT_TRUE(bytesSize);
        EXPECT_EQ(*bytesSize, 7);
        auto imageSize = memory.file_size("/image");
        ASSERT_TRUE(imageSize);
        EXPECT_EQ(*imageSize, 24);
        std::array<String, 4> memoryRequests{"/bytes", "/missing", "/image", "/bytes"};
        expect_batch_matches_scalar(memory, memoryRequests);
        auto snapshot = memory.asset_paths();
        std::size_t visited = 0;
        auto stopAfterFirst = [&, token = std::make_unique<int>(7)](
                                  String const& path) -> std::expected<void, StarException> {
            EXPECT_EQ(path, snapshot.front());
            EXPECT_EQ(*token, 7);
            ++visited;
            return std::unexpected(AssetSourceException("stop enumerating"));
        };
        auto stopped = memory.for_each_path(stopAfterFirst);
        ASSERT_FALSE(stopped);
        EXPECT_TRUE(stopped.error().is<AssetSourceException>());
        EXPECT_EQ(visited, 1u);
        for (auto const& assetPath : snapshot) {
            auto reader = memory.open(assetPath);
            ASSERT_TRUE(reader);
            auto readerSize = (*reader)->size();
            ASSERT_TRUE(readerSize);
            auto metadataSize = memory.file_size(assetPath);
            ASSERT_TRUE(metadataSize);
            EXPECT_EQ(*metadataSize, *readerSize);
        }
        memory.set("/bytes", ByteArray{});
        bytesSize = memory.file_size("/bytes");
        ASSERT_TRUE(bytesSize);
        EXPECT_EQ(*bytesSize, 0);
        expect_batch_matches_scalar(memory, memoryRequests);
        ASSERT_TRUE(memory.erase("/bytes"));
        EXPECT_FALSE(memory.file_size("/bytes"));
        expect_batch_matches_scalar(memory, memoryRequests);
    });

const GameTestRegistration PACKED_STREAMED_BUILD(
    "AssetsTest", "PackedBuildStreamsExactBytesInProgressOrderBeforeReplacement",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));
        ByteArray large;
        large.resize(145123);
        for (std::size_t i = 0; i < large.size(); ++i)
            large.span()[i] = static_cast<char>(i % 251);
        auto first = File::relative_to(input, "Mixed.TXT");
        auto second = File::relative_to(input, "A.bin");
        auto laterPayload = std::span("after\0capture", 13);
        ASSERT_TRUE(File::write_file(large, first));
        ASSERT_TRUE(File::write_file(std::span("a\0b", 3), second));
        ASSERT_TRUE(File::write_file(ByteArray{}, File::relative_to(input, "empty")));
        ASSERT_TRUE(File::write_file(String(R"({"name":"archive"})"),
                                     File::relative_to(input, "_metadata")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);
        auto target = File::relative_to(*directory, "target.pak");
        ASSERT_TRUE(File::write_file(String("previous"), target));
        StringList visited;
        auto progress = [&](std::size_t i, std::size_t total, String const& filename,
                            String const& path) -> std::expected<void, StarException> {
            EXPECT_EQ(i, visited.size());
            EXPECT_EQ(total, 3u);
            visited.push_back(path);
            EXPECT_EQ((*source)->to_filesystem(path), filename);
            EXPECT_EQ(File::read_file_string(target), String("previous"));
            if (i == 0) {
                auto changed = File::write_file(String("changed after capture"), filename);
                if (!changed)
                    return changed;
                return File::write_file(laterPayload, second);
            }
            return {};
        };
        ASSERT_TRUE(PackedAssetSource::build(**source, target, {"TXT", "txt", "bIN"}, progress));
        EXPECT_EQ(visited, (StringList{"/Mixed.TXT", "/A.bin", "/empty"}));

        // Independent construction of the legacy header, raw payloads and map.
        DataStreamBuffer expected;
        std::uint64_t next = 16 + large.size();
        ASSERT_TRUE(expected.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(expected.write(next + laterPayload.size()));
        ASSERT_TRUE(expected.write_data(large.span()));
        ASSERT_TRUE(expected.write_data(laterPayload));
        ASSERT_TRUE(expected.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(expected.write((*source)->metadata()));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> index;
        ASSERT_TRUE(index.add("/Mixed.TXT", {16, large.size()}));
        ASSERT_TRUE(index.add("/A.bin", {next, laterPayload.size()}));
        ASSERT_TRUE(index.add("/empty", {next + laterPayload.size(), 0}));
        ASSERT_TRUE(expected.write(index));
        EXPECT_EQ(File::read_file(target), expected.data());
        auto packed = PackedAssetSource::create(target);
        ASSERT_TRUE(packed);
        EXPECT_EQ((*packed)->read("/Mixed.TXT"), large);
        EXPECT_EQ((*packed)->read("/empty"), ByteArray{});
        StringList enumerated;
        ASSERT_TRUE(
            (*packed)->for_each_path([&](String const& path) -> std::expected<void, StarException> {
                enumerated.push_back(path);
                return {};
            }));
        EXPECT_EQ(enumerated, (*packed)->asset_paths());
        EXPECT_EQ((*packed)->size(), enumerated.size());

        auto reader = (*packed)->open("/Mixed.TXT");
        ASSERT_TRUE(reader);
        ASSERT_TRUE((*reader)->seek(2, IOSeek::End));
        auto start = static_cast<StreamOffset>(large.size() - 2);
        EXPECT_EQ((*reader)->pos(), start);
        EXPECT_FALSE((*reader)->seek(-1));
        EXPECT_EQ((*reader)->pos(), start);
        auto writable = File::open(target, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(next - 1));
        std::array<char, 2> tail;
        EXPECT_FALSE((*reader)->read(tail));
        EXPECT_EQ((*reader)->pos(), start);
        ASSERT_TRUE((*writable)->close());
    });

const GameTestRegistration PACKED_BUILD_FOLDED_TIES(
    "AssetsTest", "PackedBuildKeepsLegacyOrderForEquivalentFoldedPaths", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));

        std::map<String, std::array<char, 1>> payloads;
        for (std::size_t mask = 0; mask < 64; ++mask) {
            std::string name = "abcdef.txt";
            for (std::size_t bit = 0; bit < 6; ++bit)
                if (mask & (std::size_t{1} << bit))
                    name[bit] = "ABCDEF"[bit];
            auto filename = File::relative_to(input, String(name));
            auto exists = File::exists(filename);
            ASSERT_TRUE(exists);
            if (*exists)
                GTEST_SKIP() << "case variants are not distinct in the fixture directory";
            auto payload = std::array{static_cast<char>(mask)};
            ASSERT_TRUE(File::write_file(payload, filename));
            payloads.emplace(String("/" + name), payload);
        }
        auto binaryPayload = std::array{'!'};
        ASSERT_TRUE(File::write_file(binaryPayload, File::relative_to(input, "z.BIN")));
        payloads.emplace("/z.BIN", binaryPayload);
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);

        // An unstable sort can permute equivalent keys; use the legacy records on this STL
        // rather than assuming lexical order or baking in one platform's tie permutation.
        struct LegacyEntry {
            String path;
            std::size_t order;
            String foldedPath;
        };
        std::vector<LegacyEntry> legacyEntries;
        for (auto const& path : (*source)->path_view()) {
            auto folded = path.to_lower();
            ASSERT_TRUE(folded);
            legacyEntries.push_back({path, path == "/z.BIN" ? 0u : 1u, std::move(*folded)});
        }
        std::sort(legacyEntries.begin(), legacyEntries.end(),
                  [](LegacyEntry const& a, LegacyEntry const& b) {
                      return std::tie(a.order, a.foldedPath) < std::tie(b.order, b.foldedPath);
                  });

        StringList expectedProgress;
        DataStreamBuffer expected;
        ASSERT_TRUE(expected.write_data(std::span("SBAsset6", 8)));
        std::uint64_t offset = 16;
        ASSERT_TRUE(expected.write(offset + legacyEntries.size()));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> index;
        for (auto const& entry : legacyEntries) {
            expectedProgress.push_back(entry.path);
            ASSERT_TRUE(expected.write_data(payloads.at(entry.path)));
            ASSERT_TRUE(index.add(entry.path, {offset++, 1}));
        }
        ASSERT_TRUE(expected.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(expected.write((*source)->metadata()));
        ASSERT_TRUE(expected.write(index));

        StringList visited;
        auto progress = [&](std::size_t, std::size_t, String const&,
                            String const& path) -> std::expected<void, StarException> {
            visited.push_back(path);
            return {};
        };
        auto target = File::relative_to(*directory, "target.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, target, {"BIN", "bIn", "TXT"}, progress));
        EXPECT_EQ(visited, expectedProgress);
        EXPECT_EQ(File::read_file(target), expected.data());
    });

const GameTestRegistration PACKED_BUILD_ROLLBACK(
    "AssetsTest", "PackedBuildDiscardsOnlyItsStageOnCallbackAndInputErrors", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto input = File::relative_to(*directory, "input");
        ASSERT_TRUE(File::create_directory(input));
        auto a = File::relative_to(input, "a");
        auto b = File::relative_to(input, "b");
        ASSERT_TRUE(File::write_file(String("old"), a));
        ASSERT_TRUE(File::write_file(String("two"), b));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), input);
        ASSERT_TRUE(source);
        auto target = File::relative_to(*directory, "target.pak");
        auto stage = target + ".new";
        ASSERT_TRUE(PackedAssetSource::build(**source, target));
        auto original = File::read_file(target);
        ASSERT_TRUE(original);
        ASSERT_TRUE(File::write_file(String("replacement"), a));
        std::size_t calls = 0;
        auto stop = [&](std::size_t, std::size_t, String const&,
                        String const& path) -> std::expected<void, StarException> {
            ++calls;
            EXPECT_EQ(path, "/a");
            return std::unexpected(AssetSourceException("stop packing"));
        };
        auto failed = PackedAssetSource::build(**source, target, {}, stop);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<AssetSourceException>());
        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(File::read_file(target), *original);
        EXPECT_EQ(File::exists(stage), false);

        ASSERT_TRUE(File::write_file(String("not ours"), stage));
        EXPECT_FALSE(PackedAssetSource::build(**source, target, {}, stop));
        EXPECT_EQ(calls, 1u);
        EXPECT_EQ(File::read_file_string(stage), String("not ours"));
        EXPECT_EQ(File::read_file(target), *original);
        ASSERT_TRUE(File::remove(stage));

        ASSERT_TRUE(File::remove(b));
        EXPECT_FALSE(PackedAssetSource::build(**source, target));
        EXPECT_EQ(File::read_file(target), *original);
        EXPECT_EQ(File::exists(stage), false);
        ASSERT_TRUE(File::remove(target));
        EXPECT_FALSE(PackedAssetSource::build(**source, target));
        EXPECT_EQ(File::exists(target), false);
        EXPECT_EQ(File::exists(stage), false);
    });

const GameTestRegistration PACKED_INDEX_BOUNDARIES(
    "AssetsTest", "PackedIndexCrossesBuffersAndIgnoresTrailingData", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "index.pak");
        DataStreamBuffer pack;
        ASSERT_TRUE(pack.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(pack.write(std::uint64_t{17}));
        ASSERT_TRUE(pack.write_data(std::span("x", 1)));
        ASSERT_TRUE(pack.write_data(std::span("INDEX", 5)));
        String text(std::string(12000, 'z'));
        ASSERT_TRUE(pack.write(JsonObject{{"notes", text}}));
        StringMap<std::pair<std::uint64_t, std::uint64_t>> entries;
        for (int i = 0; i < 1000; ++i)
            entries[Star::format("/item-{}", i)] = {16, 1};
        ASSERT_TRUE(pack.write(entries));
        auto encoded = pack.take_data();
        auto indexEnd = encoded.size();
        encoded.resize(indexEnd + 40000, '!');
        ASSERT_TRUE(File::write_file(encoded, path));
        auto source = PackedAssetSource::create(path);
        ASSERT_TRUE(source) << source.error().what();
        EXPECT_EQ((*source)->metadata().value("notes"), Json(text));
        EXPECT_EQ((*source)->size(), entries.size());
        EXPECT_EQ((*source)->read("/item-999"), ByteArray::from_string("x"));
        source->reset();
        encoded.resize(indexEnd - 1);
        ASSERT_TRUE(File::write_file(encoded, path));
        EXPECT_FALSE(PackedAssetSource::create(path));
    });

const GameTestRegistration PACKED_METADATA_LENGTHS(
    "AssetsTest", "PackedMetadataLengthsValidateFreshExtentAndMalformedEntries",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(original), ec));
        ASSERT_FALSE(ec) << ec.message();
        ASSERT_TRUE(File::write_file(String(std::string_view("one\0two", 7)),
                                     File::relative_to(original, "binary")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), original);
        ASSERT_TRUE(source);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, packedPath));
        auto originalBytes = File::read_file(packedPath);
        ASSERT_TRUE(originalBytes);
        auto packed = PackedAssetSource::create(packedPath);
        ASSERT_TRUE(packed);
        auto size = (*packed)->file_size("/binary");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 7);
        EXPECT_FALSE((*packed)->file_size("/missing"));
        std::array<String, 4> requests{"/binary", "/missing", "/binary", "/BINARY"};
        expect_batch_matches_scalar(**packed, requests);
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/missing", "/BINARY"});
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/binary", "/missing"});
        expect_batch_matches_scalar(**packed, std::array<String, 2>{"/missing", "/binary"});
        std::array<String, 2> duplicatePaths{"/binary", "/binary"};
        std::array<std::reference_wrapper<String const>, 2>
            duplicateRequests{std::cref(duplicatePaths[0]), std::cref(duplicatePaths[1])};
        auto beforeTruncation = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(beforeTruncation.size(), duplicateRequests.size());
        ASSERT_TRUE(beforeTruncation[0]);
        ASSERT_TRUE(beforeTruncation[1]);
        auto payload = (*packed)->read("/binary");
        ASSERT_TRUE(payload);
        EXPECT_EQ(*payload, ByteArray(std::span("one\0two", 7)));
        auto stream = (*packed)->open("/binary");
        ASSERT_TRUE(stream);
        ASSERT_TRUE((*stream)->seek(2));
        auto cloned = (*stream)->clone();
        ASSERT_TRUE(cloned);
        std::array<char, 3> part{'!', '!', '!'};
        EXPECT_FALSE((*cloned)->read_absolute(-1, part));
        EXPECT_FALSE((*cloned)->read_absolute(8, part));
        EXPECT_EQ((*cloned)->read_absolute(7, part), 0u);
        EXPECT_EQ((*cloned)->read_absolute(6, part), 1u);
        EXPECT_EQ((std::array<char, 3>{'o', '!', '!'}), part);
        EXPECT_EQ((*packed)->read("/binary"), *payload);
        EXPECT_EQ((*stream)->pos(), 2);
        EXPECT_EQ((*cloned)->pos(), 2);
        EXPECT_EQ((*stream)->read_bytes(5), ByteArray(std::span("e\0two", 5)));
        EXPECT_EQ((*cloned)->pos(), 2);
        stream->reset();
        EXPECT_EQ((*cloned)->read_bytes(5), ByteArray(std::span("e\0two", 5)));
        auto writable = File::open(packedPath, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(22));  // Asset starts at 16 and needs seven bytes.
        auto truncated = (*packed)->file_size("/binary");
        ASSERT_FALSE(truncated);
        EXPECT_TRUE(truncated.error().is<AssetSourceException>());
        expect_batch_matches_scalar(**packed, requests);
        auto duringTruncation = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(duringTruncation.size(), duplicateRequests.size());
        EXPECT_FALSE(duringTruncation[0]);
        EXPECT_FALSE(duringTruncation[1]);
        // A snapshot is the captured extent of one call, not a cross-call cache
        // and not a promise that the corresponding payload remains immutable.
        EXPECT_EQ(*beforeTruncation[0], 7);
        EXPECT_EQ(*beforeTruncation[1], 7);
        EXPECT_FALSE((*cloned)->read_absolute(5, part));
        EXPECT_EQ((*cloned)->pos(), 7);  // The preceding sequential read reached EOF.
        EXPECT_FALSE((*packed)->open("/binary"));
        EXPECT_FALSE((*packed)->read("/binary"));
        EXPECT_FALSE(PackedAssetSource::create(packedPath));
        ASSERT_TRUE((*writable)->close());
        ASSERT_TRUE(File::write_file(*originalBytes, packedPath));
        size = (*packed)->file_size("/binary");
        ASSERT_TRUE(size);
        EXPECT_EQ(*size, 7);
        EXPECT_TRUE((*packed)->read("/binary"));
        expect_batch_matches_scalar(**packed, requests);
        auto afterRecovery = (*packed)->file_sizes(duplicateRequests);
        ASSERT_EQ(afterRecovery.size(), duplicateRequests.size());
        ASSERT_TRUE(afterRecovery[0]);
        ASSERT_TRUE(afterRecovery[1]);
        EXPECT_EQ(*afterRecovery[0], 7);
        EXPECT_EQ(*afterRecovery[1], 7);
        packed->reset();
        ASSERT_TRUE((*cloned)->seek(0));
        EXPECT_EQ((*cloned)->read_bytes(7), *payload);

        for (auto const& entry :
             std::array{std::pair<std::uint64_t,
                                  std::uint64_t>{std::numeric_limits<std::uint64_t>::max(), 1},
                        std::pair<std::uint64_t,
                                  std::uint64_t>{16, std::numeric_limits<std::uint64_t>::max()}}) {
            auto malformedPath = File::relative_to(*directory, "malformed.pak");
            DataStreamBuffer malformed;
            ASSERT_TRUE(malformed.write_data(std::span("SBAsset6", 8)));
            ASSERT_TRUE(malformed.write(std::uint64_t(16)));
            ASSERT_TRUE(malformed.write_data(std::span("INDEX", 5)));
            ASSERT_TRUE(malformed.write(JsonObject{}));
            ASSERT_TRUE(malformed.write(
                StringMap<std::pair<std::uint64_t, std::uint64_t>>{{"/bad", entry}}));
            ASSERT_TRUE(File::write_file(malformed.data(), malformedPath));
            auto invalid = PackedAssetSource::create(malformedPath);
            ASSERT_TRUE(invalid);
            auto invalidSize = (*invalid)->file_size("/bad");
            ASSERT_FALSE(invalidSize);
            EXPECT_TRUE(invalidSize.error().is<AssetSourceException>());
            std::array<String, 3> invalidRequests{"/missing", "/bad", "/bad"};
            expect_batch_matches_scalar(**invalid, invalidRequests);
            EXPECT_FALSE((*invalid)->open("/bad"));
            EXPECT_FALSE((*invalid)->read("/bad"));
        }
    });

const GameTestRegistration PACKED_EMPTY_READ_EXTENT(
    "AssetsTest", "PackedEmptyReadsValidateFreshExtentBeforeReturning", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "empty.pak");
        DataStreamBuffer bytes;
        ASSERT_TRUE(bytes.write_data(std::span("SBAsset6", 8)));
        ASSERT_TRUE(bytes.write(std::uint64_t(16)));
        ASSERT_TRUE(bytes.write_data(std::span("INDEX", 5)));
        ASSERT_TRUE(bytes.write(JsonObject{}));
        ASSERT_TRUE(
            bytes.write(StringMap<std::pair<std::uint64_t, std::uint64_t>>{{"/empty", {16, 0}},
                                                                           {"/past", {17, 0}}}));
        ASSERT_TRUE(File::write_file(bytes.data(), path));
        auto source = PackedAssetSource::create(path);
        ASSERT_TRUE(source);
        auto writable = File::open(path, IOMode::ReadWrite);
        ASSERT_TRUE(writable);
        ASSERT_TRUE((*writable)->resize(16));
        EXPECT_EQ((*source)->read("/empty"), ByteArray{});
        auto past = (*source)->read("/past");
        ASSERT_FALSE(past);
        EXPECT_TRUE(past.error().is<AssetSourceException>());
        EXPECT_NE(std::string_view(past.error().what()).find("out of range size"),
                  std::string_view::npos);
        ASSERT_TRUE((*writable)->resize(0));
        auto empty = (*source)->read("/empty");
        ASSERT_FALSE(empty);
        EXPECT_TRUE(empty.error().is<AssetSourceException>());
        auto missing = (*source)->read("/missing");
        ASSERT_FALSE(missing);
        EXPECT_TRUE(missing.error().is<AssetSourceException>());
        EXPECT_NE(std::string_view(missing.error().what()).find("does not exist"),
                  std::string_view::npos);
        ASSERT_TRUE((*writable)->close());
    });

const GameTestRegistration DIRECTORY_OVERSIZED_READ(
    "AssetsTest", "DirectoryReadRejectsUnrepresentableBufferLength", [](GameTest& fixture) {
        constexpr auto MAXIMUM = ByteArray::max_size();
        if constexpr (std::cmp_less(MAXIMUM, std::numeric_limits<StreamOffset>::max())) {
            auto directory = File::temporary_directory(fixture.root().random());
            ASSERT_TRUE(directory);
            auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
            auto path = File::relative_to(*directory, "oversized");
            ASSERT_TRUE(File::write_file(String("x"), path));
            auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
            ASSERT_TRUE(source) << source.error().what();

            auto writable = File::open(path, IOMode::ReadWrite);
            ASSERT_TRUE(writable);
            auto resized = (*writable)->resize(static_cast<StreamOffset>(MAXIMUM + 1));
            if (!resized)
                GTEST_SKIP() << "test filesystem does not support the required sparse extent";
            ASSERT_TRUE((*writable)->close());
            auto size = (*source)->file_size("/oversized");
            ASSERT_TRUE(size) << size.error().what();
            if (!std::cmp_greater(*size, MAXIMUM))
                GTEST_SKIP() << "native file lengths cannot represent the required sparse extent";
            auto read = (*source)->read("/oversized");
            ASSERT_FALSE(read);
            EXPECT_TRUE(read.error().is<AssetSourceException>());
            EXPECT_TRUE(std::string_view(read.error().what()).contains("/oversized"));
        } else {
            GTEST_SKIP() << "all nonnegative stream offsets fit in a ByteArray on this target";
        }
    });

#ifdef STAR_SYSTEM_LINUX
const GameTestRegistration DIRECTORY_READ_METADATA_EXTENT(
    "AssetsTest", "DirectoryReadsUseMetadataExtentRatherThanReadingToEof", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto path = File::relative_to(*directory, "command-line");
        std::error_code ec;
        std::filesystem::create_symlink("/proc/self/cmdline", fs_path(path), ec);
        ASSERT_FALSE(ec) << ec.message();
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source);
        EXPECT_EQ((*source)->read("/command-line"), ByteArray{});
        auto whole = File::read_file(path);
        ASSERT_TRUE(whole);
        EXPECT_FALSE(whole->empty());
    });

const GameTestRegistration DIRECTORY_SHORT_READ(
    "AssetsTest", "DirectoryReadsReportShortReadsDespiteReportedExtent", [](GameTest& fixture) {
        // A sysfs text attribute has a page-sized stat length but a short actual payload.
        constexpr std::string_view ATTRIBUTE = "/sys/devices/system/cpu/possible";
        auto contents = File::read_file(String(ATTRIBUTE));
        auto size = File::file_size(String(ATTRIBUTE));
        if (!contents || !size || !std::cmp_greater(*size, contents->size()))
            GTEST_SKIP() << "page-sized sysfs metadata is unavailable";

        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        std::error_code ec;
        std::filesystem::create_symlink(ATTRIBUTE, fs_path(File::relative_to(*directory, "cpus")),
                                        ec);
        ASSERT_FALSE(ec) << ec.message();
        auto source = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(source) << source.error().what();
        auto read = (*source)->read("/cpus");
        ASSERT_FALSE(read);
        EXPECT_TRUE(read.error().is<IOException>());
        EXPECT_TRUE(std::string_view(read.error().what()).contains("Failed to read full buffer"));
    });
#endif

const GameTestRegistration ASSET_METADATA_DIGEST(
    "AssetsTest", "MetadataDigestMatchesFormerReaderBytesForDirectoryAndPackedSources",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        std::error_code ec;
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(original), ec));
        ASSERT_FALSE(ec) << ec.message();
        auto patchDirectory = File::relative_to(*directory, "patches");
        ASSERT_TRUE(std::filesystem::create_directory(fs_path(patchDirectory), ec));
        ASSERT_FALSE(ec) << ec.message();
        for (auto const& [name, bytes] :
             std::array{std::pair{"preload.config", "[]"},
                        std::pair{"Mixed.json", R"({"original":true})"},
                        std::pair{"ignored.txt", "excluded"},
                        std::pair{"generated.lua",
                                  "assets.add('/memory.json', {generated = true})"},
                        std::pair{"_metadata", R"({"scripts":{"postLoad":["/generated.lua"]}})"}}) {
            ASSERT_TRUE(
                File::write_file(String(std::string_view(bytes)),
                                 File::relative_to(original, String(std::string_view(name)))));
        }
        ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/patched","value":true}])"),
                                     File::relative_to(patchDirectory, "Mixed.json.patch")));
        auto source = DirectoryAssetSource::create(fixture.root().logger(), original);
        ASSERT_TRUE(source);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**source, packedPath));
        auto patchSource = DirectoryAssetSource::create(fixture.root().logger(), patchDirectory);
        ASSERT_TRUE(patchSource);
        auto packedPatchPath = File::relative_to(*directory, "patches.pak");
        ASSERT_TRUE(PackedAssetSource::build(**patchSource, packedPatchPath));
        std::optional<ByteArray> directoryDigest;
        // Explicit provider order, independent of directory versus packed index traversal.
        for (auto const& [sourcePath, patchPath] :
             std::array{std::pair{original, patchDirectory},
                        std::pair{packedPath, packedPatchPath}}) {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            settings.digestIgnore = {"^/ignored\\.txt$"};
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {sourcePath, patchPath});
            ASSERT_TRUE(assets) << assets.error().what();
            auto historical = AssetWorkerTestAccess::reader_digest(**assets);
            ASSERT_TRUE(historical) << historical.error().what();
            EXPECT_EQ((*assets)->digest(), *historical);
            if (directoryDigest)
                EXPECT_EQ((*assets)->digest(), *directoryDigest);
            else
                directoryDigest = (*assets)->digest();
            auto generated = (*assets)->json("/memory.json");
            ASSERT_TRUE(generated);
            EXPECT_EQ(*generated, Json(JsonObject{{"generated", true}}));
            auto patched = (*assets)->json("/mixed.json");
            ASSERT_TRUE(patched);
            EXPECT_EQ(*patched, Json(JsonObject{{"original", true}, {"patched", true}}));
        }
    });

const GameTestRegistration DIGEST_IGNORE_PATTERN_ORDER(
    "AssetsTest", "DigestIgnoreCompilesOnlyReachedCaseInsensitivePartialPatterns",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        ASSERT_TRUE(
            File::write_file(String("[]"), File::relative_to(*directory, "preload.config")));
        ASSERT_TRUE(File::write_file(String("hello"), File::relative_to(*directory, "mixed.txt")));
        Assets::Settings settings{};
        settings.workerPoolSize = 1;
        settings.digestIgnore = {"IXE", "LOAD", "[", "("};
        auto build = [&] {
            return Assets::create(fixture.root().logger(), fixture.root().random(),
                                  fixture.root().log_map(), settings, {*directory});
        };
        {
            auto assets = build();
            ASSERT_TRUE(assets) << assets.error().what();
            EXPECT_EQ((*assets)->digest(), Sha256Hasher{}.compute());
        }

        // Only the new final path reaches an invalid pattern. Report the first one.
        ASSERT_TRUE(File::write_file(String("extra"), File::relative_to(*directory, "zzz.txt")));
        auto rejected = build();
        ASSERT_FALSE(rejected);
        auto firstError = String("/zzz.txt").regex_match("[", false, false);
        ASSERT_FALSE(firstError);
        EXPECT_TRUE(rejected.error().is<StringException>());
        EXPECT_EQ(rejected.error().what(), firstError.error().what());

        settings.digestIgnore = {"IXE", "LOAD"};
        auto assets = build();
        ASSERT_TRUE(assets) << assets.error().what();
        auto historical = AssetWorkerTestAccess::reader_digest(**assets);
        ASSERT_TRUE(historical) << historical.error().what();
        EXPECT_EQ((*assets)->digest(), *historical);
        EXPECT_NE((*assets)->digest(), Sha256Hasher{}.compute());
    });

const GameTestRegistration ASSET_BATCH_DIGEST_PATCH_PROVIDERS(
    "AssetsTest", "BatchDigestMatchesReaderOracleWithInlineAndMemoryPatchProviders",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto original = File::relative_to(*directory, "original");
        auto patches = File::relative_to(*directory, "patches");
        ASSERT_TRUE(File::create_directory(original));
        ASSERT_TRUE(File::create_directory(patches));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(original, "preload.config")));
        ASSERT_TRUE(File::write_file(String(R"({"original":true})"),
                                     File::relative_to(original, "target.json")));
        ASSERT_TRUE(File::write_file(String(R"({"scripts":{"postLoad":["/generated.lua"]}})"),
                                     File::relative_to(original, "_metadata")));
        ASSERT_TRUE(File::write_file(String(R"lua(
assets.add('/memory.json', {generated = true})
assets.add('/target.json.patch', '[{"op":"add","path":"/memory","value":9}]')
)lua"),
                                     File::relative_to(original, "generated.lua")));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"paths":["/target.json"],"patches":[[{"op":"add","path":"/inline","value":7}]]}])"),
            File::relative_to(patches, "inline.patchlist")));
        auto originalSource = DirectoryAssetSource::create(fixture.root().logger(), original);
        auto patchSource = DirectoryAssetSource::create(fixture.root().logger(), patches);
        ASSERT_TRUE(originalSource);
        ASSERT_TRUE(patchSource);
        auto packed = File::relative_to(*directory, "original.pak");
        auto packedPatches = File::relative_to(*directory, "patches.pak");
        ASSERT_TRUE(PackedAssetSource::build(**originalSource, packed));
        ASSERT_TRUE(PackedAssetSource::build(**patchSource, packedPatches));
        std::optional<ByteArray> directoryDigest;
        for (auto const& [sourcePath, patchPath] :
             std::array{std::pair{original, patches}, std::pair{packed, packedPatches}}) {
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {sourcePath, patchPath});
            ASSERT_TRUE(assets) << assets.error().what();
            auto oracle = AssetWorkerTestAccess::reader_digest(**assets);
            ASSERT_TRUE(oracle) << oracle.error().what();
            EXPECT_EQ((*assets)->digest(), *oracle);
            if (directoryDigest)
                EXPECT_EQ((*assets)->digest(), *directoryDigest);
            else
                directoryDigest = (*assets)->digest();
            auto target = (*assets)->json("/target.json");
            ASSERT_TRUE(target) << target.error().what();
            EXPECT_EQ(*target, Json(JsonObject{{"original", true}, {"inline", 7}, {"memory", 9}}));
            auto memory = (*assets)->json("/memory.json");
            ASSERT_TRUE(memory);
            EXPECT_EQ(*memory, Json(JsonObject{{"generated", true}}));
        }
    });

const GameTestRegistration ASSET_BATCH_DIGEST_ERROR_ORDER(
    "AssetsTest", "BatchDigestRetainsGlobalFirstErrorAcrossInterleavedProvidersAndPatches",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        using Index = StringMap<std::pair<std::uint64_t, std::uint64_t>>;
        auto writePacked = [](String const& path,
                              Index const& index) -> std::expected<void, StarException> {
            DataStreamBuffer bytes;
            if (auto result = bytes.write_data(std::span("SBAsset6", 8)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(std::uint64_t(18)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write_data(std::span("[]", 2)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write_data(std::span("INDEX", 5)); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(JsonObject{}); !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = bytes.write(index); !result)
                return std::unexpected(std::move(result.error()));
            return File::write_file(bytes.data(), path);
        };
        auto valid = std::pair<std::uint64_t, std::uint64_t>{16, 2};
        auto invalid =
            std::pair<std::uint64_t, std::uint64_t>{16, std::numeric_limits<std::uint64_t>::max()};
        for (unsigned scenario = 0; scenario != 3; ++scenario) {
            SCOPED_TRACE(scenario);
            auto firstPath = File::relative_to(*directory, "first.pak");
            auto secondPath = File::relative_to(*directory, "second.pak");
            Index first{{"/a.json", scenario == 1 ? invalid : valid},
                        {"/preload.config", valid},
                        {"/z.json", invalid}};
            Index second{{"/b.json", invalid}};
            if (scenario != 2)
                second["/a.json.patch"] = invalid;
            ASSERT_TRUE(writePacked(firstPath, first));
            ASSERT_TRUE(writePacked(secondPath, second));
            auto firstSource = PackedAssetSource::create(firstPath);
            auto secondSource = PackedAssetSource::create(secondPath);
            ASSERT_TRUE(firstSource);
            ASSERT_TRUE(secondSource);
            // Source A is visited first and contains a later failure (/z.json).
            // The first global failure is instead A's base, B's patch, or B's base.
            auto expectedError =
                scenario == 1
                    ? (*firstSource)->file_size("/a.json")
                    : (*secondSource)
                          ->file_size(scenario == 0 ? String("/a.json.patch") : String("/b.json"));
            ASSERT_FALSE(expectedError);
            Assets::Settings settings{};
            settings.workerPoolSize = 1;
            auto assets =
                Assets::create(fixture.root().logger(), fixture.root().random(),
                               fixture.root().log_map(), settings, {firstPath, secondPath});
            ASSERT_FALSE(assets);
            EXPECT_EQ(assets.error().what(), expectedError.error().what());
        }
    });
