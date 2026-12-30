import std;
import star.optional;
import star.json;
import star.json_codec;
import star.xx_hash;
import star.json_extra;
import star.thread;
import star.time;
import star.color;
import star.font;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.bi_map;
import star.string;
import star.vector;
import star.text;
import star.asset_path;
import star.listener;
import star.input_event;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.lua;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.id_map;
import star.image;
import star.math_common;
import star.random;
import star.weighted_pool;
import star.casting;
import star.strong_typedef;
import star.interpolation;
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
import star.a_star;
import star.periodic_function;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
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
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.warping;
import star.world_geometry;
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
import star.chat_action;
import star.entity_rendering;
import star.world;
import star.lua_components;
import star.world_client_state;
import star.interpolation_tracker;
import star.ambient;
import star.weather;
import star.game_timers;
import star.world_client;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.application_controller;
import star.renderer;
import star.cinematic;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.image_metadata_database;
import star.animated_part_set;
import star.networked_animator;
import star.humanoid;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.ai_types;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;

import star.algorithm;
namespace Star {

const float V_WIDTH = 960.0f;
const float V_HEIGHT = 540.0f;

struct CinematicContentErrorTag {
    static constexpr std::string_view name() {
        return "CinematicContentError";
    }
};
using CinematicContentError = StarError<CinematicContentErrorTag, StarException>;

std::expected<std::shared_ptr<Cinematic>, StarException> Cinematic::create(GuiContext& context) {
    return std::shared_ptr<Cinematic>(new Cinematic(context));
}

Cinematic::Cinematic(GuiContext& context) : guiContext_(context) {
    completable_ = false;
    suppressInput_ = false;
}

std::expected<void, StarException> Cinematic::load(Json const& definition) {
    stop();
    Cinematic pending(guiContext_.get());
    if (auto loaded = pending.load_definition_(definition); !loaded)
        return loaded;
    pending.player_ = player_;
    *this = std::move(pending);
    return {};
}

std::expected<void, StarException> Cinematic::reject_content_(StarException const& error) {
    stop();
    return guiContext_.get().root().logger().warn_exception("Skipping malformed cinematic", error);
}

std::expected<void, StarException>
Cinematic::load_optional(std::expected<Json, StarException> definition) {
    auto loaded = definition.and_then([this](Json const& config) { return load(config); });
    if (!loaded)
        return reject_content_(loaded.error());
    return {};
}

std::expected<void, StarException> Cinematic::load_definition_(Json const& definition) {
    auto timeSkips = definition.get<JsonArray>("timeSkips", JsonArray());
    if (!timeSkips)
        return std::unexpected(std::move(timeSkips.error()));
    for (auto const& timeSkipDefinition : *timeSkips) {
        auto available = timeSkipDefinition.get<float>("available");
        if (!available)
            return std::unexpected(std::move(available.error()));
        auto skipTo = timeSkipDefinition.get<float>("skipTo");
        if (!skipTo)
            return std::unexpected(std::move(skipTo.error()));
        timeSkips_.push_back(TimeSkip{.availableTime = *available, .skipToTime = *skipTo});
    }
    std::sort(timeSkips_.begin(), timeSkips_.end(), [](TimeSkip const& a, TimeSkip const& b) {
        return a.availableTime < b.availableTime;
    });

    auto cameras = definition.get<JsonArray>("camera", JsonArray());
    if (!cameras)
        return std::unexpected(std::move(cameras.error()));
    for (auto const& cameraDefinition : *cameras) {
        auto timecode = cameraDefinition.get<float>("timecode");
        if (!timecode)
            return std::unexpected(std::move(timecode.error()));
        auto zoom = cameraDefinition.get<float>("zoom", 1.0f);
        if (!zoom)
            return std::unexpected(std::move(zoom.error()));
        CameraKeyFrame keyFrame{.timecode = *timecode, .zoom = *zoom, .pan = {}};
        auto hasPan = cameraDefinition.contains("pan");
        if (!hasPan)
            return std::unexpected(std::move(hasPan.error()));
        if (*hasPan) {
            auto pan = cameraDefinition.get<Vec2F>("pan");
            if (!pan)
                return std::unexpected(std::move(pan.error()));
            keyFrame.pan = *pan;
        }
        cameraKeyFrames_.push_back(keyFrame);
    }

    auto panels = definition.get<JsonArray>("panels");
    if (!panels)
        return std::unexpected(std::move(panels.error()));
    for (auto const& panelDefinition : *panels) {
        auto panel = std::make_shared<Panel>();
        auto useCamera = panelDefinition.get<bool>("useCamera", true);
        if (!useCamera)
            return std::unexpected(std::move(useCamera.error()));
        panel->useCamera = *useCamera;
        auto drawables = panelDefinition.get<JsonArray>("drawables", {});
        if (!drawables)
            return std::unexpected(std::move(drawables.error()));
        panel->drawables = std::move(*drawables);
        auto animationFrames =
            panelDefinition.get<std::int64_t>("animationFrames", std::numeric_limits<int>::max());
        if (!animationFrames)
            return std::unexpected(std::move(animationFrames.error()));
        if (*animationFrames <= 0 || *animationFrames > std::numeric_limits<int>::max())
            return std::unexpected(
                StarException("Cinematic animationFrames must be a positive int"));
        panel->animationFrames = static_cast<int>(*animationFrames);
        auto text = panelDefinition.get<String>("text", "");
        if (!text)
            return std::unexpected(std::move(text.error()));
        panel->text = std::move(*text);
        auto textPositionJson = panelDefinition.get("textPosition", JsonObject());
        if (!textPositionJson)
            return std::unexpected(std::move(textPositionJson.error()));
        auto textPosition = TextPositioning::create(*textPositionJson);
        if (!textPosition)
            return std::unexpected(std::move(textPosition.error()));
        panel->textPosition = *textPosition;
        auto textStyleJson = panelDefinition.get("textStyle", Json());
        if (!textStyleJson)
            return std::unexpected(std::move(textStyleJson.error()));
        auto textStyle = TextStyle::create(*textStyleJson);
        if (!textStyle)
            return std::unexpected(std::move(textStyle.error()));
        panel->textStyle = std::move(*textStyle);
        auto fontColorJson = panelDefinition.opt("fontColor");
        if (!fontColorJson)
            return std::unexpected(std::move(fontColorJson.error()));
        if (*fontColorJson) {
            auto color = json_decode<Vec4B>(**fontColorJson);
            if (!color)
                return std::unexpected(std::move(color.error()));
            panel->textStyle.color = *color;
        }
        auto fontSize = panelDefinition.get<std::uint64_t>("fontSize", panel->textStyle.fontSize);
        if (!fontSize)
            return std::unexpected(std::move(fontSize.error()));
        panel->textStyle.fontSize = *fontSize;
        auto avatar = panelDefinition.get<String>("avatar", "");
        if (!avatar)
            return std::unexpected(std::move(avatar.error()));
        panel->avatar = std::move(*avatar);
        auto startTime = panelDefinition.get<float>("startTime", 0);
        if (!startTime)
            return std::unexpected(std::move(startTime.error()));
        panel->startTime = *startTime;
        auto endTime = panelDefinition.get<float>("endTime", 0);
        if (!endTime)
            return std::unexpected(std::move(endTime.error()));
        panel->endTime = *endTime;
        auto loopTime = panelDefinition.get<float>("loopTime", 0);
        if (!loopTime)
            return std::unexpected(std::move(loopTime.error()));
        panel->loopTime = *loopTime;
        auto keyframes = panelDefinition.get("keyframes").and_then([](Json value) {
            return value.iterate_array();
        });
        if (!keyframes)
            return std::unexpected(std::move(keyframes.error()));
        for (auto const& keyframeDefinition : *keyframes) {
            KeyFrame keyframe;
            auto timecode = keyframeDefinition.get<float>("timecode");
            if (!timecode)
                return std::unexpected(std::move(timecode.error()));
            keyframe.timecode = *timecode;
            auto assignIfPresent = [&](String const& name, auto& target,
                                       auto convert) -> std::expected<void, StarException> {
                auto field = keyframeDefinition.find(name);
                if (!field)
                    return std::unexpected(std::move(field.error()));
                if (*field) {
                    auto value = std::invoke(convert, (*field)->get());
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    target = std::move(*value);
                }
                return {};
            };
            if (auto decoded = assignIfPresent("complete", keyframe.complete, &Json::as<bool>);
                !decoded)
                return decoded;
            if (auto decoded = assignIfPresent("zoom", keyframe.zoom, &Json::as<float>); !decoded)
                return decoded;
            if (auto decoded = assignIfPresent("alpha", keyframe.alpha, &Json::as<float>); !decoded)
                return decoded;
            if (auto decoded = assignIfPresent("position", keyframe.position, json_decode<Vec2F>);
                !decoded)
                return decoded;
            if (auto decoded = assignIfPresent("frame", keyframe.frame, &Json::as<float>); !decoded)
                return decoded;
            if (auto decoded =
                    assignIfPresent("textPercentage", keyframe.textPercentage, &Json::as<float>);
                !decoded)
                return decoded;
            panel->keyFrames.push_back(keyframe);
            float endTimecode = panel->endTime > 0
                                    ? std::min(panel->endTime, panel->startTime + *timecode)
                                    : panel->startTime + *timecode;
            completionTime_ = std::max(completionTime_, endTimecode);
        }
        panels_.push_back(std::move(panel));
    }

    auto audio = definition.get<JsonArray>("audio");
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    for (auto const& audioDefinition : *audio) {
        AudioCue cue;
        auto timecode = audioDefinition.get<float>("timecode");
        if (!timecode)
            return std::unexpected(std::move(timecode.error()));
        cue.timecode = *timecode;
        auto loops = audioDefinition.get<std::int64_t>("loops", 0);
        if (!loops)
            return std::unexpected(std::move(loops.error()));
        if (!std::in_range<int>(*loops))
            return std::unexpected(StarException("Cinematic audio loops must fit an int"));
        cue.loops = static_cast<int>(*loops);
        auto endTimecode = audioDefinition.get<float>("endTimecode", 0);
        if (!endTimecode)
            return std::unexpected(std::move(endTimecode.error()));
        cue.endTimecode = *endTimecode;
        auto resource = audioDefinition.get<String>("resource");
        if (!resource)
            return std::unexpected(std::move(resource.error()));
        cue.resource = std::move(*resource);
        audioCues_.push_back(std::move(cue));
        completionTime_ = std::max(completionTime_, *timecode);
        completionTime_ = std::max(completionTime_, *endTimecode);
    }
    activeAudio_.resize(audioCues_.size());

    auto hasOffset = definition.contains("offset");
    if (!hasOffset)
        return std::unexpected(std::move(hasOffset.error()));
    if (*hasOffset) {
        auto offset = definition.get<Vec2F>("offset");
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        offset_ = *offset;
    }
    auto hasBackgroundColor = definition.contains("backgroundColor");
    if (!hasBackgroundColor)
        return std::unexpected(std::move(hasBackgroundColor.error()));
    if (*hasBackgroundColor) {
        auto color = definition.get<Vec4B>("backgroundColor");
        if (!color)
            return std::unexpected(std::move(color.error()));
        backgroundColor_ = *color;
    }
    auto backgroundFadeTime = definition.get<float>("backgroundFadeTime", 0);
    if (!backgroundFadeTime)
        return std::unexpected(std::move(backgroundFadeTime.error()));
    backgroundFadeTime_ = *backgroundFadeTime;
    completionTime_ += 2 * backgroundFadeTime_;

    auto scissor = definition.get<bool>("scissor", true);
    if (!scissor)
        return std::unexpected(std::move(scissor.error()));
    scissor_ = *scissor;
    auto letterbox = definition.get<bool>("letterbox", true);
    if (!letterbox)
        return std::unexpected(std::move(letterbox.error()));
    letterbox_ = *letterbox;
    auto skippable = definition.get<bool>("skippable", true);
    if (!skippable)
        return std::unexpected(std::move(skippable.error()));
    skippable_ = *skippable;
    auto suppressInput = definition.get<bool>("suppressInput", true);
    if (!suppressInput)
        return std::unexpected(std::move(suppressInput.error()));
    suppressInput_ = *suppressInput;
    auto muteSfx = definition.get<bool>("muteSfx", false);
    if (!muteSfx)
        return std::unexpected(std::move(muteSfx.error()));
    muteSfx_ = *muteSfx;
    auto muteMusic = definition.get<bool>("muteMusic", false);
    if (!muteMusic)
        return std::unexpected(std::move(muteMusic.error()));
    muteMusic_ = *muteMusic;

    timer_.reset();
    timer_.start();
    return {};
}

void Cinematic::set_player(std::shared_ptr<Player> player) {
    player_ = std::move(player);
}

void Cinematic::update(float) {
    currentTimeSkip_ = {};
    for (auto timeSkip : timeSkips_) {
        if (current_timecode_() >= timeSkip.availableTime &&
            current_timecode_() < timeSkip.skipToTime)
            currentTimeSkip_ = timeSkip;
    }
}

bool Cinematic::completed() const {
    for (std::size_t i = 0; i < audioCues_.size(); ++i) {
        if (activeAudio_[i] && !activeAudio_[i]->finished())
            return false;
    }

    return timer_.time() >= completionTime_;
}

bool Cinematic::completable() const {
    return completable_;
}

std::expected<void, StarException> Cinematic::render() {
    if (completed())
        return {};

    auto& guiContext = guiContext_.get();
    auto mixer = guiContext.mixer();
    auto rendererResult = guiContext.renderer();
    if (!rendererResult)
        return std::unexpected(std::move(rendererResult.error()));
    auto& renderer = rendererResult->get();
    auto textPainterResult = guiContext.text_painter();
    if (!textPainterResult)
        return std::unexpected(std::move(textPainterResult.error()));
    auto& textPainter = textPainterResult->get();

    windowSize_ = Vec2F(renderer.screen_size());
    Vec2F screenWindowSize = Vec2F(V_WIDTH * drawableScale_, V_HEIGHT * drawableScale_);
    drawableScale_ = std::min(windowSize_[0] / V_WIDTH, windowSize_[1] / V_HEIGHT);
    drawableTranslation_ = Vec2F(0.5f * (windowSize_[0] - V_WIDTH * drawableScale_),
                                 0.5f * (windowSize_[1] - V_HEIGHT * drawableScale_));
    scissorRect_ = RectI::with_size(Vec2I::floor((windowSize_ / 2) - (screenWindowSize / 2)),
                                    Vec2I::ceil(screenWindowSize));

    auto elapsed = timer_.time();
    update_camera_(static_cast<float>(elapsed));

    float fadeFactor = 1.0;
    if (backgroundFadeTime_ > 0) {
        if (elapsed < backgroundFadeTime_)
            fadeFactor = static_cast<float>(std::max(0.0, elapsed) / backgroundFadeTime_);
        else if (completionTime_ - elapsed < backgroundFadeTime_)
            fadeFactor =
                std::max(0.0f, static_cast<float>(completionTime_ - elapsed)) / backgroundFadeTime_;
    }

    if (backgroundColor_) {
        Vec4B backgroundColor = *backgroundColor_;
        backgroundColor[3] =
            static_cast<std::uint8_t>(static_cast<float>(backgroundColor[3]) * fadeFactor);
        renderer.render(
            render_flat_rect(RectF::with_size(Vec2F(0, 0), windowSize_), backgroundColor, 0.0f));
    }

    if (letterbox_ && !backgroundColor_) {
        Vec4B letterboxColor(0, 0, 0, static_cast<std::uint8_t>(255.0f * fadeFactor));
        RectF bounds(scissorRect_);
        if (windowSize_[0] / V_WIDTH > windowSize_[1] / V_HEIGHT) {
            renderer.render(render_flat_rect(RectF(0, 0, bounds.x_min(), windowSize_[1]),
                                             letterboxColor, 0.0f));
            renderer.render(
                render_flat_rect(RectF(bounds.x_max(), 0, windowSize_[0], windowSize_[1]),
                                 letterboxColor, 0.0f));
        } else {
            renderer.render(render_flat_rect(RectF(0, 0, windowSize_[0], bounds.y_min()),
                                             letterboxColor, 0.0f));
            renderer.render(
                render_flat_rect(RectF(0, bounds.y_max(), windowSize_[0], windowSize_[1]),
                                 letterboxColor, 0.0f));
        }
    }

    if (fadeFactor < 1.0f)
        return {};

    std::optional<RectI> previousScissor;
    if (scissor_) {
        previousScissor = renderer.scissor_rect();
        if (auto scissor = renderer.set_scissor_rect(scissorRect_); !scissor)
            return scissor;
    }

    auto binding = guiContext.content().pin();
    auto const& content = binding.snapshot();
    auto renderPanels = [&]() -> std::expected<void, StarException> {
        std::shared_ptr<ImageMetadataDatabase const> metadata;
        String playerSpecies = "";
        if (player_)
            playerSpecies = player_->species();

        for (auto const& panel : panels_) {
            float drawableScale = drawableScale_;
            Vec2F drawableTranslation = drawableTranslation_;
            if (panel->useCamera) {
                drawableScale *= cameraZoom_;
                drawableTranslation += cameraPan_ * drawableScale;
            }

            auto values = determine_panel_values_(panel, current_timecode_());
            if (values.completable)
                completable_ = true;
            if (values.alpha == 0)
                continue;
            if (!is_finite(values.frame) ||
                static_cast<double>(values.frame) < std::numeric_limits<int>::min() ||
                static_cast<double>(values.frame) > std::numeric_limits<int>::max())
                return std::unexpected(
                    CinematicContentError("Cinematic frame is outside the integer range"));
            if (!is_finite(values.alpha) || !is_finite(values.textPercentage) ||
                !(values.alpha >= 0 && values.alpha <= 1 && values.textPercentage >= 0 &&
                  values.textPercentage <= 1))
                return std::unexpected(
                    CinematicContentError("Invalid cinematic panel alpha or textPercentage"));
            auto frame = Star::to_string(static_cast<int>(values.frame) % panel->animationFrames);
            auto alphaColor = Color::rgba_f(1.0f, 1.0f, 1.0f, values.alpha);
            if (!metadata && !panel->drawables.empty()) {
                auto loaded = content.get<ImageMetadataDatabase>();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                metadata = std::move(*loaded);
            }
            for (auto const& d : panel->drawables) {
                auto image = d.get<String>("image");
                if (!image)
                    return std::unexpected(
                        CinematicContentError("Invalid panel image", image.error()));
                auto definition =
                    d.set("image", image->replace_tags(StringMap<String>{{"species", playerSpecies},
                                                                         {"frame", frame}}));
                if (!definition)
                    return std::unexpected(CinematicContentError("Invalid panel image definition",
                                                                 definition.error()));
                auto drawable = Drawable::create(*metadata, *definition);
                if (!drawable)
                    return std::unexpected(
                        CinematicContentError("Invalid panel drawable", drawable.error()));
                drawable->translate(offset_);
                drawable->scale(values.zoom);
                drawable->translate(values.position);
                drawable->color *= alphaColor;
                if (auto drawn = draw_drawable_(*drawable, drawableScale, drawableTranslation);
                    !drawn)
                    return drawn;
            }
            if (!panel->avatar.empty() && player_) {
                auto portraitMode = enum_value<PORTRAIT_MODE_NAMES>(panel->avatar);
                if (!portraitMode)
                    return std::unexpected(
                        CinematicContentError("Invalid panel avatar", portraitMode.error()));
                auto portrait = player_->portrait(*portraitMode);
                if (!portrait)
                    return std::unexpected(std::move(portrait.error()));
                for (auto& drawable : *portrait) {
                    drawable.translate(offset_);
                    drawable.scale(values.zoom);
                    drawable.translate(values.position);
                    drawable.color *= alphaColor;
                    if (auto drawn = draw_drawable_(drawable, drawableScale, drawableTranslation);
                        !drawn)
                        return drawn;
                }
            }
            if (!panel->text.empty()) {
                if (auto style = textPainter.set_text_style(panel->textStyle); !style)
                    return std::unexpected(std::move(style.error()));
                auto scaledPixels = [drawableScale](unsigned pixels) -> std::optional<unsigned> {
                    auto scaled = static_cast<float>(pixels) * drawableScale;
                    if (!is_finite(scaled) || scaled < 0 ||
                        static_cast<double>(scaled) > std::numeric_limits<unsigned>::max())
                        return {};
                    // Nonnegative truncation preserves the original floor to whole pixels.
                    return static_cast<unsigned>(scaled);
                };
                auto fontSize = scaledPixels(panel->textStyle.fontSize);
                if (!fontSize)
                    return std::unexpected(CinematicContentError("Invalid scaled font size"));
                textPainter.set_font_size(*fontSize);
                auto fontColor = panel->textStyle.color;
                fontColor[3] =
                    static_cast<std::uint8_t>(static_cast<float>(fontColor[3]) * values.alpha);
                textPainter.set_font_color(fontColor);
                Vec2F position =
                    (offset_ + values.position + Vec2F(panel->textPosition.pos)) * drawableScale +
                    drawableTranslation;
                TextPositioning tp(position, panel->textPosition.hAnchor,
                                   panel->textPosition.vAnchor, {}, {});
                if (panel->textPosition.wrapWidth) {
                    tp.wrapWidth = scaledPixels(*panel->textPosition.wrapWidth);
                    if (!tp.wrapWidth)
                        return std::unexpected(CinematicContentError("Invalid scaled wrap width"));
                }
                if (values.textPercentage < 1.0) {
                    if (!panel->revealLength) {
                        auto length = text::reveal_length(panel->text);
                        if (!length)
                            return std::unexpected(
                                CinematicContentError("Invalid panel text", length.error()));
                        panel->revealLength = *length;
                    }
                    tp.charLimit = static_cast<std::size_t>(
                        static_cast<float>(*panel->revealLength) * values.textPercentage);
                }
                auto text = textPainter.render_text(panel->text, tp);
                if (!text)
                    return std::unexpected(std::move(text.error()));
            }
        }
        return {};
    };
    auto panelsRendered = renderPanels();

    if (scissor_) {
        auto resetScissor = renderer.set_scissor_rect(previousScissor);
        if (!resetScissor) {
            if (!panelsRendered)
                return std::unexpected(
                    resetScissor.error().with_related(panelsRendered.error(),
                                                      "Drawing cinematic panels also failed"));
            return std::unexpected(std::move(resetScissor.error()));
        }
    }
    if (!panelsRendered) {
        if (panelsRendered.error().is<CinematicContentError>())
            return reject_content_(panelsRendered.error());
        return std::unexpected(std::move(panelsRendered.error()));
    }

    for (std::size_t i = 0; i < audioCues_.size(); ++i) {
        if (audioCues_[i].endTimecode > 0 && audioCues_[i].endTimecode <= current_timecode_()) {
            if (!activeAudio_[i])
                continue;
            activeAudio_[i]->stop();
        } else if (audioCues_[i].timecode <= current_timecode_()) {
            if (activeAudio_[i])
                continue;
            auto assets = content.get<Assets>();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto audio = (*assets)->audio(audioCues_[i].resource);
            if (!audio)
                return reject_content_(audio.error());
            auto audioInstance = AudioInstance::create(**audio);
            if (!audioInstance)
                return reject_content_(audioInstance.error());
            (*audioInstance)->set_loops(audioCues_[i].loops);
            (*audioInstance)->set_mixer_group(MixerGroup::Cinematic);
            if (auto played = mixer->play(*audioInstance); !played)
                return played;
            activeAudio_[i] = std::move(*audioInstance);
        }
    }
    return {};
}

std::expected<void, StarException> Cinematic::draw_drawable_(Drawable const& drawable,
                                                             float drawableScale,
                                                             Vec2F const& drawableTranslation) {
    auto& guiContext = guiContext_.get();
    auto renderer = guiContext.renderer();
    if (!renderer)
        return std::unexpected(std::move(renderer.error()));
    auto textureGroup = guiContext.asset_texture_group();
    if (!textureGroup)
        return std::unexpected(std::move(textureGroup.error()));

    auto& primitives = renderer->get().immediate_primitives();

    if (drawable.is_image()) {
        auto const& imagePart = drawable.image_part();
        auto texture = textureGroup->get().load_texture(imagePart.image);
        if (!texture) {
            if (texture.error().is<AssetException>())
                return std::unexpected(
                    CinematicContentError("Invalid panel texture asset", texture.error()));
            return std::unexpected(std::move(texture.error()));
        }
        auto size = Vec2F((*texture)->size());

        RectF imageRect(Vec2F(), size);

        Vec2F screenTranslation = drawable.position * drawableScale + drawableTranslation;

        Vec2F lowerLeft =
            imagePart.transformation.transform_point(Vec2F(imageRect.x_min(), imageRect.y_min())) *
                drawableScale +
            screenTranslation;
        Vec2F lowerRight =
            imagePart.transformation.transform_point(Vec2F(imageRect.x_max(), imageRect.y_min())) *
                drawableScale +
            screenTranslation;
        Vec2F upperRight =
            imagePart.transformation.transform_point(Vec2F(imageRect.x_max(), imageRect.y_max())) *
                drawableScale +
            screenTranslation;
        Vec2F upperLeft =
            imagePart.transformation.transform_point(Vec2F(imageRect.x_min(), imageRect.y_max())) *
                drawableScale +
            screenTranslation;

        Vec4B drawableColor = drawable.color.to_rgba();

        primitives.emplace_back(std::in_place_type_t<RenderQuad>(), std::move(*texture), lowerLeft,
                                Vec2F{0, 0}, lowerRight, Vec2F{size[0], 0}, upperRight,
                                Vec2F{size[0], size[1]}, upperLeft, Vec2F{0, size[1]},
                                drawableColor, 0.0f);
    } else if (!std::holds_alternative<std::monostate>(drawable.part)) {
        return std::unexpected(CinematicContentError("Cinematic drawable must be an image"));
    }
    return {};
}

void Cinematic::update_camera_(float timecode) {
    float startZoom = 1.0f;
    float startZoomTimecode = -1;
    float endZoom = startZoom;
    float endZoomTimecode = startZoomTimecode;

    Vec2F startPan = {0, 0};
    float startPanTimecode = -1;
    Vec2F endPan = startPan;
    float endPanTimecode = startPanTimecode;

    for (auto keyframe : cameraKeyFrames_) {
        if (keyframe.timecode <= timecode) {
            startZoom = keyframe.zoom;
            startZoomTimecode = keyframe.timecode;
        }
        if (endZoomTimecode < timecode) {
            endZoom = keyframe.zoom;
            endZoomTimecode = keyframe.timecode;
        }

        if (keyframe.timecode <= timecode) {
            startPan = keyframe.pan;
            startPanTimecode = keyframe.timecode;
        }
        if (endPanTimecode < timecode) {
            endPan = keyframe.pan;
            endPanTimecode = keyframe.timecode;
        }
    }

    if (startZoom == endZoom)
        cameraZoom_ = startZoom;
    else if (timecode <= startZoomTimecode)
        cameraZoom_ = startZoom;
    else if (timecode >= endZoomTimecode)
        cameraZoom_ = endZoom;
    else
        cameraZoom_ = lerp((timecode - startZoomTimecode) / (endZoomTimecode - startZoomTimecode),
                           startZoom, endZoom);

    if (startPan == endPan)
        cameraPan_ = startPan;
    else if (timecode <= startPanTimecode)
        cameraPan_ = startPan;
    else if (timecode >= endPanTimecode)
        cameraPan_ = endPan;
    else
        cameraPan_ = lerp((timecode - startPanTimecode) / (endPanTimecode - startPanTimecode),
                          startPan, endPan);
}

float Cinematic::current_timecode_() const {
    return std::min(static_cast<float>(timer_.time()) - backgroundFadeTime_,
                    completionTime_ - 2 * backgroundFadeTime_);
}

Cinematic::PanelValues Cinematic::determine_panel_values_(std::shared_ptr<Panel> panel,
                                                          float timecode) {
    if (panel->endTime != 0) {
        if (timecode > panel->endTime) {
            Cinematic::PanelValues result{};
            result.alpha = 0;
            return result;
        }
    }

    if (panel->startTime != 0) {
        if (timecode < panel->startTime) {
            Cinematic::PanelValues result{};
            result.alpha = 0;
            return result;
        } else {
            timecode -= panel->startTime;
        }
    }

    if (panel->loopTime != 0) {
        timecode = std::fmod(timecode, panel->loopTime);
    }

    float startZoom = 0;
    float startZoomTimecode = -1;
    float endZoom = startZoom;
    float endZoomTimecode = startZoomTimecode;

    float startAlpha = 0;
    float startAlphaTimecode = -1;
    float endAlpha = startAlpha;
    float endAlphaTimecode = startAlphaTimecode;

    Vec2F startPosition = {};
    float startPositionTimecode = -1;
    Vec2F endPosition = startPosition;
    float endPositionTimecode = startPositionTimecode;

    float startFrame = 0;
    float startFrameTimecode = -1;
    float endFrame = startFrame;
    float endFrameTimecode = startFrameTimecode;

    float startTextPercentage = 1;
    float startTextPercentageTimecode = -1;
    float endTextPercentage = 1;
    float endTextPercentageTimecode = -1;

    bool completable = false;

    for (auto const& keyframe : panel->keyFrames) {
        if (keyframe.complete && *keyframe.complete && keyframe.timecode <= timecode)
            completable = true;

        if (keyframe.zoom) {
            float zoom = *keyframe.zoom;
            if (keyframe.timecode <= timecode) {
                startZoom = zoom;
                startZoomTimecode = keyframe.timecode;
            }
            if (endZoomTimecode < timecode) {
                endZoom = zoom;
                endZoomTimecode = keyframe.timecode;
            }
        }

        if (keyframe.alpha) {
            float alpha = *keyframe.alpha;
            if (keyframe.timecode <= timecode) {
                startAlpha = alpha;
                startAlphaTimecode = keyframe.timecode;
            }
            if (endAlphaTimecode < timecode) {
                endAlpha = alpha;
                endAlphaTimecode = keyframe.timecode;
            }
        }

        if (keyframe.position) {
            Vec2F position = *keyframe.position;
            if (keyframe.timecode <= timecode) {
                startPosition = position;
                startPositionTimecode = keyframe.timecode;
            }
            if (endPositionTimecode < timecode) {
                endPosition = position;
                endPositionTimecode = keyframe.timecode;
            }
        }

        if (keyframe.frame) {
            float frame = *keyframe.frame;
            if (keyframe.timecode <= timecode) {
                startFrame = frame;
                startFrameTimecode = keyframe.timecode;
            }
            if (endFrameTimecode < timecode) {
                endFrame = frame;
                endFrameTimecode = keyframe.timecode;
            }
        }

        if (keyframe.textPercentage) {
            float textPercentage = *keyframe.textPercentage;
            if (keyframe.timecode <= timecode) {
                startTextPercentage = textPercentage;
                startTextPercentageTimecode = keyframe.timecode;
            }
            if (endTextPercentageTimecode < timecode) {
                endTextPercentage = textPercentage;
                endTextPercentageTimecode = keyframe.timecode;
            }
        }
    }

    Cinematic::PanelValues result;

    result.completable = completable;

    if (startZoom == endZoom)
        result.zoom = startZoom;
    else if (timecode <= startZoomTimecode)
        result.zoom = startZoom;
    else if (timecode >= endZoomTimecode)
        result.zoom = endZoom;
    else
        result.zoom = lerp((timecode - startZoomTimecode) / (endZoomTimecode - startZoomTimecode),
                           startZoom, endZoom);

    if (startAlpha == endAlpha)
        result.alpha = startAlpha;
    else if (timecode <= startAlphaTimecode)
        result.alpha = startAlpha;
    else if (timecode >= endAlphaTimecode)
        result.alpha = endAlpha;
    else
        result.alpha =
            lerp((timecode - startAlphaTimecode) / (endAlphaTimecode - startAlphaTimecode),
                 startAlpha, endAlpha);

    if (startPosition == endPosition)
        result.position = startPosition;
    else if (timecode <= startPositionTimecode)
        result.position = startPosition;
    else if (timecode >= endPositionTimecode)
        result.position = endPosition;
    else
        result.position =
            lerp((timecode - startPositionTimecode) / (endPositionTimecode - startPositionTimecode),
                 startPosition, endPosition);

    if (startFrame == endFrame)
        result.frame = startFrame;
    else if (timecode <= startFrameTimecode)
        result.frame = startFrame;
    else if (timecode >= endFrameTimecode)
        result.frame = endFrame;
    else
        result.frame =
            lerp((timecode - startFrameTimecode) / (endFrameTimecode - startFrameTimecode),
                 startFrame, endFrame);

    if (startTextPercentage == endTextPercentage)
        result.textPercentage = startTextPercentage;
    else if (timecode <= startTextPercentageTimecode)
        result.textPercentage = startTextPercentage;
    else if (timecode >= endTextPercentageTimecode)
        result.textPercentage = endTextPercentage;
    else
        result.textPercentage = lerp((timecode - startTextPercentageTimecode) /
                                         (endTextPercentageTimecode - startTextPercentageTimecode),
                                     startTextPercentage, endTextPercentage);

    return result;
}

void Cinematic::set_time(float timecode) {
    timer_.set_time(timecode + backgroundFadeTime_);
}

void Cinematic::stop() {
    timeSkips_.clear();
    cameraKeyFrames_.clear();
    panels_.clear();
    completionTime_ = 0;
    timer_.stop();
    timer_.reset();
    for (std::size_t i = 0; i < audioCues_.size(); ++i) {
        if (activeAudio_[i])
            activeAudio_[i]->stop();
    }
    audioCues_.clear();
    activeAudio_.clear();
    completable_ = false;
    suppressInput_ = false;
}

std::expected<bool, StarException> Cinematic::handle_input_event(InputEvent const& event) {
    if (completed())
        return false;
    if (std::holds_alternative<MouseButtonUpEvent>(event) ||
        std::holds_alternative<KeyUpEvent>(event))
        return false;
    if (std::holds_alternative<KeyDownEvent>(event)) {
        if (currentTimeSkip_) {
            auto timeSkip = take_optional(currentTimeSkip_);
            if (!timeSkip)
                return std::unexpected(std::move(timeSkip.error()));
            set_time(timeSkip->skipToTime);
            return true;
        } else if (skippable_ &&
                   guiContext_.get().has_action(event, InterfaceAction::CinematicSkip)) {
            stop();
            return true;
        }
    }
    return suppressInput_;
}

bool Cinematic::suppress_input() const {
    return suppressInput_ && !completed();
}

bool Cinematic::mute_sfx() const {
    return muteSfx_ && !completed();
}

bool Cinematic::mute_music() const {
    return muteMusic_ && !completed();
}

}  // namespace Star
