#include <cstdio>
import star.json;
import star.output_proxy;
import star.native_runtime;
import star.file;
import star.xx_hash;
import star.ordered_map;
import star.rect;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.string;
import star.ordered_set;
import star.format;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.lru_cache;
import star.perlin;
import star.id_map;
import star.set;
import star.casting;
import star.strong_typedef;
import star.image;
import star.rpc_promise;
import star.worker_pool;

import std;
import star.sector_array_2d;
import star.net_compatibility;
import star.btree;
import star.data_stream_devices;
import star.btree_database;
import star.map;

import star.lua_root;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.option_parser;
import star.version_option_parser;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.root_loader;
import star.world_layout;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.item_descriptor;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_damage;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.sky_parameters;
import star.world_template;
import star.tile_sector_array;
import star.tile_modification;
import star.world;
import star.liquid_types;
import star.collision_generator;
import star.world_tiles;
import star.chat_types;
import star.uuid;
import star.warping;
import star.wiring;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.cellular_light_array;
import star.cellular_lighting;
import star.cellular_liquid;
import star.world_structure;
import star.lua_components;
import star.drawable;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.world_render_data;
import star.world_client_state;
import star.interpolation_tracker;
import star.spawn_type_database;
import star.spawner;
import star.world_server;

import star.celestial_database;

import star.numeric_option;
using namespace Star;

[[nodiscard]]
static std::expected<void, StarException> run(std::span<String const> argv) {
    auto loader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
    if (!loader)
        return std::unexpected(std::move(loader.error()));
    auto& root_loader = *loader;
    auto coordinate_parameter =
        root_loader.add_parameter("coordinate", "coordinate", OptionParser::Optional,
                                  "world coordinate to test");
    if (!coordinate_parameter)
        return std::unexpected(std::move(coordinate_parameter.error()));
    auto regions_parameter =
        root_loader.add_parameter("regions", "regions", OptionParser::Optional,
                                  "number of regions to generate, default 1000");
    if (!regions_parameter)
        return std::unexpected(std::move(regions_parameter.error()));
    auto region_size_parameter =
        root_loader.add_parameter("regionsize", "size", OptionParser::Optional,
                                  "width / height of each generation region, default 10");
    if (!region_size_parameter)
        return std::unexpected(std::move(region_size_parameter.error()));
    auto report_parameter =
        root_loader
            .add_parameter("reportevery", "report regions", OptionParser::Optional,
                           "number of generation regions before each progress report, default 20");
    if (!report_parameter)
        return std::unexpected(std::move(report_parameter.error()));

    auto initialized = root_loader.command_init_or_die(argv);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto& [root, options] = *initialized;

    if (auto written = Star::print("Fully loading root..."); !written)
        return std::unexpected(std::move(written.error()));
    auto loaded = root->fully_load();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto written = Star::print(" done\n"); !written)
        return std::unexpected(std::move(written.error()));

    auto celestial_database = CelestialMasterDatabase::create(*root);
    if (!celestial_database)
        return std::unexpected(std::move(celestial_database.error()));

    CelestialCoordinate coordinate;
    if (auto coordinate_text = options.first_parameter("coordinate")) {
        auto parsed = CelestialCoordinate::create(Json(coordinate_text->get()));
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        coordinate = std::move(*parsed);
    } else {
        auto found =
            (*celestial_database)
                ->find_random_world(100, 50,
                                    [&](CelestialCoordinate const& coord)
                                        -> std::expected<bool, StarException> {
                                        auto parameters = (*celestial_database)->parameters(coord);
                                        if (!parameters)
                                            return std::unexpected(std::move(parameters.error()));
                                        return *parameters && (**parameters).is_visitable();
                                    });
        if (!found)
            return std::unexpected(std::move(found.error()));
        if (!*found)
            return std::unexpected(StarException("Could not find world to generate, try again"));
        coordinate = **found;
    }

    auto regions_to_generate =
        numeric_option(options, "regions", 1000u, EmptyParameterList::Reject);
    if (!regions_to_generate)
        return std::unexpected(std::move(regions_to_generate.error()));
    auto region_size = numeric_option(options, "regionsize", 10u, EmptyParameterList::Reject);
    if (!region_size)
        return std::unexpected(std::move(region_size.error()));
    auto report_every = numeric_option(options, "reportevery", 20u, EmptyParameterList::Reject);
    if (!report_every)
        return std::unexpected(std::move(report_every.error()));

    if (auto written = Star::print("testing generation on coordinate {}\n", coordinate); !written)
        return std::unexpected(std::move(written.error()));

    auto worldParameters = (*celestial_database)->parameters(coordinate);
    if (!worldParameters)
        return std::unexpected(std::move(worldParameters.error()));
    if (!*worldParameters)
        return std::unexpected(StarException("Could not find world to generate, try again"));
    auto createdTemplate = WorldTemplate::create(*root, (**worldParameters).visitable_parameters(),
                                                 SkyParameters(), (**worldParameters).seed());
    if (!createdTemplate)
        return std::unexpected(std::move(createdTemplate.error()));
    auto worldTemplate = std::move(*createdTemplate);

    auto rand = RandomSource(worldTemplate->world_seed());

    auto storage = File::ephemeral_file(root->random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto server = WorldServer::create(*root, std::move(worldTemplate), *storage);
    if (!server)
        return std::unexpected(std::move(server.error()));
    auto& worldServer = **server;
    Vec2U worldSize = worldServer.geometry().size();

    auto start = std::chrono::steady_clock::now();
    auto lastReport = std::chrono::steady_clock::now();

    if (auto written =
            Star::print("Starting world generation for {} regions\n", *regions_to_generate);
        !written)
        return std::unexpected(std::move(written.error()));

    for (unsigned i = 0; i < *regions_to_generate; ++i) {
        if (i != 0 && i % *report_every == 0) {
            float gps = *report_every /
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - lastReport)
                            .count();
            lastReport = std::chrono::steady_clock::now();
            if (auto written = Star::print("[{}] {}s | Generatons Per Second: {}\n", i,
                                           std::chrono::duration<double>(
                                               std::chrono::steady_clock::now() - start)
                                               .count(),
                                           gps);
                !written)
                return std::unexpected(std::move(written.error()));
        }

        auto x = rand.uniform_int(0, worldSize[0]);
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = rand.uniform_int(0, worldSize[1]);
        if (!y)
            return std::unexpected(std::move(y.error()));
        RectI region = RectI::with_center(Vec2I(*x, *y), Vec2I::filled(*region_size));
        auto generated = worldServer.generate_region(region);
        if (!generated)
            return std::unexpected(std::move(generated.error()));
    }

    if (auto written = Star::
            print("Finished generating {} regions with size {}x{} in world '{}' in {} seconds",
                  *regions_to_generate, *region_size, *region_size, coordinate,
                  std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        !written)
        return std::unexpected(std::move(written.error()));
    return worldServer.close();
}

int main(int argc, char** argv) {
    auto runtime = NativeRuntime::create();
    auto result =
        runtime ? run(native_arguments(argc, argv)) : std::unexpected(std::move(runtime.error()));
    if (!result) {
        if (auto written =
                Star::print(*stderr, "Exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return 0;
}
