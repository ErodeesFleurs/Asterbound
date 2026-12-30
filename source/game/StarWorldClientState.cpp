import std;

import star.algorithm;
import star.assets;
import star.byte_array;
import star.entity;
import star.entity_map;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.net_compatibility;
import star.rect;
import star.root;
import star.vector;
import star.world_client_state;

namespace Star {

std::expected<std::shared_ptr<WorldClientState>, StarException>
WorldClientState::create(Root& root) {
    auto clientConfig = load_client_config_(root);
    if (!clientConfig)
        return std::unexpected(std::move(clientConfig.error()));
    return create_from_config_(*clientConfig);
}

std::expected<Json, StarException> WorldClientState::load_client_config_(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->json("/client.config");
}

std::expected<std::shared_ptr<WorldClientState>, StarException>
WorldClientState::create_from_config_(Json const& clientConfig) {
    auto windowBorder = clientConfig.get<std::int64_t>("windowMonitoringBorder");
    if (!windowBorder)
        return std::unexpected(std::move(windowBorder.error()));
    auto presenceBorder = clientConfig.get<std::int64_t>("presenceEntityMonitoringBorder");
    if (!presenceBorder)
        return std::unexpected(std::move(presenceBorder.error()));
    auto validBorder = [](std::int64_t border) {
        return std::in_range<int>(border) && std::in_range<int>(2 * border);
    };
    if (!validBorder(*windowBorder) || !validBorder(*presenceBorder))
        return std::unexpected(StarException("Client monitoring border exceeds tile range"));
    auto state = std::shared_ptr<WorldClientState>(new WorldClientState());
    state->windowMonitoringBorder_ = static_cast<int>(*windowBorder);
    state->presenceEntityMonitoringBorder_ = static_cast<int>(*presenceBorder);
    if (auto registered = std::
            apply([&](auto&... fields) { return state->netGroup_.add_net_elements({fields...}); },
                  state->fields_());
        !registered)
        return std::unexpected(std::move(registered.error()));
    return state;
}

WorldClientState::WorldClientState() {
    playerId_.set(NULL_ENTITY_ID);
}

RectI WorldClientState::window() const {
    return RectI::with_size(Vec2I(static_cast<int>(windowXMin_.get()),
                                  static_cast<int>(windowYMin_.get())),
                            Vec2I(static_cast<int>(windowWidth_.get()),
                                  static_cast<int>(windowHeight_.get())));
}

void WorldClientState::set_window(RectI const& window) {
    windowXMin_.set(window.x_min());
    windowYMin_.set(window.y_min());
    windowWidth_.set(window.width());
    windowHeight_.set(window.height());
}

Vec2F WorldClientState::window_center() const {
    return RectF(window()).center();
}

EntityId WorldClientState::player_id() const {
    return static_cast<EntityId>(playerId_.get());
}

void WorldClientState::set_player(EntityId playerId) {
    playerId_.set(playerId);
}

void WorldClientState::set_client_presence_entities(List<EntityId> entities) {
    if (clientPresenceEntities_.get() != entities)
        clientPresenceEntities_.push(std::move(entities));
}

List<RectI> WorldClientState::monitoring_regions(EntityMap const& entityMap) const {
    List<RectI> regions;

    auto const visible = window();
    auto const windowRegion = visible.padded(windowMonitoringBorder_);
    if (visible != RectI())
        regions.push_back(windowRegion);

    auto entityBounds = [](Entity const& entity) {
        return RectI::integral(entity.meta_bound_box().translated(entity.position()));
    };
    if (auto player = entityMap.entity(player_id())) {
        // Keep the player's surroundings loaded even while the camera pans away.
        regions.push_back(RectI::with_center(entityBounds(*player).center(), windowRegion.size()));
    }

    for (auto entityId : clientPresenceEntities_.get()) {
        if (auto entity = entityMap.entity(entityId))
            regions.push_back(entityBounds(*entity).padded(presenceEntityMonitoringBorder_));
    }

    return regions;
}

std::expected<ByteArray, StarException> WorldClientState::write_delta() {
    auto state = netGroup_.write_net_state(netVersion_, netCompatibilityRules_);
    if (!state)
        return std::unexpected(std::move(state.error()));
    netVersion_ = state->second;
    return std::move(state->first);
}

std::expected<void, StarException> WorldClientState::read_delta(ByteArray const& delta) {
    if (delta.empty())
        return {};

    bool publish = false;
    auto finish = make_scope_exit([&] {
        std::apply([&](auto&... fields) { (fields.finish_read(publish), ...); }, fields_());
    });
    auto result = netGroup_.read_net_state(delta, 0.0f, netCompatibilityRules_);
    if (!result)
        return result;

    // A delta can change just one edge. Validate against the retained fields before
    // publishing anything; a negative origin is legitimate across the world seam.
    auto validAxis = [border = std::int64_t{windowMonitoringBorder_}](std::int64_t origin,
                                                                      std::int64_t size) {
        return std::in_range<int>(origin) && size >= 0 && std::in_range<int>(size) &&
               std::in_range<int>(origin + size) && std::in_range<int>(origin - border) &&
               std::in_range<int>(origin + size + border) && std::in_range<int>(size + 2 * border);
    };
    if (!validAxis(windowXMin_.candidate(), windowWidth_.candidate()) ||
        !validAxis(windowYMin_.candidate(), windowHeight_.candidate()) ||
        !std::in_range<EntityId>(playerId_.candidate()))
        return std::unexpected(
            StarException("Client state exceeds world coordinate or entity range"));
    publish = true;
    return {};
}

void WorldClientState::set_net_compatibility_rules(NetCompatibilityRules netCompatibilityRules) {
    netCompatibilityRules_ = netCompatibilityRules;
}

NetCompatibilityRules WorldClientState::net_compatibility_rules() const {
    return netCompatibilityRules_;
}

void WorldClientState::reset_for_world_change() {
    set_player(NULL_ENTITY_ID);
    set_client_presence_entities({});
    netVersion_ = 0;
}

}  // namespace Star
