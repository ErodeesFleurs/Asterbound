import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.logging;
import star.assets;
import star.root_base;
import star.root;
import star.codex;
import star.codex_database;
import star.player_codexes;

namespace Star {

namespace {
std::atomic<std::uint64_t> gNextDomainId{1};
}

PlayerCodexes::PlayerCodexes(Root& root)
    : root_(root),
      domainId_(gNextDomainId.fetch_add(1, std::memory_order_relaxed)) {}

std::expected<std::shared_ptr<PlayerCodexes>, StarException>
PlayerCodexes::create(Root& root, Json const& json) {
    auto domain = std::make_shared<PlayerCodexes>(root);
    if (json.is_null())
        return domain;
    auto entries = json.object_ptr();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    if ((*entries)->empty())
        return domain;
    auto database = root.content().get<CodexDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    for (auto const& [id, state] : **entries) {
        auto read = state.as<bool>();
        if (!read)
            return std::unexpected(std::move(read.error()));
        if (auto codex = (*database)->find(id)) {
            domain->insert_(id, std::move(codex), *read);
        } else if (auto logged = root.logger().debug("Failed to load missing codex '{}'", id);
                   !logged) {
            return std::unexpected(std::move(logged.error()));
        }
    }
    return domain;
}

Json PlayerCodexes::to_json() const {
    JsonObject entries;
    // Binary JSON preserves bucket iteration order on write. Keep the historical
    // growth sequence: reserving can change which unread book is first on reload.
    for (auto const& [id, entry] : codexes_)
        entries.emplace(id, entry.read);
    return entries;
}

List<CodexEntry> PlayerCodexes::entries() const {
    auto const size = codexes_.size();
    if (titleOrder_.empty() && size != 0) {
        titleOrder_.reserve(size);
        for (auto const& entry : codexes_)
            titleOrder_.emplace_back(entry.second);
        std::sort(titleOrder_.begin(), titleOrder_.end(),
                  [](auto const& leftRef, auto const& rightRef) {
                      auto const& left = *leftRef.get().codex;
                      auto const& right = *rightRef.get().codex;
                      auto const titleOrder = left.title() <=> right.title();
                      return titleOrder == 0 ? left.id() < right.id() : titleOrder < 0;
                  });
    }

    List<CodexEntry> result;
    result.reserve(size);
    if (unreadCount_ == 0 || unreadCount_ == size) {
        for (auto const& entry : titleOrder_)
            result.push_back(entry.get());
        return result;
    }
    for (auto const& entry : titleOrder_) {
        if (!entry.get().read)
            result.push_back(entry.get());
    }
    for (auto const& entry : titleOrder_) {
        if (entry.get().read)
            result.push_back(entry.get());
    }
    return result;
}

std::shared_ptr<Codex const> PlayerCodexes::find(String const& id) const {
    if (auto entry = codexes_.find_ref(id))
        return entry->get().codex;
    return {};
}

bool PlayerCodexes::contains(String const& id) const {
    return codexes_.contains(id);
}

CodexLearnResult PlayerCodexes::insert_(String const& id, std::shared_ptr<Codex const> codex,
                                        bool read) {
    if (!codexes_.try_emplace(id, std::move(codex), read).second)
        return CodexLearnResult::AlreadyKnown;
    titleOrder_.clear();
    if (!read)
        ++unreadCount_;
    ++revision_;
    return CodexLearnResult::Learned;
}

std::expected<CodexLearnResult, StarException> PlayerCodexes::learn(String const& id, bool read) {
    if (contains(id))
        return CodexLearnResult::AlreadyKnown;
    auto database = root_.content().get<CodexDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto codex = (*database)->find(id);
    if (!codex)
        return CodexLearnResult::NotFound;
    return insert_(id, std::move(codex), read);
}

bool PlayerCodexes::is_read(String const& id) const {
    auto entry = codexes_.find_ref(id);
    return entry && entry->get().read;
}

bool PlayerCodexes::set_read(String const& id, bool read) {
    auto entry = codexes_.find_ref(id);
    if (!entry || entry->get().read == read)
        return false;
    entry->get().read = read;
    if (read)
        --unreadCount_;
    else
        ++unreadCount_;
    ++revision_;
    return true;
}

std::expected<void, StarException> PlayerCodexes::learn_initial(String const& species) {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json(Star::format("/player.config:defaultCodexes.{}", species));
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto defaults = config->array_ptr();
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    // Validate the complete list before modifying this domain.
    for (auto const& value : **defaults) {
        if (!value.is_type(Json::Type::String))
            return std::unexpected(value.as<String>().error());
    }
    std::shared_ptr<CodexDatabase const> database;
    for (auto const& value : **defaults) {
        auto id = value.string_ptr();
        if (contains(**id))
            continue;
        if (!database) {
            auto loaded = root_.content().get<CodexDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }
        if (auto codex = database->find(**id))
            insert_(**id, std::move(codex), true);
    }
    return {};
}

std::shared_ptr<Codex const> PlayerCodexes::find_first_unread_() const {
    for (auto const& entry : codexes_) {
        if (!entry.second.read)
            return entry.second.codex;
    }
    return {};
}

}  // namespace Star
