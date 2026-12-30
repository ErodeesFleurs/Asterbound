import std;
import star.json;
import star.json_schema;
import star.vector;
import star.json_extra;
import star.string;
import star.format;
import star.logging;
import star.item_descriptor;
import star.assets;
import star.quest_template_database;
namespace Star {
std::expected<std::shared_ptr<QuestTemplate const>, StarException>
QuestTemplate::create(Json const& config) {
    auto result = std::make_shared<QuestTemplate>(ConstructionKey{});
    result->config = config;
    using namespace json_fields;
    using T = QuestTemplate;
    constexpr auto HEADER =
        json_read_schema(read_required("id", &T::templateId), read_defaulted("title", &T::title),
                         read_defaulted("text", &T::text),
                         read_defaulted("completionText", &T::completionText),
                         read_defaulted("failureText", &T::failureText));
    if (auto read = HEADER.read_into(config, *result); !read)
        return std::unexpected(std::move(read.error()));
    auto parameters = config.find("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters && !parameters->value().get().is_null()) {
        auto entries = parameters->value().get().iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, entry] : *entries) {
            auto type = entry.get<String>("type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto example = entry.find("example");
            if (!example)
                return std::unexpected(std::move(example.error()));
            if (*example)
                result->parameterExamples.try_emplace(name, std::move(*type),
                                                      example->value().get());
        }
    }
    auto moneyRange = config.find("moneyRange");
    if (!moneyRange)
        return std::unexpected(std::move(moneyRange.error()));
    if (*moneyRange) {
        auto range = json_decode<Vec2U>(moneyRange->value().get());
        if (!range)
            return std::unexpected(std::move(range.error()));
        result->moneyRange = *range;
    }
    auto rewards = config.find("rewards");
    if (!rewards)
        return std::unexpected(std::move(rewards.error()));
    if (*rewards && !(**rewards).get().is_null()) {
        auto options = (**rewards).get().iterate_array();
        if (!options)
            return std::unexpected(std::move(options.error()));
        for (auto const& option : *options) {
            auto items = json_to_list<ItemDescriptor>(option, [](Json const& entry) {
                return ItemDescriptor::create(entry);
            });
            if (!items)
                return std::unexpected(std::move(items.error()));
            result->rewards.push_back(std::move(*items));
        }
    }
    constexpr auto OPTIONS =
        json_read_schema(read_if_present("rewardParameters", &T::rewardParameters),
                         read_optional("completionCinema", &T::completionCinema),
                         read_defaulted("canBeAbandoned", &T::canBeAbandoned, true),
                         read_defaulted("ephemeral", &T::ephemeral, false),
                         read_defaulted("showInLog", &T::showInLog, true),
                         read_defaulted("showAcceptDialog", &T::showAcceptDialog, true),
                         read_defaulted("showCompleteDialog", &T::showCompleteDialog, true),
                         read_defaulted("showFailDialog", &T::showFailDialog, true),
                         read_defaulted("mainQuest", &T::mainQuest, false),
                         read_defaulted("hideCrossServer", &T::hideCrossServer, false),
                         read_defaulted("questGiverIndicator", &T::questGiverIndicator,
                                        std::string_view("questgiver")),
                         read_defaulted("questReceiverIndicator", &T::questReceiverIndicator,
                                        std::string_view("questreceiver")),
                         read_if_present("prerequisites", &T::prerequisiteQuests));
    if (auto read = OPTIONS.read_into(config, *result); !read)
        return std::unexpected(std::move(read.error()));
    auto level = config.opt<std::uint64_t>("requiredShipLevel");
    if (!level)
        return std::unexpected(std::move(level.error()));
    if (*level) {
        if (!std::in_range<unsigned>(level->value()))
            return std::unexpected(
                JsonException::format("requiredShipLevel must be between 0 and {}",
                                      std::numeric_limits<unsigned>::max()));
        result->requiredShipLevel = static_cast<unsigned>(level->value());
    }
    auto items = config.find("requiredItems");
    if (!items)
        return std::unexpected(std::move(items.error()));
    if (*items && !(**items).get().is_null()) {
        auto descriptors = json_to_list<ItemDescriptor>((**items).get(), [](Json const& entry) {
            return ItemDescriptor::create(entry);
        });
        if (!descriptors)
            return std::unexpected(std::move(descriptors.error()));
        result->requiredItems = std::move(*descriptors);
    }
    auto delta = config.get<std::uint64_t>("updateDelta", 10);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    if (!std::in_range<unsigned>(*delta))
        return std::unexpected(JsonException::format("updateDelta must be between 0 and {}",
                                                     std::numeric_limits<unsigned>::max()));
    result->updateDelta = static_cast<unsigned>(*delta);
    auto script = config.opt<String>("script");
    if (!script)
        return std::unexpected(std::move(script.error()));
    result->script = std::move(*script);
    auto scriptConfig = config.find("scriptConfig");
    if (!scriptConfig)
        return std::unexpected(std::move(scriptConfig.error()));
    if (*scriptConfig && !scriptConfig->value().get().is_null()) {
        auto const& value = scriptConfig->value().get();
        if (!value.is_type(Json::Type::Object))
            return std::unexpected(
                JsonException::format("Improper conversion to JsonObject from {}",
                                      value.type_name()));
        result->scriptConfig = value;
    } else {
        static Json const emptyScriptConfig = JsonObject{};
        result->scriptConfig = emptyScriptConfig;
    }
    auto gui = config.opt("guiConfigs");
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    if (*gui) {
        constexpr auto DIALOGS =
            json_read_schema(read_optional("newQuest", &T::newQuestGuiConfig),
                             read_optional("questComplete", &T::questCompleteGuiConfig),
                             read_optional("questFailed", &T::questFailedGuiConfig));
        if (auto read = DIALOGS.read_into(**gui, *result); !read)
            return std::unexpected(std::move(read.error()));
    }
    return std::shared_ptr<QuestTemplate const>(std::move(result));
}

std::expected<std::shared_ptr<QuestTemplateDatabase>, StarException>
QuestTemplateDatabase::create(Assets const& assets, Logger& logger) {
    auto database = std::make_shared<QuestTemplateDatabase>(ConstructionKey{}, logger);
    auto files = assets.scan_extension("questtemplate");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& file : files->get()) {
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto config = assets.json(file.string());
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto quest = QuestTemplate::create(*config);
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            auto const& id = (*quest)->templateId;
            if (!database->templates_.try_emplace(id, std::move(*quest)).second)
                return std::unexpected(
                    StarException(Star::format("Duplicate quest template '{}'", id)));
            return {};
        }();
        if (!loaded)
            return std::unexpected(assets.with_asset_context(std::move(loaded.error()),
                                                             file.string(),
                                                             "Loading quest template"));
    }
    return database;
}

std::expected<std::shared_ptr<QuestTemplate const>, StarException>
QuestTemplateDatabase::quest_template(String const& id) const {
    auto result = lookup_template_(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result == templates_.end())
        return std::shared_ptr<QuestTemplate const>{};
    return (*result)->second;
}

std::expected<std::optional<std::reference_wrapper<QuestTemplate const>>, StarException>
QuestTemplateDatabase::find_quest_template(String const& id) const& {
    auto result = lookup_template_(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result == templates_.end())
        return std::nullopt;
    return std::cref(*(*result)->second);
}

std::expected<QuestTemplateDatabase::TemplateMap::const_iterator, StarException>
QuestTemplateDatabase::lookup_template_(String const& id) const {
    auto result = templates_.find(id);
    if (result != templates_.end())
        return result;
    if (auto logged = logger_.error("No quest template found for id '{}'", id); !logged)
        return std::unexpected(std::move(logged.error()));
    return result;
}
}  // namespace Star
