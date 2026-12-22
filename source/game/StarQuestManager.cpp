import std;
import star.algorithm;
import star.list;
import star.vector;
import star.game_types;
import star.message_types;
import star.bi_map;
import star.json;
import star.json_extra;
import star.casting;
import star.set;
import star.string;
import star.format;
import star.quests;
import star.quest_descriptor;
import star.quest_manager;
import star.quest_template_database;
import star.versioning_database;
import star.root;
import star.assets;
import star.player;
import star.player_inventory;
import star.client_context;
import star.entity;
import star.interactive_entity;
import star.universe_client;
import star.world;
import star.warping;
import star.drawable;
import star.item;
namespace Star {
QuestManager::QuestManager(Root& root, Player& player) : root_(root), player_(player) {}
std::expected<StringMap<std::shared_ptr<Quest>>, StarException>
QuestManager::read_quests_(Root& root, Json const& json) {
    auto versions = root.content().get<VersioningDatabase>();
    if (!versions)
        return std::unexpected(std::move(versions.error()));
    auto templates = root.content().get<QuestTemplateDatabase>();
    if (!templates)
        return std::unexpected(std::move(templates.error()));
    auto entries = json.iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    StringMap<std::shared_ptr<Quest>> result;
    Quest::DiskCatalogs catalogs{**versions, **templates};
    for (auto const& [id, record] : *entries) {
        auto quest = Quest::disk_load_(root, record, std::ref(catalogs));
        if (!quest)
            return std::unexpected(std::move(quest.error()));
        if (*quest)
            result.insert(id, std::move(*quest));
    }
    return result;
}
std::expected<void, StarException> QuestManager::disk_load(Json const& quests) {
    auto json = quests.get("quests", JsonObject{});
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto loaded = read_quests_(root_, *json);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto current = quests.opt<String>("currentQuest");
    if (!current)
        return std::unexpected(std::move(current.error()));
    quests_ = std::move(*loaded);
    snapshot_.reset();
    dialogs_.clear();
    trackedQuestId_ = std::move(*current);
    return {};
}
std::expected<Json, StarException> QuestManager::disk_store() const {
    if (publishingFollowup_)
        return std::unexpected(StarException("Cannot save quests during follow-up publication"));
    auto quests = json_from_map_v(quests_, [](std::shared_ptr<Quest> const& quest) {
        return quest->disk_store();
    });
    if (!quests)
        return std::unexpected(std::move(quests.error()));
    return JsonObject{{"quests", std::move(*quests)},
                      {"currentQuest", json_from_optional(trackedQuestId_)}};
}
void QuestManager::set_universe_client(
    std::optional<std::reference_wrapper<UniverseClient>> client) {
    client_ = client;
}
std::expected<void, StarException> QuestManager::init(Player& player, World& world) {
    player_ = player;
    world_ = world;
    client_ = player.universe_client();
    for (auto const& quest : quests_.values()) {
        if (!quest_valid_on_server_(*quest))
            continue;
        auto initialized = quest->init(player, world, client_);
        if (!initialized) {
            auto error = std::move(initialized.error());
            auto shutdown = uninit();
            if (!shutdown)
                error = error.with_related(shutdown.error(), "Error rolling back quest manager");
            return std::unexpected(std::move(error));
        }
    }
    trackOnWorldQuests_ = true;
    if (trackedQuestId_) {
        auto quest = quests_.find_ref(*trackedQuestId_);
        if (quest && !quest_valid_on_server_(*quest->get()))
            trackedQuestId_.reset();
    }
    return {};
}
std::expected<void, StarException> QuestManager::uninit() {
    std::optional<StarException> error;
    // Expiring a domain decision lease is cancellation, never acceptance.
    while (!dialogs_.empty()) {
        auto cancelled = finish_dialog(dialogs_.begin()->first, "cancel");
        if (!cancelled && !error)
            error = std::move(cancelled.error());
    }
    for (auto const& quest : quests_.values()) {
        auto result = quest->uninit();
        if (!result && !error)
            error = std::move(result.error());
    }
    detach_player();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}
void QuestManager::detach_player() {
    for (auto const& [id, quest] : quests_)
        quest->detach_player_();
    dialogs_.clear();
    world_.reset();
    player_.reset();
    client_.reset();
    trackOnWorldQuests_ = false;
}
std::expected<bool, StarException> QuestManager::can_start(QuestArcDescriptor const& arc) const {
    if (!player_ || arc.quests.empty())
        return false;
    auto database = root_.content().get<QuestTemplateDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto first = first_template_if_startable_(arc, **database);
    if (!first)
        return std::unexpected(std::move(first.error()));
    return static_cast<bool>(*first);
}

std::expected<QuestManager::TemplateRef, StarException>
QuestManager::first_template_if_startable_(QuestArcDescriptor const& arc,
                                           QuestTemplateDatabase const& database) const {
    if (!player_)
        return std::nullopt;
    TemplateRef first;
    for (auto const& descriptor : arc.quests) {
        auto config = database.find_quest_template(descriptor.templateId);
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (!*config)
            return std::nullopt;
        if (auto quest = quests_.find_ref(descriptor.questId))
            if (quest->get()->state() != QuestState::Failed)
                return std::nullopt;
        auto const& questTemplate = (*config)->get();
        for (auto const& prerequisite : questTemplate.prerequisiteQuests)
            if (!has_completed(prerequisite))
                return std::nullopt;
        if (!questTemplate.requiredItems.empty()) {
            auto inventory = player_->get().inventory();
            for (auto const& item : questTemplate.requiredItems)
                if (!inventory->has_item(item))
                    return std::nullopt;
        }
        if (questTemplate.requiredShipLevel &&
            player_->get().ship_upgrades().shipLevel < *questTemplate.requiredShipLevel)
            return std::nullopt;
        if (!first)
            first = *config;
    }
    return first;
}
std::expected<void, StarException> QuestManager::offer(std::shared_ptr<Quest> quest) {
    auto offered = publish_offer_(quest);
    if (!offered)
        return std::unexpected(std::move(offered.error().error));
    return {};
}

std::expected<void, QuestManager::OfferFailure>
QuestManager::publish_offer_(std::shared_ptr<Quest> const& quest,
                             std::optional<std::reference_wrapper<Quest const>> completing) {
    if (!player_ || !world_)
        return std::unexpected(
            OfferFailure{StarException("Cannot offer a quest without an attached player world"),
                         true});
    auto const& id = quest->quest_id();
    if (auto current = quests_.find_ref(id);
        current && current->get()->completion_ &&
        (!completing || std::addressof(*current->get()) != std::addressof(completing->get()))) {
        return std::unexpected(
            OfferFailure{StarException::
                             format("Cannot replace quest '{}' while its completion is pending",
                                    id),
                         true});
    }
    auto wasPublishingFollowup = publishingFollowup_;
    auto restore = make_scope_exit([&] { publishingFollowup_ = wasPublishingFollowup; });
    publishingFollowup_ |= completing.has_value();
    auto previous = std::exchange(quests_[id], quest);
    snapshot_.reset();
    auto stillPublished = [&] {
        auto current = quests_.find_ref(id);
        return current && current->get() == quest;
    };
    auto target = quest->show_accept_dialog() ? QuestState::Offer : QuestState::Active;
    auto previousRevision = quest->state_revision();
    auto initialized = quest->init(player_->get(), world_->get(), client_);
    if (initialized && stillPublished())
        initialized = quest->prepare_offer_(target);
    if (!initialized) {
        // A follow-up whose init changed the candidate's state or replaced it has
        // already made an observable decision. Do not roll it back or replay it.
        bool retryable = stillPublished() && !quest->completion_ &&
                         (!completing || quest->state_revision() == previousRevision);
        if (retryable) {
            if (previous)
                quests_[id] = std::move(previous);
            else
                quests_.remove(id);
            snapshot_.reset();
        }
        if (!stillPublished())
            quest->detach_player_();
        return std::unexpected(OfferFailure{std::move(initialized.error()), retryable});
    }
    // Once dispatched, scripts may have committed effects; never replay their decision.
    if (stillPublished()) {
        if (auto dispatched = quest->dispatch_offer_(target); !dispatched)
            return std::unexpected(OfferFailure{std::move(dispatched.error()), false});
    }
    return {};
}
StringList QuestManager::quest_ids() const {
    return quests_.keys();
}

StringList QuestManager::server_quest_ids() const {
    // Legacy Lua observed the filtered map's bucket order, not the source map's.
    // Replay only its keys with the same hash and growth policy.
    HashSet<std::reference_wrapper<String const>, ValueHash<String>, std::equal_to<String>> visible;
    for (auto const& [id, quest] : quests_)
        if (quest_valid_on_server_(*quest))
            visible.add(std::cref(id));
    StringList result;
    result.reserve(visible.size());
    for (auto id : visible)
        result.push_back(id.get());
    return result;
}

std::expected<std::shared_ptr<Quest>, StarException>
QuestManager::get_quest(String const& id) const {
    auto result = quests_.get(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->get();
}

std::shared_ptr<Quest> QuestManager::find_quest(String const& id) const {
    auto quest = quests_.find_ref(id);
    return quest ? quest->get() : nullptr;
}

bool QuestManager::has_quest(String const& id) const {
    return quests_.contains(id);
}
bool QuestManager::has_accepted_quest(String const& id) const {
    auto quest = quests_.find_ref(id);
    if (!quest)
        return false;
    auto const state = quest->get()->state();
    return state != QuestState::New && state != QuestState::Offer;
}

QuestManager::QuestRef QuestManager::find_active_quest_(String const& id) const {
    auto quest = quests_.find_ref(id);
    return quest && quest->get()->state() == QuestState::Active ? quest : QuestRef{};
}

bool QuestManager::is_active(String const& id) const {
    return find_active_quest_(id).has_value();
}

std::optional<String> const& QuestManager::effective_quest_id_() const {
    return onWorldQuestId_ ? onWorldQuestId_ : trackedQuestId_;
}

bool QuestManager::is_current(String const& id) const {
    return effective_quest_id_() == id;
}
bool QuestManager::is_tracked(String const& id) const {
    return trackedQuestId_ == id;
}
void QuestManager::set_as_tracked(std::optional<String> id) {
    if (id && is_active(*id)) {
        trackedQuestId_ = std::move(id);
        if (onWorldQuestId_) {
            onWorldQuestId_.reset();
            trackOnWorldQuests_ = false;
        }
    } else {
        trackedQuestId_.reset();
        trackOnWorldQuests_ = true;
    }
}

void QuestManager::mark_as_read(String const& id) {
    if (auto quest = quests_.find_ref(id))
        quest->get()->mark_as_read();
}

bool QuestManager::has_completed(String const& id) const {
    auto quest = quests_.find_ref(id);
    return quest && quest->get()->state() == QuestState::Complete;
}

QuestManager::QuestRef QuestManager::find_turn_in_quest_(String const& id) const {
    auto quest = find_active_quest_(id);
    return quest && quest->get()->can_turn_in() ? quest : QuestRef{};
}

bool QuestManager::can_turn_in(String const& id) const {
    return find_turn_in_quest_(id).has_value();
}

std::shared_ptr<Quest> QuestManager::turn_in_quest(String const& id) const {
    auto quest = find_turn_in_quest_(id);
    return quest ? quest->get() : nullptr;
}
namespace {
std::uint64_t next_quest_dialog_token() {
    static std::atomic<std::uint64_t> token{0};
    return token.fetch_add(1, std::memory_order_relaxed) + 1;
}
}  // namespace

std::optional<QuestManager::DialogKind> QuestManager::parse_dialog_kind_(std::string_view kind) {
    auto found = PerfectEnumMap<DIALOG_KIND_NAMES>::find_value(kind);
    // Dialog identifiers are case-sensitive on the wire.
    if (found && DIALOG_KIND_NAMES[std::to_underlying(*found)].second == kind)
        return found;
    return {};
}

std::expected<Json, StarException> QuestManager::dialog_view_(std::uint64_t token,
                                                              DialogLease const& lease) const {
    auto const& quest = *lease.quest;
    auto questTemplate = quest.get_template();
    if (!questTemplate)
        return std::unexpected(std::move(questTemplate.error()));
    bool offer = lease.kind == DialogKind::Offer;
    bool complete = lease.kind == DialogKind::Complete;
    auto const& guiConfig = offer      ? (*questTemplate)->newQuestGuiConfig
                            : complete ? (*questTemplate)->questCompleteGuiConfig
                                       : (*questTemplate)->questFailedGuiConfig;
    String portraitName = offer      ? String("QuestStarted")
                          : complete ? String("QuestComplete")
                                     : String("QuestFailed");
    auto encodePortrait = [](Quest::PortraitRef layers) -> std::expected<Json, StarException> {
        if (!layers)
            return JsonArray{};
        return json_from_list(layers->get(),
                              [](Drawable const& drawable) { return drawable.to_json(); });
    };
    auto portrait = encodePortrait(quest.portrait(portraitName));
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto objectiveJson = encodePortrait(offer ? quest.portrait("Objective") : Quest::PortraitRef{});
    if (!objectiveJson)
        return std::unexpected(std::move(objectiveJson.error()));
    JsonArray rewards;
    rewards.reserve(quest.rewards().size());
    for (auto const& item : quest.rewards())
        rewards.emplace_back(item->descriptor().to_json());
    JsonObject view{{"id", quest.quest_id()},
                    {"token", token},
                    {"kind", DIALOG_KIND_NAMES[std::to_underlying(lease.kind)].second},
                    {"title", quest.title()},
                    {"text", offer      ? quest.text()
                             : complete ? quest.completion_text()
                                        : quest.failure_text()},
                    {"portrait", std::move(*portrait)},
                    {"portraitTitle", quest.portrait_title(portraitName).value_or("")},
                    {"objectivePortrait", std::move(*objectiveJson)},
                    {"objectivePortraitTitle",
                     offer ? quest.portrait_title("Objective").value_or("") : String{}},
                    {"rewards", std::move(rewards)},
                    {"money", quest.money()},
                    {"canDecline", offer && (*questTemplate)->canBeAbandoned},
                    {"preview", lease.preview}};
    if (guiConfig)
        view.set("guiConfig", *guiConfig);
    return view;
}

std::expected<Json, StarException> QuestManager::pending_dialog(String const& kind) {
    return pending_dialog(std::span{std::addressof(kind), 1});
}

std::expected<Json, StarException> QuestManager::pending_dialog(std::span<String const> priority) {
    auto preview = dialogs_.end();
    for (auto it = dialogs_.begin(); it != dialogs_.end();) {
        auto const& lease = it->second;
        if (!dialog_lease_valid_(lease)) {
            it = dialogs_.erase(it);
            continue;
        }
        if (preview == dialogs_.end() && lease.preview && !lease.acknowledged)
            preview = it;
        ++it;
    }

    auto unlisted = priority.size();
    std::array<std::size_t, DIALOG_KIND_NAMES.size()> ranks;
    ranks.fill(unlisted);
    for (std::size_t rank = 0; rank < priority.size(); ++rank) {
        auto kind = parse_dialog_kind_(priority[rank].utf8());
        if (!kind)
            return std::unexpected(StarException("Unknown quest dialog kind"));
        auto& slot = ranks[std::to_underlying(*kind)];
        if (slot == unlisted)
            slot = rank;
    }

    auto bestRank =
        preview == dialogs_.end() ? unlisted : ranks[std::to_underlying(DialogKind::Preview)];
    auto firstQuestRank = std::min({ranks[std::to_underlying(DialogKind::Offer)],
                                    ranks[std::to_underlying(DialogKind::Complete)],
                                    ranks[std::to_underlying(DialogKind::Failed)]});
    auto selected = quests_.end();
    DialogKind selectedKind = DialogKind::Offer;
    if (firstQuestRank < bestRank) {
        // Only a better category may displace the first eligible quest in map order.
        for (auto it = quests_.begin(); it != quests_.end(); ++it) {
            auto const& quest = *it->second;
            DialogKind kind;
            switch (quest.state()) {
                case QuestState::Offer:
                    kind = DialogKind::Offer;
                    break;
                case QuestState::Complete:
                    kind = DialogKind::Complete;
                    break;
                case QuestState::Failed:
                    kind = DialogKind::Failed;
                    break;
                default:
                    continue;
            }
            auto rank = ranks[std::to_underlying(kind)];
            if (rank >= bestRank || (kind != DialogKind::Offer && !quest.show_dialog()) ||
                !quest_valid_on_server_(quest))
                continue;
            selected = it;
            selectedKind = kind;
            bestRank = rank;
            if (rank == firstQuestRank)
                break;
        }
    }
    if (selected == quests_.end()) {
        if (bestRank != unlisted)
            return dialog_view_(preview->first, preview->second);
        return Json{};
    }

    auto const& quest = selected->second;
    for (auto const& [token, lease] : dialogs_)
        if (!lease.preview && lease.quest == quest && lease.kind == selectedKind)
            return dialog_view_(token, lease);
    auto token = next_quest_dialog_token();
    DialogLease lease{quest, selectedKind, quest->state_revision(), false};
    auto view = dialog_view_(token, lease);
    if (!view)
        return std::unexpected(std::move(view.error()));
    dialogs_.emplace(token, std::move(lease));
    return view;
}

std::expected<void, StarException> QuestManager::preview_dialog(std::shared_ptr<Quest> quest,
                                                                String const& kind) {
    auto parsedKind = parse_dialog_kind_(kind.utf8());
    if (!parsedKind || *parsedKind == DialogKind::Preview)
        return std::unexpected(StarException("Unknown quest dialog kind"));
    auto stateRevision = quest->state_revision();
    dialogs_.emplace(next_quest_dialog_token(),
                     DialogLease{std::move(quest), *parsedKind, stateRevision, true});
    return {};
}

bool QuestManager::dialog_valid(std::uint64_t token) const {
    auto found = dialogs_.find(token);
    return found != dialogs_.end() && dialog_lease_valid_(found->second);
}

bool QuestManager::dialog_lease_valid_(DialogLease const& lease) const {
    if (lease.preview)
        return true;
    if (lease.stateRevision != lease.quest->state_revision())
        return false;
    auto current = quests_.find_ref(lease.quest->quest_id());
    if (current && current->get() != lease.quest)
        return false;
    if (!current &&
        !(lease.acknowledged && lease.quest->ephemeral() && lease.kind != DialogKind::Offer))
        return false;
    auto state = lease.quest->state();
    return quest_valid_on_server_(*lease.quest) &&
           (lease.kind == DialogKind::Offer      ? state == QuestState::Offer
            : lease.kind == DialogKind::Complete ? state == QuestState::Complete
                                                 : state == QuestState::Failed);
}

bool QuestManager::acknowledge_dialog(std::uint64_t token) {
    auto found = dialogs_.find(token);
    if (found == dialogs_.end() || !dialog_lease_valid_(found->second))
        return false;
    auto& lease = found->second;
    lease.acknowledged = true;
    if (!lease.preview && lease.kind != DialogKind::Offer)
        lease.quest->set_dialog_shown();
    return true;
}

std::expected<Json, StarException> QuestManager::dialog_cinema(std::uint64_t token) const {
    auto found = dialogs_.find(token);
    if (found == dialogs_.end() || !dialog_lease_valid_(found->second))
        return Json{};
    auto const& lease = found->second;
    if (lease.preview || lease.kind != DialogKind::Complete || !player_)
        return Json{};
    auto cinema = lease.quest->completion_cinema();
    if (!cinema)
        return std::unexpected(std::move(cinema.error()));
    if (!*cinema)
        return Json{};
    auto gender = enum_name<GENDER_NAMES>(player_->get().gender());
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    auto path = (**cinema).replace_tags(
        StringMap<String>{{"species", player_->get().species()}, {"gender", String(*gender)}});
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->fetch_json(path);
}

std::expected<bool, StarException> QuestManager::finish_dialog(std::uint64_t token,
                                                               String const& decision) {
    if (decision != "accept" && decision != "decline" && decision != "cancel" &&
        decision != "close")
        return std::unexpected(StarException("Unknown quest dialog decision"));
    auto found = dialogs_.find(token);
    if (found == dialogs_.end())
        return false;
    bool valid = dialog_lease_valid_(found->second);
    auto lease = std::move(found->second);
    // Retire before invoking quest scripts, which may reenter or replace quests.
    dialogs_.erase(found);
    if (!valid)
        return false;
    if (lease.preview || lease.kind != DialogKind::Offer)
        return true;
    std::expected<void, StarException> result;
    if (decision == "accept") {
        result = lease.quest->start();
    } else if (decision == "decline") {
        auto allowed = lease.quest->can_be_abandoned();
        if (!allowed)
            return std::unexpected(std::move(allowed.error()));
        result = *allowed ? lease.quest->decline_offer() : lease.quest->cancel_offer();
    } else {
        result = lease.quest->cancel_offer();
    }
    if (!result)
        return std::unexpected(std::move(result.error()));
    return true;
}

std::shared_ptr<Quest> QuestManager::first_main_quest() const {
    for (auto const& [id, quest] : quests_)
        if (quest->state() == QuestState::Active && quest->main_quest() &&
            quest_valid_on_server_(*quest))
            return quest;
    return {};
}

static std::strong_ordering compare_quest_order(Quest const& left, Quest const& right) {
    auto const byUpdate = left.last_updated_on() <=> right.last_updated_on();
    return byUpdate != 0 ? byUpdate : left.template_id() <=> right.template_id();
}

List<std::shared_ptr<Quest>> QuestManager::list_log_quests_(QuestState state) const {
    List<std::shared_ptr<Quest>> result;
    for (auto const& [id, quest] : quests_)
        if (quest->state() == state && quest->show_in_log() && quest_valid_on_server_(*quest))
            result.push_back(quest);
    std::sort(result.begin(), result.end(), [](auto const& left, auto const& right) {
        return compare_quest_order(*left, *right) < 0;
    });
    return result;
}

List<std::shared_ptr<Quest>> QuestManager::list_active_quests() const {
    return list_log_quests_(QuestState::Active);
}

List<std::shared_ptr<Quest>> QuestManager::list_completed_quests() const {
    return list_log_quests_(QuestState::Complete);
}

std::shared_ptr<Quest> QuestManager::visible_active_quest_(std::optional<String> const& id) const {
    if (id) {
        auto quest = find_active_quest_(*id);
        if (quest && quest->get()->show_in_log())
            return quest->get();
    }
    return {};
}

std::shared_ptr<Quest> QuestManager::current_quest() const {
    return visible_active_quest_(effective_quest_id_());
}
std::optional<String> QuestManager::tracked_quest_id() const {
    return trackedQuestId_;
}
std::shared_ptr<Quest> QuestManager::tracked_quest() const {
    return visible_active_quest_(trackedQuestId_);
}

void QuestManager::select_on_world_quest_(WorldId const& world) {
    std::optional<std::reference_wrapper<Quest const>> latest;
    bool tied = false;
    for (auto const& [id, quest] : quests_) {
        if (quest->state() != QuestState::Active || !quest->show_in_log() ||
            quest->world_id() != world || !quest_valid_on_server_(*quest))
            continue;
        auto const order =
            latest ? compare_quest_order(*quest, latest->get()) : std::strong_ordering::greater;
        if (order > 0) {
            latest = std::cref(*quest);
            tied = false;
        } else if (order == 0) {
            tied = true;
        }
    }
    if (tied) {
        // The log sort is unstable. Nonmatching quests can affect the order of tied
        // matches, so reproduce the original selection from the entire sorted log.
        auto active = list_active_quests();
        for (auto const& quest : std::views::reverse(active)) {
            if (quest->world_id() == world) {
                onWorldQuestId_ = quest->quest_id();
                return;
            }
        }
    } else if (latest) {
        onWorldQuestId_ = latest->get().quest_id();
    }
}
std::expected<std::optional<QuestIndicator>, StarException>
QuestManager::get_quest_indicator(std::shared_ptr<Entity> const& entity) const {
    std::optional<String> type;
    Vec2F position = entity->position() + Vec2F(0, 2.75);
    auto giver = as_ref<InteractiveEntity>(*entity);
    if (giver) {
        auto turnIns = giver->get().turn_in_quests();
        if (!turnIns)
            return std::unexpected(std::move(turnIns.error()));
        for (auto const& id : *turnIns) {
            if (auto quest = find_turn_in_quest_(id)) {
                auto indicator = quest->get()->quest_receiver_indicator();
                if (!indicator)
                    return std::unexpected(std::move(indicator.error()));
                type = std::move(*indicator);
                break;
            }
        }
        if (!type) {
            auto templates = root_.content().get<QuestTemplateDatabase>();
            if (!templates)
                return std::unexpected(std::move(templates.error()));
            if (auto arcs = giver->get().offered_quests()) {
                for (auto const& arc : *arcs) {
                    auto first = first_template_if_startable_(arc, **templates);
                    if (!first)
                        return std::unexpected(std::move(first.error()));
                    if (*first) {
                        type = (*first)->get().questGiverIndicator;
                        break;
                    }
                }
            }
        }
    }
    if (type) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto indicators = (*assets)->json("/quests/quests.config:indicators");
        if (!indicators)
            return std::unexpected(std::move(indicators.error()));
        auto indicator = indicators->get(*type);
        if (!indicator)
            return std::unexpected(std::move(indicator.error()));
        auto image = indicator->get<String>("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (giver) {
            auto indicatorPosition = giver->get().quest_indicator_position();
            if (!indicatorPosition)
                return std::unexpected(std::move(indicatorPosition.error()));
            position = *indicatorPosition;
        }
        return std::optional<QuestIndicator>(QuestIndicator{std::move(*image), position});
    }
    for (auto const& pair : quests_) {
        if (pair.second->state() != QuestState::Active)
            continue;
        auto image = pair.second->custom_indicator(entity);
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (*image) {
            if (giver) {
                auto indicatorPosition = giver->get().quest_indicator_position();
                if (!indicatorPosition)
                    return std::unexpected(std::move(indicatorPosition.error()));
                position = *indicatorPosition;
            }
            return std::optional<QuestIndicator>(QuestIndicator{std::move(**image), position});
        }
    }
    return std::optional<QuestIndicator>();
}
std::shared_ptr<QuestManager::QuestList const> QuestManager::quest_snapshot_() {
    if (!snapshot_)
        snapshot_ = std::make_shared<QuestList const>(quests_.values());
    return snapshot_;
}

std::expected<StringSet, StarException> QuestManager::interesting_objects() {
    StringSet result;
    if (quests_.empty())
        return result;
    for (auto pinned = quest_snapshot_(); auto const& quest : *pinned) {
        auto response = quest->receive_message("interestingObjects", true, JsonArray());
        if (!response)
            return std::unexpected(std::move(response.error()));
        if (!*response || !std::holds_alternative<Json>(**response))
            continue;
        auto entries = std::get<Json>(**response).iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : *entries) {
            auto name = entry.as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            result.add(std::move(*name));
        }
    }
    return result;
}
MessageResponseResult QuestManager::receive_message(String const& message, bool local,
                                                    JsonArray const& args) {
    std::optional<ChainableJsonMessageResponse> result;
    if (quests_.empty())
        return result;
    for (auto pinned = quest_snapshot_(); auto const& quest : *pinned) {
        auto response = quest->receive_message(message, local, args);
        if (!response)
            return std::unexpected(std::move(response.error()));
        if (!result)
            result = std::move(*response);
    }
    return result;
}
std::expected<void, StarException> QuestManager::update(float dt) {
    if (!player_ || !world_)
        return {};
    auto initial = start_initial_quests_();
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    auto tracked = trackedQuestId_ ? find_active_quest_(*trackedQuestId_) : QuestRef{};
    if (!tracked && trackedQuestId_) {
        auto quest = quests_.find_ref(*trackedQuestId_);
        if (!quest || !quest->get()->completion_)
            trackedQuestId_.reset();
    }
    if (onWorldQuestId_) {
        bool stillHere = false;
        if (auto quest = find_active_quest_(*onWorldQuestId_)) {
            auto const& world = quest->get()->world_id();
            stillHere = world && *world == player_->get().client_context()->player_world_id();
        }
        if (!stillHere)
            onWorldQuestId_.reset();
    } else if (trackOnWorldQuests_ && client_) {
        auto const playerWorld = client_->get().client_context()->player_world_id();
        if (!tracked || !tracked->get()->show_in_log() || tracked->get()->world_id() != playerWorld)
            select_on_world_quest_(playerWorld);
    }
    auto shouldRetire = [](Quest const& quest) {
        if (quest.completion_)
            return false;
        auto state = quest.state();
        return state == QuestState::New ||
               ((state == QuestState::Complete || state == QuestState::Failed) &&
                quest.ephemeral() && !quest.show_dialog());
    };
    List<std::pair<String, std::shared_ptr<Quest>>> expired;
    for (auto const& [id, quest] : quests_)
        if (shouldRetire(*quest))
            expired.emplace_back(id, quest);
    for (auto const& [id, quest] : expired) {
        auto stillRetiring = [&] {
            auto current = quests_.find_ref(id);
            return current && current->get() == quest && shouldRetire(*quest);
        };
        if (!stillRetiring())
            continue;
        auto uninitialized = quest->uninit();
        if (!uninitialized)
            return std::unexpected(std::move(uninitialized.error()));
        if (stillRetiring()) {
            quests_.remove(id);
            snapshot_.reset();
        }
    }
    if (quests_.empty())
        return {};
    for (auto pinned = quest_snapshot_(); auto const& quest : *pinned) {
        if (!quest_valid_on_server_(*quest))
            continue;
        auto updated = quest->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}
std::expected<void, StarException> QuestManager::start_initial_quests_() {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json(
        Star::format("/quests/quests.config:initialquests.{}", player_->get().species()));
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto initial = json->iterate_array();
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    for (auto const& entry : *initial) {
        // Decode even already owned quests: descriptor parsing consumes Root RNG
        // on each visit, including for descriptors with explicit seeds.
        auto arc = QuestArcDescriptor::from_json(root_, entry);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        auto start = can_start(*arc);
        if (!start)
            return std::unexpected(std::move(start.error()));
        if (*start) {
            auto quest = Quest::create(root_, std::move(*arc), 0, player_->get());
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            auto offered = offer(std::move(*quest));
            if (!offered)
                return std::unexpected(std::move(offered.error()));
        }
    }
    return {};
}
bool QuestManager::quest_valid_on_server_(Quest const& quest) const {
    if (!quest.hide_cross_server())
        return true;
    auto const server = quest.server_uuid();
    return !server || (player_ && *server == player_->get().client_context()->server_uuid());
}
}  // namespace Star
