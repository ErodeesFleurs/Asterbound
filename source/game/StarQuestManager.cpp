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
QuestManager::QuestManager(Root& root, Player& player) : m_root(root), m_player(player) {}
std::expected<StringMap<std::shared_ptr<Quest>>, StarException>
QuestManager::read_quests(Root& root, Json const& json) {
    auto versions = root.versioningDatabase();
    if (!versions)
        return std::unexpected(std::move(versions.error()));
    auto templates = root.quest_template_database();
    if (!templates)
        return std::unexpected(std::move(templates.error()));
    auto entries = json.iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    StringMap<std::shared_ptr<Quest>> result;
    Quest::DiskCatalogs catalogs{**versions, **templates};
    for (auto const& [id, record] : *entries) {
        auto quest = Quest::disk_load(root, record, std::ref(catalogs));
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
    auto loaded = read_quests(m_root, *json);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto current = quests.opt_string("currentQuest");
    if (!current)
        return std::unexpected(std::move(current.error()));
    m_quests = std::move(*loaded);
    m_snapshot.reset();
    m_dialogs.clear();
    m_tracked_quest_id = std::move(*current);
    return {};
}
std::expected<Json, StarException> QuestManager::disk_store() const {
    if (m_publishing_followup)
        return std::unexpected(StarException("Cannot save quests during follow-up publication"));
    auto quests = json_from_map_v(m_quests, [](std::shared_ptr<Quest> const& quest) {
        return quest->disk_store();
    });
    if (!quests)
        return std::unexpected(std::move(quests.error()));
    return JsonObject{{"quests", std::move(*quests)},
                      {"currentQuest", json_from_optional(m_tracked_quest_id)}};
}
void QuestManager::set_universe_client(
    std::optional<std::reference_wrapper<UniverseClient>> client) {
    m_client = client;
}
std::expected<void, StarException> QuestManager::init(Player& player, World& world) {
    m_player = player;
    m_world = world;
    m_client = player.universe_client();
    for (auto const& quest : m_quests.values()) {
        if (!quest_valid_on_server(*quest))
            continue;
        auto initialized = quest->init(player, world, m_client);
        if (!initialized) {
            auto error = std::move(initialized.error());
            auto shutdown = uninit();
            if (!shutdown)
                error = error.with_related(shutdown.error(), "Error rolling back quest manager");
            return std::unexpected(std::move(error));
        }
    }
    m_track_on_world_quests = true;
    if (m_tracked_quest_id) {
        auto quest = m_quests.find_ref(*m_tracked_quest_id);
        if (quest && !quest_valid_on_server(*quest->get()))
            m_tracked_quest_id.reset();
    }
    return {};
}
std::expected<void, StarException> QuestManager::uninit() {
    std::optional<StarException> error;
    // Expiring a domain decision lease is cancellation, never acceptance.
    while (!m_dialogs.empty()) {
        auto cancelled = finish_dialog(m_dialogs.begin()->first, "cancel");
        if (!cancelled && !error)
            error = std::move(cancelled.error());
    }
    for (auto const& quest : m_quests.values()) {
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
    for (auto const& [id, quest] : m_quests)
        quest->detach_player();
    m_dialogs.clear();
    m_world.reset();
    m_player.reset();
    m_client.reset();
    m_track_on_world_quests = false;
}
std::expected<bool, StarException> QuestManager::can_start(QuestArcDescriptor const& arc) const {
    if (!m_player || arc.quests.empty())
        return false;
    auto database = m_root.quest_template_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto first = first_template_if_startable(arc, **database);
    if (!first)
        return std::unexpected(std::move(first.error()));
    return static_cast<bool>(*first);
}

std::expected<QuestManager::TemplateRef, StarException>
QuestManager::first_template_if_startable(QuestArcDescriptor const& arc,
                                          QuestTemplateDatabase const& database) const {
    if (!m_player)
        return std::nullopt;
    TemplateRef first;
    for (auto const& descriptor : arc.quests) {
        auto config = database.find_quest_template(descriptor.template_id);
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (!*config)
            return std::nullopt;
        if (auto quest = m_quests.find_ref(descriptor.quest_id))
            if (quest->get()->state() != QuestState::Failed)
                return std::nullopt;
        auto const& quest_template = (*config)->get();
        for (auto const& prerequisite : quest_template.prerequisite_quests)
            if (!has_completed(prerequisite))
                return std::nullopt;
        if (!quest_template.required_items.empty()) {
            auto inventory = m_player->get().inventory();
            for (auto const& item : quest_template.required_items)
                if (!inventory->has_item(item))
                    return std::nullopt;
        }
        if (quest_template.required_ship_level &&
            m_player->get().ship_upgrades().ship_level < *quest_template.required_ship_level)
            return std::nullopt;
        if (!first)
            first = *config;
    }
    return first;
}
std::expected<void, StarException> QuestManager::offer(std::shared_ptr<Quest> quest) {
    auto offered = publish_offer(quest);
    if (!offered)
        return std::unexpected(std::move(offered.error().error));
    return {};
}

std::expected<void, QuestManager::OfferFailure>
QuestManager::publish_offer(std::shared_ptr<Quest> const& quest,
                            std::optional<std::reference_wrapper<Quest const>> completing) {
    if (!m_player || !m_world)
        return std::unexpected(
            OfferFailure{StarException("Cannot offer a quest without an attached player world"),
                         true});
    auto const& id = quest->quest_id();
    if (auto current = m_quests.find_ref(id);
        current && current->get()->m_completion &&
        (!completing || std::addressof(*current->get()) != std::addressof(completing->get()))) {
        return std::unexpected(
            OfferFailure{StarException::
                             format("Cannot replace quest '{}' while its completion is pending",
                                    id),
                         true});
    }
    auto was_publishing_followup = m_publishing_followup;
    auto restore = make_scope_exit([&] { m_publishing_followup = was_publishing_followup; });
    m_publishing_followup |= completing.has_value();
    auto previous = std::exchange(m_quests[id], quest);
    m_snapshot.reset();
    auto still_published = [&] {
        auto current = m_quests.find_ref(id);
        return current && current->get() == quest;
    };
    auto target = quest->show_accept_dialog() ? QuestState::Offer : QuestState::Active;
    auto previous_revision = quest->state_revision();
    auto initialized = quest->init(m_player->get(), m_world->get(), m_client);
    if (initialized && still_published())
        initialized = quest->prepare_offer(target);
    if (!initialized) {
        // A follow-up whose init changed the candidate's state or replaced it has
        // already made an observable decision. Do not roll it back or replay it.
        bool retryable = still_published() && !quest->m_completion &&
                         (!completing || quest->state_revision() == previous_revision);
        if (retryable) {
            if (previous)
                m_quests[id] = std::move(previous);
            else
                m_quests.remove(id);
            m_snapshot.reset();
        }
        if (!still_published())
            quest->detach_player();
        return std::unexpected(OfferFailure{std::move(initialized.error()), retryable});
    }
    // Once dispatched, scripts may have committed effects; never replay their decision.
    if (still_published()) {
        if (auto dispatched = quest->dispatch_offer(target); !dispatched)
            return std::unexpected(OfferFailure{std::move(dispatched.error()), false});
    }
    return {};
}
StringList QuestManager::quest_ids() const {
    return m_quests.keys();
}

StringList QuestManager::server_quest_ids() const {
    // Legacy Lua observed the filtered map's bucket order, not the source map's.
    // Replay only its keys with the same hash and growth policy.
    HashSet<std::reference_wrapper<String const>, ValueHash<String>, std::equal_to<String>> visible;
    for (auto const& [id, quest] : m_quests)
        if (quest_valid_on_server(*quest))
            visible.add(std::cref(id));
    StringList result;
    result.reserve(visible.size());
    for (auto id : visible)
        result.push_back(id.get());
    return result;
}

std::expected<std::shared_ptr<Quest>, StarException>
QuestManager::get_quest(String const& id) const {
    auto result = m_quests.get(id);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->get();
}

std::shared_ptr<Quest> QuestManager::find_quest(String const& id) const {
    auto quest = m_quests.find_ref(id);
    return quest ? quest->get() : nullptr;
}

bool QuestManager::has_quest(String const& id) const {
    return m_quests.contains(id);
}
bool QuestManager::has_accepted_quest(String const& id) const {
    auto quest = m_quests.find_ref(id);
    if (!quest)
        return false;
    auto const state = quest->get()->state();
    return state != QuestState::New && state != QuestState::Offer;
}

QuestManager::QuestRef QuestManager::find_active_quest(String const& id) const {
    auto quest = m_quests.find_ref(id);
    return quest && quest->get()->state() == QuestState::Active ? quest : QuestRef{};
}

bool QuestManager::is_active(String const& id) const {
    return find_active_quest(id).has_value();
}

std::optional<String> const& QuestManager::effective_quest_id() const {
    return m_on_world_quest_id ? m_on_world_quest_id : m_tracked_quest_id;
}

bool QuestManager::is_current(String const& id) const {
    return effective_quest_id() == id;
}
bool QuestManager::is_tracked(String const& id) const {
    return m_tracked_quest_id == id;
}
void QuestManager::set_as_tracked(std::optional<String> id) {
    if (id && is_active(*id)) {
        m_tracked_quest_id = std::move(id);
        if (m_on_world_quest_id) {
            m_on_world_quest_id.reset();
            m_track_on_world_quests = false;
        }
    } else {
        m_tracked_quest_id.reset();
        m_track_on_world_quests = true;
    }
}

void QuestManager::mark_as_read(String const& id) {
    if (auto quest = m_quests.find_ref(id))
        quest->get()->mark_as_read();
}

bool QuestManager::has_completed(String const& id) const {
    auto quest = m_quests.find_ref(id);
    return quest && quest->get()->state() == QuestState::Complete;
}

QuestManager::QuestRef QuestManager::find_turn_in_quest(String const& id) const {
    auto quest = find_active_quest(id);
    return quest && quest->get()->can_turn_in() ? quest : QuestRef{};
}

bool QuestManager::can_turn_in(String const& id) const {
    return find_turn_in_quest(id).has_value();
}

std::shared_ptr<Quest> QuestManager::turn_in_quest(String const& id) const {
    auto quest = find_turn_in_quest(id);
    return quest ? quest->get() : nullptr;
}
namespace {
std::uint64_t next_quest_dialog_token() {
    static std::atomic<std::uint64_t> token{0};
    return token.fetch_add(1, std::memory_order_relaxed) + 1;
}
}  // namespace

std::optional<QuestManager::DialogKind> QuestManager::parse_dialog_kind(std::string_view kind) {
    auto found = std::ranges::find(dialog_kind_names, kind);
    if (found == dialog_kind_names.end())
        return {};
    return static_cast<DialogKind>(found - dialog_kind_names.begin());
}

std::expected<Json, StarException> QuestManager::dialog_view(std::uint64_t token,
                                                             DialogLease const& lease) const {
    auto const& quest = *lease.quest;
    auto quest_template = quest.get_template();
    if (!quest_template)
        return std::unexpected(std::move(quest_template.error()));
    bool offer = lease.kind == DialogKind::Offer;
    bool complete = lease.kind == DialogKind::Complete;
    auto const& gui_config = offer      ? (*quest_template)->new_quest_gui_config
                             : complete ? (*quest_template)->quest_complete_gui_config
                                        : (*quest_template)->quest_failed_gui_config;
    String portrait_name = offer      ? String("QuestStarted")
                           : complete ? String("QuestComplete")
                                      : String("QuestFailed");
    auto encode_portrait = [](Quest::PortraitRef layers) -> std::expected<Json, StarException> {
        if (!layers)
            return JsonArray{};
        return json_from_list(layers->get(),
                              [](Drawable const& drawable) { return drawable.to_json(); });
    };
    auto portrait = encode_portrait(quest.portrait(portrait_name));
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto objective_json =
        encode_portrait(offer ? quest.portrait("Objective") : Quest::PortraitRef{});
    if (!objective_json)
        return std::unexpected(std::move(objective_json.error()));
    JsonArray rewards;
    rewards.reserve(quest.rewards().size());
    for (auto const& item : quest.rewards())
        rewards.emplace_back(item->descriptor().to_json());
    JsonObject view{{"id", quest.quest_id()},
                    {"token", token},
                    {"kind", dialog_kind_names[std::to_underlying(lease.kind)]},
                    {"title", quest.title()},
                    {"text", offer      ? quest.text()
                             : complete ? quest.completion_text()
                                        : quest.failure_text()},
                    {"portrait", std::move(*portrait)},
                    {"portraitTitle", quest.portrait_title(portrait_name).value_or("")},
                    {"objectivePortrait", std::move(*objective_json)},
                    {"objectivePortraitTitle",
                     offer ? quest.portrait_title("Objective").value_or("") : String{}},
                    {"rewards", std::move(rewards)},
                    {"money", quest.money()},
                    {"canDecline", offer && (*quest_template)->can_be_abandoned},
                    {"preview", lease.preview}};
    if (gui_config)
        view.set("guiConfig", *gui_config);
    return view;
}

std::expected<Json, StarException> QuestManager::pending_dialog(String const& kind) {
    return pending_dialog(std::span{std::addressof(kind), 1});
}

std::expected<Json, StarException> QuestManager::pending_dialog(std::span<String const> priority) {
    auto preview = m_dialogs.end();
    for (auto it = m_dialogs.begin(); it != m_dialogs.end();) {
        auto const& lease = it->second;
        if (!dialog_lease_valid(lease)) {
            it = m_dialogs.erase(it);
            continue;
        }
        if (preview == m_dialogs.end() && lease.preview && !lease.acknowledged)
            preview = it;
        ++it;
    }

    auto unlisted = priority.size();
    std::array<std::size_t, dialog_kind_names.size()> ranks;
    ranks.fill(unlisted);
    for (std::size_t rank = 0; rank < priority.size(); ++rank) {
        auto kind = parse_dialog_kind(priority[rank].utf8());
        if (!kind)
            return std::unexpected(StarException("Unknown quest dialog kind"));
        auto& slot = ranks[std::to_underlying(*kind)];
        if (slot == unlisted)
            slot = rank;
    }

    auto best_rank =
        preview == m_dialogs.end() ? unlisted : ranks[std::to_underlying(DialogKind::Preview)];
    auto first_quest_rank = std::min({ranks[std::to_underlying(DialogKind::Offer)],
                                      ranks[std::to_underlying(DialogKind::Complete)],
                                      ranks[std::to_underlying(DialogKind::Failed)]});
    auto selected = m_quests.end();
    DialogKind selected_kind = DialogKind::Offer;
    if (first_quest_rank < best_rank) {
        // Only a better category may displace the first eligible quest in map order.
        for (auto it = m_quests.begin(); it != m_quests.end(); ++it) {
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
            if (rank >= best_rank || (kind != DialogKind::Offer && !quest.show_dialog()) ||
                !quest_valid_on_server(quest))
                continue;
            selected = it;
            selected_kind = kind;
            best_rank = rank;
            if (rank == first_quest_rank)
                break;
        }
    }
    if (selected == m_quests.end()) {
        if (best_rank != unlisted)
            return dialog_view(preview->first, preview->second);
        return Json{};
    }

    auto const& quest = selected->second;
    for (auto const& [token, lease] : m_dialogs)
        if (!lease.preview && lease.quest == quest && lease.kind == selected_kind)
            return dialog_view(token, lease);
    auto token = next_quest_dialog_token();
    DialogLease lease{quest, selected_kind, quest->state_revision(), false};
    auto view = dialog_view(token, lease);
    if (!view)
        return std::unexpected(std::move(view.error()));
    m_dialogs.emplace(token, std::move(lease));
    return view;
}

std::expected<void, StarException> QuestManager::preview_dialog(std::shared_ptr<Quest> quest,
                                                                String const& kind) {
    auto parsed_kind = parse_dialog_kind(kind.utf8());
    if (!parsed_kind || *parsed_kind == DialogKind::Preview)
        return std::unexpected(StarException("Unknown quest dialog kind"));
    auto state_revision = quest->state_revision();
    m_dialogs.emplace(next_quest_dialog_token(),
                      DialogLease{std::move(quest), *parsed_kind, state_revision, true});
    return {};
}

bool QuestManager::dialog_valid(std::uint64_t token) const {
    auto found = m_dialogs.find(token);
    return found != m_dialogs.end() && dialog_lease_valid(found->second);
}

bool QuestManager::dialog_lease_valid(DialogLease const& lease) const {
    if (lease.preview)
        return true;
    if (lease.state_revision != lease.quest->state_revision())
        return false;
    auto current = m_quests.find_ref(lease.quest->quest_id());
    if (current && current->get() != lease.quest)
        return false;
    if (!current &&
        !(lease.acknowledged && lease.quest->ephemeral() && lease.kind != DialogKind::Offer))
        return false;
    auto state = lease.quest->state();
    return quest_valid_on_server(*lease.quest) &&
           (lease.kind == DialogKind::Offer      ? state == QuestState::Offer
            : lease.kind == DialogKind::Complete ? state == QuestState::Complete
                                                 : state == QuestState::Failed);
}

bool QuestManager::acknowledge_dialog(std::uint64_t token) {
    auto found = m_dialogs.find(token);
    if (found == m_dialogs.end() || !dialog_lease_valid(found->second))
        return false;
    auto& lease = found->second;
    lease.acknowledged = true;
    if (!lease.preview && lease.kind != DialogKind::Offer)
        lease.quest->set_dialog_shown();
    return true;
}

std::expected<Json, StarException> QuestManager::dialog_cinema(std::uint64_t token) const {
    auto found = m_dialogs.find(token);
    if (found == m_dialogs.end() || !dialog_lease_valid(found->second))
        return Json{};
    auto const& lease = found->second;
    if (lease.preview || lease.kind != DialogKind::Complete || !m_player)
        return Json{};
    auto cinema = lease.quest->completion_cinema();
    if (!cinema)
        return std::unexpected(std::move(cinema.error()));
    if (!*cinema)
        return Json{};
    auto gender = enum_name<gender_names>(m_player->get().gender());
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    auto path = (**cinema).replace_tags(
        StringMap<String>{{"species", m_player->get().species()}, {"gender", String(*gender)}});
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->fetch_json(path);
}

std::expected<bool, StarException> QuestManager::finish_dialog(std::uint64_t token,
                                                               String const& decision) {
    if (decision != "accept" && decision != "decline" && decision != "cancel" &&
        decision != "close")
        return std::unexpected(StarException("Unknown quest dialog decision"));
    auto found = m_dialogs.find(token);
    if (found == m_dialogs.end())
        return false;
    bool valid = dialog_lease_valid(found->second);
    auto lease = std::move(found->second);
    // Retire before invoking quest scripts, which may reenter or replace quests.
    m_dialogs.erase(found);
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
    for (auto const& [id, quest] : m_quests)
        if (quest->state() == QuestState::Active && quest->main_quest() &&
            quest_valid_on_server(*quest))
            return quest;
    return {};
}

static std::strong_ordering compare_quest_order(Quest const& left, Quest const& right) {
    auto const by_update = left.last_updated_on() <=> right.last_updated_on();
    return by_update != 0 ? by_update : left.template_id() <=> right.template_id();
}

List<std::shared_ptr<Quest>> QuestManager::list_log_quests(QuestState state) const {
    List<std::shared_ptr<Quest>> result;
    for (auto const& [id, quest] : m_quests)
        if (quest->state() == state && quest->show_in_log() && quest_valid_on_server(*quest))
            result.push_back(quest);
    std::sort(result.begin(), result.end(), [](auto const& left, auto const& right) {
        return compare_quest_order(*left, *right) < 0;
    });
    return result;
}

List<std::shared_ptr<Quest>> QuestManager::list_active_quests() const {
    return list_log_quests(QuestState::Active);
}

List<std::shared_ptr<Quest>> QuestManager::list_completed_quests() const {
    return list_log_quests(QuestState::Complete);
}

std::shared_ptr<Quest> QuestManager::visible_active_quest(std::optional<String> const& id) const {
    if (id) {
        auto quest = find_active_quest(*id);
        if (quest && quest->get()->show_in_log())
            return quest->get();
    }
    return {};
}

std::shared_ptr<Quest> QuestManager::current_quest() const {
    return visible_active_quest(effective_quest_id());
}
std::optional<String> QuestManager::tracked_quest_id() const {
    return m_tracked_quest_id;
}
std::shared_ptr<Quest> QuestManager::tracked_quest() const {
    return visible_active_quest(m_tracked_quest_id);
}

void QuestManager::select_on_world_quest(WorldId const& world) {
    std::optional<std::reference_wrapper<Quest const>> latest;
    bool tied = false;
    for (auto const& [id, quest] : m_quests) {
        if (quest->state() != QuestState::Active || !quest->show_in_log() ||
            quest->world_id() != world || !quest_valid_on_server(*quest))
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
                m_on_world_quest_id = quest->quest_id();
                return;
            }
        }
    } else if (latest) {
        m_on_world_quest_id = latest->get().quest_id();
    }
}
std::expected<std::optional<QuestIndicator>, StarException>
QuestManager::get_quest_indicator(std::shared_ptr<Entity> const& entity) const {
    std::optional<String> type;
    Vec2F position = entity->position() + Vec2F(0, 2.75);
    auto giver = as_ref<InteractiveEntity>(*entity);
    if (giver) {
        auto turn_ins = giver->get().turn_in_quests();
        if (!turn_ins)
            return std::unexpected(std::move(turn_ins.error()));
        for (auto const& id : *turn_ins) {
            if (auto quest = find_turn_in_quest(id)) {
                auto indicator = quest->get()->quest_receiver_indicator();
                if (!indicator)
                    return std::unexpected(std::move(indicator.error()));
                type = std::move(*indicator);
                break;
            }
        }
        if (!type) {
            auto templates = m_root.quest_template_database();
            if (!templates)
                return std::unexpected(std::move(templates.error()));
            if (auto arcs = giver->get().offered_quests()) {
                for (auto const& arc : *arcs) {
                    auto first = first_template_if_startable(arc, **templates);
                    if (!first)
                        return std::unexpected(std::move(first.error()));
                    if (*first) {
                        type = (*first)->get().quest_giver_indicator;
                        break;
                    }
                }
            }
        }
    }
    if (type) {
        auto assets = m_root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto indicators = (*assets)->json("/quests/quests.config:indicators");
        if (!indicators)
            return std::unexpected(std::move(indicators.error()));
        auto indicator = indicators->get(*type);
        if (!indicator)
            return std::unexpected(std::move(indicator.error()));
        auto image = indicator->get_string("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (giver) {
            auto indicator_position = giver->get().quest_indicator_position();
            if (!indicator_position)
                return std::unexpected(std::move(indicator_position.error()));
            position = *indicator_position;
        }
        return std::optional<QuestIndicator>(QuestIndicator{std::move(*image), position});
    }
    for (auto const& pair : m_quests) {
        if (pair.second->state() != QuestState::Active)
            continue;
        auto image = pair.second->custom_indicator(entity);
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (*image) {
            if (giver) {
                auto indicator_position = giver->get().quest_indicator_position();
                if (!indicator_position)
                    return std::unexpected(std::move(indicator_position.error()));
                position = *indicator_position;
            }
            return std::optional<QuestIndicator>(QuestIndicator{std::move(**image), position});
        }
    }
    return std::optional<QuestIndicator>();
}
std::shared_ptr<QuestManager::QuestList const> QuestManager::quest_snapshot() {
    if (!m_snapshot)
        m_snapshot = std::make_shared<QuestList const>(m_quests.values());
    return m_snapshot;
}

std::expected<StringSet, StarException> QuestManager::interesting_objects() {
    StringSet result;
    if (m_quests.empty())
        return result;
    for (auto pinned = quest_snapshot(); auto const& quest : *pinned) {
        auto response = quest->receive_message("interestingObjects", true, JsonArray());
        if (!response)
            return std::unexpected(std::move(response.error()));
        if (!*response || !std::holds_alternative<Json>(**response))
            continue;
        auto entries = std::get<Json>(**response).iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : *entries) {
            auto name = entry.to_string();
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
    if (m_quests.empty())
        return result;
    for (auto pinned = quest_snapshot(); auto const& quest : *pinned) {
        auto response = quest->receive_message(message, local, args);
        if (!response)
            return std::unexpected(std::move(response.error()));
        if (!result)
            result = std::move(*response);
    }
    return result;
}
std::expected<void, StarException> QuestManager::update(float dt) {
    if (!m_player || !m_world)
        return {};
    auto initial = start_initial_quests();
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    auto tracked = m_tracked_quest_id ? find_active_quest(*m_tracked_quest_id) : QuestRef{};
    if (!tracked && m_tracked_quest_id) {
        auto quest = m_quests.find_ref(*m_tracked_quest_id);
        if (!quest || !quest->get()->m_completion)
            m_tracked_quest_id.reset();
    }
    if (m_on_world_quest_id) {
        bool still_here = false;
        if (auto quest = find_active_quest(*m_on_world_quest_id)) {
            auto const& world = quest->get()->world_id();
            still_here = world && *world == m_player->get().client_context()->player_world_id();
        }
        if (!still_here)
            m_on_world_quest_id.reset();
    } else if (m_track_on_world_quests && m_client) {
        auto const player_world = m_client->get().client_context()->player_world_id();
        if (!tracked || !tracked->get()->show_in_log() ||
            tracked->get()->world_id() != player_world)
            select_on_world_quest(player_world);
    }
    auto should_retire = [](Quest const& quest) {
        if (quest.m_completion)
            return false;
        auto state = quest.state();
        return state == QuestState::New ||
               ((state == QuestState::Complete || state == QuestState::Failed) &&
                quest.ephemeral() && !quest.show_dialog());
    };
    List<std::pair<String, std::shared_ptr<Quest>>> expired;
    for (auto const& [id, quest] : m_quests)
        if (should_retire(*quest))
            expired.emplace_back(id, quest);
    for (auto const& [id, quest] : expired) {
        auto still_retiring = [&] {
            auto current = m_quests.find_ref(id);
            return current && current->get() == quest && should_retire(*quest);
        };
        if (!still_retiring())
            continue;
        auto uninitialized = quest->uninit();
        if (!uninitialized)
            return std::unexpected(std::move(uninitialized.error()));
        if (still_retiring()) {
            m_quests.remove(id);
            m_snapshot.reset();
        }
    }
    if (m_quests.empty())
        return {};
    for (auto pinned = quest_snapshot(); auto const& quest : *pinned) {
        if (!quest_valid_on_server(*quest))
            continue;
        auto updated = quest->update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}
std::expected<void, StarException> QuestManager::start_initial_quests() {
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json(
        Star::format("/quests/quests.config:initialquests.{}", m_player->get().species()));
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto initial = json->iterate_array();
    if (!initial)
        return std::unexpected(std::move(initial.error()));
    for (auto const& entry : *initial) {
        // Decode even already owned quests: descriptor parsing consumes Root RNG
        // on each visit, including for descriptors with explicit seeds.
        auto arc = QuestArcDescriptor::from_json(m_root, entry);
        if (!arc)
            return std::unexpected(std::move(arc.error()));
        auto start = can_start(*arc);
        if (!start)
            return std::unexpected(std::move(start.error()));
        if (*start) {
            auto quest = Quest::create(m_root, std::move(*arc), 0, m_player->get());
            if (!quest)
                return std::unexpected(std::move(quest.error()));
            auto offered = offer(std::move(*quest));
            if (!offered)
                return std::unexpected(std::move(offered.error()));
        }
    }
    return {};
}
bool QuestManager::quest_valid_on_server(Quest const& quest) const {
    if (!quest.hide_cross_server())
        return true;
    auto const server = quest.server_uuid();
    return !server || (m_player && *server == m_player->get().client_context()->server_uuid());
}
}  // namespace Star
