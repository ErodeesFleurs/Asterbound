import star.format;
import star.json;
import star.rect;
import star.vector;
import star.game_types;
import star.data_stream_extra;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;

import star.asset_source;
import star.assets;

import star.configuration;
import star.root;

import star.world_client_state;

import star.net_compatibility;
import star.byte_array;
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
    auto windowBorder = clientConfig.get_int("windowMonitoringBorder");
    if (!windowBorder)
        return std::unexpected(std::move(windowBorder.error()));
    auto presenceBorder = clientConfig.get_int("presenceEntityMonitoringBorder");
    if (!presenceBorder)
        return std::unexpected(std::move(presenceBorder.error()));
    auto state = std::shared_ptr<WorldClientState>(new WorldClientState());
    state->windowMonitoringBorder_ = *windowBorder;
    state->presenceEntityMonitoringBorder_ = *presenceBorder;
    auto registered = state->netGroup_.add_net_element(state->windowXMin_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    registered = state->netGroup_.add_net_element(state->windowYMin_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    registered = state->netGroup_.add_net_element(state->windowWidth_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    registered = state->netGroup_.add_net_element(state->windowHeight_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    registered = state->netGroup_.add_net_element(state->playerId_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    registered = state->netGroup_.add_net_element(state->clientPresenceEntities_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return state;
}

WorldClientState::WorldClientState() {
    playerId_.set(NULL_ENTITY_ID);

    netVersion_ = 0;
}

RectI WorldClientState::window() const {
    return RectI::with_size(Vec2I(windowXMin_.get(), windowYMin_.get()),
                            Vec2I(windowWidth_.get(), windowHeight_.get()));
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
    return playerId_.get();
}

void WorldClientState::set_player(EntityId playerId) {
    return playerId_.set(playerId);
}

List<EntityId> const& WorldClientState::client_presence_entities() const {
    return clientPresenceEntities_.get();
}

void WorldClientState::set_client_presence_entities(List<EntityId> entities) {
    clientPresenceEntities_.set(std::move(entities));
}

List<RectI> WorldClientState::monitoring_regions(
    std::function<std::optional<RectI>(EntityId)> entityBounds) const {
    List<RectI> regions;

    auto windowRegion = window().padded(windowMonitoringBorder_);

    if (window() != RectI())
        regions.push_back(windowRegion);

    if (auto playerBounds = entityBounds(playerId_.get())) {
        // add an extra region the size of the window centered on the player's position to prevent nearby sectors
        // being unloaded due to camera panning or centering on other entities
        regions.push_back(RectI::with_center(playerBounds->center(), windowRegion.size()));
    }

    for (auto entityId : clientPresenceEntities_.get()) {
        if (auto bounds = entityBounds(entityId))
            regions.push_back(bounds->padded(presenceEntityMonitoringBorder_));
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
    return netGroup_.read_net_state(delta, 0.0f, netCompatibilityRules_);
}

void WorldClientState::set_net_compatibility_rules(NetCompatibilityRules netCompatibilityRules) {
    netCompatibilityRules_ = netCompatibilityRules;
}

NetCompatibilityRules WorldClientState::net_compatibility_rules() const {
    return netCompatibilityRules_;
}

void WorldClientState::reset() {
    netVersion_ = 0;
}

}  // namespace Star
