import std;
import star.format;
import star.xx_hash;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.game_types;
import star.color;
import star.font;
import star.bi_map;
import star.string;
import star.vector;
import star.text;
import star.format;
import star.casting;
import star.strong_typedef;
import star.listener;
import star.input_event;
import star.set;
import star.audio;
import star.map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.image;
import star.math_common;
import star.random;
import star.weighted_pool;
import star.rpc_promise;
import star.net_compatibility;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;

import star.world_geometry;

import star.chat_action;
import star.renderer;
import star.font_texture_group;
import star.anchor_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.root;
import star.content_runtime;
import star.text_painter;

import star.chat_bubble_separation;

import star.world_camera;

import star.chat_bubble_manager;
import star.configuration;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.animation;
import star.particle;
import star.weather_types;
import star.celestial_coordinate;
import star.sky_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.celestial_types;
import star.chat_types;
import star.uuid;
import star.tile_modification;
import star.interaction_types;
import star.warping;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.sky_parameters;
import star.system_world;
import star.damage_manager;
import star.net_packets;
import star.entity_rendering_types;
import star.sky_render_data;
import star.parallax;
import star.cellular_light_array;
import star.cellular_lighting;
import star.world_render_data;
import star.world_structure;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.chatty_entity;
import star.asset_texture_group;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.drawable;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;

import star.stored_functions;

import star.image_metadata_database;

import star.algorithm;
namespace Star {
ChatBubbleManager::ChatBubbleManager(ConstructionKey, GuiContext& context)
    : guiContext_(context),
      textTemplate_(Vec2F()),
      portraitTextTemplate_(Vec2F()) {}

std::expected<std::unique_ptr<ChatBubbleManager>, StarException>
ChatBubbleManager::create(GuiContext& context) {
    auto manager = std::make_unique<ChatBubbleManager>(ConstructionKey{}, context);
    auto initialized = manager->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return manager;
}

std::expected<void, StarException> ChatBubbleManager::initialize_() {
    auto& context = guiContext_.get();
    auto content = context.content().capture();
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface/windowconfig/chatbubbles.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    cachedInterfaceScale_ = context.interface_scale();
    auto colorJson = config->get("textColor");
    if (!colorJson)
        return std::unexpected(std::move(colorJson.error()));
    auto color = colorJson->as<Color>();
    if (!color)
        return std::unexpected(std::move(color.error()));
    textStyle_.color = color->to_rgba();
    auto styleJson = config->get("textStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    auto style = textStyle_.load_json(*styleJson);
    if (!style)
        return std::unexpected(std::move(style.error()));
    {
        auto json = config->get("textPadding");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2F>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        textPadding_ = *value;
    }
    {
        auto json = config->get("bubbleOffset");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2F>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        bubbleOffset_ = *value;
    }
    {
        auto json = config->get("portraitMorePosition");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2I>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitMorePosition_ = *value;
    }
    {
        auto json = config->get("portraitBackgroundSize");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2I>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitBackgroundSize_ = *value;
    }
    {
        auto json = config->get("portraitPosition");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2I>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitPosition_ = *value;
    }
    {
        auto json = config->get("portraitSize");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2I>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitSize_ = *value;
    }
    {
        auto json = config->get("portraitTextPosition");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->as<Vec2I>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitTextPosition_ = *value;
    }
    {
        auto value = config->get<float>("partSize");
        if (!value)
            return std::unexpected(std::move(value.error()));
        partSize_ = *value;
    }
    {
        auto value = config->get<float>("maxAge");
        if (!value)
            return std::unexpected(std::move(value.error()));
        maxAge_ = std::move(*value);
    }
    {
        auto value = config->get<float>("portraitMaxAge");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitMaxAge_ = std::move(*value);
    }
    {
        auto value = config->get<float>("interBubbleMargin");
        if (!value)
            return std::unexpected(std::move(value.error()));
        interBubbleMargin_ = std::move(*value);
    }
    {
        auto value = config->get<std::int64_t>("maxMessagePerEntity");
        if (!value)
            return std::unexpected(std::move(value.error()));
        maxMessagePerEntity_ = std::move(*value);
    }
    {
        auto value = config->get<String>("portraitBackgroundImage");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitBackgroundImage_ = std::move(*value);
    }
    {
        auto value = config->get<String>("portraitMoreImage");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitMoreImage_ = std::move(*value);
    }
    {
        auto value = config->get<std::uint64_t>("portraitTextWidth");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitTextWidth_ = std::move(*value);
    }
    {
        auto value = config->get<float>("portraitChatterFramerate");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitChatterFramerate_ = std::move(*value);
    }
    {
        auto value = config->get<float>("portraitChatterDuration");
        if (!value)
            return std::unexpected(std::move(value.error()));
        portraitChatterDuration_ = std::move(*value);
    }
    {
        auto value = config->get<float>("furthestTextDistance");
        if (!value)
            return std::unexpected(std::move(value.error()));
        furthestVisibleTextDistance_ = std::move(*value);
    }
    auto wrap = config->get<std::uint64_t>("textWrapWidth");
    if (!wrap)
        return std::unexpected(std::move(wrap.error()));
    textTemplate_ =
        TextPositioning{Vec2F(), HorizontalAnchor::HMidAnchor, VerticalAnchor::TopAnchor, *wrap};
    portraitTextTemplate_ =
        TextPositioning{Vec2F(portraitTextPosition_), HorizontalAnchor::LeftAnchor,
                        VerticalAnchor::TopAnchor, portraitTextWidth_};
    {
        auto value = config->get<float>("tweenFactor");
        if (!value)
            return std::unexpected(std::move(value.error()));
        bubbles_.set_tween_factor(*value);
    }
    {
        auto value = config->get<float>("movementThreshold");
        if (!value)
            return std::unexpected(std::move(value.error()));
        bubbles_.set_movement_threshold(*value);
    }
    auto functions = content.get<FunctionDatabase>();
    if (!functions)
        return std::unexpected(std::move(functions.error()));
    {
        auto name = config->get<String>("textFadeFunction");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = (*functions)->named_function(*name);
        if (!value)
            return std::unexpected(std::move(value.error()));
        textFadeFunction_ = std::move(*value);
    }
    {
        auto name = config->get<String>("bubbleFadeFunction");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = (*functions)->named_function(*name);
        if (!value)
            return std::unexpected(std::move(value.error()));
        bubbleFadeFunction_ = std::move(*value);
    }
    return {};
}

std::expected<void, StarException> ChatBubbleManager::set_camera(WorldCamera const& camera) {
    float oldPixelRatio = camera_.pixel_ratio();
    float oldInterfaceScale = cachedInterfaceScale_;
    camera_ = camera;
    cachedInterfaceScale_ = guiContext_.get().interface_scale();
    if (camera_.pixel_ratio() != oldPixelRatio || cachedInterfaceScale_ != oldInterfaceScale) {
        List<ChatAction> actions;
        auto collected = bubbles_.for_each(
            [&actions](BubbleState<Bubble> const& state,
                       Bubble const& bubble) -> std::expected<void, StarException> {
                actions.push_back(SayChatAction{bubble.entity, bubble.text, state.idealDestination,
                                                bubble.config});
                return {};
            });
        if (!collected)
            return std::unexpected(std::move(collected.error()));
        bubbles_.clear();
        for (auto& portraitBubble : portraitBubbles_)
            actions.push_back(PortraitChatAction{portraitBubble.entity, portraitBubble.portrait,
                                                 portraitBubble.text, portraitBubble.position,
                                                 portraitBubble.config});
        portraitBubbles_.clear();
        return add_chat_actions(std::move(actions), true);
    }
    return {};
}

std::expected<void, StarException>
ChatBubbleManager::update(float dt, std::shared_ptr<WorldClient> const& world) {
    if (world_.lock() != world) {
        // Actions queued for the new world have not bound an entity yet.
        bubbles_.filter(
            [](BubbleState<Bubble> const&, Bubble const& bubble) { return !bubble.instance; });
        portraitBubbles_.filter([](PortraitBubble const& bubble) { return !bubble.instance; });
        world_ = world;
    }
    auto updated = bubbles_.update_destinations([this, dt, &world](BubbleState<Bubble>& bubbleState,
                                                                   Bubble& bubble)
                                                    -> std::expected<void, StarException> {
        bubble.age += dt;
        if (auto entity = world->get<ChattyEntity>(bubble.entity)) {
            if (bubble.instance && bubble.instance->lock() != entity)
                return {};
            if (!bubble.instance)
                bubble.instance = entity;
            if (bubble.presentationEpoch != entity->presentation_epoch()) {
                bubbleState.reset_presentation();
                bubble.presentationEpoch = entity->presentation_epoch();
            }
            auto onscreen =
                camera_.world_geometry().rect_intersects_rect(camera_.world_screen_rect(),
                                                              entity->meta_bound_box().translated(
                                                                  entity->position()));
            if (!onscreen)
                return std::unexpected(std::move(onscreen.error()));
            bubble.onscreen = *onscreen;
            auto mouth = entity->mouth_position();
            if (!mouth)
                return std::unexpected(std::move(mouth.error()));
            bubbleState.idealDestination = camera_.world_to_screen(*mouth + bubbleOffset_);
        }
        return {};
    });
    if (!updated)
        return std::unexpected(std::move(updated.error()));

    for (auto& portraitBubble : portraitBubbles_) {
        portraitBubble.age += dt;
        if (auto entity = world->entity(portraitBubble.entity)) {
            if (portraitBubble.instance && portraitBubble.instance->lock() != entity)
                continue;
            if (!portraitBubble.instance)
                portraitBubble.instance = entity;
            auto onscreen =
                camera_.world_geometry().rect_intersects_rect(camera_.world_screen_rect(),
                                                              entity->meta_bound_box().translated(
                                                                  entity->position()));
            if (!onscreen)
                return std::unexpected(std::move(onscreen.error()));
            portraitBubble.onscreen = *onscreen;
            if (auto chatter = as<ChattyEntity>(entity)) {
                auto mouth = chatter->mouth_position();
                if (!mouth)
                    return std::unexpected(std::move(mouth.error()));
                portraitBubble.position = *mouth;
            } else
                portraitBubble.position = entity->position();
        }
    }

    auto& count = entityBubbleCounts_;
    count.clear();
    portraitBubbles_.filter([&](PortraitBubble const& portraitBubble) -> bool {
        if ((count[portraitBubble.entity] += maxMessagePerEntity_) > maxMessagePerEntity_)
            return false;
        if (auto entity = world->get<ChattyEntity>(portraitBubble.entity))
            return portraitBubble.instance && portraitBubble.instance->lock() == entity &&
                   portraitBubble.age < portraitMaxAge_;
        return false;
    });

    bubbles_.filter([&](BubbleState<Bubble> const&, Bubble const& bubble) -> bool {
        if (++count[bubble.entity] > maxMessagePerEntity_)
            return false;
        if (auto entity = world->get<ChattyEntity>(bubble.entity))
            return bubble.instance && bubble.instance->lock() == entity && bubble.age < maxAge_;
        return false;
    });

    bubbles_.update(dt);
    return {};
}

std::expected<std::uint8_t, StarException>
ChatBubbleManager::calc_distance_fade_alpha_(Vec2F bubbleScreenPosition,
                                             StoredFunction const& fadeFunction,
                                             WorldCamera const& camera) const {
    // first calculate bubble position as a factor, distance from center to edge
    // of screen (0.0-1.0)
    float halfScreenWidth = camera.screen_size()[0] * 0.5f;
    float distanceFactor =
        (std::fabsf(bubbleScreenPosition[0] - halfScreenWidth)) / halfScreenWidth;

    // that distance factor is divided by the max allowable distance
    // to re-space the distance as a 0 - 1 over the max allowable distance
    distanceFactor = std::clamp(distanceFactor / furthestVisibleTextDistance_, 0.0f, 1.0f);

    auto evaluated = fadeFunction.evaluate(distanceFactor);
    if (!evaluated)
        return std::unexpected(std::move(evaluated.error()));
    return std::clamp(static_cast<int>(*evaluated), 0, 255);
}
std::expected<void, StarException> ChatBubbleManager::render(WorldClient const& world,
                                                             WorldCamera const& camera,
                                                             PresentationContext presentation) {
    if (world_.lock().get() != &world)
        return {};
    if (presentationEpoch_ != presentation.epoch()) {
        bubbles_.reset_presentation();
        presentationEpoch_ = presentation.epoch();
    }
    if (bubbles_.empty() && portraitBubbles_.empty())
        return {};
    auto configuration = guiContext_.get().root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto setting = (*configuration)->get("speechBubbles");
    if (!setting)
        return std::unexpected(std::move(setting.error()));
    auto enabled = setting->as<bool>();
    if (!enabled)
        return std::unexpected(std::move(enabled.error()));
    if (!*enabled)
        return {};

    auto binding = guiContext_.get().content().pin();
    float pixelRatio = guiContext_.get().interface_scale();

    auto rendered =
        bubbles_.for_each([this, &world, &camera, presentation,
                           pixelRatio](BubbleState<Bubble> const& state,
                                       Bubble const& bubble) -> std::expected<void, StarException> {
            if (bubble.onscreen) {
                auto entity = world.entity(bubble.entity);
                if (!entity || !bubble.instance || bubble.instance->lock() != entity)
                    return {};
                auto origin = camera_.screen_to_world(state.idealDestination);
                origin += world.sample_entity(*entity, presentation).offset;
                auto screenPosition =
                    camera.world_to_screen(origin) +
                    state.sample_offset(bubble.presentationEpoch == entity->presentation_epoch()
                                            ? presentation.interpolation()
                                            : 1.0f);
                auto fade = calc_distance_fade_alpha_(screenPosition, *bubbleFadeFunction_, camera);
                if (!fade)
                    return std::unexpected(std::move(fade.error()));
                int alpha = *fade;
                if (alpha) {
                    for (auto const& bubbleImage : bubble.backgroundImages) {
                        auto drawn =
                            draw_bubble_image_(screenPosition, bubbleImage, pixelRatio, alpha);
                        if (!drawn)
                            return std::unexpected(std::move(drawn.error()));
                    }
                    for (auto const& bubbleText : bubble.bubbleText) {
                        auto drawn =
                            draw_bubble_text_(screenPosition, bubbleText, pixelRatio, alpha, false);
                        if (!drawn)
                            return std::unexpected(std::move(drawn.error()));
                    }
                }
            }
            return {};
        });
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));

    for (auto const& portraitBubble : portraitBubbles_) {
        auto entity = world.entity(portraitBubble.entity);
        if (!entity || !portraitBubble.instance || portraitBubble.instance->lock() != entity)
            continue;
        if (portraitBubble.onscreen) {
            auto position = portraitBubble.position;
            position += world.sample_entity(*entity, presentation).offset;
            Vec2F screenPos = camera.world_to_screen(position + bubbleOffset_);
            int frame = 0;
            if (portraitBubble.age <= portraitChatterDuration_)
                frame = static_cast<int>((portraitBubble.age / portraitChatterFramerate_) * 2) % 2;
            // 255 here because portrait bubbles are always full opacity
            for (auto const& bubbleImage : portraitBubble.backgroundImages) {
                auto frameImage =
                    std::get<0>(bubbleImage).replace("<frame>", Star::to_string(frame));
                if (!frameImage)
                    return std::unexpected(std::move(frameImage.error()));
                auto drawn = draw_bubble_image_(screenPos,
                                                std::make_tuple(std::move(*frameImage),
                                                                std::get<1>(bubbleImage)),
                                                pixelRatio, 255);
                if (!drawn)
                    return std::unexpected(std::move(drawn.error()));
            }
            // 255 here because portrait bubbles are always full opacity
            for (auto const& bubbleText : portraitBubble.bubbleText) {
                auto drawn = draw_bubble_text_(screenPos, bubbleText, pixelRatio, 255, true);
                if (!drawn)
                    return std::unexpected(std::move(drawn.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> ChatBubbleManager::add_chat_actions(List<ChatAction> chatActions,
                                                                       bool silent) {
    auto binding = guiContext_.get().content().pin();
    std::shared_ptr<ImageMetadataDatabase const> metadata;
    float partSize = partSize_;
    float pixelRatio = guiContext_.get().interface_scale();

    for (auto& action : chatActions) {
        Json config = JsonObject{};
        Vec2F position;

        if (std::holds_alternative<SayChatAction>(action)) {
            auto& sayAction = std::get<SayChatAction>(action);
            auto actionConfig = sayAction.config.opt<JsonObject>();
            if (!actionConfig)
                return std::unexpected(std::move(actionConfig.error()));
            config = std::move(*actionConfig).value_or(JsonObject{});
            position = sayAction.position;

            TextStyle textStyle = textStyle_;
            auto fontSize = config.get<std::uint64_t>("fontSize", textStyle.fontSize);
            if (!fontSize)
                return std::unexpected(std::move(fontSize.error()));
            textStyle.fontSize = *fontSize;
            auto colorJson = config.opt("color");
            if (!colorJson)
                return std::unexpected(std::move(colorJson.error()));
            if (*colorJson) {
                auto color = json_decode<Color>(**colorJson);
                if (!color)
                    return std::unexpected(std::move(color.error()));
                textStyle.color = color->to_rgba();
            }
            auto styleJson = config.get("style", Json());
            if (!styleJson)
                return std::unexpected(std::move(styleJson.error()));
            auto loadedStyle = textStyle.load_json(*styleJson);
            if (!loadedStyle)
                return std::unexpected(std::move(loadedStyle.error()));
            // Size the bubble using the same final style and wrap width as drawing.
            auto styled = guiContext_.get().set_text_style(textStyle, pixelRatio);
            if (!styled)
                return std::unexpected(std::move(styled.error()));
            TextPositioning tp = scaled_positioning_(textTemplate_, pixelRatio);
            auto result = guiContext_.get().determine_text_size(sayAction.text, tp);
            if (!result)
                return std::unexpected(std::move(result.error()));
            float textWidth = result->width() / pixelRatio + textPadding_[0];
            float textHeight = result->height() / pixelRatio + textPadding_[1];

            Vec2I innerTiles =
                Vec2I::ceil(Vec2F((textWidth + 4) / partSize, (textHeight + 4) / partSize));
            if (innerTiles[0] % 2 == 0)
                innerTiles[0] += 1;
            if (innerTiles[0] < 3)
                innerTiles[0] = 3;
            int middleIdx = (innerTiles[0] - 1) / 2;

            List<BubbleImage> backgroundImages;
            auto border = config.get<bool>("drawBorder", true);
            if (!border)
                return std::unexpected(std::move(border.error()));
            if (*border) {
                for (int y = 0; y < innerTiles[1]; y++) {
                    for (int x = 0; x < innerTiles[0]; x++) {
                        auto partPosition = [partSize](int x, int y) {
                            return Vec2F(x * partSize, y * partSize);
                        };
                        if (y == 0) {
                            if (x == 0) {
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/cornerBottomLeft.png",
                                                partPosition(x, y)});
                            } else if (x == innerTiles[0] - 1) {
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/cornerBottomRight.png",
                                                partPosition(x, y)});
                            } else {
                                if (middleIdx == x)
                                    backgroundImages.push_back(
                                        BubbleImage{"/interface/chatbubbles/point.png",
                                                    partPosition(x, y - 1)});
                                else
                                    backgroundImages.push_back(
                                        BubbleImage{"/interface/chatbubbles/sideDown.png",
                                                    partPosition(x, y)});
                            }
                        } else if (y == innerTiles[1] - 1) {
                            if (x == 0)
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/cornerTopLeft.png",
                                                partPosition(x, y)});
                            else if (x == innerTiles[0] - 1)
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/cornerTopRight.png",
                                                partPosition(x, y)});
                            else
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/sideUp.png",
                                                partPosition(x, y)});
                        } else {
                            if (x == 0)
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/sideLeft.png",
                                                partPosition(x, y)});
                            else if (x == innerTiles[0] - 1)
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/sideRight.png",
                                                partPosition(x, y)});
                            else
                                backgroundImages.push_back(
                                    BubbleImage{"/interface/chatbubbles/center.png",
                                                partPosition(x, y)});
                        }
                    }
                }
            }

            float textMultiLineShift = textHeight;
            float horizontalCenter = partSize * innerTiles[0] * 0.5f;
            float verticalShift =
                (partSize * innerTiles[1] - textMultiLineShift) * 0.5f + textMultiLineShift - 1.0f;
            Vec2F position = Vec2F(horizontalCenter, verticalShift);
            List<BubbleText> bubbleTexts;

            bubbleTexts.push_back(std::make_tuple(sayAction.text, textStyle, true, position));

            for (auto& backgroundImage : backgroundImages)
                std::get<1>(backgroundImage) += Vec2F(-horizontalCenter, partSize);
            for (auto& bubbleText : bubbleTexts)
                std::get<3>(bubbleText) += Vec2F(-horizontalCenter, partSize);

            auto pos = camera_.world_to_screen(sayAction.position + bubbleOffset_);
            RectF boundBox = RectF::null();
            if (!metadata && !backgroundImages.empty()) {
                auto loaded = binding.snapshot().get<ImageMetadataDatabase>();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                metadata = std::move(*loaded);
            }
            for (auto const& image : backgroundImages) {
                auto size = metadata->image_size(std::get<0>(image));
                if (!size)
                    return std::unexpected(std::move(size.error()));
                boundBox.combine(RectF::with_size(pos + std::get<1>(image) * pixelRatio,
                                                  Vec2F(*size) * pixelRatio));
            }
            Bubble bubble = {.entity = sayAction.entity,
                             .text = std::move(sayAction.text),
                             .config = std::move(sayAction.config),
                             .age = 0,
                             .backgroundImages = std::move(backgroundImages),
                             .bubbleText = std::move(bubbleTexts),
                             .onscreen = false,
                             .instance = {}};
            struct PreviousBubble {
                Vec2F destination;
                RectF bounds;
                Bubble contents;
            };
            List<PreviousBubble> oldBubbles;
            bubbles_.filter([&](BubbleState<Bubble> const& state, Bubble& previous) {
                if (previous.entity != sayAction.entity)
                    return true;
                if (maxMessagePerEntity_ != 1)
                    oldBubbles.push_back(
                        {state.idealDestination, state.boundBox, std::move(previous)});
                return false;
            });
            bubbles_.add_bubble(pos, boundBox, std::move(bubble), interBubbleMargin_ * pixelRatio);
            // A nonpositive limit historically used a negative slice stop, relative to the end.
            auto stop = static_cast<std::int64_t>(maxMessagePerEntity_) - 1;
            auto size = oldBubbles.size();
            auto keep = stop < 0 ? size - std::min(size, static_cast<std::size_t>(-stop))
                                 : std::min(size, static_cast<std::size_t>(stop));
            if (keep != 0) {
                oldBubbles.sort([](PreviousBubble const& a, PreviousBubble const& b) {
                    return a.contents.age < b.contents.age;
                });
                for (auto& previous : std::span(oldBubbles).first(keep))
                    bubbles_.add_bubble(previous.destination, previous.bounds,
                                        std::move(previous.contents), 0);
            }

        } else if (std::holds_alternative<PortraitChatAction>(action)) {
            auto& portraitAction = std::get<PortraitChatAction>(action);
            auto actionConfig = portraitAction.config.opt<JsonObject>();
            if (!actionConfig)
                return std::unexpected(std::move(actionConfig.error()));
            config = std::move(*actionConfig).value_or(JsonObject{});
            position = portraitAction.position;

            List<BubbleImage> backgroundImages;
            backgroundImages.push_back(std::make_tuple(portraitBackgroundImage_, Vec2F()));
            auto more = config.get<bool>("drawMoreIndicator", false);
            if (!more)
                return std::unexpected(std::move(more.error()));
            if (*more)
                backgroundImages.push_back(
                    std::make_tuple(portraitMoreImage_, Vec2F(portraitMorePosition_)));
            backgroundImages.push_back(
                std::make_tuple(portraitAction.portrait, Vec2F(portraitPosition_)));
            List<BubbleText> bubbleTexts;
            bubbleTexts.push_back(std::make_tuple(portraitAction.text, textStyle_, false,
                                                  Vec2F(portraitTextPosition_)));

            for (auto& backgroundImage : backgroundImages)
                std::get<1>(backgroundImage) += Vec2F(-portraitBackgroundSize_[0] / 2, 0);
            for (auto& bubbleText : bubbleTexts)
                std::get<3>(bubbleText) += Vec2F(-portraitBackgroundSize_[0] / 2, 0);

            portraitBubbles_.push_front({.entity = portraitAction.entity,
                                         .portrait = std::move(portraitAction.portrait),
                                         .text = std::move(portraitAction.text),
                                         .position = portraitAction.position,
                                         .config = std::move(portraitAction.config),
                                         .age = 0,
                                         .backgroundImages = std::move(backgroundImages),
                                         .bubbleText = std::move(bubbleTexts),
                                         .onscreen = false,
                                         .instance = {}});
        }

        if (!silent) {
            auto sound = config.opt<String>("sound");
            if (!sound)
                return std::unexpected(std::move(sound.error()));
            if (*sound) {
                auto assets = binding.snapshot().get<Assets>();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto audio = (*assets)->audio(**sound);
                if (!audio)
                    return std::unexpected(std::move(audio.error()));
                auto instance = AudioInstance::create(**audio);
                if (!instance)
                    return std::unexpected(std::move(instance.error()));
                auto audioInstance = std::move(*instance);
                audioInstance->set_position(position);
                auto volume = config.get<float>("volume", 1.0f);
                if (!volume)
                    return std::unexpected(std::move(volume.error()));
                auto pitch = config.get<float>("pitch", 1.0f);
                if (!pitch)
                    return std::unexpected(std::move(pitch.error()));
                audioInstance->set_volume(*volume);
                audioInstance->set_pitch_multiplier(*pitch);
                auto played = guiContext_.get().play_audio(audioInstance);
                if (!played)
                    return std::unexpected(std::move(played.error()));
            }
        }
    }
    return {};
}

std::expected<void, StarException> ChatBubbleManager::draw_bubble_image_(Vec2F screenPos,
                                                                         BubbleImage const& image,
                                                                         float pixelRatio,
                                                                         int alpha) {
    return guiContext_.get().draw_quad(std::get<0>(image),
                                       screenPos + std::get<1>(image) * pixelRatio, pixelRatio,
                                       {255, 255, 255, alpha});
}

std::expected<void, StarException> ChatBubbleManager::draw_bubble_text_(Vec2F screenPos,
                                                                        BubbleText const& text,
                                                                        float pixelRatio, int alpha,
                                                                        bool isPortrait) {
    TextStyle style = std::get<1>(text);
    style.color[3] *= (static_cast<float>(alpha) / 255.f);
    auto styled = guiContext_.get().set_text_style(style, pixelRatio);
    if (!styled)
        return std::unexpected(std::move(styled.error()));
    TextPositioning tp = isPortrait ? portraitTextTemplate_ : textTemplate_;
    tp.pos = screenPos + std::get<3>(text) * pixelRatio;
    tp = scaled_positioning_(tp, pixelRatio);
    auto rendered = guiContext_.get().render_text(std::get<0>(text), tp);
    if (!rendered)
        return std::unexpected(std::move(rendered.error()));
    return {};
}

TextPositioning ChatBubbleManager::scaled_positioning_(TextPositioning positioning,
                                                       float pixelRatio) const {
    positioning.wrapWidth = positioning.wrapWidth.transform(
        [pixelRatio](unsigned width) { return static_cast<unsigned>(width * pixelRatio); });
    return positioning;
}
}  // namespace Star
