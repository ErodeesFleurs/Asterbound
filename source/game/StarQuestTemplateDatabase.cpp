import std;
import star.json;
import star.json_codec;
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
    auto id = config.get<String>("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    result->templateId = std::move(*id);
    auto title = config.get<String>("title", "");
    if (!title)
        return std::unexpected(std::move(title.error()));
    result->title = std::move(*title);
    auto text = config.get<String>("text", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    result->text = std::move(*text);
    auto completion = config.get<String>("completionText", "");
    if (!completion)
        return std::unexpected(std::move(completion.error()));
    result->completionText = std::move(*completion);
    auto failure = config.get<String>("failureText", "");
    if (!failure)
        return std::unexpected(std::move(failure.error()));
    result->failureText = std::move(*failure);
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
    auto rewardParameters = config.find("rewardParameters");
    if (!rewardParameters)
        return std::unexpected(std::move(rewardParameters.error()));
    if (*rewardParameters) {
        auto rewardNames = json_decode<StringList>(rewardParameters->value().get());
        if (!rewardNames)
            return std::unexpected(std::move(rewardNames.error()));
        result->rewardParameters = std::move(*rewardNames);
    }
    auto cinema = config.opt<String>("completionCinema");
    if (!cinema)
        return std::unexpected(std::move(cinema.error()));
    result->completionCinema = std::move(*cinema);
    auto canBeAbandoned = config.get<bool>("canBeAbandoned", true);
    if (!canBeAbandoned)
        return std::unexpected(std::move(canBeAbandoned.error()));
    result->canBeAbandoned = *canBeAbandoned;
    auto ephemeral = config.get<bool>("ephemeral", false);
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    result->ephemeral = *ephemeral;
    auto showInLog = config.get<bool>("showInLog", true);
    if (!showInLog)
        return std::unexpected(std::move(showInLog.error()));
    result->showInLog = *showInLog;
    auto showAcceptDialog = config.get<bool>("showAcceptDialog", true);
    if (!showAcceptDialog)
        return std::unexpected(std::move(showAcceptDialog.error()));
    result->showAcceptDialog = *showAcceptDialog;
    auto showCompleteDialog = config.get<bool>("showCompleteDialog", true);
    if (!showCompleteDialog)
        return std::unexpected(std::move(showCompleteDialog.error()));
    result->showCompleteDialog = *showCompleteDialog;
    auto showFailDialog = config.get<bool>("showFailDialog", true);
    if (!showFailDialog)
        return std::unexpected(std::move(showFailDialog.error()));
    result->showFailDialog = *showFailDialog;
    auto mainQuest = config.get<bool>("mainQuest", false);
    if (!mainQuest)
        return std::unexpected(std::move(mainQuest.error()));
    result->mainQuest = *mainQuest;
    auto hideCrossServer = config.get<bool>("hideCrossServer", false);
    if (!hideCrossServer)
        return std::unexpected(std::move(hideCrossServer.error()));
    result->hideCrossServer = *hideCrossServer;
    auto giver = config.get<String>("questGiverIndicator", "questgiver");
    if (!giver)
        return std::unexpected(std::move(giver.error()));
    result->questGiverIndicator = std::move(*giver);
    auto receiver = config.get<String>("questReceiverIndicator", "questreceiver");
    if (!receiver)
        return std::unexpected(std::move(receiver.error()));
    result->questReceiverIndicator = std::move(*receiver);
    auto prerequisites = config.find("prerequisites");
    if (!prerequisites)
        return std::unexpected(std::move(prerequisites.error()));
    if (*prerequisites) {
        auto prerequisiteNames = json_decode<StringList>(prerequisites->value().get());
        if (!prerequisiteNames)
            return std::unexpected(std::move(prerequisiteNames.error()));
        result->prerequisiteQuests = std::move(*prerequisiteNames);
    }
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
        auto newQuest = (**gui).opt<String>("newQuest");
        if (!newQuest)
            return std::unexpected(std::move(newQuest.error()));
        result->newQuestGuiConfig = std::move(*newQuest);
        auto complete = (**gui).opt<String>("questComplete");
        if (!complete)
            return std::unexpected(std::move(complete.error()));
        result->questCompleteGuiConfig = std::move(*complete);
        auto failed = (**gui).opt<String>("questFailed");
        if (!failed)
            return std::unexpected(std::move(failed.error()));
        result->questFailedGuiConfig = std::move(*failed);
    }
    return std::shared_ptr<QuestTemplate const>(std::move(result));
}

std::expected<std::shared_ptr<QuestTemplateDatabase>, StarException>
QuestTemplateDatabase::create(Assets const& assets, Logger& logger) {
    auto database = std::make_shared<QuestTemplateDatabase>(ConstructionKey{}, logger);
    auto files = assets.scan_extension("questtemplate");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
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
    auto logged = logger_.error("No quest template found for id '{}'", id);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return result;
}
}  // namespace Star
