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
    std::uint64_t baseTiles{}, baseRuns{}, borderTiles{}, liquidSources{}, liquidSkipped{};
    std::uint64_t waves{}, waveSectors{}, waveTasks{}, peakLanes{}, microHits{}, decorationHits{};
    Clock::duration waveTime{}, busy{}, busiest{};
    std::uint64_t baseTasks{}, serialBatches{}, warmSectors{}, reusedRuns{}, runBytes{};
    Clock::duration baseCommit{};
    std::uint64_t asyncSubmitted{}, asyncCommitted{}, asyncCancelled{}, asyncRepaired{};
    std::uint64_t asyncFallback{}, asyncPendingPeak{}, asyncYielded{};
    std::uint64_t asyncAbandoned{}, asyncStale{}, asyncEvicted{}, asyncBypassed{}, asyncDenied{};
    std::uint64_t asyncCpuNs{}, asyncLostCpuNs{}, asyncTimed{}, asyncReused{};
    std::uint64_t asyncSplits{}, asyncShared{}, asyncBudgetUs{}, asyncSlots{};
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
    ActorDecode,
    ActorCreate,
    DungeonJson,
    Tmx,
    Tileset,
    Brush,
    PartScan,
    Prefetch,
    Layout,
    Clear,
    Wiring,
    Drops,
    Liquids,
    Variant,
    ResidentSave,
    Audit,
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
// One terminal outcome per microdungeon trial, including definition lookup.
// The durations overlap the operation breakdown and are not additional work.
enum class MicroOutcome {
    NoAnchor,
    Bounds,
    Sealed,
    Conflict,
    Support,
    Space,
    Bitmap,
    Collision,
    Rules,
    Placed,
    Count
};
struct Details {
    static constexpr std::array STAGES{Stage::Dungeons, Stage::Micro, Stage::Population};
    using Timings = std::array<Timing, std::size_t(Detail::Count)>;
    Timings large{}, micro{}, population{};
    Timings& timings(Stage stage) {
        if (stage == Stage::Population)
            return population;
        return stage == Stage::Micro ? micro : large;
    }
    Stage current = Stage::Count;
    Detail currentDetail = Detail::Count;
    Clock::duration accounted{};
    std::uint64_t candidates{}, attempts{}, placed{};
    std::uint64_t liquidSeeds{}, liquidProbes{}, liquidRepeated{}, liquidCandidates{};
    std::uint64_t liquidLeaked{}, liquidPools{}, liquidFilled{};
    std::uint64_t liquidSourceHits{}, liquidSourceMisses{};
    std::uint64_t inBounds{}, filtered{}, validated{}, decorations{};
    struct Trial {
        Clock::duration elapsed{};
        std::uint64_t count{};
    };
    std::array<Trial, std::size_t(MicroOutcome::Count)> outcomes{};
    std::uint64_t commonRejected{}, siteLanes{}, siteRejected{}, siteSurvivors{}, siteRegions{};
    std::uint64_t deferredActors{}, activatedActors{};
    std::uint64_t layoutHits{}, layoutBuilds{}, denseGids{}, layerBytes{}, tileReuses{};
    std::uint64_t declaredParts{}, compiledParts{}, prefetchGroups{}, prefetched{};
    Clock::duration prefetchWork{};
    std::uint64_t layoutGroups{}, layoutParts{}, helperParts{}, tunedResidents{};
    Clock::duration layoutWork{};
    struct Building {
        std::string name;
        int x, y;
        std::size_t parts, modified;
        std::uint64_t marked{}, front{}, back{}, digest{};
    };
    std::span<Building> buildings;

    struct MicroPlacement {
        std::string dungeon;
        int trialX, trialY;
        unsigned blockBiome;
        std::size_t bounds, modified;
        bool seam{}, outsideOwner{};
        std::uint64_t tileDigest{};
    };
    // Keep gDetails trivially destructible: only the recording path owns TLS storage.
    std::span<MicroPlacement> microPlacements;

    struct ActorTotals {
        Clock::duration create, lua;
    };
    ActorTotals actor{};
    Clock::duration actorPeak{}, actorCreatePeak{}, actorLuaPeak{};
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
        auto self = elapsed - (gDetails->accounted - previous_);
        auto& timing = gDetails->timings(gDetails->current)[std::size_t(detail_)];
        ++timing.calls;
        timing.inclusive += elapsed;
        timing.self += self;
        if (gDetails->current == Stage::Population) {
            if (detail_ == Detail::ActorCreate)
                gDetails->actor.create += self;
            // Match the Lua subtotal: all components and substeps, each charged once.
            else if (detail_ == Detail::Lua || detail_ >= Detail::LuaContext)
                gDetails->actor.lua += self;
        }
        gDetails->accounted = previous_ + elapsed;
    }
public:
    // A shared loader can also be called by item builders and other hosts.
    // Restrict substeps to their immediate caller, not an ambient Lua flag.
    explicit DetailScope(Detail detail, Detail requiredParent = Detail::Count)
        : detail_(detail),
          active_(gDetails && std::ranges::contains(Details::STAGES, gDetails->current) &&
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
                // One population scope per actor. A script can activate another sector.
                if (stage == Stage::Population)
                    priorActor_ = std::exchange(gDetails->actor, {});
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
        auto self = elapsed - (gProfile->accounted - previous_);
        timing.self += self;
        gProfile->accounted = previous_ + elapsed;
        if (gDetails) {
            if (stage_ == Stage::Population) {
                auto actor = std::exchange(gDetails->actor, priorActor_);
                gDetails->actorPeak = std::max(gDetails->actorPeak, self);
                gDetails->actorCreatePeak = std::max(gDetails->actorCreatePeak, actor.create);
                gDetails->actorLuaPeak = std::max(gDetails->actorLuaPeak, actor.lua);
            }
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
    Details::ActorTotals priorActor_;
};
}  // namespace Star::generation
