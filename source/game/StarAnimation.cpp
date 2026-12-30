import star.json;
import star.json_codec;
import star.json_schema;
import star.vector;
import star.json_extra;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.random;
import star.ordered_map;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.game_types;
import star.lexical_cast;

import star.drawable;
import star.asset_source;
import star.assets;
import star.image_metadata_database;
import star.root_base;
import star.configuration;
import star.root;

import star.animation;

import star.math_common;

namespace Star {

std::expected<Animation, StarException> Animation::create(Root& root, Json config,
                                                          String const& directory) {
    auto prepared = prepare_(root, std::move(config), directory);
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    prepared->initialize_variant();
    return std::move(prepared->animation);
}

#pragma float_control(precise, on, push)
std::expected<Animation::Preparation, StarException> Animation::prepare_(Root& root, Json config,
                                                                         String const& directory) {
    std::expected<Preparation, StarException> prepared(std::in_place, root);
    auto& animation = prepared->animation;
    animation.image_.script = ImageScriptScope::current();
    String sourceDirectory;
    if (directory.empty()) {
        if (config.is_type(Json::Type::String)) {
            auto path = config.as<String>();
            if (!path)
                return std::unexpected(std::move(path.error()));
            sourceDirectory = AssetPath::directory(*path);
        } else {
            sourceDirectory = "/";
        }
    }
    if (config.is_null())
        config = JsonObject();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    if (config.is_type(Json::Type::String)) {
        auto path = AssetPath::relative_to("/", config.string_ref()->get());
        auto fetched = (*assets)->json(path);
        if (!fetched)
            return std::unexpected(std::move(fetched.error()));
        animation.image_.referrer = (*assets)->origin(path);
        config = std::move(*fetched);
    } else {
        animation.image_.referrer = AssetReferenceScope::current();
    }
    auto modeName = config.get<String>("mode", "endAndDisappear");
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    auto mode = enum_value<MODE_NAMES>(*modeName);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    animation.mode_ = *mode;
    auto base = config.get<String>("frames", "");
    if (!base)
        return std::unexpected(std::move(base.error()));
    if (!base->empty()) {
        animation.appendFrame_ = !base->utf8().contains("<index>");
        auto resolved =
            AssetPath::relative_to(directory.empty() ? sourceDirectory : directory, *base);
        if (resolved.utf8().find_first_of("<:?") == std::string::npos)
            animation.image_.basePath = std::move(resolved);
        else
            animation.frameTemplate_ = std::move(resolved);
    }

    auto positiveCount = [&](String const& field,
                             std::int64_t maximum) -> std::expected<std::int64_t, StarException> {
        auto value = config.get<double>(field, 1.0);
        if (!value)
            return std::unexpected(
                std::move(value.error()).with_context("Reading Animation " + field.utf8()));
        if (!is_finite(*value) || *value < 1 || *value > static_cast<double>(maximum) ||
            *value != std::trunc(*value))
            return std::unexpected(
                JsonException::format("Animation {} must be an integer between 1 and {}", field,
                                      maximum));
        return static_cast<std::int64_t>(*value);
    };
    auto frameCount = positiveCount("frameNumber", std::numeric_limits<int>::max());
    if (!frameCount)
        return std::unexpected(std::move(frameCount.error()));
    animation.frameCount_ = static_cast<int>(*frameCount);
    auto cycle = config.get<float>("animationCycle", 1.0);
    if (!cycle)
        return std::unexpected(
            std::move(cycle.error()).with_context("Reading Animation animationCycle"));
    if (!is_finite(*cycle) || *cycle <= 0)
        return std::unexpected(
            JsonException("Animation animationCycle must be finite and positive"));
    animation.cycle_ = *cycle;
    animation.frameDuration_ = *cycle / static_cast<float>(animation.frameCount_);
    if (animation.frameDuration_ == 0)
        return std::unexpected(JsonException("Animation animationCycle / frameNumber underflows"));
    auto loops = config.get<float>("loops", 1.0);
    if (!loops)
        return std::unexpected(std::move(loops.error()).with_context("Reading Animation loops"));
    if (!is_finite(*loops) || *loops < 0)
        return std::unexpected(JsonException("Animation loops must be finite and nonnegative"));
    animation.duration_ = *cycle * *loops;
    if (!is_finite(animation.duration_))
        return std::unexpected(JsonException("Animation animationCycle * loops overflows"));
    auto angle = config.get<float>("angle", 0.0f);
    if (!angle)
        return std::unexpected(std::move(angle.error()));
    if (!is_finite(*angle))
        return std::unexpected(JsonException("Animation angle must be finite"));
    animation.angle_ = *angle;
    auto offsetConfig = config.find("offset");
    if (!offsetConfig)
        return std::unexpected(std::move(offsetConfig.error()));
    if (*offsetConfig) {
        auto offset = json_decode<Vec2F>((*offsetConfig)->get());
        if (!offset)
            return std::unexpected(
                std::move(offset.error()).with_context("Reading Animation offset"));
        if (!is_finite((*offset)[0]) || !is_finite((*offset)[1]))
            return std::unexpected(
                JsonException("Animation offset components must fit in finite floats"));
        animation.offset_ = *offset;
    }
    using namespace json_fields;
    constexpr auto APPEARANCE =
        json_read_schema(read_defaulted("centered", &Animation::centered_, true),
                         read_defaulted("processing", &Animation::processing_, {},
                                        [](Json const& value) {
                                            return value.as<String>().transform([](String text) {
                                                return DirectivesGroup(std::move(text));
                                            });
                                        }),
                         read_defaulted("color", &Animation::color_,
                                        [](Animation const&) { return Color::PALETTE_WHITE; }));
    if (auto parsed = APPEARANCE.read_into(config, animation); !parsed)
        return std::unexpected(std::move(parsed.error()));
    // The largest representable frame index is variants * frame_count - 1.
    constexpr auto FRAME_LIMIT = std::int64_t{std::numeric_limits<int>::max()} + 1;
    auto variants = positiveCount("variants", FRAME_LIMIT / *frameCount);
    if (!variants)
        return std::unexpected(std::move(variants.error()));
    prepared->maxVariant = static_cast<std::uint64_t>(*variants - 1);
    return prepared;
}
#pragma float_control(pop)

void Animation::Preparation::initialize_variant() {
    auto variant = animation.root_.get().random().uniform_uint(maxVariant);
    animation.variantOffset_ = static_cast<int>(variant * animation.frameCount_);
    animation.reset();
}

void Animation::set_angle(float angle) {
    angle_ = angle;
}

void Animation::set_processing(DirectivesGroup processing) {
    processing_ = std::move(processing);
}

void Animation::set_color(Color color) {
    color_ = color;
}

void Animation::set_tag(String name, String value) {
    if (frameTemplate_.empty())
        return;
    if (name == "index")
        automaticIndex_ = false;
    tags_[std::move(name)] = std::move(value);
    refresh_image_();
}

void Animation::clear_tags() {
    if (frameTemplate_.empty())
        return;
    tags_.clear();
    automaticIndex_ = false;
    refresh_image_();
}

std::expected<Drawable, StarException> Animation::drawable(float pixelSize) const {
    if (frame_ < 0 || (!appendFrame_ && frameTemplate_.empty()))
        return Drawable();
    auto imageMetadata = root_.get().content().get<ImageMetadataDatabase>();
    if (!imageMetadata)
        return std::unexpected(std::move(imageMetadata.error()));
    // Particle clocks and tags advance even outside the viewport. Numbered
    // sheets need a path only for samples that actually reach the painter.
    auto image = image_;
    if (frameTemplate_.empty())
        image.subPath = std::to_string(frame_);
    auto drawable = Drawable::make_animation_image(**imageMetadata, std::move(image), pixelSize,
                                                   centered_, offset_, processing_, color_);
    if (drawable && angle_ != 0)
        drawable->rotate(angle_);
    return drawable;
}

void Animation::refresh_image_() {
    if (frame_ < 0 || frameTemplate_.empty())
        return;

    auto index = automaticIndex_ || appendFrame_ ? String(std::to_string(frame_)) : String();
    auto path = frameTemplate_.lookup_tags([&](String const& key) -> String {
        if (automaticIndex_ && key == "index")
            return index;
        auto it = tags_.find(key);
        if (it != tags_.end())
            return it->second;
        return "<" + key + ">";
    });
    if (appendFrame_) {
        path.append(":");
        path.append(index);
    }
    ImageScriptScope script(image_.script);
    AssetPath next(path);
    next.referrer = std::move(image_.referrer);
    image_ = std::move(next);
}

void Animation::set_frame_(int frame) {
    if (frame == frame_ && automaticIndex_)
        return;
    if (!automaticIndex_) {
        tags_.erase("index");
        automaticIndex_ = true;
    }
    frame_ = frame;
    refresh_image_();
}

#pragma float_control(precise, on, push)
int Animation::frame_at_(float timer) const {
    float withinCycle = timer < cycle_ ? timer : std::fmod(timer, cycle_);
    float fraction = withinCycle / frameDuration_;
    // Compare before converting: even a valid sheet can have a quotient that
    // rounds to 2^31. Widen the comparison, not the legacy frame arithmetic.
    int last = frameCount_ - 1;
    if (!(fraction > 0))
        return variantOffset_;
    if (static_cast<double>(fraction) >= last)
        return variantOffset_ + last;
    return variantOffset_ + static_cast<int>(fraction);
}

float Animation::advance_timer_(float timer, float elapsed) const {
    float next = timer + elapsed;
    if (mode_ != Mode::LoopForever || (next >= 0 && next < cycle_))
        return next;
    // Avoid losing the phase when two finite clock values overflow their sum.
    if (!is_finite(next))
        return static_cast<float>(std::fmod(static_cast<double>(timer) + elapsed, cycle_));
    return std::fmod(next, cycle_);
}
#pragma float_control(pop)

void Animation::update(float dt) {
    if (completed_)
        return;
    int frame = frame_at_(timer_);
    timer_ = advance_timer_(timer_, dt);
    completed_ = mode_ != Mode::LoopForever && timer_ >= duration_;
    set_frame_(completed_ && mode_ == Mode::EndAndDisappear ? -1 : frame);
}

Animation::PlaybackState Animation::playback_state() const {
    return {timer_, completed_};
}

void Animation::sample_playback(PlaybackState const& previous, float elapsed) {
    timer_ = advance_timer_(previous.timer, elapsed);
    completed_ = previous.completed || (mode_ != Mode::LoopForever && timer_ >= duration_);
    int frame = !completed_                      ? frame_at_(timer_)
                : mode_ == Mode::EndAndDisappear ? -1
                                                 : variantOffset_ + (frameCount_ - 1);
    // Unlike a logical update, a same-frame sample preserves caller tag overrides.
    if (frame != frame_)
        set_frame_(frame);
}

bool Animation::is_complete() const {
    return completed_;
}

void Animation::reset() {
    timer_ = 0;
    completed_ = false;
    set_frame_(0);
}

}  // namespace Star
