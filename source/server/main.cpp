#if defined STAR_SYSTEM_WINDOWS
#include <windows.h>
#endif

import std;
import star.math_common;
import star.configuration;
import star.format;
import star.game_types;
import star.host_address;
import star.json;
import star.logging;
import star.native_runtime;
import star.root;
import star.root_loader;
import star.server_query;
import star.server_rcon;
import star.signal_handler;
import star.string;
import star.universe_server;
import star.version_option_parser;

using namespace Star;

Json const ADDITIONAL_DEFAULT_CONFIGURATION =
    JsonObject{{"configurationVersion", JsonObject{{"server", 4}}},
               {"runQueryServer", false},
               {"queryServerPort", 21025},
               {"queryServerBind", "::"},
               {"runRconServer", false},
               {"rconServerPort", 21026},
               {"rconServerBind", "::"},
               {"rconServerPassword", ""},
               {"rconServerTimeout", 1000},
               {"allowAssetsMismatch", true},
               {"serverOverrideAssetsDigest", Json()}};

static std::expected<void, StarException> run_server(std::span<String const> argv,
                                                     bool& diagnosticReported) {
#if defined STAR_SYSTEM_WINDOWS
    unsigned long exceptionStackSize = 131072;
    SetThreadStackGuarantee(&exceptionStackSize);
#endif
    auto rootLoader = RootLoader::create({{},
                                          ADDITIONAL_DEFAULT_CONFIGURATION,
                                          String("starbound_server.log"),
                                          LogLevel::Info,
                                          false,
                                          String("starbound_server.config")});
    if (!rootLoader)
        return std::unexpected(std::move(rootLoader.error()));
    rootLoader->set_version_name("Server");
    auto initialized = rootLoader->command_init_or_die(argv);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto root = std::move(initialized->first);
    auto result = [&]() -> std::expected<void, StarException> {
        auto loaded = root->fully_load();
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));

        auto signalHandler = SignalHandler::create();
        if (!signalHandler)
            return std::unexpected(std::move(signalHandler.error()));

        auto configuration = root->configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        {
            auto versionLogged = root->logger().info("{}", rootLoader->version_string());
            if (!versionLogged)
                return std::unexpected(std::move(versionLogged.error()));
            auto rateSetting = (*configuration)->get("updateRate");
            if (!rateSetting)
                return std::unexpected(std::move(rateSetting.error()));
            if (*rateSetting) {
                auto updateRate = rateSetting->to_float();
                if (!updateRate)
                    return std::unexpected(updateRate.error().with_context("Invalid updateRate"));
                if (!is_finite(*updateRate) || *updateRate <= 0)
                    return std::unexpected(StarException("updateRate must be finite and positive"));
                float const timeStep = 1.0f / *updateRate;
                if (!is_finite(timeStep) || timeStep <= 0)
                    return std::unexpected(
                        StarException("updateRate produces an invalid time step"));
                root->timing().set_time_step(timeStep);
                root->timing().set_server_time_step(timeStep);
                auto rateLogged =
                    root->logger().info("Configured tick rate is {:4.2f}hz", *updateRate);
                if (!rateLogged)
                    return std::unexpected(std::move(rateLogged.error()));
            }

            auto created = UniverseServer::create(*root, root->to_storage_path("universe"));
            if (!created)
                return std::unexpected(std::move(created.error()));
            auto server = std::move(*created);
            server->set_listening_tcp(true);
            auto started = server->start();
            if (!started) {
                auto closed = server->close();
                if (!closed) {
                    if (auto logged =
                            root->logger()
                                .error_exception("Server cleanup after failed start also failed",
                                                 ExceptionDiagnostic(closed.error()));
                        !logged) {
                        EmergencyLog::error("Server cleanup after failed start also failed: {}",
                                            Star::exception_report(closed.error()));
                        EmergencyLog::error("Server cleanup logging failed: {}",
                                            Star::exception_report(logged.error()));
                    }
                }
                return std::unexpected(std::move(started.error()));
            }

            std::unique_ptr<ServerQueryThread> queryServer;
            std::unique_ptr<ServerRconThread> rconServer;
            auto session = [&]() -> std::expected<void, StarException> {
                auto bindAddress = [&configuration](String const& bindKey, String const& portKey)
                    -> std::expected<HostAddressWithPort, StarException> {
                    auto bind = (*configuration)->get(bindKey);
                    if (!bind)
                        return std::unexpected(std::move(bind.error()));
                    auto host = bind->to_string();
                    if (!host)
                        return std::unexpected(std::move(host.error()));
                    auto port = (*configuration)->get(portKey);
                    if (!port)
                        return std::unexpected(std::move(port.error()));
                    auto number = port->to_int();
                    if (!number)
                        return std::unexpected(std::move(number.error()));
                    if (!std::in_range<std::uint16_t>(*number))
                        return std::unexpected(
                            NetworkException::format("{} must be a port between 0 and 65535",
                                                     portKey));
                    return HostAddressWithPort::lookup(*host, static_cast<std::uint16_t>(*number));
                };

                auto start_service =
                    [&]<typename Service>(std::unique_ptr<Service>& owner, String const& enabledKey,
                                          String const& bindKey, String const& portKey)
                    -> std::expected<void, StarException> {
                    auto enabled = (*configuration)->get(enabledKey).and_then([](Json value) {
                        return value.to_bool();
                    });
                    if (!enabled)
                        return std::unexpected(std::move(enabled.error()));
                    if (!*enabled)
                        return {};
                    auto address = bindAddress(bindKey, portKey);
                    if (!address)
                        return std::unexpected(std::move(address.error()));
                    auto service = Service::create(*server, *address);
                    if (!service)
                        return std::unexpected(std::move(service.error()));
                    owner = std::move(*service);
                    return owner->start();
                };
                if (auto query = start_service(queryServer, "runQueryServer", "queryServerBind",
                                               "queryServerPort");
                    !query)
                    return query;
                if (auto rcon = start_service(rconServer, "runRconServer", "rconServerBind",
                                              "rconServerPort");
                    !rcon)
                    return rcon;

                while (server->is_running()) {
                    if (signalHandler->interrupted()) {
                        auto interruptLogged = root->logger().info("Interrupt caught!");
                        if (!interruptLogged)
                            return std::unexpected(std::move(interruptLogged.error()));
                        auto stopped = server->stop();
                        if (!stopped)
                            return std::unexpected(std::move(stopped.error()));
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                return {};
            }();

            std::optional<StarException> shutdownError;
            auto collect = [&shutdownError, &root](auto result) {
                if (!result) {
                    if (!shutdownError)
                        shutdownError = std::move(result.error());
                    else if (auto logged =
                                 root->logger().error_exception("Additional server shutdown error",
                                                                ExceptionDiagnostic(
                                                                    result.error()));
                             !logged) {
                        EmergencyLog::error("Additional server shutdown error: {}",
                                            Star::exception_report(result.error()));
                        EmergencyLog::error("Server shutdown logging failed: {}",
                                            Star::exception_report(logged.error()));
                    }
                }
            };
            if (!session) {
                collect(std::move(session));
                collect(server->stop());
            }
            collect(server->join());
            if (queryServer) {
                queryServer->stop();
                collect(queryServer->join());
            }
            if (rconServer) {
                collect(rconServer->stop());
                collect(rconServer->join());
            }
            collect(server->close());
            if (shutdownError)
                return std::unexpected(std::move(*shutdownError));
        }
        return root->logger().info("Server shutdown gracefully");
    }();
    if (!result) {
        auto logged = root->logger().error_exception("Fatal server error",
                                                     ExceptionDiagnostic(result.error()));
        if (!logged) {
            EmergencyLog::error("{}", Star::exception_report(result.error()));
            EmergencyLog::error("Fatal server error logging failed: {}",
                                Star::exception_report(logged.error()));
        }
        diagnosticReported = true;
    }
    return result;
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    bool diagnosticReported = false;
    auto result =
        nativeRuntime
            ? run_server(native_arguments(argc, argv), diagnosticReported)
            : std::expected<void, StarException>(std::unexpected(std::move(nativeRuntime.error())));
    if (!result) {
        auto text = Star::exception_summary(result.error());
        EmergencyLog::error("Fatal server error: {}",
                            diagnosticReported ? text : Star::exception_report(result.error()));
#if defined STAR_SYSTEM_WINDOWS
        auto wideText = String(std::move(text)).to_wstring();
        MessageBoxW(nullptr,
                    wideText ? wideText->c_str()
                             : L"Server startup failed; diagnostic conversion failed. See the log.",
                    L"Asterbound server error", MB_OK | MB_ICONERROR | MB_SYSTEMMODAL);
#endif
        return 1;
    }
    return 0;
}
