import star.algorithm;
import star.format;
import star.xx_hash;
import star.json;
import star.id_map;
import star.rect;
import star.map;
import star.set;
import star.spatial_hash_2d;
import star.casting;
import star.vector;
import star.strong_typedef;
import star.bi_map;
import star.game_types;
import star.data_stream;
import star.list;
import star.logging;
import star.btree;
import star.ordered_map;
import star.lru_cache;
import star.data_stream_devices;
import star.thread;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.random;
import star.perlin;
import star.weighted_pool;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.color;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;

import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.world_geometry;
import star.wiring;
import star.wire_processor;
import star.root;
import star.liquid_types;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.wire_entity;

import star.entity_map;

namespace Star {

// All traversal scratch is local to one wiring step. Node references in the
// stable map survive insertions while loading sectors; its iterators do not.
struct WireProcessor::Scan {
    using Entry = decltype(workingWireEntities_)::value_type;
    struct Frame {
        WireEntity& entity;
        WireDirection direction;
        std::size_t nodeCount;
        std::size_t nextNode{};
        List<WireConnection> connections{};
        std::size_t nextConnection{};
    };

    WorldStorage& storage;
    decltype(workingWireEntities_)& working;
    std::vector<std::reference_wrapper<Entry const>> discovered{};
    std::vector<Frame> stack{};

    std::expected<void, StarException> collect(Entity& entity, bool fromColdSector) {
        if (auto wire = as_ref<WireEntity>(entity))
            return snapshot(wire->get(), fromColdSector);
        return {};
    }
    std::expected<void, StarException> snapshot(WireEntity& entity, bool fromColdSector);
    std::expected<void, StarException> load_network(Vec2I position);
};

std::expected<void, StarException> WireProcessor::process(WorldStorage& storage) {
    auto clearWorking = make_scope_exit([&] { workingWireEntities_.clear(); });
    Scan scan{storage, workingWireEntities_};
    if (auto populated = storage.entity_map()->for_all_entities(
            [&](auto const& entity) { return scan.collect(*entity, false); });
        !populated)
        return populated;

    std::vector<std::reference_wrapper<Scan::Entry const>> roots;
    roots.reserve(workingWireEntities_.size());
    for (auto const& entry : workingWireEntities_)
        roots.emplace_back(entry);

    while (!roots.empty()) {
        for (auto entry : roots) {
            if (!entry.get().second.networkLoaded) {
                if (auto loaded = scan.load_network(entry.get().first); !loaded)
                    return loaded;
            }
        }
        roots.clear();
        std::erase_if(scan.discovered, [](auto entry) { return entry.get().second.networkLoaded; });
        if (scan.discovered.size() > 1) {
            // Independent networks can share a sector. Preserve the original
            // map order for their TTL writes and Lua disconnect notifications.
            for (auto const& entry : workingWireEntities_) {
                if (!entry.second.networkLoaded)
                    roots.emplace_back(entry);
            }
            scan.discovered.clear();
        } else {
            roots.swap(scan.discovered);
        }
    }

    for (auto const& [position, state] : workingWireEntities_) {
        if (auto result = state.wireEntity.get().evaluate(*this); !result)
            return result;
    }
    return {};
}

std::expected<bool, StarException>
WireProcessor::read_input_connection(WireConnection const& connection) {
    if (auto wes = workingWireEntities_.find_ref(connection.entityLocation)) {
        return wes->get().outputStates.get(connection.nodeIndex);
    }
    return false;
}

std::expected<void, StarException> WireProcessor::Scan::snapshot(WireEntity& wireEntity,
                                                                 bool fromColdSector) {
    auto p = working.insert(wireEntity.tile_position(),
                            WireEntityState{std::ref(wireEntity), {}, false});
    if (!p.second) {
        if (p.first->second.wireEntity.get().entity_id() != wireEntity.entity_id()) {
            if (auto r = wireEntity.root()
                             .logger()
                             .debug("Multiple wire entities share tile position: {}",
                                    wireEntity.position());
                !r)
                return r;
        }
        return {};
    }
    auto& wes = p.first->second;
    if (fromColdSector)
        discovered.emplace_back(*p.first);
    auto outputNodeCount = wireEntity.node_count(WireDirection::Output);
    wes.outputStates.resize(outputNodeCount);
    for (std::size_t i = 0; i < outputNodeCount; ++i) {
        auto state = wireEntity.node_state({WireDirection::Output, i});
        if (!state)
            return std::unexpected(std::move(state.error()));
        wes.outputStates[i] = *state;
    }
    return {};
}

std::expected<void, StarException> WireProcessor::Scan::load_network(Vec2I position) {
    HashSet<WorldStorage::Sector> networkSectors;
    std::optional<float> highestTtl;

    auto enter = [&](Vec2I const& pos) -> std::expected<bool, StarException> {
        auto sector = storage.sector_for_position(pos);
        if (!sector)
            return false;

        // Sample before the visited/missing checks, including revisits to sectors
        // that acquired a randomized TTL during this scan.
        if (auto ttl = storage.sector_time_to_live(*sector, SectorLoadLevel::Loaded)) {
            highestTtl = highestTtl ? std::max(*highestTtl, *ttl) : *ttl;
        } else {
            if (auto r = storage.load_sector(*sector); !r)
                return std::unexpected(std::move(r.error()));
            auto region = storage.region_for_sector(*sector);
            if (!region)
                return std::unexpected(StarException("Wire sector has no region"));
            if (auto populated = storage.entity_map()->for_each_entity(RectF(*region),
                                                                       [&](auto const& entity) {
                                                                           return collect(*entity,
                                                                                          true);
                                                                       });
                !populated)
                return std::unexpected(std::move(populated.error()));
        }

        auto wes = working.find_ref(pos);
        if (!wes)
            return false;
        if (wes->get().networkLoaded)
            return true;

        wes->get().networkLoaded = true;
        networkSectors.add(*sector);

        auto& entity = wes->get().wireEntity.get();
        stack.emplace_back(entity, WireDirection::Input, entity.node_count(WireDirection::Input));
        return true;
    };

    if (auto root = enter(position); !root)
        return std::unexpected(std::move(root.error()));
    while (!stack.empty()) {
        auto& frame = stack.back();
        if (frame.nextConnection < frame.connections.size()) {
            auto const& connection = frame.connections[frame.nextConnection++];
            auto found = enter(connection.entityLocation);
            if (!found)
                return std::unexpected(std::move(found.error()));
            if (!*found) {
                // No child was pushed: frame and its owned snapshot are still valid.
                if (auto removed =
                        frame.entity.remove_node_connection({frame.direction, frame.nextNode - 1},
                                                            connection);
                    !removed)
                    return removed;
            }
        } else if (frame.nextNode < frame.nodeCount) {
            auto connections =
                frame.entity.connections_for_node({frame.direction, frame.nextNode++});
            if (!connections)
                return std::unexpected(std::move(connections.error()));
            frame.connections = std::move(*connections);
            frame.nextConnection = 0;
        } else if (frame.direction == WireDirection::Input) {
            frame.direction = WireDirection::Output;
            frame.nodeCount = frame.entity.node_count(WireDirection::Output);
            frame.nextNode = 0;
        } else {
            stack.pop_back();
        }
    }

    // Set the sector ttl for the entire network to be equal to the highest
    // entry, so that the entire network either lives or dies together, but
    // without artificially extending the lifetime of the network.
    if (highestTtl) {
        for (auto const& sector : networkSectors)
            storage.set_sector_time_to_live(sector, *highestTtl);
    }
    return {};
}

}  // namespace Star
