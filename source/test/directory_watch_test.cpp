import std;
import star.directory_watch;
import star.file;
import star.format;
import star.list;
import star.random;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

namespace {

class DirectoryWatchTest : public testing::Test {
protected:
    void SetUp() override {
        auto random = RandomService::create();
        ASSERT_TRUE(random) << random.error().what();
        auto directory = File::temporary_directory(**random);
        ASSERT_TRUE(directory) << directory.error().what();
        temporary_ = std::move(*directory);
        auto absolute = File::full_path(temporary_);
        ASSERT_TRUE(absolute) << absolute.error().what();
        auto bytes = std::move(*absolute).utf8();
        std::replace(bytes.begin(), bytes.end(), '\\', '/');
        root = String(std::move(bytes));
    }

    void TearDown() override {
        if (!temporary_.empty())
            EXPECT_TRUE(File::remove_all(temporary_));
    }

    // Native notification boundaries need not coincide with the write calls.
    // Check uniqueness within each batch, and coverage across all batches.
    static void expect_files(DirectoryWatch& watch, StringList const& paths) {
        using Clock = std::chrono::steady_clock;
        auto deadline = Clock::now() + std::chrono::seconds(2);
        std::set<std::string> seen;
        do {
            auto changes = watch.collect();
            ASSERT_TRUE(changes) << changes.error().what();
            ASSERT_FALSE(changes->rescan);
            auto const& files = changes->files;
            for (auto const& file : files) {
                EXPECT_EQ(std::count(files.begin(), files.end(), file), 1) << file.utf8();
                ASSERT_NE(std::find(paths.begin(), paths.end(), file), paths.end()) << file.utf8();
                seen.insert(file.utf8());
            }
            if (seen.size() == paths.size())
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (Clock::now() < deadline);
        FAIL() << "Missing file notifications, received " << seen.size() << " of " << paths.size();
    }

    static void expect_rescan(DirectoryWatch& watch) {
        using Clock = std::chrono::steady_clock;
        auto deadline = Clock::now() + std::chrono::seconds(2);
        do {
            auto changes = watch.collect();
            ASSERT_TRUE(changes) << changes.error().what();
            if (changes->rescan) {
                EXPECT_TRUE(changes->files.empty());
                auto stale = watch.collect();
                ASSERT_TRUE(stale);
                EXPECT_TRUE(stale->rescan);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (Clock::now() < deadline);
        FAIL() << "Watch failed to report lost coverage";
    }

    String root;
private:
    String temporary_;
};

TEST_F(DirectoryWatchTest, CoalescesRecursiveAddWriteAndDeleteAcrossOverlappingRoots) {
    auto nested = root + "/子目录";
    ASSERT_TRUE(File::create_directory(nested));
    auto created = nested + "/新文件.json";
    auto changed = nested + "/changed";
    auto removed = root + "/removed";
    ASSERT_TRUE(File::write_file(String("original"), changed));
    ASSERT_TRUE(File::write_file(String("delete"), removed));
    auto watch = DirectoryWatch::create({nested, root, nested, changed});
    ASSERT_TRUE(watch) << watch.error().what();
    auto idle = (*watch)->collect();
    ASSERT_TRUE(idle);
    EXPECT_FALSE(idle->rescan);
    EXPECT_TRUE(idle->files.empty());

    ASSERT_TRUE(File::write_file(String("one"), changed));
    ASSERT_TRUE(File::write_file(String("created"), created));
    ASSERT_TRUE(File::write_file(String("two"), changed));
    ASSERT_TRUE(File::remove(removed));
    std::jthread consumer([&] { expect_files(**watch, {created, changed, removed}); });
}

TEST_F(DirectoryWatchTest, ReestablishesCoverageAfterSubtreeCreationAndRename) {
    auto watch = DirectoryWatch::create({root});
    ASSERT_TRUE(watch) << watch.error().what();
    auto folder = root + "/new";
    auto path = folder + "/data";
    ASSERT_TRUE(File::create_directory(folder));
    ASSERT_TRUE(File::write_file(String("initial"), path));
    expect_rescan(**watch);

    watch = DirectoryWatch::create({root});
    ASSERT_TRUE(watch) << watch.error().what();
    ASSERT_TRUE(File::write_file(String("edited"), path));
    expect_files(**watch, {path});
    auto renamed = folder + "/replacement";
    ASSERT_TRUE(File::rename(path, renamed));
    expect_rescan(**watch);

    watch = DirectoryWatch::create({root});
    ASSERT_TRUE(watch) << watch.error().what();
    ASSERT_TRUE(File::remove(renamed));
    expect_files(**watch, {renamed});
}

TEST_F(DirectoryWatchTest, PackNamesSurviveReplacementAndIgnoreParentChurn) {
    auto first = root + "/first.pak";
    auto second = root + "/second.pak";
    ASSERT_TRUE(File::write_file(String("first"), first));
    ASSERT_TRUE(File::write_file(String("second"), second));
    auto watch = DirectoryWatch::create({first, second, first});
    ASSERT_TRUE(watch) << watch.error().what();

    ASSERT_TRUE(File::create_directory(root + "/unrelated"));
    ASSERT_TRUE(File::write_file(String("ignore"), root + "/unrelated/first.pak"));
    ASSERT_TRUE(File::write_file(String("ignore"), root + "/other.pak"));
    ASSERT_TRUE(File::rename(root + "/other.pak", root + "/renamed.pak"));
    auto stage = root + "/next";
    ASSERT_TRUE(File::write_file(String("replacement"), stage));
    ASSERT_TRUE(File::rename(stage, first));
    ASSERT_TRUE(File::remove(second));
    expect_files(**watch, {first, second});

    ASSERT_TRUE(File::write_file(String("back"), second));
    expect_files(**watch, {second});
}

TEST_F(DirectoryWatchTest, RejectsIncompleteRootsRatherThanWatchingOnlyTheRest) {
    EXPECT_FALSE(DirectoryWatch::create({root, root + "/missing"}));
    EXPECT_FALSE(DirectoryWatch::create({"."}));
}

#ifndef STAR_SYSTEM_FAMILY_WINDOWS
TEST_F(DirectoryWatchTest, RejectsSymlinkBlindSpotsAtSetupAndAfterArming) {
    auto tree = root + "/tree";
    auto external = root + "/external";
    auto alias = tree + "/link";
    ASSERT_TRUE(File::create_directory(tree));
    ASSERT_TRUE(File::create_directory(external));
    ASSERT_TRUE(File::write_file(String("external"), external + "/content.pak"));
    auto watch = DirectoryWatch::create({tree});
    ASSERT_TRUE(watch) << watch.error().what();
    std::error_code error;
    std::filesystem::create_directory_symlink(external.utf8(), alias.utf8(), error);
    ASSERT_FALSE(error) << error.message();
    expect_rescan(**watch);
    EXPECT_FALSE(DirectoryWatch::create({tree}));
    EXPECT_FALSE(DirectoryWatch::create({alias}));
    EXPECT_FALSE(DirectoryWatch::create({alias + "/content.pak"}));
    EXPECT_TRUE(DirectoryWatch::create({external + "/content.pak"}));
}
#endif

}  // namespace
