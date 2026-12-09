import star.memory;
import star.json;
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
using EmoteMap = EnumMap<HumanoidEmote>;

std::expected<EmoteMap, StarException> make_emote_map(bool frameNames) {
    EmoteMap result;
    for (auto const& description : EMOTE_DESCRIPTIONS) {
        auto added = result.add(
            {description.state, String(frameNames ? description.frame : description.name)});
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return result;
}

auto const EMOTE_FRAME_NAMES = make_emote_map(true);
}  // namespace

extern std::expected<EnumMap<HumanoidEmote>, StarException> const HUMANOID_EMOTE_NAMES =
    make_emote_map(false);

std::expected<Personality, StarException> parse_personality_array(Json const& config) {
    {
        auto checked1 = config.get_string(0);
        if (!checked1)
            return std::unexpected(std::move(checked1.error()));
        auto checked2 = config.get_string(1);
        if (!checked2)
            return std::unexpected(std::move(checked2.error()));
        auto checked3 = config.get(2);
        if (!checked3)
            return std::unexpected(std::move(checked3.error()));
        auto checked4 = json_to_vec2f(std::move(*checked3));
        if (!checked4)
            return std::unexpected(std::move(checked4.error()));
        auto checked5 = config.get(3);
        if (!checked5)
            return std::unexpected(std::move(checked5.error()));
        auto checked6 = json_to_vec2f(std::move(*checked5));
        if (!checked6)
            return std::unexpected(std::move(checked6.error()));
        return Personality{std::move(*checked1), std::move(*checked2), std::move(*checked4),
                           std::move(*checked6)};
    }
}

std::expected<std::reference_wrapper<Personality>, StarException>
parse_personality(Personality& personality, Json const& config) {
    {
        auto checked7 = config.opt("idle");
        if (!checked7)
            return std::unexpected(std::move(checked7.error()));
        if (auto idle = std::move(*checked7)) {
            auto idleValue = idle->to_string();
            if (!idleValue)
                return std::unexpected(std::move(idleValue.error()));
            personality.idle = std::move(*idleValue);
        }
    }
    {
        auto checked8 = config.opt("armIdle");
        if (!checked8)
            return std::unexpected(std::move(checked8.error()));
        if (auto armIdle = std::move(*checked8)) {
            auto armIdleValue = armIdle->to_string();
            if (!armIdleValue)
                return std::unexpected(std::move(armIdleValue.error()));
            personality.armIdle = std::move(*armIdleValue);
        }
    }
    {
        auto checked9 = config.opt("headOffset");
        if (!checked9)
            return std::unexpected(std::move(checked9.error()));
        if (auto headOffset = std::move(*checked9)) {
            auto checked10 = json_to_vec2f(*headOffset);
            if (!checked10)
                return std::unexpected(std::move(checked10.error()));
            personality.headOffset = std::move(*checked10);
        }
    }
    {
        auto checked11 = config.opt("armOffset");
        if (!checked11)
            return std::unexpected(std::move(checked11.error()));
        if (auto armOffset = std::move(*checked11)) {
            auto checked12 = json_to_vec2f(*armOffset);
            if (!checked12)
                return std::unexpected(std::move(checked12.error()));
            personality.armOffset = std::move(*checked12);
        }
    }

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

std::expected<HumanoidIdentity, StarException> HumanoidIdentity::create(Json config) {
    HumanoidIdentity identity;
    if (config.is_null())
        config = JsonObject();

    {
        auto checked13 = config.get_string("name", "Humanoid");
        if (!checked13)
            return std::unexpected(std::move(checked13.error()));
        identity.name = std::move(*checked13);
    }
    {
        auto checked14 = config.get_string("species", "human");
        if (!checked14)
            return std::unexpected(std::move(checked14.error()));
        identity.species = std::move(*checked14);
    }
    {
        auto checked15 = config.get_string("gender", "male");
        if (!checked15)
            return std::unexpected(std::move(checked15.error()));
        auto checked16 = enum_value<GENDER_NAMES>(*checked15);
        if (!checked16)
            return std::unexpected(std::move(checked16.error()));
        identity.gender = *checked16;
    }
    {
        auto checked17 = config.get_string("hairGroup", "hair");
        if (!checked17)
            return std::unexpected(std::move(checked17.error()));
        identity.hairGroup = std::move(*checked17);
    }
    {
        auto checked18 = config.get_string("hairType", "male1");
        if (!checked18)
            return std::unexpected(std::move(checked18.error()));
        identity.hairType = std::move(*checked18);
    }
    {
        auto checked19 = config.get_string("hairDirectives", "");
        if (!checked19)
            return std::unexpected(std::move(checked19.error()));
        identity.hairDirectives = std::move(*checked19);
    }
    {
        auto checked20 = config.get_string("bodyDirectives", "");
        if (!checked20)
            return std::unexpected(std::move(checked20.error()));
        identity.bodyDirectives = std::move(*checked20);
    }
    {
        auto checked21 = config.opt_string("emoteDirectives");
        if (!checked21)
            return std::unexpected(std::move(checked21.error()));
        if (auto jEmoteDirectives =
                std::move(*checked21))  // Passing Directives as a default arg would be inefficient
        {
            auto checked22 = take_optional(jEmoteDirectives);
            if (!checked22)
                return std::unexpected(std::move(checked22.error()));
            identity.emoteDirectives = std::move(*checked22);
        } else
            identity.emoteDirectives = identity.bodyDirectives;
    }

    {
        auto checked23 = config.get_string("facialHairGroup", "");
        if (!checked23)
            return std::unexpected(std::move(checked23.error()));
        identity.facialHairGroup = std::move(*checked23);
    }
    {
        auto checked24 = config.get_string("facialHairType", "");
        if (!checked24)
            return std::unexpected(std::move(checked24.error()));
        identity.facialHairType = std::move(*checked24);
    }
    {
        auto checked25 = config.get_string("facialHairDirectives", "");
        if (!checked25)
            return std::unexpected(std::move(checked25.error()));
        identity.facialHairDirectives = std::move(*checked25);
    }
    {
        auto checked26 = config.get_string("facialMaskGroup", "");
        if (!checked26)
            return std::unexpected(std::move(checked26.error()));
        identity.facialMaskGroup = std::move(*checked26);
    }
    {
        auto checked27 = config.get_string("facialMaskType", "");
        if (!checked27)
            return std::unexpected(std::move(checked27.error()));
        identity.facialMaskType = std::move(*checked27);
    }
    {
        auto checked28 = config.get_string("facialMaskDirectives", "");
        if (!checked28)
            return std::unexpected(std::move(checked28.error()));
        identity.facialMaskDirectives = std::move(*checked28);
    }

    {
        auto checked29 = config.get_string("personalityIdle", "idle.1");
        if (!checked29)
            return std::unexpected(std::move(checked29.error()));
        identity.personality.idle = std::move(*checked29);
    }
    {
        auto checked30 = config.get_string("personalityArmIdle", "idle.1");
        if (!checked30)
            return std::unexpected(std::move(checked30.error()));
        identity.personality.armIdle = std::move(*checked30);
    }
    {
        auto checked31 = config.get("personalityHeadOffset", JsonArray{0, 0});
        if (!checked31)
            return std::unexpected(std::move(checked31.error()));
        auto checked32 = json_to_vec2f(std::move(*checked31));
        if (!checked32)
            return std::unexpected(std::move(checked32.error()));
        identity.personality.headOffset = std::move(*checked32);
    }
    {
        auto checked33 = config.get("personalityArmOffset", JsonArray{0, 0});
        if (!checked33)
            return std::unexpected(std::move(checked33.error()));
        auto checked34 = json_to_vec2f(std::move(*checked33));
        if (!checked34)
            return std::unexpected(std::move(checked34.error()));
        identity.personality.armOffset = std::move(*checked34);
    }

    {
        auto checked35 = config.get("color", JsonArray({51, 117, 237, 255}));
        if (!checked35)
            return std::unexpected(std::move(checked35.error()));
        auto checked36 = json_to_color(std::move(*checked35));
        if (!checked36)
            return std::unexpected(std::move(checked36.error()));
        identity.color = checked36->to_rgba();
    }

    {
        auto checked38 = config.opt_string("imagePath");
        if (!checked38)
            return std::unexpected(std::move(checked38.error()));
        identity.imagePath = std::move(*checked38);
    }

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

    {
        auto checked81 = config.contains("stateCycle");
        if (!checked81)
            return std::unexpected(std::move(checked81.error()));
        if (std::move(*checked81)) {
            auto checked82 = config.get("stateCycle");
            if (!checked82)
                return std::unexpected(std::move(checked82.error()));
            auto checked83 = json_to_array_f<state_size>(std::move(*checked82));
            if (!checked83)
                return std::unexpected(std::move(checked83.error()));
            timing.stateCycle = std::move(*checked83);
        }
    }
    {
        auto checked84 = config.contains("stateFrames");
        if (!checked84)
            return std::unexpected(std::move(checked84.error()));
        if (std::move(*checked84)) {
            auto checked85 = config.get("stateFrames");
            if (!checked85)
                return std::unexpected(std::move(checked85.error()));
            auto checked86 = json_to_array_u<state_size>(std::move(*checked85));
            if (!checked86)
                return std::unexpected(std::move(checked86.error()));
            timing.stateFrames = std::move(*checked86);
        }
    }

    auto cycles = config.get("emoteCycle");
    if (!cycles)
        return std::unexpected(std::move(cycles.error()));
    auto frames = config.get("emoteFrames");
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto cycleValues = json_to_array_d<EMOTE_SIZE>(*cycles);
    if (!cycleValues)
        return std::unexpected(std::move(cycleValues.error()));
    auto frameValues = json_to_array_d<EMOTE_SIZE>(*frames);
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

std::expected<EnumMap<Humanoid::State>, StarException> const Humanoid::STATE_NAMES =
    EnumMap<Humanoid::State>::create({
        {Humanoid::State::Idle, "idle"},
        {Humanoid::State::Walk, "walk"},
        {Humanoid::State::Run, "run"},
        {Humanoid::State::Jump, "jump"},
        {Humanoid::State::Fall, "fall"},
        {Humanoid::State::Swim, "swim"},
        {Humanoid::State::SwimIdle, "swimIdle"},
        {Humanoid::State::Duck, "duck"},
        {Humanoid::State::Sit, "sit"},
        {Humanoid::State::Lay, "lay"},
    });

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
    auto database = root.species_database();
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
    auto gender = enum_name<GENDER_NAMES>(identity.gender);
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    String genderName(*gender);
    if (useAnimation_) {
        // Stage tag resolution: authored tags can fail to parse, and later
        // frameset tags can refer to ones already resolved in this update.
        auto& animator = *networkedAnimator_;
        auto head = animator.get_local_transformation_group("personalityHeadOffset");
        if (!head)
            return std::unexpected(std::move(head.error()));
        auto arm = animator.get_local_transformation_group("personalityArmOffset");
        if (!arm)
            return std::unexpected(std::move(arm.error()));

        auto installBaseTags = [&](auto& target) {
            target.set_local_tag("name", identity.name);
            target.set_local_tag("species", identity.species);
            target.set_local_tag("gender", genderName);
            target.set_local_tag("hairGroup", identity.hairGroup);
            target.set_local_tag("hairType", identity.hairType);
            target.set_local_tag("hairDirectives", identity.hairDirectives.string());
            target.set_local_tag("bodyDirectives", identity.bodyDirectives.string());
            target.set_local_tag("emoteDirectives", identity.emoteDirectives.string());
            target.set_local_tag("facialHairGroup", identity.facialHairGroup);
            target.set_local_tag("facialHairType", identity.facialHairType);
            target.set_local_tag("facialHairDirectives", identity.facialHairDirectives.string());
            target.set_local_tag("facialMaskGroup", identity.facialHairGroup);
            target.set_local_tag("facialMaskType", identity.facialHairType);
            target.set_local_tag("facialMaskDirectives", identity.facialMaskDirectives.string());
            target.set_local_tag("personalityIdle", identity.personality.idle);
            target.set_local_tag("personalityArmIdle", identity.personality.armIdle);
            auto frameset = [](String const& group, String const& type) {
                return type.empty() ? String{} : String(Star::format("{}/{}.png", group, type));
            };
            target.set_local_tag("hairFrameset", frameset(identity.hairGroup, identity.hairType));
            target.set_local_tag("facialHairFrameset",
                                 frameset(identity.facialHairGroup, identity.facialHairType));
            target.set_local_tag("facialMaskFrameset",
                                 frameset(identity.facialMaskGroup, identity.facialMaskType));
        };
        List<std::pair<String, String>> framesetTags;
        if (!identityFramesetTags_.empty()) {
            framesetTags.reserve(identityFramesetTags_.size());
            auto sample = animator.sample(1.0f);
            installBaseTags(sample);
            for (auto const& [name, value] : identityFramesetTags_) {
                auto resolvedName = sample.apply_part_tags("anchor", name);
                if (!resolvedName)
                    return std::unexpected(std::move(resolvedName.error()));
                auto resolvedValue = sample.apply_part_tags("anchor", value);
                if (!resolvedValue)
                    return std::unexpected(std::move(resolvedValue.error()));
                sample.set_local_tag(*resolvedName, *resolvedValue);
                framesetTags.emplace_back(std::move(*resolvedName), std::move(*resolvedValue));
            }
        }

        if (auto result =
                animator.set_local_transformation_group("personalityHeadOffset",
                                                        Mat3F::translation(
                                                            identity.personality.headOffset /
                                                            TILE_PIXELS));
            !result)
            return std::unexpected(std::move(result.error()));
        if (auto result =
                animator.set_local_transformation_group("personalityArmOffset",
                                                        Mat3F::translation(
                                                            identity.personality.armOffset /
                                                            TILE_PIXELS));
            !result)
            return std::unexpected(std::move(result.error()));
        installBaseTags(animator);
        for (auto& [name, value] : framesetTags)
            animator.set_local_tag(std::move(name), std::move(value));
    }

    genderName_ = std::move(genderName);
    identity_ = identity;
    headFrameset_ = get_head_from_identity();
    bodyFrameset_ = get_body_from_identity();
    emoteFrameset_ = get_facial_emotes_from_identity();
    hairFrameset_ = get_hair_from_identity();
    facialHairFrameset_ = get_facial_hair_from_identity();
    facialMaskFrameset_ = get_facial_mask_from_identity();
    backArmFrameset_ = get_back_arm_from_identity();
    frontArmFrameset_ = get_front_arm_from_identity();
    vaporTrailFrameset_ = get_vapor_trail_frameset();
    if (config_.useBodyMask)
        bodyMaskFrameset_ = get_body_mask_from_identity();
    if (config_.useBodyHeadMask)
        bodyHeadMaskFrameset_ = get_body_head_mask_from_identity();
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
    auto timingConfig = config.get("humanoidTiming");
    if (!timingConfig)
        return std::unexpected(std::move(timingConfig.error()));
    // Reject non-objects here instead of letting HumanoidTiming fall back to root assets.
    if (auto object = timingConfig->object_ptr(); !object)
        return std::unexpected(std::move(object.error()));
    auto timing = HumanoidTiming::create(root_, std::move(*timingConfig));
    if (!timing)
        return std::unexpected(std::move(timing.error()));

    auto pixelVector = [](Json const& value) {
        return json_to_vec2f(value).transform([](Vec2F offset) { return offset / TILE_PIXELS; });
    };
    auto offset = [&](String const& key) { return config.get(key).and_then(pixelVector); };
    auto scalar = [&](String const& key) {
        return config.get_double(key).transform(
            [](double pixels) { return static_cast<float>(pixels / TILE_PIXELS); });
    };
    auto pixelsList = [&](String const& key) -> std::expected<List<float>, StarException> {
        auto array = config.get(key).and_then(&Json::array_ptr);
        if (!array)
            return std::unexpected(std::move(array.error()));
        List<float> values;
        values.reserve((*array)->size());
        for (auto const& element : **array) {
            auto pixels = element.to_double();
            if (!pixels)
                return std::unexpected(std::move(pixels.error()));
            values.push_back(static_cast<float>(*pixels / TILE_PIXELS));
        }
        return values;
    };

    Config next;
    next.timing = std::move(*timing);
    std::optional<StarException> error;
    auto read = [&error]<typename T, typename U>(T& field, std::expected<U, StarException> value)
    requires std::assignable_from<T&, U>
    {
        if (!value) {
            error.emplace(std::move(value.error()));
            return false;
        }
        field = std::move(*value);
        return true;
    };
    if (!read(next.globalOffset, offset("globalOffset")) ||
        !read(next.headRunOffset, offset("headRunOffset")) ||
        !read(next.headSwimOffset, offset("headSwimOffset")) ||
        !read(next.runFallOffset, scalar("runFallOffset")) ||
        !read(next.duckOffset, scalar("duckOffset")) ||
        !read(next.headDuckOffset, offset("headDuckOffset")) ||
        !read(next.sitOffset, scalar("sitOffset")) || !read(next.layOffset, scalar("layOffset")) ||
        !read(next.headSitOffset, offset("headSitOffset")) ||
        !read(next.headLayOffset, offset("headLayOffset")) ||
        !read(next.recoilOffset, offset("recoilOffset")) ||
        !read(next.mouthOffset, offset("mouthOffset")) ||
        !read(next.feetOffset, offset("feetOffset")) ||
        !read(next.bodyFullbright, config.get_bool("bodyFullbright", false)) ||
        !read(next.useBodyMask, config.get_bool("useBodyMask", false)) ||
        !read(next.useBodyHeadMask, config.get_bool("useBodyHeadMask", false)) ||
        !read(next.headArmorOffset, offset("headArmorOffset")) ||
        !read(next.chestArmorOffset, offset("chestArmorOffset")) ||
        !read(next.legsArmorOffset, offset("legsArmorOffset")) ||
        !read(next.backArmorOffset, offset("backArmorOffset")) ||
        !read(next.bodyHidden, config.get_bool("bodyHidden", false)) ||
        !read(next.armWalkSeq, config.get("armWalkSeq").and_then(json_to_int_list)) ||
        !read(next.armRunSeq, config.get("armRunSeq").and_then(json_to_int_list)) ||
        !read(next.walkBob, pixelsList("walkBob")) || !read(next.runBob, pixelsList("runBob")) ||
        !read(next.swimBob, pixelsList("swimBob")) || !read(next.jumpBob, scalar("jumpBob")) ||
        !read(next.frontArmRotationCenter, offset("frontArmRotationCenter")) ||
        !read(next.backArmRotationCenter, offset("backArmRotationCenter")) ||
        !read(next.frontHandPosition, offset("frontHandPosition")) ||
        !read(next.backArmOffset, offset("backArmOffset")) ||
        !read(next.vaporTrailFrames, config.get_int("vaporTrailFrames")) ||
        !read(next.vaporTrailCycle, config.get_float("vaporTrailCycle")) ||
        !read(next.defaultDeathParticles, config.get_string("deathParticles")) ||
        !read(next.particleEmitters, config.get("particleEmitters")) ||
        !read(next.defaultMovementParameters, config.get("movementParameters")) ||
        !read(next.playerMovementParameters, config.opt("playerMovementParameters")))
        return std::unexpected(std::move(*error));

    auto center = config.opt("headRotationCenter");
    if (!center)
        return std::unexpected(std::move(center.error()));
    if (*center) {
        auto parsed = pixelVector(**center);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        next.headRotationCenter = *parsed;
    } else {
        next.headRotationCenter = Vec2F(0, -2) / TILE_PIXELS;
    }

    bool movementChanged = next.defaultMovementParameters != config_.defaultMovementParameters ||
                           next.playerMovementParameters != config_.playerMovementParameters;
    config_ = std::move(next);
    return movementChanged;
}

std::expected<void, StarException> Humanoid::load_animation() {
    auto checked174 = baseConfig_.opt("animation");
    if (!checked174)
        return std::unexpected(std::move(checked174.error()));
    auto animationConfig = std::move(*checked174);
    useAnimation_ = animationConfig.has_value();

    auto checked175 = baseConfig_.get_array("animationScripts", JsonArray());
    if (!checked175)
        return std::unexpected(std::move(checked175.error()));
    auto checked176 = json_to_string_list(std::move(*checked175));
    if (!checked176)
        return std::unexpected(std::move(checked176.error()));
    animationScripts_ = std::move(*checked176);

    animationStates_.clear();
    animationStatesBackwards_.clear();
    emoteAnimationStates_.clear();
    portraitAnimationStates_.clear();

    String animationPath = ("/humanoid/" + identity_.imagePath.value_or(identity_.species) + "/");
    if (useAnimation_) {
        auto checked177 = NetworkedAnimator::create(root_, *animationConfig, animationPath);
        if (!checked177)
            return std::unexpected(
                std::move(checked177.error())
                    .with_related(StarException(
                                      Star::format("Humanoid species '{}'", identity_.species)),
                                  "Loading humanoid animation"));
        networkedAnimator_ = std::move(*checked177);
    } else {
        auto checked178 = NetworkedAnimator::create(root_);
        if (!checked178)
            return std::unexpected(std::move(checked178.error()));
        networkedAnimator_ = std::move(*checked178);
    }

    if (useAnimation_) {
        auto checked179 = baseConfig_.get_string("frontHandItemPart", "frontHandItem");
        if (!checked179)
            return std::unexpected(std::move(checked179.error()));
        frontItemPart_ = std::move(*checked179);
        auto checked180 = baseConfig_.get_string("backHandItemPart", "backHandItem");
        if (!checked180)
            return std::unexpected(std::move(checked180.error()));
        backItemPart_ = std::move(*checked180);

        auto checked181 = baseConfig_.get_string("headRotationPart", "head");
        if (!checked181)
            return std::unexpected(std::move(checked181.error()));
        auto checked182 = baseConfig_.get_string("headRotationPartPoint", "rotationCenter");
        if (!checked182)
            return std::unexpected(std::move(checked182.error()));
        headRotationPoint_ = {std::move(*checked181), std::move(*checked182)};
        auto checked183 = baseConfig_.get_string("frontArmRotationPart", "frontArm");
        if (!checked183)
            return std::unexpected(std::move(checked183.error()));
        auto checked184 = baseConfig_.get_string("frontArmRotationPartPoint", "rotationCenter");
        if (!checked184)
            return std::unexpected(std::move(checked184.error()));
        frontArmRotationPoint_ = {std::move(*checked183), std::move(*checked184)};
        auto checked185 = baseConfig_.get_string("backArmRotationPart", "backArm");
        if (!checked185)
            return std::unexpected(std::move(checked185.error()));
        auto checked186 = baseConfig_.get_string("backArmRotationPartPoint", "rotationCenter");
        if (!checked186)
            return std::unexpected(std::move(checked186.error()));
        backArmRotationPoint_ = {std::move(*checked185), std::move(*checked186)};

        auto checked187 = baseConfig_.get_string("mouthOffsetPart", "head");
        if (!checked187)
            return std::unexpected(std::move(checked187.error()));
        auto checked188 = baseConfig_.get_string("mouthOffsetPartPoint", "mouthOffset");
        if (!checked188)
            return std::unexpected(std::move(checked188.error()));
        mouthOffsetPoint_ = {std::move(*checked187), std::move(*checked188)};
        auto checked189 = baseConfig_.get_string("headArmorOffsetPart", "headCosmetic");
        if (!checked189)
            return std::unexpected(std::move(checked189.error()));
        auto checked190 = baseConfig_.get_string("headArmorOffsetPartPoint", "armorOffset");
        if (!checked190)
            return std::unexpected(std::move(checked190.error()));
        headArmorOffsetPoint_ = {std::move(*checked189), std::move(*checked190)};
        auto checked191 = baseConfig_.get_string("chestArmorOffsetPart", "chestCosmetic");
        if (!checked191)
            return std::unexpected(std::move(checked191.error()));
        auto checked192 = baseConfig_.get_string("chestArmorOffsetPartPoint", "armorOffset");
        if (!checked192)
            return std::unexpected(std::move(checked192.error()));
        chestArmorOffsetPoint_ = {std::move(*checked191), std::move(*checked192)};
        auto checked193 = baseConfig_.get_string("legsArmorOffsetPart", "legsCosmetic");
        if (!checked193)
            return std::unexpected(std::move(checked193.error()));
        auto checked194 = baseConfig_.get_string("legsArmorOffsetPartPoint", "armorOffset");
        if (!checked194)
            return std::unexpected(std::move(checked194.error()));
        legsArmorOffsetPoint_ = {std::move(*checked193), std::move(*checked194)};
        auto checked195 = baseConfig_.get_string("backArmorOffsetPart", "backCosmetic");
        if (!checked195)
            return std::unexpected(std::move(checked195.error()));
        auto checked196 = baseConfig_.get_string("backArmorOffsetPartPoint", "armorOffset");
        if (!checked196)
            return std::unexpected(std::move(checked196.error()));
        backArmorOffsetPoint_ = {std::move(*checked195), std::move(*checked196)};
        auto checked197 = baseConfig_.get_string("feetOffsetPart", "body");
        if (!checked197)
            return std::unexpected(std::move(checked197.error()));
        auto checked198 = baseConfig_.get_string("feetOffsetPartPoint", "feetOffset");
        if (!checked198)
            return std::unexpected(std::move(checked198.error()));
        feetOffsetPoint_ = {std::move(*checked197), std::move(*checked198)};
        auto checked199 = baseConfig_.get_string("throwPart", "head");
        if (!checked199)
            return std::unexpected(std::move(checked199.error()));
        auto checked200 = baseConfig_.get_string("throwPartPoint", "mouthOffset");
        if (!checked200)
            return std::unexpected(std::move(checked200.error()));
        throwPoint_ = {std::move(*checked199), std::move(*checked200)};
        auto checked201 = baseConfig_.get_string("interactPart", "body");
        if (!checked201)
            return std::unexpected(std::move(checked201.error()));
        auto checked202 = baseConfig_.get_string("interactPartPoint", "interact");
        if (!checked202)
            return std::unexpected(std::move(checked202.error()));
        interactPoint_ = {std::move(*checked201), std::move(*checked202)};

        auto checked203 = baseConfig_.get_object("identityFramesetTags", JsonObject());
        if (!checked203)
            return std::unexpected(std::move(checked203.error()));
        auto checked204 =
            json_to_map_v<StringMap<String>>(std::move(*checked203), std::mem_fn(&Json::to_string));
        if (!checked204)
            return std::unexpected(std::move(checked204.error()));
        identityFramesetTags_ = std::move(*checked204);

        {
            auto checked205 = baseConfig_.get_object("stateAnimations", JsonObject());
            if (!checked205)
                return std::unexpected(std::move(checked205.error()));
            for (auto const& pair : std::move(*checked205)) {
                HashMap<String, AnimationStateArgs> animations;
                {
                    auto checked206 = pair.second.iterate_object();
                    if (!checked206)
                        return std::unexpected(std::move(checked206.error()));
                    for (auto const& anim : std::move(*checked206)) {
                        auto checked207 = anim.second.to_array();
                        if (!checked207)
                            return std::unexpected(std::move(checked207.error()));
                        auto args = std::move(*checked207);
                        auto checked208 = args.at(0);
                        if (!checked208)
                            return std::unexpected(std::move(checked208.error()));
                        auto checked209 = checked208->get().to_string();
                        if (!checked209)
                            return std::unexpected(std::move(checked209.error()));
                        auto checked210 = args.at(1);
                        if (!checked210)
                            return std::unexpected(std::move(checked210.error()));
                        auto checked211 = checked210->get().to_bool();
                        if (!checked211)
                            return std::unexpected(std::move(checked211.error()));
                        auto checked212 = args.at(2);
                        if (!checked212)
                            return std::unexpected(std::move(checked212.error()));
                        auto checked213 = checked212->get().to_bool();
                        if (!checked213)
                            return std::unexpected(std::move(checked213.error()));
                        animations.set(anim.first, {std::move(*checked209), std::move(*checked211),
                                                    std::move(*checked213)});
                    }
                }
                if (!STATE_NAMES)
                    return std::unexpected(STATE_NAMES.error());
                auto checked214 = STATE_NAMES->get_left(pair.first);
                if (!checked214)
                    return std::unexpected(std::move(checked214.error()));
                animationStates_.set(checked214->get(), animations);
            }
        }
        {
            auto checked215 = baseConfig_.get_object("stateAnimationsBackwards", JsonObject());
            if (!checked215)
                return std::unexpected(std::move(checked215.error()));
            for (auto const& pair : std::move(*checked215)) {
                HashMap<String, AnimationStateArgs> animations;
                {
                    auto checked216 = pair.second.iterate_object();
                    if (!checked216)
                        return std::unexpected(std::move(checked216.error()));
                    for (auto const& anim : std::move(*checked216)) {
                        auto checked217 = anim.second.to_array();
                        if (!checked217)
                            return std::unexpected(std::move(checked217.error()));
                        auto args = std::move(*checked217);
                        auto checked218 = args.at(0);
                        if (!checked218)
                            return std::unexpected(std::move(checked218.error()));
                        auto checked219 = checked218->get().to_string();
                        if (!checked219)
                            return std::unexpected(std::move(checked219.error()));
                        auto checked220 = args.at(1);
                        if (!checked220)
                            return std::unexpected(std::move(checked220.error()));
                        auto checked221 = checked220->get().to_bool();
                        if (!checked221)
                            return std::unexpected(std::move(checked221.error()));
                        auto checked222 = args.at(2);
                        if (!checked222)
                            return std::unexpected(std::move(checked222.error()));
                        auto checked223 = checked222->get().to_bool();
                        if (!checked223)
                            return std::unexpected(std::move(checked223.error()));
                        animations.set(anim.first, {std::move(*checked219), std::move(*checked221),
                                                    std::move(*checked223)});
                    }
                }
                if (!STATE_NAMES)
                    return std::unexpected(STATE_NAMES.error());
                auto checked224 = STATE_NAMES->get_left(pair.first);
                if (!checked224)
                    return std::unexpected(std::move(checked224.error()));
                animationStatesBackwards_.set(checked224->get(), animations);
            }
        }
        {
            auto checked225 = baseConfig_.get_object("emoteAnimations", JsonObject());
            if (!checked225)
                return std::unexpected(std::move(checked225.error()));
            for (auto const& pair : std::move(*checked225)) {
                HashMap<String, AnimationStateArgs> animations;
                {
                    auto checked226 = pair.second.iterate_object();
                    if (!checked226)
                        return std::unexpected(std::move(checked226.error()));
                    for (auto const& anim : std::move(*checked226)) {
                        auto checked227 = anim.second.to_array();
                        if (!checked227)
                            return std::unexpected(std::move(checked227.error()));
                        auto args = std::move(*checked227);
                        auto checked228 = args.at(0);
                        if (!checked228)
                            return std::unexpected(std::move(checked228.error()));
                        auto checked229 = checked228->get().to_string();
                        if (!checked229)
                            return std::unexpected(std::move(checked229.error()));
                        auto checked230 = args.at(1);
                        if (!checked230)
                            return std::unexpected(std::move(checked230.error()));
                        auto checked231 = checked230->get().to_bool();
                        if (!checked231)
                            return std::unexpected(std::move(checked231.error()));
                        auto checked232 = args.at(2);
                        if (!checked232)
                            return std::unexpected(std::move(checked232.error()));
                        auto checked233 = checked232->get().to_bool();
                        if (!checked233)
                            return std::unexpected(std::move(checked233.error()));
                        animations.set(anim.first, {std::move(*checked229), std::move(*checked231),
                                                    std::move(*checked233)});
                    }
                }
                if (!EMOTE_FRAME_NAMES)
                    return std::unexpected(EMOTE_FRAME_NAMES.error());
                auto emote = EMOTE_FRAME_NAMES->get_left(pair.first);
                if (!emote)
                    return std::unexpected(std::move(emote.error()));
                emoteAnimationStates_.set(emote->get(), std::move(animations));
            }
        }
        {
            auto checked235 = baseConfig_.get_object("portraitAnimations", JsonObject());
            if (!checked235)
                return std::unexpected(std::move(checked235.error()));
            for (auto const& pair : std::move(*checked235)) {
                HashMap<String, AnimationStateArgs> animations;
                {
                    auto checked236 = pair.second.iterate_object();
                    if (!checked236)
                        return std::unexpected(std::move(checked236.error()));
                    for (auto const& anim : std::move(*checked236)) {
                        auto checked237 = anim.second.to_array();
                        if (!checked237)
                            return std::unexpected(std::move(checked237.error()));
                        auto args = std::move(*checked237);
                        auto checked238 = args.at(0);
                        if (!checked238)
                            return std::unexpected(std::move(checked238.error()));
                        auto checked239 = checked238->get().to_string();
                        if (!checked239)
                            return std::unexpected(std::move(checked239.error()));
                        auto checked240 = args.at(1);
                        if (!checked240)
                            return std::unexpected(std::move(checked240.error()));
                        auto checked241 = checked240->get().to_bool();
                        if (!checked241)
                            return std::unexpected(std::move(checked241.error()));
                        auto checked242 = args.at(2);
                        if (!checked242)
                            return std::unexpected(std::move(checked242.error()));
                        auto checked243 = checked242->get().to_bool();
                        if (!checked243)
                            return std::unexpected(std::move(checked243.error()));
                        animations.set(anim.first, {std::move(*checked239), std::move(*checked241),
                                                    std::move(*checked243)});
                    }
                }
                auto checked244 = enum_value<PORTRAIT_MODE_NAMES>(pair.first);
                if (!checked244)
                    return std::unexpected(std::move(checked244.error()));
                portraitAnimationStates_.set(*checked244, animations);
            }
        }
    }
    return {};
}

void Humanoid::wearable_removed_(Wearable const& wearable) {
    auto& fashion = *fashion_;

    auto setTags = [&](HashMap<String, String> const& tags) {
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

std::expected<void, StarException>
Humanoid::set_wearable_from_head(std::uint8_t slot, HeadArmor const& head, Gender gender) {
    auto& fashion = *fashion_;
    auto checked246 = fashion.wearables.at(slot);
    if (!checked246)
        return std::unexpected(std::move(checked246.error()));
    Wearable& current = checked246->get();
    if (std::holds_alternative<WornHead>(current))
        fashion.helmetMasksChanged |=
            std::get<WornHead>(current).maskDirectives != head.mask_directives();
    else {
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
                               wornHead.directives.string());
    {
        auto checked247 = head.instance_value("humanoidAnimationTags", JsonObject());
        if (!checked247)
            return std::unexpected(std::move(checked247.error()));
        auto checked248 = std::move(*checked247).iterate_object();
        if (!checked248)
            return std::unexpected(std::move(checked248.error()));
        for (auto const& tag : std::move(*checked248)) {
            auto checked249 = tag.first.replace("<slot>", Star::to_string(slot + 1));
            if (!checked249)
                return std::unexpected(std::move(checked249.error()));
            auto checked250 = networkedAnimator_->apply_part_tags(headArmorOffsetPoint_.first,
                                                                  std::move(*checked249));
            if (!checked250)
                return std::unexpected(std::move(checked250.error()));
            auto checked251 = tag.second.to_string();
            if (!checked251)
                return std::unexpected(std::move(checked251.error()));
            auto checked252 = networkedAnimator_->apply_part_tags(headArmorOffsetPoint_.first,
                                                                  std::move(*checked251));
            if (!checked252)
                return std::unexpected(std::move(checked252.error()));
            wornHead.animationTags.set(std::move(*checked250), std::move(*checked252));
        }
    }
    return {};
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
                                wornChest.directives.string());
    {
        auto checked254 = chest.instance_value("humanoidAnimationTags", JsonObject());
        if (!checked254)
            return std::unexpected(std::move(checked254.error()));
        auto checked255 = std::move(*checked254).iterate_object();
        if (!checked255)
            return std::unexpected(std::move(checked255.error()));
        for (auto const& tag : std::move(*checked255)) {
            auto checked256 = tag.first.replace("<slot>", Star::to_string(slot + 1));
            if (!checked256)
                return std::unexpected(std::move(checked256.error()));
            auto checked257 = networkedAnimator_->apply_part_tags(chestArmorOffsetPoint_.first,
                                                                  std::move(*checked256));
            if (!checked257)
                return std::unexpected(std::move(checked257.error()));
            auto checked258 = tag.second.to_string();
            if (!checked258)
                return std::unexpected(std::move(checked258.error()));
            auto checked259 = networkedAnimator_->apply_part_tags(chestArmorOffsetPoint_.first,
                                                                  std::move(*checked258));
            if (!checked259)
                return std::unexpected(std::move(checked259.error()));
            wornChest.animationTags.set(std::move(*checked257), std::move(*checked259));
        }
    }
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

    auto& wornLegs = current.emplace<WornLegs>();
    wornLegs.directives = legs.directives(facingDirection_ == Direction::Left);
    wornLegs.fullbright = legs.fullbright();
    wornLegs.frameset = legs.frameset(gender);
    wornLegs.animationTags.clear();
    wornLegs.animationTags.set(Star::format("legsCosmetic{}Frameset", slot + 1), wornLegs.frameset);
    wornLegs.animationTags.set(Star::format("legsCosmetic{}Directives", slot + 1),
                               wornLegs.directives.string());
    {
        auto checked261 = legs.instance_value("humanoidAnimationTags", JsonObject());
        if (!checked261)
            return std::unexpected(std::move(checked261.error()));
        auto checked262 = std::move(*checked261).iterate_object();
        if (!checked262)
            return std::unexpected(std::move(checked262.error()));
        for (auto const& tag : std::move(*checked262)) {
            auto checked263 = tag.first.replace("<slot>", Star::to_string(slot + 1));
            if (!checked263)
                return std::unexpected(std::move(checked263.error()));
            auto checked264 = networkedAnimator_->apply_part_tags(legsArmorOffsetPoint_.first,
                                                                  std::move(*checked263));
            if (!checked264)
                return std::unexpected(std::move(checked264.error()));
            auto checked265 = tag.second.to_string();
            if (!checked265)
                return std::unexpected(std::move(checked265.error()));
            auto checked266 = networkedAnimator_->apply_part_tags(legsArmorOffsetPoint_.first,
                                                                  std::move(*checked265));
            if (!checked266)
                return std::unexpected(std::move(checked266.error()));
            wornLegs.animationTags.set(std::move(*checked264), std::move(*checked266));
        }
    }
    return {};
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

    auto& wornBack = current.emplace<WornBack>();
    wornBack.directives = back.directives(facingDirection_ == Direction::Left);
    wornBack.fullbright = back.fullbright();
    wornBack.frameset = back.frameset(gender);
    auto checked268 = back.instance_value("rotateWithHead", false);
    if (!checked268)
        return std::unexpected(std::move(checked268.error()));
    auto checked269 = std::move(*checked268).opt_bool();
    if (!checked269)
        return std::unexpected(std::move(checked269.error()));
    wornBack.rotateWithHead = std::move(*checked269).value_or(false);
    wornBack.animationTags.clear();
    wornBack.animationTags.set(Star::format("backCosmetic{}Frameset", slot + 1), wornBack.frameset);
    wornBack.animationTags.set(Star::format("backCosmetic{}Directives", slot + 1),
                               wornBack.directives.string());
    {
        auto checked270 = back.instance_value("humanoidAnimationTags", JsonObject());
        if (!checked270)
            return std::unexpected(std::move(checked270.error()));
        auto checked271 = std::move(*checked270).iterate_object();
        if (!checked271)
            return std::unexpected(std::move(checked271.error()));
        for (auto const& tag : std::move(*checked271)) {
            auto checked272 = tag.first.replace("<slot>", Star::to_string(slot + 1));
            if (!checked272)
                return std::unexpected(std::move(checked272.error()));
            auto checked273 = networkedAnimator_->apply_part_tags(backArmorOffsetPoint_.first,
                                                                  std::move(*checked272));
            if (!checked273)
                return std::unexpected(std::move(checked273.error()));
            auto checked274 = tag.second.to_string();
            if (!checked274)
                return std::unexpected(std::move(checked274.error()));
            auto checked275 = networkedAnimator_->apply_part_tags(backArmorOffsetPoint_.first,
                                                                  std::move(*checked274));
            if (!checked275)
                return std::unexpected(std::move(checked275.error()));
            wornBack.animationTags.set(std::move(*checked273), std::move(*checked275));
        }
    }
    return {};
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

    auto setTags = [&](HashMap<String, String> const& tags) {
        if (useAnimation_)
            for (auto const& [name, value] : tags)
                animator.set_local_tag(name, value);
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
                setTags(head.animationTags);
            }
        } else if (std::holds_alternative<WornChest>(wearable) ||
                   std::holds_alternative<WornLegs>(wearable)) {
            if (wornChestsLegsChanged) {
                fashion.wornChestsLegs[chestsLegsIndex++] = i + 1;
                if (std::holds_alternative<WornChest>(wearable))
                    setTags(std::get<WornChest>(wearable).animationTags);
                else
                    setTags(std::get<WornLegs>(wearable).animationTags);
            }

        } else if (std::holds_alternative<WornBack>(wearable)) {
            if (wornBacksChanged) {
                fashion.wornBacks[backsIndex++] = i + 1;
                setTags(std::get<WornBack>(wearable).animationTags);
            }
        }
    }
    if (wornChestsLegsChanged) {
        std::sort(fashion.wornChestsLegs.begin(), fashion.wornChestsLegs.end(),
                  [](std::uint8_t a, std::uint8_t b) {
                      return CHEST_LEGS_SORT_ORDER[a] < CHEST_LEGS_SORT_ORDER[b];
                  });
    }

    if (useAnimation_)
        animator.set_local_tag("helmetMaskDirectives",
                               fashion.helmetMaskDirectivesGroup.to_string());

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
                                   bool twoHanded, bool recoil, bool outsideOfHand) {
    auto& handInfo = const_cast<HandDrawingInfo&>(get_hand_(hand));
    handInfo.holdingItem = holdingItem;
    handInfo.angle = angle;
    handInfo.itemAngle = itemAngle;
    handInfo.recoil = recoil;
    handInfo.outsideOfHand = outsideOfHand;
    if (hand == ToolHand::Primary)
        twoHanded_ = twoHanded;
}

void Humanoid::set_hand_frame_overrides(ToolHand hand, StringView back, StringView front) {
    auto& handInfo = const_cast<HandDrawingInfo&>(get_hand_(hand));
    // some users stick directives in these?? better make sure they don't break with custom clothing
    std::size_t backEnd = back.utf8().find('?');
    std::size_t frontEnd = front.utf8().find('?');
    Directives backDirectives =
        backEnd == npos ? Directives() : Directives(back.utf8().substr(backEnd));
    Directives frontDirectives =
        frontEnd == npos ? Directives() : Directives(front.utf8().substr(frontEnd));
    if (backEnd != npos)
        back = back.utf8().substr(0, backEnd);
    if (frontEnd != npos)
        front = front.utf8().substr(0, frontEnd);
    handInfo.backFrame = !back.empty() ? std::move(back) : "rotation";
    handInfo.frontFrame = !front.empty() ? std::move(front) : "rotation";
    handInfo.backDirectives = !backDirectives.empty() ? std::move(backDirectives) : Directives();
    handInfo.frontDirectives = !frontDirectives.empty() ? std::move(frontDirectives) : Directives();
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
    currentPose_ = PresentationPose{headRotation_,
                                    rotation_,
                                    scale_,
                                    primaryHand_.angle,
                                    primaryHand_.itemAngle,
                                    altHand_.angle,
                                    altHand_.itemAngle,
                                    primaryHand_.holdingItem,
                                    altHand_.holdingItem,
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
        auto center = json_to_vec2f(*point);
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
        auto center = json_to_vec2f(*property);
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
    bool frontPrimary = facingDirection_ == Direction::Left || twoHanded_;
    bool backPrimary = facingDirection_ == Direction::Right || twoHanded_;
    auto const& front = frontPrimary ? primaryHand_ : altHand_;
    auto const& back = backPrimary ? primaryHand_ : altHand_;
    auto angle = [&](HandDrawingInfo const& hand, bool primary) {
        if (!presentationHistory_ || previousPose_.facing != facingDirection_ ||
            previousPose_.twoHanded != twoHanded_ ||
            hand.holdingItem != (primary ? previousPose_.primaryHolding : previousPose_.altHolding))
            return hand.angle;
        return angle_lerp(interpolation,
                          primary ? previousPose_.primaryAngle : previousPose_.altAngle,
                          hand.angle);
    };
    float head = presentationHistory_
                     ? angle_lerp(interpolation, previousPose_.headRotation, headRotation_)
                     : headRotation_;
    return apply_animator_pose_(animator, front, back, angle(front, frontPrimary),
                                angle(back, backPrimary), head, *danceStep, withItems);
}

namespace {
// Keep the database alive for this draw only. Item-only and empty draws never acquire it.
struct HumanoidImageLayers {
    Root& root;
    float pixelSize;
    std::shared_ptr<ImageMetadataDatabase const> metadata = {};

    std::expected<Drawable, StarException>
    make(std::string_view image, Vec2F const& position,
         std::initializer_list<std::reference_wrapper<Directives const>> directives = {},
         std::optional<std::reference_wrapper<DirectivesGroup const>> mask = {}) {
        if (!metadata) {
            auto acquired = root.image_metadata_database();
            if (!acquired)
                return std::unexpected(std::move(acquired.error()));
            metadata = std::move(*acquired);
        }
        auto layer = Drawable::make_image(*metadata, AssetPath(image), pixelSize, true, position);
        if (!layer)
            return layer;
        auto& part = layer->image_part();
        for (auto entry : directives) {
            auto applied = part.add_directives(*metadata, entry.get(), true);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
        if (mask) {
            auto applied = part.add_directives_group(*metadata, mask->get(), true);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
        return layer;
    }
};
}  // namespace

std::expected<List<Drawable>, StarException>
Humanoid::render(bool withItems, bool withRotationAndScale, float interpolation) {
    auto sample = networkedAnimator_->sample(interpolation);
    return render(sample, withItems, withRotationAndScale);
}

std::expected<List<Drawable>, StarException>
Humanoid::render(NetworkedAnimator::Sample& sample, bool withItems, bool withRotationAndScale) {
    float interpolation = sample.interpolation();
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

    bool frontPrimary = facingDirection_ == Direction::Left || twoHanded_;
    bool backPrimary = facingDirection_ == Direction::Right || twoHanded_;
    auto const& frontHand = frontPrimary ? primaryHand_ : altHand_;
    auto const& backHand = backPrimary ? primaryHand_ : altHand_;
    auto sampleAngle = [&](HandDrawingInfo const& hand, bool primary, bool item) {
        float angle = item ? hand.itemAngle : hand.angle;
        if (!presentationHistory_ || previousPose_.facing != facingDirection_ ||
            previousPose_.twoHanded != twoHanded_ ||
            hand.holdingItem != (primary ? previousPose_.primaryHolding : previousPose_.altHolding))
            return angle;
        float previous =
            item ? (primary ? previousPose_.primaryItemAngle : previousPose_.altItemAngle)
                 : (primary ? previousPose_.primaryAngle : previousPose_.altAngle);
        return angle_lerp(interpolation, previous, angle);
    };
    float frontAngle = sampleAngle(frontHand, frontPrimary, false);
    float backAngle = sampleAngle(backHand, backPrimary, false);
    auto appendPrefix = [&](List<Drawable>& output) {
        if (withItems) {
            output.append_range(altHand_.nonRotatedDrawables);
            output.append_range(primaryHand_.nonRotatedDrawables);
        }
    };

    if (useAnimation_) {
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

    float timer = lerp(interpolation, previousAnimationTimer_, animationTimer_);
    int baseFrame = config_.timing.state_seq(timer, state_);
    auto armFrame = arm_frame_for_(baseFrame);
    if (!armFrame)
        return std::unexpected(std::move(armFrame.error()));
    int bodyFrame = body_frame_for_(baseFrame);
    auto bob = bob_for_body_frame_(bodyFrame);
    if (!bob)
        return std::unexpected(std::move(bob.error()));
    auto group = frame_base_(state_);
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
    HumanoidImageLayers images{root_, 1.f / TILE_PIXELS};
    List<Drawable> drawables;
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
            auto added = addLayer(images.make(image, {}, {back.directives}), back.fullbright,
                                  back.rotateWithHead);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }

    auto drawArmAndSleeves = [&](bool front, bool holding) -> std::expected<void, StarException> {
        auto const& hand = front ? frontHand : backHand;
        auto armLayer = [&](String const& frameset, Directives const& directives,
                            bool fullbright) -> std::expected<void, StarException> {
            auto prefix = directives.prefix();
            if (holding) {
                auto const& offset = front ? frontOffset : backOffset;
                auto const& frame = front ? hand.frontFrame : hand.backFrame;
                auto layer =
                    images.make(Star::format("{}:{}{}", frameset, frame, prefix), offset,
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
                auto layer = images.make(image, position, {directives});
                if (!layer)
                    return std::unexpected(std::move(layer.error()));
                if (danceStep)
                    layer->rotate(front ? danceStep->get().frontArmRotation
                                        : danceStep->get().backArmRotation);
                addDrawable(std::move(*layer), fullbright);
            }
            return {};
        };
        auto const& arm = front ? frontArmFrameset_ : backArmFrameset_;
        if (!config_.bodyHidden && (holding || !arm.empty())) {
            if (auto placed = armLayer(arm, get_body_directives_(), config_.bodyFullbright);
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
                if (auto placed = armLayer(sleeve, chest.directives, chest.fullbright); !placed)
                    return placed;
            }
        }
        return {};
    };
    bool backHolding = backHand.holdingItem && !danceStep && withItems;
    auto drawBackItem = [&] {
        auto angle = sampleAngle(backHand, backPrimary, true);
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

    if (!headFrameset_.empty() && !config_.bodyHidden) {
        auto placed = addLayer(images.make(Star::format("{}:normal", headFrameset_), headPosition,
                                           {get_body_directives_()}),
                               config_.bodyFullbright, true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    if (!emoteFrameset_.empty() && !config_.bodyHidden) {
        auto const& directives = get_emote_directives_();
        auto frame = EMOTE_DESCRIPTIONS[static_cast<std::size_t>(emoteState_)].frame;
        int sequence =
            config_.timing.emote_state_seq(lerp(interpolation, previousEmoteAnimationTimer_,
                                                emoteAnimationTimer_),
                                           emoteState_);
        auto image =
            Star::format("{}:{}.{}{}", emoteFrameset_, frame, sequence, directives.prefix());
        auto placed =
            addLayer(images.make(image, headPosition, {directives}), config_.bodyFullbright, true);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
    }
    auto maskedFace = [&](String const& frameset, Directives const& directives,
                          bool fullbright) -> std::expected<void, StarException> {
        if (config_.bodyHidden || frameset.empty())
            return {};
        return addLayer(images.make(Star::format("{}:normal", frameset), headPosition, {directives},
                                    fashion.helmetMaskDirectivesGroup),
                        fullbright, true);
    };
    if (auto placed = maskedFace(hairFrameset_, get_hair_directives_(), config_.bodyFullbright);
        !placed)
        return std::unexpected(std::move(placed.error()));

    if (!bodyFrameset_.empty() && !config_.bodyHidden) {
        auto const& directives = get_body_directives_();
        auto image = bodyImage(bodyFrameset_, directives);
        auto body = images.make(image, {}, {directives});
        if (!body)
            return std::unexpected(std::move(body.error()));
        if (config_.useBodyMask && !bodyMaskFrameset_.empty()) {
            Directives mask{
                String("?addmask=" + bodyImage(bodyMaskFrameset_, directives) + ";0;0")};
            auto applied = body->image_part().add_directives(*images.metadata, mask, true);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
        addDrawable(std::move(*body), config_.bodyFullbright);
        if (config_.useBodyHeadMask && !bodyHeadMaskFrameset_.empty()) {
            Directives mask{
                String("?addmask=" + bodyImage(bodyHeadMaskFrameset_, directives) + ";0;0")};
            auto placed =
                addLayer(images.make(image, {}, {directives, mask}), config_.bodyFullbright, true);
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
                auto placed = addLayer(images.make(bodyImage(legs.frameset, legs.directives), {},
                                                   {legs.directives}),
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
            auto placed = addLayer(images.make(image, Vec2F(0, state_ == Duck ? 0.f : *bob),
                                               {chest.directives}),
                                   chest.fullbright);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    if (auto placed =
            maskedFace(facialHairFrameset_, get_facial_hair_directives_(), config_.bodyFullbright);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto placed = maskedFace(facialMaskFrameset_, get_facial_mask_directives_(), false);
        !placed)
        return std::unexpected(std::move(placed.error()));
    for (std::uint8_t i : fashion.wornHeads) {
        if (i == 0)
            break;
        auto const& head = std::get<WornHead>(fashion.wearables[std::size_t(i) - 1]);
        if (!head.frameset.empty()) {
            auto image = Star::format("{}:normal{}", head.frameset, head.directives.prefix());
            auto placed = addLayer(images.make(image, headPosition, {head.directives}),
                                   head.fullbright, true);
            if (!placed)
                return std::unexpected(std::move(placed.error()));
        }
    }

    bool frontHolding = frontHand.holdingItem && !danceStep && withItems;
    auto drawFrontItem = [&] {
        auto angle = sampleAngle(frontHand, frontPrimary, true);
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
    if (drawVaporTrail_) {
        auto sequence = config_.timing.generic_seq(timer, config_.vaporTrailCycle,
                                                   config_.vaporTrailFrames, true);
        auto placed =
            addLayer(images.make(Star::format("{}:{}", vaporTrailFrameset_, sequence), {}), false);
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
        auto database = root_.species_database();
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
        auto cloned = NetworkedAnimator::create(*networkedAnimator_);
        if (!cloned)
            return std::unexpected(std::move(cloned.error()));
        auto& animator = **cloned;
        animator.set_flipped(false);
        animator.set_part_drawables(frontItemPart_, {});
        animator.set_part_drawables(backItemPart_, {});
        if (auto reset = animator.reset_local_transformation_group("headRotation"); !reset)
            return std::unexpected(std::move(reset.error()));
        for (std::uint8_t i : fashion.wornBacks) {
            if (i == 0)
                break;
            auto reset = animator.reset_local_transformation_group("backCosmetic" +
                                                                   Star::to_string(i) + "Rotation");
            if (!reset)
                return std::unexpected(std::move(reset.error()));
        }
        if (auto reset = animator.reset_local_transformation_group("frontArmRotation"); !reset)
            return std::unexpected(std::move(reset.error()));
        if (auto reset = animator.reset_local_transformation_group("backArmRotation"); !reset)
            return std::unexpected(std::move(reset.error()));
        if (auto set = animator.set_local_state("frontArm", "idle"); !set)
            return std::unexpected(std::move(set.error()));
        if (auto set = animator.set_local_state("backArm", "idle"); !set)
            return std::unexpected(std::move(set.error()));
        if (auto states = portraitAnimationStates_.find_ref(mode)) {
            for (auto const& [name, args] : states->get()) {
                auto set = animator.set_local_state(name, args.state, args.startNew, args.reverse);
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
                return animator.translate_local_transformation_group(group, offset / TILE_PIXELS);
            };
            if (auto reset = resetOffset("personalityHeadOffset", personality.headOffset); !reset)
                return std::unexpected(std::move(reset.error()));
            if (auto reset = resetOffset("personalityArmOffset", personality.armOffset); !reset)
                return std::unexpected(std::move(reset.error()));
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
        if (auto updated = animator.update(0, {}); !updated)
            return std::unexpected(std::move(updated.error()));
        auto layers = animator.drawables();
        if (layers)
            Drawable::scale_all(*layers, TILE_PIXELS);
        return layers;
    }

    HumanoidImageLayers images{root_, 1.f};
    List<Drawable> drawables;
    std::optional<Directives> clip;
    if (!neutral && mode != PortraitMode::Full && mode != PortraitMode::FullNude)
        clip.emplace("addmask=/humanoid/portraitMask.png;0;0");
    auto addLayer = [&](String const& frameset, StringView frame, Vec2F const& position,
                        Directives const& directives,
                        bool helmetMask = false) -> std::expected<void, StarException> {
        if (frameset.empty())
            return {};
        auto image = Star::format("{}:{}{}", frameset, frame, directives.prefix());
        auto layer =
            images.make(image, position, {directives},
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
            auto placed = addLayer(front ? chest.frontSleeveFrameset : chest.backSleeveFrameset,
                                   personality.armIdle, personality.armOffset, chest.directives);
            if (!placed)
                return placed;
        }
        return {};
    };
    if (mode != PortraitMode::Head) {
        if (auto placed = addLayer(backArmFrameset_, personality.armIdle, personality.armOffset,
                                   get_body_directives_());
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
                    if (auto placed =
                            addLayer(back.frameset, personality.idle, {}, back.directives);
                        !placed)
                        return std::unexpected(std::move(placed.error()));
                }
            }
        }
    }
    if (auto placed =
            addLayer(headFrameset_, "normal", personality.headOffset, get_body_directives_());
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (!emoteFrameset_.empty()) {
        auto frame = EMOTE_DESCRIPTIONS[static_cast<std::size_t>(emoteState_)].frame;
        auto sequence = config_.timing.emote_state_seq(emoteAnimationTimer_, emoteState_);
        auto name = Star::format("{}.{}", frame, sequence);
        if (auto placed =
                addLayer(emoteFrameset_, name, personality.headOffset, get_emote_directives_());
            !placed)
            return std::unexpected(std::move(placed.error()));
    }
    if (auto placed =
            addLayer(hairFrameset_, "normal", personality.headOffset, get_hair_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto placed = addLayer(bodyFrameset_, personality.idle, {}, get_body_directives_());
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (mode != PortraitMode::Head && dressed) {
        for (std::uint8_t i : fashion.wornChestsLegs) {
            if (i == 0)
                break;
            auto const& wearable = fashion.wearables[std::size_t(i) - 1];
            if (std::holds_alternative<WornLegs>(wearable)) {
                auto const& legs = std::get<WornLegs>(wearable);
                if (auto placed = addLayer(legs.frameset, personality.idle, {}, legs.directives);
                    !placed)
                    return std::unexpected(std::move(placed.error()));
            } else if (std::holds_alternative<WornChest>(wearable)) {
                auto const& chest = std::get<WornChest>(wearable);
                if (auto placed = addLayer(chest.frameset, personality.idle, {}, chest.directives);
                    !placed)
                    return std::unexpected(std::move(placed.error()));
            }
        }
    }
    if (auto placed = addLayer(facialHairFrameset_, "normal", personality.headOffset,
                               get_facial_hair_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (auto placed = addLayer(facialMaskFrameset_, "normal", personality.headOffset,
                               get_facial_mask_directives_(), true);
        !placed)
        return std::unexpected(std::move(placed.error()));
    if (dressed) {
        for (std::uint8_t i : fashion.wornHeads) {
            if (i == 0)
                break;
            auto const& head = std::get<WornHead>(fashion.wearables[std::size_t(i) - 1]);
            if (auto placed =
                    addLayer(head.frameset, "normal", personality.headOffset, head.directives);
                !placed)
                return std::unexpected(std::move(placed.error()));
        }
    }
    if (mode != PortraitMode::Head) {
        if (auto placed = addLayer(frontArmFrameset_, personality.armIdle, personality.armOffset,
                                   get_body_directives_());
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
    auto checked541 = root_.image_metadata_database();
    if (!checked541)
        return std::unexpected(std::move(checked541.error()));
    auto checked542 = root_.species_database();
    if (!checked542)
        return std::unexpected(std::move(checked542.error()));
    auto checked543 = std::move(*checked542)->species(identity_.species);
    if (!checked543)
        return std::unexpected(std::move(checked543.error()));
    auto checked544 = Drawable::make_image(*std::move(*checked541), std::move(*checked543)->skull(),
                                           1.0f, true, Vec2F());
    if (!checked544)
        return std::unexpected(std::move(checked544.error()));
    return List<Drawable>{std::move(*checked544)};
}

std::expected<std::shared_ptr<Humanoid>, StarException> Humanoid::make_dummy(Root& root, Gender) {
    auto checked545 = root.assets();
    if (!checked545)
        return std::unexpected(std::move(checked545.error()));
    auto assets = std::move(*checked545);
    auto checked562 = assets->json("/humanoid.config");
    if (!checked562)
        return std::unexpected(std::move(checked562.error()));
    auto checked546 = Humanoid::create(root, std::move(*checked562));
    if (!checked546)
        return std::unexpected(std::move(checked546.error()));
    std::shared_ptr<Humanoid> humanoid = std::move(*checked546);

    auto checked563 = assets->json("/humanoid/any/dummy.config:head");
    if (!checked563)
        return std::unexpected(std::move(checked563.error()));
    auto checked547 = std::move(*checked563).to_string();
    if (!checked547)
        return std::unexpected(std::move(checked547.error()));
    humanoid->headFrameset_ = std::move(*checked547);
    auto checked564 = assets->json("/humanoid/any/dummy.config:body");
    if (!checked564)
        return std::unexpected(std::move(checked564.error()));
    auto checked548 = std::move(*checked564).to_string();
    if (!checked548)
        return std::unexpected(std::move(checked548.error()));
    humanoid->bodyFrameset_ = std::move(*checked548);
    auto checked565 = assets->json("/humanoid/any/dummy.config:frontArm");
    if (!checked565)
        return std::unexpected(std::move(checked565.error()));
    auto checked549 = std::move(*checked565).to_string();
    if (!checked549)
        return std::unexpected(std::move(checked549.error()));
    humanoid->frontArmFrameset_ = std::move(*checked549);
    auto checked566 = assets->json("/humanoid/any/dummy.config:backArm");
    if (!checked566)
        return std::unexpected(std::move(checked566.error()));
    auto checked550 = std::move(*checked566).to_string();
    if (!checked550)
        return std::unexpected(std::move(checked550.error()));
    humanoid->backArmFrameset_ = std::move(*checked550);
    auto checked567 = assets->json("/humanoid/any/dummy.config:direction");
    if (!checked567)
        return std::unexpected(std::move(checked567.error()));
    auto checked551 = std::move(*checked567).to_string();
    if (!checked551)
        return std::unexpected(std::move(checked551.error()));
    auto checked552 = enum_value<DIRECTION_NAMES>(*checked551);
    if (!checked552)
        return std::unexpected(std::move(checked552.error()));
    humanoid->set_facing_direction(*checked552);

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
        auto center = json_to_vec2f(*centerJson);
        if (!center)
            return std::unexpected(std::move(center.error()));
        auto anchorJson = property("anchorPart");
        if (!anchorJson)
            return std::unexpected(std::move(anchorJson.error()));
        auto anchor = anchorJson->to_string();
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        auto groupsJson = property("transformationGroups");
        if (!groupsJson)
            return std::unexpected(std::move(groupsJson.error()));
        auto groupNames = json_to_string_list(*groupsJson);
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
    auto position = json_to_vec2f(*item);
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto property = networkedAnimator_->part_property(pivot.first, pivot.second);
    if (!property)
        return std::unexpected(std::move(property.error()));
    auto center = json_to_vec2f(*property);
    if (!center)
        return std::unexpected(std::move(center.error()));
    return *position - *center;
}

Humanoid::HandDrawingInfo const& Humanoid::get_hand_(ToolHand hand) const {
    return hand == ToolHand::Primary ? primaryHand_ : altHand_;
}

std::expected<std::string_view, StarException> Humanoid::frame_base_(State state) const {
    switch (state) {
        case State::Idle:
            return "idle";
        case State::Walk:
            return "walk";
        case State::Run:
            return "run";
        case State::Jump:
            return "jump";
        case State::Swim:
            return "swim";
        case State::SwimIdle:
            return "swimIdle";
        case State::Duck:
            return "duck";
        case State::Fall:
            return "fall";
        case State::Sit:
            return "sit";
        case State::Lay:
            return "lay";

        default:
            if (!STATE_NAMES)
                return std::unexpected(STATE_NAMES.error());
            {
                auto name = STATE_NAMES->get_right(state);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                return std::unexpected(
                    StarException(Star::format("No such state '{}'", name->get())));
            }
    }
}

String Humanoid::get_head_from_identity() const {
    return Star::format("/humanoid/{}/{}head.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        genderName_);
}

String Humanoid::get_body_from_identity() const {
    return Star::format("/humanoid/{}/{}body.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        genderName_);
}

String Humanoid::get_body_mask_from_identity() const {
    return Star::format("/humanoid/{}/mask/{}body.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        genderName_);
}

String Humanoid::get_body_head_mask_from_identity() const {
    return Star::format("/humanoid/{}/headmask/{}body.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        genderName_);
}

String Humanoid::get_facial_emotes_from_identity() const {
    return Star::format("/humanoid/{}/emote.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species);
}

String Humanoid::get_hair_from_identity() const {
    if (identity_.hairType.empty())
        return "";
    return Star::format("/humanoid/{}/{}/{}.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        identity_.hairGroup, identity_.hairType);
}

String Humanoid::get_facial_hair_from_identity() const {
    if (identity_.facialHairType.empty())
        return "";
    return Star::format("/humanoid/{}/{}/{}.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        identity_.facialHairGroup, identity_.facialHairType);
}

String Humanoid::get_facial_mask_from_identity() const {
    if (identity_.facialMaskType.empty())
        return "";
    return Star::format("/humanoid/{}/{}/{}.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species,
                        identity_.facialMaskGroup, identity_.facialMaskType);
}

String Humanoid::get_back_arm_from_identity() const {
    return Star::format("/humanoid/{}/backarm.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species);
}

String Humanoid::get_front_arm_from_identity() const {
    return Star::format("/humanoid/{}/frontarm.png",
                        identity_.imagePath ? *identity_.imagePath : identity_.species);
}

String Humanoid::get_vapor_trail_frameset() const {
    return "/humanoid/any/flames.png";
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
    // Sample the generation first: a concurrent reload must never stamp an old definition as current.
    auto generation = root_.dance_database_generation();
    auto database = root_.dance_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto definition = (*database)->get_dance(name);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    return CachedDance{std::move(*definition), generation};
}

std::expected<std::optional<std::reference_wrapper<Dance const>>, StarException>
Humanoid::current_dance_() const {
    if (!dance_)
        return std::nullopt;
    if (cachedDance_.generation != root_.dance_database_generation()) {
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
    if (!STATE_NAMES)
        return std::unexpected(STATE_NAMES.error());
    auto stateName = STATE_NAMES->get_right(state_);
    if (!stateName)
        return std::unexpected(std::move(stateName.error()));
    auto const& dance = (*resolved)->get();
    if (!dance.states.contains(stateName->get()))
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

std::expected<Vec2F, StarException> Humanoid::head_armor_offset() const {
    if (useAnimation_) {
        auto checked643 = networkedAnimator_->part_point(headArmorOffsetPoint_.first,
                                                         headArmorOffsetPoint_.second);
        if (!checked643)
            return std::unexpected(std::move(checked643.error()));
        return std::move(*checked643).value_or(config_.headArmorOffset).rotate(rotation_);
    }

    auto checked644 = bob_y_offset(1.f);
    if (!checked644)
        return std::unexpected(std::move(checked644.error()));
    Vec2F headPosition(0, std::move(*checked644));
    headPosition += base_head_offset_();

    return (config_.headArmorOffset + headPosition).rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::chest_armor_offset() const {
    if (useAnimation_) {
        auto checked645 = networkedAnimator_->part_point(chestArmorOffsetPoint_.first,
                                                         chestArmorOffsetPoint_.second);
        if (!checked645)
            return std::unexpected(std::move(checked645.error()));
        return std::move(*checked645).value_or(config_.chestArmorOffset).rotate(rotation_);
    }

    auto checked646 = bob_y_offset(1.f);
    if (!checked646)
        return std::unexpected(std::move(checked646.error()));
    Vec2F position(0, std::move(*checked646));
    return (config_.chestArmorOffset + position).rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::legs_armor_offset() const {
    if (useAnimation_) {
        auto checked647 = networkedAnimator_->part_point(legsArmorOffsetPoint_.first,
                                                         legsArmorOffsetPoint_.second);
        if (!checked647)
            return std::unexpected(std::move(checked647.error()));
        return std::move(*checked647).value_or(config_.legsArmorOffset).rotate(rotation_);
    }
    return config_.legsArmorOffset.rotate(rotation_);
}

std::expected<Vec2F, StarException> Humanoid::back_armor_offset() const {
    if (useAnimation_) {
        auto checked648 = networkedAnimator_->part_point(backArmorOffsetPoint_.first,
                                                         backArmorOffsetPoint_.second);
        if (!checked648)
            return std::unexpected(std::move(checked648.error()));
        return std::move(*checked648).value_or(config_.backArmorOffset).rotate(rotation_);
    }
    auto checked649 = bob_y_offset(1.f);
    if (!checked649)
        return std::unexpected(std::move(checked649.error()));
    Vec2F position(0, std::move(*checked649));
    return (config_.backArmorOffset + position).rotate(rotation_);
}

String Humanoid::default_death_particles() const {
    return config_.defaultDeathParticles;
}

std::expected<List<Particle>, StarException> Humanoid::particles(String const& name) const {
    auto checked650 = root_.particle_database();
    if (!checked650)
        return std::unexpected(std::move(checked650.error()));
    auto particleDatabase = std::move(*checked650);
    List<Particle> res;
    auto checked651 = config_.particleEmitters.get(name);
    if (!checked651)
        return std::unexpected(std::move(checked651.error()));
    auto checked652 = std::move(*checked651).get("particles", {});
    if (!checked652)
        return std::unexpected(std::move(checked652.error()));
    Json particles = std::move(*checked652);
    {
        auto checked653 = particles.to_array();
        if (!checked653)
            return std::unexpected(std::move(checked653.error()));
        for (auto& particle : std::move(*checked653)) {
            auto checked654 = particle.get("particle", {});
            if (!checked654)
                return std::unexpected(std::move(checked654.error()));
            auto particleSpec = std::move(*checked654);
            auto checked655 = particleDatabase->particle(particleSpec);
            if (!checked655)
                return std::unexpected(std::move(checked655.error()));
            res.push_back(std::move(*checked655));
        }
    }

    return res;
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

    return std::make_pair(*scale, Directives(mergedDirectives));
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
