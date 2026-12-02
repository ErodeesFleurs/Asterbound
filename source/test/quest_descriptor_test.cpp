#include "gtest/gtest-spi.h"

import star.logging;
import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.celestial_coordinate;
import star.client_context;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.list;
import star.lua;
import star.object;
import star.object_database;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.quest_descriptor;
import star.quest_manager;
import star.quests;
import star.random;
import star.rect;
import star.root;
import star.statistics;
import star.string;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.world_server;

using namespace Star;

namespace {

template <typename Result>
concept quest_test_result = requires(Result const& result) {
    { result.has_value() } -> std::same_as<bool>;
    { result.error() } -> std::same_as<StarException const&>;
};

bool check_result(GameTest& test, quest_test_result auto const& result, std::string_view operation,
                  std::source_location at = std::source_location::current()) {
    return test.check(result.has_value(),
                      result ? operation : std::format("{}: {}", operation, result.error().what()),
                      at);
}

const GameTestRegistration
    legacy_wire("QuestDescriptorTest", "IndependentLegacyWireLayout", [](GameTest& test) {
        auto item = ItemDescriptor::create("woodenchair", 3, JsonObject{{"marker", "list"}});
        if (!check_result(test, item, "construct wire item"))
            return;
        String const item_name("bandage"), npc_species("human"), npc_type("guard"),
            monster_type("poptop");
        Json const item_params = JsonObject{{"quality", 7}};
        JsonObject const type_params{{"aggression", true}};
        List<ItemDescriptor> const item_list{*item};
        std::optional<String> const entity_id("host"), species("floran"), location_id("place");
        std::optional<Gender> const gender(Gender::Female);
        std::optional<std::uint64_t> const npc_seed(0xb020304050607080ull);
        RectF const region(-2.0f, 7.5f, 9.0f, 13.0f);
        CelestialCoordinate const coordinate(Vec3I(-81, 57, 29), 2, 4);
        Json const arbitrary = JsonObject{{"key", JsonArray{true, 18, "text"}}, {"type", "json"}};
        std::array<QuestParamDetail, 10> const details{std::monostate{},
                                                       QuestItem{item_name, item_params},
                                                       QuestItemTag("healing"),
                                                       QuestItemList(item_list),
                                                       QuestEntity{entity_id, species, gender},
                                                       QuestLocation{location_id, region},
                                                       QuestMonsterType{monster_type, type_params},
                                                       QuestNpcType{npc_species, npc_type,
                                                                    type_params, npc_seed},
                                                       QuestCoordinate{coordinate},
                                                       arbitrary};
        for (std::uint8_t tag = 0; tag < details.size(); ++tag) {
            QuestParam const param{details[tag], String("test name"), Json(JsonArray{"portrait"}),
                                   String("/quest-marker.png")};
            auto emit_legacy_param = [&](DataStream& stream)
                -> std::expected<std::reference_wrapper<DataStream>, StarException> {
                // Use only pre-existing primitive/container codecs: no QuestParamDetail or Quest field operators.
                auto payload = stream << tag;
                switch (tag) {
                    case 1:
                        payload = payload << item_name << item_params;
                        break;
                    case 2:
                        payload = payload << String("healing");
                        break;
                    case 3:
                        payload = payload << item_list;
                        break;
                    case 4:
                        payload = payload << entity_id << species << gender;
                        break;
                    case 5:
                        payload = payload << location_id << region;
                        break;
                    case 6:
                        payload = payload << monster_type << type_params;
                        break;
                    case 7:
                        payload = payload << npc_species << npc_type << type_params << npc_seed;
                        break;
                    case 8:
                        payload = payload << coordinate;
                        break;
                    case 9:
                        payload = payload << arbitrary;
                        break;
                }
                return payload << param.name << param.portrait << param.indicator;
            };
            DataStreamBuffer legacy_param;
            auto emitted = emit_legacy_param(legacy_param);
            auto actual = DataStreamBuffer::serialize(param);
            if (!check_result(test, emitted, "encode legacy parameter") ||
                !check_result(test, actual, "encode native parameter"))
                return;
            auto const arm = std::format("legacy parameter tag {}", tag);
            test.check(*actual == legacy_param.data(), arm);
            auto decoded = DataStreamBuffer::deserialize<QuestParam>(legacy_param.span());
            if (!check_result(test, decoded, arm) || !test.check(*decoded == param, arm))
                return;

            String const id("quest.instance"), template_id("quest.template"), key("key");
            std::uint64_t const seed = 0x7010203040506080ull;
            std::optional<String> const stagehand("staging.entity");
            QuestArcDescriptor const arc{{QuestDescriptor{id, template_id, {{key, param}}, seed}},
                                         stagehand};
            DataStreamBuffer legacy_arc;
            auto count = legacy_arc.write_vlq_u(1);
            auto identity = legacy_arc << id << template_id;
            auto params_count = legacy_arc.write_vlq_u(1);
            auto parameter_key = legacy_arc << key;
            auto parameter_bytes = emit_legacy_param(legacy_arc) << seed << stagehand;
            if (!check_result(test, count, "encode legacy arc count") ||
                !check_result(test, identity, "encode legacy IDs") ||
                !check_result(test, params_count, "encode legacy parameter count") ||
                !check_result(test, parameter_key, "encode legacy parameter key") ||
                !check_result(test, parameter_bytes, "encode legacy parameter, seed and stagehand"))
                return;
            auto actual_arc = DataStreamBuffer::serialize(arc);
            auto decoded_arc = DataStreamBuffer::deserialize<QuestArcDescriptor>(legacy_arc.span());
            if (!check_result(test, actual_arc, "encode arc") ||
                !check_result(test, decoded_arc, "decode old arc"))
                return;
            test.check(*actual_arc == legacy_arc.data() && *decoded_arc == arc,
                       std::format("legacy arc with arm {}", tag));
        }
    });

std::expected<std::unique_ptr<Root>, StarException>
test_root(GameTest& test, String const& directory,
          List<std::pair<String, String>> const& files = {}) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto made = File::create_directories(overlay); !made)
        return std::unexpected(std::move(made.error()));
    for (auto const& [name, contents] : files)
        if (auto written = File::write_file(contents, File::relative_to(overlay, name)); !written)
            return std::unexpected(std::move(written.error()));
    auto settings = test.rootSettings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile.reset();
    settings.logDirectory.reset();
    settings.logFile.reset();
    settings.includeUGC = false;
    settings.mixRandomEntropy = false;
    return Root::create(std::move(settings));
}

std::expected<std::shared_ptr<Player>, StarException>
attach_quest_player(Root& root, WorldServer& world, String const& directory) {
    auto factory = root.player_factory();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->create();
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto statistics = Statistics::create(root, directory);
    if (!statistics)
        return std::unexpected(std::move(statistics.error()));
    (*player)->set_statistics(std::move(*statistics));
    if (auto finalized = (*player)->finalize_creation(); !finalized)
        return std::unexpected(std::move(finalized.error()));
    auto uuid = (*player)->uuid();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
    if (!context)
        return std::unexpected(std::move(context.error()));
    (*player)->set_client_context(std::move(*context));
    if (auto attached = (*player)->init(world, 100, EntityMode::Master); !attached)
        return std::unexpected(std::move(attached.error()));
    return player;
}

const GameTestRegistration
    offer_identity("QuestManagerTest", "OfferAndRetirementIdentity", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!check_result(test, directory, "create isolated quest world"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(test, File::remove_all(*directory), "remove quest world"); });
        auto root_result = test_root(
            test, *directory,
            {{"player.config.patch",
              R"([{"op":"replace","path":"/genericScriptContexts","value":{}}])"},
             {"identity.questtemplate",
              R"({"id":"identity","script":"/identity.lua","ephemeral":true,"showAcceptDialog":false,"showFailDialog":false})"},
             {"successor.questtemplate", R"({"id":"successor","showAcceptDialog":false})"},
             {"identity.lua", R"(
      local function successor(id)
        return player.startQuest({quests = {{questId = id, templateId = "successor", parameters = jobject()}}})
      end
      function init()
        local mode = player.getProperty("identityMode")
        if mode == "replace" then successor(quest.questId()) end
        if mode == "reject" or mode == "replace" then sb.logInfo("reject quest preparation") end
      end
      function questFail()
        sb.logInfo("retire during questFail")
      end
      function uninit()
        if quest.state() == "Failed" then
          successor("new-during-retirement")
          successor(quest.questId())
        end
      end
    )"}});
        if (!check_result(test, root_result, "create isolated Root"))
            return;
        auto& root = **root_result;
        auto file = File::ephemeral_file(root.random());
        if (!check_result(test, file, "create world file"))
            return;
        auto world = WorldServer::create(root, Vec2U(128, 128), *file);
        if (!check_result(test, world, "create quest world"))
            return;
        auto close =
            make_scope_exit([&] { check_result(test, (*world)->close(), "close quest world"); });
        auto factory = root.player_factory();
        if (!check_result(test, factory, "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!check_result(test, player, "create player") ||
            !check_result(test, (*player)->finalize_creation(), "finalize player"))
            return;
        auto uuid = (*player)->uuid();
        if (!check_result(test, uuid, "read player identity"))
            return;
        auto context = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        if (!check_result(test, context, "create client context"))
            return;
        (*player)->set_client_context(*context);
        if (!check_result(test, (*player)->init(**world, 100, EntityMode::Master), "attach player"))
            return;
        auto detach =
            make_scope_exit([&] { check_result(test, (*player)->uninit(), "detach player"); });
        auto manager = (*player)->quest_manager();
        class QuestSink final : public LogSink {
        public:
            explicit QuestSink(QuestManager& manager) : m_manager(manager) {}
            std::expected<void, StarException> log(std::string_view message,
                                                   LogLevel level) override {
                if (level == LogLevel::Info && message.contains("reject quest preparation"))
                    return std::unexpected(StarException("quest preparation unavailable"));
                if (level == LogLevel::Info && message.contains("retire during questFail"))
                    return m_manager.update(0);
                return {};
            }
        private:
            QuestManager& m_manager;
        };
        auto sink = std::make_shared<QuestSink>(*manager);
        root.logger().add_sink(sink);
        auto remove = make_scope_exit([&] { root.logger().remove_sink(sink); });
        auto make_quest = [&](String id, String template_id) {
            QuestArcDescriptor arc{{QuestDescriptor{std::move(id), std::move(template_id), {}, 41}},
                                   {}};
            return Quest::create(root, arc, 0, **player);
        };
        auto old = make_quest("same", "successor");
        auto candidate = make_quest("same", "identity");
        if (!check_result(test, old, "create original") ||
            !check_result(test, candidate, "create candidate") ||
            !check_result(test, manager->offer(*old), "publish original"))
            return;
        auto reject = [&](String mode) {
            (*player)->set_generic_property("identityMode", mode);
            testing::TestPartResultArray errors;
            testing::ScopedFakeTestPartResultReporter
                silence(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD,
                        &errors);
            return manager->offer(*candidate);
        };
        auto rejected = reject("reject");
        if (!test.check(!rejected && std::string_view(rejected.error().what())
                                         .contains("quest preparation unavailable"),
                        "native initialization error escapes offer") ||
            !test.check(manager->find_quest("same") == *old &&
                            (*candidate)->state() == QuestState::New,
                        "failed publication restores original allocation and candidate state"))
            return;
        auto replaced = reject("replace");
        auto successor = manager->find_quest("same");
        if (!test.check(!replaced && successor && successor != *old && successor != *candidate &&
                            successor->template_id() == "successor",
                        "rollback preserves reentrant same-ID replacement"))
            return;
        (*player)->set_generic_property("identityMode", "retire");
        if (!check_result(test, manager->offer(*candidate), "retry same candidate") ||
            !check_result(test, (*candidate)->fail(), "run nested retirement from failure hook"))
            return;
        auto surviving = manager->find_quest("same");
        test.check(surviving && surviving->template_id() == "successor" &&
                       surviving->state() == QuestState::Active &&
                       manager->is_active("new-during-retirement"),
                   "retirement preserves inserted and same-ID replacement tasks");
    });

const GameTestRegistration
    disk_rng("QuestDescriptorTest", "NestedDiskWrappersAndLegacySeedDraws", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!check_result(test, directory, "create private disk fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(test, File::remove_all(*directory), "remove disk fixture"); });
        auto root_result = test_root(test, *directory);
        if (!check_result(test, root_result, "create deterministic Root"))
            return;
        auto& root = **root_result;
        // Warm versioning before testing the descriptor stream rather than Root initialization.
        auto versions = root.versioning_database();
        if (!check_result(test, versions, "load versioning database"))
            return;
        JsonObject const
            rich_params{{"item", JsonObject{{"type", "item"}, {"item", "bandage"}}},
                        {"list",
                         JsonObject{{"type", "itemList"},
                                    {"items", JsonArray{"torch", JsonArray{"bandage", 3}}}}},
                        {"raw", JsonObject{{"type", "json"},
                                           {"name", "old"},
                                           {"portrait", "old"},
                                           {"indicator", "old"},
                                           {"arbitrary",
                                            JsonArray{false, JsonObject{{"nested", "kept"}}}}}}};
        Json const input = JsonObject{{"stagehandUniqueId", "stagehand"},
                                      {"quests", JsonArray{"short-form",
                                                           JsonObject{{"questId", "implicit"},
                                                                      {"templateId", "template"},
                                                                      {"parameters", JsonObject{}}},
                                                           JsonObject{{"questId", "explicit"},
                                                                      {"templateId", "template"},
                                                                      {"parameters", rich_params},
                                                                      {"seed", 263u}}}}};
        constexpr std::uint64_t random_seed = 0xa5a2a67889e4ull;
        RandomSource expected(random_seed);
        root.random().seed(random_seed);
        auto arc = QuestArcDescriptor::from_json(root, input);
        if (!check_result(test, arc, "parse mixed-form quest arc") ||
            !test.check(arc->quests.size() == 3, "arc order and size"))
            return;
        test.check(arc->quests[0].questId == "short-form" &&
                       arc->quests[0].templateId == "short-form" &&
                       arc->quests[0].seed == expected.next_u64(),
                   "string form consumes one seed");
        test.check(arc->quests[1].questId == "implicit" &&
                       arc->quests[1].seed == expected.next_u64(),
                   "implicit seed consumes the next draw");
        test.check(arc->quests[2].questId == "explicit" && arc->quests[2].seed == 263u,
                   "explicit seed is stored");
        (void)expected.next_u64();
        test.check(root.random().next_u64() == expected.next_u64(),
                   "explicit seed still consumes a default draw");

        auto& raw = arc->quests[2].parameters["raw"];
        raw.name = "current name";
        raw.portrait.reset();
        raw.indicator = "current indicator";
        auto ordinary = arc->to_json();
        auto disk = arc->disk_store(root);
        if (!check_result(test, ordinary, "emit ordinary JSON") ||
            !check_result(test, disk, "emit disk JSON"))
            return;
        auto const raw_json = ordinary->query("quests[2].parameters.raw");
        test.check(raw_json == Json(JsonObject{{"type", "json"},
                                               {"name", "current name"},
                                               {"portrait", Json()},
                                               {"indicator", "current indicator"},
                                               {"arbitrary",
                                                JsonArray{false, JsonObject{{"nested", "kept"}}}}}),
                   "opaque JSON preserves arbitrary keys but current metadata takes precedence");
        test.check(ordinary->query("quests[2].parameters.item.item.name") == Json("bandage"),
                   "ordinary JSON item is not wrapped");
        auto disk_arc = VersionedJson::from_json(*disk);
        if (!check_result(test, disk_arc, "read disk arc wrapper"))
            return;
        auto disk_quest = disk_arc->content.query("quests[2]").and_then(VersionedJson::from_json);
        if (!check_result(test, disk_quest, "read nested disk descriptor wrapper"))
            return;
        auto disk_item =
            disk_quest->content.query("parameters.item.item").and_then(VersionedJson::from_json);
        auto disk_list_item = disk_quest->content.query("parameters.list.items[1]")
                                  .and_then(VersionedJson::from_json);
        if (!check_result(test, disk_item, "read nested disk item wrapper") ||
            !check_result(test, disk_list_item, "read wrapped list item"))
            return;
        test.check(disk_arc->identifier == "QuestArcDescriptor" &&
                       disk_quest->identifier == "QuestDescriptor" &&
                       disk_item->identifier == "Item" && disk_list_item->identifier == "Item" &&
                       disk_list_item->content.get_uint("count") == std::uint64_t{3},
                   "disk preserves all versioned layers and list count");

        root.random().seed(random_seed);
        expected.seed(random_seed);
        auto loaded = QuestArcDescriptor::disk_load(root, *disk);
        if (!check_result(test, loaded, "restore nested versioned arc"))
            return;
        for (std::size_t i = 0; i < arc->quests.size(); ++i)
            (void)expected.next_u64();
        test.check(root.random().next_u64() == expected.next_u64(),
                   "disk loading draws once per explicitly seeded descriptor");
        auto loaded_json = loaded->to_json();
        auto loaded_disk = loaded->disk_store(root);
        test.check(loaded_json && *loaded_json == *ordinary && loaded_disk && *loaded_disk == *disk,
                   "disk and ordinary JSON semantics survive restore");
    });

const GameTestRegistration runtime("QuestDescriptorTest", "LiveLuaAndPublisherIndicators", [](GameTest& test) {
    auto directory = File::temporary_directory(test.root().random());
    if (!check_result(test, directory, "create private quest runtime fixture"))
        return;
    auto cleanup = make_scope_exit(
        [&] { check_result(test, File::remove_all(*directory), "remove runtime fixture"); });
    auto root_result = test_root(
        test, *directory,
        {{"player.config.patch",
          R"([{"op":"replace","path":"/genericScriptContexts","value":{}}])"},
         {"descriptor-proof.questtemplate",
          R"({"id":"descriptor-proof","script":"/descriptor-proof.lua","showAcceptDialog":false,"scriptConfig":{"nested":{"revision":1}},"modField":"before"})"},
         {"descriptor-required.questtemplate",
          R"({"id":"descriptor-required", "requiredItems":[["copperbar",17]]})"},
         {"descriptor-preview.questtemplate",
          R"({"id":"descriptor-preview","parameters":{"sample":{"type":"noDetail","example":{}}}})"},
         {"descriptor-proof.lua", R"(
        function init()
          quest.setIndicators({"target"})
        end
        function sees_new_template()
          return config.getParameter("nested.revision") == 2
             and root.questConfig("descriptor-proof").modField == "after"
        end
        function ordered_indicators()
          quest.setIndicators(player.getProperty("questIndicatorProbe"))
          return true
        end
        function check_portraits()
          local id = quest.questId()
          local absent = player.questLogDetails(id)
          assert(absent.portrait == nil and player.questPortrait(id, "Objective") == nil)
          quest.setPortrait("Objective", jarray())
          local empty = player.questLogDetails(id)
          local layers = player.questPortrait(id, "Objective")
          assert(type(empty.portrait) == "table" and #empty.portrait == 0)
          assert(type(layers) == "table" and #layers == 0)
          assert(empty.portraitRevision ~= absent.portraitRevision)
          assert(player.questLogDetails(id, nil, empty.portraitRevision).portrait == nil)
          quest.setPortrait("Objective", nil)
          assert(player.questLogDetails(id).portrait == nil)
          assert(player.questPortrait(id, "Objective") == nil)
          quest.setPortrait("Objective", jarray())
          quest.setPortrait("QuestStarted", jarray())
          return true
        end
        function check_descriptor()
          assert(quest.seed() == 731 and quest.questArcPosition() == 0)
          assert(config.getParameter("nested.revision") == 1 and config.getParameter("absent", 19) == 19)
          assert(root.questConfig("descriptor-proof").modField == "before")
          assert(quest.questDescriptor().questId == "runtime-0")
          assert(quest.questDescriptor().parameters.payload.value == "original")
          assert(quest.questArcDescriptor().stagehandUniqueId == "runtime-stagehand")
          assert(quest.questArcDescriptor().quests[2].seed == 913)
          quest.setParameter("payload", {type = "json", value = "runtime changed"})
          assert(quest.parameters().payload.value == "runtime changed")
          assert(quest.questDescriptor().parameters.payload.value == "original")
          assert(quest.questArcDescriptor().quests[1].parameters.payload.value == "original")
          return true
        end
      )"}});
    if (!check_result(test, root_result, "create runtime Root"))
        return;
    auto& root = **root_result;
    auto file = File::ephemeral_file(root.random());
    if (!check_result(test, file, "create world backing file"))
        return;
    auto world = WorldServer::create(root, Vec2U(128, 128), *file);
    if (!check_result(test, world, "create real standalone world"))
        return;
    auto close =
        make_scope_exit([&] { check_result(test, (*world)->close(), "close standalone world"); });
    auto player = attach_quest_player(root, **world, *directory);
    if (!check_result(test, player, "attach the runtime player to the world"))
        return;
    auto detach =
        make_scope_exit([&] { check_result(test, (*player)->uninit(), "detach player"); });
    auto manager = (*player)->quest_manager();

    Json const target =
        JsonObject{{"type", "itemList"},
                   {"items",
                    JsonArray{JsonObject{{"name", "woodenchair"},
                                         {"count", 2u},
                                         {"parameters", JsonObject{{"questMarker", "matching"}}}}}},
                   {"indicator", "/proof-target.png"}};
    JsonObject parameters{{"payload", JsonObject{{"type", "json"}, {"value", "original"}}},
                          {"target", target}};
    JsonArray stages{JsonObject{{"questId", "runtime-0"},
                                {"templateId", "descriptor-proof"},
                                {"seed", 731u},
                                {"parameters", std::move(parameters)}},
                     JsonObject{{"questId", "runtime-1"},
                                {"templateId", "descriptor-required"},
                                {"seed", 913u},
                                {"parameters", JsonObject{}}}};
    Json const arc_json =
        JsonObject{{"quests", std::move(stages)}, {"stagehandUniqueId", "runtime-stagehand"}};
    auto arc = QuestArcDescriptor::from_json(root, arc_json);
    auto objects = root.object_database();
    if (!check_result(test, arc, "parse runtime arc") ||
        !check_result(test, objects, "load object catalog"))
        return;
    auto publisher =
        (*objects)->create_object("stoneteleporter",
                                  JsonObject{{"scripts", JsonArray{}},
                                             {"offeredQuests",
                                              JsonArray{"missing-template", arc_json}},
                                             {"questIndicatorPosition", JsonArray{3, 4}}});
    if (!check_result(test, publisher, "create real arc publisher") || !*publisher ||
        !check_result(test, (*publisher)->set_tile_position({64, 53}), "position publisher"))
        return;
    test.check(manager->can_start(*arc) == false, "late arc prerequisite blocks the whole arc");
    auto before_grant = manager->get_quest_indicator(*publisher);
    if (!check_result(test, before_grant, "scan ineligible offers"))
        return;
    test.check(!*before_grant, "publisher has no eligible offer before grant");
    auto required = ItemDescriptor::create("copperbar", 17u);
    if (!check_result(test, required, "construct required item") ||
        !check_result(test, (*player)->give_item(*required), "grant live prerequisite"))
        return;
    test.check(manager->can_start(*arc) == true, "eligibility reads live inventory");
    auto after_grant = manager->get_quest_indicator(*publisher);
    auto position = (*publisher)->quest_indicator_position();
    auto assets = root.assets();
    if (!check_result(test, after_grant, "scan eligible offers") ||
        !check_result(test, position, "get object indicator anchor") ||
        !check_result(test, assets, "load configured indicator image") ||
        !test.check(after_grant->has_value(), "show eligible publisher indicator"))
        return;
    auto image = (*assets)
                     ->json("/quests/quests.config:indicators.questgiver.image")
                     .and_then([](Json const& value) { return value.to_string(); });
    if (!check_result(test, image, "read questgiver image"))
        return;
    auto const& [offered_image, offered_position] = **after_grant;
    test.check(offered_image == *image && offered_position == *position,
               "offer picks the expected image and object anchor");

    auto initial = arc->to_json();
    auto quest = Quest::create(root, *arc, 0, **player);
    if (!check_result(test, initial, "snapshot the supplied quest arc") ||
        !check_result(test, quest, "make quest from eligible descriptor"))
        return;
    arc->quests.front().questId = "caller-edited";
    arc->quests.back().seed = 1;
    if (!check_result(test, manager->offer(*quest), "start quest after editing the caller's arc"))
        return;
    auto lua = (*quest)->call_script("check_descriptor", {});
    if (!check_result(test, lua, "invoke legacy Lua names"))
        return;
    test.check(lua->has_value() && std::holds_alternative<LuaBoolean>(**lua) &&
                   std::get<LuaBoolean>(**lua),
               "Lua observes stable descriptors, seed, and separate mutable runtime parameters");
    auto after_offer = manager->get_quest_indicator(*publisher);
    if (!check_result(test, after_offer, "scan retired offer"))
        return;
    test.check(!*after_offer, "started quest retires the repeated offer");
    auto store = (*quest)->disk_store();
    if (!check_result(test, store, "persist live quest"))
        return;
    auto loaded = Quest::disk_load(root, *store);
    if (!check_result(test, loaded, "restore live quest"))
        return;
    auto original = (*loaded)->quest_arc_descriptor().to_json();
    auto runtime_param = (*loaded)->parameters().find_ref("payload");
    auto changed =
        runtime_param
            ? runtime_param->get().to_json()
            : std::expected<Json, StarException>(std::unexpected(StarException("missing payload")));
    test.check(original && *original == *initial && changed &&
                   changed->get_string("value") == String("runtime changed"),
               "disk stores authoritative arc and current parameters independently");

    auto items = root.item_database();
    if (!check_result(test, items, "load item database"))
        return;
    auto chair = (*objects)->create_object("woodenchair");
    if (!check_result(test, chair, "create matching-name placed object") || !*chair)
        return;
    auto placed = (*quest)->custom_indicator(*chair);
    if (!check_result(test, placed, "scan object name match"))
        return;
    test.check(*placed == String("/proof-target.png"),
               "placeable object matches quantity/parameters-independent item name");
    for (auto const& value : {String("different"), String("matching")}) {
        auto descriptor =
            ItemDescriptor::create("woodenchair", 1, JsonObject{{"questMarker", value}});
        if (!check_result(test, descriptor, "construct exact-match probe"))
            return;
        auto item = (*items)->item(*descriptor);
        if (!check_result(test, item, "create exact-match probe item"))
            return;
        auto drop = ItemDrop::create(root, *item);
        if (!check_result(test, drop, "create real item drop"))
            return;
        auto marker = (*quest)->custom_indicator(*drop);
        if (!check_result(test, marker, "scan item-list drop match"))
            return;
        test.check(marker->has_value() == (value == "matching"),
                   "drop matching distinguishes parameters, ignoring quantity");
    }

    // The old set traversal, not the Lua array order, decides which lookup or match wins.
    StringList lua_order{"order-a", "order-b", "order-c"};
    StringList order;
    for (;;) {
        order = StringSet::from(lua_order).values();
        if (order.front() != lua_order.front())
            break;
        if (!std::ranges::next_permutation(lua_order).found) {
            test.check(false, "the indicator fixture needs differing set and Lua array orders");
            return;
        }
    }
    (*player)->set_generic_property("questIndicatorProbe",
                                    JsonArray{lua_order[0], lua_order[1], lua_order[2]});
    auto ordered = (*quest)->call_script("ordered_indicators", {});
    if (!check_result(test, ordered, "install legacy indicator set") ||
        !test.check(*ordered && std::holds_alternative<LuaBoolean>(**ordered) &&
                        std::get<LuaBoolean>(**ordered),
                    "Lua installed the three indicators"))
        return;
    (*quest)->set_parameter(order[1], QuestParam{QuestItem{"woodenchair", JsonObject{}},
                                                 {},
                                                 {},
                                                 "/second.png"});
    test.check(!(*quest)->custom_indicator(*chair),
               "missing parameter before a match aborts the ordered scan");
    (*quest)->set_parameter(order[0], QuestParam{QuestItem{"woodenchair", JsonObject{}},
                                                 {},
                                                 {},
                                                 "/first.png"});
    auto first_match = (*quest)->custom_indicator(*chair);
    if (!check_result(test, first_match, "scan two matches before a missing parameter"))
        return;
    test.check(*first_match == String("/first.png"),
               "first match wins and the later missing parameter is not read");

    auto portraits = (*quest)->call_script("check_portraits", {});
    if (!check_result(test, portraits, "exercise Lua portrait snapshots"))
        return;
    test.check(*portraits && std::holds_alternative<LuaBoolean>(**portraits) &&
                   std::get<LuaBoolean>(**portraits),
               "Lua distinguishes absent and explicitly empty layers and honors the portrait "
               "revision");
    auto preview = create_preview_quest(root, "descriptor-preview", "next", "human", **player);
    if (!check_result(test, preview, "create an actual preview quest") ||
        !test.check(bool(*preview), "find preview template"))
        return;
    auto sample = (*preview)->quest_descriptor().parameters.find_ref("sample");
    auto giver = (*preview)->parameters().find_ref("questGiver");
    auto preview_player = (*preview)->parameters().find_ref("player");
    if (!test.check(sample && giver && preview_player && sample->get().portrait,
                    "preview fills the example and both actors"))
        return;
    auto layers = sample->get().portrait->to_array();
    if (!check_result(test, layers, "decode preview portrait layers"))
        return;
    test.check(!layers->empty() && sample->get().portrait == giver->get().portrait &&
                   sample->get().portrait == preview_player->get().portrait,
               "preview exports the same full-player portrait for the example and both actors");
    if (!check_result(test, manager->preview_dialog(*preview, "offer"),
                      "lease the preview without custom portraits"))
        return;
    auto preview_view = manager->pending_dialog("preview");
    if (!check_result(test, preview_view, "export the preview dialog"))
        return;
    test.check(preview_view->get_array("portrait") == JsonArray{} &&
                   preview_view->get_array("objectivePortrait") == JsonArray{},
               "preview dialog keeps both absent layers as empty arrays");
    auto preview_token = preview_view->get_uint("token");
    if (!check_result(test, preview_token, "read absent-portrait preview token") ||
        !check_result(test, manager->finish_dialog(*preview_token, "close"),
                      "close the first preview") ||
        !check_result(test, manager->preview_dialog(*quest, "offer"),
                      "lease the explicitly empty portraits"))
        return;
    auto empty_view = manager->pending_dialog("preview");
    if (!check_result(test, empty_view, "export explicitly empty preview layers"))
        return;
    test.check(empty_view->get_string("id") == String("runtime-0") &&
                   empty_view->get_array("portrait") == JsonArray{} &&
                   empty_view->get_array("objectivePortrait") == JsonArray{},
               "preview dialog keeps explicitly empty layers as arrays too");

    auto replacement = File::write_file(
        String(
            R"({"id":"descriptor-proof","script":"/descriptor-proof.lua","scriptConfig":{"nested":{"revision":2}},"modField":"after"})"),
        File::relative_to(*directory, "assets/descriptor-proof.questtemplate"));
    if (!check_result(test, replacement, "replace private quest template") ||
        !check_result(test, root.reload(), "reload the active quest's catalog"))
        return;
    auto reloaded = (*quest)->call_script("sees_new_template", {});
    if (!check_result(test, reloaded, "query configuration from the existing quest script"))
        return;
    test.check(reloaded->has_value() && std::holds_alternative<LuaBoolean>(**reloaded) &&
                   std::get<LuaBoolean>(**reloaded),
               "existing Lua quest reads the new script configuration and unfiltered mod fields");
});

const GameTestRegistration
    reward_completion("QuestInstanceTest", "RewardsResumeWithoutReplay", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!check_result(test, directory, "create private quest completion fixture"))
            return;
        auto cleanup = make_scope_exit(
            [&] { check_result(test, File::remove_all(*directory), "remove completion fixture"); });
        if (!check_result(test,
                          File::create_directories(File::relative_to(*directory, "assets/quests")),
                          "create initial quest patch directory"))
            return;
        auto root_result =
            test_root(test, *directory,
                      {{"player.config.patch",
                        R"([{"op":"replace","path":"/genericScriptContexts","value":{}}])"},
                       {"quests/quests.config.patch",
                        R"([{"op":"add","path":"/initialquests/human","value":[]}])"},
                       {"currencies.config.patch",
                        R"([{"op":"add","path":"/money/playerMax","value":"blocked"}])"},
                       {"reward-main.questtemplate", R"({
      "id":"reward-main", "script":"/reward-proof.lua", "showAcceptDialog":false, "showCompleteDialog":false,
      "ephemeral":true, "moneyRange":[13,13], "rewards":[[["bandage",2],["copperbar",3]]]
    })"},
                       {"reward-intermediate.questtemplate",
                        R"({"id":"reward-intermediate","rewards":[[]]})"},
                       {"reward-last.questtemplate", R"({"id":"reward-last","rewards":[[null]]})"},
                       {"reward-proof.lua", R"(
      local function increment(key)
        local value = player.getProperty(key, 0) + 1
        player.setProperty(key, value)
        return value
      end
      function check_add_reward()
        quest.addReward({"money", 4})
        local null_ok, null_error = pcall(quest.addReward, nil)
        -- Legacy ItemDescriptor decodes the signed count -1 as UINT64_MAX.
        local overflow_ok, overflow_error = pcall(quest.addReward, {"money", -1})
        return not null_ok and tostring(null_error):find("resolved to null", 1, true) ~= nil
           and not overflow_ok and tostring(overflow_error):find("overflows the total", 1, true) ~= nil
      end
      function questComplete()
        if increment("completionCalls") == 1 then
          assert(quest.state() == "Complete")
          quest.complete(1)
          quest.fail()
          quest.abandon()
          quest.addReward({"copperbar", 1})
          quest.setParameter("probe", {type = "json", value = "updated"})
          player.setProperty("completionReentered", quest.state() == "Complete")
        end
      end
      function uninit()
        if quest.questId() == "reward-first" and quest.state() == "Complete" then
          increment("completionTeardowns")
        end
      end
      function questStart()
        if quest.questId() == "reward-third" then
          increment("completionFollowups")
        end
      end
    )"}});
        if (!check_result(test, root_result, "create isolated completion Root"))
            return;
        auto& root = **root_result;
        auto file = File::ephemeral_file(root.random());
        if (!check_result(test, file, "create completion world backing file"))
            return;
        auto world = WorldServer::create(root, Vec2U(128, 128), *file);
        if (!check_result(test, world, "create completion world"))
            return;
        auto close = make_scope_exit(
            [&] { check_result(test, (*world)->close(), "close completion world"); });
        auto player = attach_quest_player(root, **world, *directory);
        if (!check_result(test, player, "attach reward recipient to the world"))
            return;
        auto detach = make_scope_exit(
            [&] { check_result(test, (*player)->uninit(), "detach reward recipient"); });
        auto manager = (*player)->quest_manager();
        auto inventory = (*player)->inventory();
        QuestParam const probe{Json(JsonObject{{"type", "json"}, {"value", "original"}}),
                               {},
                               {},
                               {}};
        QuestArcDescriptor const
            arc{{QuestDescriptor{"reward-first", "reward-main", {{"probe", probe}}, 73},
                 QuestDescriptor{"reward-second", "reward-intermediate", {}, 83},
                 QuestDescriptor{"reward-third", "reward-last", {{"probe", probe}}, 93}},
                String("completion-stagehand")};
        auto empty = Quest::create(root, arc, 1, **player);
        auto invalid = Quest::create(root, arc, 2, **player);
        auto quest = Quest::create(root, arc, 0, **player);
        if (!check_result(test, empty, "accept a selected empty reward option") ||
            !test.check((*empty)->rewards().empty(), "empty option has no reward slots") ||
            !test.check(!invalid &&
                            std::string_view(invalid.error().what()).contains("resolved to null"),
                        "reject an actual null in a selected reward option") ||
            !check_result(test, quest, "create the real completion quest") ||
            !check_result(test, manager->offer(*quest), "start completion quest"))
            return;
        manager->set_as_tracked((*quest)->quest_id());
        auto reward_revision = (*quest)->rewards_revision();
        auto lua = (*quest)->call_script("check_add_reward", {});
        if (!check_result(test, lua, "invoke real Lua reward API") ||
            !test.check(*lua && std::holds_alternative<LuaBoolean>(**lua) &&
                            std::get<LuaBoolean>(**lua),
                        "Lua raises specific null and overflow errors rather than accepting either "
                        "reward") ||
            !test.check((*quest)->money() == 17 && (*quest)->rewards().size() == 2 &&
                            (*quest)->rewards_revision() == reward_revision,
                        "rejected additions leave the accumulated total and item snapshot intact"))
            return;

        auto record = (*quest)->disk_store().and_then(VersionedJson::from_json);
        if (!check_result(test, record, "read saved active quest payload"))
            return;
        auto saved_rewards = record->content.get_array("rewards");
        if (!check_result(test, saved_rewards, "read saved reward slots") ||
            !test.check(saved_rewards->size() == 2, "disk store contains both reward slots"))
            return;
        saved_rewards->insert(saved_rewards->begin() + 1, Json{});
        auto legacy_content = record->content.set("rewards", std::move(*saved_rewards));
        if (!check_result(test, legacy_content, "add a real legacy null slot"))
            return;
        record->content = std::move(*legacy_content);
        auto legacy = Quest::disk_load(root, record->to_json());
        if (!check_result(test, legacy, "load quest record with historical null reward slot"))
            return;
        test.check((*legacy)->rewards().size() == 2 && (*legacy)->rewards()[0] &&
                       (*legacy)->rewards()[1] &&
                       (*legacy)->rewards()[0]->descriptor() ==
                           (*quest)->rewards()[0]->descriptor() &&
                       (*legacy)->rewards()[1]->descriptor() ==
                           (*quest)->rewards()[1]->descriptor(),
                   "legacy null is filtered without losing or reordering neighboring items");
        auto versions = root.versioning_database();
        if (!check_result(test, versions, "load item versioning for the malformed reward"))
            return;
        auto encoded_null = ItemDescriptor{}.disk_store(**versions);
        if (!check_result(test, encoded_null, "wrap an empty descriptor as a non-null item record"))
            return;
        auto invalid_content = record->content.set("rewards", JsonArray{std::move(*encoded_null)});
        if (!check_result(test, invalid_content, "replace rewards with a wrapped empty item"))
            return;
        record->content = std::move(*invalid_content);
        test.check(!Quest::disk_load(root, record->to_json()),
                   "reject a non-null item record that resolves to null");

        auto bandage = ItemDescriptor::create("bandage", 1);
        auto copper = ItemDescriptor::create("copperbar", 1);
        if (!check_result(test, bandage, "construct first inventory probe") ||
            !check_result(test, copper, "construct second inventory probe"))
            return;
        auto bandage_before = (*player)->has_count_of_item(*bandage);
        auto copper_before = (*player)->has_count_of_item(*copper);
        auto money_before = inventory->currency("money");
        auto count_is = [&](String const& property, int count) {
            return (*player)->get_generic_property(property) == Json(count);
        };
        auto granted_items_once = [&] {
            return (*player)->has_count_of_item(*bandage) == bandage_before + 2 &&
                   (*player)->has_count_of_item(*copper) == copper_before + 4;
        };
        auto callbacks_ran_once = [&] {
            return count_is("completionCalls", 1) && count_is("completionTeardowns", 1) &&
                   (*player)->get_generic_property("completionReentered") == Json(true);
        };

        auto wallet_fault = (*quest)->complete(2);
        if (!test.check(!wallet_fault, "invalid native wallet config escapes completion") ||
            !test.check(granted_items_once() && inventory->currency("money") == money_before,
                        "native wallet failure occurs after real item payout but before "
                        "currency") ||
            !test.check(callbacks_ran_once() && (*quest)->state() == QuestState::Complete,
                        "reentrant complete, fail and abandon leave the outer transition in "
                        "control") ||
            !check_result(test, manager->update(0),
                          "update while an ephemeral completion is pending") ||
            !test.check(manager->find_quest("reward-first") == *quest &&
                            manager->tracked_quest_id() == String("reward-first"),
                        "pending ephemeral quest retains its allocation and tracking"))
            return;

        auto repaired_wallet =
            File::write_file(String("[]"),
                             File::relative_to(*directory, "assets/currencies.config.patch"));
        if (!check_result(test, repaired_wallet, "repair only the wallet asset") ||
            !check_result(test, root.reload(), "reload the repaired wallet"))
            return;
        auto followup_fault = (*quest)->complete();
        if (!test.check(!followup_fault && std::string_view(followup_fault.error().what())
                                               .contains("resolved to null"),
                        "in-process retry advances to the chosen follow-up and propagates its "
                        "construction failure") ||
            !test.check(granted_items_once() && inventory->currency("money") == money_before + 17 &&
                            callbacks_ran_once(),
                        "in-process retry pays currency but neither regifts items nor reruns "
                        "callbacks") ||
            !test.check(!manager->find_quest("reward-second") &&
                            !manager->find_quest("reward-third"),
                        "no follow-up was published by either attempt"))
            return;

        auto pending = manager->disk_store();
        auto repaired_followup = File::write_file(
            String(R"({"id":"reward-last","script":"/reward-proof.lua","showAcceptDialog":false})"),
            File::relative_to(*directory, "assets/reward-last.questtemplate"));
        if (!check_result(test, pending, "save the pending completion after both payouts") ||
            !check_result(test, repaired_followup, "repair the selected follow-up asset") ||
            !check_result(test, root.reload(), "reload the repaired follow-up") ||
            !check_result(test, manager->uninit(), "detach saved quest instances") ||
            !check_result(test, manager->disk_load(*pending),
                          "restore the pending completion from disk") ||
            !check_result(test, manager->init(**player, **world), "attach the reloaded quests"))
            return;
        auto resumed = manager->find_quest("reward-first");
        if (!test.check(resumed && resumed != *quest, "reload constructs a new quest instance") ||
            !check_result(test, resumed->complete(), "resume the reloaded completion") ||
            !check_result(test, resumed->complete(1),
                          "repeat the completed quest with a different follow-up"))
            return;
        auto followup = manager->find_quest("reward-third");
        if (!test.check(followup && followup->state() == QuestState::Active &&
                            followup->quest_arc_position() == 2,
                        "restore and start exactly the originally chosen follow-up"))
            return;
        test.check(!manager->find_quest("reward-second") &&
                       manager->tracked_quest_id() == String("reward-third"),
                   "repeat does not publish a different successor or steal tracking");
        test.check(granted_items_once() && inventory->currency("money") == money_before + 17 &&
                       callbacks_ran_once() && count_is("completionFollowups", 1),
                   "reloaded and repeated completion do not replay payout or callbacks");
        auto restored_arc = followup->quest_arc_descriptor().to_json();
        auto expected_arc = arc.to_json();
        if (!check_result(test, restored_arc, "encode the restored arc") ||
            !check_result(test, expected_arc, "encode the original arc"))
            return;
        test.check(&resumed->quest_arc_descriptor() == &followup->quest_arc_descriptor() &&
                       *restored_arc == *expected_arc,
                   "the restored quest and its follow-up own the same authoritative arc");
        auto first_param = resumed->parameters().find_ref("probe");
        auto next_param = followup->parameters().find_ref("probe");
        if (!test.check(first_param && next_param,
                        "provide independent live parameters for both advances of a shared arc"))
            return;
        auto first_value = first_param->get().to_json().and_then(
            [](Json const& param) { return param.get_string("value"); });
        auto next_value = next_param->get().to_json();
        auto expected_value = probe.to_json();
        if (!check_result(test, next_value, "encode the live successor parameter") ||
            !check_result(test, expected_value, "encode the original successor parameter"))
            return;
        test.check(first_value == String("updated") && *next_value == *expected_value,
                   "a completion script edit persists on its own stage without changing the "
                   "follow-up");

        auto finished = resumed->disk_store().and_then(VersionedJson::from_json);
        if (!check_result(test, finished, "save the fully completed quest"))
            return;
        auto progress = finished->content.find("completionProgress");
        if (!check_result(test, progress, "inspect the finalized save shape") ||
            !test.check(!*progress, "finished quest uses the legacy completed shape"))
            return;
        auto reloaded_complete = Quest::disk_load(root, finished->to_json());
        if (!check_result(test, reloaded_complete, "load the legacy-shaped completed quest") ||
            !check_result(test, (*reloaded_complete)->init(**player, **world, {}),
                          "attach the completed quest"))
            return;
        auto detach_complete = make_scope_exit([&] {
            check_result(test, (*reloaded_complete)->uninit(), "detach the completed quest");
        });
        if (!check_result(test, (*reloaded_complete)->complete(1),
                          "repeat a completed quest after a second load"))
            return;
        test.check(granted_items_once() && inventory->currency("money") == money_before + 17 &&
                       callbacks_ran_once() && count_is("completionFollowups", 1) &&
                       manager->find_quest("reward-third") == followup &&
                       !manager->find_quest("reward-second"),
                   "a saved completed quest is terminal, not an unpaid legacy quest");
    });

const GameTestRegistration manager_disk(
    "QuestDescriptorTest", "ManagerDiskLoadTransactionAndLegacySeeds", [](GameTest& test) {
        auto directory = File::temporary_directory(test.root().random());
        if (!check_result(test, directory, "create private manager disk fixture"))
            return;
        auto cleanup = make_scope_exit([&] {
            check_result(test, File::remove_all(*directory), "remove manager disk fixture");
        });
        if (!check_result(test,
                          File::create_directories(
                              File::relative_to(*directory, "assets/versioning")),
                          "create private versioning asset directory"))
            return;
        auto base_versions = test.root().versioning_database();
        if (!check_result(test, base_versions, "load baseline versioning"))
            return;
        auto base_item = (*base_versions)->make_current_versioned_json("Item", JsonObject{});
        if (!check_result(test, base_item, "read existing Item version"))
            return;
        auto migration_script =
            String(std::format("versioning/Item_{}_questdiskproof_0_1.lua", base_item->version));
        auto root_result =
            test_root(test, *directory,
                      {{"player.config.patch",
                        R"([{"op":"replace","path":"/genericScriptContexts","value":{}}])"},
                       {"manager-disk.questtemplate", R"({"id":"manager-disk"})"},
                       {"versioning/subVersioning.config.patch",
                        R"([{"op":"add","path":"/Item","value":{"questdiskproof":1}}])"},
                       {std::move(migration_script), R"(
        function update(item)
          item.parameters.questDiskProof = sb.makeUuid()
          return item
        end
      )"}});
        if (!check_result(test, root_result, "create manager disk Root"))
            return;
        auto& root = **root_result;
        auto factory = root.player_factory();
        if (!check_result(test, factory, "load player factory"))
            return;
        auto player = (*factory)->create();
        if (!check_result(test, player, "create player"))
            return;
        auto manager = (*player)->quest_manager();
        auto versions = root.versioning_database();
        if (!check_result(test, versions, "load fixture versioning"))
            return;
        auto items = root.item_database();
        if (!check_result(test, items, "warm the Item database before recording RNG"))
            return;

        auto wrap = [&](String const& identifier, Json const& fields) {
            return (*versions)
                ->make_current_versioned_json(identifier, fields)
                .transform(&VersionedJson::to_json);
        };
        auto stage = [&](String const& id, String const& template_id, std::optional<Json> seed = {},
                         Json parameters = JsonObject{}) {
            JsonObject fields{{"questId", id},
                              {"templateId", template_id},
                              {"parameters", std::move(parameters)}};
            if (seed)
                fields.set("seed", std::move(*seed));
            return wrap("QuestDescriptor", std::move(fields));
        };
        auto quest_record = [&](JsonArray stages, Json state,
                                std::size_t arc_position =
                                    0) -> std::expected<Json, StarException> {
            auto arc = wrap("QuestArcDescriptor", JsonObject{{"quests", std::move(stages)},
                                                             {"stagehandUniqueId", "fixture"}});
            if (!arc)
                return std::unexpected(std::move(arc.error()));
            return wrap("Quest", JsonObject{{"state", std::move(state)},
                                            {"arc", std::move(*arc)},
                                            {"arcPos", arc_position},
                                            {"parameters", JsonObject{}},
                                            {"money", 0},
                                            {"rewards", JsonArray{}},
                                            {"lastUpdatedOn", 31}});
        };
        auto explicit_stage = stage("tracked", "manager-disk", Json(723u));
        auto missing_seed = stage("implicit", "manager-disk");
        auto null_seed = stage("null", "manager-disk", Json{});
        auto secondary_stage = stage("secondary", "manager-disk");
        auto missing_template = stage("removed", "removed-manager-disk-template");
        if (!check_result(test, explicit_stage, "wrap explicitly seeded stage") ||
            !check_result(test, missing_seed, "wrap implicitly seeded stage") ||
            !check_result(test, null_seed, "wrap null-seeded stage") ||
            !check_result(test, secondary_stage, "wrap secondary stage") ||
            !check_result(test, missing_template, "wrap missing-template stage"))
            return;
        auto tracked_record =
            quest_record(JsonArray{*explicit_stage, *missing_seed, *null_seed}, "Active");
        auto secondary_record = quest_record(JsonArray{*secondary_stage}, "Active");
        auto skipped_record = quest_record(JsonArray{*missing_seed, *missing_template}, false, 99);
        if (!check_result(test, tracked_record, "wrap tracked quest") ||
            !check_result(test, secondary_record, "wrap secondary quest") ||
            !check_result(test, skipped_record, "wrap skipped quest"))
            return;
        Json const input = JsonObject{{"quests", JsonObject{{"tracked", *tracked_record},
                                                            {"secondary", *secondary_record},
                                                            {"removed", *skipped_record}}},
                                      {"currentQuest", "tracked"}};
        auto input_records =
            input.get("quests").and_then([](Json const& value) { return value.iterate_object(); });
        if (!check_result(test, input_records, "read actual record iteration order"))
            return;

        constexpr std::uint64_t seed = 0xac4b1938562971u;
        RandomService expected(seed);
        std::uint64_t implicit_seed = 0, null_seed_draw = 0, secondary_seed = 0;
        for (auto const& entry : *input_records) {
            auto const& id = entry.first;
            if (id == "tracked") {
                for (int i = 0; i != 4; ++i)
                    (void)expected.next_u64();
                implicit_seed = expected.next_u64();
                null_seed_draw = expected.next_u64();
            } else if (id == "secondary") {
                (void)expected.next_u64();
                secondary_seed = expected.next_u64();
            } else {
                // Includes the stage after the first valid template and stops before
                // state validation or the second round of default draws.
                (void)expected.next_u64();
                (void)expected.next_u64();
            }
        }
        root.random().seed(seed);
        auto loaded = manager->disk_load(input);
        if (!check_result(test, loaded, "restore manager disk fixture"))
            return;
        test.check(root.random().next_u64() == expected.next_u64(),
                   "successful load preserves legacy RNG order");
        auto tracked = manager->find_quest("tracked");
        auto secondary = manager->find_quest("secondary");
        if (!test.check(tracked && secondary, "restore both valid quests"))
            return;
        test.check(!manager->find_quest("removed"),
                   "skip missing template despite invalid saved state");
        test.check(manager->tracked_quest_id() == String("tracked"), "restore tracked ID");
        auto const& arc = tracked->quest_arc_descriptor();
        if (!test.check(arc.quests.size() == 3, "restore all three arc stages"))
            return;
        test.check(arc.stagehandUniqueId == String("fixture"), "restore the arc stagehand");
        test.check(arc.quests[0].seed == 723u, "preserve explicit seed");
        test.check(arc.quests[1].seed == implicit_seed, "absent seed takes the second-pass draw");
        test.check(arc.quests[2].seed == null_seed_draw, "null seed takes the second-pass draw");
        test.check(secondary->quest_descriptor().seed == secondary_seed,
                   "preserve draw order across records");

        if (!check_result(test, manager->preview_dialog(tracked, "complete"),
                          "retain a preview lease"))
            return;
        auto preview = manager->pending_dialog("preview");
        if (!check_result(test, preview, "read the pending preview"))
            return;
        auto token = preview->get_uint("token");
        if (!check_result(test, token, "read preview lease token"))
            return;
        auto before = manager->disk_store();
        if (!check_result(test, before, "save the starting manager state"))
            return;
        test.check(before->get_string("currentQuest") == String("tracked"),
                   "preserve the currentQuest disk field");
        root.random().seed(seed);
        expected.seed(seed);
        for (int i = 0; i != 6; ++i)
            (void)expected.next_u64();
        auto invalid_current =
            manager->disk_load(JsonObject{{"quests", JsonObject{{"tracked", *tracked_record}}},
                                          {"currentQuest", true}});
        test.check(!invalid_current, "reject a non-string currentQuest");
        test.check(root.random().next_u64() == expected.next_u64(),
                   "validate currentQuest after the legacy draws");
        test.check(manager->find_quest("tracked") == tracked &&
                       manager->find_quest("secondary") == secondary,
                   "invalid currentQuest preserves both original quest allocations");
        test.check(manager->tracked_quest_id() == String("tracked"),
                   "invalid currentQuest preserves tracking");
        test.check(manager->dialog_valid(*token), "invalid currentQuest preserves dialog lease");
        auto after = manager->disk_store();
        if (!check_result(test, after, "save the retained manager"))
            return;
        test.check(*after == *before, "invalid currentQuest preserves subsequent disk output");

        auto invalid_state = quest_record(JsonArray{*missing_seed}, false);
        auto invalid_position = quest_record(JsonArray{*missing_seed}, "Active", 1);
        auto malformed_stage = stage("malformed", "manager-disk", {}, false);
        if (!check_result(test, invalid_state, "wrap malformed-state quest") ||
            !check_result(test, invalid_position, "wrap out-of-range-position quest") ||
            !check_result(test, malformed_stage, "wrap stage with malformed parameters"))
            return;
        auto invalid_arc = quest_record(JsonArray{*missing_template, *malformed_stage}, "Active");
        if (!check_result(test, invalid_arc, "wrap malformed arc containing a removed template"))
            return;
        for (auto const& [record, draws] :
             {std::pair{*invalid_state, 1}, std::pair{*invalid_arc, 1},
              std::pair{*invalid_position, 2}}) {
            root.random().seed(seed);
            expected.seed(seed);
            for (int i = 0; i != draws; ++i)
                (void)expected.next_u64();
            test.check(!manager->disk_load(JsonObject{{"quests", JsonObject{{"bad", record}}}}),
                       "reject malformed quest");
            test.check(root.random().next_u64() == expected.next_u64(),
                       "malformed quest preserves legacy RNG error boundary");
            test.check(manager->find_quest("tracked") == tracked && manager->dialog_valid(*token),
                       "malformed quest leaves the old quest and lease intact");
        }

        auto legacy_item =
            (*versions)->make_current_versioned_json("Item",
                                                     JsonObject{{"name", "bandage"},
                                                                {"count", 1},
                                                                {"parameters", JsonObject{}}});
        if (!check_result(test, legacy_item, "write current nested Item wrapper") ||
            !test.check(legacy_item->subVersions.value("questdiskproof") == 1u,
                        "fixture installs Item migration"))
            return;
        legacy_item->subVersions["questdiskproof"] = 0;
        auto migrating_stage =
            stage("migration", "manager-disk", {},
                  JsonObject{
                      {"probe", JsonObject{{"type", "item"}, {"item", legacy_item->to_json()}}}});
        if (!check_result(test, migrating_stage, "wrap stage containing legacy Item"))
            return;
        auto migrating_record = quest_record(JsonArray{*migrating_stage}, "Active");
        if (!check_result(test, migrating_record, "wrap quest containing the migrating stage"))
            return;
        root.random().seed(seed);
        expected.seed(seed);
        (void)Uuid(expected);
        (void)expected.next_u64();
        auto second_uuid = Uuid(expected).hex();
        auto second_seed = expected.next_u64();
        auto migrated_load = manager->disk_load(
            JsonObject{{"quests", JsonObject{{"migration", *migrating_record}}}});
        if (!check_result(test, migrated_load, "restore quest with nested Item migration"))
            return;
        test.check(root.random().next_u64() == expected.next_u64(),
                   "nested migration replays both RNG passes");
        auto migrated = manager->find_quest("migration");
        if (!test.check(static_cast<bool>(migrated), "publish the migrated quest"))
            return;
        test.check(migrated->quest_descriptor().seed == second_seed,
                   "migrated arc retains the second seed draw");
        auto probe = migrated->quest_descriptor().parameters.find_ref("probe");
        if (!test.check(probe && std::holds_alternative<QuestItem>(probe->get().detail),
                        "restore nested Item parameter"))
            return;
        test.check(std::get<QuestItem>(probe->get().detail)
                           .parameters.get_string("questDiskProof") == second_uuid,
                   "restore the result of the second nested Item migration");
        test.check(!manager->tracked_quest_id() && !manager->dialog_valid(*token) &&
                       !manager->find_quest("tracked"),
                   "successful replacement clears prior tracking, leases, and quests");
    });

}  // namespace
