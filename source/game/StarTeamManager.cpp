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

import star.team_manager;

import star.algorithm;
namespace Star {

// update this in the rare case that backwards compat code has to be set up in TeamClient
extern VersionNumber const TEAM_MANAGER_VERSION = 0;

TeamManager::TeamManager(Root& root, unsigned maxTeamSize, double invitationTimeout,
                         bool secureTeams)
    : root_(root),
      maxTeamSize_(maxTeamSize),
      polledInvitationTimeout_(invitationTimeout),
      secureTeams_(secureTeams),
      pvpTeamCounter_(1) {}

std::expected<std::shared_ptr<TeamManager>, StarException> TeamManager::create(Root& root) {
    auto config = root.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto sizeJson = (*config)->get("maxTeamSize");
    if (!sizeJson)
        return std::unexpected(std::move(sizeJson.error()));
    auto size = sizeJson->to_uint();
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto timeoutJson = (*config)->get_path("teamInvitationTimeout", Json(600.0));
    if (!timeoutJson)
        return std::unexpected(std::move(timeoutJson.error()));
    auto timeout = timeoutJson->to_double();
    if (!timeout)
        return std::unexpected(std::move(timeout.error()));
    auto secureJson = (*config)->get_path("security.secureTeams");
    if (!secureJson)
        return std::unexpected(std::move(secureJson.error()));
    auto secure = secureJson->opt_bool();
    if (!secure)
        return std::unexpected(std::move(secure.error()));
    return std::shared_ptr<TeamManager>(
        new TeamManager(root, *size, *timeout, secure->value_or(true)));
}

JsonRpcHandlers TeamManager::rpc_handlers() {
    return JsonRpcHandlers{{"team.fetchTeamStatus",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return fetch_team_status_(request);
                            }},
                           {"team.updateStatus",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return update_status_(request);
                            }},
                           {"team.invite",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return invite_(request);
                            }},
                           {"team.pollInvitation",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return poll_invitation_(request);
                            }},
                           {"team.acceptInvitation",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return accept_invitation_(request);
                            }},
                           {"team.makeLeader",
                            [this](Json const& request) -> std::expected<Json, StarException> {
                                return make_leader_(request);
                            }},
                           {"team.removeFromTeam",
                            [&self = *this](Json request) -> std::expected<Json, StarException> {
                                return self.remove_from_team_(request);
                            }}};
}

JsonRpcHandlers TeamManager::authenticated_rpc_handlers(Uuid const& callerUuid) {
    auto wrap = [&](String const& name,
                    JsonRpcRemoteFunction fn) -> std::pair<String, JsonRpcRemoteFunction> {
        return {name,
                [callerUuid,
                 fn = std::move(fn)](Json const& args) -> std::expected<Json, StarException> {
                    auto authenticated = args.set("_callerUuid", callerUuid.hex());
                    if (!authenticated)
                        return std::unexpected(std::move(authenticated.error()));
                    return fn(*authenticated);
                }};
    };

    return JsonRpcHandlers{wrap("team.fetchTeamStatus",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return fetch_team_status_(request);
                                }),
                           wrap("team.updateStatus",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return update_status_(request);
                                }),
                           wrap("team.invite",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return invite_(request);
                                }),
                           wrap("team.pollInvitation",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return poll_invitation_(request);
                                }),
                           wrap("team.acceptInvitation",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return accept_invitation_(request);
                                }),
                           wrap("team.makeLeader",
                                [this](Json const& request) -> std::expected<Json, StarException> {
                                    return make_leader_(request);
                                }),
                           wrap("team.removeFromTeam",
                                [&self = *this](
                                    Json const& request) -> std::expected<Json, StarException> {
                                    return self.remove_from_team_(request);
                                })};
}

void TeamManager::set_connected_players(StringMap<List<Uuid>> connectedPlayers) {
    connectedPlayers_ = std::move(connectedPlayers);
}

void TeamManager::player_disconnected(Uuid const& playerUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    purge_invitations_for_(playerUuid);
    purge_invitations_from_(playerUuid);

    for (auto teamUuid : teams_.keys()) {
        auto& team = teams_.find_ref(teamUuid)->get();
        if (team.members.contains(playerUuid))
            remove_from_team_(playerUuid, teamUuid);
    }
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

HashMap<Uuid, TeamNumber> TeamManager::get_pvp_teams() {
    HashMap<Uuid, TeamNumber> result;
    for (auto const& teamPair : teams_) {
        for (auto const& memberPair : teamPair.second.members)
            result[memberPair.first] = teamPair.second.pvpTeamNumber;
    }
    return result;
}

std::optional<Uuid> TeamManager::get_team(Uuid const& playerUuid) const {
    for (auto const& teamPair : teams_) {
        if (teamPair.second.members.contains(playerUuid))
            return teamPair.first;
    }
    return {};
}

void TeamManager::purge_invitations_for_(Uuid const& playerUuid) {
    invitations_.remove(playerUuid);
    polledInvitations_.remove(playerUuid);
}

void TeamManager::purge_invitations_from_(Uuid const& playerUuid) {
    Star::erase_if(invitations_, [playerUuid](auto const& invitation) {
        return invitation.second.inviterUuid == playerUuid;
    });
    Star::erase_if(polledInvitations_, [playerUuid](auto const& polled) {
        return polled.second.inviterUuid == playerUuid;
    });
}

void TeamManager::expire_polled_invitations_() {
    auto now = std::chrono::time_point_cast<std::chrono::duration<double>>(
        std::chrono::steady_clock::now());
    Star::erase_if(polledInvitations_, [&](auto const& entry) {
        return (now - entry.second.polledAt) >= polledInvitationTimeout_;
    });
}

bool TeamManager::player_with_uuid_exists_(Uuid const& playerUuid) const {
    for (auto const& p : connectedPlayers_) {
        if (p.second.contains(playerUuid))
            return true;
    }
    return false;
}

Uuid TeamManager::create_team_(Uuid const& leaderUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    Uuid teamUuid(root_.random());
    auto& team = teams_.try_emplace(teamUuid, root_.random()).first->second;  // create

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
    team.leaderUuid = leaderUuid;

    return teamUuid;
}

bool TeamManager::add_to_team_(Uuid const& playerUuid, Uuid const& teamUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    if (!teams_.contains(teamUuid))
        return false;

    auto& team = teams_.find_ref(teamUuid)->get();

    if (team.members.contains(playerUuid))
        return false;

    if (team.members.size() >= maxTeamSize_)
        return false;

    purge_invitations_for_(playerUuid);

    for (auto otherTeam : teams_) {
        List<Uuid> alreadyMemberOf;
        if (otherTeam.second.members.contains(playerUuid))
            alreadyMemberOf.push_back(otherTeam.first);
        for (auto leaveTeamUuid : alreadyMemberOf)
            remove_from_team_(playerUuid, leaveTeamUuid);
    }

    team.members.insert(playerUuid, TeamMember());

    return true;
}

bool TeamManager::remove_from_team_(Uuid const& playerUuid, Uuid const& teamUuid) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);

    if (!teams_.contains(teamUuid))
        return false;

    auto& team = teams_.find_ref(teamUuid)->get();

    if (!team.members.contains(playerUuid))
        return false;

    purge_invitations_from_(playerUuid);

    team.members.remove(playerUuid);
    if (team.members.size() <= 1)
        teams_.remove(teamUuid);
    else if (team.leaderUuid == playerUuid) {
        auto leader = team.members.begin();
        std::advance(leader, root_.random().uniform_uint(team.members.size() - 1));
        team.leaderUuid = leader->first;
    }

    return true;
}

std::expected<Json, StarException> TeamManager::fetch_team_status_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get_string("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != playerUuid) {
            auto logged =
                root_.logger().warn("TeamManager: Rejected fetchTeamStatus from {} for {}",
                                    *callerHex, playerUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return {};
        }
    }

    JsonObject result;
    result["version"] = TEAM_MANAGER_VERSION;
    if (auto teamUuid = get_team(playerUuid)) {
        auto& team = teams_.find_ref(*teamUuid)->get();
        auto& playerMem = team.members.find_ref(playerUuid)->get();

        result["teamUuid"] = teamUuid->hex();
        result["leader"] = team.leaderUuid.hex();
        JsonArray members;
        for (auto const& m : team.members) {
            JsonObject member;
            auto const& mem = m.second;
            member["name"] = mem.name;
            member["uuid"] = m.first.hex();
            member["leader"] = m.first == team.leaderUuid;
            member["entity"] = mem.entity;
            member["health"] = mem.healthPercentage;
            member["energy"] = mem.energyPercentage;
            member["x"] = mem.position[0];
            member["y"] = mem.position[1];
            if ((std::holds_alternative<CustomWorldId>(mem.world) ||
                 std::holds_alternative<ClientCustomWorldId>(mem.world)) &&
                playerMem.version < 1) {
                // caller is too old to handle custom worlds, pretend they're testarena instead to prevent invalid worldid disconnects
                member["world"] = "InstanceWorld:testarena";
            } else {
                auto world = Star::print_world_id(mem.world);
                if (!world)
                    return std::unexpected(std::move(world.error()));
                member["world"] = *world;
            }
            if (!WARP_MODE_NAMES)
                return std::unexpected(WARP_MODE_NAMES.error());
            auto warp = WARP_MODE_NAMES->get_right(mem.warpMode);
            if (!warp)
                return std::unexpected(std::move(warp.error()));
            member["warpMode"] = warp->get();
            auto portrait = json_from_list(mem.portrait, std::mem_fn(&Drawable::to_json));
            if (!portrait)
                return std::unexpected(std::move(portrait.error()));
            member["portrait"] = *portrait;
            members.push_back(member);
        }
        result["members"] = members;
    }
    return Json(result);
}

std::expected<Json, StarException> TeamManager::update_status_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get_string("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != playerUuid) {
            auto logged =
                root_.logger().warn("TeamManager: Rejected updateStatus from {} spoofing {}",
                                    *callerHex, playerUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return Json("unauthorized");
        }
    }

    if (auto teamUuid = get_team(playerUuid)) {
        auto& team = teams_.find_ref(*teamUuid)->get();
        auto& entry = team.members.find_ref(playerUuid)->get();
        auto hasName = arguments.contains("name");
        if (!hasName)
            return std::unexpected(std::move(hasName.error()));
        if (*hasName) {
            auto value = arguments.get_string("name");
            if (!value)
                return std::unexpected(std::move(value.error()));
            entry.name = std::move(*value);
        }
        auto hasEntity = arguments.contains("entity");
        if (!hasEntity)
            return std::unexpected(std::move(hasEntity.error()));
        if (*hasEntity) {
            auto value = arguments.get_int("entity");
            if (!value)
                return std::unexpected(std::move(value.error()));
            entry.entity = *value;
        }
        auto health = arguments.get_float("health");
        if (!health)
            return std::unexpected(std::move(health.error()));
        entry.healthPercentage = *health;
        auto energy = arguments.get_float("energy");
        if (!energy)
            return std::unexpected(std::move(energy.error()));
        entry.energyPercentage = *energy;
        auto x = arguments.get_float("x");
        if (!x)
            return std::unexpected(std::move(x.error()));
        entry.position[0] = *x;
        auto y = arguments.get_float("y");
        if (!y)
            return std::unexpected(std::move(y.error()));
        entry.position[1] = *y;
        auto warpText = arguments.get_string("warpMode");
        if (!warpText)
            return std::unexpected(std::move(warpText.error()));
        if (!WARP_MODE_NAMES)
            return std::unexpected(WARP_MODE_NAMES.error());
        auto warp = WARP_MODE_NAMES->get_left(*warpText);
        if (!warp)
            return std::unexpected(std::move(warp.error()));
        entry.warpMode = warp->get();
        auto hasWorld = arguments.contains("world");
        if (!hasWorld)
            return std::unexpected(std::move(hasWorld.error()));
        if (*hasWorld) {
            auto worldText = arguments.get_string("world");
            if (!worldText)
                return std::unexpected(std::move(worldText.error()));
            auto world = parse_world_id(*worldText);
            if (!world)
                return std::unexpected(std::move(world.error()));
            entry.world = *world;
        }
        auto hasPortrait = arguments.contains("portrait");
        if (!hasPortrait)
            return std::unexpected(std::move(hasPortrait.error()));
        if (*hasPortrait) {
            auto portraitJson = arguments.get("portrait");
            if (!portraitJson)
                return std::unexpected(std::move(portraitJson.error()));
            auto metadata = root_.image_metadata_database();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto portrait = json_to_list<Drawable>(*portraitJson, [&](Json const& value) {
                return Drawable::create(**metadata, value);
            });
            if (!portrait)
                return std::unexpected(std::move(portrait.error()));
            entry.portrait = std::move(*portrait);
        }
        auto hasVersion = arguments.contains("version");
        if (!hasVersion)
            return std::unexpected(std::move(hasVersion.error()));
        if (*hasVersion) {
            auto value = arguments.get_int("version");
            if (!value)
                return std::unexpected(std::move(value.error()));
            entry.version = *value;
        }
        return {};
    } else {
        return Json("notAMemberOfTeam");
    }
}

std::expected<Json, StarException> TeamManager::invite_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto inviteeText = arguments.get_string("inviteeName");
    if (!inviteeText)
        return std::unexpected(std::move(inviteeText.error()));
    auto inviteeName = text::strip_escape_codes(*inviteeText);

    if (inviteeName.empty())
        return Json("inviteeNotFound");

    auto inviterUuidText = arguments.get_string("inviterUuid");
    if (!inviterUuidText)
        return std::unexpected(std::move(inviterUuidText.error()));
    auto inviterUuidResult = Uuid::from_hex((*inviterUuidText).utf8());
    if (!inviterUuidResult)
        return std::unexpected(std::move(inviterUuidResult.error()));
    auto inviterUuid = *inviterUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != inviterUuid) {
            auto logged =
                root_.logger().warn("TeamManager: Rejected invite from {} spoofing inviter {}",
                                    *callerHex, inviterUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return Json("unauthorized");
        }
    }

    JsonArray invited;
    for (auto&& entry : connectedPlayers_) {
        auto matches =
            text::strip_escape_codes(entry.first).starts_with(inviteeName, String::CaseInsensitive);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (!*matches)
            continue;

        for (auto& inviteeUuid : entry.second) {
            Invitation invitation(root_.random());
            invitation.inviterUuid = inviterUuid;
            auto inviterName = arguments.get_string("inviterName");
            if (!inviterName)
                return std::unexpected(std::move(inviterName.error()));
            invitation.inviterName = *inviterName;
            invitations_.try_emplace(inviteeUuid, root_.random()).first->second = invitation;
            polledInvitations_.remove(inviteeUuid);
            invited.push_back(JsonArray{entry.first, inviteeUuid.hex()});
        }
    }

    if (!invited.empty())
        return Json(invited);
    else
        return Json("inviteeNotFound");
}

std::expected<Json, StarException> TeamManager::poll_invitation_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get_string("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != playerUuid) {
            auto logged = root_.logger().warn("TeamManager: Rejected pollInvitation from {} for {}",
                                              *callerHex, playerUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return {};
        }
    }

    expire_polled_invitations_();

    if (invitations_.contains(playerUuid)) {
        auto invitation = invitations_.extract_value(playerUuid);
        if (!invitation)
            return std::unexpected(std::move(invitation.error()));
        auto invite = std::move(*invitation);
        polledInvitations_.try_emplace(playerUuid, root_.random()).first->second =
            PolledInvitation{invite.inviterUuid,
                             std::chrono::time_point_cast<std::chrono::duration<double>>(
                                 std::chrono::steady_clock::now())};
        JsonObject result;
        result["inviterUuid"] = invite.inviterUuid.hex();
        result["inviterName"] = invite.inviterName;
        return Json(result);
    }
    return {};
}

std::expected<Json, StarException> TeamManager::accept_invitation_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto inviterUuidText = arguments.get_string("inviterUuid");
    if (!inviterUuidText)
        return std::unexpected(std::move(inviterUuidText.error()));
    auto inviterUuidResult = Uuid::from_hex((*inviterUuidText).utf8());
    if (!inviterUuidResult)
        return std::unexpected(std::move(inviterUuidResult.error()));
    auto inviterUuid = *inviterUuidResult;
    auto inviteeUuidText = arguments.get_string("inviteeUuid");
    if (!inviteeUuidText)
        return std::unexpected(std::move(inviteeUuidText.error()));
    auto inviteeUuidResult = Uuid::from_hex((*inviteeUuidText).utf8());
    if (!inviteeUuidResult)
        return std::unexpected(std::move(inviteeUuidResult.error()));
    auto inviteeUuid = *inviteeUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != inviteeUuid) {
            auto logged =
                root_.logger()
                    .warn("TeamManager: Rejected acceptInvitation from {} spoofing invitee {}",
                          *callerHex, inviteeUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return Json("unauthorized");
        }
    }

    if (!player_with_uuid_exists_(inviterUuid) || !player_with_uuid_exists_(inviteeUuid))
        return Json("acceptInvitationFailed");

    expire_polled_invitations_();

    auto polledIt = polledInvitations_.find(inviteeUuid);
    if (polledIt == polledInvitations_.end() || polledIt->second.inviterUuid != inviterUuid) {
        auto logged = root_.logger().warn("TeamManager: Rejected acceptInvitation - no valid "
                                          "polled invitation from {} to {}",
                                          inviterUuid.hex(), inviteeUuid.hex());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return Json("noInvitationPending");
    }

    polledInvitations_.remove(inviteeUuid);

    purge_invitations_from_(inviteeUuid);

    Uuid teamUuid(root_.random());
    if (auto existingTeamUuid = get_team(inviterUuid))
        teamUuid = *existingTeamUuid;
    else
        teamUuid = create_team_(inviterUuid);

    auto success = add_to_team_(inviteeUuid, teamUuid);
    return success ? Json() : "acceptInvitationFailed";
}

std::expected<Json, StarException> TeamManager::remove_from_team_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get_string("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;
    auto teamUuidText = arguments.get_string("teamUuid");
    if (!teamUuidText)
        return std::unexpected(std::move(teamUuidText.error()));
    auto teamUuidResult = Uuid::from_hex((*teamUuidText).utf8());
    if (!teamUuidResult)
        return std::unexpected(std::move(teamUuidResult.error()));
    auto teamUuid = *teamUuidResult;

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != playerUuid) {
            if (!teams_.contains(teamUuid) ||
                teams_.find_ref(teamUuid)->get().leaderUuid != callerUuid) {
                auto logged =
                    root_.logger()
                        .warn("TeamManager: Rejected removeFromTeam by non-leader {} targeting {}",
                              callerUuid.hex(), playerUuid.hex());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                return Json("unauthorized");
            }
        }
    }

    auto success = remove_from_team_(playerUuid, teamUuid);
    return success ? Json() : "removeFromTeamFailed";
}

std::expected<Json, StarException> TeamManager::make_leader_(Json const& arguments) {
    std::unique_lock lock(mutex_, std::defer_lock);
    lock_with_diagnostics(lock);
    auto playerUuidText = arguments.get_string("playerUuid");
    if (!playerUuidText)
        return std::unexpected(std::move(playerUuidText.error()));
    auto playerUuidResult = Uuid::from_hex((*playerUuidText).utf8());
    if (!playerUuidResult)
        return std::unexpected(std::move(playerUuidResult.error()));
    auto playerUuid = *playerUuidResult;
    auto teamUuidText = arguments.get_string("teamUuid");
    if (!teamUuidText)
        return std::unexpected(std::move(teamUuidText.error()));
    auto teamUuidResult = Uuid::from_hex((*teamUuidText).utf8());
    if (!teamUuidResult)
        return std::unexpected(std::move(teamUuidResult.error()));
    auto teamUuid = *teamUuidResult;

    if (!teams_.contains(teamUuid))
        return Json("noSuchTeam");

    auto& team = teams_.find_ref(teamUuid)->get();

    auto callerHexResult = arguments.opt_string("_callerUuid");
    if (!callerHexResult)
        return std::unexpected(std::move(callerHexResult.error()));
    if (auto callerHex = *callerHexResult) {
        auto callerResult = Uuid::from_hex((*callerHex).utf8());
        if (!callerResult)
            return std::unexpected(std::move(callerResult.error()));
        auto callerUuid = *callerResult;
        if (secureTeams_ && callerUuid != team.leaderUuid) {
            auto logged =
                root_.logger().warn("TeamManager: Rejected makeLeader by non-leader {} in team {}",
                                    *callerHex, teamUuid.hex());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return Json("unauthorized");
        }
    }

    if (!team.members.contains(playerUuid))
        return Json("notAMemberOfTeam");

    team.leaderUuid = playerUuid;

    return {};
}

}  // namespace Star
