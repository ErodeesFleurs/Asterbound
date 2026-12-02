import star.format;
import star.json;
import star.xx_hash;
import star.json_extra;
import star.data_stream;
import star.string;
import star.vector;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.game_types;
import star.version;
import star.ordered_map;
import star.lru_cache;
import star.bi_map;
import star.random;
import star.perlin;
import star.weighted_pool;
import star.id_map;
import star.set;
import star.casting;
import star.rpc_promise;
import star.a_star;
import star.ordered_set;
import star.audio;
import star.map;
import star.periodic_function;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.image;
import star.net_compatibility;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.json_rpc;

import star.lua_root;
import star.uuid;
import star.drawable;
import star.celestial_coordinate;
import star.warping;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.celestial_types;
import star.sky_parameters;
import star.world_template;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.tile_modification;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.player_log;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.liquid_types;
import star.tile_sector_array;
import star.collision_generator;
import star.world_tiles;
import star.chat_types;
import star.wiring;
import star.versioning_database;
import star.world_storage;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.world_client;

import star.client_context;
import star.team_client;

import star.algorithm;
namespace Star {

// update this in the rare case that backwards compat code has to be set up in TeamManager
extern VersionNumber const TEAM_CLIENT_VERSION = 1;

TeamClient::TeamClient(Root& root, std::shared_ptr<Player> mainPlayer,
                       std::shared_ptr<ClientContext> clientContext)
    : root_(root),
      teamLeader_(root.random()),
      pendingInvitation_(Uuid(root.random()), String()) {
    mainPlayer_ = std::move(mainPlayer);
    clientContext_ = std::move(clientContext);

    hasPendingInvitation_ = false;
    pollInvitationsTimer_ = {};

    fullUpdateRunning_ = false;
    fullUpdateTimer_ = {};

    statusUpdateRunning_ = false;
    statusUpdateTimer_ = {};
}

bool TeamClient::is_team_leader() {
    if (!teamUuid_)
        return false;
    return teamLeader_ == clientContext_->player_uuid();
}

bool TeamClient::is_team_leader(Uuid const& playerUuid) {
    if (!teamUuid_)
        return false;
    return teamLeader_ == playerUuid;
}

bool TeamClient::is_member_of_team() {
    return static_cast<bool>(teamUuid_);
}

std::expected<void, StarException> TeamClient::invite_player(String const& playerName) {
    if (playerName.empty())
        return {};
    JsonObject request;
    request["inviteeName"] = playerName;
    request["inviterUuid"] = clientContext_->player_uuid().hex();
    auto name = mainPlayer_->name();
    if (!name)
        return std::unexpected(std::move(name.error()));
    request["inviterName"] = *name;
    return invoke_remote_("team.invite", std::move(request),
                          [playerName,
                           &self = *this](Json response) -> std::expected<void, StarException> {
                              if (!response)
                                  self.pendingInviteResults_.push_back(
                                      std::make_pair(playerName, true));
                              else if (response == "inviteeNotFound")
                                  self.pendingInviteResults_.push_back(
                                      std::make_pair(playerName, false));
                              else if (response.is_type(Json::Type::Array)) {
                                  self.pendingInviteResults_.push_back(StringList());
                                  StringList& invited =
                                      std::get<StringList>(self.pendingInviteResults_.back());
                                  auto entries = response.to_array();
                                  if (!entries)
                                      return std::unexpected(std::move(entries.error()));
                                  for (auto& entry : *entries) {
                                      if (!entry.is_type(Json::Type::Array))
                                          continue;
                                      auto name = entry.get(0, Json());
                                      if (!name)
                                          return std::unexpected(std::move(name.error()));
                                      if (name->is_type(Json::Type::String)) {
                                          auto text = name->to_string();
                                          if (!text)
                                              return std::unexpected(std::move(text.error()));
                                          invited.push_back(std::move(*text));
                                      }
                                  }
                              }
                              return {};
                          });
}

std::expected<void, StarException> TeamClient::accept_invitation(Uuid const& inviterUuid) {
    JsonObject request;
    request["inviterUuid"] = inviterUuid.hex();
    request["inviteeUuid"] = clientContext_->player_uuid().hex();
    return invoke_remote_("team.acceptInvitation", std::move(request),
                          [&self = *this](Json) -> std::expected<void, StarException> {
                              self.force_update();
                              return {};
                          });
}

std::optional<Uuid> TeamClient::current_team() const {
    return teamUuid_;
}

std::expected<void, StarException> TeamClient::make_leader(Uuid const& playerUuid) {
    if (!teamUuid_)
        return {};
    if (!is_team_leader())
        return {};
    JsonObject request;
    request["teamUuid"] = teamUuid_->hex();
    request["playerUuid"] = playerUuid.hex();
    return invoke_remote_("team.makeLeader", std::move(request),
                          [&self = *this](Json) -> std::expected<void, StarException> {
                              self.force_update();
                              return {};
                          });
}

std::expected<void, StarException> TeamClient::remove_from_team(Uuid const& playerUuid) {
    if (!teamUuid_)
        return {};
    if (!is_team_leader() && playerUuid != clientContext_->player_uuid())
        return {};
    JsonObject request;
    request["teamUuid"] = teamUuid_->hex();
    request["playerUuid"] = playerUuid.hex();
    return invoke_remote_("team.removeFromTeam", std::move(request),
                          [&self = *this](Json) -> std::expected<void, StarException> {
                              self.force_update();
                              return {};
                          });
}

bool TeamClient::has_invitation_pending() {
    return hasPendingInvitation_;
}

std::pair<Uuid, String> TeamClient::pull_invitation() {
    hasPendingInvitation_ = false;
    return pendingInvitation_;
}

List<std::variant<std::pair<String, bool>, StringList>> TeamClient::pull_invite_results() {
    return std::exchange(pendingInviteResults_, {});
}

std::expected<void, StarException> TeamClient::update() {
    auto responses = handle_rpc_responses_();
    if (!responses)
        return std::unexpected(std::move(responses.error()));
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    std::optional<Json> interfaceConfig;
    auto readInterval = [&](String const& key) -> std::expected<float, StarException> {
        if (!interfaceConfig) {
            auto loaded = (*assets)->json("/interface.config");
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            interfaceConfig = std::move(*loaded);
        }
        auto value = interfaceConfig->get(key);
        if (!value) {
            auto path = Star::format("/interface.config:{}", key);
            auto error =
                (*assets)
                    ->with_asset_context(AssetException(Star::format("Could not read JSON value {}",
                                                                     path),
                                                        value.error()),
                                         "/interface.config", "");
            auto summary = *error.diagnostic_summary();
            summary.kind = ExceptionSummaryKind::Resource;
            summary.asset = std::move(path);
            return std::unexpected(std::move(error).with_summary(std::move(summary)));
        }
        return value->to_float();
    };
    if (!hasPendingInvitation_) {
        auto interval = readInterval("invitationPollInterval");
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        if (std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now()) -
                pollInvitationsTimer_ >
            std::chrono::duration<double>(*interval)) {
            pollInvitationsTimer_ = std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now());
            JsonObject request;
            request["playerUuid"] = clientContext_->player_uuid().hex();
            auto invoked =
                invoke_remote_("team.pollInvitation", std::move(request),
                               [&self =
                                    *this](Json response) -> std::expected<void, StarException> {
                                   if (response.is_null() || self.hasPendingInvitation_)
                                       return {};
                                   auto uuidText = response.get_string("inviterUuid");
                                   if (!uuidText)
                                       return std::unexpected(std::move(uuidText.error()));
                                   auto uuid = Uuid::from_hex((*uuidText).utf8());
                                   if (!uuid)
                                       return std::unexpected(std::move(uuid.error()));
                                   auto name = response.get_string("inviterName");
                                   if (!name)
                                       return std::unexpected(std::move(name.error()));
                                   self.pendingInvitation_ = {*uuid, std::move(*name)};
                                   self.hasPendingInvitation_ = true;
                                   return {};
                               });
            if (!invoked)
                return std::unexpected(std::move(invoked.error()));
        }
    }
    if (!fullUpdateRunning_) {
        auto interval = readInterval("fullUpdateInterval");
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        if (std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now()) -
                fullUpdateTimer_ >
            std::chrono::duration<double>(*interval)) {
            fullUpdateTimer_ = std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now());
            auto update = pull_full_update();
            if (!update)
                return std::unexpected(std::move(update.error()));
        }
    }
    if (!statusUpdateRunning_) {
        auto interval = readInterval("statusUpdateInterval");
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        if (std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now()) -
                statusUpdateTimer_ >
            std::chrono::duration<double>(*interval)) {
            statusUpdateTimer_ = std::chrono::time_point_cast<std::chrono::duration<double>>(
                std::chrono::steady_clock::now());
            auto update = status_update();
            if (!update)
                return std::unexpected(std::move(update.error()));
        }
    }
    return {};
}

std::expected<void, StarException> TeamClient::pull_full_update() {
    if (fullUpdateRunning_)
        return {};
    fullUpdateRunning_ = true;
    JsonObject request;
    request["playerUuid"] = clientContext_->player_uuid().hex();
    return invoke_remote_("team.fetchTeamStatus", std::move(request),
                          [&self = *this](Json response) -> std::expected<void, StarException> {
                              self.fullUpdateRunning_ = false;
                              auto version = response.opt_int("version");
                              if (!version)
                                  return std::unexpected(std::move(version.error()));
                              self.teamManagerVersion_ = version->value_or(0);
                              auto teamText = response.opt_string("teamUuid");
                              if (!teamText)
                                  return std::unexpected(std::move(teamText.error()));
                              auto previousTeam = self.teamUuid_;
                              self.teamUuid_.reset();
                              if (*teamText) {
                                  auto team = Uuid::from_hex((**teamText).utf8());
                                  if (!team)
                                      return std::unexpected(std::move(team.error()));
                                  self.teamUuid_ = *team;
                              }
                              if (self.teamUuid_ != previousTeam)
                                  self.fullStatusRequired_ = true;
                              if (self.teamUuid_) {
                                  auto leaderText = response.get_string("leader");
                                  if (!leaderText)
                                      return std::unexpected(std::move(leaderText.error()));
                                  auto leader = Uuid::from_hex((*leaderText).utf8());
                                  if (!leader)
                                      return std::unexpected(std::move(leader.error()));
                                  self.teamLeader_ = *leader;
                                  auto previousMembers = std::exchange(self.members_, {});
                                  auto entries = response.get_array("members");
                                  if (!entries)
                                      return std::unexpected(std::move(entries.error()));
                                  for (auto const& m : *entries) {
                                      auto name = m.get_string("name");
                                      if (!name)
                                          return std::unexpected(std::move(name.error()));
                                      auto uuidText = m.get_string("uuid");
                                      if (!uuidText)
                                          return std::unexpected(std::move(uuidText.error()));
                                      auto uuid = Uuid::from_hex((*uuidText).utf8());
                                      if (!uuid)
                                          return std::unexpected(std::move(uuid.error()));
                                      auto entity = m.get_int("entity");
                                      if (!entity)
                                          return std::unexpected(std::move(entity.error()));
                                      auto health = m.get_float("health");
                                      if (!health)
                                          return std::unexpected(std::move(health.error()));
                                      auto energy = m.get_float("energy");
                                      if (!energy)
                                          return std::unexpected(std::move(energy.error()));
                                      auto worldText = m.get_string("world");
                                      if (!worldText)
                                          return std::unexpected(std::move(worldText.error()));
                                      auto world = parse_world_id(*worldText);
                                      if (!world)
                                          return std::unexpected(std::move(world.error()));
                                      auto x = m.get_float("x");
                                      if (!x)
                                          return std::unexpected(std::move(x.error()));
                                      auto y = m.get_float("y");
                                      if (!y)
                                          return std::unexpected(std::move(y.error()));
                                      auto warpText = m.get_string("warpMode");
                                      if (!warpText)
                                          return std::unexpected(std::move(warpText.error()));
                                      if (!WARP_MODE_NAMES)
                                          return std::unexpected(WARP_MODE_NAMES.error());
                                      auto warp = WARP_MODE_NAMES->get_left(*warpText);
                                      if (!warp)
                                          return std::unexpected(std::move(warp.error()));
                                      auto portraitJson = m.get("portrait");
                                      if (!portraitJson)
                                          return std::unexpected(std::move(portraitJson.error()));
                                      auto portraitEntries = portraitJson->to_array();
                                      if (!portraitEntries)
                                          return std::unexpected(
                                              std::move(portraitEntries.error()));
                                      auto metadata = self.root_.image_metadata_database();
                                      if (!metadata)
                                          return std::unexpected(std::move(metadata.error()));
                                      List<Drawable> portrait;
                                      for (auto const& value : *portraitEntries) {
                                          auto drawable = Drawable::create(**metadata, value);
                                          if (!drawable)
                                              return std::unexpected(std::move(drawable.error()));
                                          portrait.push_back(std::move(*drawable));
                                      }
                                      std::uint64_t portraitRevision = 0;
                                      for (auto const& previous : previousMembers) {
                                          if (previous.uuid == *uuid &&
                                              previous.portrait == portrait) {
                                              portraitRevision = previous.portraitRevision;
                                              break;
                                          }
                                      }
                                      if (!portraitRevision)
                                          portraitRevision = ++self.nextPortraitRevision_;
                                      self.members_.push_back(
                                          Member{std::move(*name), *uuid,
                                                 static_cast<EntityId>(*entity), *health, *energy,
                                                 std::move(*world), Vec2F(*x, *y), warp->get(),
                                                 std::move(portrait), portraitRevision});
                                  }
                                  std::sort(self.members_.begin(), self.members_.end(),
                                            [](Member const& a, Member const& b) {
                                                return a.name < b.name;
                                            });
                              } else {
                                  self.clear_team_();
                              }
                              return {};
                          });
}

std::expected<void, StarException> TeamClient::status_update() {
    if (statusUpdateRunning_)
        return {};
    if (!teamUuid_)
        return {};
    auto now = std::chrono::time_point_cast<std::chrono::duration<double>>(
        std::chrono::steady_clock::now());
    bool fullWrite = !lastFullStatusUpdate_ || fullStatusRequired_ ||
                     now - *lastFullStatusUpdate_ >= std::chrono::duration<double>(10.0);
    JsonObject request;
    auto written = write_player_data_(request, mainPlayer_, fullWrite);
    if (!written)
        return std::unexpected(std::move(written.error()));
    auto invoked =
        invoke_remote_("team.updateStatus", std::move(request),
                       [&self = *this](Json const&) -> std::expected<void, StarException> {
                           self.statusUpdateRunning_ = false;
                           return {};
                       });
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));
    statusUpdateRunning_ = true;
    if (fullWrite) {
        // Legacy RPC maps remote failures to null too; only local submission is
        // distinguishable. Do not advance this state on encoding/enqueue failure.
        lastFullStatusUpdate_ = std::chrono::time_point_cast<std::chrono::duration<double>>(
            std::chrono::steady_clock::now());
        fullStatusRequired_ = false;
    }
    return {};
}

List<TeamClient::Member> const& TeamClient::members() const {
    return members_;
}

JsonArray TeamClient::member_status() const {
    JsonArray result;
    result.reserve(members_.size());
    for (auto const& member : members_) {
        result.push_back(JsonObject{{"uuid", member.uuid.hex()},
                                    {"name", member.name},
                                    {"entity", member.entity},
                                    {"healthPercentage", member.healthPercentage},
                                    {"energyPercentage", member.energyPercentage},
                                    {"position", JsonArray{member.position[0], member.position[1]}},
                                    {"onWorld", member.world == clientContext_->player_world_id()},
                                    {"canTravel", member.warpMode != WarpMode::None},
                                    {"leader", member.uuid == teamLeader_},
                                    {"self", member.uuid == clientContext_->player_uuid()},
                                    {"portraitRevision", member.portraitRevision}});
    }
    return result;
}

std::expected<std::optional<Json>, StarException>
TeamClient::member_portrait(Uuid const& uuid, std::optional<std::uint64_t> knownRevision) const {
    for (auto const& member : members_) {
        if (member.uuid != uuid)
            continue;
        if (knownRevision && *knownRevision == member.portraitRevision)
            return {};
        JsonArray portrait;
        portrait.reserve(member.portrait.size());
        for (auto const& drawable : member.portrait) {
            auto json = drawable.to_json();
            if (!json)
                return std::unexpected(std::move(json.error()));
            portrait.push_back(std::move(*json));
        }
        return JsonObject{{"revision", member.portraitRevision}, {"portrait", std::move(portrait)}};
    }
    return {};
}

void TeamClient::force_update() {
    statusUpdateTimer_ = {};
    fullUpdateTimer_ = {};
    pollInvitationsTimer_ = {};
    fullStatusRequired_ = true;
}

void TeamClient::set_main_player(std::shared_ptr<Player> player) {
    mainPlayer_ = std::move(player);
    force_update();
}

std::expected<void, StarException> TeamClient::invoke_remote_(
    String const& method, Json args,
    std::function<std::expected<void, StarException>(Json const&)> responseFunction) {
    auto promise = clientContext_->rpc_interface()->invoke_remote(method, std::move(args));
    if (!promise)
        return std::unexpected(std::move(promise.error()));
    pendingResponses_.push_back({std::move(*promise), std::move(responseFunction)});
    return {};
}

std::expected<void, StarException> TeamClient::handle_rpc_responses_() {
    List<RpcResponseHandler> stillPendingResponses;
    while (pendingResponses_.size() > 0) {
        auto taken = pendingResponses_.take_back();
        if (!taken)
            return std::unexpected(std::move(taken.error()));
        auto handler = std::move(*taken);
        auto finished = handler.first.finished();
        if (!finished)
            return std::unexpected(std::move(finished.error()));
        if (*finished) {
            auto res = handler.first.result();
            if (!res)
                return std::unexpected(std::move(res.error()));
            if (*res && handler.second) {
                auto handled = handler.second(**res);
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
            }
        } else {
            stillPendingResponses.push_back(std::move(handler));
        }
    }
    pendingResponses_ = std::move(stillPendingResponses);
    return {};
}

std::expected<void, StarException> TeamClient::write_player_data_(JsonObject& request,
                                                                  std::shared_ptr<Player> player,
                                                                  bool fullWrite) const {
    request["version"] = TEAM_CLIENT_VERSION;
    request["playerUuid"] = clientContext_->player_uuid().hex();
    request["entity"] = player->entity_id();
    auto maximumHealth = player->max_health();
    if (!maximumHealth)
        return std::unexpected(std::move(maximumHealth.error()));
    request["health"] = player->health() / *maximumHealth;
    auto maximumEnergy = player->max_energy();
    if (!maximumEnergy)
        return std::unexpected(std::move(maximumEnergy.error()));
    auto energy = player->energy();
    if (!energy)
        return std::unexpected(std::move(energy.error()));
    request["energy"] = *energy / *maximumEnergy;
    request["x"] = player->position()[0];
    request["y"] = player->position()[1];
    auto world = Star::print_world_id(clientContext_->player_world_id());
    if (!world)
        return std::unexpected(std::move(world.error()));
    request["world"] = *world;

    WarpMode mode = WarpMode::None;
    if (player->log().intro_complete()) {
        if (std::holds_alternative<CelestialWorldId>(clientContext_->player_world_id()))
            mode = WarpMode::BeamOnly;
        else
            mode = player->is_deployed() ? WarpMode::DeployOnly : WarpMode::BeamOnly;
    }
    if (!WARP_MODE_NAMES)
        return std::unexpected(WARP_MODE_NAMES.error());
    auto warp = WARP_MODE_NAMES->get_right(mode);
    if (!warp)
        return std::unexpected(std::move(warp.error()));
    request["warpMode"] = warp->get();

    if (fullWrite) {
        auto name = player->name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        request["name"] = *name;
        auto portrait = player->portrait(PortraitMode::Head);
        if (!portrait)
            return std::unexpected(std::move(portrait.error()));
        JsonArray images;
        for (auto const& drawable : *portrait) {
            auto json = drawable.to_json();
            if (!json)
                return std::unexpected(std::move(json.error()));
            images.push_back(std::move(*json));
        }
        request["portrait"] = std::move(images);
    }
    return {};
}

void TeamClient::clear_team_() {
    teamLeader_ = Uuid(root_.random());
    teamUuid_ = {};
    members_.clear();
    force_update();
}

}  // namespace Star
