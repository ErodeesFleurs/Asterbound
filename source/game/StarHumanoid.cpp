import star.memory;
import star.json;
import star.array;
import star.json_fields;
import star.json_extra;
import star.data_stream;
import star.game_types;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.matrix3;
import star.interpolation;
import star.vector;
import star.audio;
import star.map;
import star.set;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.optional;
import star.format;
import star.data_stream_extra;
import star.id_map;
import star.strong_typedef;
import star.casting;
import star.rpc_promise;
import star.a_star;

import star.drawable;
import star.image_metadata_database;
import star.animation;
import star.particle;
import star.event_isolation;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.item_database;
import star.inventory_types;
import star.content_runtime;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.status_types;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;
import star.armors;
import star.species_database;
import star.dance_database;
import star.particle_database;

import star.net_element_sync_group;

import star.net_compatibility;
import star.math_common;
import star.algorithm;
namespace Star {

namespace {
template <auto const& names>
auto read_humanoid_enum(Json const& value) {
    return value.string_ref().and_then([](auto text) { return enum_value<names>(text.get()); });
}
}  // namespace

std::expected<Personality, StarException> parse_personality_array(Json const& config) {
    auto idle = config.get<String>(0);
    if (!idle)
        return std::unexpected(std::move(idle.error()));
    auto armIdle = config.get<String>(1);
    if (!armIdle)
        return std::unexpected(std::move(armIdle.error()));
    auto headOffset = config.get<Vec2F>(2);
    if (!headOffset)
        return std::unexpected(std::move(headOffset.error()));
    auto armOffset = config.get<Vec2F>(3);
    if (!armOffset)
        return std::unexpected(std::move(armOffset.error()));
    return Personality{std::move(*idle), std::move(*armIdle), *headOffset, *armOffset};
}

std::expected<std::reference_wrapper<Personality>, StarException>
parse_personality(Personality& personality, Json const& config) {
    // Both null and missing fields retain the previous personality.
    auto idle = config.opt<String>("idle");
    if (!idle)
        return std::unexpected(std::move(idle.error()));
    if (*idle)
        personality.idle = std::move(**idle);
    auto armIdle = config.opt<String>("armIdle");
    if (!armIdle)
        return std::unexpected(std::move(armIdle.error()));
    if (*armIdle)
        personality.armIdle = std::move(**armIdle);

    using namespace json_fields;
    auto offsets =
        read_fields(config, defaulted("headOffset", personality.headOffset, personality.headOffset),
                    defaulted("armOffset", personality.armOffset, personality.armOffset));
    if (!offsets)
        return std::unexpected(std::move(offsets.error()));
    return std::ref(personality);
}

std::expected<Personality, StarException> parse_personality(Json const& config) {
    Personality personality;
    auto parsed = parse_personality(personality, config);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return personality;
}

Json json_from_personality(Personality const& personality) {
    return JsonObject{{"idle", personality.idle},
                      {"armIdle", personality.armIdle},
                      {"headOffset", json_from_vec2f(personality.headOffset)},
                      {"armOffset", json_from_vec2f(personality.armOffset)}};
}

HumanoidIdentity::HumanoidIdentity()
    : name("Humanoid"),
      species("human"),
      gender(Gender::Male),
      hairGroup("hair"),
      hairType("male1"),
      color(51, 117, 237, 255) {}

ImageScriptSource HumanoidIdentity::ImageSources::get(std::string_view field) const {
    auto found = fields.find(field);
    return found == fields.end() ? nullptr : found->second;
}

void HumanoidIdentity::ImageSources::set(std::string_view field, ImageScriptSource const& source) {
    if (source)
        fields.insert_or_assign(std::string(field), source);
    else if (auto found = fields.find(field); found != fields.end())
        fields.erase(found);
}

void HumanoidIdentity::record_image_changes(HumanoidIdentity const& previous) {
    auto const& source = ImageScriptScope::current();
    if (!source && imageSources.fields.empty())
        return;
    auto record = [&](std::string_view key, bool changed) {
        if (changed)
            imageSources.set(key, source);
    };
    record("name", name != previous.name);
    record("species", species != previous.species);
    record("gender", gender != previous.gender);
    record("imagePath", imagePath != previous.imagePath);
    record("hairGroup", hairGroup != previous.hairGroup);
    record("hairType", hairType != previous.hairType);
    record("facialHairGroup", facialHairGroup != previous.facialHairGroup);
    record("facialHairType", facialHairType != previous.facialHairType);
    record("facialMaskGroup", facialMaskGroup != previous.facialMaskGroup);
    record("facialMaskType", facialMaskType != previous.facialMaskType);
    record("personalityIdle", personality.idle != previous.personality.idle);
    record("personalityArmIdle", personality.armIdle != previous.personality.armIdle);
}

std::expected<HumanoidIdentity, StarException> HumanoidIdentity::create(Json config) {
    using namespace json_fields;
    HumanoidIdentity identity;
    if (config.is_null())
        return identity;

    std::optional<String> emoteDirectives;
    auto appearance =
        read_fields(config, defaulted("name", identity.name, "Humanoid"),
                    defaulted("species", identity.species, "human"),
                    defaulted("gender", identity.gender, Gender::Male,
                              read_humanoid_enum<GENDER_NAMES>),
                    defaulted("hairGroup", identity.hairGroup, "hair"),
                    defaulted("hairType", identity.hairType, "male1"),
                    defaulted("hairDirectives", identity.hairDirectives, {}, json_decode<String>),
                    defaulted("bodyDirectives", identity.bodyDirectives, {}, json_decode<String>),
                    optional("emoteDirectives", emoteDirectives));
    if (!appearance)
        return std::unexpected(std::move(appearance.error()));
    if (emoteDirectives)
        identity.emoteDirectives = std::move(*emoteDirectives);
    else
        identity.emoteDirectives = identity.bodyDirectives;

    auto details =
        read_fields(std::move(config), defaulted("facialHairGroup", identity.facialHairGroup, ""),
                    defaulted("facialHairType", identity.facialHairType, ""),
                    defaulted("facialHairDirectives", identity.facialHairDirectives, {},
                              json_decode<String>),
                    defaulted("facialMaskGroup", identity.facialMaskGroup, ""),
                    defaulted("facialMaskType", identity.facialMaskType, ""),
                    defaulted("facialMaskDirectives", identity.facialMaskDirectives, {},
                              json_decode<String>),
                    defaulted("personalityIdle", identity.personality.idle, "idle.1"),
                    defaulted("personalityArmIdle", identity.personality.armIdle, "idle.1"),
                    if_present("personalityHeadOffset", identity.personality.headOffset),
                    if_present("personalityArmOffset", identity.personality.armOffset),
                    if_present("color", identity.color,
                               [](Json const& value) {
                                   return value.as<Color>().transform(
                                       [](Color const& color) { return color.to_rgba(); });
                               }),
                    optional("imagePath", identity.imagePath));
    if (!details)
        return std::unexpected(std::move(details.error()));
    return identity;
}

std::expected<Json, StarException> HumanoidIdentity::to_json() const {
    auto checked39 = enum_name<GENDER_NAMES>(gender);
    if (!checked39)
        return std::unexpected(std::move(checked39.error()));
    auto result = JsonObject{
        {"name", name},
        {"species", species},
        {"gender", String(*checked39)},
        {"hairGroup", hairGroup},
        {"hairType", hairType},
        {"hairDirectives", hairDirectives.string()},
        {"bodyDirectives", bodyDirectives.string()},
        {"emoteDirectives", emoteDirectives.string()},
        {"facialHairGroup", facialHairGroup},
        {"facialHairType", facialHairType},
        {"facialHairDirectives", facialHairDirectives.string()},
        {"facialMaskGroup", facialMaskGroup},
        {"facialMaskType", facialMaskType},
        {"facialMaskDirectives", facialMaskDirectives.string()},
        {"personalityIdle", personality.idle},
        {"personalityArmIdle", personality.armIdle},
        {"personalityHeadOffset", json_from_vec2f(personality.headOffset)},
        {"personalityArmOffset", json_from_vec2f(personality.armOffset)},
        {"color", json_from_color(Color::rgba(color))},
    };
    if (imagePath)
        result["imagePath"] = *imagePath;
    return result;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, HumanoidIdentity& identity) {
    identity.imageSources.fields.clear();
    {
        auto checked40 = ds.read(identity.name);
        if (!checked40)
            return std::unexpected(std::move(checked40.error()));
    }
    {
        auto checked41 = ds.read(identity.species);
        if (!checked41)
            return std::unexpected(std::move(checked41.error()));
    }
    {
        auto checked42 = ds.read(identity.gender);
        if (!checked42)
            return std::unexpected(std::move(checked42.error()));
    }
    {
        auto checked43 = ds.read(identity.hairGroup);
        if (!checked43)
            return std::unexpected(std::move(checked43.error()));
    }
    {
        auto checked44 = ds.read(identity.hairType);
        if (!checked44)
            return std::unexpected(std::move(checked44.error()));
    }
    {
        auto checked45 = ds.read(identity.hairDirectives);
        if (!checked45)
            return std::unexpected(std::move(checked45.error()));
    }
    {
        auto checked46 = ds.read(identity.bodyDirectives);
        if (!checked46)
            return std::unexpected(std::move(checked46.error()));
    }
    {
        auto checked47 = ds.read(identity.emoteDirectives);
        if (!checked47)
            return std::unexpected(std::move(checked47.error()));
    }
    {
        auto checked48 = ds.read(identity.facialHairGroup);
        if (!checked48)
            return std::unexpected(std::move(checked48.error()));
    }
    {
        auto checked49 = ds.read(identity.facialHairType);
        if (!checked49)
            return std::unexpected(std::move(checked49.error()));
    }
    {
        auto checked50 = ds.read(identity.facialHairDirectives);
        if (!checked50)
            return std::unexpected(std::move(checked50.error()));
    }
    {
        auto checked51 = ds.read(identity.facialMaskGroup);
        if (!checked51)
            return std::unexpected(std::move(checked51.error()));
    }
    {
        auto checked52 = ds.read(identity.facialMaskType);
        if (!checked52)
            return std::unexpected(std::move(checked52.error()));
    }
    {
        auto checked53 = ds.read(identity.facialMaskDirectives);
        if (!checked53)
            return std::unexpected(std::move(checked53.error()));
    }
    {
        auto checked54 = ds.read(identity.personality.idle);
        if (!checked54)
            return std::unexpected(std::move(checked54.error()));
    }
    {
        auto checked55 = ds.read(identity.personality.armIdle);
        if (!checked55)
            return std::unexpected(std::move(checked55.error()));
    }
    {
        auto checked56 = ds.read(identity.personality.headOffset);
        if (!checked56)
            return std::unexpected(std::move(checked56.error()));
    }
    {
        auto checked57 = ds.read(identity.personality.armOffset);
        if (!checked57)
            return std::unexpected(std::move(checked57.error()));
    }
    {
        auto checked58 = ds.read(identity.color);
        if (!checked58)
            return std::unexpected(std::move(checked58.error()));
    }
    {
        auto checked59 = ds.read(identity.imagePath);
        if (!checked59)
            return std::unexpected(std::move(checked59.error()));
    }

    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, HumanoidIdentity const& identity) {
    {
        auto checked60 = ds.write(identity.name);
        if (!checked60)
            return std::unexpected(std::move(checked60.error()));
    }
    {
        auto checked61 = ds.write(identity.species);
        if (!checked61)
            return std::unexpected(std::move(checked61.error()));
    }
    {
        auto checked62 = ds.write(identity.gender);
        if (!checked62)
            return std::unexpected(std::move(checked62.error()));
    }
    {
        auto checked63 = ds.write(identity.hairGroup);
        if (!checked63)
            return std::unexpected(std::move(checked63.error()));
    }
    {
        auto checked64 = ds.write(identity.hairType);
        if (!checked64)
            return std::unexpected(std::move(checked64.error()));
    }
    {
        auto checked65 = ds.write(identity.hairDirectives);
        if (!checked65)
            return std::unexpected(std::move(checked65.error()));
    }
    {
        auto checked66 = ds.write(identity.bodyDirectives);
        if (!checked66)
            return std::unexpected(std::move(checked66.error()));
    }
    {
        auto checked67 = ds.write(identity.emoteDirectives);
        if (!checked67)
            return std::unexpected(std::move(checked67.error()));
    }
    {
        auto checked68 = ds.write(identity.facialHairGroup);
        if (!checked68)
            return std::unexpected(std::move(checked68.error()));
    }
    {
        auto checked69 = ds.write(identity.facialHairType);
        if (!checked69)
            return std::unexpected(std::move(checked69.error()));
    }
    {
        auto checked70 = ds.write(identity.facialHairDirectives);
        if (!checked70)
            return std::unexpected(std::move(checked70.error()));
    }
    {
        auto checked71 = ds.write(identity.facialMaskGroup);
        if (!checked71)
            return std::unexpected(std::move(checked71.error()));
    }
    {
        auto checked72 = ds.write(identity.facialMaskType);
        if (!checked72)
            return std::unexpected(std::move(checked72.error()));
    }
    {
        auto checked73 = ds.write(identity.facialMaskDirectives);
        if (!checked73)
            return std::unexpected(std::move(checked73.error()));
    }
    {
        auto checked74 = ds.write(identity.personality.idle);
        if (!checked74)
            return std::unexpected(std::move(checked74.error()));
    }
    {
        auto checked75 = ds.write(identity.personality.armIdle);
        if (!checked75)
            return std::unexpected(std::move(checked75.error()));
    }
    {
        auto checked76 = ds.write(identity.personality.headOffset);
        if (!checked76)
            return std::unexpected(std::move(checked76.error()));
    }
    {
        auto checked77 = ds.write(identity.personality.armOffset);
        if (!checked77)
            return std::unexpected(std::move(checked77.error()));
    }
    {
        auto checked78 = ds.write(identity.color);
        if (!checked78)
            return std::unexpected(std::move(checked78.error()));
    }
    {
        auto checked79 = ds.write(identity.imagePath);
        if (!checked79)
            return std::unexpected(std::move(checked79.error()));
    }

    return std::ref(ds);
}

std::expected<Humanoid::HumanoidTiming, StarException>
Humanoid::HumanoidTiming::create(Root& root, Json config) {
    HumanoidTiming timing;
    if (config.type() != Json::Type::Object) {
        auto checked80 = root.assets();
        if (!checked80)
            return std::unexpected(std::move(checked80.error()));
        auto assets = std::move(*checked80);
        auto configResult = assets->json("/humanoid.config:humanoidTiming");
        if (!configResult)
            return std::unexpected(std::move(configResult.error()));
        config = std::move(*configResult);
    }

    using namespace json_fields;
    // Require both emote tables before decoding either one.
    Json cycles;
    Json frames;
    auto fields = read_fields(std::move(config), if_present("stateCycle", timing.stateCycle),
                              if_present("stateFrames", timing.stateFrames),
                              required("emoteCycle", cycles), required("emoteFrames", frames));
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto cycleValues = cycles.as<Array<double, EMOTE_SIZE>>();
    if (!cycleValues)
        return std::unexpected(std::move(cycleValues.error()));
    auto frameValues = frames.as<Array<double, EMOTE_SIZE>>();
    if (!frameValues)
        return std::unexpected(std::move(frameValues.error()));
    for (std::size_t i = 0; i < EMOTE_SIZE; ++i) {
        auto cycle = (*cycleValues)[i];
        if (!is_finite(cycle) || cycle <= 0 || cycle > std::numeric_limits<float>::max() ||
            static_cast<float>(cycle) == 0)
            return std::unexpected(StarException(
                Star::format("Invalid emoteCycle for {}", EMOTE_DESCRIPTIONS[i].name)));
        auto count = (*frameValues)[i];
        if (!is_finite(count) || count < 1 || count > std::numeric_limits<int>::max() ||
            std::trunc(count) != count)
            return std::unexpected(StarException(
                Star::format("Invalid emoteFrames for {}", EMOTE_DESCRIPTIONS[i].name)));
        timing.emoteCycle[i] = static_cast<float>(cycle);
        timing.emoteFrames[i] = static_cast<unsigned>(count);
    }
    return timing;
}

bool Humanoid::HumanoidTiming::cyclic_state(State state) {
    switch (state) {
        case State::Walk:
        case State::Run:
        case State::Swim:
            return true;
        default:
            return false;
    }
}

bool Humanoid::HumanoidTiming::cyclic_emote_state(HumanoidEmote state) {
    auto index = static_cast<std::size_t>(state);
    return index < EMOTE_SIZE && EMOTE_DESCRIPTIONS[index].cyclic;
}

int Humanoid::HumanoidTiming::state_seq(float timer, State state) const {
    return generic_seq(timer, stateCycle[state], stateFrames[state], cyclic_state(state));
}

int Humanoid::HumanoidTiming::emote_state_seq(float timer, HumanoidEmote state) const {
    auto index = static_cast<std::size_t>(state);
    return generic_seq(timer, emoteCycle[index], emoteFrames[index],
                       EMOTE_DESCRIPTIONS[index].cyclic);
}

int Humanoid::HumanoidTiming::generic_seq(float timer, float cycle, unsigned frames,
                                          bool cyclic) const {
    if (frames <= 1 || timer <= 0)
        return 1;
    auto last =
        static_cast<int>(std::min(frames, static_cast<unsigned>(std::numeric_limits<int>::max())));
    if (timer >= cycle) {
        if (!cyclic)
            return last;
        timer = std::fmod(timer, cycle);
    }
    // Preserve the original float rounding for ordinary configurations. Widen
    // only when the numerator could overflow before division brings it back.
    if (timer >= 0x1p95f) [[unlikely]] {
        double frame = static_cast<double>(timer) * frames / cycle;
        if (!is_finite(frame) || frame <= 0)
            return 1;
        return frame >= last - 1 ? last : static_cast<int>(frame) + 1;
    }
    float frame = timer * frames / cycle;
    // For nonnegative IEEE floats the bits are ordered by magnitude. One
    // comparison excludes negatives, nonfinite values and the int overflow
    // boundary (INT_MAX itself rounds up as a float).
    auto bits = std::bit_cast<std::uint32_t>(frame);
    if (bits >= std::bit_cast<std::uint32_t>(0x1p31f)) [[unlikely]]
        return bits < std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity()) ? last
                                                                                           : 1;
    return std::min(static_cast<int>(frame), last - 1) + 1;
}

Humanoid::Humanoid(Root& root) : root_(root) {
    fashion_ = std::make_shared<Fashion>();

    twoHanded_ = false;
    primaryHand_.holdingItem = false;
    altHand_.holdingItem = false;

    movingBackwards_ = false;
    altHand_.angle = 0;
    facingDirection_ = Direction::Left;
    headRotationTarget_ = headRotation_ = rotation_ = 0;
    scale_ = Vec2F::filled(1.f);
    drawVaporTrail_ = false;
    state_ = State::Idle;
    emoteState_ = HumanoidEmote::Idle;

    primaryHand_.angle = 0;
}

std::expected<std::shared_ptr<Humanoid>, StarException> Humanoid::create(Root& root) {
    auto humanoid = std::shared_ptr<Humanoid>(new Humanoid(root));
    auto timing = HumanoidTiming::create(root, {});
    if (!timing)
        return std::unexpected(std::move(timing.error()));
    humanoid->config_.timing = std::move(*timing);
    auto animator = NetworkedAnimator::create(root);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    humanoid->networkedAnimator_ = std::move(*animator);
    return humanoid;
}

std::expected<std::shared_ptr<Humanoid>, StarException> Humanoid::create(Humanoid const& source) {
    auto animator = NetworkedAnimator::create(*source.networkedAnimator_);
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    auto humanoid = std::shared_ptr<Humanoid>(new Humanoid(source));
    humanoid->networkedAnimator_ = std::move(*animator);
    return humanoid;
}

std::expected<std::shared_ptr<Humanoid>, StarException> Humanoid::create(Root& root,
                                                                         Json const& config) {
    auto humanoid = create(root);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    (*humanoid)->baseConfig_ = config;
    auto loaded = (*humanoid)->load_config(JsonObject());
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto animated = (*humanoid)->load_animation();
    if (!animated)
        return std::unexpected(std::move(animated.error()));
    return humanoid;
}

std::expected<std::shared_ptr<Humanoid>, StarException>
Humanoid::create(Root& root, HumanoidIdentity const& identity, JsonObject parameters, Json config,
                 std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) {
    auto humanoid = create(root);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    auto database = root.content().get<SpeciesDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto base = (*database)->humanoid_config(identity, std::move(parameters), std::move(config),
                                             itemCatalog);
    if (!base)
        return std::unexpected(std::move(base.error()));
    (*humanoid)->identity_ = identity;
    (*humanoid)->baseConfig_ = std::move(*base);
    auto loaded = (*humanoid)->load_config(JsonObject());
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto animated = (*humanoid)->load_animation();
    if (!animated)
        return std::unexpected(std::move(animated.error()));
    auto identified = (*humanoid)->set_identity(identity);
    if (!identified)
        return std::unexpected(std::move(identified.error()));
    return humanoid;
}

std::expected<void, StarException> Humanoid::set_identity(HumanoidIdentity const& identity) {
    auto result = resolve_identity_(identity, templates_);
    if (!result)
        return result;
    identity_ = identity;
    identityReady_ = true;
    return {};
}

namespace {
String humanoid_directory(HumanoidIdentity const& identity) {
    auto const& path =
        identity.imagePath && !identity.imagePath->empty() ? *identity.imagePath : identity.species;
    return Star::format("/humanoid/{}/", path);
}
}  // namespace

std::expected<void, StarException> Humanoid::resolve_identity_(HumanoidIdentity const& identity,
                                                               IdentityTemplates const& templates) {
    auto gender = enum_name<GENDER_NAMES>(identity.gender);
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    String genderName(*gender);
    auto directory = humanoid_directory(identity);
    StringMap<String> tags = templates.tags;
    auto sources = templates.tagSources;
    auto setField = [&](String const& key, String const& text) {
        tags.set(key, text);
        sources.set(key.utf8(), identity.imageSources.get(key.utf8()));
    };
    auto setDirectives = [&](String const& key, Directives const& directives) {
        tags.set(key, directives.string());
        sources.set(key.utf8(), directives.script_source());
    };
    setField("name", identity.name);
    setField("species", identity.species);
    setField("gender", genderName);
    setField("hairGroup", identity.hairGroup);
    setField("hairType", identity.hairType);
    setDirectives("hairDirectives", identity.hairDirectives);
    setDirectives("bodyDirectives", identity.bodyDirectives);
    setDirectives("emoteDirectives", identity.emoteDirectives);
    setField("facialHairGroup", identity.facialHairGroup);
    setField("facialHairType", identity.facialHairType);
    setDirectives("facialHairDirectives", identity.facialHairDirectives);
    setField("facialMaskGroup", identity.facialMaskGroup);
    setField("facialMaskType", identity.facialMaskType);
    setDirectives("facialMaskDirectives", identity.facialMaskDirectives);
    setField("personalityIdle", identity.personality.idle);
    setField("personalityArmIdle", identity.personality.armIdle);
    auto directorySource = identity.imageSources.get(
        identity.imagePath && !identity.imagePath->empty() ? "imagePath" : "species");

    // An empty identity component disables the whole template, not just the
    // substring (e.g. a bald character must not request "hair/.png").
    auto expand = [&](String const& text, ImageScriptSource& source) {
        bool valid = true;
        auto resolved = text.maybe_lookup_tags_view([&](StringView key) -> StringView {
            auto value = tags.find_ref(key);
            if (!value)
                return StringView("default");
            valid &= !value->get().empty();
            if (auto replacement = sources.get(key.utf8()))
                source = std::move(replacement);
            return StringView(value->get());
        });
        if (!valid)
            return String{};
        return resolved ? std::move(*resolved) : text;
    };
    auto absolute = [&](String value) {
        if (value.empty() || value.utf8().front() == '/')
            return value;
        return directory + value;
    };

    // Keep authored relative tags for custom animators unless this identity
    // moved to another asset directory without rebuilding the animator.
    bool const rebase = useAnimation_ && directory != animationDirectory_;
    Framesets normal;
    std::shared_ptr<Framesets> flipped;
    List<DirectionalTag> directions;
    auto resolve = [&](String const& name, String const& leftName, String const& fallback,
                       String Framesets::* field) {
        auto part = std::string_view(name.utf8());
        part.remove_suffix(std::string_view("Frameset").size());
        auto entry = templates.framesets.find_ref(name);
        auto source = templates.framesetSources.get(name.utf8());
        auto value = expand(entry ? entry->get() : fallback, source);
        if (!source && !value.empty() && value.utf8().front() != '/')
            source = directorySource;
        normal.*field = absolute(value);
        normal.sources.set(part, source);
        if (rebase)
            value = normal.*field;
        if (flipped) {
            (*flipped).*field = normal.*field;
            flipped->sources.set(part, source);
        }
        auto alternate = templates.framesets.find_ref(leftName);
        if (alternate) {
            auto leftSource = templates.framesetSources.get(leftName.utf8());
            auto left = expand(alternate->get(), leftSource);
            if (!leftSource && !left.empty() && left.utf8().front() != '/')
                leftSource = directorySource;
            auto path = absolute(left);
            if (rebase)
                left = path;
            if (path != normal.*field || leftSource != source) {
                if (!flipped)
                    flipped = std::make_shared<Framesets>(normal);
                (*flipped).*field = std::move(path);
                flipped->sources.set(part, leftSource);
            }
            if (useAnimation_) {
                tags.set(leftName, left);
                sources.set(leftName.utf8(), leftSource);
                if (left != value || leftSource != source)
                    directions.push_back({name, value, std::move(left), source, leftSource});
            }
        }
        if (useAnimation_) {
            tags.set(name, std::move(value));
            sources.set(name.utf8(), source);
        }
    };
    resolve("bodyFrameset", "bodyFlippedFrameset", "<gender>body.png", &Framesets::body);
    resolve("headFrameset", "headFlippedFrameset", "<gender>head.png", &Framesets::head);
    resolve("emoteFrameset", "emoteFlippedFrameset", "emote.png", &Framesets::emote);
    resolve("frontArmFrameset", "frontArmFlippedFrameset", "frontarm.png", &Framesets::frontArm);
    resolve("backArmFrameset", "backArmFlippedFrameset", "backarm.png", &Framesets::backArm);
    resolve("hairFrameset", "hairFlippedFrameset", "<hairGroup>/<hairType>.png", &Framesets::hair);
    resolve("facialHairFrameset", "facialHairFlippedFrameset",
            "<facialHairGroup>/<facialHairType>.png", &Framesets::facialHair);
    resolve("facialMaskFrameset", "facialMaskFlippedFrameset",
            "<facialMaskGroup>/<facialMaskType>.png", &Framesets::facialMask);
    resolve("bodyMaskFrameset", "bodyMaskFlippedFrameset", "mask/<gender>body.png",
            &Framesets::bodyMask);
    resolve("bodyHeadMaskFrameset", "bodyHeadMaskFlippedFrameset", "headmask/<gender>body.png",
            &Framesets::bodyHeadMask);
    resolve("vaporTrailFrameset", "vaporTrailFlippedFrameset", "/humanoid/any/flames.png",
            &Framesets::vaporTrail);

    if (useAnimation_) {
        auto& animator = *networkedAnimator_;
        auto head = animator.get_local_transformation_group("personalityHeadOffset");
        if (!head)
            return std::unexpected(std::move(head.error()));
        auto arm = animator.get_local_transformation_group("personalityArmOffset");
        if (!arm)
            return std::unexpected(std::move(arm.error()));
        auto const& left = flipped ? *flipped : normal;
        auto maskTag = [&](String const& name, std::string_view part, String const& rightValue,
                           String const& leftValue) {
            auto source = normal.sources.get(part);
            auto leftSource = left.sources.get(part);
            tags.set(name, rightValue);
            sources.set(name.utf8(), source);
            if (rightValue != leftValue || source != leftSource)
                directions.push_back({name, rightValue, leftValue, source, leftSource});
        };
        if (animator.const_parts().contains("bodyHead")) {
            maskTag("bodyHeadMaskPath", "bodyHeadMask", normal.bodyHeadMask, left.bodyHeadMask);
            maskTag("bodyHeadSource", "body", normal.bodyHeadMask.empty() ? String{} : normal.body,
                    left.bodyHeadMask.empty() ? String{} : left.body);
        }
        maskTag("bodyMaskPath", "bodyMask", normal.bodyMask, left.bodyMask);
        // Custom animation tags can also depend on the animator's own global,
        // part and state tags. Stage them before changing the live pose.
        auto sample = animator.sample(1.f);
        bool staged = false;
        for (auto const& [name, value] : templates.framesets) {
            if (tags.contains(name))
                continue;
            if (!staged) {
                for (auto const& [key, text] : tags) {
                    ImageScriptScope source(sources.get(key.utf8()));
                    sample.set_local_tag(key, text);
                }
                staged = true;
            }
            auto key = sample.apply_part_tags("anchor", name);
            if (!key)
                return std::unexpected(std::move(key.error()));
            auto text = sample.apply_part_tags("anchor", value);
            if (!text)
                return std::unexpected(std::move(text.error()));
            auto script = templates.framesetSources.get(name.utf8());
            sources.set(key->utf8(), script);
            ImageScriptScope source(std::move(script));
            sample.set_local_tag(*key, *text);
            tags.set(std::move(*key), std::move(*text));
        }
        if (auto result =
                animator.set_local_transformation_group("personalityHeadOffset",
                                                        Mat3F::translation(
                                                            identity.personality.headOffset /
                                                            TILE_PIXELS));
            !result)
            return result;
        if (auto result =
                animator.set_local_transformation_group("personalityArmOffset",
                                                        Mat3F::translation(
                                                            identity.personality.armOffset /
                                                            TILE_PIXELS));
            !result)
            return result;
        for (auto const& [name, value] : templates_.tags)
            if (!tags.contains(name))
                animator.set_local_tag(name);
        for (auto const& [name, value] : templates_.framesets)
            if (!tags.contains(name))
                animator.set_local_tag(name);
        for (auto const& [key, value] : tags) {
            ImageScriptScope source(sources.get(key.utf8()));
            animator.set_local_tag(key, value);
        }
        if (facingDirection_ == Direction::Left)
            for (auto const& tag : directions) {
                ImageScriptScope source(tag.leftSource);
                animator.set_local_tag(tag.name, tag.left);
            }
    }
    directionalTags_ = std::move(directions);
    framesets_ = std::move(normal);
    flippedFramesets_ = std::move(flipped);
    return {};
}

HumanoidIdentity const& Humanoid::identity() const {
    return identity_;
}

std::expected<void, StarException> Humanoid::set_humanoid_parameters(JsonObject parameters) {
    auto base = json_merge(baseConfig_, std::move(parameters));
    auto applied = apply_config_(json_merge(base, mergeConfig_));
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    baseConfig_ = std::move(base);
    return {};
}

std::expected<bool, StarException> Humanoid::load_config(Json merger,
                                                         std::optional<bool> unchangedBodyHidden) {
    if (mergeConfig_ == merger) {
        // Armor can change its hide-body flag without changing its config overlay.
        if (unchangedBodyHidden)
            config_.bodyHidden = *unchangedBodyHidden;
        return false;
    }
    auto applied = apply_config_(json_merge(baseConfig_, merger));
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    mergeConfig_ = std::move(merger);
    return *applied;
}

std::expected<bool, StarException> Humanoid::apply_config_(Json const& config) {
    using namespace json_fields;
    auto timing = [this](Json const& value) -> std::expected<HumanoidTiming, StarException> {
        // Reject non-objects here instead of falling back to root assets.
        if (auto object = value.object_ref(); !object)
            return std::unexpected(std::move(object.error()));
        return HumanoidTiming::create(root_, value);
    };
    auto pixelVector = [](Json const& value) {
        return value.as<Vec2F>().transform([](Vec2F offset) { return offset / TILE_PIXELS; });
    };
    auto scalar = [](Json const& value) {
        return value.as<double>().transform(
            [](double pixels) { return static_cast<float>(pixels / TILE_PIXELS); });
    };
    auto pixelsList = [&](Json const& value) { return json_to_list<float>(value, scalar); };

    Config next;
    auto fields =
        read_fields(config, required("humanoidTiming", next.timing, timing),
                    required("globalOffset", next.globalOffset, pixelVector),
                    required("headRunOffset", next.headRunOffset, pixelVector),
                    required("headSwimOffset", next.headSwimOffset, pixelVector),
                    required("runFallOffset", next.runFallOffset, scalar),
                    required("duckOffset", next.duckOffset, scalar),
                    required("headDuckOffset", next.headDuckOffset, pixelVector),
                    required("sitOffset", next.sitOffset, scalar),
                    required("layOffset", next.layOffset, scalar),
                    required("headSitOffset", next.headSitOffset, pixelVector),
                    required("headLayOffset", next.headLayOffset, pixelVector),
                    required("recoilOffset", next.recoilOffset, pixelVector),
                    required("mouthOffset", next.mouthOffset, pixelVector),
                    required("feetOffset", next.feetOffset, pixelVector),
                    defaulted("bodyFullbright", next.bodyFullbright, false),
                    defaulted("useBodyMask", next.useBodyMask, false),
                    defaulted("useBodyHeadMask", next.useBodyHeadMask, false),
                    required("headArmorOffset", next.headArmorOffset, pixelVector),
                    required("chestArmorOffset", next.chestArmorOffset, pixelVector),
                    required("legsArmorOffset", next.legsArmorOffset, pixelVector),
                    required("backArmorOffset", next.backArmorOffset, pixelVector),
                    defaulted("bodyHidden", next.bodyHidden, false),
                    required("armWalkSeq", next.armWalkSeq), required("armRunSeq", next.armRunSeq),
                    required("walkBob", next.walkBob, pixelsList),
                    required("runBob", next.runBob, pixelsList),
                    required("swimBob", next.swimBob, pixelsList),
                    required("jumpBob", next.jumpBob, scalar),
                    required("frontArmRotationCenter", next.frontArmRotationCenter, pixelVector),
                    required("backArmRotationCenter", next.backArmRotationCenter, pixelVector),
                    required("frontHandPosition", next.frontHandPosition, pixelVector),
                    required("backArmOffset", next.backArmOffset, pixelVector),
                    required("vaporTrailFrames", next.vaporTrailFrames, json_decode<std::int64_t>),
                    required("vaporTrailCycle", next.vaporTrailCycle),
                    required("deathParticles", next.defaultDeathParticles),
                    required("particleEmitters", next.particleEmitters),
                    required("movementParameters", next.defaultMovementParameters),
                    optional("playerMovementParameters", next.playerMovementParameters),
                    defaulted("headRotationCenter", next.headRotationCenter,
                              Vec2F(0, -2) / TILE_PIXELS, pixelVector));
    if (!fields)
        return std::unexpected(std::move(fields.error()));

    IdentityTemplates templates;
    auto parsed = read_fields(config, defaulted("identityTags", templates.tags, {}),
                              defaulted("identityFramesetTags", templates.framesets, {}));
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    if (templates.tags != templates_.tags || templates.framesets != templates_.framesets) {
        auto retain = [](auto const& values, auto const& oldValues, auto& sources,
                         auto const& oldSources) {
            if (!ImageScriptScope::current() && oldSources.fields.empty())
                return;
            for (auto const& [key, value] : values) {
                auto previous = oldValues.find_ref(key);
                sources.set(key.utf8(), previous && previous->get() == value
                                            ? oldSources.get(key.utf8())
                                            : ImageScriptScope::current());
            }
        };
        retain(templates.tags, templates_.tags, templates.tagSources, templates_.tagSources);
        retain(templates.framesets, templates_.framesets, templates.framesetSources,
               templates_.framesetSources);
        if (identityReady_) {
            auto resolved = resolve_identity_(identity_, templates);
            if (!resolved)
                return std::unexpected(std::move(resolved.error()));
        }
        templates_ = std::move(templates);
    }

    bool movementChanged = next.defaultMovementParameters != config_.defaultMovementParameters ||
                           next.playerMovementParameters != config_.playerMovementParameters;
    config_ = std::move(next);
    return movementChanged;
}

std::expected<void, StarException> Humanoid::load_animation() {
    using namespace json_fields;
    auto animation = baseConfig_.opt("animation");
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    useAnimation_ = animation->has_value();

    auto scripts = baseConfig_.get<List<String>>("animationScripts", List<String>{});
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    animationScripts_ = std::move(*scripts);

    animationStates_.clear();
    animationStatesBackwards_.clear();
    emoteAnimationStates_.clear();
    portraitAnimationStates_.clear();

    if (!useAnimation_) {
        auto animator = NetworkedAnimator::create(root_);
        if (!animator)
            return std::unexpected(std::move(animator.error()));
        networkedAnimator_ = std::move(*animator);
        return {};
    }

    auto animationPath = humanoid_directory(identity_);
    auto animator = NetworkedAnimator::create(root_, **animation, animationPath);
    if (!animator)
        return std::unexpected(animator.error().with_context(
            Star::format("Loading humanoid animation: Humanoid species '{}'", identity_.species)));
    networkedAnimator_ = std::move(*animator);
    animationDirectory_ = std::move(animationPath);
    networkedAnimator_->set_flipped(facingDirection_ == Direction::Left);

    auto hands =
        read_fields(baseConfig_, defaulted("frontHandItemPart", frontItemPart_, "frontHandItem"),
                    defaulted("backHandItemPart", backItemPart_, "backHandItem"));
    if (!hands)
        return std::unexpected(std::move(hands.error()));

    struct PointBinding {
        std::pair<String, String>& target;
        std::string_view key;
        std::string_view part;
        std::string_view point;
    };
    for (auto const& [target, key, part, point] : std::initializer_list<
             PointBinding>{{headRotationPoint_, "headRotationPart", "head", "rotationCenter"},
                           {frontArmRotationPoint_, "frontArmRotationPart", "frontArm",
                            "rotationCenter"},
                           {backArmRotationPoint_, "backArmRotationPart", "backArm",
                            "rotationCenter"},
                           {mouthOffsetPoint_, "mouthOffsetPart", "head", "mouthOffset"},
                           {feetOffsetPoint_, "feetOffsetPart", "body", "feetOffset"},
                           {throwPoint_, "throwPart", "head", "mouthOffset"},
                           {interactPoint_, "interactPart", "body", "interact"}}) {
        // A failed point lookup must not install half a binding.
        std::pair<String, String> binding;
        auto fields = read_fields(baseConfig_, defaulted(key, binding.first, part),
                                  defaulted(String(key) + "Point", binding.second, point));
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        target = std::move(binding);
    }

    // Select the layout after resolving includes. Bind names, not the current frame's
    // point value: a part can supply a point only in some states.
    auto const& parts = networkedAnimator_->const_parts();
    constexpr std::string_view SHARED_PART = "chestLegsCosmetic";
    bool const shared = parts.contains(SHARED_PART);
    for (auto const& [target, key, part, sharedPoint] : std::initializer_list<
             PointBinding>{{headArmorOffsetPoint_, "headArmorOffsetPart", "headCosmetic", {}},
                           {chestArmorOffsetPoint_, "chestArmorOffsetPart", "chestCosmetic",
                            "chestArmorOffset"},
                           {legsArmorOffsetPoint_, "legsArmorOffsetPart", "legsCosmetic",
                            "legsArmorOffset"},
                           {backArmorOffsetPoint_, "backArmorOffsetPart", "backCosmetic", {}}}) {
        std::pair<String, String> binding;
        std::optional<String> point;
        auto defaultPart = shared && !sharedPoint.empty() ? SHARED_PART : part;
        auto fields = read_fields(baseConfig_, defaulted(key, binding.first, defaultPart),
                                  optional(String(key) + "Point", point));
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        auto definition = parts.find_ref(binding.first);
        if (!definition) {
            target = {};
            continue;
        }
        if (point)
            binding.second = std::move(*point);
        else if (!sharedPoint.empty() && binding.first != part &&
                 (shared || definition->get().partProperties.contains(sharedPoint)))
            binding.second = sharedPoint;
        else
            binding.second = "armorOffset";
        target = std::move(binding);
    }

    auto readArgs = [](Json const& value) -> std::expected<AnimationStateArgs, StarException> {
        auto args = value.array_ref();
        if (!args)
            return std::unexpected(std::move(args.error()));
        auto state = args->get().at(0).and_then(json_decode<String>);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto startNew = args->get().at(1).and_then(json_decode<bool>);
        if (!startNew)
            return std::unexpected(std::move(startNew.error()));
        auto reverse = args->get().at(2).and_then(json_decode<bool>);
        if (!reverse)
            return std::unexpected(std::move(reverse.error()));
        return AnimationStateArgs{std::move(*state), *startNew, *reverse};
    };
    auto readStates = [&](String const& key, auto& states,
                          auto decodeState) -> std::expected<void, StarException> {
        auto groups = baseConfig_.opt(key);
        if (!groups)
            return std::unexpected(std::move(groups.error()));
        if (!*groups)
            return {};
        auto entries = (**groups).object_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& [name, group] : entries->get()) {
            auto animations = json_to_map_v<AnimationGroup>(group, readArgs);
            if (!animations)
                return std::unexpected(std::move(animations.error()));
            auto state = decodeState(name);
            if (!state)
                return std::unexpected(std::move(state.error()));
            states.set(*state, std::move(*animations));
        }
        return {};
    };
    if (auto result = readStates("stateAnimations", animationStates_, enum_value<STATE_NAMES>);
        !result)
        return result;
    if (auto result = readStates("stateAnimationsBackwards", animationStatesBackwards_,
                                 enum_value<STATE_NAMES>);
        !result)
        return result;
    if (auto result =
            readStates("emoteAnimations", emoteAnimationStates_, enum_value<EMOTE_FRAME_NAMES>);
        !result)
        return result;
    if (auto result = readStates("portraitAnimations", portraitAnimationStates_,
                                 enum_value<PORTRAIT_MODE_NAMES>);
        !result)
        return result;
    if (identityReady_)
        return resolve_identity_(identity_, templates_);
    return {};
}

void Humanoid::wearable_removed_(Wearable const& wearable) {
    auto& fashion = *fashion_;

    auto setTags = [&](HashMap<String, WornAny::Tag> const& tags) {
        if (useAnimation_)
            for (auto const& tag : tags) {
                networkedAnimator_->set_local_tag(tag.first);
            }
    };

    if (std::holds_alternative<WornHead>(wearable)) {
        auto const& head = std::get<WornHead>(wearable);
        fashion.wornHeadsChanged = true;
        if (!head.maskDirectives.empty())
            fashion.helmetMasksChanged = true;
        setTags(head.animationTags);
    } else if (std::holds_alternative<WornChest>(wearable)) {
        fashion.wornChestsLegsChanged = true;
        setTags(std::get<WornChest>(wearable).animationTags);
    } else if (std::holds_alternative<WornLegs>(wearable)) {
        fashion.wornChestsLegsChanged = true;
        setTags(std::get<WornLegs>(wearable).animationTags);
    } else if (std::holds_alternative<WornBack>(wearable)) {
        fashion.wornBacksChanged = true;
        setTags(std::get<WornBack>(wearable).animationTags);
    }
}

std::expected<void, StarException> Humanoid::remove_wearable(std::uint8_t slot) {
    auto& fashion = *fashion_;
    auto checked245 = fashion.wearables.at(slot);
    if (!checked245)
        return std::unexpected(std::move(checked245.error()));
    Wearable& current = checked245->get();
    wearable_removed_(current);
    current.emplace<0>();
    return {};
}

namespace {
std::expected<void, StarException> load_wearable_tags(Humanoid::WornAny& worn,
                                                      ArmorItem const& armor, std::uint8_t slot,
                                                      NetworkedAnimator const& animator,
                                                      String const& part, std::string_view layer) {
    auto equipment = enum_name<EQUIPMENT_SLOT_NAMES>(static_cast<EquipmentSlot>(slot));
    if (!equipment)
        return std::unexpected(std::move(equipment.error()));
    worn.renderPart = asset_render_part(layer, *equipment, armor.name_ref().utf8());
    auto tags = armor.instance_value("humanoidAnimationTags", JsonObject());
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    auto entries = tags->object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    if (entries->get().empty())
        return {};
    // A part without a position still supplies its own frame and tags. With no
    // such part, use the same global tag context as identity framesets.
    static String const anchor = "anchor";
    if (part.empty() && !animator.const_parts().contains(anchor))
        return {};
    auto const& tagPart = part.empty() ? anchor : part;
    auto slotName = Star::to_string(slot + 1);
    for (auto const& [key, value] : entries->get()) {
        auto name = key.replace("<slot>", slotName);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto resolvedName = animator.apply_part_tags(tagPart, std::move(*name));
        if (!resolvedName)
            return std::unexpected(std::move(resolvedName.error()));
        auto text = value.as<String>();
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto expanded = text->replace("<directory>", armor.directory());
        if (!expanded)
            return std::unexpected(std::move(expanded.error()));
        auto resolvedValue = animator.apply_part_tags(tagPart, std::move(*expanded));
        if (!resolvedValue)
            return std::unexpected(std::move(resolvedValue.error()));
        worn.animationTags.set(std::move(*resolvedName), std::move(*resolvedValue));
    }
    return {};
}
}  // namespace

std::expected<void, StarException>
Humanoid::set_wearable_from_head(std::uint8_t slot, HeadArmor const& head, Gender gender) {
    auto& fashion = *fashion_;
    auto checked246 = fashion.wearables.at(slot);
    if (!checked246)
        return std::unexpected(std::move(checked246.error()));
    Wearable& current = checked246->get();
    if (std::holds_alternative<WornHead>(current)) {
        auto const& previous = std::get<WornHead>(current);
        auto const& mask = head.mask_directives();
        fashion.helmetMasksChanged |= previous.maskDirectives != mask ||
                                      previous.maskDirectives.script_source() != mask.script_source();
        // Replacing a slot in place also replaces the local tag writer.
        fashion.wornHeadsChanged |= useAnimation_;
    } else {
        wearable_removed_(current);
        fashion.wornHeadsChanged = true;
        fashion.helmetMasksChanged |= !head.mask_directives().empty();
    }
    auto& wornHead = current.emplace<WornHead>();
    wornHead.directives = head.directives(facingDirection_ == Direction::Left);
    wornHead.fullbright = head.fullbright();
    wornHead.frameset = head.frameset(gender);
    wornHead.maskDirectives = head.mask_directives();
    wornHead.animationTags.clear();
    wornHead.animationTags.set(Star::format("headCosmetic{}Frameset", slot + 1), wornHead.frameset);
    wornHead.animationTags.set(Star::format("headCosmetic{}Directives", slot + 1),
                               {wornHead.directives.string(), wornHead.directives.script_source()});
    return load_wearable_tags(wornHead, head, slot, *networkedAnimator_, headArmorOffsetPoint_.first,
                              "headArmor");
}

std::expected<void, StarException>
Humanoid::set_wearable_from_chest(std::uint8_t slot, ChestArmor const& chest, Gender gender) {
    auto& fashion = *fashion_;
    auto checked253 = fashion.wearables.at(slot);
    if (!checked253)
        return std::unexpected(std::move(checked253.error()));
    Wearable& current = checked253->get();
    if (!std::holds_alternative<WornChest>(current) && !std::holds_alternative<WornLegs>(current)) {
        wearable_removed_(current);
        fashion.wornChestsLegsChanged = true;
    }

    fashion.wornChestsLegsChanged |= useAnimation_;
    auto& wornChest = current.emplace<WornChest>();
    wornChest.directives = chest.directives(facingDirection_ == Direction::Left);
    wornChest.fullbright = chest.fullbright();
    wornChest.frameset = chest.body_frameset(gender);
    wornChest.backSleeveFrameset = chest.back_sleeve_frameset(gender);
    wornChest.frontSleeveFrameset = chest.front_sleeve_frameset(gender);
    wornChest.animationTags.clear();
    wornChest.animationTags.set(Star::format("chestCosmetic{}Frameset", slot + 1),
                                wornChest.frameset);
    wornChest.animationTags.set(Star::format("frontSleeve{}Frameset", slot + 1),
                                wornChest.frontSleeveFrameset);
    wornChest.animationTags.set(Star::format("backSleeve{}Frameset", slot + 1),
                                wornChest.backSleeveFrameset);
    wornChest.animationTags.set(Star::format("chestCosmetic{}Directives", slot + 1),
                                {wornChest.directives.string(), wornChest.directives.script_source()});
    auto loaded = load_wearable_tags(wornChest, chest, slot, *networkedAnimator_,
                                     chestArmorOffsetPoint_.first, "chestArmor");
    if (!loaded || useAnimation_)
        return loaded;
    auto const& source = *wornChest.renderPart;
    if (!wornChest.frontSleeveFrameset.empty())
        wornChest.frontSleevePart = asset_render_part("frontSleeve", source.slot, source.item);
    if (!wornChest.backSleeveFrameset.empty())
        wornChest.backSleevePart = asset_render_part("backSleeve", source.slot, source.item);
    return {};
}

std::expected<void, StarException>
Humanoid::set_wearable_from_legs(std::uint8_t slot, LegsArmor const& legs, Gender gender) {
    auto& fashion = *fashion_;
    auto checked260 = fashion.wearables.at(slot);
    if (!checked260)
        return std::unexpected(std::move(checked260.error()));
    Wearable& current = checked260->get();
    if (!std::holds_alternative<WornChest>(current) && !std::holds_alternative<WornLegs>(current)) {
        wearable_removed_(current);
        fashion.wornChestsLegsChanged = true;
    }

    fashion.wornChestsLegsChanged |= useAnimation_;
    auto& wornLegs = current.emplace<WornLegs>();
    wornLegs.directives = legs.directives(facingDirection_ == Direction::Left);
    wornLegs.fullbright = legs.fullbright();
    wornLegs.frameset = legs.frameset(gender);
    wornLegs.animationTags.clear();
    wornLegs.animationTags.set(Star::format("legsCosmetic{}Frameset", slot + 1), wornLegs.frameset);
    wornLegs.animationTags.set(Star::format("legsCosmetic{}Directives", slot + 1),
                               {wornLegs.directives.string(), wornLegs.directives.script_source()});
    return load_wearable_tags(wornLegs, legs, slot, *networkedAnimator_, legsArmorOffsetPoint_.first,
                              "legsArmor");
}

std::expected<void, StarException>
Humanoid::set_wearable_from_back(std::uint8_t slot, BackArmor const& back, Gender gender) {
    auto& fashion = *fashion_;
    auto checked267 = fashion.wearables.at(slot);
    if (!checked267)
        return std::unexpected(std::move(checked267.error()));
    Wearable& current = checked267->get();
    if (!std::holds_alternative<WornBack>(current)) {
        wearable_removed_(current);
        fashion.wornBacksChanged = true;
    }

    fashion.wornBacksChanged |= useAnimation_;
    auto& wornBack = current.emplace<WornBack>();
    wornBack.directives = back.directives(facingDirection_ == Direction::Left);
    wornBack.fullbright = back.fullbright();
    wornBack.frameset = back.frameset(gender);
    auto checked268 = back.instance_value("rotateWithHead", false);
    if (!checked268)
        return std::unexpected(std::move(checked268.error()));
    auto checked269 = std::move(*checked268).opt<bool>();
    if (!checked269)
        return std::unexpected(std::move(checked269.error()));
    wornBack.rotateWithHead = std::move(*checked269).value_or(false);
    wornBack.animationTags.clear();
    wornBack.animationTags.set(Star::format("backCosmetic{}Frameset", slot + 1), wornBack.frameset);
    wornBack.animationTags.set(Star::format("backCosmetic{}Directives", slot + 1),
                               {wornBack.directives.string(), wornBack.directives.script_source()});
    return load_wearable_tags(wornBack, back, slot, *networkedAnimator_, backArmorOffsetPoint_.first,
                              "backArmor");
}

static constexpr std::array<std::uint8_t, 21> CHEST_LEGS_SORT_ORDER{255, 14, 8,  2,  0,  15, 9,
                                                                    3,   1,  4,  5,  6,  7,  10,
                                                                    11,  12, 13, 16, 17, 18, 19};

template <humanoid_pose_animator Animator>
void Humanoid::refresh_wearables_(Fashion& fashion, Animator& animator) const {
    bool wornHeadsChanged = fashion.wornHeadsChanged;
    bool wornChestsLegsChanged = fashion.wornChestsLegsChanged;
    bool wornBacksChanged = fashion.wornBacksChanged;
    bool helmetMasksChanged = fashion.helmetMasksChanged;
    if (!wornHeadsChanged && !wornChestsLegsChanged && !wornBacksChanged && !helmetMasksChanged)
        return;

    if (wornHeadsChanged)
        fashion.wornHeads.fill(0);
    if (wornChestsLegsChanged)
        fashion.wornChestsLegs.fill(0);
    if (wornBacksChanged)
        fashion.wornBacks.fill(0);
    if (helmetMasksChanged)
        fashion.helmetMaskDirectivesGroup.clear();

    auto setTags = [&](WornAny const& worn) {
        if (useAnimation_)
            for (auto const& [name, value] : worn.animationTags) {
                ImageScriptScope source(value.source);
                animator.set_local_tag(name, value.text, worn.renderPart);
            }
    };

    std::uint8_t headIndex = 0, chestsLegsIndex = 0, backsIndex = 0;
    for (std::uint8_t i = 0; i != fashion.wearables.size(); ++i) {
        auto& wearable = fashion.wearables[i];
        if (std::holds_alternative<std::monostate>(wearable))
            continue;
        else if (std::holds_alternative<WornHead>(wearable)) {
            auto const& head = std::get<WornHead>(wearable);
            if (helmetMasksChanged)
                fashion.helmetMaskDirectivesGroup += head.maskDirectives;
            if (wornHeadsChanged) {
                fashion.wornHeads[headIndex++] = i + 1;
                setTags(head);
            }
        } else if (std::holds_alternative<WornChest>(wearable) ||
                   std::holds_alternative<WornLegs>(wearable)) {
            if (wornChestsLegsChanged) {
                fashion.wornChestsLegs[chestsLegsIndex++] = i + 1;
                if (std::holds_alternative<WornChest>(wearable))
                    setTags(std::get<WornChest>(wearable));
                else
                    setTags(std::get<WornLegs>(wearable));
            }

        } else if (std::holds_alternative<WornBack>(wearable)) {
            if (wornBacksChanged) {
                fashion.wornBacks[backsIndex++] = i + 1;
                setTags(std::get<WornBack>(wearable));
            }
        }
    }
    if (wornChestsLegsChanged) {
        std::sort(fashion.wornChestsLegs.begin(), fashion.wornChestsLegs.end(),
                  [](std::uint8_t a, std::uint8_t b) {
                      return CHEST_LEGS_SORT_ORDER[a] < CHEST_LEGS_SORT_ORDER[b];
                  });
    }

    if (useAnimation_) {
        auto const& masks = fashion.helmetMaskDirectivesGroup;
        ImageScriptSource script;
        for (auto const& mask : masks.list())
            if ((script = mask.script_source()))
                break;
        if (script && masks.list().size() > 1) {
            for (auto const& mask : masks.list()) {
                if (std::ranges::any_of(mask.operations(), [](auto const& operation) {
                        return std::holds_alternative<ErrorImageOperation>(operation);
                    })) {
                    script = mask.script_source();
                    break;
                }
            }
        }
        ImageScriptScope source(std::move(script));
        animator.set_local_tag("helmetMaskDirectives", masks.to_string());
    }

    fashion.wornHeadsChanged = fashion.wornChestsLegsChanged = fashion.wornBacksChanged =
        fashion.helmetMasksChanged = false;
}

const Directives NULL_DIRECTIVES = {};
const String NULL_FRAMESET = "";

Directives const& Humanoid::head_armor_directives() const {
    if (auto head = get_last_wearable_of_type<WornHead>())
        return head->get().directives;
    return NULL_DIRECTIVES;
};

String const& Humanoid::head_armor_frameset() const {
    if (auto head = get_last_wearable_of_type<WornHead>())
        return head->get().frameset;
    return NULL_FRAMESET;
};

Directives const& Humanoid::chest_armor_directives() const {
    if (auto chest = get_last_wearable_of_type<WornChest>())
        return chest->get().directives;
    return NULL_DIRECTIVES;
};

String const& Humanoid::chest_armor_frameset() const {
    if (auto chest = get_last_wearable_of_type<WornChest>())
        return chest->get().frameset;
    return NULL_FRAMESET;
};

String const& Humanoid::back_sleeve_frameset() const {
    if (auto chest = get_last_wearable_of_type<WornChest>())
        return chest->get().backSleeveFrameset;
    return NULL_FRAMESET;
};

String const& Humanoid::front_sleeve_frameset() const {
    if (auto chest = get_last_wearable_of_type<WornChest>())
        return chest->get().frontSleeveFrameset;
    return NULL_FRAMESET;
};

Directives const& Humanoid::legs_armor_directives() const {
    if (auto legs = get_last_wearable_of_type<WornLegs>())
        return legs->get().directives;
    return NULL_DIRECTIVES;
};

String const& Humanoid::legs_armor_frameset() const {
    if (auto legs = get_last_wearable_of_type<WornLegs>())
        return legs->get().frameset;
    return NULL_FRAMESET;
};

Directives const& Humanoid::back_armor_directives() const {
    if (auto back = get_last_wearable_of_type<WornBack>())
        return back->get().directives;
    return NULL_DIRECTIVES;
};

String const& Humanoid::back_armor_frameset() const {
    if (auto back = get_last_wearable_of_type<WornBack>())
        return back->get().frameset;
    return NULL_FRAMESET;
};

std::expected<void, StarException> Humanoid::set_state(State state) {
    if (state_ == state)
        return {};
    if (static_cast<unsigned>(state) >= state_size)
        return std::unexpected(StarException("Invalid humanoid movement state"));
    if (useAnimation_) {
        auto applied =
            apply_animation_group_(*networkedAnimator_,
                                   movement_animation_group_(state, movingBackwards_), false);
        if (!applied)
            return applied;
    }
    state_ = state;
    previousAnimationTimer_ = animationTimer_ = 0;
    return {};
}

template <humanoid_pose_animator Animator>
std::expected<void, StarException>
Humanoid::apply_animation_group_(Animator& animator, AnimationGroupRef group, bool restart) {
    if (!group)
        return {};
    auto const& states = group->get();
    if constexpr (std::same_as<Animator, NetworkedAnimator>) {
        // Both lookups are against immutable definitions. There are no other
        // fallible operations in a logical set_local_state once its target exists.
        if (states.size() > 1) {
            for (auto const& [type, args] : states)
                if (auto valid = animator.validate_local_state(type, args.state); !valid)
                    return valid;
        }
    }
    for (auto const& [type, args] : states) {
        auto changed =
            animator.set_local_state(type, args.state, restart || args.startNew, args.reverse);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
    }
    return {};
}

std::expected<void, StarException> Humanoid::set_emote_state(HumanoidEmote state) {
    if (static_cast<std::size_t>(state) >= EMOTE_SIZE)
        return std::unexpected(StarException("Invalid humanoid emote"));
    if (emoteState_ == state)
        return {};
    if (useAnimation_) {
        auto applied =
            apply_animation_group_(*networkedAnimator_,
                                   std::as_const(emoteAnimationStates_).find_ref(state), false);
        if (!applied)
            return applied;
    }
    emoteState_ = state;
    emoteAnimationTimer_ = previousEmoteAnimationTimer_ = 0;
    return {};
}

std::expected<void, StarException> Humanoid::set_dance(std::optional<String> const& name) {
    if (name == dance_)
        return {};

    CachedDance next;
    if (name) {
        auto resolved = load_dance_(*name);
        if (!resolved)
            return std::unexpected(std::move(resolved.error()));
        next = std::move(*resolved);
        if (useAnimation_) {
            auto hasState = networkedAnimator_->has_state("dance", name);
            if (!hasState)
                return std::unexpected(std::move(hasState.error()));
            if (*hasState) {
                auto changed = networkedAnimator_->set_local_state("dance", *name);
                if (!changed)
                    return std::unexpected(std::move(changed.error()));
            }
        }
    }

    dance_ = name;
    cachedDance_ = std::move(next);
    danceTimer_ = previousDanceTimer_ = 0;
    return {};
}

void Humanoid::set_facing_direction(Direction facingDirection) {
    if (useAnimation_ && facingDirection_ != facingDirection)
        for (auto const& tag : directionalTags_) {
            bool left = facingDirection == Direction::Left;
            ImageScriptScope source(left ? tag.leftSource : tag.rightSource);
            networkedAnimator_->set_local_tag(tag.name, left ? tag.left : tag.right);
        }
    facingDirection_ = facingDirection;
    if (useAnimation_)
        networkedAnimator_->set_flipped(facingDirection_ == Direction::Left);
}

std::expected<void, StarException> Humanoid::set_moving_backwards(bool backwards) {
    if (movingBackwards_ == backwards)
        return {};
    if (useAnimation_) {
        auto applied = apply_animation_group_(*networkedAnimator_,
                                              movement_animation_group_(state_, backwards), false);
        if (!applied)
            return applied;
    }
    movingBackwards_ = backwards;
    return {};
}

void Humanoid::set_head_rotation(float headRotation) {
    headRotationTarget_ = headRotation;
}

void Humanoid::set_rotation(float rotation) {
    rotation_ = rotation;
}

void Humanoid::set_scale(Vec2F scale) {
    scale_ = scale;
}

void Humanoid::set_vapor_trail(bool enabled) {
    drawVaporTrail_ = enabled;
}

Humanoid::State Humanoid::state() const {
    return state_;
}

HumanoidEmote Humanoid::emote_state() const {
    return emoteState_;
}

std::optional<String> const& Humanoid::dance() const {
    return dance_;
}

std::expected<bool, StarException> Humanoid::dance_cyclic_or_ended() const {
    auto resolved = current_dance_();
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (!*resolved)
        return false;
    auto const& dance = (*resolved)->get();
    return dance.cyclic || danceTimer_ > dance.duration;
}

Direction Humanoid::facing_direction() const {
    return facingDirection_;
}

bool Humanoid::moving_backwards() const {
    return movingBackwards_;
}

void Humanoid::set_hand_parameters(ToolHand hand, bool holdingItem, float angle, float itemAngle,
                                   bool twoHanded, bool recoil, bool outsideOfHand, bool snapPose) {
    auto& handInfo = const_cast<HandDrawingInfo&>(get_hand_(hand));
    handInfo.holdingItem = holdingItem;
    handInfo.angle = angle;
    handInfo.itemAngle = itemAngle;
    handInfo.recoil = recoil;
    handInfo.outsideOfHand = outsideOfHand;
    handInfo.snapPose = snapPose;
    if (hand == ToolHand::Primary)
        twoHanded_ = twoHanded;
}

void Humanoid::set_hand_frame_overrides(ToolHand hand, StringView back, StringView front) {
    auto& handInfo = const_cast<HandDrawingInfo&>(get_hand_(hand));
    // Frame overrides may include directives. Assign the raw suffix so unchanged
    // directives retain their parsed operations, including when only the frame changes.
    auto set = [](std::string_view value, String& frame, Directives& directives) {
        auto split = value.find('?');
        auto name = value.substr(0, split);
        if (name.empty())
            name = "rotation";
        if (frame.utf8() != name)
            frame = name;
        if (split != std::string_view::npos)
            directives = value.substr(split);
        else if (!directives.empty())
            directives = Directives();
    };
    set(back.utf8(), handInfo.backFrame, handInfo.backDirectives);
    set(front.utf8(), handInfo.frontFrame, handInfo.frontDirectives);
}

void Humanoid::set_hand_drawables(ToolHand hand, List<Drawable> drawables) {
    const_cast<HandDrawingInfo&>(get_hand_(hand)).itemDrawables = std::move(drawables);
}

void Humanoid::set_hand_non_rotated_drawables(ToolHand hand, List<Drawable> drawables) {
    const_cast<HandDrawingInfo&>(get_hand_(hand)).nonRotatedDrawables = std::move(drawables);
}

bool Humanoid::hand_holding_item(ToolHand hand) const {
    return get_hand_(hand).holdingItem;
}

std::expected<void, StarException> Humanoid::animate(
    float dt,
    std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>> dynamicTarget) {
    previousAnimationTimer_ = animationTimer_;
    previousEmoteAnimationTimer_ = emoteAnimationTimer_;
    previousDanceTimer_ = danceTimer_;
    previousPose_ = currentPose_;
    animationTimer_ += dt;
    emoteAnimationTimer_ += dt;
    danceTimer_ += dt;
    auto headRotationEnabled = root_.humanoid_head_rotation_enabled();
    if (!headRotationEnabled)
        return std::unexpected(std::move(headRotationEnabled.error()));
    float headRotationTarget = *headRotationEnabled ? headRotationTarget_ : 0.f;
    headRotation_ = (headRotationTarget -
                     (headRotationTarget - headRotation_) * std::powf(.333333f, dt * 60.f));
    currentPose_ =
        PresentationPose{headRotation_,
                         rotation_,
                         scale_,
                         {primaryHand_.angle, primaryHand_.itemAngle, primaryHand_.holdingItem},
                         {altHand_.angle, altHand_.itemAngle, altHand_.holdingItem},
                         facingDirection_,
                         twoHanded_};
    if (!presentationHistory_ || previousPose_.facing != currentPose_.facing ||
        previousPose_.twoHanded != currentPose_.twoHanded)
        previousPose_ = currentPose_;
    presentationHistory_ = true;
    auto posed = prepare_animator_pose();
    if (!posed)
        return std::unexpected(std::move(posed.error()));

    auto checked285 = networkedAnimator_->update(dt, dynamicTarget);
    if (!checked285)
        return std::unexpected(std::move(checked285.error()));
    return {};
}

std::expected<void, StarException> Humanoid::reset_animation() {
    auto headRotation = root_.humanoid_head_rotation_enabled();
    if (!headRotation)
        return std::unexpected(std::move(headRotation.error()));
    auto head = *headRotation ? 0.f : headRotationTarget_;
    if (useAnimation_) {
        refresh_wearables_(*fashion_, *networkedAnimator_);
        auto step = dance_step_at_(0.f);
        if (!step)
            return std::unexpected(std::move(step.error()));
        auto reset = networkedAnimator_->reset_local_animation(
            [&](NetworkedAnimator::Sample& staged) -> std::expected<void, StarException> {
                auto emote = apply_animation_group_(staged,
                                                    std::as_const(emoteAnimationStates_)
                                                        .find_ref(emoteState_),
                                                    true);
                if (!emote)
                    return emote;
                auto movement =
                    apply_animation_group_(staged,
                                           movement_animation_group_(state_, movingBackwards_),
                                           true);
                if (!movement)
                    return movement;
                auto const& front =
                    facingDirection_ == Direction::Left || twoHanded_ ? primaryHand_ : altHand_;
                auto const& back =
                    facingDirection_ == Direction::Right || twoHanded_ ? primaryHand_ : altHand_;
                return apply_animator_pose_(staged, front, back, front.angle, back.angle, head,
                                            *step, true);
            });
        if (!reset)
            return reset;
    }
    headRotation_ = head;
    animationTimer_ = emoteAnimationTimer_ = danceTimer_ = 0;
    previousAnimationTimer_ = previousEmoteAnimationTimer_ = previousDanceTimer_ = 0;
    presentationHistory_ = false;
    return {};
}

Vec2F Humanoid::base_head_offset_() const {
    switch (state_) {
        case Idle:
            return identity_.personality.headOffset / TILE_PIXELS;
        case Run:
            return config_.headRunOffset;
        case Swim:
        case SwimIdle:
            return config_.headSwimOffset;
        case Duck:
            return config_.headDuckOffset;
        case Sit:
            return config_.headSitOffset;
        case Lay:
            return config_.headLayOffset;
        default:
            return {};
    }
}

template <humanoid_pose_animator Animator>
std::expected<void, StarException> Humanoid::apply_animator_pose_(
    Animator& animator, HandDrawingInfo const& frontHand, HandDrawingInfo const& backHand,
    float frontAngle, float backAngle, float headRotation,
    std::optional<std::reference_wrapper<DanceStep const>> danceStep, bool withItems) {
    auto const& fashion = *fashion_;
    if (auto reset = animator.reset_local_transformation_group("headRotation"); !reset)
        return reset;
    if (auto reset = animator.reset_local_transformation_group("bodyHeadRotation"); !reset)
        return reset;
    for (auto i : fashion.wornBacks) {
        if (i == 0)
            break;
        if (auto reset = animator.reset_local_transformation_group("backCosmetic" +
                                                                   Star::to_string(i) + "Rotation");
            !reset)
            return reset;
    }
    if (headRotation != 0.f) {
        float dir = numerical_direction(facingDirection_);
        float headX = headRotation / (std::numbers::pi_v<float> * 2.f);
        Vec2F translate = {-(state() == State::Run ? (std::fmaxf(headX, 0.f) * 2.f) : headX),
                           -std::fabsf(headRotation / (std::numbers::pi_v<float> * 4.f))};
        auto point = animator.part_property(headRotationPoint_.first, headRotationPoint_.second);
        if (!point)
            return std::unexpected(std::move(point.error()));
        auto center = point->template as<Vec2F>();
        if (!center)
            return std::unexpected(std::move(center.error()));
        auto transform = animator.part_transformation(headRotationPoint_.first);
        if (!transform)
            return std::unexpected(std::move(transform.error()));
        auto bodyCenter = transform->transform_point(*center);
        auto rotateHead = [&](String const& group,
                              Vec2F const& pivot) -> std::expected<void, StarException> {
            if (auto rotated =
                    animator.rotate_local_transformation_group(group, headRotation * dir, pivot);
                !rotated)
                return rotated;
            return animator.translate_local_transformation_group(group, translate);
        };
        if (auto rotated = rotateHead("headRotation", *center); !rotated)
            return rotated;
        if (auto rotated = rotateHead("bodyHeadRotation", *center); !rotated)
            return rotated;
        for (auto i : fashion.wornBacks) {
            if (i == 0)
                break;
            if (std::get<WornBack>(fashion.wearables[std::size_t(i) - 1]).rotateWithHead) {
                if (auto rotated =
                        rotateHead("backCosmetic" + Star::to_string(i) + "Rotation", bodyCenter);
                    !rotated)
                    return rotated;
            }
        }
    }
    if (auto reset = animator.reset_local_transformation_group("backArmRotation"); !reset)
        return reset;
    if (auto reset = animator.reset_local_transformation_group("frontArmRotation"); !reset)
        return reset;

    auto danceFrame =
        [&](String const& state, String&& tag,
            std::optional<String> const& frame) -> std::expected<void, StarException> {
        if (frame) {
            auto exact = animator.has_state(state, frame);
            if (!exact)
                return std::unexpected(std::move(exact.error()));
            animator.set_local_tag(std::move(tag), frame);
            auto changed = *exact ? animator.set_local_state(state, *frame)
                                  : animator.set_local_state(state, "dance");
            if (!changed)
                return std::unexpected(std::move(changed.error()));
        } else {
            auto idle = animator.set_local_state(state, "idle");
            if (!idle)
                return std::unexpected(std::move(idle.error()));
            animator.set_local_tag(std::move(tag));
        }
        return {};
    };
    if (danceStep) {
        auto const& step = danceStep->get();
        // Authored movement/personality groups already supply the ordinary head
        // offset. A step replaces just that translation, leaving bob and aim intact.
        auto delta = step.headOffset / TILE_PIXELS - base_head_offset_();
        if (delta != Vec2F{}) {
            if (auto moved = animator.translate_local_transformation_group("headRotation", delta);
                !moved)
                return moved;
        }
        if (auto frame = danceFrame("bodyDance", "bodyDanceFrame", step.bodyFrame); !frame)
            return frame;
        auto danceArm = [&](String const& rotationGroup, Vec2F const& offset, float angle,
                            String const& danceState, String&& tag,
                            std::optional<String> const& frame,
                            String const& armState) -> std::expected<void, StarException> {
            if (auto moved = animator.translate_local_transformation_group(rotationGroup,
                                                                           offset / TILE_PIXELS);
                !moved)
                return moved;
            if (auto rotated = animator.rotate_local_transformation_group(rotationGroup, angle);
                !rotated)
                return rotated;
            if (auto applied = danceFrame(danceState, std::move(tag), frame); !applied)
                return applied;
            auto idle = animator.set_local_state(armState, "idle");
            if (!idle)
                return std::unexpected(std::move(idle.error()));
            return {};
        };
        if (auto back = danceArm("backArmRotation", step.backArmOffset, step.backArmRotation,
                                 "backArmDance", "backArmDanceFrame", step.backArmFrame, "backArm");
            !back)
            return back;
        return danceArm("frontArmRotation", step.frontArmOffset, step.frontArmRotation,
                        "frontArmDance", "frontArmDanceFrame", step.frontArmFrame, "frontArm");
    }

    if (auto body = danceFrame("bodyDance", "bodyDanceFrame", {}); !body)
        return body;
    auto aimArm = [&](bool front, HandDrawingInfo const& hand,
                      float angle) -> std::expected<void, StarException> {
        if (auto clear =
                danceFrame(front ? String("frontArmDance") : String("backArmDance"),
                           front ? String("frontArmDanceFrame") : String("backArmDanceFrame"), {});
            !clear)
            return clear;
        auto const& pivot = front ? frontArmRotationPoint_ : backArmRotationPoint_;
        auto property = animator.part_property(pivot.first, pivot.second);
        if (!property)
            return std::unexpected(std::move(property.error()));
        auto center = property->template as<Vec2F>();
        if (!center)
            return std::unexpected(std::move(center.error()));
        auto group = front ? String("frontArmRotation") : String("backArmRotation");
        if (auto rotated = animator.rotate_local_transformation_group(group, angle, *center);
            !rotated)
            return rotated;
        if (hand.recoil) {
            if (auto moved =
                    animator.translate_local_transformation_group(group, config_.recoilOffset);
                !moved)
                return moved;
        }
        auto state = front ? String("frontArm") : String("backArm");
        if (hand.holdingItem && withItems) {
            auto const& frame = front ? hand.frontFrame : hand.backFrame;
            animator.set_local_tag(front ? String("frontArmFrame") : String("backArmFrame"), frame);
            auto exact = animator.has_state(state, frame);
            if (!exact)
                return std::unexpected(std::move(exact.error()));
            auto arm = *exact ? animator.set_local_state(state, frame)
                              : animator.set_local_state(state, "rotation");
            if (!arm)
                return std::unexpected(std::move(arm.error()));
            auto item =
                animator.set_local_state(front ? String("frontHandItem") : String("backHandItem"),
                                         hand.outsideOfHand ? String("outside") : String("inside"));
            if (!item)
                return std::unexpected(std::move(item.error()));
        } else {
            auto idle = animator.set_local_state(state, "idle");
            if (!idle)
                return std::unexpected(std::move(idle.error()));
        }
        return {};
    };
    if (auto back = aimArm(false, backHand, backAngle); !back)
        return back;
    return aimArm(true, frontHand, frontAngle);
}

float Humanoid::SampledHand::item_angle(float interpolation) const {
    return previousItemAngle ? angle_lerp(interpolation, *previousItemAngle, hand.itemAngle)
                             : hand.itemAngle;
}

Humanoid::SampledHands Humanoid::sample_hands_(float interpolation) const {
    bool blend = presentationHistory_ && previousPose_.facing == facingDirection_ &&
                 previousPose_.twoHanded == twoHanded_;
    auto sample = [&](HandDrawingInfo const& hand, PresentationPose::Grip const& previous) {
        if (!blend || hand.snapPose || hand.holdingItem != previous.holding)
            return SampledHand{hand, hand.angle, {}};
        return SampledHand{hand, angle_lerp(interpolation, previous.angle, hand.angle),
                           previous.itemAngle};
    };
    auto primary = sample(primaryHand_, previousPose_.primary);
    if (twoHanded_)
        return {primary, primary};
    auto alt = sample(altHand_, previousPose_.alt);
    return {facingDirection_ == Direction::Left ? primary : alt,
            facingDirection_ == Direction::Right ? primary : alt};
}

std::expected<void, StarException> Humanoid::prepare_animator_pose() {
    return prepare_animator_pose_(*networkedAnimator_, 1.f, true);
}

std::expected<void, StarException>
Humanoid::prepare_animator_pose(NetworkedAnimator::Sample& sample, bool withItems) {
    return prepare_animator_pose_(sample, sample.interpolation(), withItems);
}

template <humanoid_pose_animator Animator>
std::expected<void, StarException>
Humanoid::prepare_animator_pose_(Animator& animator, float interpolation, bool withItems) {
    if (!useAnimation_)
        return {};
    interpolation = std::clamp(interpolation, 0.f, 1.f);
    refresh_wearables_(*fashion_, *networkedAnimator_);
    auto danceStep = sample_dance_step_(interpolation);
    if (!danceStep)
        return std::unexpected(std::move(danceStep.error()));
    auto [front, back] = sample_hands_(interpolation);
    float head = presentationHistory_
                     ? angle_lerp(interpolation, previousPose_.headRotation, headRotation_)
                     : headRotation_;
    return apply_animator_pose_(animator, front.hand, back.hand, front.angle, back.angle, head,
                                *danceStep, withItems);
}

namespace {
auto const HEAD_PART = asset_render_part("head");
auto const EMOTE_PART = asset_render_part("emote");
auto const HAIR_PART = asset_render_part("hair");
auto const FACIAL_HAIR_PART = asset_render_part("facialHair");
auto const FACIAL_MASK_PART = asset_render_part("facialMask");
auto const BODY_PART = asset_render_part("body");
auto const BODY_HEAD_PART = asset_render_part("bodyHead");
auto const FRONT_ARM_PART = asset_render_part("frontArm");
auto const BACK_ARM_PART = asset_render_part("backArm");
auto const VAPOR_TRAIL_PART = asset_render_part("vaporTrail");

// Keep the database alive for this draw only. Item-only and empty draws never acquire it.
struct HumanoidImageLayers {
    Root& root;
    float pixelSize;
    HumanoidIdentity::ImageSources const& sources;
    std::shared_ptr<ImageMetadataDatabase const> metadata = {};

    std::expected<Drawable, StarException>
    make(AssetRenderPartPtr const& part, std::string_view image, Vec2F const& position,
         std::initializer_list<std::reference_wrapper<Directives const>> directives = {},
         std::optional<std::reference_wrapper<DirectivesGroup const>> mask = {}) {
        if (!metadata) {
            auto acquired = root.content().get<ImageMetadataDatabase>();
            if (!acquired)
                return std::unexpected(std::move(acquired.error()));
            metadata = std::move(*acquired);
        }
        // All stages keep the same center. Validate intermediate paths in order
        // but build just one owned path and center the final image once.
        auto path = [&] {
            if (sources.fields.empty() || !part || !part->slot.empty())
                return AssetPath(image);
            auto name = part == BODY_HEAD_PART ? "body" : std::string_view(part->name);
            ImageScriptScope source(sources.get(name));
            return AssetPath(image);
        }();
        path.render.part = part;
        for (auto entry : directives) {
            if (entry.get().empty())
                continue;
            if (auto size = metadata->image_size(path); !size)
                return std::unexpected(std::move(size.error()));
            path.directives += entry.get();
        }
        if (mask && !mask->get().empty()) {
            if (auto size = metadata->image_size(path); !size)
                return std::unexpected(std::move(size.error()));
            for (auto const& directive : mask->get().list())
                path.directives += directive;
        }
        return Drawable::make_image(*metadata, std::move(path), pixelSize, true, position);
    }
};
}  // namespace

std::expected<List<Drawable>, StarException>
Humanoid::render(bool withItems, bool withRotationAndScale, float interpolation) {
    if (!useAnimation_)
        return render_pose_(withItems, withRotationAndScale, std::clamp(interpolation, 0.f, 1.f),
                            std::nullopt);
    auto sample = networkedAnimator_->sample(interpolation);
    return render(sample, withItems, withRotationAndScale);
}

std::expected<List<Drawable>, StarException>
Humanoid::render(NetworkedAnimator::Sample& sample, bool withItems, bool withRotationAndScale) {
    return render_pose_(withItems, withRotationAndScale, sample.interpolation(), std::ref(sample));
}

std::expected<List<Drawable>, StarException>
Humanoid::render_pose_(bool withItems, bool withRotationAndScale, float interpolation,
                       std::optional<std::reference_wrapper<NetworkedAnimator::Sample>> animator) {
    float headRotation = presentationHistory_
                             ? angle_lerp(interpolation, previousPose_.headRotation, headRotation_)
                             : headRotation_;
    float rotation = presentationHistory_
                         ? angle_lerp(interpolation, previousPose_.rotation, rotation_)
                         : rotation_;
    Vec2F scale = presentationHistory_ ? lerp(interpolation, previousPose_.scale, scale_) : scale_;
    auto& fashion = *fashion_;
    refresh_wearables_(fashion, *networkedAnimator_);
    auto sampled = sample_dance_step_(interpolation);
    if (!sampled)
        return std::unexpected(std::move(sampled.error()));
    auto const& danceStep = *sampled;

    auto hands = sample_hands_(interpolation);
    auto const& frontHand = hands.front.hand;
    auto const& backHand = hands.back.hand;
    float frontAngle = hands.front.angle;
    float backAngle = hands.back.angle;
    auto appendPrefix = [&](List<Drawable>& output) {
        if (withItems) {
            output.append_range(altHand_.nonRotatedDrawables);
            output.append_range(primaryHand_.nonRotatedDrawables);
        }
    };

    if (useAnimation_) {
        auto& sample = animator->get();
        auto posed = apply_animator_pose_(sample, frontHand, backHand, frontAngle, backAngle,
                                          headRotation, danceStep, withItems);
        if (!posed)
            return std::unexpected(std::move(posed.error()));
        auto itemDrawables =
            [&](HandDrawingInfo const& hand,
                bool visible) -> std::optional<std::reference_wrapper<List<Drawable> const>> {
            if (!danceStep && withItems && hand.holdingItem && visible)
                return std::cref(hand.itemDrawables);
            return std::nullopt;
        };
        sample.set_part_drawables(backItemPart_, itemDrawables(backHand, !twoHanded_));
        sample.set_part_drawables(frontItemPart_, itemDrawables(frontHand, true));
        auto layers = sample.drawables();
        if (!layers)
            return layers;
        if (withRotationAndScale) {
            Drawable::rotate_all(*layers, rotation);
            Drawable::scale_all(*layers, scale);
        }
        if (!withItems ||
            (altHand_.nonRotatedDrawables.empty() && primaryHand_.nonRotatedDrawables.empty())) {
            Drawable::rebase_all(*layers);
            return layers;
        }
        // Non-rotated animator attachments bypass both transforms, but are rebased with the body.
        List<Drawable> result;
        result.reserve(altHand_.nonRotatedDrawables.size() +
                       primaryHand_.nonRotatedDrawables.size() + layers->size());
        appendPrefix(result);
        result.append_range(std::move(*layers));
        Drawable::rebase_all(result);
        return result;
    }

    auto const& paths =
        facingDirection_ == Direction::Left && flippedFramesets_ ? *flippedFramesets_ : framesets_;
    float timer = lerp(interpolation, previousAnimationTimer_, animationTimer_);
    int baseFrame = config_.timing.state_seq(timer, state_);
    auto armFrame = arm_frame_for_(baseFrame);
    if (!armFrame)
        return std::unexpected(std::move(armFrame.error()));
    int bodyFrame = body_frame_for_(baseFrame);
    auto bob = bob_for_body_frame_(bodyFrame);
    if (!bob)
        return std::unexpected(std::move(bob.error()));
    auto group = enum_name<STATE_NAMES>(state_);
    if (!group)
        return std::unexpected(std::move(group.error()));

    Vec2F frontOffset(0, *bob);
    if (frontHand.recoil)
        frontOffset += config_.recoilOffset;
    Vec2F backOffset(0, *bob);
    if (backHand.recoil)
        backOffset += config_.recoilOffset;
    Vec2F headPosition(0, *bob);
    headPosition += danceStep ? danceStep->get().headOffset / TILE_PIXELS : base_head_offset_();
    HumanoidImageLayers images{root_, 1.f / TILE_PIXELS, paths.sources};
    List<Drawable> drawables;
    drawables.reserve(legacyLayerCount_);
    appendPrefix(
        drawables);  // Legacy attachments bypass facing but share the final world transforms.
    auto addDrawable = [&](Drawable drawable, bool fullbright = false) -> Drawable& {
        if (facingDirection_ == Direction::Left)
            drawable.scale(Vec2F(-1, 1));
        drawable.fullbright |= fullbright;
        drawables.push_back(std::move(drawable));
        return drawables.back();
    };
    auto applyHeadRotation = [&](Drawable& drawable) {
        if (headRotation != 0.f && withRotationAndScale) {
            float dir = numerical_direction(facingDirection_);
            Vec2F pivot = headPosition + config_.headRotationCenter;
            pivot[0] *= dir;
            float headX = headRotation / (static_cast<float>(std::numbers::pi) * 2.f);
            drawable.rotate(headRotation, pivot);
            drawable.position[0] -=
                state() == State::Run ? (std::fmaxf(headX * dir, 0.f) * 2.f) * dir : headX;
            drawable.position[1] -=
                std::fabsf(headRotation / (static_cast<float>(std::numbers::pi) * 4.f));
        }
    };
    auto addLayer = [&](std::expected<Drawable, StarException> layer, bool fullbright,
                        bool rotateHead = false) -> std::expected<void, StarException> {
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        auto& placed = addDrawable(std::move(*layer), fullbright);
        if (rotateHead)
            applyHeadRotation(placed);
        return {};
    };
    auto bodyImage = [&](String const& frameset, Directives const& directives,
                         bool backwardsBack = false) {
        auto prefix = directives.prefix();
        if (danceStep && danceStep->get().bodyFrame)
            return Star::format("{}:{}{}", frameset, *danceStep->get().bodyFrame, prefix);
        if (state_ == Idle)
            return Star::format("{}:{}{}", frameset, identity_.personality.idle, prefix);
        return Star::format("{}:{}.{}{}", frameset,
                            backwardsBack ? std::string_view("runbackwards") : *group, bodyFrame,
                            prefix);
    };
    for (std::uint8_t i : fashion.wornBacks) {
        if (i == 0)
            break;
        auto const& back = std::get<WornBack>(fashion.wearables[std::size_t(i) - 1]);
        if (!back.frameset.empty()) {
            auto image =
                bodyImage(back.frameset, back.directives, movingBackwards_ && state_ == Run);
            auto added = addLayer(images.make(back.renderPart, image, {}, {back.directives}),
                                  back.fullbright, back.rotateWithHead);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }

    auto drawArmAndSleeves = [&](bool front, bool holding) -> std::expected<void, StarException> {
        auto const& hand = front ? frontHand : backHand;
        auto armLayer = [&](AssetRenderPartPtr const& part, String const& frameset,
                            Directives const& directives,
                            bool fullbright) -> std::expected<void, StarException> {
            auto prefix = directives.prefix();
            if (holding) {
                auto const& offset = front ? frontOffset : backOffset;
                auto const& frame = front ? hand.frontFrame : hand.backFrame;
                auto layer =
                    images.make(part, Star::format("{}:{}{}", frameset, frame, prefix), offset,
                                {directives, front ? hand.frontDirectives : hand.backDirectives});
                if (!layer)
                    return std::unexpected(std::move(layer.error()));
                if (front)
                    layer->rotate(frontAngle, offset + config_.frontArmRotationCenter);
                else
                    layer->rotate(backAngle,
                                  offset + config_.backArmRotationCenter + config_.backArmOffset);
                addDrawable(std::move(*layer), fullbright);
            } else {
                std::string image;
                Vec2F position;
                if (danceStep &&
                    (front ? danceStep->get().frontArmFrame : danceStep->get().backArmFrame)) {
                    auto const& step = danceStep->get();
                    image = Star::format("{}:{}{}", frameset,
                                         *(front ? step.frontArmFrame : step.backArmFrame), prefix);
                    position = (front ? step.frontArmOffset : step.backArmOffset) / TILE_PIXELS;
                } else if (state_ == Idle) {
                    image =
                        Star::format("{}:{}{}", frameset, identity_.personality.armIdle, prefix);
                    position = identity_.personality.armOffset / TILE_PIXELS;
                } else {
                    image = Star::format("{}:{}.{}{}", frameset, *group, *armFrame, prefix);
                }
                auto layer = images.make(part, image, position, {directives});
                if (!layer)
                    return std::unexpected(std::move(layer.error()));
                if (danceStep)
                    layer->rotate(front ? danceStep->get().frontArmRotation
                                        : danceStep->get().backArmRotation);
                addDrawable(std::move(*layer), fullbright);
            }
            return {};
        };
        auto const& arm = front ? paths.frontArm : paths.backArm;
        if (!config_.bodyHidden && !arm.empty()) {
            if (auto placed = armLayer(front ? FRONT_ARM_PART : BACK_ARM_PART, arm,
                                       get_body_directives_(), config_.bodyFullbright);
                !placed)
                return placed;
        }
        for (std::uint8_t i : fashion.wornChestsLegs) {
            if (i == 0)
                break;
            auto const& wearable = fashion.wearables[std::size_t(i) - 1];
            if (!std::holds_alternative<WornChest>(wearable))
                continue;
            auto const& chest = std::get<WornChest>(wearable);
            auto const& sleeve = front ? chest.frontSleeveFrameset : chest.backSleeveFrameset;
            if (!sleeve.empty()) {
                auto const& part = front ? chest.frontSleevePart : chest.backSleevePart;
                if (auto placed = armLayer(part, sleeve, chest.directives, chest.fullbright); !placed)
                    return placed;
            }
        }
        return {};
    };
    bool backHolding = backHand.holdingItem && !danceStep && withItems;
    auto drawBackItem = [&] {
        auto angle = hands.back.item_angle(interpolation);
        for (auto item : backHand.itemDrawables) {
            item.translate(config_.frontHandPosition + backOffset + config_.backArmOffset);
            item.rotate(angle, backOffset + config_.backArmRotationCenter + config_.backArmOffset);
            addDrawable(std::move(item));
        }
    };
    if (backHolding && !twoHanded_ && backHand.outsideOfHand)
        drawBackItem();
    if (auto placed = drawArmAndSleeves(false, backHolding); !placed)
        return std::unexpected(std::move(placed.error()));
    if (backHolding && !twoHanded_ && !backHand.outsideOfHand)
        drawBackItem();

    if (!paths.head.empty() && !config_.bodyHidden) {
        auto placed = addLayer(images.make(HEAD_PART, Star::format("{}:normal", paths.head),
                                           headPosition, {get_body_directives_()}),
                               config_.bodyFullbright, true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    if (!paths.emote.empty() && !config_.bodyHidden) {
        auto const& directives = get_emote_directives_();
        auto frame = EMOTE_DESCRIPTIONS[static_cast<std::size_t>(emoteState_)].frame;
        int sequence =
            config_.timing.emote_state_seq(lerp(interpolation, previousEmoteAnimationTimer_,
                                                emoteAnimationTimer_),
                                           emoteState_);
        auto image = Star::format("{}:{}.{}{}", paths.emote, frame, sequence, directives.prefix());
        auto placed = addLayer(images.make(EMOTE_PART, image, headPosition, {directives}),
                               config_.bodyFullbright, true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    auto maskedFace = [&](AssetRenderPartPtr const& part, String const& frameset,
                          Directives const& directives,
                          bool fullbright) -> std::expected<void, StarException> {
        if (config_.bodyHidden || frameset.empty())
            return {};
        return addLayer(images.make(part, Star::format("{}:normal", frameset), headPosition,
                                    {directives}, fashion.helmetMaskDirectivesGroup),
                        fullbright, true);
    };
    if (auto placed = maskedFace(HAIR_PART, paths.hair, get_hair_directives_(), config_.bodyFullbright);
        !placed)
        return std::unexpected(std::move(placed.error()));

    if (!paths.body.empty() && !config_.bodyHidden) {
        auto const& directives = get_body_directives_();
        auto image = bodyImage(paths.body, directives);
        auto body = images.make(BODY_PART, image, {}, {directives});
        if (!body)
            return std::unexpected(std::move(body.error()));
        if (config_.useBodyMask && !paths.bodyMask.empty()) {
            ImageScriptScope source(paths.sources.get("bodyMask"));
            Directives mask{
                String("?addmask=" + bodyImage(paths.bodyMask, NULL_DIRECTIVES) + ";0;0")};
            auto applied = body->image_part().add_directives(*images.metadata, mask, true);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
        addDrawable(std::move(*body), config_.bodyFullbright);
        if (config_.useBodyHeadMask && !paths.bodyHeadMask.empty()) {
            auto mask = [&] {
                ImageScriptScope source(paths.sources.get("bodyHeadMask"));
                return Directives(
                    String("?addmask=" + bodyImage(paths.bodyHeadMask, NULL_DIRECTIVES) + ";0;0"));
            }();
            auto placed = addLayer(images.make(BODY_HEAD_PART, image, {}, {directives, mask}),
                                   config_.bodyFullbright, true);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    for (std::uint8_t i : fashion.wornChestsLegs) {
        if (i == 0)
            break;
        auto const& wearable = fashion.wearables[std::size_t(i) - 1];
        if (std::holds_alternative<WornLegs>(wearable)) {
            auto const& legs = std::get<WornLegs>(wearable);
            if (!legs.frameset.empty()) {
                auto placed =
                    addLayer(images.make(legs.renderPart, bodyImage(legs.frameset, legs.directives),
                                         {}, {legs.directives}),
                             legs.fullbright);
                if (!placed)
                    return std::unexpected(std::move(placed.error()));
            }
        } else if (std::holds_alternative<WornChest>(wearable)) {
            auto const& chest = std::get<WornChest>(wearable);
            if (chest.frameset.empty())
                continue;
            StringView frame;
            if (danceStep && danceStep->get().bodyFrame)
                frame = *danceStep->get().bodyFrame;
            else if (state_ == Run)
                frame = "run";
            else if (state_ == Idle)
                frame = identity_.personality.idle;
            else if (state_ == Duck)
                frame = "duck";
            else if (state_ == Swim || state_ == SwimIdle)
                frame = "swim";
            else
                frame = "chest.1";
            auto image = Star::format("{}:{}{}", chest.frameset, frame, chest.directives.prefix());
            auto placed = addLayer(images.make(chest.renderPart, image,
                                               Vec2F(0, state_ == Duck ? 0.f : *bob),
                                               {chest.directives}),
                                   chest.fullbright);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    if (auto placed = maskedFace(FACIAL_HAIR_PART, paths.facialHair, get_facial_hair_directives_(),
                                 config_.bodyFullbright);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto placed = maskedFace(FACIAL_MASK_PART, paths.facialMask, get_facial_mask_directives_(),
                                 false);
        !placed)
        return std::unexpected(std::move(placed.error()));
    for (std::uint8_t i : fashion.wornHeads) {
        if (i == 0)
            break;
        auto const& head = std::get<WornHead>(fashion.wearables[std::size_t(i) - 1]);
        if (!head.frameset.empty()) {
            auto image = Star::format("{}:normal{}", head.frameset, head.directives.prefix());
            auto placed = addLayer(images.make(head.renderPart, image, headPosition, {head.directives}),
                                   head.fullbright, true);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
        }
    }

    bool frontHolding = frontHand.holdingItem && !danceStep && withItems;
    auto drawFrontItem = [&] {
        auto angle = hands.front.item_angle(interpolation);
        for (auto item : frontHand.itemDrawables) {
            item.translate(config_.frontHandPosition + frontOffset);
            item.rotate(angle, frontOffset + config_.frontArmRotationCenter);
            addDrawable(std::move(item));
        }
    };
    if (frontHolding && !frontHand.outsideOfHand)
        drawFrontItem();
    if (auto placed = drawArmAndSleeves(true, frontHolding); !placed)
        return std::unexpected(std::move(placed.error()));
    if (frontHolding && frontHand.outsideOfHand)
        drawFrontItem();
    if (drawVaporTrail_ && !paths.vaporTrail.empty()) {
        auto sequence = config_.timing.generic_seq(timer, config_.vaporTrailCycle,
                                                   config_.vaporTrailFrames, true);
        auto placed = addLayer(
            images.make(VAPOR_TRAIL_PART, Star::format("{}:{}", paths.vaporTrail, sequence), {}),
            false);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    for (auto& drawable : drawables) {
        drawable.translate(config_.globalOffset);
        if (withRotationAndScale) {
            if (scale.x() != 1.f || scale.y() != 1.f)
                drawable.scale(scale);
            if (rotation != 0.f)
                drawable.rotate(rotation);
        }
        drawable.rebase();
    }
    legacyLayerCount_ = drawables.size();
    return drawables;
}

std::expected<List<Drawable>, StarException> Humanoid::render_portrait(PortraitMode mode) const {
    auto& fashion = *fashion_;
    refresh_wearables_(fashion, *networkedAnimator_);
    bool neutral = mode == PortraitMode::FullNeutral || mode == PortraitMode::FullNeutralNude;
    bool dressed = mode != PortraitMode::FullNude && mode != PortraitMode::FullNeutralNude;
    // Keep the selected species alive while borrowing its neutral personality.
    std::shared_ptr<SpeciesDefinition const> species;
    std::reference_wrapper<Personality const> selected = std::cref(identity_.personality);
    if (neutral) {
        auto database = root_.content().get<SpeciesDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto found = (*database)->species(identity_.species);
        if (!found)
            return std::unexpected(std::move(found.error()));
        species = std::move(*found);
        auto first = species->personalities().at(0);
        if (!first)
            return std::unexpected(std::move(first.error()));
        selected = first->get();
    }
    auto const& personality = selected.get();
    if (useAnimation_) {
        auto pose = [&](auto& animator) -> std::expected<void, StarException> {
            for (auto const& tag : directionalTags_) {
                ImageScriptScope source(tag.rightSource);
                animator.set_local_tag(tag.name, tag.right);
            }
            animator.set_part_drawables(frontItemPart_, {});
            animator.set_part_drawables(backItemPart_, {});
            if (auto reset = animator.reset_local_transformation_group("headRotation"); !reset)
                return reset;
            for (std::uint8_t i : fashion.wornBacks) {
                if (i == 0)
                    break;
                auto reset = animator.reset_local_transformation_group(
                    "backCosmetic" + Star::to_string(i) + "Rotation");
                if (!reset)
                    return reset;
            }
            if (auto reset = animator.reset_local_transformation_group("frontArmRotation"); !reset)
                return reset;
            if (auto reset = animator.reset_local_transformation_group("backArmRotation"); !reset)
                return reset;
            if (auto set = animator.set_local_state("frontArm", "idle"); !set)
                return std::unexpected(std::move(set.error()));
            if (auto set = animator.set_local_state("backArm", "idle"); !set)
                return std::unexpected(std::move(set.error()));
            if (auto states = portraitAnimationStates_.find_ref(mode)) {
                for (auto const& [name, args] : states->get()) {
                    auto set =
                        animator.set_local_state(name, args.state, args.startNew, args.reverse);
                    if (!set)
                        return std::unexpected(std::move(set.error()));
                }
            }
            if (neutral) {
                animator.set_local_tag("personalityIdle", personality.idle);
                animator.set_local_tag("personalityArmIdle", personality.armIdle);
                auto resetOffset = [&](String const& group,
                                       Vec2F const& offset) -> std::expected<void, StarException> {
                    if (auto reset = animator.reset_local_transformation_group(group); !reset)
                        return reset;
                    return animator.translate_local_transformation_group(group,
                                                                         offset / TILE_PIXELS);
                };
                if (auto reset = resetOffset("personalityHeadOffset", personality.headOffset);
                    !reset)
                    return reset;
                if (auto reset = resetOffset("personalityArmOffset", personality.armOffset); !reset)
                    return reset;
            }
            if (!dressed) {
                animator.set_local_tag("helmetMaskDirectives");
                auto clearTags = [&](WornAny const& worn) {
                    for (auto const& tag : worn.animationTags)
                        animator.set_local_tag(tag.first);
                };
                for (auto const& wearable : fashion.wearables) {
                    if (std::holds_alternative<WornHead>(wearable))
                        clearTags(std::get<WornHead>(wearable));
                    else if (std::holds_alternative<WornChest>(wearable))
                        clearTags(std::get<WornChest>(wearable));
                    else if (std::holds_alternative<WornLegs>(wearable))
                        clearTags(std::get<WornLegs>(wearable));
                    else if (std::holds_alternative<WornBack>(wearable))
                        clearTags(std::get<WornBack>(wearable));
                }
            }
            return {};
        };
        auto layers = networkedAnimator_->portrait_drawables(false, pose);
        if (layers)
            Drawable::scale_all(*layers, TILE_PIXELS);
        return layers;
    }

    HumanoidImageLayers images{root_, 1.f, framesets_.sources};
    List<Drawable> drawables;
    std::optional<Directives> clip;
    if (!neutral && mode != PortraitMode::Full && mode != PortraitMode::FullNude)
        clip.emplace("addmask=/humanoid/portraitMask.png;0;0");
    auto addLayer = [&](AssetRenderPartPtr const& part, String const& frameset, StringView frame,
                        Vec2F const& position, Directives const& directives,
                        bool helmetMask = false) -> std::expected<void, StarException> {
        if (frameset.empty())
            return {};
        auto image = Star::format("{}:{}{}", frameset, frame, directives.prefix());
        auto layer =
            images.make(part, image, position, {directives},
                        helmetMask ? std::optional(std::cref(fashion.helmetMaskDirectivesGroup))
                                   : std::nullopt);
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        if (clip) {
            auto applied = layer->image_part().add_directives(*images.metadata, *clip, false);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
        drawables.push_back(std::move(*layer));
        return {};
    };
    auto sleeves = [&](bool front) -> std::expected<void, StarException> {
        for (std::uint8_t i : fashion.wornChestsLegs) {
            if (i == 0)
                break;
            auto const& wearable = fashion.wearables[std::size_t(i) - 1];
            if (!std::holds_alternative<WornChest>(wearable))
                continue;
            auto const& chest = std::get<WornChest>(wearable);
            auto placed = addLayer(front ? chest.frontSleevePart : chest.backSleevePart,
                                   front ? chest.frontSleeveFrameset : chest.backSleeveFrameset,
                                   personality.armIdle, personality.armOffset, chest.directives);
            if (!placed)
                return placed;
        }
        return {};
    };
    if (mode != PortraitMode::Head) {
        if (auto placed = addLayer(BACK_ARM_PART, framesets_.backArm, personality.armIdle,
                                   personality.armOffset, get_body_directives_());
            !placed)
            return std::unexpected(std::move(placed.error()));
        if (dressed) {
            if (auto placed = sleeves(false); !placed)
                return std::unexpected(std::move(placed.error()));
            if (mode != PortraitMode::Bust) {
                for (std::uint8_t i : fashion.wornBacks) {
                    if (i == 0)
                        break;
                    auto const& back = std::get<WornBack>(fashion.wearables[std::size_t(i) - 1]);
                    if (auto placed = addLayer(back.renderPart, back.frameset, personality.idle, {},
                                               back.directives);
                        !placed)
                        return std::unexpected(std::move(placed.error()));
                }
            }
        }
    }
    if (auto placed = addLayer(HEAD_PART, framesets_.head, "normal", personality.headOffset,
                               get_body_directives_());
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (!framesets_.emote.empty()) {
        auto frame = EMOTE_DESCRIPTIONS[static_cast<std::size_t>(emoteState_)].frame;
        auto sequence = config_.timing.emote_state_seq(emoteAnimationTimer_, emoteState_);
        auto name = Star::format("{}.{}", frame, sequence);
        if (auto placed = addLayer(EMOTE_PART, framesets_.emote, name, personality.headOffset,
                                   get_emote_directives_());
            !placed)
            return std::unexpected(std::move(placed.error()));
    }
    if (auto placed = addLayer(HAIR_PART, framesets_.hair, "normal", personality.headOffset,
                               get_hair_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    auto addBody = [&](String const& mask, bool head) -> std::expected<void, StarException> {
        if (framesets_.body.empty() || (head && mask.empty()))
            return {};
        auto added = addLayer(head ? BODY_HEAD_PART : BODY_PART, framesets_.body, personality.idle,
                              {}, get_body_directives_());
        if (!added || mask.empty())
            return added;
        ImageScriptScope source(framesets_.sources.get(head ? "bodyHeadMask" : "bodyMask"));
        Directives directive{String(Star::format("?addmask={}:{};0;0", mask, personality.idle))};
        auto applied =
            drawables.back().image_part().add_directives(*images.metadata, directive, true);
        if (!applied)
            return std::unexpected(std::move(applied.error()));
        return {};
    };
    if (auto placed = addBody(config_.useBodyMask ? framesets_.bodyMask : NULL_FRAMESET, false);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (config_.useBodyHeadMask) {
        if (auto placed = addBody(framesets_.bodyHeadMask, true); !placed)
            return std::unexpected(std::move(placed.error()));
    }
    if (mode != PortraitMode::Head && dressed) {
        for (std::uint8_t i : fashion.wornChestsLegs) {
            if (i == 0)
                break;
            auto const& wearable = fashion.wearables[std::size_t(i) - 1];
            if (std::holds_alternative<WornLegs>(wearable)) {
                auto const& legs = std::get<WornLegs>(wearable);
                if (auto placed = addLayer(legs.renderPart, legs.frameset, personality.idle, {},
                                           legs.directives);
                    !placed)
                    return std::unexpected(std::move(placed.error()));
            } else if (std::holds_alternative<WornChest>(wearable)) {
                auto const& chest = std::get<WornChest>(wearable);
                if (auto placed = addLayer(chest.renderPart, chest.frameset, personality.idle, {},
                                           chest.directives);
                    !placed)
                    return std::unexpected(std::move(placed.error()));
            }
        }
    }
    if (auto placed = addLayer(FACIAL_HAIR_PART, framesets_.facialHair, "normal",
                               personality.headOffset, get_facial_hair_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto placed = addLayer(FACIAL_MASK_PART, framesets_.facialMask, "normal",
                               personality.headOffset, get_facial_mask_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (dressed) {
        for (std::uint8_t i : fashion.wornHeads) {
            if (i == 0)
                break;
            auto const& head = std::get<WornHead>(fashion.wearables[std::size_t(i) - 1]);
            if (auto placed = addLayer(head.renderPart, head.frameset, "normal",
                                       personality.headOffset, head.directives);
                !placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    if (mode != PortraitMode::Head) {
        if (auto placed = addLayer(FRONT_ARM_PART, framesets_.frontArm, personality.armIdle,
                                   personality.armOffset, get_body_directives_());
            !placed)
            return std::unexpected(std::move(placed.error()));
        if (dressed) {
            if (auto placed = sleeves(true); !placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    return drawables;
}

std::expected<List<Drawable>, StarException> Humanoid::render_skull() const {
    auto checked541 = root_.content().get<ImageMetadataDatabase>();
    if (!checked541)
        return std::unexpected(std::move(checked541.error()));
    auto checked542 = root_.content().get<SpeciesDatabase>();
    if (!checked542)
        return std::unexpected(std::move(checked542.error()));
    auto checked543 = std::move(*checked542)->species(identity_.species);
    if (!checked543)
        return std::unexpected(std::move(checked543.error()));
    static auto const SKULL_PART = asset_render_part("skull");
    AssetRenderScope scope(SKULL_PART);
    auto checked544 = Drawable::make_image(*std::move(*checked541), std::move(*checked543)->skull(),
                                           1.0f, true, Vec2F());
    if (!checked544)
        return std::unexpected(std::move(checked544.error()));
    return List<Drawable>{std::move(*checked544)};
}

std::expected<std::shared_ptr<Humanoid>, StarException> Humanoid::make_dummy(Root& root, Gender) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/humanoid.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto humanoid = Humanoid::create(root, *config);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));

    Direction direction;
    auto fields = (*assets)->read_json("/humanoid/any/dummy.config", [&](Json const& dummy) {
        using namespace json_fields;
        auto& paths = (*humanoid)->framesets_;
        return read_fields(dummy, required("head", paths.head), required("body", paths.body),
                           required("frontArm", paths.frontArm), required("backArm", paths.backArm),
                           required("direction", direction, read_humanoid_enum<DIRECTION_NAMES>));
    });
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    (*humanoid)->set_facing_direction(direction);
    return humanoid;
}

std::expected<List<Drawable>, StarException>
Humanoid::render_dummy(Gender gender, std::optional<std::reference_wrapper<HeadArmor const>> head,
                       std::optional<std::reference_wrapper<ChestArmor const>> chest,
                       std::optional<std::reference_wrapper<LegsArmor const>> legs,
                       std::optional<std::reference_wrapper<BackArmor const>> back) {
    auto fashion = std::exchange(fashion_, std::make_shared<Fashion>());
    auto state = std::exchange(state_, State::Idle);
    auto headRotation = std::exchange(headRotation_, 0.f);
    auto restore = make_scope_exit([&] {
        fashion_ = std::move(fashion);
        state_ = state;
        headRotation_ = headRotation;
    });
    // All four preview slots start empty. Equipping them cannot remove any
    // logical animator tags; publish their tags to the private sample only.
    if (head)
        if (auto equipped = set_wearable_from_head(3, head->get(), gender); !equipped)
            return std::unexpected(std::move(equipped.error()));
    if (chest)
        if (auto equipped = set_wearable_from_chest(2, chest->get(), gender); !equipped)
            return std::unexpected(std::move(equipped.error()));
    if (legs)
        if (auto equipped = set_wearable_from_legs(1, legs->get(), gender); !equipped)
            return std::unexpected(std::move(equipped.error()));
    if (back)
        if (auto equipped = set_wearable_from_back(0, back->get(), gender); !equipped)
            return std::unexpected(std::move(equipped.error()));

    auto sample = networkedAnimator_->sample(1.f);
    if (useAnimation_) {
        struct HideWornTags {
            NetworkedAnimator::Sample& sample;
            void operator()(std::monostate const&) const {}
            void operator()(WornAny const& worn) const {
                for (auto const& tag : worn.animationTags)
                    sample.set_local_tag(tag.first);
            }
        };
        for (auto const& worn : fashion->wearables)
            std::visit(HideWornTags{sample}, worn);
    }
    refresh_wearables_(*fashion_, sample);
    auto drawables = render(sample, false, false);
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    Drawable::scale_all(*drawables, TILE_PIXELS);
    return drawables;
}

std::expected<Vec2F, StarException> Humanoid::hand_position(ToolHand hand,
                                                            Vec2F const& offset) const {
    auto local = hand_offset(hand, facingDirection_);
    if (!local)
        return std::unexpected(std::move(local.error()));
    return arm_position(hand, facingDirection_, get_hand_(hand).angle, *local + offset);
}

std::expected<Vec2F, StarException> Humanoid::arm_position(ToolHand hand, Direction facingDirection,
                                                           float armAngle,
                                                           Vec2F const& offset) const {
    bool front = hand == ToolHand::Primary ? (facingDirection == Direction::Left || twoHanded_)
                                           : facingDirection == Direction::Right;
    Vec2F position;
    if (useAnimation_) {
        auto const& animator = *networkedAnimator_;
        auto const& rotationPoint = front ? frontArmRotationPoint_ : backArmRotationPoint_;
        String armType = front ? String("frontArm") : String("backArm");
        std::optional<String> state = front ? primaryHand_.frontFrame : primaryHand_.backFrame;
        auto hasState = animator.has_state(armType, state);
        if (!hasState)
            return std::unexpected(std::move(hasState.error()));
        if (!*hasState)
            state.emplace("rotation");
        auto property = [&](String const& key) {
            return animator.part_property(rotationPoint.first, key, armType, state, 1);
        };
        auto centerJson = property(rotationPoint.second);
        if (!centerJson)
            return std::unexpected(std::move(centerJson.error()));
        auto center = centerJson->as<Vec2F>();
        if (!center)
            return std::unexpected(std::move(center.error()));
        auto anchorJson = property("anchorPart");
        if (!anchorJson)
            return std::unexpected(std::move(anchorJson.error()));
        auto anchor = anchorJson->as<String>();
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        auto groupsJson = property("transformationGroups");
        if (!groupsJson)
            return std::unexpected(std::move(groupsJson.error()));
        auto groupNames = groupsJson->as<StringList>();
        if (!groupNames)
            return std::unexpected(std::move(groupNames.error()));

        // Replace only the first named arm rotation; without it, use the authored chain unchanged.
        std::span<String const> groups(*groupNames);
        std::string_view rotationGroup = front ? "frontArmRotation" : "backArmRotation";
        auto marker = std::find(groups.begin(), groups.end(), rotationGroup);
        auto index = static_cast<std::size_t>(marker - groups.begin());
        auto transform = animator.group_transformation(groups.first(index));
        if (!transform)
            return std::unexpected(std::move(transform.error()));
        if (marker != groups.end()) {
            transform->rotate(armAngle, *center);
            auto suffix = groups.subspan(index + 1);
            if (!suffix.empty()) {
                auto after = animator.group_transformation(suffix);
                if (!after)
                    return std::unexpected(std::move(after.error()));
                *transform = *after * *transform;
            }
        }
        auto parent = animator.part_transformation(*anchor);
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        position = (*parent * *transform).transform_point(offset + *center);
    } else {
        auto bob = bob_y_offset(1.f);
        if (!bob)
            return std::unexpected(std::move(bob.error()));
        if (!get_hand_(hand).holdingItem)
            return Vec2F();
        auto center = front
                          ? config_.frontArmRotationCenter + Vec2F(0, *bob)
                          : config_.backArmRotationCenter + Vec2F(0, *bob) + config_.backArmOffset;
        position = offset.rotate(armAngle) + center;
    }
    if (facingDirection == Direction::Left)
        position[0] *= -1;
    return position;
}

std::expected<Vec2F, StarException> Humanoid::hand_offset(ToolHand hand,
                                                          Direction facingDirection) const {
    bool const primaryInFront = facingDirection == Direction::Left || twoHanded_;
    bool const front = (hand == ToolHand::Primary) == primaryInFront;
    if (!useAnimation_)
        return config_.frontHandPosition -
               (front ? config_.frontArmRotationCenter : config_.backArmRotationCenter);

    auto const& pivot = front ? frontArmRotationPoint_ : backArmRotationPoint_;
    auto item = networkedAnimator_->part_property(front ? frontItemPart_ : backItemPart_, "offset");
    if (!item)
        return std::unexpected(std::move(item.error()));
    auto position = item->as<Vec2F>();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto property = networkedAnimator_->part_property(pivot.first, pivot.second);
    if (!property)
        return std::unexpected(std::move(property.error()));
    auto center = property->as<Vec2F>();
    if (!center)
        return std::unexpected(std::move(center.error()));
    return *position - *center;
}

Humanoid::HandDrawingInfo const& Humanoid::get_hand_(ToolHand hand) const {
    return hand == ToolHand::Primary ? primaryHand_ : altHand_;
}

String Humanoid::get_head_from_identity() const {
    return framesets_.head;
}

String Humanoid::get_body_from_identity() const {
    return framesets_.body;
}

String Humanoid::get_body_mask_from_identity() const {
    return framesets_.bodyMask;
}

String Humanoid::get_body_head_mask_from_identity() const {
    return framesets_.bodyHeadMask;
}

String Humanoid::get_facial_emotes_from_identity() const {
    return framesets_.emote;
}

String Humanoid::get_hair_from_identity() const {
    return framesets_.hair;
}

String Humanoid::get_facial_hair_from_identity() const {
    return framesets_.facialHair;
}

String Humanoid::get_facial_mask_from_identity() const {
    return framesets_.facialMask;
}

String Humanoid::get_back_arm_from_identity() const {
    return framesets_.backArm;
}

String Humanoid::get_front_arm_from_identity() const {
    return framesets_.frontArm;
}

String Humanoid::get_vapor_trail_frameset() const {
    return framesets_.vaporTrail;
}

Directives const& Humanoid::get_body_directives_() const {
    return identity_.bodyDirectives;
}

Directives const& Humanoid::get_hair_directives_() const {
    return identity_.hairDirectives;
}

Directives const& Humanoid::get_emote_directives_() const {
    return identity_.emoteDirectives;
}

Directives const& Humanoid::get_facial_hair_directives_() const {
    return identity_.facialHairDirectives;
}

Directives const& Humanoid::get_facial_mask_directives_() const {
    return identity_.facialMaskDirectives;
}

DirectivesGroup const& Humanoid::get_helmet_mask_directives_group_() const {
    return fashion_->helmetMaskDirectivesGroup;
}

std::expected<int, StarException> Humanoid::arm_frame_for_(int baseFrame) const {
    if (state_ != Walk && state_ != Run)
        return baseFrame;
    auto const& sequence = state_ == Walk ? config_.armWalkSeq : config_.armRunSeq;
    auto frame = sequence.at(movingBackwards_ ? sequence.size() - baseFrame : baseFrame - 1);
    if (!frame)
        return std::unexpected(std::move(frame.error()));
    return frame->get();
}

int Humanoid::body_frame_for_(int baseFrame) const {
    if (movingBackwards_ && (state_ == Walk || state_ == Run))
        return config_.timing.stateFrames[state_] - baseFrame + 1;
    return baseFrame;
}

std::expected<Humanoid::CachedDance, StarException>
Humanoid::load_dance_(String const& name) const {
    auto resources = root_.content().snapshot<DanceDatabase>();
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    auto const& database = resources->get<DanceDatabase>();
    auto definition = database.get().get_dance(name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return CachedDance{std::move(*definition), database.generation().publication};
}

std::expected<std::optional<std::reference_wrapper<Dance const>>, StarException>
Humanoid::current_dance_() const {
    if (!dance_)
        return std::nullopt;
    if (cachedDance_.generation != root_.content().publication()) {
        auto refreshed = load_dance_(*dance_);
        if (!refreshed)
            return std::unexpected(std::move(refreshed.error()));
        cachedDance_ = std::move(*refreshed);
    }
    return std::cref(*cachedDance_.definition);
}

std::expected<std::optional<std::reference_wrapper<DanceStep const>>, StarException>
Humanoid::sample_dance_step_(float interpolation) const {
    if (!dance_)
        return std::nullopt;
    return dance_step_at_(lerp(interpolation, previousDanceTimer_, danceTimer_));
}

std::expected<std::optional<std::reference_wrapper<DanceStep const>>, StarException>
Humanoid::dance_step_at_(float timer) const {
    auto resolved = current_dance_();
    if (!resolved)
        return std::unexpected(std::move(resolved.error()));
    if (!*resolved)
        return std::nullopt;
    auto stateName = enum_name<STATE_NAMES>(state_);
    if (!stateName)
        return std::unexpected(std::move(stateName.error()));
    auto const& dance = (*resolved)->get();
    if (std::ranges::none_of(dance.states,
                             [&](String const& state) { return state == *stateName; }))
        return std::nullopt;
    return dance.step_at(timer);
}

Humanoid::AnimationGroupRef Humanoid::movement_animation_group_(State state, bool backwards) const {
    if (backwards)
        if (auto group = animationStatesBackwards_.find_ref(state))
            return group;
    return animationStates_.find_ref(state);
}

std::expected<float, StarException> Humanoid::bob_y_offset(float interpolation) const {
    int frame =
        config_.timing.state_seq(lerp(interpolation, previousAnimationTimer_, animationTimer_),
                                 state_);
    return bob_for_body_frame_(body_frame_for_(frame));
}

std::expected<float, StarException> Humanoid::bob_for_body_frame_(int bodyFrame) const {
    switch (state_) {
        case Run:
            {
                auto bob = config_.runBob.at(bodyFrame - 1);
                if (!bob)
                    return std::unexpected(std::move(bob.error()));
                return config_.runFallOffset + bob->get();
            }
        case Walk:
        case Swim:
            {
                auto bob = (state_ == Walk ? config_.walkBob : config_.swimBob).at(bodyFrame - 1);
                if (!bob)
                    return std::unexpected(std::move(bob.error()));
                return bob->get();
            }
        case Fall:
            return config_.runFallOffset;
        case Jump:
            return config_.jumpBob;
        case Duck:
            return config_.duckOffset;
        case Sit:
            return config_.sitOffset;
        case Lay:
            return config_.layOffset;
        default:
            return 0.f;
    }
}

std::expected<Vec2F, StarException> Humanoid::arm_adjustment() const {
    auto checked639 = bob_y_offset(1.f);
    if (!checked639)
        return std::unexpected(std::move(checked639.error()));
    return Vec2F(0, std::move(*checked639));
}

std::expected<Vec2F, StarException> Humanoid::mouth_offset(bool ignoreAdjustments) const {
    if (ignoreAdjustments) {
        return (config_.mouthOffset).rotate(rotation_);
    } else {
        if (useAnimation_) {
            auto checked640 =
                networkedAnimator_->part_point(mouthOffsetPoint_.first, mouthOffsetPoint_.second);
            if (!checked640)
                return std::unexpected(std::move(checked640.error()));
            return std::move(*checked640).value_or(config_.mouthOffset).rotate(rotation_);
        }

        auto checked641 = bob_y_offset(1.f);
        if (!checked641)
            return std::unexpected(std::move(checked641.error()));
        Vec2F headPosition(0, std::move(*checked641));
        headPosition += base_head_offset_();

        return (config_.mouthOffset + headPosition).rotate(rotation_);
    }
}

std::expected<Vec2F, StarException> Humanoid::feet_offset() const {
    if (useAnimation_) {
        auto checked642 =
            networkedAnimator_->part_point(feetOffsetPoint_.first, feetOffsetPoint_.second);
        if (!checked642)
            return std::unexpected(std::move(checked642.error()));
        return std::move(*checked642).value_or(config_.feetOffset).rotate(rotation_);
    }
    return config_.feetOffset.rotate(rotation_);
}

namespace {
std::expected<Vec2F, StarException> armor_offset(NetworkedAnimator const& animator,
                                                 std::pair<String, String> const& binding,
                                                 Vec2F fallback, float rotation) {
    if (binding.first.empty())
        return fallback.rotate(rotation);
    auto point = animator.part_point(binding.first, binding.second);
    if (!point)
        return std::unexpected(std::move(point.error()));
    return point->value_or(fallback).rotate(rotation);
}
}  // namespace

std::expected<Vec2F, StarException> Humanoid::head_armor_offset() const {
    if (useAnimation_)
        return armor_offset(*networkedAnimator_, headArmorOffsetPoint_, config_.headArmorOffset,
                            rotation_);

    auto checked644 = bob_y_offset(1.f);
    if (!checked644)
        return std::unexpected(std::move(checked644.error()));
    Vec2F headPosition(0, std::move(*checked644));
    headPosition += base_head_offset_();

    return (config_.headArmorOffset + headPosition).rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::chest_armor_offset() const {
    if (useAnimation_)
        return armor_offset(*networkedAnimator_, chestArmorOffsetPoint_, config_.chestArmorOffset,
                            rotation_);

    auto checked646 = bob_y_offset(1.f);
    if (!checked646)
        return std::unexpected(std::move(checked646.error()));
    Vec2F position(0, std::move(*checked646));
    return (config_.chestArmorOffset + position).rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::legs_armor_offset() const {
    if (useAnimation_)
        return armor_offset(*networkedAnimator_, legsArmorOffsetPoint_, config_.legsArmorOffset,
                            rotation_);
    return config_.legsArmorOffset.rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::back_armor_offset() const {
    if (useAnimation_)
        return armor_offset(*networkedAnimator_, backArmorOffsetPoint_, config_.backArmorOffset,
                            rotation_);
    auto checked649 = bob_y_offset(1.f);
    if (!checked649)
        return std::unexpected(std::move(checked649.error()));
    Vec2F position(0, std::move(*checked649));
    return (config_.backArmorOffset + position).rotate(rotation_);
}

String Humanoid::default_death_particles() const {
    return config_.defaultDeathParticles;
}

namespace {
std::expected<List<Particle>, StarException>
humanoid_particles(Root& root, Json const& emitters, String const& name, bool deathEvent) {
    auto database = root.content().get<ParticleDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto definitions = emitters.get(name).and_then(
        [](Json const& emitter) { return emitter.get("particles", {}); });
    auto decode = [&](Json const& particle) {
        return particle.get("particle", {}).and_then([&](Json const& spec) {
            return (*database)->particle(spec);
        });
    };
    if (!deathEvent)
        return definitions.and_then(
            [&](Json const& entries) { return json_to_list<Particle>(entries, decode); });

    auto skip = [&](StarException error) {
        return recover_event_error(root.logger(), "Skipping player death particles",
                                   error.with_context(Star::format("Emitter '{}'", name)));
    };
    auto entries = definitions.and_then([](Json const& value) { return value.array_ref(); });
    List<Particle> particles;
    if (!entries) {
        if (auto recovered = skip(std::move(entries.error())); !recovered)
            return std::unexpected(std::move(recovered.error()));
        return particles;
    }
    particles.reserve(entries->get().size());
    for (auto const& entry : entries->get()) {
        auto particle = decode(entry);
        if (particle)
            particles.push_back(std::move(*particle));
        else if (auto recovered = skip(std::move(particle.error())); !recovered)
            return std::unexpected(std::move(recovered.error()));
    }
    return particles;
}
}  // namespace

std::expected<List<Particle>, StarException> Humanoid::particles(String const& name) const {
    return humanoid_particles(root_, config_.particleEmitters, name, false);
}

std::expected<List<Particle>, StarException> Humanoid::death_particles(String const& name) const {
    return humanoid_particles(root_, config_.particleEmitters, name, true);
}

Json const& Humanoid::default_movement_parameters() const {
    return config_.defaultMovementParameters;
}
std::optional<Json> const& Humanoid::player_movement_parameters() const {
    return config_.playerMovementParameters;
}

std::expected<std::pair<Vec2F, Directives>, StarException>
Humanoid::extract_scale_from_directives(Directives const& directives) {
    if (!directives)
        return std::make_pair(Vec2F::filled(1.f), Directives());

    List<std::reference_wrapper<Directives::Entry const>> entries;
    std::size_t toReserve = 0;
    std::optional<Vec2F> scale;

    for (auto const& entry : directives.entries()) {
        auto string = directives.entry_string(entry);
        auto scaleNearest = string.starts_with("scalenearest");
        if (!scaleNearest)
            return std::unexpected(std::move(scaleNearest.error()));
        if (*scaleNearest && string.utf8().find("skip") == npos) {
            auto const& operation = directives.entry_operation(entry);
            if (std::holds_alternative<ScaleImageOperation>(operation)) {
                auto const& op = std::get<ScaleImageOperation>(operation);
                scale = scale.value_or(Vec2F::filled(1.f)).piecewise_multiply(op.scale);
                continue;
            }
        }
        entries.emplace_back(std::cref(entry));
        toReserve += string.utf8_size() + 1;
    }

    if (!scale)
        return std::make_pair(Vec2F::filled(1.f), directives);

    String mergedDirectives;
    mergedDirectives.reserve(toReserve);
    for (auto const& entry : entries) {
        if (entry.get().begin > 0)
            mergedDirectives.append("?");
        mergedDirectives.append(directives.entry_string(entry.get()));
    }

    ImageScriptScope source(directives.script_source());
    return std::make_pair(*scale, Directives(std::move(mergedDirectives)));
}

std::optional<std::reference_wrapper<NetworkedAnimator>> Humanoid::networked_animator() {
    return optional_ref(networkedAnimator_);
}
std::optional<std::reference_wrapper<NetworkedAnimator const>>
Humanoid::networked_animator() const {
    if (!networkedAnimator_)
        return std::nullopt;
    return std::cref(*networkedAnimator_);
}

List<String> Humanoid::animation_scripts() const {
    return animationScripts_;
}

std::expected<Json, StarException> Humanoid::humanoid_config(bool withOverrides) {
    if (withOverrides)
        return json_merge(baseConfig_, mergeConfig_);
    return baseConfig_;
}

NetHumanoid::NetHumanoid(Root& root) : root_(root) {}

std::expected<std::shared_ptr<NetHumanoid>, StarException> NetHumanoid::create(Root& root) {
    return create(root, HumanoidIdentity(), JsonObject(), Json());
}

std::expected<std::shared_ptr<NetHumanoid>, StarException>
NetHumanoid::create(Root& root, HumanoidIdentity identity, JsonObject parameters, Json config) {
    auto wrapper = std::shared_ptr<NetHumanoid>(new NetHumanoid(root));
    wrapper->config_ = config;
    auto humanoid = Humanoid::create(root, identity, parameters, config, std::nullopt);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    wrapper->humanoidParameters_.reset(std::move(parameters));
    wrapper->humanoid_ = std::move(*humanoid);
    auto elements = wrapper->setup_net_elements_();
    if (!elements)
        return std::unexpected(std::move(elements.error()));
    return wrapper;
}

std::expected<void, StarException> NetHumanoid::net_store(DataStream& ds,
                                                          NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return {};
    auto fields = ds << humanoid_->identity() << humanoidParameters_.base_map() << config_;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    return NetElementSyncGroup::net_store(ds, rules);
}

std::expected<void, StarException> NetHumanoid::net_load(DataStream& ds,
                                                         NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    HumanoidIdentity identity;
    JsonObject parameters;
    Json config;
    auto fields = ds >> identity >> parameters >> config;
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    auto humanoid = Humanoid::create(root_, identity, parameters, config, std::nullopt);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    config_ = std::move(config);
    humanoidParameters_.reset(std::move(parameters));
    humanoid_ = std::move(*humanoid);
    auto elements = setup_net_elements_();
    if (!elements)
        return std::unexpected(std::move(elements.error()));
    return NetElementSyncGroup::net_load(ds, rules);
}

std::expected<void, StarException> NetHumanoid::net_elements_need_load(bool) {
    return {};
}

std::expected<void, StarException> NetHumanoid::net_elements_need_store() {
    if (humanoidParameters_.pull_updated())
        return humanoid_->set_humanoid_parameters(humanoidParameters_.base_map());
    return {};
}

std::shared_ptr<Humanoid> NetHumanoid::humanoid() {
    return humanoid_;
}

JsonObject NetHumanoid::humanoid_parameters() {
    return humanoidParameters_.base_map();
}

std::expected<void, StarException> NetHumanoid::set_humanoid_parameters(JsonObject parameters) {
    auto applied = humanoid_->set_humanoid_parameters(parameters);
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    humanoidParameters_.reset(std::move(parameters));
    humanoidParameters_.pull_updated();  // Already applied; no need to reparse on the next store.
    return {};
}

std::expected<void, StarException> NetHumanoid::setup_net_elements_() {
    clear_net_elements();
    auto animator = add_net_element(humanoid_->networked_animator()->get());
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    return add_net_element(humanoidParameters_);
}
}  // namespace Star
