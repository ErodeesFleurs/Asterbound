#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.configuration;
import star.file;
import star.game_test;
import star.json;
import star.logging;
import star.lua;
import star.option_parser;
import star.root;
import star.root_loader;
import star.root_lua_bindings;
import star.string;

using namespace Star;

namespace {

const GameTestRegistration runtime_config_requires_path("RootLoaderTest", "RuntimeConfigRequiresPath", [](GameTest&) {
  auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, {}});
  ASSERT_TRUE(loader) << loader.error().what();
  String const arguments[] = {"-runtimeconfig"};
  auto parsed = loader->parse_options(arguments);
  ASSERT_TRUE(parsed) << parsed.error().what();
  ASSERT_EQ(parsed->errors.size(), 1u);
  EXPECT_EQ(parsed->errors.front(), "Option '-runtimeconfig' must be followed by an argument");
  EXPECT_FALSE(parsed->options.switches.contains("runtimeconfig"));
});

const GameTestRegistration runtime_config_override("RootLoaderTest", "RuntimeConfigOverridePersistsAndReloadsHeadRotation",
    [](GameTest& fixture) {
  auto directory = File::temporary_directory(fixture.root().random());
  ASSERT_TRUE(directory) << directory.error().what();
  auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
  auto storage = File::relative_to(*directory, "storage");
  auto boot = File::relative_to(*directory, "sbinit.config");
  auto boot_config = Json(JsonObject{{"storageDirectory", storage}, {"includeUGC", false}}).print_json();
  ASSERT_TRUE(boot_config) << boot_config.error().what();
  ASSERT_TRUE(File::write_file(*boot_config, boot));

  String const default_file = "default.config";
  auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, true, default_file});
  ASSERT_TRUE(loader) << loader.error().what();
  String const default_arguments[] = {"-bootconfig", boot};
  auto defaults = loader->parse_or_die(default_arguments);
  ASSERT_TRUE(defaults) << defaults.error().what();
  EXPECT_EQ(defaults->first.runtimeConfigFile, default_file);

  String const override_file = "custom profile.config";
  String const arguments[] = {"-bootconfig", boot, "-runtimeconfig", override_file};
  auto initialized = loader->init_or_die(arguments);
  ASSERT_TRUE(initialized) << initialized.error().what();
  auto selected = initialized->second.first_parameter("runtimeconfig");
  ASSERT_TRUE(selected);
  EXPECT_EQ(selected->get(), override_file);
  auto& root = *initialized->first;
  String const key = "humanoidHeadRotation";

  EXPECT_EQ(root.humanoid_head_rotation_enabled(), true); // Missing.
  auto current = root.configuration();
  ASSERT_TRUE(current) << current.error().what();
  ASSERT_TRUE((*current)->set(key, false));
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
  ASSERT_TRUE(root.reload());

  auto path = File::relative_to(storage, override_file);
  auto contents = File::read_file_string(path);
  ASSERT_TRUE(contents) << contents.error().what();
  auto saved = Json::parse_json(*contents);
  ASSERT_TRUE(saved) << saved.error().what();
  EXPECT_EQ(saved->get_bool(key), false);
  EXPECT_EQ(File::is_regular_file(File::relative_to(storage, default_file)), false);
  auto original = root.configuration();
  ASSERT_TRUE(original) << original.error().what();
  ASSERT_NE(*current, *original);
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);

  auto replacement = saved->set(key, Json()); // Explicit null on disk, not an in-memory erase.
  ASSERT_TRUE(replacement) << replacement.error().what();
  auto encoded = replacement->print_json();
  ASSERT_TRUE(encoded) << encoded.error().what();
  ASSERT_TRUE(File::overwrite_file_with_rename(*encoded, path));
  ASSERT_TRUE(root.reload());
  auto reloaded = root.configuration();
  ASSERT_TRUE(reloaded) << reloaded.error().what();
  ASSERT_NE(*original, *reloaded);
  EXPECT_EQ((*original)->humanoid_head_rotation_enabled(), false);
  EXPECT_EQ((*reloaded)->get(key, Json(false)), Json());
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);

  auto engine = LuaEngine::create();
  ASSERT_TRUE(engine) << engine.error().what();
  auto lua = (*engine)->create_context();
  ASSERT_TRUE(lua) << lua.error().what();
  auto callbacks = LuaBindings::makeRootCallbacks(root);
  ASSERT_TRUE(callbacks) << callbacks.error().what();
  ASSERT_TRUE(lua->set_callbacks("root", *callbacks));
  ASSERT_TRUE(lua->eval<void>("root.setConfiguration('humanoidHeadRotation', false)"));
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
  ASSERT_TRUE(lua->eval<void>("root.setConfigurationPath('humanoidHeadRotation', 'invalid')"));
  auto invalid = root.humanoid_head_rotation_enabled();
  ASSERT_FALSE(invalid);
  EXPECT_TRUE(invalid.error().is<JsonException>());

  std::array const keys{std::cref(key)};
  ASSERT_TRUE((*reloaded)->set_object_path(keys, false));
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), false);
  ASSERT_TRUE(lua->eval<void>("root.setConfigurationPath('humanoidHeadRotation', nil)"));
  EXPECT_EQ(root.humanoid_head_rotation_enabled(), true);
});

}
