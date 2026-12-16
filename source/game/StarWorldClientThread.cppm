module;
import star.xx_hash;
import star.json;
import star.format;
import star.id_map;
import star.game_types;
import star.image;
import star.list;
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.audio;
import star.map;
import star.set;
import star.rpc_promise;
import star.ordered_map;
import star.net_compatibility;
import std;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;

import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.chat_action;
import star.mixer;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.content_runtime;

namespace Star {
class Root;

class UniverseClient;

// Owns the simulation loop of one headless client subworld.
class WorldClientThread : public Thread {
public:
    struct Message {
        String message;
        JsonArray args;
        RpcPromiseKeeper<Json> promise;
    };
    struct Output {
        List<std::shared_ptr<Packet>> packets;
        bool finished = false;
    };

    [[nodiscard]]
    static std::expected<std::shared_ptr<WorldClientThread>, StarException>
    create(Root& root, ClientSubWorldId subWorldId, UniverseClient& universe,
           std::shared_ptr<std::atomic<bool> const> pause);
    ~WorldClientThread() override;

    [[nodiscard]]
    std::expected<void, StarException> start();
    void request_stop();
    [[nodiscard]]
    std::expected<void, StarException> close();
    void push_incoming_packets(std::span<std::shared_ptr<Packet> const> packets);
    Output pull_output();

    [[nodiscard]]
    std::expected<void, StarException> pass_message(Message&& message);
protected:
    [[nodiscard]]
    std::expected<void, StarException> run() override;
private:
    WorldClientThread(ClientSubWorldId subWorldId, std::shared_ptr<WorldClient> worldClient,
                      std::shared_ptr<std::atomic<bool> const> pause);
    [[nodiscard]]
    std::expected<void, StarException> clear_messages_();
    [[nodiscard]]
    std::expected<bool, StarException> update_(float dt, std::stop_token const& stopToken);
    [[nodiscard]]
    std::expected<void, StarException> run_loop_(std::stop_token stopToken);

    std::shared_ptr<WorldClient> worldClient_;
    std::optional<ContentSnapshot> startupContent_;
    ClientSubWorldId subWorldId_;

    std::mutex queueMutex_;
    List<std::shared_ptr<Packet>> incomingPacketQueue_;
    Output output_;

    std::recursive_mutex messageMutex_;
    List<Message> messages_;
    std::condition_variable_any stopWake_;

    std::stop_source stopSource_;
    std::shared_ptr<std::atomic<bool> const> pause_;
    std::optional<StarException> workerError_;  // Read by the owner only after join.
    bool closed_ = false;
};

}  // namespace Star

export module star.world_client_thread;

export namespace Star {
using ::Star::WorldClientThread;
using ::Star::UniverseClient;
}  // namespace Star
