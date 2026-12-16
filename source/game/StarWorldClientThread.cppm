module;
import std;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.rpc_promise;
import star.simulation_runtime;
import star.simulation_graph;
import star.world_actor;
import star.string;
import star.thread;

namespace Star {
struct Packet;
class Root;
class UniverseClient;
class WorldClient;

// Owns the simulation loop of one headless client subworld.
class WorldClientThread : public Thread {
public:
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
    std::expected<void, StarException> pass_message(WorldRequest<WorldClient>&& message);
protected:
    [[nodiscard]]
    std::expected<void, StarException> run() override;
private:
    WorldClientThread(ClientSubWorldId subWorldId, std::shared_ptr<WorldClient> worldClient,
                      std::shared_ptr<std::atomic<bool> const> pause);
    [[nodiscard]]
    std::expected<bool, StarException> update_(SimulationClock tick,
                                               std::stop_token const& stopToken);
    [[nodiscard]]
    std::expected<void, StarException> run_loop_();

    WorldActor<WorldClient> actor_;
    ClientSubWorldId subWorldId_;

    std::mutex queueMutex_;
    List<std::shared_ptr<Packet>> incomingPacketQueue_;
    Output output_;

    std::optional<StarException> workerError_;  // Read by the owner only after join.
    bool closed_ = false;
};

}  // namespace Star

export module star.world_client_thread;

export namespace Star {
using ::Star::WorldClientThread;
using ::Star::UniverseClient;
}  // namespace Star
