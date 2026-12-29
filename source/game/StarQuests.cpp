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
import star.json_codec;
import star.json_extra;
import star.json_schema;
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
import star.image_metadata_database;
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

struct Quest::DiskFields {
    using Location = std::pair<Vec3I, SystemLocation>;
    using Timestamp = decltype(Quest::lastUpdatedOn_);

    static constexpr auto LOCATION =
        json_schema(json_fields::required("system", &Location::first),
                    json_fields::required("location", &Location::second,
                                          json_fields::converted(json_to_system_location,
                                                                 json_from_system_location)));

    static constexpr auto DESTINATION =
        json_schema(json_fields::optional("worldId", &Quest::worldId_,
                                          json_fields::converted(
                                              [](Json const& value) {
                                                  return value.as<String>().and_then(
                                                      parse_world_id);
                                              },
                                              print_world_id)),
                    json_fields::optional("location", &Quest::location_,
                                          json_fields::converted(
                                              [](Json const& value)
                                                  -> std::expected<Location, StarException> {
                                                  Location location;
                                                  if (auto read =
                                                          LOCATION.read_into(value, location);
                                                      !read)
                                                      return std::unexpected(
                                                          std::move(read.error()));
                                                  return location;
                                              },
                                              [](Location const& location) {
                                                  return LOCATION.encode(location);
                                              })),
                    json_fields::optional("serverUuid", &Quest::serverUuid_,
                                          json_fields::converted(
                                              [](Json const& value) {
                                                  return value.as<String>().and_then(
                                                      [](String const& text) {
                                                          return Uuid::from_hex(text.utf8());
                                                      });
                                              },
                                              [](Uuid const& uuid) -> Json {
                                                  return uuid.hex();
                                              })));

    static constexpr auto STATUS =
        json_schema(json_fields::required("lastUpdatedOn", &Quest::lastUpdatedOn_,
                                          json_fields::converted(
                                              [](Json const& value) {
                                                  return value.as<std::int64_t>().transform(
                                                      [](std::int64_t count) {
                                                          return Timestamp(
                                                              std::chrono::milliseconds(count));
                                                      });
                                              },
                                              [](Timestamp value) -> Json {
                                                  return value.time_since_epoch().count();
                                              })),
                    json_fields::defaulted("unread", &Quest::unread_, true),
                    json_fields::defaulted("canTurnIn", &Quest::canTurnIn_, false),
                    json_fields::if_present("indicators", &Quest::indicators_));

    static constexpr auto PORTRAITS = json_read_schema(
        json_fields::read_if_present("portraits", &Quest::portraits_,
                                     [](Json const& value, Root& root) {
                                         return json_to_map_v<StringMap<List<
                                             Drawable>>>(value,
                                                         [&root](Json const& portrait)
                                                             -> std::expected<List<Drawable>,
                                                                              StarException> {
                                                             auto metadata =
                                                                 root.content()
                                                                     .get<ImageMetadataDatabase>();
                                                             if (!metadata)
                                                                 return std::unexpected(
                                                                     std::move(metadata.error()));
                                                             auto array = portrait.iterate_array();
                                                             if (!array)
                                                                 return std::unexpected(
                                                                     std::move(array.error()));
                                                             List<Drawable> result;
                                                             for (auto const& entry : *array) {
                                                                 auto drawable =
                                                                     Drawable::create(**metadata,
                                                                                      entry);
                                                                 if (!drawable)
                                                                     return std::unexpected(
                                                                         std::move(
                                                                             drawable.error()));
                                                                 result.push_back(
                                                                     std::move(*drawable));
                                                             }
                                                             return result;
                                                         });
                                     }),
        json_fields::read_if_present("portraitTitles", &Quest::portraitTitles_,
                                     [](Json const& value) {
                                         return json_to_map_v<
                                             StringMap<String>>(value, [](Json const& title) {
                                             return title.as<String>();
                                         });
                                     }),
        json_fields::read_defaulted("showDialog", &Quest::showDialog_, false));

    // Validate the full-width cursors before narrowing or migrating a spilled item.
    struct Progress {
        std::uint64_t followupIndex;
        std::uint64_t nextReward;
        bool moneyDelivered;
        std::optional<Json> spill;
        std::optional<String> blocked;
    };

    static constexpr auto PROGRESS =
        json_schema(json_fields::required("followupIndex", &Progress::followupIndex),
                    json_fields::required("nextReward", &Progress::nextReward),
                    json_fields::required("moneyDelivered", &Progress::moneyDelivered),
                    json_fields::optional_omit("spill", &Progress::spill),
                    json_fields::optional_omit("blocked", &Progress::blocked));
};

Quest::Quest(ConstructionKey, Root& root)
    : root_(root),
      state_(QuestState::New),
      inited_(false),
      showDialog_(false),
      arcPos_(0),
      displayParameters_{},
      money_(0),
      lastUpdatedOn_(),
      unread_(true),
      canTurnIn_(false),
      presentationRevision_(next_quest_presentation_revision()),
      portraitRevision_(presentationRevision_),
      rewardsRevision_(presentationRevision_),
      stateRevision_(presentationRevision_),
      scriptComponent_(root) {}

Quest::DisplayParameters Quest::DisplayParameters::from_template(QuestTemplate const& config) {
    return {.ephemeral = config.ephemeral,
            .showInLog = config.showInLog,
            .showAcceptDialog = config.showAcceptDialog,
            .showCompleteDialog = config.showCompleteDialog,
            .showFailDialog = config.showFailDialog,
            .mainQuest = config.mainQuest,
            .hideCrossServer = config.hideCrossServer};
}

std::expected<Quest::IndicatorDefaults, StarException>
Quest::load_indicator_defaults_(Root& root,
                                std::optional<std::reference_wrapper<DiskCatalogs>> catalogs) {
    if (catalogs && catalogs->get().indicatorDefaults)
        return *catalogs->get().indicatorDefaults;

    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto trackedString = (*assets)->json_as<String>("/quests/quests.config:trackedCustomIndicator");
    if (!trackedString)
        return std::unexpected(std::move(trackedString.error()));
    auto untrackedString =
        (*assets)->json_as<String>("/quests/quests.config:untrackedCustomIndicator");
    if (!untrackedString)
        return std::unexpected(std::move(untrackedString.error()));
    IndicatorDefaults defaults{std::move(*trackedString), std::move(*untrackedString)};
    if (catalogs)
        catalogs->get().indicatorDefaults = defaults;
    return defaults;
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::create(Root& root, QuestArcDescriptor arc, std::size_t arcPos, Player& player) {
    return create_from_arc_(root, std::make_shared<QuestArcDescriptor const>(std::move(arc)),
                            arcPos, player);
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::create_from_arc_(Root& root, std::shared_ptr<QuestArcDescriptor const> arc,
                        std::size_t arcPos, Player& player,
                        std::optional<std::reference_wrapper<Json const>> portrait) {
    auto quest = std::make_shared<Quest>(ConstructionKey{}, root);
    auto defaults = load_indicator_defaults_(root, {});
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    quest->indicatorDefaults_ = std::move(*defaults);
    quest->lastUpdatedOn_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (arcPos >= arc->quests.size())
        return std::unexpected(StarException::format("Quest arc position {} out of range", arcPos));
    quest->arc_ = std::move(arc);
    quest->arcPos_ = arcPos;
    auto items = root.content().get<ItemDatabase>();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto config = quest->get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& qt = **config;
    quest->parameters_ = quest->quest_descriptor().parameters;
    quest->displayParameters_ = DisplayParameters::from_template(qt);
    if (auto parameter = quest->set_entity_parameter_("player", player, portrait); !parameter)
        return std::unexpected(std::move(parameter.error()));
    auto money = root.random().uniform_uint(qt.moneyRange[0], qt.moneyRange[1]);
    if (!money)
        return std::unexpected(std::move(money.error()));
    if (!std::in_range<std::size_t>(*money))
        return std::unexpected(StarException::format("Quest '{}' money reward overflows the total",
                                                     quest->quest_id()));
    quest->money_ = *money;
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
                                          quest->quest_id(), quest->rewards_.size()));
            }
            quest->rewards_.push_back(std::move(*item));
        }
    }
    for (auto const& name : qt.rewardParameters) {
        auto parameter = quest->parameters_.find_ref(name);
        if (!parameter)
            continue;
        if (std::holds_alternative<QuestItem>(parameter->get().detail)) {
            auto descriptor = std::get<QuestItem>(parameter->get().detail).descriptor();
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (auto added = quest->add_reward_(*descriptor); !added)
                return std::unexpected(std::move(added.error()));
        } else if (std::holds_alternative<QuestItemList>(parameter->get().detail)) {
            for (auto const& item : std::get<QuestItemList>(parameter->get().detail)) {
                if (auto added = quest->add_reward_(item); !added)
                    return std::unexpected(std::move(added.error()));
            }
        } else
            return std::unexpected(
                StarException::format("Quest parameter {} cannot be used as a reward parameter",
                                      name));
    }
    quest->title_ = qt.title;
    quest->text_ = qt.text;
    quest->completionText_ = qt.completionText;
    quest->failureText_ = qt.failureText;
    return quest;
}

std::expected<std::shared_ptr<Quest>, StarException> Quest::disk_load(Root& root,
                                                                      Json const& record) {
    return disk_load_(root, record, std::nullopt);
}

std::expected<std::shared_ptr<Quest>, StarException>
Quest::disk_load_(Root& root, Json const& record,
                  std::optional<std::reference_wrapper<DiskCatalogs>> catalogs) {
    auto readRecord = [&record](VersioningDatabase const& versions,
                                std::optional<std::reference_wrapper<bool>> migrationUsed = {})
        -> std::expected<Json, StarException> {
        auto versioned = VersionedJson::from_json(record);
        if (!versioned)
            return std::unexpected(std::move(versioned.error()));
        return versions.load_versioned_json(*versioned, "Quest", std::nullopt, migrationUsed);
    };

    std::expected<Json, StarException> store;
    std::optional<QuestArcDescriptor> inspectedArc;
    List<std::size_t> defaultSeedIndices;
    if (catalogs) {
        bool migrationUsed = false;
        store = readRecord(catalogs->get().versions, std::ref(migrationUsed));
        if (!store)
            return std::unexpected(std::move(store.error()));
        auto arcJson = store->get("arc");
        if (!arcJson)
            return std::unexpected(std::move(arcJson.error()));
        auto arc =
            QuestArcDescriptor::disk_load_(root, *arcJson, defaultSeedIndices, migrationUsed);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        // Preserve the legacy discard rule, but never discard an unsettled payout.
        for (auto const& descriptor : arc->quests) {
            auto questTemplate =
                catalogs->get().templates.find_quest_template(descriptor.templateId);
            if (!questTemplate)
                return std::unexpected(std::move(questTemplate.error()));
            if (!*questTemplate) {
                auto completion = store->opt("completionProgress");
                if (!completion)
                    return std::unexpected(std::move(completion.error()));
                if (!*completion)
                    return nullptr;
            }
        }
        // Upgrade scripts can consult game RNG or return different data on each
        // invocation. Keep the legacy second read when any script ran.
        if (!migrationUsed)
            inspectedArc = std::move(*arc);
    }

    auto quest = std::make_shared<Quest>(ConstructionKey{}, root);
    auto defaults = load_indicator_defaults_(root, catalogs);
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    quest->indicatorDefaults_ = std::move(*defaults);
    if (!inspectedArc) {
        auto versions = root.content().get<VersioningDatabase>();
        if (!versions)
            return std::unexpected(std::move(versions.error()));
        store = readRecord(**versions);
        if (!store)
            return std::unexpected(std::move(store.error()));
    }
    auto stateName = store->get<String>("state");
    if (!stateName)
        return std::unexpected(std::move(stateName.error()));
    auto state = enum_value<QUEST_STATE_NAMES>(*stateName);
    if (!state)
        return std::unexpected(std::move(state.error()));
    quest->state_ = *state;
    if (inspectedArc) {
        // The second pass followed indicator/state validation and supplied the
        // final implicit seeds, while explicit seeds still consumed a draw.
        auto nextDefault = defaultSeedIndices.begin();
        for (std::size_t i = 0; i < inspectedArc->quests.size(); ++i) {
            auto seed = root.random().next_u64();
            if (nextDefault != defaultSeedIndices.end() && *nextDefault == i) {
                inspectedArc->quests[i].seed = seed;
                ++nextDefault;
            }
        }
        quest->arc_ = std::make_shared<QuestArcDescriptor const>(std::move(*inspectedArc));
    } else {
        auto arcJson = store->get("arc");
        if (!arcJson)
            return std::unexpected(std::move(arcJson.error()));
        auto arc = QuestArcDescriptor::disk_load(root, *arcJson);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        quest->arc_ = std::make_shared<QuestArcDescriptor const>(std::move(*arc));
    }
    auto position = store->get<std::uint64_t>("arcPos");
    if (!position)
        return std::unexpected(std::move(position.error()));
    if (*position >= quest->arc_->quests.size())
        return std::unexpected(
            StarException::format("Quest arc position {} out of range", *position));
    quest->arcPos_ = *position;
    auto parametersJson = store->get("parameters");
    if (!parametersJson)
        return std::unexpected(std::move(parametersJson.error()));
    auto parameters = quest_params_disk_load(root, *parametersJson);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    quest->parameters_ = std::move(*parameters);
    if (auto read = DiskFields::DESTINATION.read_into(*store, *quest); !read)
        return std::unexpected(std::move(read.error()));
    auto money = store->get<std::uint64_t>("money");
    if (!money)
        return std::unexpected(std::move(money.error()));
    if (!std::in_range<std::size_t>(*money))
        return std::unexpected(StarException::format("Quest '{}' money reward overflows the total",
                                                     quest->quest_id()));
    quest->money_ = *money;
    auto items = root.content().get<ItemDatabase>();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto rewards = store->get<JsonArray>("rewards");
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
        quest->rewards_.push_back(std::move(*item));
    }
    if (auto read = DiskFields::STATUS.read_into(*store, *quest); !read)
        return std::unexpected(std::move(read.error()));
    auto storage = store->get<JsonObject>("scriptStorage", {});
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    if (auto setStorage = quest->scriptComponent_.set_script_storage(std::move(*storage));
        !setStorage)
        return std::unexpected(std::move(setStorage.error()));
    auto config = quest->get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& qt = **config;
    quest->displayParameters_ = DisplayParameters::from_template(qt);
    static constexpr auto TEXT =
        json_read_schema(json_fields::read_defaulted("title", &Quest::title_,
                                                     [](Quest const&, QuestTemplate const& value) {
                                                         return value.title;
                                                     }),
                         json_fields::read_defaulted("text", &Quest::text_,
                                                     [](Quest const&, QuestTemplate const& value) {
                                                         return value.text;
                                                     }),
                         json_fields::read_defaulted("completionText", &Quest::completionText_,
                                                     [](Quest const&, QuestTemplate const& value) {
                                                         return value.completionText;
                                                     }),
                         json_fields::read_defaulted("failureText", &Quest::failureText_,
                                                     [](Quest const&, QuestTemplate const& value) {
                                                         return value.failureText;
                                                     }));
    if (auto read = TEXT.read_into(*store, *quest, qt); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = DiskFields::PORTRAITS.read_into(*store, *quest, root); !read)
        return std::unexpected(std::move(read.error()));
    auto completion = store->opt("completionProgress");
    if (!completion)
        return std::unexpected(std::move(completion.error()));
    if (*completion) {
        DiskFields::Progress progress{};
        if (auto read = DiskFields::PROGRESS.read_into(**completion, progress); !read)
            return std::unexpected(std::move(read.error()));
        if (quest->state_ != QuestState::Complete ||
            progress.followupIndex > quest->arc_->quests.size() ||
            rewards->size() != quest->rewards_.size() ||
            progress.nextReward > quest->rewards_.size() ||
            (progress.moneyDelivered && progress.nextReward != quest->rewards_.size()) ||
            (progress.spill && progress.nextReward == quest->rewards_.size())) {
            return std::unexpected(
                StarException::format("Invalid completion progress for quest '{}'",
                                      quest->quest_id()));
        }
        auto& journal = quest->completion_.emplace();
        journal.followupIndex = static_cast<std::size_t>(progress.followupIndex);
        journal.nextReward = static_cast<std::size_t>(progress.nextReward);
        journal.moneyDelivered = progress.moneyDelivered;
        if (progress.spill) {
            auto versions = root.content().get<VersioningDatabase>();
            if (!versions)
                return std::unexpected(std::move(versions.error()));
            auto descriptor = ItemDescriptor::load_store(**versions, *progress.spill);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (descriptor->is_null())
                return std::unexpected(
                    StarException::format("Invalid completion reward remainder for quest '{}'",
                                          quest->quest_id()));
            journal.spill = std::move(*descriptor);
        }
        journal.blocked = std::move(progress.blocked);
    }
    return quest;
}

std::expected<Json, StarException> Quest::disk_store() const {
    if (completion_ && terminalInFlight_)
        return std::unexpected(
            StarException::format("Cannot save quest '{}' during completion", quest_id()));
    auto versions = root_.content().get<VersioningDatabase>();
    if (!versions)
        return std::unexpected(std::move(versions.error()));
    auto state = enum_name<QUEST_STATE_NAMES>(state_);
    if (!state)
        return std::unexpected(std::move(state.error()));
    auto arc = arc_->disk_store(root_);
    if (!arc)
        return arc;
    auto parameters = quest_params_disk_store(root_, parameters_);
    if (!parameters)
        return parameters;
    JsonObject result{{"state", *state},
                      {"arc", *arc},
                      {"arcPos", arcPos_},
                      {"parameters", *parameters},
                      {"money", money_}};
    if (auto write = DiskFields::DESTINATION.encode_into(result, *this); !write)
        return std::unexpected(std::move(write.error()));
    auto items = root_.content().get<ItemDatabase>();
    if (!items)
        return std::unexpected(std::move(items.error()));
    auto rewards = json_from_list(rewards_, [&items](std::shared_ptr<Item const> const& item) {
        return (*items)->disk_store(item);
    });
    if (!rewards)
        return rewards;
    result["rewards"] = std::move(*rewards);
    if (auto write = DiskFields::STATUS.encode_into(result, *this); !write)
        return std::unexpected(std::move(write.error()));
    auto storage = scriptComponent_.get_script_storage();
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    result["scriptStorage"] = std::move(*storage);
    result["title"] = title_;
    result["text"] = text_;
    result["completionText"] = completionText_;
    result["failureText"] = failureText_;
    auto portraits = json_from_map_v(portraits_, [](List<Drawable> const& portrait) {
        return json_from_list(portrait,
                              [](Drawable const& drawable) { return drawable.to_json(); });
    });
    if (!portraits)
        return portraits;
    result["portraits"] = std::move(*portraits);
    auto titles = json_from_map(portraitTitles_);
    if (!titles)
        return titles;
    result["portraitTitles"] = std::move(*titles);
    result["showDialog"] = showDialog_;
    if (completion_) {
        DiskFields::Progress progress{completion_->followupIndex,
                                      completion_->nextReward,
                                      completion_->moneyDelivered,
                                      {},
                                      completion_->blocked};
        if (completion_->spill) {
            auto spill = completion_->spill->disk_store(**versions);
            if (!spill)
                return spill;
            progress.spill = std::move(*spill);
        }
        result["completionProgress"] = DiskFields::PROGRESS.encode_infallible(progress);
    }
    auto versioned = (*versions)->make_current_versioned_json("Quest", result);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->to_json();
}

std::expected<std::shared_ptr<QuestTemplate const>, StarException> Quest::get_template() const {
    auto database = root_.content().get<QuestTemplateDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto result = (*database)->quest_template(template_id());
    if (!result)
        return result;
    if (!*result)
        return std::unexpected(
            StarException::format("No quest template found for id '{}'", template_id()));
    return result;
}

std::expected<void, StarException>
Quest::init(Player& player, World& world,
            std::optional<std::reference_wrapper<UniverseClient>> client) {
    player_ = player;
    world_ = world;
    client_ = client;
    if (state_ == QuestState::Offer || state_ == QuestState::Active) {
        auto result = init_script_();
        if (!result)
            detach_player_();
        return result;
    }
    return {};
}
std::expected<void, StarException> Quest::uninit() {
    auto result = uninit_script_();
    detach_player_();
    return result;
}
void Quest::detach_player_() {
    player_.reset();
    world_.reset();
    client_.reset();
}
MessageResponseResult Quest::receive_message(String const& message, bool localMessage,
                                             JsonArray const& args) {
    if (!inited_)
        return std::optional<ChainableJsonMessageResponse>();
    return recover_lua_script_error(scriptComponent_.handle_message(message, localMessage, args));
}
std::expected<std::optional<LuaValue>, StarException>
Quest::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    if (!inited_)
        return std::optional<LuaValue>();
    return recover_lua_script_error(scriptComponent_.invoke(func, args));
}
std::expected<void, StarException> Quest::update(float dt) {
    if (!inited_)
        return {};
    auto result = recover_lua_script_error(scriptComponent_.update(scriptComponent_.update_dt(dt)));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}
std::expected<void, StarException> Quest::offer() {
    auto target = show_accept_dialog() ? QuestState::Offer : QuestState::Active;
    return prepare_offer_(target).and_then([&] { return dispatch_offer_(target); });
}
std::expected<void, StarException> Quest::prepare_offer_(QuestState target) {
    if (terminalInFlight_ || state_ == QuestState::Complete || state_ == QuestState::Failed)
        return {};
    if (target == QuestState::Active && (!player_ || !world_))
        return std::unexpected(
            StarException("Cannot start a quest without an attached player world"));
    auto previousState = state_;
    auto previousRevision = stateRevision_;
    auto previousUpdate = lastUpdatedOn_;
    set_state_(target);
    auto revision = stateRevision_;
    auto initialized = init_script_();
    if (!initialized && stateRevision_ == revision) {
        state_ = previousState;
        stateRevision_ = previousRevision;
        lastUpdatedOn_ = previousUpdate;
    }
    return initialized;
}
std::expected<void, StarException> Quest::decline_offer() {
    return dismiss_offer_(true);
}

std::expected<void, StarException> Quest::cancel_offer() {
    return dismiss_offer_(false);
}

std::expected<void, StarException> Quest::dismiss_offer_(bool declined) {
    if (terminalInFlight_ || (state_ != QuestState::Offer && state_ != QuestState::Active))
        return {};
    terminalInFlight_ = true;
    auto reset = make_scope_exit([&] { terminalInFlight_ = false; });
    set_state_(QuestState::New);
    return finish_terminal_script_(recover_lua_script_error(
        scriptComponent_.invoke(declined ? String("questDecline") : String("questCancel"))));
}
std::expected<void, StarException> Quest::start() {
    return prepare_offer_(QuestState::Active).and_then([&] {
        return dispatch_offer_(QuestState::Active);
    });
}
std::expected<void, StarException> Quest::dispatch_offer_(QuestState target) {
    // Initialization may itself start, complete or dismiss the candidate.
    if (state_ != target || terminalInFlight_)
        return {};
    if (target == QuestState::Active) {
        if (!player_ || !world_)
            return std::unexpected(
                StarException("Cannot start a quest without an attached player world"));
        auto manager = player_->get().quest_manager();
        if (main_quest() || !manager->tracked_quest())
            manager->set_as_tracked(quest_id());
    }
    auto result = recover_lua_script_error(
        scriptComponent_.invoke(target == QuestState::Active ? "questStart" : "questOffer"));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return {};
}
std::expected<void, StarException> Quest::complete(std::optional<std::size_t> followupIndex) {
    if (terminalInFlight_)
        return {};  // The outer call owns this transition.
    if (state_ == QuestState::Failed || (state_ == QuestState::Complete && !completion_))
        return {};
    if (completion_ && completion_->blocked)
        return std::unexpected(StarException(completion_->blocked->utf8(), false));

    auto detached = [] {
        return std::unexpected(
            StarException("Cannot complete a quest without an attached player world"));
    };
    if (!player_ || !world_)
        return detached();
    auto& player = player_->get();
    auto& world = world_->get();
    auto stillAttached = [&] {
        return player_ && world_ && std::addressof(player_->get()) == std::addressof(player) &&
               std::addressof(world_->get()) == std::addressof(world);
    };
    terminalInFlight_ = true;
    auto reset = make_scope_exit([&] { terminalInFlight_ = false; });
    auto block = [&](StarException error,
                     std::string_view stage) -> std::expected<void, StarException> {
        error = std::move(error).with_context(
            Star::format("Quest '{}' completion cannot safely retry {}", quest_id(), stage));
        completion_->blocked.emplace(error.what());
        return std::unexpected(std::move(error));
    };

    if (!completion_) {
        completion_.emplace().followupIndex =
            std::min(followupIndex.value_or(quest_arc_position() + 1), arc_->quests.size());
        set_state_(QuestState::Complete);
        showDialog_ = show_complete_dialog();
        acceptCompletionRewards_ = true;
        auto scripted = finish_terminal_script_(
            recover_lua_script_error(scriptComponent_.invoke("questComplete")));
        acceptCompletionRewards_ = false;
        if (!scripted)
            return block(std::move(scripted.error()), "script callbacks");
    }

    auto& progress = *completion_;
    while (progress.nextReward < rewards_.size()) {
        if (!stillAttached())
            return detached();
        if (!progress.spill) {
            auto clone = rewards_[progress.nextReward]->clone();
            if (!clone)
                return std::unexpected(std::move(clone.error()));
            if (!*clone)
                return std::unexpected(
                    StarException::format("Quest '{}' reward at index {} cloned to null",
                                          quest_id(), progress.nextReward));
            bool effectsStarted = false;
            auto pickedUp = player.pickup_items_impl_(*clone, false, std::ref(effectsStarted));
            if (!pickedUp) {
                if (!effectsStarted)
                    return std::unexpected(std::move(pickedUp.error()));
                return block(std::move(pickedUp.error()),
                             Star::format("reward at index {}", progress.nextReward));
            }
            if (*pickedUp)
                progress.spill = (*pickedUp)->descriptor();
        }
        if (progress.spill) {
            if (!stillAttached())
                return detached();
            if (auto dropped = player.drop_item_(*progress.spill); !dropped)
                return dropped;
            progress.spill.reset();
        }
        ++progress.nextReward;
    }

    if (!stillAttached())
        return detached();
    if (!progress.moneyDelivered) {
        if (auto currency = player.inventory()->add_currency("money", money()); !currency)
            return currency;
        progress.moneyDelivered = true;
    }

    auto manager = player.quest_manager();
    auto source = manager->find_quest(quest_id());
    bool track = source && std::addressof(*source) == this && manager->is_tracked(quest_id());
    if (progress.followupIndex < arc_->quests.size()) {
        auto followup = create_from_arc_(root_, arc_, progress.followupIndex, player, {});
        if (!followup)
            return std::unexpected(std::move(followup.error()));
        if (!stillAttached())
            return detached();
        (*followup)->set_world_id(world_id());
        (*followup)->set_location(location());
        (*followup)->set_server_uuid(server_uuid());
        auto offered = manager->publish_offer_(*followup, std::cref(*this));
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
    completion_.reset();
    return {};
}

std::expected<void, StarException> Quest::fail() {
    return finish_failure_(false);
}

std::expected<void, StarException> Quest::abandon() {
    return finish_failure_(true);
}

std::expected<void, StarException> Quest::finish_failure_(bool abandoned) {
    if (terminalInFlight_ || state_ == QuestState::Complete || state_ == QuestState::Failed)
        return {};
    terminalInFlight_ = true;
    auto reset = make_scope_exit([&] { terminalInFlight_ = false; });
    set_state_(QuestState::Failed);
    showDialog_ = !abandoned && show_fail_dialog();
    return finish_terminal_script_(
        recover_lua_script_error(scriptComponent_.invoke("questFail", abandoned)));
}

std::expected<void, StarException>
Quest::finish_terminal_script_(std::expected<std::optional<LuaValue>, StarException> result) {
    auto stopped = uninit_script_();
    if (result)
        return stopped;
    auto error = std::move(result.error());
    if (!stopped)
        error = std::move(error).with_related(stopped.error(), "Error shutting down quest script");
    return std::unexpected(std::move(error));
}
std::expected<bool, StarException> Quest::interact_with_entity(EntityId entity) {
    auto result = recover_lua_script_error(scriptComponent_.invoke<bool>("questInteract", entity));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(false);
}

String const& Quest::quest_id() const {
    return quest_descriptor().questId;
}

String const& Quest::template_id() const {
    return quest_descriptor().templateId;
}

StringMap<QuestParam> const& Quest::parameters() const {
    return parameters_;
}

QuestState Quest::state() const {
    return state_;
}

bool Quest::show_dialog() const {
    return showDialog_;
}

void Quest::set_dialog_shown() {
    showDialog_ = false;
}

std::expected<void, StarException>
Quest::set_entity_parameter(String const& paramName, std::shared_ptr<Entity const> const& entity) {
    return set_entity_parameter_(paramName, *entity);
}

void Quest::set_parameter(String const& paramName, QuestParam const& paramValue) {
    parameters_[paramName] = paramValue;
}

Quest::PortraitRef Quest::portrait(String const& portraitName) const& {
    return portraits_.find_ref(portraitName);
}

std::optional<String> Quest::portrait_title(String const& portraitName) const {
    return portraitTitles_.maybe(portraitName);
}

QuestDescriptor const& Quest::quest_descriptor() const {
    return arc_->quests[arcPos_];
}

QuestArcDescriptor const& Quest::quest_arc_descriptor() const {
    return *arc_;
}

std::size_t Quest::quest_arc_position() const {
    return arcPos_;
}

std::optional<WorldId> const& Quest::world_id() const& {
    return worldId_;
}

std::optional<std::pair<Vec3I, SystemLocation>> Quest::location() const {
    return location_;
}

std::optional<Uuid> Quest::server_uuid() const {
    return serverUuid_;
}

void Quest::set_world_id(std::optional<WorldId> worldId) {
    worldId_ = std::move(worldId);
}

void Quest::set_location(std::optional<std::pair<Vec3I, SystemLocation>> location) {
    location_ = std::move(location);
}

void Quest::set_server_uuid(std::optional<Uuid> serverUuid) {
    serverUuid_ = serverUuid;
}

String Quest::title() const {
    return title_;
}

String Quest::text() const {
    return text_;
}

String Quest::completion_text() const {
    return completionText_;
}

String Quest::failure_text() const {
    return failureText_;
}

std::size_t Quest::money() const {
    return money_;
}

List<std::shared_ptr<Item const>> const& Quest::rewards() const {
    return rewards_;
}

std::uint64_t Quest::presentation_revision() const {
    return presentationRevision_;
}

std::uint64_t Quest::portrait_revision() const {
    return portraitRevision_;
}

std::uint64_t Quest::rewards_revision() const {
    return rewardsRevision_;
}

std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
Quest::last_updated_on() const {
    return lastUpdatedOn_;
}

bool Quest::unread() const {
    return unread_;
}

void Quest::mark_as_read() {
    unread_ = false;
}

bool Quest::can_turn_in() const {
    return canTurnIn_;
}

std::expected<String, StarException> Quest::quest_giver_indicator() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->questGiverIndicator;
}
std::expected<String, StarException> Quest::quest_receiver_indicator() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->questReceiverIndicator;
}
std::expected<std::optional<String>, StarException>
Quest::custom_indicator(std::shared_ptr<Entity> const& entity) const {
    if (!inited_ || indicators_.empty())
        return std::nullopt;
    auto const object = as_ref<Object>(*entity);
    auto const drop = object ? std::nullopt : as_ref<ItemDrop>(*entity);
    auto const monster = object || drop ? std::nullopt : as_ref<Monster>(*entity);
    auto const item = drop ? drop->get().item() : std::shared_ptr<Item>{};
    auto const config = object ? object->get().config() : std::shared_ptr<ObjectConfig const>{};
    auto matchesItem = [&](ItemDescriptor const& descriptor) {
        if (item)
            return item->matches(descriptor, true);
        return config && config->hasObjectItem && config->name == descriptor.name();
    };
    for (auto const& indicator : indicators_) {
        auto parameter = parameters().get(indicator);
        if (!parameter)
            return std::unexpected(std::move(parameter.error()));
        auto const& param = parameter->get();
        bool matches = false;
        if (std::holds_alternative<QuestEntity>(param.detail)) {
            auto const& questEntity = std::get<QuestEntity>(param.detail);
            matches = questEntity.uniqueId && entity->unique_id() == questEntity.uniqueId;
        } else if (std::holds_alternative<QuestItem>(param.detail)) {
            auto const& questItem = std::get<QuestItem>(param.detail);
            // A placed object matches by name only. Invalid parameters still take the
            // descriptor path so this shortcut cannot hide an earlier asset error.
            if (!item && (questItem.parameters.is_null() ||
                          questItem.parameters.is_type(Json::Type::Object))) {
                matches = config && config->hasObjectItem && config->name == questItem.itemName;
            } else {
                auto descriptor = questItem.descriptor();
                if (!descriptor)
                    return std::unexpected(std::move(descriptor.error()));
                matches = matchesItem(*descriptor);
            }
        } else if (std::holds_alternative<QuestItemTag>(param.detail)) {
            if (item) {
                auto tagged = item->has_item_tag(std::get<QuestItemTag>(param.detail));
                if (!tagged)
                    return std::unexpected(std::move(tagged.error()));
                matches = *tagged;
            }
        } else if (std::holds_alternative<QuestItemList>(param.detail)) {
            matches = std::ranges::any_of(std::get<QuestItemList>(param.detail), matchesItem);
        } else if (std::holds_alternative<QuestMonsterType>(param.detail)) {
            if (monster) {
                if (monster->get().type_name() ==
                    std::get<QuestMonsterType>(param.detail).typeName) {
                    auto team = monster->get().get_team().type;
                    matches = team == TeamType::Enemy || team == TeamType::Passive;
                }
            }
        }
        if (matches)
            return param.indicator ? param.indicator
                                   : std::optional<String>(default_custom_indicator_());
    }
    return std::optional<String>();
}

std::optional<JsonArray> const& Quest::objective_list() const {
    return objectiveList_;
}

std::optional<float> Quest::progress() const {
    return progress_;
}

std::optional<float> Quest::compass_direction() const {
    return compassDirection_;
}

void Quest::set_objective_list(std::optional<JsonArray> const& objectiveList) {
    objectiveList_ = objectiveList;
}

void Quest::set_progress(std::optional<float> const& progress) {
    progress_ = progress;
}

void Quest::set_compass_direction(std::optional<float> const& compassDirection) {
    compassDirection_ = compassDirection;
}

std::expected<std::optional<String>, StarException> Quest::completion_cinema() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->completionCinema;
}
std::expected<bool, StarException> Quest::can_be_abandoned() const {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    return (*config)->canBeAbandoned;
}

bool Quest::ephemeral() const {
    return displayParameters_.ephemeral;
}

bool Quest::show_in_log() const {
    return displayParameters_.showInLog;
}

bool Quest::show_accept_dialog() const {
    return displayParameters_.showAcceptDialog;
}

bool Quest::show_complete_dialog() const {
    return displayParameters_.showCompleteDialog;
}

bool Quest::show_fail_dialog() const {
    return displayParameters_.showFailDialog;
}

bool Quest::main_quest() const {
    return displayParameters_.mainQuest;
}

bool Quest::hide_cross_server() const {
    return displayParameters_.hideCrossServer;
}

void Quest::set_state_(QuestState state) {
    state_ = state;
    stateRevision_ = next_quest_presentation_revision();
    lastUpdatedOn_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
}

std::expected<void, StarException> Quest::init_script_() {
    if (!player_ || !world_ || inited_)
        return {};
    auto result = init_script_bindings_();
    if (!result) {
        auto error = std::move(result.error());
        auto shutdown = uninit_script_();
        if (!shutdown)
            error = error.with_related(shutdown.error(), "Error rolling back quest script");
        return std::unexpected(std::move(error));
    }
    return {};
}
std::expected<void, StarException> Quest::init_script_bindings_() {
    auto config = get_template();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto scripts = (*config)->script ? scriptComponent_.set_script(*(*config)->script)
                                         : scriptComponent_.set_scripts(StringList{});
        !scripts)
        return scripts;
    scriptComponent_.set_update_delta((*config)->updateDelta);
    auto quest = make_quest_callbacks_(player_->get());
    if (!quest)
        return std::unexpected(std::move(quest.error()));
    if (auto addedQuest = scriptComponent_.add_callbacks("quest", std::move(*quest)); !addedQuest)
        return addedQuest;
    if (client_) {
        auto celestial = lua_bindings::make_celestial_callbacks(root_, client_->get());
        if (!celestial)
            return std::unexpected(std::move(celestial.error()));
        if (auto addedCelestial =
                scriptComponent_.add_callbacks("celestial", std::move(*celestial));
            !addedCelestial)
            return addedCelestial;
    }
    auto player = lua_bindings::make_player_callbacks(root_, player_->get());
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto addedPlayer = scriptComponent_.add_callbacks("player", std::move(*player));
        !addedPlayer)
        return addedPlayer;
    auto configuration = lua_bindings::make_config_callbacks(
        [&quest = *this](String const& name,
                         Json const& def) -> std::expected<Json, StarException> {
            auto config = quest.get_template();
            if (!config)
                return std::unexpected(std::move(config.error()));
            return (*config)->scriptConfig.query(name, def);
        });
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    if (auto addedConfig = scriptComponent_.add_callbacks("config", std::move(*configuration));
        !addedConfig)
        return addedConfig;
    auto entity = lua_bindings::make_entity_callbacks(player_->get());
    if (!entity)
        return std::unexpected(std::move(entity.error()));
    if (auto addedEntity = scriptComponent_.add_callbacks("entity", std::move(*entity));
        !addedEntity)
        return addedEntity;
    auto status =
        lua_bindings::make_status_controller_callbacks(player_->get().status_controller());
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (auto addedStatus = scriptComponent_.add_callbacks("status", std::move(*status));
        !addedStatus)
        return addedStatus;
    if (auto movement =
            scriptComponent_.add_actor_movement_callbacks(player_->get().movement_controller());
        !movement)
        return movement;
    inited_ = true;
    return recover_lua_script_error(scriptComponent_.init(world_->get(), player_->get()));
}
std::expected<void, StarException> Quest::uninit_script_() {
    std::optional<StarException> error;
    auto uninitialized = recover_lua_script_error(scriptComponent_.uninit());
    if (!uninitialized)
        error = std::move(uninitialized.error());
    for (String const& group : {String("quest"), String("celestial"), String("player"),
                                String("config"), String("entity"), String("status")}) {
        auto removed = scriptComponent_.remove_callbacks(group);
        if (!removed && !error)
            error = std::move(removed.error());
    }
    auto movement = scriptComponent_.remove_actor_movement_callbacks();
    if (!movement && !error)
        error = std::move(movement.error());
    inited_ = false;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<LuaCallbacks, StarException> Quest::make_quest_callbacks_(Player& player) {
    LuaCallbacks callbacks;
    if (auto r =
            callbacks.register_callback("context",
                                        [&quest = *this]() { quest.scriptComponent_.context(); });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("state",
                                        [&quest = *this]() -> std::expected<String, StarException> {
                                            return enum_name<QUEST_STATE_NAMES>(quest.state())
                                                .transform(
                                                    [](auto const& name) { return String(name); });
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
    if (auto r =
            callbacks.register_callback("setCanTurnIn",
                                        [&quest = *this](bool value) { quest.canTurnIn_ = value; });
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
                                             [&quest = *this]() { return quest.arcPos_; });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("worldId",
                                        [&quest = *this]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (!quest.worldId_)
                                                return std::optional<String>();
                                            auto name = Star::print_world_id(*quest.worldId_);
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
                                            auto world = parse_world_id(*name);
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
                                            quest.set_server_uuid(*uuid);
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
                                                                   json_from_system_location(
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
                                       auto systemJson = json.get("system");
                                       if (!systemJson)
                                           return std::unexpected(std::move(systemJson.error()));
                                       auto system = systemJson->as<Vec3I>();
                                       if (!system)
                                           return std::unexpected(std::move(system.error()));
                                       auto locationJson = json.opt("location");
                                       if (!locationJson)
                                           return std::unexpected(std::move(locationJson.error()));
                                       auto location =
                                           json_to_system_location(locationJson->value_or(Json()));
                                       if (!location)
                                           return std::unexpected(std::move(location.error()));
                                       quest.set_location(std::make_pair(*system, *location));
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
                                                 quest.parameters_[name] = std::move(*parameter);
                                                 return {};
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setIndicators",
                                             [&quest = *this](StringList indicators) {
                                                 quest.indicators_ = StringSet::from(indicators);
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
                                                 if (quest.title_ != value) {
                                                     quest.title_ = value;
                                                     quest.presentationRevision_ =
                                                         next_quest_presentation_revision();
                                                 }
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setText",
                                             [&quest = *this](String const& value) {
                                                 if (quest.text_ != value) {
                                                     quest.text_ = value;
                                                     quest.presentationRevision_ =
                                                         next_quest_presentation_revision();
                                                 }
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setCompletionText",
                                             [&quest = *this](String const& value) {
                                                 quest.completionText_ = value;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = callbacks.register_callback("setFailureText",
                                             [&quest = *this](String const& value) {
                                                 quest.failureText_ = value;
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setPortrait",
                                        [&quest = *this](String const& name,
                                                         std::optional<JsonArray> const& portrait)
                                            -> std::expected<void, StarException> {
                                            if (!portrait) {
                                                if (quest.portraits_.contains(name)) {
                                                    quest.portraits_.remove(name);
                                                    quest.portraitRevision_ =
                                                        next_quest_presentation_revision();
                                                }
                                                return {};
                                            }
                                            auto metadata =
                                                quest.root_.content().get<ImageMetadataDatabase>();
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
                                            if (auto previous = quest.portraits_.find_ref(name);
                                                previous && previous->get() == result)
                                                return {};
                                            quest.portraits_[name] = std::move(result);
                                            quest.portraitRevision_ =
                                                next_quest_presentation_revision();
                                            return {};
                                        });
        !r)
        return std::unexpected(std::move(r.error()));
    if (auto r =
            callbacks.register_callback("setPortraitTitle",
                                        [&quest = *this](String const& name,
                                                         std::optional<String> const& title) {
                                            auto previous = quest.portraitTitles_.find_ref(name);
                                            if ((!previous && !title) ||
                                                (previous && title && previous->get() == *title))
                                                return;
                                            if (title)
                                                quest.portraitTitles_[name] = *title;
                                            else
                                                quest.portraitTitles_.remove(name);
                                            quest.portraitRevision_ =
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
                                                 return quest.add_reward_(*descriptor);
                                             });
        !r)
        return std::unexpected(std::move(r.error()));
    return callbacks;
}

std::expected<void, StarException>
Quest::set_entity_parameter_(String const& paramName, Entity const& entity,
                             std::optional<std::reference_wrapper<Json const>> fullPortrait) {
    std::optional<Json> portrait;
    std::optional<String> name;
    std::optional<String> species;
    std::optional<Gender> gender;
    if (auto portraitEntity = as_ref<PortraitEntity>(entity)) {
        if (fullPortrait) {
            portrait = fullPortrait->get();
        } else {
            auto json = full_portrait_json(portraitEntity->get());
            if (!json)
                return std::unexpected(std::move(json.error()));
            portrait = std::move(*json);
        }
        auto entityName = portraitEntity->get().name();
        if (!entityName)
            return std::unexpected(std::move(entityName.error()));
        name = std::move(*entityName);
    }
    if (auto npc = as_ref<Npc>(entity)) {
        species = npc->get().species();
        gender = npc->get().gender();
    } else if (auto player = as_ref<Player>(entity)) {
        species = player->get().species();
        gender = player->get().gender();
    }
    parameters_[paramName] = QuestParam{QuestEntity{entity.unique_id(), std::move(species), gender},
                                        std::move(name),
                                        std::move(portrait),
                                        {}};
    return {};
}
std::expected<void, StarException> Quest::add_reward_(ItemDescriptor const& reward) {
    if (state_ == QuestState::Complete && !acceptCompletionRewards_)
        return std::unexpected(
            StarException::format("Quest '{}' rewards are no longer editable", quest_id()));
    if (reward.name() == "money") {
        if (reward.count() > std::numeric_limits<std::size_t>::max() - money_)
            return std::unexpected(
                StarException::format("Quest '{}' money reward overflows the total", quest_id()));
        money_ += reward.count();
        return {};
    }
    auto database = root_.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(reward);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (!*item)
        return std::unexpected(
            StarException::format("Quest '{}' reward at index {} resolved to null", quest_id(),
                                  rewards_.size()));
    rewards_.push_back(std::move(*item));
    rewardsRevision_ = next_quest_presentation_revision();
    return {};
}

String const& Quest::default_custom_indicator_() const {
    return player_->get().quest_manager()->is_current(quest_id()) ? indicatorDefaults_.tracked
                                                                  : indicatorDefaults_.untracked;
}

std::expected<std::shared_ptr<Quest>, StarException>
create_preview_quest(Root& root, String const& templateId, String const& position,
                     String const& questGiverSpecies, Player& player) {
    auto templates = root.content().get<QuestTemplateDatabase>();
    if (!templates)
        return std::unexpected(std::move(templates.error()));
    auto config = (*templates)->find_quest_template(templateId);
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (!*config)
        return std::shared_ptr<Quest>();
    auto portrait = full_portrait_json(player);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto const& examples = (**config).get().parameterExamples;
    // Legacy preview decorates every example before it decodes any parameter.
    // Check the shape first, in the original example map's iteration order.
    for (auto const& [name, entry] : examples)
        if (entry.example.type() != Json::Type::Object)
            return std::unexpected(entry.example.as<JsonObject>().error());
    StringMap<QuestParam> parameters;
    for (auto const& [name, entry] : examples) {
        auto fields = entry.example.as<JsonObject>();
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        (*fields)["type"] = entry.type;
        (*fields)["portrait"] = *portrait;
        auto parameter = QuestParam::from_json(Json(std::move(*fields)));
        if (!parameter)
            return std::unexpected(std::move(parameter.error()));
        if (auto added = parameters.add(name, std::move(*parameter)); !added)
            return std::unexpected(std::move(added.error()));
    }
    QuestDescriptor descriptor{"preview", templateId, std::move(parameters),
                               root.random().next_u64()};
    auto next = position.equals_ignore_case("next");
    if (!next)
        return std::unexpected(std::move(next.error()));
    bool isLast = false, isFirst = false;
    if (!*next) {
        auto last = position.equals_ignore_case("last");
        if (!last)
            return std::unexpected(std::move(last.error()));
        isLast = *last;
        if (!isLast) {
            auto first = position.equals_ignore_case("first");
            if (!first)
                return std::unexpected(std::move(first.error()));
            isFirst = *first;
        }
    }
    List<QuestDescriptor> quests;
    bool const multiStage = *next || isLast || isFirst;
    quests.reserve(multiStage ? 3 : 1);
    if (multiStage) {
        quests.push_back(descriptor);
        quests.push_back(descriptor);
    }
    quests.push_back(std::move(descriptor));
    auto arc =
        std::make_shared<QuestArcDescriptor const>(QuestArcDescriptor{std::move(quests), {}});
    auto quest = Quest::create_from_arc_(root, std::move(arc),
                                         *next    ? 1
                                         : isLast ? 2
                                                  : 0,
                                         player, std::cref(*portrait));
    if (!quest)
        return quest;
    (*quest)->set_parameter("questGiver", QuestParam{QuestEntity{{}, questGiverSpecies, {}},
                                                     {"Quest Giver"},
                                                     std::move(*portrait),
                                                     {}});
    return quest;
}

}  // namespace Star
