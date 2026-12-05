import std;
import star.ai_database;
import star.ai_types;
import star.animation;
import star.asset_path;
import star.assets;
import star.color;
import star.format;
import star.json;
import star.lexical_cast;
import star.root;
import star.string;

namespace Star {

AiDatabase::AiDatabase(ConstructionKey, Animation&& staticAnimation, Animation&& scanlineAnimation)
    : animationConfig_(std::move(staticAnimation), std::move(scanlineAnimation)) {}

std::expected<std::shared_ptr<AiDatabase>, StarException> AiDatabase::create(Root& root) {
    auto defaultStatic = Animation::create(root);
    if (!defaultStatic)
        return std::unexpected(std::move(defaultStatic.error()));
    auto defaultScanline = Animation::create(root);
    if (!defaultScanline)
        return std::unexpected(std::move(defaultScanline.error()));
    auto result = std::make_shared<AiDatabase>(ConstructionKey{}, std::move(*defaultStatic),
                                               std::move(*defaultScanline));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/ai/ai.config");
    if (!config)
        return std::unexpected((*assets)->with_asset_context(std::move(config.error()),
                                                             "/ai/ai.config",
                                                             "Loading AI configuration"));
    auto missions = (*assets)->scan_extension("aimission");
    if (!missions)
        return std::unexpected(std::move(missions.error()));
    auto queued = (*assets)->queue_jsons(missions->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& assetFile : missions->get()) {
        auto const& file = assetFile.string();
        auto missionConfig = (*assets)->json(file);
        if (!missionConfig)
            return std::unexpected((*assets)->with_asset_context(std::move(missionConfig.error()),
                                                                 file, "Loading AI mission"));
        if (!*missionConfig)
            continue;
        auto mission = parse_mission_(*missionConfig);
        if (!mission)
            return std::unexpected((*assets)->with_asset_context(std::move(mission.error()), file,
                                                                 "Loading AI mission"));
        result->missions_.insert_or_assign(mission->missionName, std::move(*mission));
    }
    auto configured = [&]() -> std::expected<void, StarException> {
        auto species = config->get("species").and_then(
            [](Json const& value) { return value.iterate_object(); });
        if (!species)
            return std::unexpected(std::move(species.error()));
        for (auto const& pair : *species) {
            auto parameters = parse_species_parameters_(pair.second);
            if (!parameters)
                return std::unexpected(std::move(parameters.error()));
            result->speciesParameters_.try_emplace(pair.first, std::move(*parameters));
        }
        auto statuses = config->get("shipStatus").and_then([](Json const& value) {
            return value.iterate_object();
        });
        if (!statuses)
            return std::unexpected(std::move(statuses.error()));
        for (auto const& pair : *statuses) {
            auto level = lexical_cast<unsigned>(pair.first);
            if (!level)
                return std::unexpected(std::move(level.error()));
            auto speech = parse_speech_(pair.second);
            if (!speech)
                return std::unexpected(std::move(speech.error()));
            result->shipStatus_.insert_or_assign(*level, std::move(*speech));
        }
        auto noMissionsConfig = config->get("noMissionsSpeech");
        if (!noMissionsConfig)
            return std::unexpected(std::move(noMissionsConfig.error()));
        auto noMissions = parse_speech_(*noMissionsConfig);
        if (!noMissions)
            return std::unexpected(std::move(noMissions.error()));
        result->noMissionsSpeech_ = std::move(*noMissions);
        auto noCrewConfig = config->get("noCrewSpeech");
        if (!noCrewConfig)
            return std::unexpected(std::move(noCrewConfig.error()));
        auto noCrew = parse_speech_(*noCrewConfig);
        if (!noCrew)
            return std::unexpected(std::move(noCrew.error()));
        result->noCrewSpeech_ = std::move(*noCrew);
        auto charactersPerSecond = config->get_float("charactersPerSecond");
        if (!charactersPerSecond)
            return std::unexpected(std::move(charactersPerSecond.error()));
        result->animationConfig_.charactersPerSecond = *charactersPerSecond;
        auto defaultAnimation = config->get_string("defaultAnimation");
        if (!defaultAnimation)
            return std::unexpected(std::move(defaultAnimation.error()));
        result->animationConfig_.defaultAnimation = std::move(*defaultAnimation);
        auto staticAnimation = Animation::create(root, "/ai/ai.config:staticAnimation");
        if (!staticAnimation)
            return std::unexpected(std::move(staticAnimation.error()));
        result->animationConfig_.staticAnimation = std::move(*staticAnimation);
        auto staticOpacity = config->get_float("staticOpacity");
        if (!staticOpacity)
            return std::unexpected(std::move(staticOpacity.error()));
        result->animationConfig_.staticOpacity = *staticOpacity;
        auto scanlineAnimation = Animation::create(root, "/ai/ai.config:scanlineAnimation");
        if (!scanlineAnimation)
            return std::unexpected(std::move(scanlineAnimation.error()));
        result->animationConfig_.scanlineAnimation = std::move(*scanlineAnimation);
        auto scanlineOpacity = config->get_float("scanlineOpacity");
        if (!scanlineOpacity)
            return std::unexpected(std::move(scanlineOpacity.error()));
        result->animationConfig_.scanlineOpacity = *scanlineOpacity;
        auto animations = config->get("aiAnimations").and_then([](Json const& value) {
            return value.iterate_object();
        });
        if (!animations)
            return std::unexpected(std::move(animations.error()));
        for (auto const& pair : *animations) {
            // Preserve the old default construction's RNG draw before replacement.
            auto initial = Animation::create(root);
            if (!initial)
                return std::unexpected(std::move(initial.error()));
            auto animation = Animation::create(root, pair.second, "/ai/");
            if (!animation)
                return std::unexpected(std::move(animation.error()));
            result->animationConfig_.aiAnimations.try_emplace(pair.first, std::move(*animation));
        }
        return {};
    }();
    if (!configured)
        return std::unexpected((*assets)->with_asset_context(std::move(configured.error()),
                                                             "/ai/ai.config",
                                                             "Loading AI configuration"));
    return result;
}

std::expected<std::reference_wrapper<AiMission const>, StarException>
AiDatabase::mission(String const& missionName) const {
    return missions_.get(missionName);
}

AiSpeciesMissionText const& AiDatabase::mission_text(AiMission const& mission,
                                                     String const& species) const {
    if (auto text = mission.speciesText.find_ref(species))
        return text->get();
    if (auto text = mission.speciesText.find_ref("default"))
        return text->get();
    static AiSpeciesMissionText const empty{};
    return empty;
}

std::expected<AiSpeech, StarException> AiDatabase::ship_status(unsigned shipLevel) const {
    // Find the first open speech set at this ship level or below.
    auto next = shipStatus_.upper_bound(shipLevel);
    if (next != shipStatus_.begin())
        return std::prev(next)->second;

    return AiSpeech{};
}

AiSpeech AiDatabase::no_crew_speech() const {
    return noCrewSpeech_;
}

AiSpeech AiDatabase::no_missions_speech() const {
    return noMissionsSpeech_;
}

std::expected<String, StarException> AiDatabase::portrait_image(String const& species,
                                                                String const& frame) const {
    auto parameters = speciesParameters_.get(species);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return Star::format("/ai/{}:{}", parameters->get().portraitFrames, frame);
}

std::expected<Animation, StarException> AiDatabase::animation(String const& species,
                                                              String const& animationName) const {
    auto configured = animationConfig_.aiAnimations.get(animationName);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    auto animation = configured->get();
    auto parameters = speciesParameters_.get(species);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    animation.set_tag("image", parameters->get().aiFrames);
    return animation;
}

std::expected<Animation, StarException> AiDatabase::static_animation(String const& species) const {
    auto animation = animationConfig_.staticAnimation;
    auto parameters = speciesParameters_.get(species);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    animation.set_tag("image", parameters->get().staticFrames);
    animation.set_color(Color::rgba_f(1.0f, 1.0f, 1.0f, animationConfig_.staticOpacity));
    return animation;
}

Animation AiDatabase::scanline_animation() const {
    auto animation = animationConfig_.scanlineAnimation;
    animation.set_color(Color::rgba_f(1.0f, 1.0f, 1.0f, animationConfig_.scanlineOpacity));
    return animation;
}

float AiDatabase::characters_per_second() const {
    return animationConfig_.charactersPerSecond;
}

String AiDatabase::default_animation() const {
    return animationConfig_.defaultAnimation;
}

std::expected<AiSpeech, StarException> AiDatabase::parse_speech_(Json const& v) {
    auto animation = v.get_string("animation");
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    auto text = v.get_string("text");
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto speed = v.get_float("speedModifier", 1.0f);
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    return AiSpeech{std::move(*animation), std::move(*text), *speed};
}

std::expected<AiDatabase::AiSpeciesParameters, StarException>
AiDatabase::parse_species_parameters_(Json const& v) {
    auto aiFrames = v.get_string("aiFrames");
    if (!aiFrames)
        return std::unexpected(std::move(aiFrames.error()));
    auto portraitFrames = v.get_string("portraitFrames");
    if (!portraitFrames)
        return std::unexpected(std::move(portraitFrames.error()));
    auto staticFrames = v.get_string("staticFrames");
    if (!staticFrames)
        return std::unexpected(std::move(staticFrames.error()));
    return AiSpeciesParameters{std::move(*aiFrames), std::move(*portraitFrames),
                               std::move(*staticFrames)};
}

std::expected<AiSpeciesMissionText, StarException>
AiDatabase::parse_species_mission_text_(Json const& vm) {
    auto button = vm.get_string("buttonText");
    if (!button)
        return std::unexpected(std::move(button.error()));
    auto repeat = vm.get_string("repeatButtonText");
    if (!repeat)
        return std::unexpected(std::move(repeat.error()));
    auto speechConfig = vm.get("selectSpeech", {});
    if (!speechConfig)
        return std::unexpected(std::move(speechConfig.error()));
    auto speech = parse_speech_(*speechConfig);
    if (!speech)
        return std::unexpected(std::move(speech.error()));
    return AiSpeciesMissionText{std::move(*button), std::move(*repeat), std::move(*speech)};
}

std::expected<AiMission, StarException> AiDatabase::parse_mission_(Json const& vm) {
    auto name = vm.get_string("missionName");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto world = vm.get_string("missionWorld");
    if (!world)
        return std::unexpected(std::move(world.error()));
    auto warpAnimation = vm.opt_string("warpAnimation");
    if (!warpAnimation)
        return std::unexpected(std::move(warpAnimation.error()));
    auto warpDeploy = vm.opt_bool("warpDeploy");
    if (!warpDeploy)
        return std::unexpected(std::move(warpDeploy.error()));
    auto icon = vm.get_string("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    AiMission mission;
    mission.missionName = std::move(*name);
    mission.missionUniqueWorld = std::move(*world);
    mission.warpAnimation = std::move(*warpAnimation);
    mission.warpDeploy = *warpDeploy;
    mission.icon = AssetPath::relative_to("/ai/", *icon);
    auto texts =
        vm.get("speciesText").and_then([](Json const& value) { return value.iterate_object(); });
    if (!texts)
        return std::unexpected(std::move(texts.error()));
    for (auto const& pair : *texts) {
        auto text = parse_species_mission_text_(pair.second);
        if (!text)
            return std::unexpected(std::move(text.error()));
        mission.speciesText.try_emplace(pair.first, std::move(*text));
    }
    return mission;
}

}  // namespace Star
