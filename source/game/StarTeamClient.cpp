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
import star.task;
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
import star.image_metadata_database;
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
import star.team_manager;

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

TeamClient::~TeamClient() {
    rpcLifetime_.request_stop();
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
                                  auto entries = response.as<JsonArray>();
                                  if (!entries)
                                      return std::unexpected(std::move(entries.error()));
                                  for (auto& entry : *entries) {
                                      if (!entry.is_type(Json::Type::Array))
                                          continue;
                                      auto name = entry.get(0, Json());
                                      if (!name)
                                          return std::unexpected(std::move(name.error()));
                                      if (name->is_type(Json::Type::String)) {
                                          auto text = name->as<String>();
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
        return value->as<float>();
    };
    if (!hasPendingInvitation_ && !invitationPollRunning_) {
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
            auto invoked = invoke_remote_(
                "team.pollInvitation", std::move(request),
                [&self = *this](Json const& response) -> std::expected<void, StarException> {
                    if (response.is_null() || self.hasPendingInvitation_)
                        return {};
                    auto uuidText = response.get<String>("inviterUuid");
                    if (!uuidText)
                        return std::unexpected(std::move(uuidText.error()));
                    auto uuid = Uuid::from_hex((*uuidText).utf8());
                    if (!uuid)
                        return std::unexpected(std::move(uuid.error()));
                    auto name = response.get<String>("inviterName");
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    // Older servers can forward arbitrary inviter-supplied markup.
                    self.pendingInvitation_ = {*uuid, team_invitation_name(*name, *uuid)};
                    self.hasPendingInvitation_ = true;
                    return {};
                },
                RpcPoll::Invitation);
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

namespace {

std::expected<TeamClient::Member, StarException>
parse_team_member(Json const& entry, Root& root,
                  std::shared_ptr<ImageMetadataDatabase const>& metadata) {
    auto name = entry.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto uuidText = json_detail::string_field(entry, "uuid");
    if (!uuidText)
        return std::unexpected(std::move(uuidText.error()));
    auto uuid = Uuid::from_hex(uuidText->get().utf8());
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto entity = entry.get<std::int64_t>("entity");
    if (!entity)
        return std::unexpected(std::move(entity.error()));
    auto health = entry.get<float>("health");
    if (!health)
        return std::unexpected(std::move(health.error()));
    auto energy = entry.get<float>("energy");
    if (!energy)
        return std::unexpected(std::move(energy.error()));
    auto worldText = json_detail::string_field(entry, "world");
    if (!worldText)
        return std::unexpected(std::move(worldText.error()));
    auto world = parse_world_id(worldText->get());
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto x = entry.get<float>("x");
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = entry.get<float>("y");
    if (!y)
        return std::unexpected(std::move(y.error()));
    auto warpText = json_detail::string_field(entry, "warpMode");
    if (!warpText)
        return std::unexpected(std::move(warpText.error()));
    auto warp = enum_value<WARP_MODE_NAMES>(warpText->get());
    if (!warp)
        return std::unexpected(std::move(warp.error()));
    auto portraitJson = json_detail::require_field(entry, "portrait");
    if (!portraitJson)
        return std::unexpected(std::move(portraitJson.error()));
    auto portraitEntries = portraitJson->get().array_ref();
    if (!portraitEntries)
        return std::unexpected(std::move(portraitEntries.error()));
    if (!metadata) {
        auto loaded = root.content().get<ImageMetadataDatabase>();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        metadata = std::move(*loaded);
    }
    List<Drawable> portrait;
    portrait.reserve(portraitEntries->get().size());
    for (auto const& value : portraitEntries->get()) {
        auto drawable = Drawable::create(*metadata, value);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        portrait.push_back(std::move(*drawable));
    }
    return TeamClient::Member{std::move(*name), *uuid,   static_cast<EntityId>(*entity),
                              *health,          *energy, std::move(*world),
                              Vec2F(*x, *y),    *warp,   std::move(portrait)};
}

}  // namespace

std::expected<void, StarException> TeamClient::pull_full_update() {
    if (fullUpdateRunning_)
        return {};
    JsonObject request;
    request["playerUuid"] = clientContext_->player_uuid().hex();
    return invoke_remote_(
        "team.fetchTeamStatus", std::move(request),
        [this](Json const& response) { return apply_full_update_(response); }, RpcPoll::FullUpdate);
}

std::expected<void, StarException> TeamClient::apply_full_update_(Json const& response) {
    auto version = response.opt<std::int64_t>("version");
    if (!version)
        return std::unexpected(std::move(version.error()));
    auto teamField = response.find("teamUuid");
    if (!teamField)
        return std::unexpected(std::move(teamField.error()));
    if (!*teamField || (**teamField).get().is_null()) {
        teamManagerVersion_ = version->value_or(0);
        clear_team_();
        return {};
    }

    auto teamText = (**teamField).get().string_ref();
    if (!teamText)
        return std::unexpected(std::move(teamText.error()));
    auto team = Uuid::from_hex(teamText->get().utf8());
    if (!team)
        return std::unexpected(std::move(team.error()));
    auto leaderText = json_detail::string_field(response, "leader");
    if (!leaderText)
        return std::unexpected(std::move(leaderText.error()));
    auto leader = Uuid::from_hex(leaderText->get().utf8());
    if (!leader)
        return std::unexpected(std::move(leader.error()));
    auto membersJson = json_detail::require_field(response, "members");
    if (!membersJson)
        return std::unexpected(std::move(membersJson.error()));
    auto entries = membersJson->get().array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));

    List<Member> nextMembers;
    nextMembers.reserve(entries->get().size());
    auto nextRevision = nextPortraitRevision_;
    std::shared_ptr<ImageMetadataDatabase const> metadata;
    for (auto const& entry : entries->get()) {
        auto member = parse_team_member(entry, root_, metadata);
        if (!member)
            return std::unexpected(std::move(member.error()));
        for (auto const& previous : members_) {
            if (previous.uuid == member->uuid && previous.portrait == member->portrait) {
                member->portraitRevision = previous.portraitRevision;
                break;
            }
        }
        if (!member->portraitRevision)
            member->portraitRevision = ++nextRevision;
        nextMembers.push_back(std::move(*member));
    }
    std::sort(nextMembers.begin(), nextMembers.end(),
              [](Member const& a, Member const& b) { return a.name < b.name; });

    if (teamUuid_ != *team)
        fullStatusRequired_ = true;
    teamManagerVersion_ = version->value_or(0);
    teamUuid_ = *team;
    teamLeader_ = *leader;
    members_ = std::move(nextMembers);
    nextPortraitRevision_ = nextRevision;
    return {};
}

std::expected<void, StarException> TeamClient::status_update() {
    if (statusUpdateRunning_)
        return {};
    if (!teamUuid_)
        return {};
    auto now = std::chrono::time_point_cast<std::chrono::duration<double>>(
        std::chrono::steady_clock::now());
    auto const appearanceRevision = mainPlayer_->team_appearance_revision();
    bool fullWrite = !lastFullStatusUpdate_ || fullStatusRequired_ ||
                     appearanceRevision != sentAppearanceRevision_ ||
                     now - *lastFullStatusUpdate_ >= std::chrono::duration<double>(10.0);
    JsonObject request;
    auto written = write_player_data_(request, mainPlayer_, fullWrite);
    if (!written)
        return std::unexpected(std::move(written.error()));
    auto invoked =
        invoke_remote_("team.updateStatus", std::move(request), {}, RpcPoll::StatusUpdate);
    if (!invoked)
        return std::unexpected(std::move(invoked.error()));
    if (fullWrite) {
        // Legacy RPC maps remote failures to null too; only local submission is
        // distinguishable. Do not advance this state on encoding/enqueue failure.
        lastFullStatusUpdate_ = std::chrono::time_point_cast<std::chrono::duration<double>>(
            std::chrono::steady_clock::now());
        fullStatusRequired_ = false;
        sentAppearanceRevision_ = appearanceRevision;
    }
    return {};
}

List<TeamClient::Member> const& TeamClient::members() const {
    return members_;
}

JsonArray TeamClient::member_status() const {
    JsonArray result;
    if (members_.empty())
        return result;
    auto const localWorld = clientContext_->player_world_id();
    auto const localUuid = clientContext_->player_uuid();
    result.reserve(members_.size());
    for (auto const& member : members_) {
        result.push_back(JsonObject{{"uuid", member.uuid.hex()},
                                    {"name", member.name},
                                    {"entity", member.entity},
                                    {"healthPercentage", member.healthPercentage},
                                    {"energyPercentage", member.energyPercentage},
                                    {"position", JsonArray{member.position[0], member.position[1]}},
                                    {"onWorld", member.world == localWorld},
                                    {"canTravel", member.warpMode != WarpMode::None},
                                    {"leader", member.uuid == teamLeader_},
                                    {"self", member.uuid == localUuid},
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

namespace {
// Only the wire result crosses threads. The callbacks borrow TeamClient and
// must stay on the update owner, even for replies completed during receive().
Task<Json> team_reply(Task<Json> request) {
    auto result = co_await std::move(request);
    if (!result) {
        // The team protocol treats a remote "fail" as a JSON null reply,
        // unlike local cancellation, which must never invoke a callback.
        auto error = std::get_if<StarException>(&result.error());
        if (error && error->is<JsonRpcException>())
            co_return Json{};
    }
    co_return std::move(result);
}
}  // namespace

std::expected<void, StarException> TeamClient::invoke_remote_(String const& method, Json args,
                                                              RpcResponseFunction responseFunction,
                                                              RpcPoll poll) {
    TaskFuture reply(
        team_reply(clientContext_->rpc_interface()->invoke_remote_task(method, std::move(args),
                                                                       rpcLifetime_.get_token())));
    if (auto submitted = reply.poll(); !submitted)
        return std::unexpected(std::move(submitted.error()));
    if (dispatchForward_)
        pendingResponses_.emplace_front(std::move(reply), std::move(responseFunction), poll);
    else
        pendingResponses_.emplace_back(std::move(reply), std::move(responseFunction), poll);
    set_rpc_poll_running_(poll, true);
    return {};
}

std::expected<void, StarException> TeamClient::handle_rpc_responses_() {
    if (pendingResponses_.empty())
        return {};

    auto dispatch = [&](auto current, auto end) -> std::expected<void, StarException> {
        auto kept = current;
        auto retain = [&] {
            if (kept != current)
                *kept = std::move(*current);
            ++kept;
            ++current;
        };
        // Compact only after a terminal reply. On error, keep both the pending
        // entries already seen and the entries we did not dispatch.
        auto compact = make_scope_exit([&] {
            if (kept == current)
                return;
            while (current != end)
                retain();
            if constexpr (std::same_as<decltype(kept), decltype(pendingResponses_)::iterator>)
                pendingResponses_.erase(kept, end);
            else
                pendingResponses_.erase(end.base(), kept.base());
        });

        while (current != end) {
            auto& handler = *current;
            if (!handler.reply.done()) {
                retain();
                continue;
            }

            // Retire before invoking the callback, including on parse errors.
            ++current;
            set_rpc_poll_running_(handler.poll, false);
            if (!handler.callback)
                continue;
            if (auto reply = handler.reply.get()) {
                auto handled = handler.callback(reply->get());
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
            }
        }
        return {};
    };

    auto result = dispatchForward_ ? dispatch(pendingResponses_.begin(), pendingResponses_.end())
                                   : dispatch(pendingResponses_.rbegin(), pendingResponses_.rend());
    // The old queue appended survivors in dispatch order and popped from the
    // back on its next pass, so survivors are visited in the opposite direction.
    if (result)
        dispatchForward_ = !dispatchForward_;
    return result;
}

void TeamClient::set_rpc_poll_running_(RpcPoll poll, bool running) {
    switch (poll) {
        case RpcPoll::None:
            break;
        case RpcPoll::Invitation:
            invitationPollRunning_ = running;
            break;
        case RpcPoll::FullUpdate:
            fullUpdateRunning_ = running;
            break;
        case RpcPoll::StatusUpdate:
            statusUpdateRunning_ = running;
            break;
    }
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
    auto warp = enum_name<WARP_MODE_NAMES>(mode);
    if (!warp)
        return std::unexpected(std::move(warp.error()));
    request["warpMode"] = *warp;

    if (fullWrite) {
        if (auto const& name = player->team_name())
            request["name"] = *name;
        else {
            auto actual = player->name();
            if (!actual)
                return std::unexpected(std::move(actual.error()));
            request["name"] = std::move(*actual);
        }
        if (auto const& custom = player->team_portrait(); !custom.is_null()) {
            request["portrait"] = custom;
            return {};
        }
        auto portrait = player->portrait(PortraitMode::Head);
        if (!portrait)
            return std::unexpected(std::move(portrait.error()));
        JsonArray images;
        images.reserve(portrait->size());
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
    if (!teamUuid_)
        return;
    teamLeader_ = Uuid(root_.random());
    teamUuid_ = {};
    members_.clear();
    force_update();
}

}  // namespace Star
