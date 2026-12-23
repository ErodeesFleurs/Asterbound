export module star.root_test_support;

import std;
import star.game_test;
import star.json;
import star.ordered_map;
import star.list;
import star.string_view;
import star.logging;
import star.format;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.file;
import star.lua;
import star.lua_root;
import star.random;
import star.root_lua_bindings;
import star.string;
import star.map;
import star.utility_lua_bindings;

export namespace Star::root_test_support {

[[nodiscard]] std::expected<void, StarException> write_isolation_assets(String const& overlay,
                                                                        String const& owner) {
    auto config = Json(JsonObject{{"owner", owner}}).repr();
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto writeConfig =
        File::write_file(*config, File::relative_to(overlay, "root-isolation.config"));
    if (!writeConfig)
        return std::unexpected(std::move(writeConfig.error()));
    auto tech = Json(JsonObject{{"name", "root-isolation"},
                                {"type", "Head"},
                                {"scripts", JsonArray{}},
                                {"description", owner},
                                {"shortDescription", owner},
                                {"rarity", "common"},
                                {"icon", "/interface/missing.png"}})
                    .repr();
    if (!tech)
        return std::unexpected(std::move(tech.error()));
    auto writeTech = File::write_file(*tech, File::relative_to(overlay, "root-isolation.tech"));
    if (!writeTech)
        return std::unexpected(std::move(writeTech.error()));
    auto quotedOwner = Json(owner).repr();
    if (!quotedOwner)
        return std::unexpected(std::move(quotedOwner.error()));
    return File::write_file("function isolationScriptOwner() return " + *quotedOwner + " end",
                            File::relative_to(overlay, "root-isolation.lua"));
}

[[nodiscard]] std::expected<Root::Settings, StarException>
isolation_settings(Root::Settings const& base, String const& directory, String const& owner) {
    auto overlay = File::relative_to(directory, "assets");
    auto makeOverlay = File::create_directory(overlay);
    if (!makeOverlay)
        return std::unexpected(std::move(makeOverlay.error()));
    auto writeAssets = write_isolation_assets(overlay, owner);
    if (!writeAssets)
        return std::unexpected(std::move(writeAssets.error()));
    // Keep the fixture's legal base pak and production mod sources; only the
    // test-owned overlay, runtime configuration, storage, and logs are private.
    auto settings =
        private_root_settings(base, directory, std::move(overlay), "root-isolation.config");
    // Isolate explicit reload invalidation from maintenance-thread TTL eviction
    // while loading the real pak on slower test hosts.
    settings.assetsSettings.assetTimeToLive = std::numeric_limits<float>::max();
    auto configuration = settings.defaultConfiguration.set("rootIsolationOwner", owner);
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    settings.defaultConfiguration = std::move(*configuration);
    return settings;
}

[[nodiscard]] std::expected<std::shared_ptr<LuaRoot>, StarException>
isolation_lua(Root& root, bool utilities = false) {
    auto lua = LuaRoot::create(root);
    if (!lua)
        return std::unexpected(std::move(lua.error()));
    auto callbacks = lua_bindings::make_root_callbacks(root);
    if (!callbacks)
        return std::unexpected(std::move(callbacks.error()));
    (*lua)->add_callbacks("root", *callbacks);
    if (utilities) {
        auto utilityCallbacks =
            lua_bindings::make_utility_callbacks(root.random(), root.logger(), root.log_map());
        if (!utilityCallbacks)
            return std::unexpected(std::move(utilityCallbacks.error()));
        (*lua)->add_callbacks("sb", *utilityCallbacks);
    }
    return std::move(*lua);
}

}  // namespace Star::root_test_support
