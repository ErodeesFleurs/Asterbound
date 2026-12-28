module;
import std;
import star.string;
import star.vector;
import star.list;
import star.drawable;
import star.warping;
import star.format;

namespace Star {

struct TestUniverseExceptionTag {
    static constexpr std::string_view name() {
        return "TestUniverseException";
    }
};
using TestUniverseException = StarError<TestUniverseExceptionTag, StarException>;
struct TestUniverseTimeoutExceptionTag {
    static constexpr std::string_view name() {
        return "TestUniverseTimeoutException";
    }
};
using TestUniverseTimeoutException =
    StarError<TestUniverseTimeoutExceptionTag, TestUniverseException>;

class UniverseServer;
class UniverseClient;
class Player;
class Root;
class WorldClient;

[[nodiscard]] std::expected<std::shared_ptr<Player>, StarException> create_test_player(Root& root);

class TestUniverse {
public:
    // A cold login or warp can generate a world. Allow the warp_player budget
    // under instrumentation, independently of in-world RPC and control deadlines.
    static constexpr std::chrono::seconds WORLD_ENTRY_TIMEOUT{
        __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) ? 300 : 15};

    struct ReadyWorld {
        List<Drawable> drawables;
        std::uint64_t firstServerStep;
        std::uint64_t readyServerStep;
        std::size_t observedScriptedNpcs;
        std::size_t observedCoordinators;
    };

    // Publishes only a fully connected fixture; failed setup tears down its
    // partially created client, server, and temporary storage.
    [[nodiscard]] static std::expected<std::unique_ptr<TestUniverse>, StarException>
    create(Root& root, Vec2U clientWindowSize, bool forceLegacy = false,
           String const& savedChunks = {});
    ~TestUniverse();

    [[nodiscard]] std::expected<void, StarException> warp_player(WorldId worldId);
    WorldId current_player_world() const;

    [[nodiscard]] std::expected<void, StarException> update(unsigned times = 1);
    std::shared_ptr<UniverseClient> const& client() const {
        return client_;
    }
    std::shared_ptr<UniverseServer> const& server() const {
        return server_;
    }
    String const& storage_directory() const {
        return storagePath_;
    }
    std::shared_ptr<WorldClient> world_client() const;

    [[nodiscard]] std::expected<List<Drawable>, StarException> current_client_drawables();
    // Wait for active world sectors and observed NPC/coordinator script schedules,
    // then acknowledge a real post-update world message before rendering.
    [[nodiscard]] std::expected<ReadyWorld, StarException>
    wait_for_world_ready(std::int64_t timeoutMilliseconds = 60000);
    // Call before releasing the fixture to assert teardown failures. Destruction
    // still completes cleanup, reporting otherwise unobserved errors urgently.
    [[nodiscard]] std::expected<void, StarException> close();
private:
    explicit TestUniverse(Vec2U clientWindowSize);
    Vec2U clientWindowSize_;
    String storagePath_;
    std::shared_ptr<UniverseServer> server_;
    std::shared_ptr<UniverseClient> client_;
    std::shared_ptr<Player> mainPlayer_;
};

}  // namespace Star

export module star.test_universe;

export namespace Star {
using ::Star::create_test_player;
using ::Star::TestUniverse;
using ::Star::TestUniverseException;
using ::Star::TestUniverseTimeoutException;
}  // namespace Star
