import std;
import star.resource_graph;
import star.format;
import star.json;
import star.json_schema;
import star.json_extra;
import star.list;
import star.map;
import star.math_common;
import star.random;
import star.string;
import star.vector;

import star.assets;
import star.mixer;
import star.particle;
import star.particle_database;
import star.root;

import star.effect_source_database;
import star.event_isolation;

namespace Star {

std::expected<EffectSourceDatabase::CanonicalKind, StarException>
EffectSourceDatabase::canonical_kind_(String const& kind) {
    auto key = kind.to_lower();
    if (!key)
        return std::unexpected(std::move(key.error()));
    return CanonicalKind{std::move(*key)};
}

std::expected<std::shared_ptr<EffectSourceDatabase>, StarException>
EffectSourceDatabase::create(ResourceInputs<EffectSourceDatabase> const& inputs, Root& root) {
    auto result = std::make_shared<EffectSourceDatabase>(ConstructionKey{}, root);
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan_extension("effectsource");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    result->sourceConfigs_.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto json = assets.json(file.string());
            if (!json)
                return std::unexpected(std::move(json.error()));
            auto kind = json->get("kind");
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            auto spelling = kind->string_ref();
            if (!spelling)
                return std::unexpected(std::move(spelling.error()));
            auto key = canonical_kind_(spelling->get());
            if (!key)
                return std::unexpected(std::move(key.error()));
            auto inserted =
                result->sourceConfigs_.try_emplace(std::move(key->value), std::move(*json),
                                                   assets.origin(file.string()));
            if (!inserted.second)
                return std::unexpected(StarException(
                    Star::format("Duplicate effect source asset kind Name {}. configfile {}",
                                 spelling->get(), file.string())));
            return {};
        }();
        if (!loaded)
            return std::unexpected(assets.with_asset_context(std::move(loaded.error()),
                                                             file.string(),
                                                             "Loading effect source"));
    }
    return result;
}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSourceDatabase::create_source(String const& kind,
                                    String const& suggestedSpawnLocation) const {
    auto key = canonical_kind_(kind);
    if (!key)
        return std::unexpected(std::move(key.error()));
    return create_source_(*key, kind, suggestedSpawnLocation);
}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSourceDatabase::create_source_(CanonicalKind const& key, String const& spelling,
                                     String const& suggestedSpawnLocation) const {
    auto config = sourceConfigs_.find_ref(key.value);
    if (!config)
        return std::unexpected(
            MapException::format("Unknown effect source definition with kind '{}'.", spelling));
    // As before, definition errors surface on instantiation, not on registration.
    auto const& source = config->get();
    auto definition = source.config.get("definition");
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto object = definition->object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    AssetReferenceScope scope(source.origin);
    return EffectSource::create(root_, suggestedSpawnLocation, std::move(*definition));
}

EffectSource::EffectSource(ConstructionKey, Root& root, Json definition, bool loops, float duration,
                           float variance, float timer, String spawnLocation)
    : root_(root),
      config_(std::move(definition)),
      referrer_(AssetReferenceScope::current()),
      loops_(loops),
      loopDuration_(duration),
      durationVariance_(variance),
      effectSpawnLocation_(std::move(spawnLocation)),
      timer_(timer) {}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSource::create(Root& root, String const& suggestedSpawnLocation, Json definition) {
    using namespace json_fields;
    struct Timing {
        float duration;
        float variance;
        bool loops;
    } timing;
    static constexpr auto spec =
        json_read_schema(read_defaulted("duration", &Timing::duration, 0.0f),
                         read_defaulted("durationVariance", &Timing::variance, 0.0f),
                         read_defaulted("loops", &Timing::loops,
                                        [](Timing const& t) { return t.duration != 0; }));
    if (auto read = spec.read_into(definition, timing); !read)
        return std::unexpected(std::move(read.error()));
    // The timer draw historically precedes validation of the spawn location.
    auto initial = root.random().uniform_float() * (timing.duration + 0.5 * timing.variance);
    if (!is_finite(initial) ||
        std::abs(static_cast<double>(timing.duration)) + 0.5 * std::abs(timing.variance) >
            std::numeric_limits<float>::max())
        return std::unexpected(StarException("Effect source duration range must fit a float"));
    float timer = static_cast<float>(initial);
    auto location = definition.get<String>("location", "normal");
    if (!location)
        return std::unexpected(std::move(location.error()));
    if (*location == "normal" && !suggestedSpawnLocation.empty())
        *location = suggestedSpawnLocation;
    return std::make_unique<EffectSource>(ConstructionKey{}, root, std::move(definition),
                                          timing.loops, timing.duration, timing.variance, timer,
                                          std::move(*location));
}

EffectSource::~EffectSource() {
    stop_main_sounds_();
}

void EffectSource::stop_main_sounds_() {
    for (auto const& sound : mainSounds_)
        sound->stop();
    mainSounds_.clear();
}

bool EffectSource::expired() const {
    return expired_;
}

void EffectSource::stop() {
    stop_ = true;
}

void EffectSource::tick(float dt) {
    timer_ -= dt;
    if ((timer_ <= 0) && loops_) {
        timer_ = loopDuration_ + durationVariance_ * (root_.random().uniform_float() - 0.5f);
        stages_[1] = true;
    }
    if (stop_ || (timer_ <= 0))
        if (!expired_)
            stages_[2] = true;
}

std::expected<std::reference_wrapper<Json const>, StarException>
EffectSource::stage_config_(std::size_t stage) const {
    if (stage == 1)
        return std::cref(config_);
    auto config = stage == 0 ? config_.find("start") : config_.find("stop");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (*config)
        return **config;
    static Json const empty = JsonObject{};
    return std::cref(empty);
}

std::expected<std::span<String const>, StarException>
EffectSource::select_particles_(std::size_t stage, std::optional<std::size_t>& selection,
                                bool emitting) {
    auto& choices = particleChoices_[stage];
    if (!choices.options) {
        auto config = stage_config_(stage);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto particles = config->get().find("particles");
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        static Json const empty = JsonArray{};
        auto options = (*particles ? (*particles)->get() : empty).array_ref();
        if (!options)
            return std::unexpected(std::move(options.error()));
        if (!options->get().empty())
            choices.decoded = std::make_unique<std::optional<StringList>[]>(options->get().size());
        choices.options = *options;
    }
    auto const& options = choices.options->get();
    if (options.empty())
        return std::span<String const>{};
    if (!selection) {
        // Preserve the original inclusive draw, including the one-option case.
        auto index = root_.random().uniform_int(options.size() - 1);
        if (!index)
            return std::unexpected(std::move(index.error()));
        selection = static_cast<std::size_t>(*index);
    }
    auto& decoded = choices.decoded[*selection];
    if (!decoded) {
        auto const& option = options[*selection];
        auto selected = json_decode<StringList>(option);
        if (selected) {
            decoded = std::move(*selected);
        } else {
            if (!emitting)
                return std::unexpected(std::move(selected.error()));
            if (auto skipped = recover_event_error(root_.logger(), "Invalid effect particle list",
                                                   std::move(selected.error()));
                !skipped)
                return std::unexpected(std::move(skipped.error()));
            // Cache the usable names for this choice, keeping the order and
            // probability of all other choices unchanged.
            decoded.emplace();
            if (auto entries = option.array_ref())
                for (auto const& entry : entries->get())
                    if (entry.is_type(Json::Type::String))
                        decoded->push_back(entry.string_ref()->get());
        }
    }
    return std::span<String const>(*decoded);
}

std::expected<List<String>, StarException> EffectSource::particles() {
    List<String> result;
    for (std::size_t stage = 0; stage < stages_.size(); ++stage) {
        if (!stages_[stage])
            continue;
        std::optional<std::size_t> selection;
        auto names = select_particles_(stage, selection, false);
        if (!names)
            return std::unexpected(std::move(names.error()));
        result.append_range(*names);
    }
    return result;
}

bool EffectSource::has_pending_events() const {
    return stages_[0] || stages_[1] || stages_[2];
}

EffectSource::Stages EffectSource::take_stages_() {
    return std::exchange(stages_, Stages{});
}

void EffectSource::finish_stages_(Stages const& stages) {
    if (stages[2]) {
        stages_ = {};
        expired_ = true;
    }
}

void EffectSource::finish_event_collection() {
    finish_stages_(take_stages_());
}

String const& EffectSource::effect_spawn_location() const {
    return effectSpawnLocation_;
}

namespace {
std::expected<std::reference_wrapper<Json const>, StarException>
select_payload(Root& root, Json const& config) {
    if (config.type() != Json::Type::Array)
        return std::cref(config);
    auto options = config.array_ref();
    if (!options)
        return std::unexpected(std::move(options.error()));
    if (options->get().empty()) {
        static Json const empty;
        return std::cref(empty);
    }
    return root.random().sample_ref(options->get());
}

std::expected<std::span<Json const>, StarException> payload_entries(Json const& payload) {
    if (payload.is_null())
        return std::span<Json const>{};
    if (payload.type() != Json::Type::Array)
        return std::span<Json const>(std::addressof(payload), 1);
    auto entries = payload.array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    return std::span<Json const>(entries->get());
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
prepare_sound(Root& root, Assets const& assets, Json const& entry, Vec2F const& position) {
    auto load =
        [&](Json const& value) -> std::expected<std::shared_ptr<AudioInstance>, StarException> {
        auto resource = value.string_ref();
        if (!resource)
            return std::unexpected(std::move(resource.error()));
        auto audio = assets.audio(resource->get());
        if (!audio)
            return std::unexpected(std::move(audio.error()));
        return AudioInstance::create(**audio);
    };
    bool const isObject = entry.type() == Json::Type::Object;
    auto sample = isObject ? entry.get("resource").and_then(load) : load(entry);
    if (!sample)
        return sample;

    if (isObject) {
        using namespace json_fields;
        struct Sound {
            std::int64_t loops;
            float volume;
            float pitch;
            float variability;
            float range;
        } sound;
        static constexpr auto spec =
            json_read_schema(read_defaulted("loops", &Sound::loops, 0),
                             read_defaulted("volume", &Sound::volume, 1.0f),
                             read_defaulted("pitch", &Sound::pitch, 1.0f),
                             read_defaulted("pitchVariability", &Sound::variability, 0.0f),
                             read_defaulted("audioRangeMultiplier", &Sound::range, 1.0f));
        if (auto read = spec.read_into(entry, sound); !read)
            return std::unexpected(std::move(read.error()));
        if (!std::in_range<int>(sound.loops))
            return std::unexpected(StarException("Effect source sound loops must fit an int"));
        (*sample)->set_loops(static_cast<int>(sound.loops));
        (*sample)->set_volume(sound.volume);
        auto randomPitch = root.random().uniform_float() * 2.0f - 1.0f;
        (*sample)->set_pitch_multiplier(sound.pitch + randomPitch * sound.variability);
        (*sample)->set_range_multiplier(sound.range);
    } else {
        // Scalar sounds keep the default pitch but still consume the pitch draw.
        (void)root.random().uniform_float();
    }
    (*sample)->set_position(position);
    return std::move(*sample);
}
}  // namespace

std::expected<List<Particle>, StarException> particles_from_definition(Root& root,
                                                                       Json const& config,
                                                                       Vec2F const& position,
                                                                       EffectEntryPolicy policy) {
    auto selected = select_payload(root, config);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto entries = payload_entries(selected->get());
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    List<Particle> result;
    result.reserve(entries->size());
    std::shared_ptr<ParticleDatabase const> database;
    auto prepare = [&](Json const& entry) -> std::expected<Particle, StarException> {
        if (entry.type() != Json::Type::Object) {
            if (auto name = entry.string_ref(); !name)
                return std::unexpected(std::move(name.error()));
            return database->particle(entry);
        }
        auto particle = Particle::create(root, entry);
        if (!particle)
            return particle;
        auto varianceConfig = entry.find("variance");
        if (!varianceConfig)
            return std::unexpected(std::move(varianceConfig.error()));
        static Json const emptyVariance = JsonObject{};
        auto const& varianceDefinition = *varianceConfig && !(*varianceConfig)->get().is_null()
                                             ? (*varianceConfig)->get()
                                             : emptyVariance;
        if (auto object = varianceDefinition.object_ref(); !object)
            return std::unexpected(std::move(object.error()));
        auto variance = Particle::create(root, varianceDefinition);
        if (!variance)
            return variance;
        particle->apply_variance(root, *variance);
        particle->position += position;
        return particle;
    };
    for (auto const& entry : *entries) {
        if (!database && entry.is_type(Json::Type::String)) {
            auto loaded = root.content().get<ParticleDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }
        auto particle = prepare(entry);
        if (particle)
            result.push_back(std::move(*particle));
        else if (policy == EffectEntryPolicy::Strict)
            return std::unexpected(std::move(particle.error()));
        else if (auto skipped = recover_event_error(root.logger(), "Skipping damage particle",
                                                    std::move(particle.error()));
                 !skipped)
            return std::unexpected(std::move(skipped.error()));
    }
    return result;
}

std::expected<void, StarException> EffectSource::prepare_sounds_(Stages const& stages,
                                                                 SoundBatch& batch, Vec2F offset) {
    for (; batch.stage < stages.size(); ++batch.stage) {
        // Main looping audio starts once, alongside the start audio, not on loop ticks.
        if (!(batch.stage == 2 ? stages[2] : stages[0]))
            continue;
        if (batch.selection.is_null()) {
            if (batch.stage == 2)
                stop_main_sounds_();
            auto config = stage_config_(batch.stage);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto sounds = config->get().find("sounds");
            if (!sounds) {
                if (auto skipped =
                        recover_event_error(root_.logger(), "Skipping effect sound stage",
                                            std::move(sounds.error()));
                    !skipped)
                    return skipped;
                continue;
            }
            if (!*sounds)
                continue;
            auto selected = select_payload(root_, (*sounds)->get());
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            batch.selection = selected->get();
        }
        auto entries = payload_entries(batch.selection);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        if (!entries->empty()) {
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            AssetReferenceScope scope(referrer_);
            for (; batch.entry < entries->size(); ++batch.entry) {
                auto sound = prepare_sound(root_, **assets, (*entries)[batch.entry], offset);
                if (!sound) {
                    if (auto skipped = recover_event_error(root_.logger(), "Skipping effect sound",
                                                           std::move(sound.error()));
                        !skipped)
                        return skipped;
                    continue;
                }
                if (batch.stage == 1)
                    mainSounds_.push_back(*sound);
                batch.sounds.push_back(std::move(*sound));
            }
        }
        batch.selection = Json();
        batch.entry = 0;
    }
    return {};
}

std::expected<List<std::shared_ptr<AudioInstance>>, StarException>
sounds_from_definition(Root& root, Json const& config, Vec2F const& position,
                       EffectEntryPolicy policy) {
    auto selected = select_payload(root, config);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto entries = payload_entries(selected->get());
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    List<std::shared_ptr<AudioInstance>> result;
    if (entries->empty())
        return result;
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    result.reserve(entries->size());
    for (auto const& entry : *entries) {
        auto sound = prepare_sound(root, **assets, entry, position);
        if (sound)
            result.push_back(std::move(*sound));
        else if (policy == EffectEntryPolicy::Strict)
            return std::unexpected(std::move(sound.error()));
        else if (auto skipped = recover_event_error(root.logger(), "Skipping damage sound",
                                                    std::move(sound.error()));
                 !skipped)
            return std::unexpected(std::move(skipped.error()));
    }
    return result;
}

}  // namespace Star
