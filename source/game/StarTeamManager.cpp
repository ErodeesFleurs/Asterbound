import star.format;
import star.json;
import star.json_extra;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.json_rpc;
import star.strong_typedef;
import star.game_types;
import std;
import star.map;
import star.version;
import star.random;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import star.text;
import star.logging;

import star.drawable;
import star.uuid;
import star.celestial_coordinate;
import star.warping;
import star.damage_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

import star.team_manager;

import star.algorithm;
namespace Star {

// update this in the rare case that backwards compat code has to be set up in TeamClient
extern VersionNumber const TEAM_MANAGER_VERSION = 0;

namespace {

template <typename Allows, typename Warn>
std::expected<bool, StarException>
authorize_team_caller(Json const& arguments, std::optional<Uuid> const& trustedCaller,
                      bool secureTeams, Allows&& allows, Warn&& warn) {
    auto authorize = [&](Uuid const& caller,
                         auto const& hex) -> std::expected<bool, StarException> {
        if (!secureTeams || allows(caller))
            return true;
        if (auto logged = warn(caller, hex); !logged)
            return std::unexpected(std::move(logged.error()));
        return false;
    };

    if (trustedCaller)
        return authorize(*trustedCaller, [&] { return trustedCaller->hex(); });

    // The raw handlers historically accept the optional claim, and validate it even
    // with security disabled. Network handlers never read it from the request.
    auto field = arguments.find("_callerUuid");
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return true;
    auto hex = (*field)->get().string_ref();
    if (!hex)
        return std::unexpected(std::move(hex.error()));
    auto caller = Uuid::from_hex(hex->get().utf8());
    if (!caller)
        return std::unexpected(std::move(caller.error()));
    return authorize(*caller, [&]() -> String const& { return hex->get(); });
}

}  // namespace

String team_invitation_name(String const& name, Uuid const& inviter) {
    // The dialog opens without user input. Match both of the painter's command
    // prefixes, not just the caret syntax used for player-name matching.
    constexpr std::size_t MAX_NAME_BYTES = 256;
    std::string_view remaining = name.utf8();
    std::string plain;
    while (auto command = text::find_next_command(remaining, 0, true)) {
        if (command->begin > MAX_NAME_BYTES - plain.size())
            return inviter.hex();
        plain.append(remaining.substr(0, command->begin));
        remaining.remove_prefix(command->end);
    }
    if (remaining.size() > MAX_NAME_BYTES - plain.size())
        return inviter.hex();
    plain.append(remaining);
    std::erase_if(plain, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
    // Removing nested markup can join fragments into a new command.
    if (plain.find_first_not_of(' ') == std::string::npos ||
        text::find_next_command(plain, 0, true))
        return inviter.hex();
    return String(std::move(plain));
}

std::expected<std::shared_ptr<TeamManager>, StarException> TeamManager::create(Root& root) {
    auto config = root.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto size = (*config)->get("maxTeamSize").and_then(&Json::as<std::uint64_t>);
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto timeout =
        (*config)->get_path("teamInvitationTimeout", Json(600.0)).and_then(&Json::as<double>);
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    auto secureJson = (*config)->get_path("security.secureTeams");
    if (!secureJson)
        return std::unexpected(std::move(secureJson.error()));
    auto secure = secureJson->opt<bool>();
    if (!secure)
        return std::unexpected(std::move(secure.error()));
    return std::shared_ptr<TeamManager>(
        new TeamManager(root, *size, *timeout, secure->value_or(true)));
}

JsonRpcHandlers TeamManager::rpc_handlers() {
    return rpc_handlers_(std::nullopt);
}

JsonRpcHandlers TeamManager::authenticated_rpc_handlers(Uuid const& callerUuid) {
    return rpc_handlers_(callerUuid);
}

void TeamManager::set_connected_players(StringMap<List<Uuid>> connectedPlayers) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    connectedPlayers_ = std::move(connectedPlayers);
}

void TeamManager::player_disconnected(Uuid const& playerUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    purge_invitations_for_(playerUuid);
    if (auto teamUuid = get_team(playerUuid))
        remove_from_team_(playerUuid, *teamUuid);
    else
        purge_invitations_from_(playerUuid);
}

TeamNumber TeamManager::get_pvp_team(Uuid const& playerUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    for (auto const& teamPair : teams_) {
        if (teamPair.second.members.contains(playerUuid))
            return teamPair.second.pvpTeamNumber;
    }
    return 0;
}

HashMap<Uuid, TeamManager::TeamMembership> TeamManager::get_team_memberships() const {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    HashMap<Uuid, TeamMembership> result;
    for (auto const& [teamUuid, team] : teams_) {
        for (auto const& [playerUuid, member] : team.members)
            result.try_emplace(playerUuid, TeamMembership{teamUuid, team.pvpTeamNumber});
    }
    return result;
}

std::optional<Uuid> TeamManager::get_team(Uuid const& playerUuid) const {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    for (auto const& teamPair : teams_) {
        if (teamPair.second.members.contains(playerUuid))
            return teamPair.first;
    }
    return {};
}

TeamManager::TeamManager(Root& root, unsigned maxTeamSize, double invitationTimeout,
                         bool secureTeams)
    : root_(root),
      maxTeamSize_(maxTeamSize),
      polledInvitationTimeout_(invitationTimeout),
      secureTeams_(secureTeams),
      pvpTeamCounter_(1) {}

void TeamManager::purge_invitations_for_(Uuid const& playerUuid) {
    invitations_.remove(playerUuid);
    polledInvitations_.remove(playerUuid);
}

void TeamManager::purge_invitations_from_(Uuid const& playerUuid) {
    Star::erase_if(invitations_, [playerUuid](auto const& invitation) {
        return invitation.second == playerUuid;
    });
    Star::erase_if(polledInvitations_, [playerUuid](auto const& polled) {
        return polled.second.inviterUuid == playerUuid;
    });
}

void TeamManager::expire_polled_invitations_() {
    auto oldest = polledInvitations_.begin();
    if (oldest == polledInvitations_.end())
        return;

    InvitationTime now = std::chrono::steady_clock::now();
    // All grants share a timeout and were appended in time order.
    while (oldest != polledInvitations_.end() &&
           (now - oldest->second.polledAt) >= polledInvitationTimeout_)
        oldest = polledInvitations_.erase(oldest);
}

std::optional<std::reference_wrapper<String const>>
TeamManager::connected_player_name_(Uuid const& playerUuid) const {
    for (auto const& [name, players] : connectedPlayers_) {
        if (players.contains(playerUuid))
            return std::cref(name);
    }
    return {};
}

Uuid TeamManager::create_team_(Uuid const& leaderUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    Uuid teamUuid(root_.random());
    auto [position, inserted] = teams_.try_emplace(teamUuid, leaderUuid);
    auto& team = position->second;

    int limiter = 256;
    while (true) {
        team.pvpTeamNumber = pvpTeamCounter_++;
        if (pvpTeamCounter_ == 0)
            pvpTeamCounter_ = 1;
        bool done = true;
        for (auto const& [k, t] : teams_) {
            if (t.pvpTeamNumber == team.pvpTeamNumber) {
                if (k != teamUuid)
                    done = false;
            }
        }
        if (done)
            break;
        if (limiter-- == 0) {
            team.pvpTeamNumber = 0;
            break;
        }
    }

    add_to_team_(leaderUuid, teamUuid);
    if (!inserted)
        team.leaderUuid = leaderUuid;

    return teamUuid;
}

bool TeamManager::add_to_team_(Uuid const& playerUuid, Uuid const& teamUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    auto destination = teams_.find(teamUuid);
    if (destination == teams_.end())
        return false;

    auto& team = destination->second;
    if (team.members.size() >= maxTeamSize_ || team.members.contains(playerUuid))
        return false;

    purge_invitations_for_(playerUuid);

    if (auto previous = get_team(playerUuid))
        remove_from_team_(playerUuid, *previous);

    team.members.try_emplace(playerUuid);

    return true;
}

bool TeamManager::remove_from_team_(Uuid const& playerUuid, Uuid const& teamUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    auto found = teams_.find(teamUuid);
    if (found == teams_.end())
        return false;

    auto& team = found->second;
    if (!team.members.remove(playerUuid))
        return false;

    purge_invitations_from_(playerUuid);

    if (team.members.size() <= 1)
        teams_.remove(teamUuid);
    else if (team.leaderUuid == playerUuid) {
        auto leader = team.members.begin();
        std::advance(leader, root_.random().uniform_uint(team.members.size() - 1));
        team.leaderUuid = leader->first;
    }

    return true;
}

JsonRpcHandlers TeamManager::rpc_handlers_(std::optional<Uuid> const& trustedCaller) {
    using Handler = std::expected<Json, StarException> (TeamManager::*)(Json const&,
                                                                        std::optional<Uuid> const&);
    auto bind = [this, &trustedCaller]<Handler method>() -> JsonRpcRemoteFunction {
        if (!trustedCaller)
            return [this](Json const& request) { return (this->*method)(request, std::nullopt); };
        return [this, trustedCaller](Json const& request) -> std::expected<Json, StarException> {
            // Preserve the previous wrapper's validation error for a non-object request.
            if (request.type() != Json::Type::Object)
                return std::unexpected(request.object_ref().error());
            return (this->*method)(request, trustedCaller);
        };
    };

    return {{"team.fetchTeamStatus", bind.template operator()<&TeamManager::fetch_team_status_>()},
            {"team.updateStatus", bind.template operator()<&TeamManager::update_status_>()},
            {"team.invite", bind.template operator()<&TeamManager::invite_>()},
            {"team.pollInvitation", bind.template operator()<&TeamManager::poll_invitation_>()},
            {"team.acceptInvitation", bind.template operator()<&TeamManager::accept_invitation_>()},
            {"team.makeLeader", bind.template operator()<&TeamManager::make_leader_>()},
            {"team.removeFromTeam", bind.template operator()<&TeamManager::remove_from_team_>()}};
}

std::expected<Json, StarException>
TeamManager::fetch_team_status_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get<String>("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == playerUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger().warn("TeamManager: Rejected fetchTeamStatus from {} for {}",
                                       hex(), playerUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return {};

    JsonObject result;
    result["version"] = TEAM_MANAGER_VERSION;
    if (auto teamUuid = get_team(playerUuid)) {
        auto const& team = teams_.find_ref(*teamUuid)->get();
        auto supportsCustomWorlds = team.members.find_ref(playerUuid)->get().version >= 1;

        result["teamUuid"] = teamUuid->hex();
        result["leader"] = team.leaderUuid.hex();
        JsonArray members;
        members.reserve(team.members.size());
        for (auto const& [uuid, mem] : team.members) {
            JsonObject member;
            member["name"] = mem.name;
            member["uuid"] = uuid.hex();
            member["leader"] = uuid == team.leaderUuid;
            member["entity"] = mem.entity;
            member["health"] = mem.healthPercentage;
            member["energy"] = mem.energyPercentage;
            member["x"] = mem.position[0];
            member["y"] = mem.position[1];
            if (!supportsCustomWorlds && (std::holds_alternative<CustomWorldId>(mem.world) ||
                                          std::holds_alternative<ClientCustomWorldId>(mem.world))) {
                // Older clients cannot parse custom world IDs.
                static Json const legacyCustomWorld{"InstanceWorld:testarena"};
                member["world"] = legacyCustomWorld;
            } else {
                auto world = Star::print_world_id(mem.world);
                if (!world)
                    return std::unexpected(std::move(world.error()));
                member["world"] = std::move(*world);
            }
            auto warp = enum_name<WARP_MODE_NAMES>(mem.warpMode);
            if (!warp)
                return std::unexpected(std::move(warp.error()));
            member["warpMode"] = *warp;
            if (mem.portrait.is_null()) {
                static Json const emptyPortrait{JsonArray{}};
                member["portrait"] = emptyPortrait;
            } else {
                member["portrait"] = mem.portrait;
            }
            members.emplace_back(std::move(member));
        }
        result["members"] = std::move(members);
    }
    return Json(std::move(result));
}

std::expected<Json, StarException>
TeamManager::update_status_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get<String>("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == playerUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger().warn("TeamManager: Rejected updateStatus from {} spoofing {}",
                                       hex(), playerUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return Json("unauthorized");

    if (auto teamUuid = get_team(playerUuid)) {
        std::optional<String> name;
        auto nameJson = arguments.find("name");
        if (!nameJson)
            return std::unexpected(std::move(nameJson.error()));
        if (*nameJson) {
            auto value = (*nameJson)->get().as<String>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            name.emplace(std::move(*value));
        }
        std::optional<int> entity;
        auto entityJson = arguments.find("entity");
        if (!entityJson)
            return std::unexpected(std::move(entityJson.error()));
        if (*entityJson) {
            auto value = (*entityJson)->get().as<std::int64_t>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            entity = static_cast<int>(*value);
        }
        auto health = arguments.get<float>("health");
        if (!health)
            return std::unexpected(std::move(health.error()));
        auto energy = arguments.get<float>("energy");
        if (!energy)
            return std::unexpected(std::move(energy.error()));
        auto x = arguments.get<float>("x");
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = arguments.get<float>("y");
        if (!y)
            return std::unexpected(std::move(y.error()));
        auto warpText = arguments.get<String>("warpMode");
        if (!warpText)
            return std::unexpected(std::move(warpText.error()));
        auto warp = enum_value<WARP_MODE_NAMES>(*warpText);
        if (!warp)
            return std::unexpected(std::move(warp.error()));
        std::optional<WorldId> world;
        auto worldJson = arguments.find("world");
        if (!worldJson)
            return std::unexpected(std::move(worldJson.error()));
        if (*worldJson) {
            auto worldText = (*worldJson)->get().string_ref();
            if (!worldText)
                return std::unexpected(std::move(worldText.error()));
            auto parsed = parse_world_id(worldText->get());
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            world.emplace(std::move(*parsed));
        }
        Json portrait;
        auto portraitJson = arguments.find("portrait");
        if (!portraitJson)
            return std::unexpected(std::move(portraitJson.error()));
        if (*portraitJson) {
            auto metadata = root_.content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto drawables = (*portraitJson)->get().array_ref();
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            auto const& values = drawables->get();
            if (!values.empty()) {
                JsonArray canonical;
                canonical.reserve(values.size());
                for (auto const& value : values) {
                    auto drawable = Drawable::create(**metadata, value);
                    if (!drawable)
                        return std::unexpected(std::move(drawable.error()));
                    auto encoded = drawable->to_json();
                    if (!encoded)
                        return encoded;
                    canonical.push_back(std::move(*encoded));
                }
                portrait = std::move(canonical);
            }
        }
        std::optional<int> version;
        auto versionJson = arguments.find("version");
        if (!versionJson)
            return std::unexpected(std::move(versionJson.error()));
        if (*versionJson) {
            auto value = (*versionJson)->get().as<std::int64_t>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            version = static_cast<int>(*value);
        }

        auto& entry = teams_.find_ref(*teamUuid)->get().members.find_ref(playerUuid)->get();
        if (name)
            entry.name = std::move(*name);
        if (entity)
            entry.entity = *entity;
        entry.healthPercentage = *health;
        entry.energyPercentage = *energy;
        entry.position[0] = *x;
        entry.position[1] = *y;
        entry.warpMode = *warp;
        if (world)
            entry.world = std::move(*world);
        if (*portraitJson)
            entry.portrait = std::move(portrait);
        if (version)
            entry.version = *version;
        return {};
    } else {
        return Json("notAMemberOfTeam");
    }
}

std::expected<Json, StarException> TeamManager::invite_(Json const& arguments,
                                                        std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto inviteeText = arguments.get<String>("inviteeName");
    if (!inviteeText)
        return std::unexpected(std::move(inviteeText.error()));
    auto inviteeName = text::strip_escape_codes(*inviteeText);

    if (inviteeName.empty())
        return Json("inviteeNotFound");

    auto inviterUuidText = arguments.get<String>("inviterUuid");
    if (!inviterUuidText)
        return std::unexpected(std::move(inviterUuidText.error()));
    auto inviterUuidResult = Uuid::from_hex((*inviterUuidText).utf8());
    if (!inviterUuidResult)
        return std::unexpected(std::move(inviterUuidResult.error()));
    auto inviterUuid = *inviterUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == inviterUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger().warn("TeamManager: Rejected invite from {} spoofing inviter {}",
                                       hex(), inviterUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return Json("unauthorized");

    JsonArray invited;
    for (auto&& entry : connectedPlayers_) {
        auto matches =
            text::strip_escape_codes(entry.first).starts_with(inviteeName, String::CaseInsensitive);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (!*matches)
            continue;

        for (auto const& inviteeUuid : entry.second) {
            invitations_.insert_or_assign(inviteeUuid, inviterUuid);
            polledInvitations_.remove(inviteeUuid);
            invited.emplace_back(JsonArray{entry.first, inviteeUuid.hex()});
        }
    }

    if (!invited.empty())
        return Json(std::move(invited));
    return Json("inviteeNotFound");
}

std::expected<Json, StarException>
TeamManager::poll_invitation_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get<String>("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == playerUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger().warn("TeamManager: Rejected pollInvitation from {} for {}", hex(),
                                       playerUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return {};

    expire_polled_invitations_();

    if (auto inviter = invitations_.try_extract_value(playerUuid)) {
        auto name = connected_player_name_(*inviter);
        if (!name)
            return {};
        // Inserting the pending invitation revoked any grant for this player.
        InvitationTime polledAt = std::chrono::steady_clock::now();
        polledInvitations_.try_emplace(playerUuid, *inviter, polledAt);
        JsonObject result;
        result["inviterUuid"] = inviter->hex();
        result["inviterName"] = team_invitation_name(name->get(), *inviter);
        return Json(std::move(result));
    }
    return {};
}

std::expected<Json, StarException>
TeamManager::accept_invitation_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto inviterUuidText = arguments.get<String>("inviterUuid");
    if (!inviterUuidText)
        return std::unexpected(std::move(inviterUuidText.error()));
    auto inviterUuidResult = Uuid::from_hex((*inviterUuidText).utf8());
    if (!inviterUuidResult)
        return std::unexpected(std::move(inviterUuidResult.error()));
    auto inviterUuid = *inviterUuidResult;
    auto inviteeUuidText = arguments.get<String>("inviteeUuid");
    if (!inviteeUuidText)
        return std::unexpected(std::move(inviteeUuidText.error()));
    auto inviteeUuidResult = Uuid::from_hex((*inviteeUuidText).utf8());
    if (!inviteeUuidResult)
        return std::unexpected(std::move(inviteeUuidResult.error()));
    auto inviteeUuid = *inviteeUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == inviteeUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger()
                .warn("TeamManager: Rejected acceptInvitation from {} spoofing invitee {}", hex(),
                      inviteeUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return Json("unauthorized");

    if (!connected_player_name_(inviterUuid) || !connected_player_name_(inviteeUuid))
        return Json("acceptInvitationFailed");

    expire_polled_invitations_();

    auto polledIt = polledInvitations_.find(inviteeUuid);
    if (polledIt == polledInvitations_.end() || polledIt->second.inviterUuid != inviterUuid) {
        if (auto logged = root_.logger().warn("TeamManager: Rejected acceptInvitation - no valid "
                                              "polled invitation from {} to {}",
                                              inviterUuid.hex(), inviteeUuid.hex());
            !logged)
            return std::unexpected(std::move(logged.error()));
        return Json("noInvitationPending");
    }

    polledInvitations_.erase(polledIt);

    purge_invitations_from_(inviteeUuid);

    auto existingTeam = get_team(inviterUuid);
    auto teamUuid = existingTeam ? *existingTeam : create_team_(inviterUuid);

    auto success = add_to_team_(inviteeUuid, teamUuid);
    return success ? Json() : "acceptInvitationFailed";
}

std::expected<Json, StarException>
TeamManager::remove_from_team_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get<String>("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;
    auto teamUuidText = arguments.get<String>("teamUuid");
    if (!teamUuidText)
        return std::unexpected(std::move(teamUuidText.error()));
    auto teamUuidResult = Uuid::from_hex((*teamUuidText).utf8());
    if (!teamUuidResult)
        return std::unexpected(std::move(teamUuidResult.error()));
    auto teamUuid = *teamUuidResult;

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) {
            if (caller == playerUuid)
                return true;
            auto team = teams_.find(teamUuid);
            return team != teams_.end() && caller == team->second.leaderUuid;
        },
        [&](Uuid const& caller, auto const&) {
            return root_.logger()
                .warn("TeamManager: Rejected removeFromTeam by non-leader {} targeting {}",
                      caller.hex(), playerUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return Json("unauthorized");

    auto success = remove_from_team_(playerUuid, teamUuid);
    return success ? Json() : "removeFromTeamFailed";
}

std::expected<Json, StarException>
TeamManager::make_leader_(Json const& arguments, std::optional<Uuid> const& trustedCaller) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get<String>("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;
    auto teamUuidText = arguments.get<String>("teamUuid");
    if (!teamUuidText)
        return std::unexpected(std::move(teamUuidText.error()));
    auto teamUuidResult = Uuid::from_hex((*teamUuidText).utf8());
    if (!teamUuidResult)
        return std::unexpected(std::move(teamUuidResult.error()));
    auto teamUuid = *teamUuidResult;

    if (!teams_.contains(teamUuid))
        return Json("noSuchTeam");

    auto& team = teams_.find_ref(teamUuid)->get();

    auto authorized = authorize_team_caller(
        arguments, trustedCaller, secureTeams_,
        [&](Uuid const& caller) { return caller == team.leaderUuid; },
        [&](Uuid const&, auto const& hex) {
            return root_.logger()
                .warn("TeamManager: Rejected makeLeader by non-leader {} in team {}", hex(),
                      teamUuid.hex());
        });
    if (!authorized)
        return std::unexpected(std::move(authorized.error()));
    if (!*authorized)
        return Json("unauthorized");

    if (!team.members.contains(playerUuid))
        return Json("notAMemberOfTeam");

    team.leaderUuid = playerUuid;

    return {};
}

}  // namespace Star
