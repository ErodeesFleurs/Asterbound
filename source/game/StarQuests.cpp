import std;
import star.algorithm;
import star.assets;
import star.bi_map;
import star.casting;
import star.celestial_lua_bindings;
import star.client_context;
import star.config_lua_bindings;
import star.damage_types;
import star.drawable;
import star.entity;
import star.entity_lua_bindings;
import star.format;
import star.game_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.json_extra;
import star.list;
import star.lua;
import star.lua_actor_movement_component;
import star.lua_components;
import star.map;
import star.message_types;
import star.monster;
import star.npc;
import star.object;
import star.object_database;
import star.player;
import star.player_inventory;
import star.player_lua_bindings;
import star.portrait_entity;
import star.quest_descriptor;
import star.quest_manager;
import star.quest_template_database;
import star.quests;
import star.random;
import star.root;
import star.set;
import star.status_controller_lua_bindings;
import star.string;
import star.system_world;
import star.universe_client;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world;

namespace Star {

extern std::expected<EnumMap<QuestState>, StarException> const quest_state_names =
    EnumMap<QuestState>::create({{QuestState::New, "New"},
                                 {QuestState::Offer, "Offer"},
                                 {QuestState::Active, "Active"},
                                 {QuestState::Complete, "Complete"},
                                 {QuestState::Failed, "Failed"}});

namespace {
std::uint64_t next_quest_presentation_revision() {
    // Replacing a quest with the same stable ID must invalidate its consumers,
    // even when neither old nor new object has received a script mutation.
    static std::atomic<std::uint64_t> revision{0};
    return revision.fetch_add(1, std::memory_order_relaxed) + 1;
}

std::expected<Json, StarException> full_portrait_json(PortraitEntity const& entity) {
    auto drawables = entity.portrait(PortraitMode::Full);
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    return json_from_list(*drawables, [](Drawable const& drawable) { return drawable.to_json(); });
}
}  // namespace

Quest::Quest(ConstructionKey, Root& root)
    : m_root(root),
      m_state(QuestState::New),
      m_inited(false),
      m_show_dialog(false),
      m_arc_pos(0),
      m_display_parameters{},
      m_money(0),
      m_last_updated_on(),
      m_unread(true),
      m_can_turn_in(false),
      m_presentation_revision(next_quest_presentation_revision()),
      m_portrait_revision(m_presentation_revision),
      m_rewards_revision(m_presentation_revision),
      m_state_revision(m_presentation_revision),
      m_script_component(root) {}

Quest::DisplayParameters Quest::DisplayParameters::from_template(QuestTemplate const& config) {
    return {.ephemeral = config.ephemeral,
            .show_in_log = config.show_in_log,
            .show_accept_dialog = config.show_accept_dialog,
            .show_complete_dialog = config.show_complete_dialog,
            .show_fail_dialog = config.show_fail_dialog,
            .main_quest = config.main_quest,
            .hide_cross_server = config.hide_cross_server};
}

std::expected<Quest::IndicatorDefaults, StarException>
Quest::load_indicator_defaults(Root& root,
                               std::optional<std::reference_wrapper<DiskCatalogs>> catalogs) {
    if (catalogs && catalogs->get().indicator_defaults)
        return *catalogs->get().indicator_defaults;

    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto tracked = (*assets)->json("/quests/quests.config:trackedCustomIndicator");
    if (!tracked)
        return std::unexpected(std::move(tracked.error()));
    auto tracked_string = tracked->to_string();
    if (!tracked_string)
        return std::unexpected(std::move(tracked_string.error()));
    auto untracked = (*assets)->json("/quests/quests.config:untrackedCustomIndicator");
    if (!untracked)
        return std::unexpected(std::move(untracked.error()));
    auto untracked_string = untracked->to_string();
    if (!untracked_string)
        return std::unexpected(std::move(untracked_string.error()));
    IndicatorDefaults defaults{std::move(*tracked_string), std::move(*untracked_string)};
    if (catalogs)
        catalogs->get().indicator_defaults = defaults;
    return defaults;
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::create(Root& root, QuestArcDescriptor arc, std::size_t arc_pos, Player& player) {
    return create_from_arc(root, std::make_shared<QuestArcDescriptor const>(std::move(arc)),
                           arc_pos, player);
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::create_from_arc(Root& root, std::shared_ptr<QuestArcDescriptor const> arc,
                       std::size_t arc_pos, Player& player,
                       std::optional<std::reference_wrapper<Json const>> portrait) {
    auto quest = std::make_shared<Quest>(ConstructionKey{}, root);
    auto defaults = load_indicator_defaults(root, {});
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    quest->m_indicator_defaults = std::move(*defaults);
    quest->m_last_updated_on = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (arc_pos >= arc->quests.size())
        return std::unexpected(
            StarException::format("Quest arc position {} out of range", arc_pos));
    quest->m_arc = std::move(arc);
    quest->m_arc_pos = arc_pos;
    auto items = root.itemDatabase();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto config = quest->get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& qt = **config;
    quest->m_parameters = quest->quest_descriptor().parameters;
    quest->m_display_parameters = DisplayParameters::from_template(qt);
    auto parameter = quest->set_entity_parameter("player", player, portrait);
    if (!parameter)
        return std::unexpected(std::move(parameter.error()));
    auto money = root.random().uniform_uint(qt.money_range[0], qt.money_range[1]);
    if (!money)
        return std::unexpected(std::move(money.error()));
    if (!std::in_range<std::size_t>(*money))
        return std::unexpected(StarException::format("Quest '{}' money reward overflows the total",
                                                     quest->quest_id()));
    quest->m_money = *money;
    if (!qt.rewards.empty()) {
        auto rewards = root.random().sample_ref(qt.rewards);
        if (!rewards)
            return std::unexpected(std::move(rewards.error()));
        for (auto const& descriptor : rewards->get()) {
            auto item = (*items)->item(descriptor);
            if (!item)
                return std::unexpected(std::move(item.error()));
            if (!*item) {
                return std::unexpected(
                    StarException::format("Quest '{}' reward at index {} resolved to null",
                                          quest->quest_id(), quest->m_rewards.size()));
            }
            quest->m_rewards.push_back(std::move(*item));
        }
    }
    for (auto const& name : qt.reward_parameters) {
        auto parameter = quest->m_parameters.find_ref(name);
        if (!parameter)
            continue;
        if (std::holds_alternative<QuestItem>(parameter->get().detail)) {
            auto descriptor = std::get<QuestItem>(parameter->get().detail).descriptor();
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto added = quest->add_reward(*descriptor);
            if (!added)
                return std::unexpected(std::move(added.error()));
        } else if (std::holds_alternative<QuestItemList>(parameter->get().detail)) {
            for (auto const& item : std::get<QuestItemList>(parameter->get().detail)) {
                auto added = quest->add_reward(item);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
        } else
            return std::unexpected(
                StarException::format("Quest parameter {} cannot be used as a reward parameter",
                                      name));
    }
    quest->m_title = qt.title;
    quest->m_text = qt.text;
    quest->m_completion_text = qt.completion_text;
    quest->m_failure_text = qt.failure_text;
    return quest;
}

std::expected<std::shared_ptr<Quest>, StarException> Quest::disk_load(Root& root,
                                                                      Json const& record) {
    return disk_load(root, record, std::nullopt);
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::disk_load(Root& root, Json const& record,
                 std::optional<std::reference_wrapper<DiskCatalogs>> catalogs) {
    auto read_record = [&record](VersioningDatabase const& versions,
                                 std::optional<std::reference_wrapper<bool>> migration_used = {})
        -> std::expected<Json, StarException> {
        auto versioned = VersionedJson::fromJson(record);
        if (!versioned)
            return std::unexpected(std::move(versioned.error()));
        return versions.loadVersionedJson(*versioned, "Quest", std::nullopt, migration_used);
    };

    std::expected<Json, StarException> store;
    std::optional<QuestArcDescriptor> inspected_arc;
    List<std::size_t> default_seed_indices;
    if (catalogs) {
        bool migration_used = false;
        store = read_record(catalogs->get().versions, std::ref(migration_used));
        if (!store)
            return std::unexpected(std::move(store.error()));
        auto arc_json = store->get("arc");
        if (!arc_json)
            return std::unexpected(std::move(arc_json.error()));
        auto arc =
            QuestArcDescriptor::disk_load(root, *arc_json, default_seed_indices, migration_used);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        // Preserve the legacy discard rule, but never discard an unsettled payout.
        for (auto const& descriptor : arc->quests) {
            auto quest_template =
                catalogs->get().templates.find_quest_template(descriptor.template_id);
            if (!quest_template)
                return std::unexpected(std::move(quest_template.error()));
            if (!*quest_template) {
                auto completion = store->opt("completionProgress");
                if (!completion)
                    return std::unexpected(std::move(completion.error()));
                if (!*completion)
                    return nullptr;
            }
        }
        // Upgrade scripts can consult game RNG or return different data on each
        // invocation. Keep the legacy second read when any script ran.
        if (!migration_used)
            inspected_arc = std::move(*arc);
    }

    auto quest = std::make_shared<Quest>(ConstructionKey{}, root);
    auto defaults = load_indicator_defaults(root, catalogs);
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    quest->m_indicator_defaults = std::move(*defaults);
    if (!inspected_arc) {
        auto versions = root.versioningDatabase();
        if (!versions)
            return std::unexpected(std::move(versions.error()));
        store = read_record(**versions);
        if (!store)
            return std::unexpected(std::move(store.error()));
    }
    auto state_name = store->get_string("state");
    if (!state_name)
        return std::unexpected(std::move(state_name.error()));
    if (!quest_state_names)
        return std::unexpected(quest_state_names.error());
    auto state = quest_state_names->get_left(*state_name);
    if (!state)
        return std::unexpected(std::move(state.error()));
    quest->m_state = state->get();
    if (inspected_arc) {
        // The second pass followed indicator/state validation and supplied the
        // final implicit seeds, while explicit seeds still consumed a draw.
        auto next_default = default_seed_indices.begin();
        for (std::size_t i = 0; i < inspected_arc->quests.size(); ++i) {
            auto seed = root.random().next_u64();
            if (next_default != default_seed_indices.end() && *next_default == i) {
                inspected_arc->quests[i].seed = seed;
                ++next_default;
            }
        }
        quest->m_arc = std::make_shared<QuestArcDescriptor const>(std::move(*inspected_arc));
    } else {
        auto arc_json = store->get("arc");
        if (!arc_json)
            return std::unexpected(std::move(arc_json.error()));
        auto arc = QuestArcDescriptor::disk_load(root, *arc_json);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        quest->m_arc = std::make_shared<QuestArcDescriptor const>(std::move(*arc));
    }
    auto position = store->get_uint("arcPos");
    if (!position)
        return std::unexpected(std::move(position.error()));
    if (*position >= quest->m_arc->quests.size())
        return std::unexpected(
            StarException::format("Quest arc position {} out of range", *position));
    quest->m_arc_pos = *position;
    auto parameters_json = store->get("parameters");
    if (!parameters_json)
        return std::unexpected(std::move(parameters_json.error()));
    auto parameters = quest_params_disk_load(root, *parameters_json);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    quest->m_parameters = std::move(*parameters);
    auto world_name = store->opt_string("worldId");
    if (!world_name)
        return std::unexpected(std::move(world_name.error()));
    if (*world_name) {
        auto world = parseWorldId(**world_name);
        if (!world)
            return std::unexpected(std::move(world.error()));
        quest->m_world_id = std::move(*world);
    }
    auto location_json = store->opt("location");
    if (!location_json)
        return std::unexpected(std::move(location_json.error()));
    if (*location_json) {
        auto system_json = (**location_json).get("system");
        if (!system_json)
            return std::unexpected(std::move(system_json.error()));
        auto system = json_to_vec3i(*system_json);
        if (!system)
            return std::unexpected(std::move(system.error()));
        auto value = (**location_json).get("location");
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto location = jsonToSystemLocation(*value);
        if (!location)
            return std::unexpected(std::move(location.error()));
        quest->m_location = std::make_pair(*system, std::move(*location));
    }
    auto uuid_string = store->opt_string("serverUuid");
    if (!uuid_string)
        return std::unexpected(std::move(uuid_string.error()));
    if (*uuid_string) {
        auto uuid = Uuid::from_hex((**uuid_string).utf8());
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        quest->m_server_uuid = std::move(*uuid);
    }
    auto money = store->get_uint("money");
    if (!money)
        return std::unexpected(std::move(money.error()));
    if (!std::in_range<std::size_t>(*money))
        return std::unexpected(StarException::format("Quest '{}' money reward overflows the total",
                                                     quest->quest_id()));
    quest->m_money = *money;
    auto items = root.itemDatabase();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto rewards = store->get_array("rewards");
    if (!rewards)
        return std::unexpected(std::move(rewards.error()));
    for (std::size_t index = 0; index < rewards->size(); ++index) {
        auto const& entry = (*rewards)[index];
        // Older runtimes saved a null Item pointer as a literal null array slot.
        if (entry.is_null())
            continue;
        auto item = (*items)->disk_load(entry);
        if (!item)
            return std::unexpected(std::move(item.error()));
        if (!*item)
            return std::unexpected(
                StarException::format("Quest '{}' reward at index {} resolved to null",
                                      quest->quest_id(), index));
        quest->m_rewards.push_back(std::move(*item));
    }
    auto updated = store->get_int("lastUpdatedOn");
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    quest->m_last_updated_on =
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>(
            std::chrono::milliseconds(*updated));
    auto unread = store->get_bool("unread", true);
    if (!unread)
        return std::unexpected(std::move(unread.error()));
    quest->m_unread = *unread;
    auto turn_in = store->get_bool("canTurnIn", false);
    if (!turn_in)
        return std::unexpected(std::move(turn_in.error()));
    quest->m_can_turn_in = *turn_in;
    auto indicators_json = store->get("indicators", JsonArray{});
    if (!indicators_json)
        return std::unexpected(std::move(indicators_json.error()));
    auto indicators = json_to_string_set(*indicators_json);
    if (!indicators)
        return std::unexpected(std::move(indicators.error()));
    quest->m_indicators = std::move(*indicators);
    auto storage = store->get_object("scriptStorage", {});
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto set_storage = quest->m_script_component.set_script_storage(std::move(*storage));
    if (!set_storage)
        return std::unexpected(std::move(set_storage.error()));
    auto config = quest->get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& qt = **config;
    quest->m_display_parameters = DisplayParameters::from_template(qt);
    auto title = store->get_string("title", qt.title);
    if (!title)
        return std::unexpected(std::move(title.error()));
    quest->m_title = std::move(*title);
    auto text = store->get_string("text", qt.text);
    if (!text)
        return std::unexpected(std::move(text.error()));
    quest->m_text = std::move(*text);
    auto completion_text = store->get_string("completionText", qt.completion_text);
    if (!completion_text)
        return std::unexpected(std::move(completion_text.error()));
    quest->m_completion_text = std::move(*completion_text);
    auto failure = store->get_string("failureText", qt.failure_text);
    if (!failure)
        return std::unexpected(std::move(failure.error()));
    quest->m_failure_text = std::move(*failure);
    auto portraits_json = store->get("portraits", JsonObject{});
    if (!portraits_json)
        return std::unexpected(std::move(portraits_json.error()));
    auto portraits = json_to_map_v<
        StringMap<List<Drawable>>>(*portraits_json,
                                   [&root](Json const& portrait)
                                       -> std::expected<List<Drawable>, StarException> {
                                       auto metadata = root.image_metadata_database();
                                       if (!metadata)
                                           return std::unexpected(std::move(metadata.error()));
                                       auto array = portrait.to_array();
                                       if (!array)
                                           return std::unexpected(std::move(array.error()));
                                       List<Drawable> result;
                                       for (auto const& value : *array) {
                                           auto drawable = Drawable::create(**metadata, value);
                                           if (!drawable)
                                               return std::unexpected(std::move(drawable.error()));
                                           result.push_back(std::move(*drawable));
                                       }
                                       return result;
                                   });
    if (!portraits)
        return std::unexpected(std::move(portraits.error()));
    quest->m_portraits = std::move(*portraits);
    auto titles_json = store->get("portraitTitles", JsonObject{});
    if (!titles_json)
        return std::unexpected(std::move(titles_json.error()));
    auto titles = json_to_map_v<StringMap<String>>(*titles_json, [](Json const& json) {
        return json.to_string();
    });
    if (!titles)
        return std::unexpected(std::move(titles.error()));
    quest->m_portrait_titles = std::move(*titles);
    auto show = store->get_bool("showDialog", false);
    if (!show)
        return std::unexpected(std::move(show.error()));
    quest->m_show_dialog = *show;
    auto completion = store->opt("completionProgress");
    if (!completion)
        return std::unexpected(std::move(completion.error()));
    if (*completion) {
        auto const& progress = **completion;
        auto followup_index = progress.get_uint("followupIndex");
        if (!followup_index)
            return std::unexpected(std::move(followup_index.error()));
        auto next_reward = progress.get_uint("nextReward");
        if (!next_reward)
            return std::unexpected(std::move(next_reward.error()));
        auto money_delivered = progress.get_bool("moneyDelivered");
        if (!money_delivered)
            return std::unexpected(std::move(money_delivered.error()));
        auto spill = progress.opt("spill");
        if (!spill)
            return std::unexpected(std::move(spill.error()));
        auto blocked = progress.opt_string("blocked");
        if (!blocked)
            return std::unexpected(std::move(blocked.error()));
        if (quest->m_state != QuestState::Complete ||
            *followup_index > quest->m_arc->quests.size() ||
            rewards->size() != quest->m_rewards.size() || *next_reward > quest->m_rewards.size() ||
            (*money_delivered && *next_reward != quest->m_rewards.size()) ||
            (*spill && *next_reward == quest->m_rewards.size())) {
            return std::unexpected(
                StarException::format("Invalid completion progress for quest '{}'",
                                      quest->quest_id()));
        }
        auto& journal = quest->m_completion.emplace();
        journal.followup_index = static_cast<std::size_t>(*followup_index);
        journal.next_reward = static_cast<std::size_t>(*next_reward);
        journal.money_delivered = *money_delivered;
        if (*spill) {
            auto versions = root.versioningDatabase();
            if (!versions)
                return std::unexpected(std::move(versions.error()));
            auto descriptor = ItemDescriptor::load_store(**versions, **spill);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (descriptor->is_null())
                return std::unexpected(
                    StarException::format("Invalid completion reward remainder for quest '{}'",
                                          quest->quest_id()));
            journal.spill = std::move(*descriptor);
        }
        journal.blocked = std::move(*blocked);
    }
    return quest;
}

std::expected<Json, StarException> Quest::disk_store() const {
    if (m_completion && m_terminal_in_flight)
        return std::unexpected(
            StarException::format("Cannot save quest '{}' during completion", quest_id()));
    auto versions = m_root.versioningDatabase();
    if (!versions)
        return std::unexpected(std::move(versions.error()));
    if (!quest_state_names)
        return std::unexpected(quest_state_names.error());
    auto state = quest_state_names->get_right(m_state);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto arc = m_arc->disk_store(m_root);
    if (!arc)
        return std::unexpected(std::move(arc.error()));
    auto parameters = quest_params_disk_store(m_root, m_parameters);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    JsonObject result{{"state", state->get()},
                      {"arc", *arc},
                      {"arcPos", m_arc_pos},
                      {"parameters", *parameters},
                      {"money", m_money}};
    auto world = json_from_optional(m_world_id, Star::print_world_id);
    if (!world)
        return std::unexpected(std::move(world.error()));
    result["worldId"] = std::move(*world);
    auto location =
        json_from_optional(m_location,
                           [](std::pair<Vec3I, SystemLocation> const& location) -> Json {
                               return JsonObject{{"system", json_from_vec3i(location.first)},
                                                 {"location",
                                                  jsonFromSystemLocation(location.second)}};
                           });
    if (!location)
        return std::unexpected(std::move(location.error()));
    result["location"] = std::move(*location);
    result["serverUuid"] = json_from_optional(m_server_uuid.transform(std::mem_fn(&Uuid::hex)));
    auto items = m_root.itemDatabase();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto rewards = json_from_list(m_rewards, [&items](std::shared_ptr<Item const> const& item) {
        return (*items)->disk_store(item);
    });
    if (!rewards)
        return std::unexpected(std::move(rewards.error()));
    result["rewards"] = std::move(*rewards);
    result["lastUpdatedOn"] = m_last_updated_on.time_since_epoch().count();
    result["unread"] = m_unread;
    result["canTurnIn"] = m_can_turn_in;
    result["indicators"] = json_from_string_set(m_indicators);
    auto storage = m_script_component.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    result["scriptStorage"] = std::move(*storage);
    result["title"] = m_title;
    result["text"] = m_text;
    result["completionText"] = m_completion_text;
    result["failureText"] = m_failure_text;
    auto portraits = json_from_map_v(m_portraits, [](List<Drawable> const& portrait) {
        return json_from_list(portrait,
                              [](Drawable const& drawable) { return drawable.to_json(); });
    });
    if (!portraits)
        return std::unexpected(std::move(portraits.error()));
    result["portraits"] = std::move(*portraits);
    auto titles = json_from_map(m_portrait_titles);
    if (!titles)
        return std::unexpected(std::move(titles.error()));
    result["portraitTitles"] = std::move(*titles);
    result["showDialog"] = m_show_dialog;
    if (m_completion) {
        JsonObject progress{{"followupIndex", m_completion->followup_index},
                            {"nextReward", m_completion->next_reward},
                            {"moneyDelivered", m_completion->money_delivered}};
        if (m_completion->spill) {
            auto spill = m_completion->spill->disk_store(**versions);
            if (!spill)
                return std::unexpected(std::move(spill.error()));
            progress["spill"] = std::move(*spill);
        }
        if (m_completion->blocked)
            progress["blocked"] = *m_completion->blocked;
        result["completionProgress"] = std::move(progress);
    }
    auto versioned = (*versions)->makeCurrentVersionedJson("Quest", result);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->toJson();
}

std::expected<std::shared_ptr<QuestTemplate const>, StarException> Quest::get_template() const {
    auto database = m_root.quest_template_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto result = (*database)->quest_template(template_id());
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!*result)
        return std::unexpected(
            StarException::format("No quest template found for id '{}'", template_id()));
    return result;
}

std::expected<void, StarException>
Quest::init(Player& player, World& world,
            std::optional<std::reference_wrapper<UniverseClient>> client) {
    m_player = player;
    m_world = world;
    m_client = client;
    if (m_state == QuestState::Offer || m_state == QuestState::Active) {
        auto result = init_script();
        if (!result)
            detach_player();
        return result;
    }
    return {};
}
std::expected<void, StarException> Quest::uninit() {
    auto result = uninit_script();
    detach_player();
    return result;
}
void Quest::detach_player() {
    m_player.reset();
    m_world.reset();
    m_client.reset();
}
MessageResponseResult Quest::receive_message(String const& message, bool local_message,
                                             JsonArray const& args) {
    if (!m_inited)
        return std::optional<ChainableJsonMessageResponse>();
    return recover_lua_script_error(
        m_script_component.handle_message(message, local_message, args));
}
std::expected<std::optional<LuaValue>, StarException>
Quest::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    if (!m_inited)
        return std::optional<LuaValue>();
    return recover_lua_script_error(m_script_component.invoke(func, args));
}
std::expected<void, StarException> Quest::update(float dt) {
    if (!m_inited)
        return {};
    auto result =
        recover_lua_script_error(m_script_component.update(m_script_component.update_dt(dt)));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}
std::expected<void, StarException> Quest::offer() {
    auto target = show_accept_dialog() ? QuestState::Offer : QuestState::Active;
    return prepare_offer(target).and_then([&] { return dispatch_offer(target); });
}
std::expected<void, StarException> Quest::prepare_offer(QuestState target) {
    if (m_terminal_in_flight || m_state == QuestState::Complete || m_state == QuestState::Failed)
        return {};
    if (target == QuestState::Active && (!m_player || !m_world))
        return std::unexpected(
            StarException("Cannot start a quest without an attached player world"));
    auto previous_state = m_state;
    auto previous_revision = m_state_revision;
    auto previous_update = m_last_updated_on;
    set_state(target);
    auto revision = m_state_revision;
    auto initialized = init_script();
    if (!initialized && m_state_revision == revision) {
        m_state = previous_state;
        m_state_revision = previous_revision;
        m_last_updated_on = previous_update;
    }
    return initialized;
}
std::expected<void, StarException> Quest::decline_offer() {
    return dismiss_offer(true);
}

std::expected<void, StarException> Quest::cancel_offer() {
    return dismiss_offer(false);
}

std::expected<void, StarException> Quest::dismiss_offer(bool declined) {
    if (m_terminal_in_flight || (m_state != QuestState::Offer && m_state != QuestState::Active))
        return {};
    m_terminal_in_flight = true;
    auto reset = make_scope_exit([&] { m_terminal_in_flight = false; });
    set_state(QuestState::New);
    return finish_terminal_script(recover_lua_script_error(
        m_script_component.invoke(declined ? String("questDecline") : String("questCancel"))));
}
std::expected<void, StarException> Quest::start() {
    return prepare_offer(QuestState::Active).and_then([&] {
        return dispatch_offer(QuestState::Active);
    });
}
std::expected<void, StarException> Quest::dispatch_offer(QuestState target) {
    // Initialization may itself start, complete or dismiss the candidate.
    if (m_state != target || m_terminal_in_flight)
        return {};
    if (target == QuestState::Active) {
        if (!m_player || !m_world)
            return std::unexpected(
                StarException("Cannot start a quest without an attached player world"));
        auto manager = m_player->get().quest_manager();
        if (main_quest() || !manager->tracked_quest())
            manager->set_as_tracked(quest_id());
    }
    auto result = recover_lua_script_error(
        m_script_component.invoke(target == QuestState::Active ? "questStart" : "questOffer"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}
std::expected<void, StarException> Quest::complete(std::optional<std::size_t> followup_index) {
    if (m_terminal_in_flight)
        return {};  // The outer call owns this transition.
    if (m_state == QuestState::Failed || (m_state == QuestState::Complete && !m_completion))
        return {};
    if (m_completion && m_completion->blocked)
        return std::unexpected(StarException(m_completion->blocked->utf8(), false));

    auto detached = [] {
        return std::unexpected(
            StarException("Cannot complete a quest without an attached player world"));
    };
    if (!m_player || !m_world)
        return detached();
    auto& player = m_player->get();
    auto& world = m_world->get();
    auto still_attached = [&] {
        return m_player && m_world && std::addressof(m_player->get()) == std::addressof(player) &&
               std::addressof(m_world->get()) == std::addressof(world);
    };
    m_terminal_in_flight = true;
    auto reset = make_scope_exit([&] { m_terminal_in_flight = false; });
    auto block = [&](StarException error,
                     std::string_view stage) -> std::expected<void, StarException> {
        error = std::move(error).with_context(
            Star::format("Quest '{}' completion cannot safely retry {}", quest_id(), stage));
        m_completion->blocked.emplace(error.what());
        return std::unexpected(std::move(error));
    };

    if (!m_completion) {
        m_completion.emplace().followup_index =
            std::min(followup_index.value_or(quest_arc_position() + 1), m_arc->quests.size());
        set_state(QuestState::Complete);
        m_show_dialog = show_complete_dialog();
        m_accept_completion_rewards = true;
        auto scripted = finish_terminal_script(
            recover_lua_script_error(m_script_component.invoke("questComplete")));
        m_accept_completion_rewards = false;
        if (!scripted)
            return block(std::move(scripted.error()), "script callbacks");
    }

    auto& progress = *m_completion;
    while (progress.next_reward < m_rewards.size()) {
        if (!still_attached())
            return detached();
        if (!progress.spill) {
            auto clone = m_rewards[progress.next_reward]->clone();
            if (!clone)
                return std::unexpected(std::move(clone.error()));
            if (!*clone)
                return std::unexpected(
                    StarException::format("Quest '{}' reward at index {} cloned to null",
                                          quest_id(), progress.next_reward));
            bool effects_started = false;
            auto picked_up = player.pickup_items_impl(*clone, false, std::ref(effects_started));
            if (!picked_up) {
                if (!effects_started)
                    return std::unexpected(std::move(picked_up.error()));
                return block(std::move(picked_up.error()),
                             Star::format("reward at index {}", progress.next_reward));
            }
            if (*picked_up)
                progress.spill = (*picked_up)->descriptor();
        }
        if (progress.spill) {
            if (!still_attached())
                return detached();
            auto dropped = player.drop_item(*progress.spill);
            if (!dropped)
                return std::unexpected(std::move(dropped.error()));
            progress.spill.reset();
        }
        ++progress.next_reward;
    }

    if (!still_attached())
        return detached();
    if (!progress.money_delivered) {
        auto currency = player.inventory()->add_currency("money", money());
        if (!currency)
            return std::unexpected(std::move(currency.error()));
        progress.money_delivered = true;
    }

    auto manager = player.quest_manager();
    auto source = manager->find_quest(quest_id());
    bool track = source && std::addressof(*source) == this && manager->is_tracked(quest_id());
    if (progress.followup_index < m_arc->quests.size()) {
        auto followup = create_from_arc(m_root, m_arc, progress.followup_index, player, {});
        if (!followup)
            return std::unexpected(std::move(followup.error()));
        if (!still_attached())
            return detached();
        (*followup)->set_world_id(world_id());
        (*followup)->set_location(location());
        (*followup)->set_server_uuid(server_uuid());
        auto offered = manager->publish_offer(*followup, std::cref(*this));
        if (!offered && offered.error().retryable)
            return std::unexpected(std::move(offered.error().error));
        // A callback may replace the candidate. Its quest ID is not a receipt.
        if (track && manager->find_quest((*followup)->quest_id()) == *followup)
            manager->set_as_tracked((*followup)->quest_id());
        if (!offered)
            return block(std::move(offered.error().error), "follow-up callbacks");
    } else if (track) {
        if (auto main = manager->first_main_quest())
            manager->set_as_tracked(main->quest_id());
        else
            manager->set_as_tracked({});
    }
    m_completion.reset();
    return {};
}

std::expected<void, StarException> Quest::fail() {
    return finish_failure(false);
}

std::expected<void, StarException> Quest::abandon() {
    return finish_failure(true);
}

std::expected<void, StarException> Quest::finish_failure(bool abandoned) {
    if (m_terminal_in_flight || m_state == QuestState::Complete || m_state == QuestState::Failed)
        return {};
    m_terminal_in_flight = true;
    auto reset = make_scope_exit([&] { m_terminal_in_flight = false; });
    set_state(QuestState::Failed);
    m_show_dialog = !abandoned && show_fail_dialog();
    return finish_terminal_script(
        recover_lua_script_error(m_script_component.invoke("questFail", abandoned)));
}

std::expected<void, StarException>
Quest::finish_terminal_script(std::expected<std::optional<LuaValue>, StarException> result) {
    auto stopped = uninit_script();
    if (result)
        return stopped;
    auto error = std::move(result.error());
    if (!stopped)
        error = std::move(error).with_related(stopped.error(), "Error shutting down quest script");
    return std::unexpected(std::move(error));
}
std::expected<bool, StarException> Quest::interact_with_entity(EntityId entity) {
    auto result =
        recover_lua_script_error(m_script_component.invoke<bool>("questInteract", entity));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

String const& Quest::quest_id() const {
    return quest_descriptor().quest_id;
}

String const& Quest::template_id() const {
    return quest_descriptor().template_id;
}

StringMap<QuestParam> const& Quest::parameters() const {
    return m_parameters;
}

QuestState Quest::state() const {
    return m_state;
}

bool Quest::show_dialog() const {
    return m_show_dialog;
}

void Quest::set_dialog_shown() {
    m_show_dialog = false;
}

std::expected<void, StarException>
Quest::set_entity_parameter(String const& param_name, std::shared_ptr<Entity const> const& entity) {
    return set_entity_parameter(param_name, *entity);
}

void Quest::set_parameter(String const& param_name, QuestParam const& param_value) {
    m_parameters[param_name] = param_value;
}

Quest::PortraitRef Quest::portrait(String const& portrait_name) const& {
    return m_portraits.find_ref(portrait_name);
}

std::optional<String> Quest::portrait_title(String const& portrait_name) const {
    return m_portrait_titles.maybe(portrait_name);
}

QuestDescriptor const& Quest::quest_descriptor() const {
    return m_arc->quests[m_arc_pos];
}

QuestArcDescriptor const& Quest::quest_arc_descriptor() const {
    return *m_arc;
}

std::size_t Quest::quest_arc_position() const {
    return m_arc_pos;
}

std::optional<WorldId> const& Quest::world_id() const& {
    return m_world_id;
}

std::optional<std::pair<Vec3I, SystemLocation>> Quest::location() const {
    return m_location;
}

std::optional<Uuid> Quest::server_uuid() const {
    return m_server_uuid;
}

void Quest::set_world_id(std::optional<WorldId> world_id) {
    m_world_id = std::move(world_id);
}

void Quest::set_location(std::optional<std::pair<Vec3I, SystemLocation>> location) {
    m_location = std::move(location);
}

void Quest::set_server_uuid(std::optional<Uuid> server_uuid) {
    m_server_uuid = server_uuid;
}

String Quest::title() const {
    return m_title;
}

String Quest::text() const {
    return m_text;
}

String Quest::completion_text() const {
    return m_completion_text;
}

String Quest::failure_text() const {
    return m_failure_text;
}

std::size_t Quest::money() const {
    return m_money;
}

List<std::shared_ptr<Item const>> const& Quest::rewards() const {
    return m_rewards;
}

std::uint64_t Quest::presentation_revision() const {
    return m_presentation_revision;
}

std::uint64_t Quest::portrait_revision() const {
    return m_portrait_revision;
}

std::uint64_t Quest::rewards_revision() const {
    return m_rewards_revision;
}

std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
Quest::last_updated_on() const {
    return m_last_updated_on;
}

bool Quest::unread() const {
    return m_unread;
}

void Quest::mark_as_read() {
    m_unread = false;
}

bool Quest::can_turn_in() const {
    return m_can_turn_in;
}

std::expected<String, StarException> Quest::quest_giver_indicator() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->quest_giver_indicator;
}
std::expected<String, StarException> Quest::quest_receiver_indicator() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->quest_receiver_indicator;
}
std::expected<std::optional<String>, StarException>
Quest::custom_indicator(std::shared_ptr<Entity> const& entity) const {
    if (!m_inited || m_indicators.empty())
        return std::nullopt;
    auto const object = as_ref<Object>(*entity);
    auto const drop = object ? std::nullopt : as_ref<ItemDrop>(*entity);
    auto const monster = object || drop ? std::nullopt : as_ref<Monster>(*entity);
    auto const item = drop ? drop->get().item() : std::shared_ptr<Item>{};
    auto const config = object ? object->get().config() : std::shared_ptr<ObjectConfig const>{};
    auto matches_item = [&](ItemDescriptor const& descriptor) {
        if (item)
            return item->matches(descriptor, true);
        return config && config->has_object_item && config->name == descriptor.name();
    };
    for (auto const& indicator : m_indicators) {
        auto parameter = parameters().get(indicator);
        if (!parameter)
            return std::unexpected(std::move(parameter.error()));
        auto const& param = parameter->get();
        bool matches = false;
        if (std::holds_alternative<QuestEntity>(param.detail)) {
            auto const& quest_entity = std::get<QuestEntity>(param.detail);
            matches = quest_entity.unique_id && entity->uniqueId() == quest_entity.unique_id;
        } else if (std::holds_alternative<QuestItem>(param.detail)) {
            auto const& quest_item = std::get<QuestItem>(param.detail);
            // A placed object matches by name only. Invalid parameters still take the
            // descriptor path so this shortcut cannot hide an earlier asset error.
            if (!item && (quest_item.parameters.is_null() ||
                          quest_item.parameters.is_type(Json::Type::Object))) {
                matches = config && config->has_object_item && config->name == quest_item.item_name;
            } else {
                auto descriptor = quest_item.descriptor();
                if (!descriptor)
                    return std::unexpected(std::move(descriptor.error()));
                matches = matches_item(*descriptor);
            }
        } else if (std::holds_alternative<QuestItemTag>(param.detail)) {
            if (item) {
                auto tagged = item->has_item_tag(std::get<QuestItemTag>(param.detail));
                if (!tagged)
                    return std::unexpected(std::move(tagged.error()));
                matches = *tagged;
            }
        } else if (std::holds_alternative<QuestItemList>(param.detail)) {
            matches = std::ranges::any_of(std::get<QuestItemList>(param.detail), matches_item);
        } else if (std::holds_alternative<QuestMonsterType>(param.detail)) {
            if (monster) {
                if (monster->get().type_name() ==
                    std::get<QuestMonsterType>(param.detail).type_name) {
                    auto team = monster->get().getTeam().type;
                    matches = team == TeamType::Enemy || team == TeamType::Passive;
                }
            }
        }
        if (matches)
            return param.indicator ? param.indicator
                                   : std::optional<String>(default_custom_indicator());
    }
    return std::optional<String>();
}

std::optional<JsonArray> const& Quest::objective_list() const {
    return m_objective_list;
}

std::optional<float> Quest::progress() const {
    return m_progress;
}

std::optional<float> Quest::compass_direction() const {
    return m_compass_direction;
}

void Quest::set_objective_list(std::optional<JsonArray> const& objective_list) {
    m_objective_list = objective_list;
}

void Quest::set_progress(std::optional<float> const& progress) {
    m_progress = progress;
}

void Quest::set_compass_direction(std::optional<float> const& compass_direction) {
    m_compass_direction = compass_direction;
}

std::expected<std::optional<String>, StarException> Quest::completion_cinema() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->completion_cinema;
}
std::expected<bool, StarException> Quest::can_be_abandoned() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->can_be_abandoned;
}

bool Quest::ephemeral() const {
    return m_display_parameters.ephemeral;
}

bool Quest::show_in_log() const {
    return m_display_parameters.show_in_log;
}

bool Quest::show_accept_dialog() const {
    return m_display_parameters.show_accept_dialog;
}

bool Quest::show_complete_dialog() const {
    return m_display_parameters.show_complete_dialog;
}

bool Quest::show_fail_dialog() const {
    return m_display_parameters.show_fail_dialog;
}

bool Quest::main_quest() const {
    return m_display_parameters.main_quest;
}

bool Quest::hide_cross_server() const {
    return m_display_parameters.hide_cross_server;
}

void Quest::set_state(QuestState state) {
    m_state = state;
    m_state_revision = next_quest_presentation_revision();
    m_last_updated_on = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
}

std::expected<void, StarException> Quest::init_script() {
    if (!m_player || !m_world || m_inited)
        return {};
    auto result = init_script_bindings();
    if (!result) {
        auto error = std::move(result.error());
        auto shutdown = uninit_script();
        if (!shutdown)
            error = error.with_related(shutdown.error(), "Error rolling back quest script");
        return std::unexpected(std::move(error));
    }
    return {};
}
std::expected<void, StarException> Quest::init_script_bindings() {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto scripts = (*config)->script ? m_script_component.set_script(*(*config)->script)
                                     : m_script_component.set_scripts(StringList{});
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    m_script_component.set_update_delta((*config)->update_delta);
    auto quest = make_quest_callbacks(m_player->get());
    if (!quest)
        return std::unexpected(std::move(quest.error()));
    auto added_quest = m_script_component.add_callbacks("quest", std::move(*quest));
    if (!added_quest)
        return std::unexpected(std::move(added_quest.error()));
    if (m_client) {
        auto celestial = lua_bindings::make_celestial_callbacks(m_root, m_client->get());
        if (!celestial)
            return std::unexpected(std::move(celestial.error()));
        auto added_celestial = m_script_component.add_callbacks("celestial", std::move(*celestial));
        if (!added_celestial)
            return std::unexpected(std::move(added_celestial.error()));
    }
    auto player = lua_bindings::make_player_callbacks(m_root, m_player->get());
    if (!player)
        return std::unexpected(std::move(player.error()));
    auto added_player = m_script_component.add_callbacks("player", std::move(*player));
    if (!added_player)
        return std::unexpected(std::move(added_player.error()));
    auto configuration = lua_bindings::makeConfigCallbacks(
        [&quest = *this](String const& name,
                         Json const& def) -> std::expected<Json, StarException> {
            auto config = quest.get_template();
            if (!config)
                return std::unexpected(std::move(config.error()));
            return (*config)->script_config.query(name, def);
        });
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto added_config = m_script_component.add_callbacks("config", std::move(*configuration));
    if (!added_config)
        return std::unexpected(std::move(added_config.error()));
    auto entity = lua_bindings::makeEntityCallbacks(m_player->get());
    if (!entity)
        return std::unexpected(std::move(entity.error()));
    auto added_entity = m_script_component.add_callbacks("entity", std::move(*entity));
    if (!added_entity)
        return std::unexpected(std::move(added_entity.error()));
    auto status =
        lua_bindings::make_status_controller_callbacks(m_player->get().status_controller());
    if (!status)
        return std::unexpected(std::move(status.error()));
    auto added_status = m_script_component.add_callbacks("status", std::move(*status));
    if (!added_status)
        return std::unexpected(std::move(added_status.error()));
    auto movement =
        m_script_component.add_actor_movement_callbacks(m_player->get().movement_controller());
    if (!movement)
        return std::unexpected(std::move(movement.error()));
    m_inited = true;
    return recover_lua_script_error(m_script_component.init(m_world->get()));
}
std::expected<void, StarException> Quest::uninit_script() {
    std::optional<StarException> error;
    auto uninitialized = recover_lua_script_error(m_script_component.uninit());
    if (!uninitialized)
        error = std::move(uninitialized.error());
    for (String const& group : {String("quest"), String("celestial"), String("player"),
                                String("config"), String("entity"), String("status")}) {
        auto removed = m_script_component.remove_callbacks(group);
        if (!removed && !error)
            error = std::move(removed.error());
    }
    auto movement = m_script_component.remove_actor_movement_callbacks();
    if (!movement && !error)
        error = std::move(movement.error());
    m_inited = false;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<LuaCallbacks, StarException> Quest::make_quest_callbacks(Player& player) {
    LuaCallbacks callbacks;
    if (auto r =
            callbacks.register_callback("context",
                                        [&quest = *this]() { quest.m_script_component.context(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("state",
                                        [&quest = *this]() -> std::expected<String, StarException> {
                                            if (!quest_state_names)
                                                return std::unexpected(quest_state_names.error());
                                            auto name = quest_state_names->get_right(quest.state());
                                            if (!name)
                                                return std::unexpected(std::move(name.error()));
                                            return name->get();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("complete",
                                             [&quest = *this](std::optional<std::size_t> followup) {
                                                 return quest.complete(followup);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("fail", [&quest = *this]() { return quest.fail(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("abandon", [&quest = *this]() { return quest.abandon(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("decline",
                                             [&quest = *this]() { return quest.decline_offer(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("cancel",
                                             [&quest = *this]() { return quest.cancel_offer(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setCanTurnIn",
                                             [&quest = *this](bool value) {
                                                 quest.m_can_turn_in = value;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("questId", [&quest = *this]() { return quest.quest_id(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("templateId",
                                             [&quest = *this]() { return quest.template_id(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("seed",
                                             [&quest = *this]() {
                                                 return quest.quest_descriptor().seed;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("questDescriptor",
                                             [&quest = *this]() {
                                                 return quest.quest_descriptor().to_json();
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("questArcDescriptor",
                                             [&quest = *this]() {
                                                 return quest.quest_arc_descriptor().to_json();
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("questArcPosition",
                                             [&quest = *this]() { return quest.m_arc_pos; });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("worldId",
                                        [&quest = *this]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (!quest.m_world_id)
                                                return std::optional<String>();
                                            auto name = Star::print_world_id(*quest.m_world_id);
                                            if (!name)
                                                return std::unexpected(std::move(name.error()));
                                            return std::optional<String>(*name);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setWorldId",
                                        [&quest = *this](std::optional<String> const& name)
                                            -> std::expected<void, StarException> {
                                            if (!name) {
                                                quest.set_world_id({});
                                                return {};
                                            }
                                            auto world = parseWorldId(*name);
                                            if (!world)
                                                return std::unexpected(std::move(world.error()));
                                            quest.set_world_id(std::move(*world));
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("serverUuid",
                                             [&quest = *this]() {
                                                 return quest.server_uuid().transform(
                                                     std::mem_fn(&Uuid::hex));
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setServerUuid",
                                        [&quest = *this](String const& value)
                                            -> std::expected<void, StarException> {
                                            auto uuid = Uuid::from_hex((value).utf8());
                                            if (!uuid)
                                                return std::unexpected(std::move(uuid.error()));
                                            quest.set_server_uuid(std::move(*uuid));
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("isCurrent",
                                             [&quest = *this, &player]() {
                                                 return player.quest_manager()->is_current(
                                                     quest.quest_id());
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("location",
                                        [&quest = *this]() -> std::expected<Json, StarException> {
                                            if (auto loc = quest.location()) {
                                                return JsonObject{{"system",
                                                                   json_from_vec3i(loc->first)},
                                                                  {"location",
                                                                   jsonFromSystemLocation(
                                                                       loc->second)}};
                                            }
                                            return Json();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks
                .register_callback("setLocation",
                                   [&quest = *this](
                                       Json const& json) -> std::expected<void, StarException> {
                                       if (json.is_null()) {
                                           quest.set_location({});
                                           return {};
                                       }
                                       auto system_json = json.get("system");
                                       if (!system_json)
                                           return std::unexpected(std::move(system_json.error()));
                                       auto system = json_to_vec3i(*system_json);
                                       if (!system)
                                           return std::unexpected(std::move(system.error()));
                                       auto location_json = json.opt("location");
                                       if (!location_json)
                                           return std::unexpected(std::move(location_json.error()));
                                       auto location =
                                           jsonToSystemLocation(location_json->value_or(Json()));
                                       if (!location)
                                           return std::unexpected(std::move(location.error()));
                                       quest.set_location(
                                           std::make_pair(*system, std::move(*location)));
                                       return {};
                                   });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("parameters",
                                             [&quest = *this]() {
                                                 return quest_params_to_json(quest.parameters());
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setParameter",
                                             [&quest = *this](String const& name, Json const& json)
                                                 -> std::expected<void, StarException> {
                                                 auto parameter = QuestParam::from_json(json);
                                                 if (!parameter)
                                                     return std::unexpected(
                                                         std::move(parameter.error()));
                                                 quest.m_parameters[name] = std::move(*parameter);
                                                 return {};
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setIndicators",
                                             [&quest = *this](StringList indicators) {
                                                 quest.m_indicators = StringSet::from(indicators);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setObjectiveList",
                                        [&quest = *this](std::optional<JsonArray> const& value) {
                                            quest.set_objective_list(value);
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setProgress",
                                             [&quest = *this](std::optional<float> const& value) {
                                                 quest.set_progress(value);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setCompassDirection",
                                             [&quest = *this](std::optional<float> const& value) {
                                                 quest.set_compass_direction(value);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setTitle",
                                             [&quest = *this](String const& value) {
                                                 if (quest.m_title != value) {
                                                     quest.m_title = value;
                                                     quest.m_presentation_revision =
                                                         next_quest_presentation_revision();
                                                 }
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setText",
                                             [&quest = *this](String const& value) {
                                                 if (quest.m_text != value) {
                                                     quest.m_text = value;
                                                     quest.m_presentation_revision =
                                                         next_quest_presentation_revision();
                                                 }
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setCompletionText",
                                             [&quest = *this](String const& value) {
                                                 quest.m_completion_text = value;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setFailureText",
                                             [&quest = *this](String const& value) {
                                                 quest.m_failure_text = value;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setPortrait",
                                        [&quest = *this](String const& name,
                                                         std::optional<JsonArray> const& portrait)
                                            -> std::expected<void, StarException> {
                                            if (!portrait) {
                                                if (quest.m_portraits.contains(name)) {
                                                    quest.m_portraits.remove(name);
                                                    quest.m_portrait_revision =
                                                        next_quest_presentation_revision();
                                                }
                                                return {};
                                            }
                                            auto metadata = quest.m_root.image_metadata_database();
                                            if (!metadata)
                                                return std::unexpected(std::move(metadata.error()));
                                            List<Drawable> result;
                                            result.reserve(portrait->size());
                                            for (auto const& json : *portrait) {
                                                auto drawable = Drawable::create(**metadata, json);
                                                if (!drawable)
                                                    return std::unexpected(
                                                        std::move(drawable.error()));
                                                result.push_back(std::move(*drawable));
                                            }
                                            if (auto previous = quest.m_portraits.find_ref(name);
                                                previous && previous->get() == result)
                                                return {};
                                            quest.m_portraits[name] = std::move(result);
                                            quest.m_portrait_revision =
                                                next_quest_presentation_revision();
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setPortraitTitle",
                                        [&quest = *this](String const& name,
                                                         std::optional<String> const& title) {
                                            auto previous = quest.m_portrait_titles.find_ref(name);
                                            if ((!previous && !title) ||
                                                (previous && title && previous->get() == *title))
                                                return;
                                            if (title)
                                                quest.m_portrait_titles[name] = *title;
                                            else
                                                quest.m_portrait_titles.remove(name);
                                            quest.m_portrait_revision =
                                                next_quest_presentation_revision();
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("addReward",
                                             [&quest = *this](Json const& reward)
                                                 -> std::expected<void, StarException> {
                                                 auto descriptor = ItemDescriptor::create(reward);
                                                 if (!descriptor)
                                                     return std::unexpected(
                                                         std::move(descriptor.error()));
                                                 return quest.add_reward(*descriptor);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    return callbacks;
}

std::expected<void, StarException>
Quest::set_entity_parameter(String const& param_name, Entity const& entity,
                            std::optional<std::reference_wrapper<Json const>> full_portrait) {
    std::optional<Json> portrait;
    std::optional<String> name;
    std::optional<String> species;
    std::optional<Gender> gender;
    if (auto portrait_entity = as_ref<PortraitEntity>(entity)) {
        if (full_portrait) {
            portrait = full_portrait->get();
        } else {
            auto json = full_portrait_json(portrait_entity->get());
            if (!json)
                return std::unexpected(std::move(json.error()));
            portrait = std::move(*json);
        }
        auto entity_name = portrait_entity->get().name();
        if (!entity_name)
            return std::unexpected(std::move(entity_name.error()));
        name = std::move(*entity_name);
    }
    if (auto npc = as_ref<Npc>(entity)) {
        species = npc->get().species();
        gender = npc->get().gender();
    } else if (auto player = as_ref<Player>(entity)) {
        species = player->get().species();
        gender = player->get().gender();
    }
    m_parameters[param_name] =
        QuestParam{QuestEntity{entity.uniqueId(), std::move(species), gender},
                   std::move(name),
                   std::move(portrait),
                   {}};
    return {};
}
std::expected<void, StarException> Quest::add_reward(ItemDescriptor const& reward) {
    if (m_state == QuestState::Complete && !m_accept_completion_rewards)
        return std::unexpected(
            StarException::format("Quest '{}' rewards are no longer editable", quest_id()));
    if (reward.name() == "money") {
        if (reward.count() > std::numeric_limits<std::size_t>::max() - m_money)
            return std::unexpected(
                StarException::format("Quest '{}' money reward overflows the total", quest_id()));
        m_money += reward.count();
        return {};
    }
    auto database = m_root.itemDatabase();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(reward);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (!*item)
        return std::unexpected(
            StarException::format("Quest '{}' reward at index {} resolved to null", quest_id(),
                                  m_rewards.size()));
    m_rewards.push_back(std::move(*item));
    m_rewards_revision = next_quest_presentation_revision();
    return {};
}

String const& Quest::default_custom_indicator() const {
    return m_player->get().quest_manager()->is_current(quest_id()) ? m_indicator_defaults.tracked
                                                                   : m_indicator_defaults.untracked;
}

std::expected<std::shared_ptr<Quest>, StarException>
create_preview_quest(Root& root, String const& template_id, String const& position,
                     String const& quest_giver_species, Player& player) {
    auto templates = root.quest_template_database();
    if (!templates)
        return std::unexpected(std::move(templates.error()));
    auto config = (*templates)->find_quest_template(template_id);
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (!*config)
        return std::shared_ptr<Quest>();
    auto portrait = full_portrait_json(player);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto const& examples = (**config).get().parameter_examples;
    // Legacy preview decorates every example before it decodes any parameter.
    // Check the shape first, in the original example map's iteration order.
    for (auto const& [name, entry] : examples)
        if (entry.example.type() != Json::Type::Object)
            return std::unexpected(entry.example.to_object().error());
    StringMap<QuestParam> parameters;
    for (auto const& [name, entry] : examples) {
        auto fields = entry.example.to_object();
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        (*fields)["type"] = entry.type;
        (*fields)["portrait"] = *portrait;
        auto parameter = QuestParam::from_json(Json(std::move(*fields)));
        if (!parameter)
            return std::unexpected(std::move(parameter.error()));
        auto added = parameters.add(name, std::move(*parameter));
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    QuestDescriptor descriptor{"preview", template_id, std::move(parameters),
                               root.random().next_u64()};
    auto next = position.equals_ignore_case("next");
    if (!next)
        return std::unexpected(std::move(next.error()));
    bool is_last = false, is_first = false;
    if (!*next) {
        auto last = position.equals_ignore_case("last");
        if (!last)
            return std::unexpected(std::move(last.error()));
        is_last = *last;
        if (!is_last) {
            auto first = position.equals_ignore_case("first");
            if (!first)
                return std::unexpected(std::move(first.error()));
            is_first = *first;
        }
    }
    List<QuestDescriptor> quests;
    bool const multi_stage = *next || is_last || is_first;
    quests.reserve(multi_stage ? 3 : 1);
    if (multi_stage) {
        quests.push_back(descriptor);
        quests.push_back(descriptor);
    }
    quests.push_back(std::move(descriptor));
    auto arc =
        std::make_shared<QuestArcDescriptor const>(QuestArcDescriptor{std::move(quests), {}});
    auto quest = Quest::create_from_arc(root, std::move(arc),
                                        *next     ? 1
                                        : is_last ? 2
                                                  : 0,
                                        player, std::cref(*portrait));
    if (!quest)
        return std::unexpected(std::move(quest.error()));
    (*quest)->set_parameter("questGiver", QuestParam{QuestEntity{{}, quest_giver_species, {}},
                                                     {"Quest Giver"},
                                                     std::move(*portrait),
                                                     {}});
    return quest;
}

}  // namespace Star
