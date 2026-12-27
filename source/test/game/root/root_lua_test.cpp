import std;
import star.json;
import star.ordered_map;
import star.thread;
import star.io_device;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.image;
import star.logging;
import star.listener;
import star.path_embed;
import star.format;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.tenant_database;
import star.content_runtime;
import star.algorithm;
import star.file;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.random;
import star.string;
import star.game_types;
import star.map;
import star.vector;
import star.networked_animator;
import star.set;
import star.player;
import star.player_types;
import star.damage;
import star.damage_types;
import star.lua_game_converters;
import star.curve25519;
import star.casting;
import star.entity;
import star.net_packets;
import star.test_universe;
import star.universe_client;
import star.uuid;
import star.world_client;
import star.warping;
import star.data_stream_devices;
import star.byte_array;
import star.data_stream_extra;
import star.encode;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration LUA_RECENT_FAULTS("RootTest", "LuaRecentFaults", [](GameTest& fixture) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto settings = private_root_settings(fixture.root_settings(), *directory);
    String const sprite =
        "/objects/protectorate/objects/protectoratetentacle2/protectoratetentacle2.png";
    settings.assetsSettings.missingImage = sprite;
    auto owned = Root::create(std::move(settings));
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto sink =
        FileLogSink::create(File::relative_to(*directory, "faults.log"), LogLevel::Warn, true);
    ASSERT_TRUE(sink) << sink.error().what();
    root.logger().add_sink(*sink);
    auto lua = isolation_lua(root);
    ASSERT_TRUE(lua) << lua.error().what();
    auto context = (*lua)->create_context(StringList{});
    ASSERT_TRUE(context) << context.error().what();
    auto& logger = root.logger();
    logger.reset_exception_repeats();
    ASSERT_EQ(context->eval<int>("#root.recentFaults()"), 0);

    ExceptionSummary image;
    image.operation = "replace";
    image.reason = "Invalid hex digit in color '5e270f.7'";
    image.asset = "/objects/tentacle.png?replace;private";
    image.referrer = "/objects/tentacle.object";
    image.assetProvider =
        "asset source '/home/private/packed.pak', friendlyName 'Base', name 'base'";
    image.render =
        std::make_shared<ExceptionSummary::RenderDetail>("object", 5823, "Slave", 1879048204u,
                                                         "Player", "", "", "");
    auto error = StarException("hidden").with_summary(std::move(image));
    FaultCircuit circuit;
    for (unsigned i = 0; i < 3; ++i)
        ASSERT_TRUE(circuit.failure(logger, "load image", error, LogLevel::Error));

    ExceptionSummary script;
    script.reason = "/scripts/bad.lua:11: ^red;bad value at /home/private\ntrace";
    script.locations.push_back({"/scripts/bad.lua", 11, "asset source '/private', name 'Test'"});
    auto owner = std::make_shared<ExceptionSummary::EntityDetail>();
    owner->type = "npc";
    owner->id = -42;
    owner->position = std::array{3.5f, -2.0f};
    owner->uniqueId = "private";
    script.entity = std::move(owner);
    ASSERT_TRUE(
        logger.warn_exception("update", StarException("hidden").with_summary(std::move(script))));
    auto checked = context->eval(R"LUA(
            assert(#root.recentFaults(-1) == 0 and #root.recentFaults(0) == 0)
            local first = root.recentFaults(1)
            assert(#first == 1 and first[1].level == "Warn")
            local a = first[1]
            assert(a.entity.id == -42 and a.entity.type == "npc" and a.render == nil)
            assert(a.entity.position[1] == 3.5 and a.entity.position[2] == -2)
            assert(a.entity.uniqueId == nil and a.reason == "bad value at ...")
            assert(a.locations[1].source == "bad.lua" and a.locations[1].line == 11)
            assert(a.locations[1].provider == "Test")
            local rows = root.recentFaults(1000)
            assert(#rows == 2 and rows[1].id == a.id and rows[2].id ~= a.id)
            local b = rows[2]
            assert(b.operation == "replace" and b.reason == "Invalid hex digit in color '5e270f.7'")
            assert(b.count == 3 and b.trips == 1 and b.level == "Error")
            assert(b.asset == "/objects/tentacle.png" and b.assetProvider == "Base")
            assert(b.referrer == "/objects/tentacle.object" and b.entity == nil)
            assert(b.render.id == 5823 and b.render.type == "object" and b.render.mode == "Slave")
            assert(b.render.layer == 1879048204 and b.render.layerName == "Player")
            b.render.id = 1
            assert(root.recentFaults()[2].render.id == 5823)
        )LUA");
    ASSERT_TRUE(checked) << checked.error().what();
    logger.reset_exception_repeats();
    EXPECT_EQ(context->eval<int>("#root.recentFaults()"), 0);

    // Distinct malformed directives on one replica share an entity, not a fault ID.
    auto assets = root.assets();
    ASSERT_TRUE(assets);
    {
        AssetRenderScope scope(AssetRenderContext{.part = {},
                                                  .type = "object",
                                                  .id = 5823,
                                                  .master = false,
                                                  .layer = 1879048204u,
                                                  .layerName = "Player"});
        for (int digit : {7, 8, 0, 4, 3}) {
            auto path = sprite + String(Star::format("?replace;110=5e270f.{}", digit));
            auto fallback = (*assets)->image(path);
            ASSERT_TRUE(fallback) << fallback.error().what();
        }
    }
    auto observed = context->eval(R"LUA(
        local seen = {}
        for _, row in ipairs(root.recentFaults()) do
          if row.render and row.render.id == 5823 then
            assert(row.render.mode == "Slave" and row.operation == "replace")
            local digit = row.reason:match("Invalid hex digit in color '5e270f%.(%d)'")
            assert(digit and not seen[digit], row.reason)
            seen[digit] = true
          end
        end
        for digit in ("78043"):gmatch(".") do assert(seen[digit], digit) end
    )LUA");
    ASSERT_TRUE(observed) << observed.error().what();
});

const GameTestRegistration SIGNED_BROADCAST_LIFECYCLE(
    "RootTest", "SignedBroadcastPublicationAndKeyReplacement", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, Vec2U(100, 100));
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto ready = (*universe)->wait_for_world_ready();
        ASSERT_TRUE(ready) << ready.error().what();
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        std::shared_ptr<Player> player;
        ASSERT_TRUE(world->for_all_entities(
            [&](std::shared_ptr<Entity> const& entity) -> std::expected<void, StarException> {
                if (auto candidate = as<Player>(entity); candidate && candidate->is_master())
                    player = std::move(candidate);
                return {};
            }));
        ASSERT_TRUE(player);
        String const property = "SecretBroadcastPublicKey";
        String const legacyTag(
            std::string("\0SE_VOICE_SIGNING_KEY", sizeof("\0SE_VOICE_SIGNING_KEY") - 1));
        auto const& key = root.identity().public_key();
        String const expectedKey(std::string(key.begin(), key.end()));
        DataStreamBuffer encodedKey;
        ASSERT_TRUE(encodedKey.write(Json(expectedKey)));
        String const expectedProperty(
            std::string(encodedKey.data().span().begin(), encodedKey.data().span().end()));
        auto expectPublished = [&] {
            auto published = player->get_secret_property_ref(property);
            ASSERT_TRUE(published);
            EXPECT_EQ(published->get(), expectedProperty);
            auto legacy = player->effects_animator()->global_tag(legacyTag);
            ASSERT_TRUE(legacy);
            EXPECT_EQ(legacy->get(), expectedKey);
        };
        ASSERT_NO_FATAL_FAILURE(expectPublished());
        ASSERT_TRUE(player->set_secret_property(property, Json()));
        player->effects_animator()->remove_global_tag(legacyTag);
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());
        ASSERT_TRUE(player->set_secret_property(property, 17));
        player->effects_animator()->set_global_tag(legacyTag, "replaced");
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());

        std::vector<std::string> received;
        world->broadcast_callback() =
            [&](std::shared_ptr<Player> source,
                StringView message) -> std::expected<bool, StarException> {
            EXPECT_EQ(source, player);
            received.emplace_back(message.utf8());
            return true;
        };
        auto clearCallback = make_scope_exit([&] { world->broadcast_callback() = {}; });
        std::string_view outbound("outbound\0payload", sizeof("outbound\0payload") - 1);
        ASSERT_TRUE(world->send_secret_broadcast(StringView(outbound), false, false));
        std::size_t outboundCount = 0;
        for (auto const& packet : world->get_outgoing_packets()) {
            auto damage = as<DamageNotificationPacket>(packet);
            if (!damage)
                continue;
            auto wire =
                damage->remoteDamageNotification.damageNotification.targetMaterialKind.utf8();
            constexpr std::string_view PREFIX("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
            if (!wire.starts_with(PREFIX))
                continue;
            ASSERT_EQ(wire.size(), PREFIX.size() + curve25519::SIGNATURE_SIZE + outbound.size());
            EXPECT_EQ(wire.substr(PREFIX.size() + curve25519::SIGNATURE_SIZE), outbound);
            auto verifier = curve25519::Verifier::create(key);
            ASSERT_TRUE(verifier);
            EXPECT_TRUE(
                verifier->verify(std::span<char const>(
                                     wire.substr(PREFIX.size(), curve25519::SIGNATURE_SIZE)),
                                 std::span<char const>(outbound)));
            ++outboundCount;
        }
        EXPECT_EQ(outboundCount, 1u);
        curve25519::SecretKey replacementSeed{};
        replacementSeed[0] = 71;
        auto replacement = curve25519::KeySet::from_seed(replacementSeed);
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto makePacket = [&](curve25519::KeySet const& signer, bool legacy) {
            std::string_view payload("signed\0payload", sizeof("signed\0payload") - 1);
            auto signature = signer.sign(std::span<char const>(payload));
            std::string wire = legacy ? std::string("data\0voice\0", sizeof("data\0voice\0") - 1)
                                      : std::string("\0Broadcast\0", sizeof("\0Broadcast\0") - 1);
            wire.append(signature.begin(), signature.end());
            wire.append(payload);
            auto packet = std::make_shared<DamageNotificationPacket>();
            packet->remoteDamageNotification.sourceEntityId = player->entity_id();
            packet->remoteDamageNotification.damageNotification.targetMaterialKind =
                String(std::move(wire));
            return packet;
        };
        for (bool legacy : {false, true}) {
            SCOPED_TRACE(legacy ? "StarExtensions" : "secret broadcast");
            auto publish = [&](String const& publicKey) -> std::expected<void, StarException> {
                if (legacy) {
                    player->effects_animator()->set_global_tag(legacyTag, publicKey);
                    return {};
                }
                return player->set_secret_property(property, publicKey);
            };
            ASSERT_TRUE(publish(expectedKey));
            auto originalPacket = makePacket(root.identity(), legacy);
            auto before = received.size();
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            ASSERT_EQ(received.size(), before + 1);
            EXPECT_EQ(received.back(),
                      legacy ? std::string("Voice\0signed\0payload",
                                           sizeof("Voice\0signed\0payload") - 1)
                             : std::string("signed\0payload", sizeof("signed\0payload") - 1));
            for (std::size_t length : {0u, 1u, 31u, 33u, 32u}) {
                ASSERT_TRUE(publish(String(std::string(length, '\0'))));
                ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
                EXPECT_EQ(received.size(), before + 1);
            }
            if (legacy) {
                player->effects_animator()->remove_global_tag(legacyTag);
            } else {
                ASSERT_TRUE(player->set_secret_property(property, Json()));
            }
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            EXPECT_EQ(received.size(), before + 1);
            auto const& replacementKey = replacement->public_key();
            ASSERT_TRUE(publish(String(std::string(replacementKey.begin(), replacementKey.end()))));
            ASSERT_TRUE(world->handle_incoming_packets({originalPacket}));
            EXPECT_EQ(received.size(), before + 1);
            ASSERT_TRUE(world->handle_incoming_packets({makePacket(*replacement, legacy)}));
            EXPECT_EQ(received.size(), before + 2);
        }
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        ASSERT_NO_FATAL_FAILURE(expectPublished());
    });

const GameTestRegistration
    LUA_CONFIGURATION_PATHS("RootTest", "LuaConfigurationPaths", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "lua-paths");
        ASSERT_TRUE(settings) << settings.error().what();
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto configuration = (*root)->configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        auto version = (*configuration)->get("configurationVersion");
        ASSERT_TRUE(version) << version.error().what();
        auto exercised = context->eval(R"LUA(
    assert(not pcall(root.getConfigurationPath, ""))
    assert(not pcall(root.getConfigurationPath, "title.multiPlayerAccount"))
    assert(not pcall(root.setConfigurationPath, "safe.luaHttp.enabled", true))
    for _, path in ipairs({"", "configurationVersion", "configurationVersion.client"}) do
      assert(not pcall(root.setConfigurationPath, path, 0))
      assert(not pcall(root.setConfigurationPath, path, nil))
    end
    local key = "configurationVersion]extra"
    root.setConfigurationPath(key, false)
    assert(root.getConfiguration(key) == false)
    root.setConfiguration(key, 0)
    assert(root.getConfigurationPath(key) == 0)
    root.setConfigurationPath(key, nil)
    assert(root.getConfiguration(key) == nil)
  )LUA");
        ASSERT_TRUE(exercised) << exercised.error().what();
        EXPECT_EQ((*configuration)->get("configurationVersion"), *version);
    });

const GameTestRegistration MOD_PUBLICATION(
    "RootTest", "ModSwitchPublishesMatchingSourcesAndPermissions", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create isolated mod switch fixture"))
            return;
        auto cleanup = make_scope_exit([&] { (void)File::remove_all(*directory); });
        auto makeMods = [&](String const& name) -> std::expected<String, StarException> {
            auto mods = File::relative_to(*directory, name);
            auto source = File::relative_to(mods, "source");
            if (auto made = File::create_directory(mods); !made)
                return std::unexpected(std::move(made.error()));
            if (auto made = File::create_directory(source); !made)
                return std::unexpected(std::move(made.error()));
            auto metadata = Json(JsonObject{{"name", name}}).repr();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            if (auto saved = File::write_file(*metadata, File::relative_to(source, "_metadata"));
                !saved)
                return std::unexpected(std::move(saved.error()));
            if (auto saved =
                    File::write_file(String("[]"), File::relative_to(source, "preload.config"));
                !saved)
                return std::unexpected(std::move(saved.error()));
            return mods;
        };
        auto first = makeMods("first");
        auto second = makeMods("second");
        if (!fixture.check(first && second, "write two real mod sources"))
            return;
        auto settings = fixture.root_settings();
        settings.assetDirectories.clear();
        settings.assetSources.clear();
        settings.storageDirectory = File::relative_to(*directory, "storage");
        settings.runtimeConfigFile = {};
        settings.logDirectory = {};
        settings.logFile = {};
        settings.assetsSettings.allowRemoteAssets = true;
        auto defaults = settings.defaultConfiguration.set_path("safe.allowRemoteAssets", true);
        if (!fixture.check(bool(defaults), "install initial asset policy"))
            return;
        settings.defaultConfiguration = std::move(*defaults);
        auto created = Root::create(std::move(settings));
        if (!fixture.check(bool(created), "create isolated root"))
            return;
        auto& root = **created;
        std::string encoded = "/opensb_data;bin;";
        if (!fixture.check(bool(append_embedded_data(encoded, std::span(std::string_view("probe")),
                                                     EmbeddedCompressionMethod::None)),
                           "encode permission probe"))
            return;
        String const path(std::move(encoded));
        String const firstName = "first", secondName = "second";
        auto matches = [&](Assets const& assets, bool newGeneration) {
            auto data = assets.bytes(path, true);
            return assets.asset_source_path_for_name(newGeneration ? secondName : firstName)
                       .has_value() &&
                   !assets.asset_source_path_for_name(newGeneration ? firstName : secondName) &&
                   (newGeneration ? data && **data == ByteArray::from_string("probe")
                                  : !data && std::string_view(data.error().what())
                                                 .contains("safe.allowRemoteAssets"));
        };
        if (!fixture.check(bool(root.load_mods({*first}, false)), "stage first directory"))
            return;
        auto config = root.configuration();
        if (!fixture.check(config && (*config)->set_path("safe.allowRemoteAssets", false),
                           "deny old-generation probe"))
            return;
        auto held = root.assets();
        if (!fixture.check(held && matches(**held, false), "first source denies embedded data"))
            return;
        auto deferred = root.load_mods({*second}, false);
        auto same = root.assets();
        if (!fixture.check(deferred && same && *same == *held,
                           "staging alone keeps the published assets"))
            return;
        // A racing reader may get either complete generation, never a mixed one.
        auto listener =
            std::make_shared<CallbackListener>([&]() -> std::expected<void, StarException> {
                auto loaded = root.assets();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                if (!matches(**loaded, true))
                    return std::unexpected(
                        StarException("Listener observed stale assets or permissions"));
                return root.load_mods({*first}, false);
            });
        auto subscription = root.subscribe_reload(listener);
        std::barrier start(2);
        auto reader = std::async(std::launch::async, [&] {
            start.arrive_and_wait();
            return root.assets();
        });
        start.arrive_and_wait();
        auto switched = root.load_mods({*second});
        auto observed = reader.get();
        if (!fixture.check(bool(switched), switched ? "switch mods" : switched.error().what()))
            return;
        auto current = root.assets();
        if (!fixture.check(observed && (matches(**observed, false) || matches(**observed, true)) &&
                               current && matches(**current, true) && matches(**held, false),
                           "reader and retained owners see coherent generations"))
            return;
        subscription.disconnect();
        if (!fixture.check(bool(root.reload()), "apply directories staged by listener"))
            return;
        auto next = root.assets();
        fixture.check(next && (*next)->asset_source_path_for_name("first") &&
                          (*next)->bytes(path, true),
                      "listener can stage directories without changing the active generation");
    });

const GameTestRegistration MOD_STORAGE_METADATA_RELOAD(
    "RootTest", "ModStorageMetadataReloadKeepsSourceIdentity", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto mods = File::relative_to(*directory, "mods");
        auto source = File::relative_to(mods, "source");
        auto metadata = File::relative_to(source, "_metadata");
        ASSERT_TRUE(File::create_directory(mods));
        ASSERT_TRUE(File::create_directory(source));
        ASSERT_TRUE(File::write_file(String(R"({"name":"OriginalOwner"})"), metadata));
        ASSERT_TRUE(File::write_file(String("[]"), File::relative_to(source, "preload.config")));
        auto settings = private_root_settings(fixture.root_settings(), *directory);
        settings.assetDirectories = {mods};
        settings.assetSources.clear();
        auto root = Root::create(std::move(settings));
        ASSERT_TRUE(root) << root.error().what();
        auto oldAssets = (*root)->assets();
        ASSERT_TRUE(oldAssets) << oldAssets.error().what();
        auto oldPath = (*oldAssets)->asset_source_path_for_name("OriginalOwner");
        ASSERT_TRUE(oldPath);
        EXPECT_EQ(oldPath->get(), source);
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("originalowner"));
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("source"));
        auto oldId = (*root)->mod_storage_id(**oldAssets, oldPath->get());
        ASSERT_TRUE(oldId) << oldId.error().what();
        EXPECT_EQ(oldId->get(), "OriginalOwner");

        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        ASSERT_TRUE(context->eval<void>("root.setModStorage('value', 42, 'OriginalOwner')"));
        ASSERT_TRUE(File::write_file(String(R"({"name":"RenamedOwner"})"), metadata));
        ASSERT_TRUE((*root)->hot_reload());
        EXPECT_FALSE((*oldAssets)->asset_source_path_for_name("RenamedOwner"));
        EXPECT_EQ(context->eval<int>("root.getModStorage('value', 'RenamedOwner')"), 42);

        auto otherSource = File::relative_to(mods, "other-source");
        ASSERT_TRUE(File::create_directory(otherSource));
        ASSERT_TRUE(File::write_file(String(R"({"name":"SeparateOwner"})"),
                                     File::relative_to(otherSource, "_metadata")));
        ASSERT_TRUE((*root)->reload());
        auto newAssets = (*root)->assets();
        ASSERT_TRUE(newAssets) << newAssets.error().what();
        EXPECT_FALSE((*newAssets)->asset_source_path_for_name("OriginalOwner"));
        auto newPath = (*newAssets)->asset_source_path_for_name("RenamedOwner");
        ASSERT_TRUE(newPath);
        EXPECT_EQ(newPath->get(), source);
        auto otherId = (*root)->mod_storage_id(**newAssets, otherSource);
        ASSERT_TRUE(otherId) << otherId.error().what();
        EXPECT_EQ(otherId->get(), "SeparateOwner");
        auto newId = (*root)->mod_storage_id(**newAssets, newPath->get());
        ASSERT_TRUE(newId) << newId.error().what();
        EXPECT_EQ(std::addressof(oldId->get()), std::addressof(newId->get()));
        EXPECT_EQ(oldPath->get(), source);
        EXPECT_TRUE((*oldAssets)->asset_source_path_for_name("OriginalOwner"));
        EXPECT_EQ(context->eval<int>("root.getModStorage('value', 'RenamedOwner')"), 42);
        auto rejected = context->eval<Json>("root.getModStorage('value', 'OriginalOwner')");
        ASSERT_FALSE(rejected);
        EXPECT_NE(std::string_view(rejected.error().what())
                      .find("no loaded mod is named 'OriginalOwner'"),
                  std::string_view::npos);
    });

const GameTestRegistration
    STRICT_LUA_TAGS("RootTest", "StrictLuaTagFormatting", [](GameTest& fixture) {
        auto lua = isolation_lua(fixture.root(), true);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto result = context->eval<Json>(R"LUA(
    local rejected = {}
    for i, text in ipairs({"<missing>", "<>", "<worldName"}) do
      rejected[i] = not pcall(sb.formatTags, text, {worldName = "日"})
    end
    return {
      text = sb.formatTags("<<worldName> <worldName> {not:std-format}",
        {worldName = "日%<literal>"}),
      binary = sb.formatTags("a\0<x>b", {x = "z\0q"}),
      rejected = rejected,
      recovered = sb.formatTags("<worldName>", {worldName = "again"})
    }
  )LUA");
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(result->get<String>("text"), String("<worldName> 日%<literal> {not:std-format}"));
        EXPECT_EQ(result->get<String>("binary"), String(std::string("a\0z\0qb", 6)));
        EXPECT_EQ(result->get("rejected"), Json(JsonArray{true, true, true}));
        EXPECT_EQ(result->get<String>("recovered"), String("again"));
    });

std::expected<std::unique_ptr<Root>, StarException>
make_tenant_test_root(GameTest& fixture, String const& directory,
                      std::initializer_list<std::pair<String, String>> definitions) {
    auto settings = isolation_settings(fixture.root_settings(), directory, "tenant-catalog");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    auto overlay = File::relative_to(directory, "assets");
    settings->assetDirectories.clear();
    settings->assetSources = {overlay};
    if (auto written = write_test_assets(overlay, {{"preload.config", "[]"}}); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = write_test_assets(overlay, definitions); !written)
        return std::unexpected(std::move(written.error()));
    return Root::create(std::move(*settings));
}

const GameTestRegistration TENANT_LUA_CONFIGS(
    "TenantDatabaseTest", "LuaReturnsOriginalConfigsInTenantNameOrder", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        String const original(R"JSON({
          "name": "z-furnished",
          "priority": 2,
          "colonyTagCriteria": {"furniture": 2, "optional": 0},
          "tenants": [
            {"spawn": "npc", "type": "villager", "species": "human", "level": 1.5,
             "overrides": {"customName": "Luna"}, "customSpawnField": true},
            {"spawn": "npc", "type": "villager", "species": ["avian", "floran"]},
            {"spawn": "monster", "type": "poptop", "level": 2, "overrides": null}
          ],
          "rent": null,
          "custom": {"flags": [true, null, false], "labels": [], "options": {}}
        })JSON");
        auto root = make_tenant_test_root(fixture, *directory,
                                          {
                                              {"a-furnished.tenant", original},
                                              {"z-zero.tenant", R"JSON({
                  "name": "a-zero", "priority": 1, "colonyTagCriteria": {"optional": 0},
                  "tenants": [], "rent": {"periodRange": [10, 20], "pool": "fixture"}
                })JSON"},
                                              {"duplicate-a.tenant", R"JSON({
                  "name": "m-duplicate", "priority": 3, "colonyTagCriteria": {"furniture": 2},
                  "tenants": [], "provider": "a"
                })JSON"},
                                              {"duplicate-b.tenant", R"JSON({
                  "name": "m-duplicate", "priority": 3, "colonyTagCriteria": {"furniture": 2},
                  "tenants": [], "provider": "b"
                })JSON"},
                                          });
        ASSERT_TRUE(root) << root.error().what();
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto files = (*assets)->scan_extension("tenant");
        ASSERT_TRUE(files) << files.error().what();
        ASSERT_EQ(files->get().size(), 4u);
        // Duplicate precedence follows the extension index, not alphabetical filenames.
        auto firstDuplicate = std::ranges::find_if(files->get(), [](auto const& file) {
            return file.string() == "/duplicate-a.tenant" || file.string() == "/duplicate-b.tenant";
        });
        ASSERT_TRUE(firstDuplicate != files->get().end());
        String const provider =
            firstDuplicate->string() == "/duplicate-a.tenant" ? String("a") : String("b");
        auto lua = isolation_lua(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto configs = context->eval<Json>(R"LUA(
    local function expectNames(tags, ...)
      local names = {...}
      local matches = root.getMatchingTenants(tags)
      assert(#matches == #names, "unexpected tenant count")
      for index, name in ipairs(names) do
        assert(matches[index].name == name, "unexpected tenant at index " .. index)
      end
      return matches
    end
    expectNames({}, "a-zero")
    expectNames({optional = 0, furniture = 0}, "a-zero")
    expectNames({furniture = 1}, "a-zero")
    expectNames({furniture = 2}, "a-zero", "m-duplicate", "z-furnished")
    local matches = expectNames({furniture = 5, optional = 0, unrelated = 99},
      "a-zero", "m-duplicate", "z-furnished")
    assert(matches[1].rent.pool == "fixture" and matches[1].rent.periodRange[2] == 20)
    local ok, message = pcall(root.tenantConfig, "not-a-tenant")
    assert(not ok and message:find("No such tenant named 'not-a-tenant'", 1, true), message)
    return {
      direct = root.tenantConfig("z-furnished"), matched = matches[3],
      directProvider = root.tenantConfig("m-duplicate").provider,
      matchedProvider = matches[2].provider
    }
  )LUA");
        ASSERT_TRUE(configs) << configs.error().what();
        auto expected = Json::parse(original);
        ASSERT_TRUE(expected) << expected.error().what();
        EXPECT_EQ(configs->get("direct"), *expected);
        EXPECT_EQ(configs->get("matched"), *expected);
        EXPECT_EQ(configs->get<String>("directProvider"), provider);
        EXPECT_EQ(configs->get<String>("matchedProvider"), provider);
    });

const GameTestRegistration
    TENANT_LUA_LAZY_ERRORS("TenantDatabaseTest", "LuaValidatesNonmatchingConfigsOnDemand",
                           [](GameTest& fixture) {
                               TestDirectory directory(fixture.root().random());
                               ASSERT_TRUE(directory);
                               auto root = make_tenant_test_root(fixture, *directory,
                                                                 {
                                                                     {"valid.tenant", R"JSON({
                  "name": "a-valid", "priority": 1, "colonyTagCriteria": {}, "tenants": []
                })JSON"},
                                                                     {"a-invalid.tenant", R"JSON({
                  "name": "z-bad-priority", "colonyTagCriteria": [], "tenants": null
                })JSON"},
                                                                     {"z-invalid.tenant", R"JSON({
                  "name": "m-bad-spawn", "priority": 1, "colonyTagCriteria": {"missing": 1},
                  "tenants": [{"spawn": "unknown"}], "rent": {}
                })JSON"},
                                                                 });
                               ASSERT_TRUE(root) << root.error().what();
                               auto lua = isolation_lua(**root);
                               ASSERT_TRUE(lua) << lua.error().what();
                               auto context = (*lua)->create_context(StringList{});
                               ASSERT_TRUE(context) << context.error().what();
                               auto checked = context->eval<bool>(R"LUA(
    local function expectError(callback, argument, path, missingField)
      local ok, message = pcall(callback, argument)
      assert(not ok, "expected a tenant error for " .. path)
      assert(message:find(path, 1, true), message)
      assert(message:find('Json::get("' .. missingField .. '")', 1, true), message)
    end
    assert(root.tenantConfig("a-valid").name == "a-valid")
    expectError(root.tenantConfig, "z-bad-priority", "/a-invalid.tenant", "priority")
    expectError(root.getMatchingTenants, {}, "/z-invalid.tenant", "type")
    expectError(root.tenantConfig, "m-bad-spawn", "/z-invalid.tenant", "type")
    assert(root.tenantConfig("a-valid").name == "a-valid")
    return true
  )LUA");
                               ASSERT_TRUE(checked) << checked.error().what();
                               EXPECT_TRUE(*checked);
                           });

}  // namespace
