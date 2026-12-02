import std;
import star.format;
import star.json;
import star.json_extra;
import star.list;
import star.random;
import star.string;
import star.vector;

import star.assets;
import star.mixer;
import star.particle;
import star.particle_database;
import star.root;

import star.effect_source_database;

namespace Star {

std::expected<EffectSourceDatabase::CanonicalKind, StarException>
EffectSourceDatabase::canonical_kind(String const& kind) {
    auto key = kind.to_lower();
    if (!key)
        return std::unexpected(std::move(key.error()));
    return CanonicalKind{std::move(*key)};
}

std::expected<std::shared_ptr<EffectSourceDatabase>, StarException>
EffectSourceDatabase::create(Root& root) {
    auto result = std::make_shared<EffectSourceDatabase>(ConstructionKey{}, root);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("effectsource");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = (*assets)->queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    result->m_source_configs.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto json = (*assets)->json(file.string());
            if (!json)
                return std::unexpected(std::move(json.error()));
            auto kind = json->get("kind");
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            auto spelling = kind->string_ref();
            if (!spelling)
                return std::unexpected(std::move(spelling.error()));
            auto key = canonical_kind(spelling->get());
            if (!key)
                return std::unexpected(std::move(key.error()));
            if (!result->m_source_configs.try_emplace(std::move(key->value), std::move(*json))
                     .second)
                return std::unexpected(StarException(
                    Star::format("Duplicate effect source asset kind Name {}. configfile {}",
                                 spelling->get(), file.string())));
            return {};
        }();
        if (!loaded)
            return std::unexpected((*assets)->with_asset_context(std::move(loaded.error()),
                                                                 file.string(),
                                                                 "Loading effect source"));
    }
    return result;
}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSourceDatabase::create_source(String const& kind,
                                    String const& suggested_spawn_location) const {
    auto key = canonical_kind(kind);
    if (!key)
        return std::unexpected(std::move(key.error()));
    return create_source(*key, kind, suggested_spawn_location);
}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSourceDatabase::create_source(CanonicalKind const& key, String const& spelling,
                                    String const& suggested_spawn_location) const {
    auto config = m_source_configs.find_ref(key.value);
    if (!config)
        return std::unexpected(StarException(
            Star::format("Unknown effect source definition with kind '{}'.", spelling)));
    // As before, definition errors surface on instantiation, not on registration.
    auto definition = config->get().get("definition");
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto object = definition->object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return EffectSource::create(m_root, suggested_spawn_location, std::move(*definition));
}

EffectSource::EffectSource(ConstructionKey, Root& root, Json definition, bool loops, float duration,
                           float variance, float timer, String spawn_location)
    : m_root(root),
      m_config(std::move(definition)),
      m_loops(loops),
      m_loop_duration(duration),
      m_duration_variance(variance),
      m_effect_spawn_location(std::move(spawn_location)),
      m_timer(timer) {}

std::expected<std::unique_ptr<EffectSource>, StarException>
EffectSource::create(Root& root, String const& suggested_spawn_location, Json definition) {
    auto duration = definition.get_float("duration", 0);
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    auto variance = definition.get_float("durationVariance", 0);
    if (!variance)
        return std::unexpected(std::move(variance.error()));
    auto loops = definition.get_bool("loops", *duration != 0);
    if (!loops)
        return std::unexpected(std::move(loops.error()));
    // The timer draw historically precedes validation of the spawn location.
    float timer = root.random().uniform_float() * (*duration + 0.5 * *variance);
    auto location = definition.get_string("location", "normal");
    if (!location)
        return std::unexpected(std::move(location.error()));
    auto spawn_location = *location == "normal" && !suggested_spawn_location.empty()
                              ? suggested_spawn_location
                              : std::move(*location);
    return std::make_unique<EffectSource>(ConstructionKey{}, root, std::move(definition), *loops,
                                          *duration, *variance, timer, std::move(spawn_location));
}

EffectSource::~EffectSource() {
    stop_main_sounds();
}

void EffectSource::stop_main_sounds() {
    for (auto const& sound : m_main_sounds)
        sound->stop();
    m_main_sounds.clear();
}

bool EffectSource::expired() const {
    return m_expired;
}

void EffectSource::stop() {
    m_stop = true;
}

void EffectSource::tick(float dt) {
    m_timer -= dt;
    if ((m_timer <= 0) && m_loops) {
        m_timer = m_loop_duration + m_duration_variance * (m_root.random().uniform_float() - 0.5f);
        m_stages[1] = true;
    }
    if (m_stop || (m_timer <= 0))
        if (!m_expired)
            m_stages[2] = true;
}

std::expected<std::reference_wrapper<Json const>, StarException>
EffectSource::stage_config(std::size_t stage) const {
    if (stage == 1)
        return std::cref(m_config);
    auto config = stage == 0 ? m_config.find("start") : m_config.find("stop");
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (*config)
        return **config;
    static Json const empty = JsonObject{};
    return std::cref(empty);
}

std::expected<std::span<String const>, StarException>
EffectSource::select_particles(std::size_t stage, std::optional<std::size_t>& selection) {
    auto& choices = m_particle_choices[stage];
    if (!choices.options) {
        auto config = stage_config(stage);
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
        auto index = m_root.random().uniform_int(options.size() - 1);
        if (!index)
            return std::unexpected(std::move(index.error()));
        selection = static_cast<std::size_t>(*index);
    }
    auto& decoded = choices.decoded[*selection];
    if (!decoded) {
        auto selected = json_to_string_list(options[*selection]);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        decoded = std::move(*selected);
    }
    return std::span<String const>(*decoded);
}

std::expected<List<String>, StarException> EffectSource::particles() {
    List<String> result;
    for (std::size_t stage = 0; stage < m_stages.size(); ++stage) {
        if (!m_stages[stage])
            continue;
        std::optional<std::size_t> selection;
        auto names = select_particles(stage, selection);
        if (!names)
            return std::unexpected(std::move(names.error()));
        result.append_range(*names);
    }
    return result;
}

bool EffectSource::has_pending_events() const {
    return m_stages[0] || m_stages[1] || m_stages[2];
}

EffectSource::Stages EffectSource::take_stages() {
    return std::exchange(m_stages, Stages{});
}

void EffectSource::finish_stages(Stages const& stages) {
    if (stages[2]) {
        m_stages = {};
        m_expired = true;
    }
}

void EffectSource::finish_event_collection() {
    finish_stages(take_stages());
}

String const& EffectSource::effect_spawn_location() const {
    return m_effect_spawn_location;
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
    bool const is_object = entry.type() == Json::Type::Object;
    auto sample = is_object ? entry.get("resource").and_then(load) : load(entry);
    if (!sample)
        return std::unexpected(std::move(sample.error()));

    if (is_object) {
        auto loops = entry.get_int("loops", 0);
        if (!loops)
            return std::unexpected(std::move(loops.error()));
        (*sample)->set_loops(*loops);
        auto volume = entry.get_float("volume", 1.0f);
        if (!volume)
            return std::unexpected(std::move(volume.error()));
        (*sample)->set_volume(*volume);
        auto pitch = entry.get_float("pitch", 1.0f);
        if (!pitch)
            return std::unexpected(std::move(pitch.error()));
        auto variability = entry.get_float("pitchVariability", 0.0f);
        if (!variability)
            return std::unexpected(std::move(variability.error()));
        auto range = entry.get_float("audioRangeMultiplier", 1.0f);
        if (!range)
            return std::unexpected(std::move(range.error()));
        auto random_pitch = root.random().uniform_float() * 2.0f - 1.0f;
        (*sample)->set_pitch_multiplier(*pitch + random_pitch * *variability);
        (*sample)->set_range_multiplier(*range);
    } else {
        // Scalar sounds keep the default pitch but still consume the pitch draw.
        (void)root.random().uniform_float();
    }
    (*sample)->set_position(position);
    return std::move(*sample);
}
}  // namespace

std::expected<List<Particle>, StarException>
particles_from_definition(Root& root, Json const& config, Vec2F const& position) {
    auto selected = select_payload(root, config);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto entries = payload_entries(selected->get());
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    List<Particle> result;
    result.reserve(entries->size());
    std::shared_ptr<ParticleDatabase const> database;
    for (auto const& entry : *entries) {
        if (entry.type() != Json::Type::Object) {
            if (auto name = entry.string_ref(); !name)
                return std::unexpected(std::move(name.error()));
            if (!database) {
                auto loaded = root.particle_database();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                database = std::move(*loaded);
            }
            auto particle = database->particle(entry);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            result.push_back(std::move(*particle));
        } else {
            auto particle = Particle::create(root, entry);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            auto variance_config = entry.find("variance");
            if (!variance_config)
                return std::unexpected(std::move(variance_config.error()));
            static Json const empty_variance = JsonObject{};
            auto const& variance_definition =
                *variance_config && !(*variance_config)->get().is_null() ? (*variance_config)->get()
                                                                         : empty_variance;
            if (auto object = variance_definition.object_ref(); !object)
                return std::unexpected(std::move(object.error()));
            auto variance = Particle::create(root, variance_definition);
            if (!variance)
                return std::unexpected(std::move(variance.error()));
            particle->apply_variance(root, *variance);
            particle->position += position;
            result.push_back(std::move(*particle));
        }
    }
    return result;
}

std::expected<void, StarException> EffectSource::prepare_sounds(Stages const& stages,
                                                                SoundBatch& batch, Vec2F offset) {
    for (; batch.stage < stages.size(); ++batch.stage) {
        // Main looping audio starts once, alongside the start audio, not on loop ticks.
        if (!(batch.stage == 2 ? stages[2] : stages[0]))
            continue;
        if (batch.selection.is_null()) {
            if (batch.stage == 2)
                stop_main_sounds();
            auto config = stage_config(batch.stage);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto sounds = config->get().find("sounds");
            if (!sounds)
                return std::unexpected(std::move(sounds.error()));
            if (!*sounds)
                continue;
            auto selected = select_payload(m_root, (*sounds)->get());
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            batch.selection = selected->get();
        }
        auto entries = payload_entries(batch.selection);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        if (!entries->empty()) {
            auto assets = m_root.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            for (; batch.entry < entries->size(); ++batch.entry) {
                auto sound = prepare_sound(m_root, **assets, (*entries)[batch.entry], offset);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                if (batch.stage == 1)
                    m_main_sounds.push_back(*sound);
                batch.sounds.push_back(std::move(*sound));
            }
        }
        batch.selection = Json();
        batch.entry = 0;
    }
    return {};
}

std::expected<List<std::shared_ptr<AudioInstance>>, StarException>
sounds_from_definition(Root& root, Json const& config, Vec2F const& position) {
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
        if (!sound)
            return std::unexpected(std::move(sound.error()));
        result.push_back(std::move(*sound));
    }
    return result;
}

}  // namespace Star
