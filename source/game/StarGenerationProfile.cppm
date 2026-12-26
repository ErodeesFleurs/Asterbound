module;
import std;
export module star.generation_profile;

export namespace Star::generation {
using Clock = std::chrono::steady_clock;
enum class Stage {
    Dungeons,
    SpawnSearch,
    SpawnRegion,
    Base,
    Micro,
    Liquid,
    Finalize,
    Population,
    Count
};
struct Timing {
    Clock::duration inclusive{};
    Clock::duration self{};
    std::uint64_t calls{};
};
struct Profile {
    std::array<Timing, std::size_t(Stage::Count)> timings{};
    Clock::duration accounted{};
    std::uint64_t attempts{}, placed{};
};
// Only the benchmark opts in. The owner measures wall time including worker joins.
inline thread_local constinit std::optional<Profile> gProfile;

enum class Detail {
    Lookup,
    Read,
    Parse,
    Anchor,
    Assembly,
    Collision,
    Rules,
    Part,
    Paint,
    Flush,
    Region,
    Blend,
    CacheClear,
    Materials,
    Foreground,
    Objects,
    Actors,
    ContainerCreate,
    ContainerInit,
    Register,
    Lua,
    TileIds,
    Sample,
    Sort,
    Trials,
    Replace,
    WorldBindings,
    // These nested details partition the existing Lua component self time.
    LuaContext,
    LuaScripts,
    LuaCache,
    LuaMiss,
    LuaInherited,
    LuaSetup,
    LuaExplicit,
    LuaWorld,
    LuaUtility,
    LuaRoot,
    LuaThreads,
    LuaInit,
    LuaAbsent,
    Count
};
struct Details {
    using Timings = std::array<Timing, std::size_t(Detail::Count)>;
    Timings large{}, micro{};
    Stage current = Stage::Count;
    Detail currentDetail = Detail::Count;
    Clock::duration accounted{};
    std::uint64_t candidates{}, attempts{}, placed{};
    std::uint64_t inBounds{}, filtered{}, validated{}, decorations{};
    std::uint64_t deferredActors{}, activatedActors{};
};
inline thread_local constinit std::optional<Details> gDetails;

class DetailScope {
    Detail detail_;
    Detail parent_;
    Clock::time_point start_;
    Clock::duration previous_;
    bool active_;

    void finish_(Clock::time_point end) {
        auto elapsed = end - start_;
        auto& timings = gDetails->current == Stage::Micro ? gDetails->micro : gDetails->large;
        auto& timing = timings[std::size_t(detail_)];
        ++timing.calls;
        timing.inclusive += elapsed;
        timing.self += elapsed - (gDetails->accounted - previous_);
        gDetails->accounted = previous_ + elapsed;
    }
public:
    // A shared loader can also be called by item builders and other hosts.
    // Restrict substeps to their immediate caller, not an ambient Lua flag.
    explicit DetailScope(Detail detail, Detail requiredParent = Detail::Count)
        : detail_(detail),
          active_(gDetails &&
                  (gDetails->current == Stage::Dungeons || gDetails->current == Stage::Micro) &&
                  (requiredParent == Detail::Count || gDetails->currentDetail == requiredParent)) {
        if (active_) {
            parent_ = std::exchange(gDetails->currentDetail, detail);
            previous_ = gDetails->accounted;
            start_ = Clock::now();
        }
    }
    DetailScope(DetailScope const&) = delete;
    void next(Detail detail) {
        if (active_) {
            auto now = Clock::now();
            finish_(now);
            detail_ = gDetails->currentDetail = detail;
            previous_ = gDetails->accounted;
            start_ = now;
        }
    }
    void classify(Detail detail) {
        if (active_)
            detail_ = gDetails->currentDetail = detail;
    }
    ~DetailScope() {
        if (active_) {
            finish_(Clock::now());
            gDetails->currentDetail = parent_;
        }
    }
};

class Scope {
    Stage stage_;
    Clock::time_point start_;
    Clock::duration previous_;
public:
    explicit Scope(Stage stage) : stage_(stage) {
        if (gProfile) {
            if (gDetails) {
                parent_ = std::exchange(gDetails->current, stage);
                parentDetail_ = std::exchange(gDetails->currentDetail, Detail::Count);
                priorDetails_ = gDetails->accounted;
            }
            previous_ = gProfile->accounted;
            start_ = Clock::now();
        }
    }
    Scope(Scope const&) = delete;
    ~Scope() {
        if (!gProfile)
            return;
        auto elapsed = Clock::now() - start_;
        auto& timing = gProfile->timings[std::size_t(stage_)];
        ++timing.calls;
        timing.inclusive += elapsed;
        // Reentrant generation has already charged its own time.
        timing.self += elapsed - (gProfile->accounted - previous_);
        gProfile->accounted = previous_ + elapsed;
        if (gDetails) {
            // Exclude a reentrant sector's entire duration from the enclosing detail.
            gDetails->current = parent_;
            gDetails->currentDetail = parentDetail_;
            gDetails->accounted = priorDetails_ + elapsed;
        }
    }
private:
    Stage parent_;
    Detail parentDetail_;
    Clock::duration priorDetails_;
};
}  // namespace Star::generation
