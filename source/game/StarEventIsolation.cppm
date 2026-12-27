export module star.event_isolation;

import std;
import star.audio;
import star.color;
import star.fault_isolation;
import star.format;
import star.io_device;
import star.logging;
import star.map;

export namespace Star {

// Only for decoding an optional event, never for acquiring a service,
// submitting to a sink or applying a gameplay action.
template <typename... LocalErrors>
[[nodiscard]] std::expected<void, StarException>
recover_event_error(Logger& logger, std::string_view operation, StarException error) {
    // A short media header may fail before the decoder identifies its format.
    if (!recoverable_content_error<AudioException, ColorException, MapException, LocalErrors...>(error) &&
        !(error.is<EofException>() && !error.has_related_error() && error.diagnostic_summary()->media))
        return std::unexpected(std::move(error));
    if (auto logged = logger.warn_exception(operation, error); !logged)
        return std::unexpected(logged.error().with_related(error, "Rejected presentation event"));
    return {};
}

}  // namespace Star
