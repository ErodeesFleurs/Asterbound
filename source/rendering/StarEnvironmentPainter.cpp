import std;
import star.json;
import star.format;
import star.json_extra;
import star.id_map;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.vector;
import star.bi_map;
import star.image;
import star.poly;
import star.game_types;
import star.string;
import star.asset_path;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.listener;
import star.perlin;
import star.random_point;
import star.lexical_cast;
import star.time;
import star.logging;
import star.math_common;
import star.set;
import star.worker_pool;

import star.sector_array_2d;

import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.collision_block;
import star.liquid_types;
import star.tile_sector_array;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.drawable;
import star.entity_rendering_types;
import star.sky_types;
import star.celestial_coordinate;
import star.sky_parameters;
import star.sky_render_data;
import star.animation;
import star.particle;
import star.weather_types;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.ref_ptr;
import star.renderer;
import star.asset_texture_group;
import star.environment_painter;
import star.root;

import star.world_camera;

import star.static_random;
import star.matrix3;
namespace Star {

float const EnvironmentPainter::sunrise_time = 0.072f;
float const EnvironmentPainter::sunset_time = 0.42f;
float const EnvironmentPainter::sun_fade_rate = 0.07f;
float const EnvironmentPainter::max_fade = 0.3f;
float const EnvironmentPainter::ray_perlin_frequency =
    0.005f;  // Arbitrary, part of using the Perlin as a PRNG
float const EnvironmentPainter::ray_perlin_amplitude = 2;
int const EnvironmentPainter::ray_count = 60;
float const EnvironmentPainter::ray_min_width = 0.8f;          // % of its sector
float const EnvironmentPainter::ray_width_variance = 5.0265f;  // % of its sector
float const EnvironmentPainter::ray_angle_variance = 6.2832f;  // Radians
float const EnvironmentPainter::sun_radius = 50;
float const EnvironmentPainter::ray_color_dependence_level = 3.0f;
float const EnvironmentPainter::ray_color_dependence_scale = 0.00625f;
float const EnvironmentPainter::ray_unscaled_alpha_variance = 2.0943f;
float const EnvironmentPainter::ray_min_unscaled_alpha = 1;
Vec3B const EnvironmentPainter::ray_color = Vec3B(255, 255, 200);

EnvironmentPainter::EnvironmentPainter(ConstructionKey, Root& root,
                                       std::shared_ptr<Renderer> renderer, PerlinF&& ray_perlin)
    : m_root(root),
      m_renderer(std::move(renderer)),
      m_timer(0),
      m_ray_perlin(std::move(ray_perlin)) {}

std::expected<std::shared_ptr<EnvironmentPainter>, StarException>
EnvironmentPainter::create(Root& root, std::shared_ptr<Renderer> renderer) {
    auto texture_group = renderer->createTextureGroup(TextureGroupSize::Large);
    if (!texture_group)
        return std::unexpected(std::move(texture_group.error()));
    auto ray_perlin =
        PerlinF::create(PerlinType::Perlin, 1, ray_perlin_frequency, ray_perlin_amplitude, 0, 2, 2,
                        root.presentationRandom().next_u64());
    if (!ray_perlin)
        return std::unexpected(std::move(ray_perlin.error()));
    auto painter =
        std::make_shared<EnvironmentPainter>(ConstructionKey{}, root, std::move(renderer),
                                             std::move(*ray_perlin));
    painter->m_texture_group = std::make_shared<AssetTextureGroup>(root, std::move(*texture_group));
    return painter;
}

void EnvironmentPainter::update(float dt) {
    // Allows the rays to change alpha with time.
    m_timer += dt;
    m_timer = std::fmod(m_timer, std::numbers::pi * 100000.0);
}

std::expected<void, StarException> EnvironmentPainter::render_stars(float pixel_ratio,
                                                                    Vec2F const& screen_size,
                                                                    SkyRenderData const& sky) {
    bool hyper = sky.type == SkyType::Warp;
    if (m_star_field &&
        (m_star_field->definition != sky.definition || m_star_field->hyper != hyper))
        m_star_field.reset();

    float night_alpha = 1.0f - std::min(sky.day_level, sky.sky_alpha);
    if (night_alpha <= 0.0f || !sky.definition || !sky.definition->settings ||
        !sky.definition->star_frames)
        return {};
    if (!is_finite(sky.epoch_time))
        return std::unexpected(SkyException("Star epoch must be finite"));

    if (!m_star_field) {
        if (auto prepared = prepare_star_field(sky); !prepared)
            return std::unexpected(std::move(prepared.error()));
        if (!m_star_field)
            return {};
    }
    auto& stars = *m_star_field;
    std::size_t frame_count = sky.definition->star_frames;
    if (!stars.textures_ready) {
        bool ready = true;
        std::size_t index = 0;
        for (auto const& type : sky.star_types()) {
            for (std::size_t frame = 0; frame < frame_count; ++frame, ++index) {
                auto& slot = stars.textures[index];
                if (!slot) {
                    auto texture =
                        m_texture_group->loadTexture(type + ":" + Star::to_string(frame));
                    if (!texture)
                        return std::unexpected(std::move(texture.error()));
                    slot = std::move(*texture);
                    ready &= bool(slot);
                }
            }
        }
        stars.textures_ready = ready;
    }

    Vec4B color(255, 255, 255, 255 * night_alpha);
    Vec2F view_size = screen_size / pixel_ratio;
    Vec2F view_center = view_size / 2;
    Vec2F view_min = sky.star_offset - view_center;
    PolyF field = PolyF(RectF::with_size(view_min, view_size).padded(stars.screen_buffer));
    field.rotate(-sky.star_rotation, sky.star_offset);

    Mat3F transform = Mat3F::identity();
    transform.translate(-view_min);
    transform.rotate(sky.star_rotation, view_center);

    auto points =
        stars.generator
            .generate(field, [&](RandomSource& rand) -> std::expected<StarPoint, StarException> {
                std::size_t row = rand.next_u32() % stars.type_count * frame_count;
                auto frame = rand.next_u32() % frame_count;
                auto twinkle = rand.uniform_float(stars.twinkle_min, stars.twinkle_max);
                if (!twinkle)
                    return std::unexpected(std::move(twinkle.error()));
                return StarPoint(row, frame + *twinkle);
            });
    if (!points)
        return std::unexpected(std::move(points.error()));

    RectF view_rect = RectF::with_size(Vec2F(), view_size).padded(stars.screen_buffer);
    auto& primitives = m_renderer->immediatePrimitives();
    constexpr double frame_limit = double(std::numeric_limits<std::size_t>::max() / 2 + 1) * 2;
    for (auto const& [point, star] : *points) {
        Vec2F screen_pos = transform.transform_point(point);
        if (!view_rect.contains(screen_pos))
            continue;
        double phase = sky.epoch_time + star.second;
        std::size_t frame;
        if (phase > -1.0 && phase < frame_limit) {
            // Keep legacy truncation followed by integer modulo in its defined domain.
            frame = static_cast<std::size_t>(phase) % frame_count;
        } else {
            // Reduce before narrowing when absolute time is outside that domain.
            double wrapped = std::fmod(std::trunc(phase), double(frame_count));
            auto magnitude = static_cast<std::size_t>(std::abs(wrapped));
            frame = wrapped < 0 && magnitude != 0 ? frame_count - magnitude : magnitude;
        }
        if (auto const& texture = stars.textures[star.first + frame])
            primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture,
                                    screen_pos * pixel_ratio - Vec2F(texture->size()) / 2, 1.0,
                                    color, 0.0f);
    }
    return m_renderer->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_debris_fields(float pixel_ratio, Vec2F const& screen_size,
                                         SkyRenderData const& sky) {
    // Debris is independent of the star pass, which may skip setup at full daylight.
    if (m_debris_cache && m_debris_cache->definition != sky.definition)
        m_debris_cache.reset();
    if (!sky.definition || !sky.definition->settings)
        return {};
    if (!m_debris_cache) {
        if (auto prepared = prepare_debris_cache(sky); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    auto& cache = *m_debris_cache;
    if (cache.allowed_types && !cache.allowed_types->test(std::to_underlying(sky.type)))
        return {};
    if (!cache.unparsed_fields.empty()) {
        if (auto prepared = prepare_debris_fields(cache); !prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    if (cache.fields.empty())
        return {};
    if (!is_finite(sky.epoch_time))
        return std::unexpected(SkyException("Debris epoch must be finite"));

    Vec2F view_size = screen_size / pixel_ratio;
    Vec2F view_center = view_size / 2;
    Vec2D view_min = Vec2D(sky.star_offset - view_center);
    Mat3F rotation = Mat3F::rotation(sky.star_rotation, view_center);
    for (auto& field : cache.fields) {
        if (!field.screen_buffer) {
            if (auto loaded = load_debris_textures(field); !loaded)
                return std::unexpected(std::move(loaded.error()));
            if (!field.screen_buffer)
                continue;
        }
        Vec2D position_offset = view_min + field.offset_velocity * sky.epoch_time;
        PolyD area =
            PolyD(RectD::with_size(position_offset, Vec2D(view_size)).padded(*field.screen_buffer));
        auto points =
            field.generator
                .generate(area,
                          [&](RandomSource& rand) -> std::expected<DebrisPoint, StarException> {
                              if (field.options.empty())
                                  return std::unexpected(
                                      SkyException("Cannot sample an empty debris image list"));
                              // Match sample_ref's inclusive index draw before drawing angular velocity.
                              auto index = static_cast<std::size_t>(
                                  rand.uniform_uint(field.options.size() - 1));
                              auto angular_velocity = rand.uniform_float(field.angular_range[0],
                                                                         field.angular_range[1]);
                              if (!angular_velocity)
                                  return std::unexpected(std::move(angular_velocity.error()));
                              return DebrisPoint(index, *angular_velocity);
                          });
        if (!points)
            return std::unexpected(std::move(points.error()));
        for (auto const& [point, debris] : *points) {
            Vec2F position = rotation.transform_point(Vec2F(point - position_offset));
            double phase = Constants::degrees_to_radians * debris.second * sky.epoch_time;
            if (!is_finite(phase))
                return std::unexpected(SkyException("Debris rotation overflow"));
            float angle = std::fmod(phase, std::numbers::pi * 2) + sky.star_rotation;
            draw_orbiter_quad(field.options[debris.first].texture, position * pixel_ratio, 1.0f,
                              pixel_ratio, angle, 1.0f);
        }
    }
    return m_renderer->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_back_orbiters(float pixel_ratio, Vec2F const& screen_size,
                                         SkyRenderData const& sky) {
    auto orbiters = sky.back_orbiters(screen_size / pixel_ratio);
    if (!orbiters)
        return std::unexpected(std::move(orbiters.error()));
    for (auto const& orbiter : *orbiters) {
        if (auto result = draw_orbiter(pixel_ratio, screen_size, sky, orbiter); !result)
            return std::unexpected(std::move(result.error()));
    }
    return m_renderer->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_planet_horizon(float pixel_ratio, Vec2F const& screen_size,
                                          SkyRenderData const& sky) {
    auto horizon = sky.world_horizon(screen_size / pixel_ratio);
    if (!horizon)
        return std::unexpected(std::move(horizon.error()));
    auto const& planet_horizon = *horizon;
    if (planet_horizon.empty())
        return {};

    // Can't bail sooner, need to queue all textures
    bool all_loaded = true;
    for (auto const& layer : planet_horizon.layers()) {
        auto left = m_texture_group->tryTexture(layer.first);
        if (!left)
            return std::unexpected(std::move(left.error()));
        auto right = m_texture_group->tryTexture(layer.second);
        if (!right)
            return std::unexpected(std::move(right.error()));
        if (!*left || !*right)
            all_loaded = false;
    }

    if (!all_loaded)
        return {};

    float planet_pixel_ratio = pixel_ratio * planet_horizon.scale;
    Vec2F center = planet_horizon.center * pixel_ratio;

    auto& primitives = m_renderer->immediatePrimitives();
    auto draw_horizon_half = [&](TexturePtr texture, bool left_half) {
        Vec2F texture_size(texture->size());
        Vec2F layer_position = center;
        if (left_half)
            layer_position[0] -= texture_size[0] * planet_pixel_ratio;
        auto rect = RectF::with_size(layer_position, texture_size * planet_pixel_ratio);
        PolyF image = PolyF(rect);
        image.rotate(planet_horizon.rotation, center);

        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture), image[0],
                                Vec2F(0, 0), image[1], Vec2F(texture_size[0], 0), image[2],
                                Vec2F(texture_size[0], texture_size[1]), image[3],
                                Vec2F(0, texture_size[1]), Vec4B::filled(255), 0.0f);
    };

    for (auto const& layer : planet_horizon.layers()) {
        auto left = m_texture_group->loadTexture(layer.first);
        if (!left)
            return std::unexpected(std::move(left.error()));
        auto right = m_texture_group->loadTexture(layer.second);
        if (!right)
            return std::unexpected(std::move(right.error()));
        draw_horizon_half(std::move(*left), true);
        draw_horizon_half(std::move(*right), false);
    }

    return m_renderer->flush();
}

std::expected<void, StarException>
EnvironmentPainter::render_front_orbiters(float pixel_ratio, Vec2F const& screen_size,
                                          SkyRenderData const& sky) {
    auto orbiters = sky.front_orbiters(screen_size / pixel_ratio);
    if (!orbiters)
        return std::unexpected(std::move(orbiters.error()));
    for (auto const& orbiter : *orbiters) {
        if (auto result = draw_orbiter(pixel_ratio, screen_size, sky, orbiter); !result)
            return std::unexpected(std::move(result.error()));
    }
    return m_renderer->flush();
}

std::expected<void, StarException> EnvironmentPainter::render_sky(Vec2F const& screen_size,
                                                                  SkyRenderData const& sky) {
    auto& primitives = m_renderer->immediatePrimitives();
    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                            RenderVertex{Vec2F(0, 0), Vec2F(), sky.bottom_rect_color.to_rgba(),
                                         0.0f},
                            RenderVertex{Vec2F(screen_size[0], 0), Vec2F(),
                                         sky.bottom_rect_color.to_rgba(), 0.0f},
                            RenderVertex{screen_size, Vec2F(), sky.top_rect_color.to_rgba(), 0.0f},
                            RenderVertex{Vec2F(0, screen_size[1]), Vec2F(),
                                         sky.top_rect_color.to_rgba(), 0.0f});

    // Flash overlay for Interstellar travel
    Vec4B flash_color = sky.flash_color.to_rgba();
    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), RectF(Vec2F(), screen_size),
                            flash_color, 0.0f);

    return m_renderer->flush();
}

// TODO: Fix this to work with decimal zoom levels. Currently, the clouds shake rapidly when interpolating between zoom levels.
std::expected<void, StarException>
EnvironmentPainter::render_parallax_layers(Vec2F world_position, WorldCamera const& camera,
                                           std::span<ParallaxLayerSample const> layers,
                                           SkyRenderData const& sky) {
    auto& primitives = m_renderer->immediatePrimitives();
    auto pixel_ratio = camera.pixelRatio();
    auto screen_size = camera.screenSize();
    SmallList<TexturePtr, 4> textures;
    auto first_rejected_row = [](std::int64_t begin, std::int64_t end,
                                 std::predicate<std::int64_t> auto before) {
        while (begin < end) {
            auto middle = std::midpoint(begin, end);
            if (before(middle))
                begin = middle + 1;
            else
                end = middle;
        }
        return begin;
    };

    for (auto const& sample : layers) {
        if (sample.alpha == 0 || !is_finite(sample.alpha))
            continue;
        auto const& layer = sample.layer.get();

        auto first_texture = layer.textures.first();
        if (!first_texture)
            return std::unexpected(std::move(first_texture.error()));
        AssetPath first_path = first_texture->get();
        first_path.directives += layer.directives;
        bool animated = layer.frame_number > 1;
        if (animated)
            first_path.sub_path.emplace("0");
        // Frame zero determines tiling geometry regardless of the displayed frame.
        auto sizing_texture = m_texture_group->loadTexture(first_path);
        if (!sizing_texture)
            return std::unexpected(std::move(sizing_texture.error()));
        Vec2F texture_size((*sizing_texture)->size());
        Vec2F tile_size = texture_size * pixel_ratio;

        Vec2F pixel_offset = sample.parallax_offset * pixel_ratio;
        for (auto axis : {0u, 1u}) {
            if (sample.speed[axis] != 0) {
                double drift = std::fmod(double(sample.speed[axis]) *
                                             (sky.epoch_time / double(sky.day_length)),
                                         double(texture_size[axis]));
                pixel_offset[axis] =
                    std::fmod(pixel_offset[axis] + drift * pixel_ratio, tile_size[axis]);
            }
        }

        // Parallax space is a grid in which each cell is one image.
        Vec2F camera_center = world_position - Vec2F(0.0f, layer.vertical_origin);
        camera_center = Vec2F((((camera_center[0] / tile_size[0]) * tile_pixels) * pixel_ratio) /
                                  layer.parallax_value[0],
                              (((camera_center[1] / tile_size[1]) * tile_pixels) * pixel_ratio) /
                                  layer.parallax_value[1]);
        float screen_width = screen_size[0] / tile_size[0];
        float screen_height = screen_size[1] / tile_size[1];
        float screen_left = camera_center[0] - screen_width / 2.0;
        float screen_bottom = camera_center[1] - screen_height / 2.0;
        Vec2F screen_offset = pixel_offset.piecewise_divide(tile_size);

        float left = std::floor(screen_left + screen_offset[0]);
        float bottom = std::floor(screen_bottom + screen_offset[1]);
        float right = std::ceil(screen_left + screen_width + screen_offset[0]);
        float top = std::ceil(screen_bottom + screen_height + screen_offset[1]);
        auto valid_tile_index = [](float index) {
            return double(index) >= std::numeric_limits<std::int32_t>::min() &&
                   double(index) <= std::numeric_limits<std::int32_t>::max();
        };
        auto finite_bounds = classify_finite(left, bottom, right, top);
        if (!std::ranges::all_of(finite_bounds, std::identity{}) || !valid_tile_index(left) ||
            !valid_tile_index(bottom) || !valid_tile_index(right) || !valid_tile_index(top))
            continue;

        // Keep the original screen-relative anchor while narrowing the submitted
        // range. Widen before subtracting indices or advancing past an endpoint.
        auto screen_x = static_cast<std::int64_t>(left);
        auto screen_y = static_cast<std::int64_t>(bottom);
        auto min_x = screen_x;
        auto min_y = screen_y;
        auto max_x = static_cast<std::int64_t>(right);
        auto max_y = static_cast<std::int64_t>(top);
        if (!layer.repeat[0]) {
            min_x = std::max(min_x, std::int64_t{0});
            max_x = std::min(max_x, std::int64_t{0});
        }
        if (!layer.repeat[1]) {
            min_y = std::max(min_y, std::int64_t{0});
            max_y = std::min(max_y, std::int64_t{0});
        }
        float tile_limit_top = top;
        if (layer.tile_limit_top)
            tile_limit_top = (sample.parallax_offset[1] - *layer.tile_limit_top) / texture_size[1];
        float tile_limit_bottom = bottom;
        if (layer.tile_limit_bottom)
            tile_limit_bottom =
                (sample.parallax_offset[1] - *layer.tile_limit_bottom) / texture_size[1];

        auto finite_limits = classify_finite(tile_limit_top, tile_limit_bottom);
        if (!finite_limits[0] || !finite_limits[1] || min_x > max_x || min_y > max_y)
            continue;
        // Keep the legacy float comparisons, including at large indices where
        // consecutive integers round to the same float.
        if (float(min_y + 1) < tile_limit_bottom)
            min_y = first_rejected_row(min_y, max_y + 1, [&](std::int64_t y) {
                return float(y + 1) < tile_limit_bottom;
            });
        if (float(max_y) > tile_limit_top)
            max_y = first_rejected_row(min_y, max_y + 1,
                                       [&](std::int64_t y) { return float(y) <= tile_limit_top; }) -
                    1;
        if (min_y > max_y)
            continue;

        auto frame = animated ? layer.animation_frame(sky.epoch_time) : 0u;
        String frame_name;
        if (animated)
            frame_name = Star::to_string(frame);
        textures.clear();
        for (auto source = layer.textures.begin(); source != layer.textures.end(); ++source) {
            bool first = source == layer.textures.begin();
            if (first && !frame) {
                textures.emplace_back(std::move(*sizing_texture));
                continue;
            }
            AssetPath path = first ? std::move(first_path) : AssetPath(*source);
            if (!first)
                path.directives += layer.directives;
            if (animated)
                path.sub_path.emplace(frame_name);
            auto texture = m_texture_group->tryTexture(path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            // Do not pin a missing texture: the next presentation retries it.
            if (*texture)
                textures.emplace_back(std::move(*texture));
        }
        if (textures.empty())
            continue;

        auto alpha =
            static_cast<std::uint8_t>(std::floor(255 * std::clamp(sample.alpha, 0.0f, 1.0f)));
        Vec4B color(layer.unlit || layer.light_mapped ? Vec3B(255, 255, 255)
                                                      : sky.environment_light.to_rgb(),
                    alpha);
        float light_multiplier = !layer.unlit && layer.light_mapped ? 1.0f : 0.0f;
        // Keep the shipped floating-point grouping at seams: X adds the grid
        // displacement before scaling; Y offsets the pixel-space row origin.
        float grid_left = float(screen_x) - screen_left;
        float pixel_bottom = (float(screen_y) - screen_bottom) * tile_size[1] - pixel_offset[1];

        // Submission order matters for translucent textures: row, column, then
        // source texture. Vertical geometry and UVs do not vary within a row.
        for (auto y = min_y; y <= max_y; ++y) {
            float row_origin = pixel_bottom;
            RectF sub_image = RectF::with_size(Vec2F(), texture_size);
            if (tile_limit_top != top && float(y + 1) > tile_limit_top)
                sub_image.set_y_min(texture_size[1] * (1.0f - fractional_part(tile_limit_top)));
            if (tile_limit_bottom != bottom && float(y) < tile_limit_bottom)
                row_origin += fractional_part(tile_limit_bottom) * tile_size[1];
            float row_bottom = row_origin + (y - screen_y) * tile_size[1];
            auto draw_size = sub_image.size() * pixel_ratio;

            for (auto x = min_x; x <= max_x; ++x) {
                float tile_left = (grid_left + (x - screen_x)) * tile_size[0] - pixel_offset[0];
                auto draw_rect = RectF::with_size(Vec2F(tile_left, row_bottom), draw_size);
                RenderVertex bottom_left{draw_rect.min(), sub_image.min(), color, light_multiplier};
                RenderVertex bottom_right{{draw_rect.x_max(), draw_rect.y_min()},
                                          {sub_image.x_max(), sub_image.y_min()},
                                          color,
                                          light_multiplier};
                RenderVertex top_right{draw_rect.max(), sub_image.max(), color, light_multiplier};
                RenderVertex top_left{{draw_rect.x_min(), draw_rect.y_max()},
                                      {sub_image.x_min(), sub_image.y_max()},
                                      color,
                                      light_multiplier};
                for (auto const& texture : textures)
                    primitives.emplace_back(std::in_place_type_t<RenderQuad>(), texture,
                                            bottom_left, bottom_right, top_right, top_left);
            }
        }
    }

    return m_renderer->flush();
}

void EnvironmentPainter::cleanup(std::int64_t texture_timeout) {
    if (m_texture_group->cleanup(texture_timeout)) {
        m_star_field.reset();
        m_debris_cache.reset();
    }
}

std::expected<void, StarException> EnvironmentPainter::draw_rays(float pixel_ratio,
                                                                 SkyRenderData const& sky,
                                                                 Vec2F start, float length,
                                                                 double time, float alpha) {
    // All magic constants are either 2PI or arbitrary to allow the Perlin to act
    // as a PRNG.
    float sector_width = 2 * std::numbers::pi / ray_count;  // Radians
    Vec3B color = sky.top_rect_color.to_rgb();
    std::optional<RayStyle> style;

    for (int i = 0; i < ray_count; i++) {
        auto width_noise = m_ray_perlin.get(i * 25);
        if (!width_noise)
            return std::unexpected(std::move(width_noise.error()));
        auto angle_noise = m_ray_perlin.get(i * 314);
        if (!angle_noise)
            return std::unexpected(std::move(angle_noise.error()));
        if (!style) {
            // Prepare once, after the first bounds/noise checks to retain error order.
            float current_time = sky.time_of_day / sky.day_length;
            float time_since_sun_event = std::min(std::abs(current_time - sunrise_time),
                                                  std::abs(current_time - sunset_time));
            float percent_faded =
                max_fade *
                (1.0f - std::min(1.0f, std::pow(time_since_sun_event / sun_fade_rate, 2.0f)));
            color = (Vec3B)((Vec3F)color * (1 - percent_faded) +
                            (Vec3F)sky.main_sky_color.to_rgb() * percent_faded);
            float intensity = std::pow((color[0] + color[1]) * ray_color_dependence_scale,
                                       ray_color_dependence_level);
            auto const& definition = *sky.definition;
            auto dynamic_image = definition.settings.query_bool("sun.dynamicImage.enabled", false);
            if (!dynamic_image)
                return std::unexpected(std::move(dynamic_image.error()));
            auto ray_color_json =
                definition.settings.query("sun.rayColor",
                                          JsonArray{ray_color[0], ray_color[1], ray_color[2]});
            if (!ray_color_json)
                return std::unexpected(std::move(ray_color_json.error()));
            if (*dynamic_image && !definition.parameters.sun_type.empty()) {
                auto dynamic_color = definition.settings.query("sun.dynamicImage.rayColors." +
                                                                   definition.parameters.sun_type,
                                                               *ray_color_json);
                if (!dynamic_color)
                    return std::unexpected(std::move(dynamic_color.error()));
                ray_color_json = std::move(dynamic_color);
            }
            auto ray_color_result = json_to_vec3b(*ray_color_json);
            if (!ray_color_result)
                return std::unexpected(std::move(ray_color_result.error()));
            auto scale = definition.settings.query_float("sun.scale", 1.0f);
            if (!scale)
                return std::unexpected(std::move(scale.error()));
            style.emplace(RayStyle{*ray_color_result, intensity, *scale});
        }
        auto result =
            draw_ray(pixel_ratio, start,
                     sector_width * (std::abs(*width_noise) * ray_width_variance + ray_min_width),
                     length, i * sector_width + *angle_noise * ray_angle_variance, time, *style,
                     alpha);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return m_renderer->flush();
}

std::expected<void, StarException>
EnvironmentPainter::draw_ray(float pixel_ratio, Vec2F start, float width, float length, float angle,
                             double time, RayStyle const& style, float alpha) {
    auto first_noise = m_ray_perlin.get(angle * 896 + time * 30);
    if (!first_noise)
        return std::unexpected(std::move(first_noise.error()));
    auto second_noise = m_ray_perlin.get(angle * 626 + time * 30);
    if (!second_noise)
        return std::unexpected(std::move(second_noise.error()));
    m_renderer->immediatePrimitives()
        .emplace_back(std::in_place_type_t<RenderQuad>(), TexturePtr(),
                      RenderVertex{start + Vec2F(std::cos(angle + width), std::sin(angle + width)) *
                                               length,
                                   {},
                                   Vec4B(style.color, 0),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle + width), std::sin(angle + width)) *
                                               sun_radius * style.sun_scale * pixel_ratio,
                                   {},
                                   Vec4B(style.color, (int)(ray_min_unscaled_alpha +
                                                            std::abs(*first_noise *
                                                                     ray_unscaled_alpha_variance)) *
                                                          style.intensity * alpha),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle), std::sin(angle)) * sun_radius *
                                               style.sun_scale * pixel_ratio,
                                   {},
                                   Vec4B(style.color, (int)(ray_min_unscaled_alpha +
                                                            std::abs(*second_noise *
                                                                     ray_unscaled_alpha_variance)) *
                                                          style.intensity * alpha),
                                   0.0f},
                      RenderVertex{start + Vec2F(std::cos(angle), std::sin(angle)) * length,
                                   {},
                                   Vec4B(style.color, 0),
                                   0.0f});
    return {};
}

std::expected<void, StarException> EnvironmentPainter::draw_orbiter(float pixel_ratio,
                                                                    Vec2F const& screen_size,
                                                                    SkyRenderData const& sky,
                                                                    SkyOrbiter const& orbiter) {
    float alpha = 1.0f;
    Vec2F position;

    // The way Starbound positions these is weird.
    // It's a random point on a 400 by 400 area from the bottom left of the screen.
    // That origin point is then multiplied by the zoom level.
    // This does not intuitively scale with higher-resolution monitors, so lets fix that.
    if (orbiter.type == SkyOrbiterType::Moon) {
        const Vec2F correction_origin = {320, 180};
        // correctionOrigin is 1920x1080 / default zoom level / 2, the most likely dev setup at the time.
        Vec2F offset = orbiter.position - correction_origin;
        position = (screen_size / 2) + offset * pixel_ratio;
    } else
        position = orbiter.position * pixel_ratio;

    if (orbiter.type == SkyOrbiterType::Sun) {
        alpha = sky.day_level;
        if (auto result =
                draw_rays(pixel_ratio, sky, position, std::max(screen_size[0], screen_size[1]),
                          m_timer, sky.sky_alpha);
            !result)
            return std::unexpected(std::move(result.error()));
    }

    auto loaded_texture = m_texture_group->loadTexture(orbiter.image);
    if (!loaded_texture)
        return std::unexpected(std::move(loaded_texture.error()));
    if (*loaded_texture)
        draw_orbiter_quad(std::move(*loaded_texture), position, orbiter.scale, pixel_ratio,
                          orbiter.angle, alpha);
    return {};
}

void EnvironmentPainter::draw_orbiter_quad(TexturePtr texture, Vec2F position, float scale,
                                           float pixel_ratio, float angle, float alpha) {
    Vec2F tex_size = Vec2F(texture->size());
    Mat3F render_matrix = Mat3F::rotation(angle, position);
    RectF render_rect = RectF::with_center(position, tex_size * scale * pixel_ratio);
    Vec4B render_color = Vec4B(255, 255, 255, 255 * alpha);

    m_renderer->immediatePrimitives()
        .emplace_back(std::in_place_type_t<RenderQuad>(), std::move(texture),
                      render_matrix.transform_point(render_rect.min()), Vec2F(0, 0),
                      render_matrix.transform_point(
                          Vec2F{render_rect.x_max(), render_rect.y_min()}),
                      Vec2F(tex_size[0], 0), render_matrix.transform_point(render_rect.max()),
                      Vec2F(tex_size[0], tex_size[1]),
                      render_matrix.transform_point(
                          Vec2F{render_rect.x_min(), render_rect.y_max()}),
                      Vec2F(0, tex_size[1]), render_color, 0.0f);
}

std::expected<void, StarException>
EnvironmentPainter::prepare_star_field(SkyRenderData const& sky) {
    auto const& definition = *sky.definition;
    std::size_t type_count = sky.star_types().size();
    if (!type_count)
        return {};
    auto const& settings = definition.settings;
    List<TexturePtr> textures;
    if (type_count > textures.max_size() / definition.star_frames)
        return std::unexpected(SkyException("Star texture count exceeds the addressable range"));

    auto cell_size = settings.query_int("stars.cellSize");
    if (!cell_size)
        return std::unexpected(std::move(cell_size.error()));
    auto count_json = settings.query("stars.cellCount");
    if (!count_json)
        return std::unexpected(std::move(count_json.error()));
    auto count = json_to_vec2i(*count_json);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto screen_buffer = settings.query_float("stars.screenBuffer");
    if (!screen_buffer)
        return std::unexpected(std::move(screen_buffer.error()));
    auto twinkle_min = settings.query_int("stars.twinkleMin");
    if (!twinkle_min)
        return std::unexpected(std::move(twinkle_min.error()));
    auto twinkle_max = settings.query_int("stars.twinkleMax");
    if (!twinkle_max)
        return std::unexpected(std::move(twinkle_max.error()));
    textures.resize(type_count * definition.star_frames);
    m_star_field.emplace(StarField{sky.definition,
                                   sky.type == SkyType::Warp,
                                   type_count,
                                   *screen_buffer,
                                   float(*twinkle_min),
                                   float(*twinkle_max),
                                   {m_root.presentationRandom(), definition.parameters.seed,
                                    float(*cell_size), *count},
                                   std::move(textures)});
    return {};
}

std::expected<void, StarException>
EnvironmentPainter::prepare_debris_cache(SkyRenderData const& sky) {
    auto const& settings = sky.definition->settings;
    auto field_configs = settings.query_array("spaceDebrisFields");
    if (!field_configs)
        return std::unexpected(std::move(field_configs.error()));
    std::optional<SkyTypeMask> allowed_types;
    if (!field_configs->empty()) {
        auto names = settings.opt_array("debrisSkyTypes");
        if (!names)
            return std::unexpected(std::move(names.error()));
        if (*names) {
            if (!sky_type_names)
                return std::unexpected(sky_type_names.error());
            allowed_types.emplace();
            for (auto const& entry : **names) {
                auto name = entry.to_string();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                // Unlike the enum map's name lookup, this list historically used exact matches.
                for (auto const& [type, canonical_name] : *sky_type_names) {
                    if (*name == canonical_name) {
                        allowed_types->set(std::to_underlying(type));
                        break;
                    }
                }
            }
        }
    }
    m_debris_cache.emplace(
        DebrisCache{sky.definition, std::move(allowed_types), std::move(*field_configs), {}});
    return {};
}

std::expected<void, StarException> EnvironmentPainter::prepare_debris_fields(DebrisCache& cache) {
    auto seed = cache.definition->parameters.seed;
    List<DebrisField> fields;
    fields.reserve(cache.unparsed_fields.size());
    for (std::size_t i = 0; i < cache.unparsed_fields.size(); ++i) {
        auto const& config = cache.unparsed_fields[i];
        auto cell_size = config.get_int("cellSize");
        if (!cell_size)
            return std::unexpected(std::move(cell_size.error()));
        auto count_json = config.get("cellCountRange");
        if (!count_json)
            return std::unexpected(std::move(count_json.error()));
        auto count = json_to_vec2i(*count_json);
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto velocity_json = config.query("velocityRange");
        if (!velocity_json)
            return std::unexpected(std::move(velocity_json.error()));
        auto velocity_range = json_to_vec2f(*velocity_json);
        if (!velocity_range)
            return std::unexpected(std::move(velocity_range.error()));
        auto velocity_x = static_random_float_range((*velocity_range)[0], (*velocity_range)[1],
                                                    seed, i, "DebrisFieldXVel");
        if (!velocity_x)
            return std::unexpected(std::move(velocity_x.error()));
        auto velocity_y = static_random_float_range((*velocity_range)[0], (*velocity_range)[1],
                                                    seed, i, "DebrisFieldYVel");
        if (!velocity_y)
            return std::unexpected(std::move(velocity_y.error()));
        auto angular_json = config.query("angularVelocityRange");
        if (!angular_json)
            return std::unexpected(std::move(angular_json.error()));
        auto angular_range = json_to_vec2f(*angular_json);
        if (!angular_range)
            return std::unexpected(std::move(angular_range.error()));
        auto images = config.query_array("list");
        if (!images)
            return std::unexpected(std::move(images.error()));
        List<DebrisOption> options;
        options.reserve(images->size());
        for (auto const& image : *images) {
            auto path = image.to_string();
            if (!path)
                return std::unexpected(std::move(path.error()));
            options.emplace_back(DebrisOption{AssetPath(*path), {}});
        }
        auto field_seed = static_random_u64(seed, i, "DebrisFieldSeed");
        fields.emplace_back(
            DebrisField{{m_root.presentationRandom(), field_seed, float(*cell_size), *count},
                        Vec2D(-*velocity_x, -*velocity_y),
                        *angular_range,
                        std::move(options),
                        std::nullopt});
    }
    cache.fields = std::move(fields);
    cache.unparsed_fields = JsonArray{};
    return {};
}

std::expected<void, StarException> EnvironmentPainter::load_debris_textures(DebrisField& field) {
    Vec2U biggest;
    bool ready = true;
    for (auto& option : field.options) {
        if (!option.texture) {
            auto texture = m_texture_group->loadTexture(option.path);
            if (!texture)
                return std::unexpected(std::move(texture.error()));
            option.texture = std::move(*texture);
        }
        if (option.texture)
            biggest = biggest.piecewise_max(option.texture->size());
        else
            ready = false;
    }
    if (ready)
        field.screen_buffer = std::ceil(float(biggest.max()) * float(std::numbers::sqrt2));
    return {};
}

}  // namespace Star
