#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.execution;
import star.content_runtime;
import star.file;
import star.format;
import star.game_test;
import star.list;
import star.logging;
import star.resource_graph;
import star.resource_loader;
import star.root;
import star.string;
import star.task;
import star.tech_database;

using namespace Star;

namespace {
using Key = ResourceKey;
using Status = ResourceLoadStatus;

Root::Settings isolated_settings(GameTest& fixture, String const& directory) {
    auto settings = fixture.root_settings();
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return settings;
}

void with_private_assets(GameTest& fixture, auto exercise) {
    auto directory = File::temporary_directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto settings = isolated_settings(fixture, *directory);
    auto source = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(source));
    ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
    settings.assetDirectories.clear();
    settings.assetSources = {source};
    auto root = Root::create(std::move(settings));
    ASSERT_TRUE(root) << root.error().what();
    exercise(**root, source);
}

const GameTestRegistration LOAD_GRAPH(
    "ResourceLoader", "RealCatalogsRespectReadinessAndCriticalPath", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto root = Root::create(isolated_settings(fixture, *directory));
        ASSERT_TRUE(root) << root.error().what();
        Root::Loading loading(**root);
        auto result = loading.finish();
        ASSERT_TRUE(result) << result.error().what();
        ASSERT_TRUE(loading.done());
        auto published = loading.report();
        ASSERT_TRUE(published);
        auto const& report = published->get();
        ResourceMask predecessor = 0;
        std::chrono::nanoseconds pathBuild{};
        for (auto key : RESOURCE_ORDER) {
            auto const& descriptor = RESOURCE_DESCRIPTORS[resource_index(key)];
            auto const& record = report[key];
            ASSERT_EQ(record.status, Status::Loaded) << descriptor.name;
            EXPECT_LE(record.ready + record.wait + record.build, report.elapsed);
            for (auto deps = descriptor.dependencies; deps; deps &= deps - 1) {
                auto const& dependency = report.records[std::countr_zero(deps)];
                EXPECT_LE(dependency.ready + dependency.wait + dependency.build, record.ready)
                    << descriptor.name;
            }
            if (report.criticalPath & resource_bit(key)) {
                if (predecessor)
                    EXPECT_NE(descriptor.dependencies & predecessor, 0u);
                else
                    EXPECT_EQ(descriptor.dependencies, 0u);
                predecessor = resource_bit(key);
                pathBuild += record.build;
            }
        }
        EXPECT_NE(predecessor, 0u);
        EXPECT_EQ(pathBuild, report.criticalBuild);
        EXPECT_GE(pathBuild, report[Key::Configuration].build + report[Key::Assets].build +
                                 report[Key::ParticleDatabase].build +
                                 report[Key::MaterialDatabase].build +
                                 report[Key::LiquidsDatabase].build);
        loading.request_stop();
        EXPECT_TRUE(loading.finish());
    });

const GameTestRegistration LOAD_FAILURE(
    "ResourceLoader", "FailuresBlockDependentsButNotIndependentCatalogs", [](GameTest& fixture) {
        with_private_assets(fixture, [](Root& root, String const& source) {
            ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(source, "bad.particle")));
            ASSERT_TRUE(File::write_file(String("{}"), File::relative_to(source, "bad.tech")));
            Root::Loading loading(root);
            auto result = loading.finish();
            ASSERT_FALSE(result);
            auto published = loading.report();
            ASSERT_TRUE(published);
            auto const& report = published->get();
            EXPECT_EQ(report[Key::DanceDatabase].status, Status::Loaded);
            auto const& tech = report[Key::TechDatabase];
            ASSERT_TRUE(tech.failure);
            EXPECT_TRUE(tech.failure->is<TechDatabaseException>());
            EXPECT_EQ(tech.failure->diagnostic_summary()->asset, "/bad.tech");
            EXPECT_EQ(report[Key::ParticleDatabase].status, Status::Failed);
            auto const& material = report[Key::MaterialDatabase];
            EXPECT_EQ(material.status, Status::Blocked);
            EXPECT_NE(material.blockedBy & resource_bit(Key::ParticleDatabase), 0u);
            auto const& liquids = report[Key::LiquidsDatabase];
            EXPECT_EQ(liquids.status, Status::Blocked);
            EXPECT_NE(liquids.blockedBy & resource_bit(Key::MaterialDatabase), 0u);
            for (auto key : RESOURCE_ORDER) {
                if (auto const& failure = report[key].failure) {
                    EXPECT_EQ(result.error().what(), failure->what());
                    break;
                }
            }
        });
    });

struct LoadGate final : LogSink {
    std::binary_semaphore entered{0};
    std::binary_semaphore resume{0};
    bool armed = true;

    std::expected<void, StarException> log(std::string_view, LogLevel) override {
        if (std::exchange(armed, false)) {
            entered.release();
            if (!resume.try_acquire_for(std::chrono::seconds(10)))
                return std::unexpected(StarException("Asset load gate was not released"));
        }
        return {};
    }
};

const GameTestRegistration
    LOAD_CANCEL("ResourceLoader", "StopDrainsActiveLoadAndSkipsNewWork", [](GameTest& fixture) {
        with_private_assets(fixture, [](Root& root, String const&) {
            // Warm Configuration so that the first diagnostic is inside Assets.
            ASSERT_TRUE(root.configuration());
            auto gate = std::make_shared<LoadGate>();
            gate->set_level(LogLevel::Info);
            root.logger().add_sink(gate);
            Root::Loading loading(root);
            auto resume = make_scope_exit([&] { gate->resume.release(); });
            ASSERT_TRUE(gate->entered.try_acquire_for(std::chrono::seconds(10)));
            loading.request_stop();
            EXPECT_FALSE(loading.done());
            EXPECT_FALSE(loading.report());
            gate->resume.release();
            resume.release();
            EXPECT_FALSE(loading.finish());
            auto published = loading.report();
            ASSERT_TRUE(published);
            auto const& report = published->get();
            EXPECT_EQ(report[Key::Assets].status, Status::Loaded);
            EXPECT_EQ(report[Key::MaterialDatabase].status, Status::Skipped);
            EXPECT_EQ(report[Key::TechDatabase].status, Status::Skipped);
            EXPECT_TRUE(root.assets());
        });
    });

const GameTestRegistration
    LOAD_REJECTED("ResourceLoader", "ClosedScopeCompletesInlineAsStopped", [](GameTest& fixture) {
        ExecutionRuntime runtime("Closed resource load", 1);
        auto worker = runtime.scheduler();
        ASSERT_TRUE(worker);
        ExecutionScope scope(*worker);
        ResourceLoadReport report;
        auto load = load_resources(scope, {fixture.root().content().capture()}, report);
        ASSERT_TRUE(scope.join());
        TaskFuture result(std::move(load));
        ASSERT_TRUE(result.done());
        EXPECT_FALSE(result.get());
        EXPECT_EQ(report[Key::Configuration].status, Status::Stopped);
        EXPECT_EQ(report[Key::Assets].status, Status::Skipped);
        EXPECT_EQ(report.criticalPath, 0u);
    });
}  // namespace
