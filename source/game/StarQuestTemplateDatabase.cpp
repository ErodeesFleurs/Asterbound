import std;
import star.json;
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
    auto id = config.get_string("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    result->template_id = std::move(*id);
    auto title = config.get_string("title", "");
    if (!title)
        return std::unexpected(std::move(title.error()));
    result->title = std::move(*title);
    auto text = config.get_string("text", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    result->text = std::move(*text);
    auto completion = config.get_string("completionText", "");
    if (!completion)
        return std::unexpected(std::move(completion.error()));
    result->completion_text = std::move(*completion);
    auto failure = config.get_string("failureText", "");
    if (!failure)
        return std::unexpected(std::move(failure.error()));
    result->failure_text = std::move(*failure);
    auto parameters = config.find("parameters");
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters && !parameters->value().get().is_null()) {
        auto entries = parameters->value().get().iterate_object();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, entry] : *entries) {
            auto type = entry.get_string("type");
            if (!type)
                return std::unexpected(std::move(type.error()));
            auto example = entry.find("example");
            if (!example)
                return std::unexpected(std::move(example.error()));
            if (*example)
                result->parameter_examples.try_emplace(name, std::move(*type),
                                                       example->value().get());
        }
    }
    auto money_range = config.find("moneyRange");
    if (!money_range)
        return std::unexpected(std::move(money_range.error()));
    if (*money_range) {
        auto range = json_to_vec2u(money_range->value().get());
        if (!range)
            return std::unexpected(std::move(range.error()));
        result->money_range = *range;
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
    auto reward_parameters = config.find("rewardParameters");
    if (!reward_parameters)
        return std::unexpected(std::move(reward_parameters.error()));
    if (*reward_parameters) {
        auto reward_names = json_to_string_list(reward_parameters->value().get());
        if (!reward_names)
            return std::unexpected(std::move(reward_names.error()));
        result->reward_parameters = std::move(*reward_names);
    }
    auto cinema = config.opt_string("completionCinema");
    if (!cinema)
        return std::unexpected(std::move(cinema.error()));
    result->completion_cinema = std::move(*cinema);
    auto can_be_abandoned = config.get_bool("canBeAbandoned", true);
    if (!can_be_abandoned)
        return std::unexpected(std::move(can_be_abandoned.error()));
    result->can_be_abandoned = *can_be_abandoned;
    auto ephemeral = config.get_bool("ephemeral", false);
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    result->ephemeral = *ephemeral;
    auto show_in_log = config.get_bool("showInLog", true);
    if (!show_in_log)
        return std::unexpected(std::move(show_in_log.error()));
    result->show_in_log = *show_in_log;
    auto show_accept_dialog = config.get_bool("showAcceptDialog", true);
    if (!show_accept_dialog)
        return std::unexpected(std::move(show_accept_dialog.error()));
    result->show_accept_dialog = *show_accept_dialog;
    auto show_complete_dialog = config.get_bool("showCompleteDialog", true);
    if (!show_complete_dialog)
        return std::unexpected(std::move(show_complete_dialog.error()));
    result->show_complete_dialog = *show_complete_dialog;
    auto show_fail_dialog = config.get_bool("showFailDialog", true);
    if (!show_fail_dialog)
        return std::unexpected(std::move(show_fail_dialog.error()));
    result->show_fail_dialog = *show_fail_dialog;
    auto main_quest = config.get_bool("mainQuest", false);
    if (!main_quest)
        return std::unexpected(std::move(main_quest.error()));
    result->main_quest = *main_quest;
    auto hide_cross_server = config.get_bool("hideCrossServer", false);
    if (!hide_cross_server)
        return std::unexpected(std::move(hide_cross_server.error()));
    result->hide_cross_server = *hide_cross_server;
    auto giver = config.get_string("questGiverIndicator", "questgiver");
    if (!giver)
        return std::unexpected(std::move(giver.error()));
    result->quest_giver_indicator = std::move(*giver);
    auto receiver = config.get_string("questReceiverIndicator", "questreceiver");
    if (!receiver)
        return std::unexpected(std::move(receiver.error()));
    result->quest_receiver_indicator = std::move(*receiver);
    auto prerequisites = config.find("prerequisites");
    if (!prerequisites)
        return std::unexpected(std::move(prerequisites.error()));
    if (*prerequisites) {
        auto prerequisite_names = json_to_string_list(prerequisites->value().get());
        if (!prerequisite_names)
            return std::unexpected(std::move(prerequisite_names.error()));
        result->prerequisite_quests = std::move(*prerequisite_names);
    }
    auto level = config.opt_uint("requiredShipLevel");
    if (!level)
        return std::unexpected(std::move(level.error()));
    if (*level) {
        if (!std::in_range<unsigned>(level->value()))
            return std::unexpected(
                JsonException::format("requiredShipLevel must be between 0 and {}",
                                      std::numeric_limits<unsigned>::max()));
        result->required_ship_level = static_cast<unsigned>(level->value());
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
        result->required_items = std::move(*descriptors);
    }
    auto delta = config.get_uint("updateDelta", 10);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    if (!std::in_range<unsigned>(*delta))
        return std::unexpected(JsonException::format("updateDelta must be between 0 and {}",
                                                     std::numeric_limits<unsigned>::max()));
    result->update_delta = static_cast<unsigned>(*delta);
    auto script = config.opt_string("script");
    if (!script)
        return std::unexpected(std::move(script.error()));
    result->script = std::move(*script);
    auto script_config = config.find("scriptConfig");
    if (!script_config)
        return std::unexpected(std::move(script_config.error()));
    if (*script_config && !script_config->value().get().is_null()) {
        auto const& value = script_config->value().get();
        if (!value.is_type(Json::Type::Object))
            return std::unexpected(
                JsonException::format("Improper conversion to JsonObject from {}",
                                      value.type_name()));
        result->script_config = value;
    } else {
        static Json const empty_script_config = JsonObject{};
        result->script_config = empty_script_config;
    }
    auto gui = config.opt("guiConfigs");
    if (!gui)
        return std::unexpected(std::move(gui.error()));
    if (*gui) {
        auto new_quest = (**gui).opt_string("newQuest");
        if (!new_quest)
            return std::unexpected(std::move(new_quest.error()));
        result->new_quest_gui_config = std::move(*new_quest);
        auto complete = (**gui).opt_string("questComplete");
        if (!complete)
            return std::unexpected(std::move(complete.error()));
        result->quest_complete_gui_config = std::move(*complete);
        auto failed = (**gui).opt_string("questFailed");
        if (!failed)
            return std::unexpected(std::move(failed.error()));
        result->quest_failed_gui_config = std::move(*failed);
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
            auto const& id = (*quest)->template_id;
            if (!database->m_templates.try_emplace(id, std::move(*quest)).second)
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
    auto result = lookup_template(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result == m_templates.end())
        return std::shared_ptr<QuestTemplate const>{};
    return (*result)->second;
}

std::expected<std::optional<std::reference_wrapper<QuestTemplate const>>, StarException>
QuestTemplateDatabase::find_quest_template(String const& id) const& {
    auto result = lookup_template(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result == m_templates.end())
        return std::nullopt;
    return std::cref(*(*result)->second);
}

std::expected<QuestTemplateDatabase::TemplateMap::const_iterator, StarException>
QuestTemplateDatabase::lookup_template(String const& id) const {
    auto result = m_templates.find(id);
    if (result != m_templates.end())
        return result;
    auto logged = m_logger.error("No quest template found for id '{}'", id);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return result;
}
}  // namespace Star
