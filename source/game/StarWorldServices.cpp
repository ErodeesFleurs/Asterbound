import std;
import star.root;
import star.engine_kernel;
import star.world_services;

namespace Star {
WorldServices::WorldServices(Root& root)
    : content(root.content()),
      random(root.random()),
      presentationRandom(root.presentation_random()),
      logger(root.logger()),
      logMap(root.log_map()),
      spatialLogger(root.spatial_logger()),
      timing(root.timing()),
      execution(root.kernel().execution()) {}
}  // namespace Star
