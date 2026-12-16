module;
namespace Star {
class ContentRuntime;
class GameTiming;
class ExecutionRuntime;
class Logger;
class LogMap;
class RandomService;
class SpatialLogger;
class Root;

// The host outlives every world. A content generation is acquired for an
// operation, never retained for the entire lifetime of these service borrows.
struct WorldServices {
    explicit WorldServices(Root& root);
    ContentRuntime& content;
    RandomService& random;
    RandomService& presentationRandom;
    Logger& logger;
    LogMap& logMap;
    SpatialLogger& spatialLogger;
    GameTiming& timing;
    ExecutionRuntime& execution;
};
}  // namespace Star

export module star.world_services;
export namespace Star {
using ::Star::WorldServices;
}  // namespace Star
