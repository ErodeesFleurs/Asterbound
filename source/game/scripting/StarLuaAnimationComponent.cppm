module;
import std;
import star.json_extra;
import star.json;
import star.vector;
import star.string;
import star.color;
import star.list;
import star.lua;
import star.format;
import star.lua_converters;
import star.lua_game_converters;
import star.lua_components;
import star.world;
import star.game_types;
import star.message_types;
import star.rpc_promise;
import star.drawable;
import star.entity_rendering;
import star.entity_rendering_types;
import star.mixer;
import star.particle;
import star.assets;
import star.root;
import star.particle_database;
import star.light_source;
import star.algorithm;

namespace Star {

struct LuaAnimationComponentExceptionTag {
    static constexpr std::string_view name() {
        return "LuaAnimationComponentException";
    }
};
using LuaAnimationComponentException =
    StarError<LuaAnimationComponentExceptionTag, LuaComponentException>;

// Local animation output is a value owned by its script host, not a context base.
class LuaScriptAnimation {
public:
    explicit LuaScriptAnimation(LuaBaseComponent& host) : m_host(host) {}
    LuaScriptAnimation(LuaScriptAnimation const&) = delete;
    LuaScriptAnimation& operator=(LuaScriptAnimation const&) = delete;
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables();
    List<LightSource> const& light_sources();
    List<Particle> pull_new_particles();
    List<std::shared_ptr<AudioInstance>> pull_new_audios();
    [[nodiscard]] std::expected<void, StarException> context_setup();
    void context_shutdown();
private:
    friend class LuaDeploymentScript;
    void prune_finished_audio();

    LuaBaseComponent& m_host;
    List<Particle> m_pending_particles;
    List<std::shared_ptr<AudioInstance>> m_pending_audios;
    List<std::shared_ptr<AudioInstance>> m_active_audio;
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> m_drawables;
    List<LightSource> m_light_sources;
};

[[nodiscard]] inline std::expected<void, StarException> LuaScriptAnimation::context_setup() {
    if (m_host.has_callbacks("localAnimator"))
        return {};
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("playAudio",
                                        [&self = *this](String const& sound,
                                                        std::optional<int> loops,
                                                        std::optional<float> volume)
                                            -> std::expected<std::shared_ptr<AudioInstance>,
                                                             StarException> {
                                            auto assets = self.m_host.root().assets();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            auto source = (*assets)->audio(sound);
                                            if (!source)
                                                return std::unexpected(std::move(source.error()));
                                            auto audio = AudioInstance::create(**source);
                                            if (!audio)
                                                return std::unexpected(std::move(audio.error()));
                                            (*audio)->set_loops(loops.value_or(0));
                                            (*audio)->set_volume(volume.value_or(1.0f));
                                            self.m_pending_audios.push_back(*audio);
                                            self.m_active_audio.push_back(*audio);
                                            return audio;
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("spawnParticle",
                                        [&self = *this](Json const& config,
                                                        std::optional<Vec2F> const& position)
                                            -> std::expected<void, StarException> {
                                            auto database = self.m_host.root().particle_database();
                                            if (!database)
                                                return std::unexpected(std::move(database.error()));
                                            auto particle = (*database)->particle(config);
                                            if (!particle)
                                                return std::unexpected(std::move(particle.error()));
                                            particle->translate(position.value_or(Vec2F{}));
                                            self.m_pending_particles.push_back(
                                                std::move(*particle));
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = callbacks.register_callback("clearDrawables",
                                                  [&self = *this]() { self.m_drawables.clear(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("addDrawable",
                                        [&self = *this](Drawable drawable,
                                                        std::optional<String> layer_name)
                                            -> std::expected<void, StarException> {
                                            std::optional<EntityRenderLayer> layer;
                                            if (layer_name) {
                                                auto parsed = parse_render_layer(*layer_name);
                                                if (!parsed)
                                                    return std::unexpected(
                                                        std::move(parsed.error()));
                                                layer = *parsed;
                                            }
                                            if (std::holds_alternative<Drawable::ImagePart>(
                                                    drawable.part))
                                                std::get<Drawable::ImagePart>(drawable.part)
                                                    .transformation.scale(0.125f);
                                            self.m_drawables.push_back(
                                                {std::move(drawable), layer});
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks
                .register_callback("addJsonDrawable",
                                   [&self = *this](Json config, std::optional<String> layer_name)
                                       -> std::expected<void, StarException> {
                                       auto metadata = self.m_host.root().image_metadata_database();
                                       if (!metadata)
                                           return std::unexpected(std::move(metadata.error()));
                                       auto drawable = Drawable::create(**metadata, config);
                                       if (!drawable)
                                           return std::unexpected(std::move(drawable.error()));
                                       std::optional<EntityRenderLayer> layer;
                                       if (layer_name) {
                                           auto parsed = parse_render_layer(*layer_name);
                                           if (!parsed)
                                               return std::unexpected(std::move(parsed.error()));
                                           layer = *parsed;
                                       }
                                       if (std::holds_alternative<Drawable::ImagePart>(
                                               drawable->part))
                                           std::get<Drawable::ImagePart>(drawable->part)
                                               .transformation.scale(0.125f);
                                       self.m_drawables.push_back({std::move(*drawable), layer});
                                       return {};
                                   });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("clearLightSources",
                                        [&self = *this]() { self.m_light_sources.clear(); });
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result =
            callbacks.register_callback("addLightSource",
                                        [&self = *this](LuaTable const& table)
                                            -> std::expected<void, StarException> {
                                            auto position = table.get<Vec2F>("position");
                                            if (!position)
                                                return std::unexpected(std::move(position.error()));
                                            auto color = table.get<Color>("color");
                                            if (!color)
                                                return std::unexpected(std::move(color.error()));
                                            auto point =
                                                table.get<std::optional<bool>>("pointLight");
                                            if (!point)
                                                return std::unexpected(std::move(point.error()));
                                            auto beam =
                                                table.get<std::optional<float>>("pointBeam");
                                            if (!beam)
                                                return std::unexpected(std::move(beam.error()));
                                            auto angle =
                                                table.get<std::optional<float>>("beamAngle");
                                            if (!angle)
                                                return std::unexpected(std::move(angle.error()));
                                            auto ambience =
                                                table.get<std::optional<float>>("beamAmbience");
                                            if (!ambience)
                                                return std::unexpected(std::move(ambience.error()));
                                            self.m_light_sources.push_back(
                                                {.position = *position,
                                                 .color = color->to_rgb_f(),
                                                 .type = point->value_or(false) ? LightType::Point
                                                                                : LightType::Spread,
                                                 .point_beam = beam->value_or(float{}),
                                                 .beam_angle = angle->value_or(float{}),
                                                 .beam_ambience = ambience->value_or(float{})});
                                            return {};
                                        });
        !result)
        return std::unexpected(std::move(result.error()));
    return m_host.add_callbacks("localAnimator", std::move(callbacks));
}

inline List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const&
LuaScriptAnimation::drawables() {
    return m_drawables;
}

inline List<LightSource> const& LuaScriptAnimation::light_sources() {
    return m_light_sources;
}

inline List<Particle> LuaScriptAnimation::pull_new_particles() {
    return std::exchange(m_pending_particles, {});
}

inline List<std::shared_ptr<AudioInstance>> LuaScriptAnimation::pull_new_audios() {
    prune_finished_audio();
    return std::exchange(m_pending_audios, {});
}

inline void LuaScriptAnimation::prune_finished_audio() {
    m_active_audio.filter(
        [](std::shared_ptr<AudioInstance> const& audio) { return !audio->finished(); });
}

inline void LuaScriptAnimation::context_shutdown() {
    for (auto const& audio : m_active_audio)
        audio->set_loops(0);
    m_active_audio.clear();
    m_pending_particles.clear();
    m_pending_audios.clear();
    m_drawables.clear();
    m_light_sources.clear();
}

// Animation-only contexts do not carry message handlers or persistent storage.
class LuaAnimationScript final : public LuaBaseComponent {
public:
    explicit LuaAnimationScript(Root& root)
        : LuaBaseComponent(root),
          m_world(*this),
          m_update(*this),
          m_animation(*this) {}
    ~LuaAnimationScript() override {
        m_update.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world) {
        return m_world.init(world);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return m_world.uninit();
    }
    unsigned update_delta() const {
        return m_update.update_delta();
    }
    float update_dt(float dt) const {
        return m_update.update_dt(dt);
    }
    float update_dt() const {
        return m_update.update_dt();
    }
    void set_update_delta(unsigned delta) {
        m_update.set_update_delta(delta);
    }
    bool update_ready() const {
        return m_update.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return m_update.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return m_update.thread_pass_message(thread, message, args);
    }
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables() {
        return m_animation.drawables();
    }
    List<LightSource> const& light_sources() {
        return m_animation.light_sources();
    }
    List<Particle> pull_new_particles() {
        return m_animation.pull_new_particles();
    }
    List<std::shared_ptr<AudioInstance>> pull_new_audios() {
        return m_animation.pull_new_audios();
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_update.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_animation.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        m_animation.context_shutdown();
        auto stopped = m_update.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = m_update.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld m_world;
    LuaScriptUpdate m_update;
    LuaScriptAnimation m_animation;
};

// Deployment scripts combine persistent entity behavior with local animation.
class LuaDeploymentScript final : public LuaBaseComponent {
public:
    explicit LuaDeploymentScript(Root& root)
        : LuaBaseComponent(root),
          m_world(*this),
          m_update(*this),
          m_storage(*this),
          m_messages(*this),
          m_animation(*this) {}
    ~LuaDeploymentScript() override {
        m_update.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world) {
        return m_world.init(world);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return m_world.uninit();
    }
    void set_update_delta(unsigned delta) {
        m_update.set_update_delta(delta);
    }
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException> update(float dt) {
        return m_update.update(m_update.update_dt(dt));
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return m_update.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return m_storage.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return m_storage.set_script_storage(std::move(storage));
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool local_message,
                                                       JsonArray const& args = {}) {
        return m_messages.handle_message(message, local_message, args);
    }
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables() {
        return m_animation.drawables();
    }
    List<LightSource> const& light_sources() {
        return m_animation.light_sources();
    }
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& render_callback, Vec2F const& position);
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_update.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_storage.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_messages.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = m_animation.context_setup(); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        if (m_dispatch == Dispatch::Idle)
            m_render_events = {};
        else
            m_dispatch = Dispatch::Retired;
        m_animation.context_shutdown();
        m_messages.context_shutdown();
        auto storage = m_storage.read_storage();
        auto stopped = m_update.context_shutdown();
        auto shutdown = LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                         LuaBaseComponent::context_shutdown());
        return m_storage.finish_shutdown(std::move(storage), std::move(shutdown));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto result = m_update.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    struct RenderEvents {
        List<Particle> particles;
        List<std::shared_ptr<AudioInstance>> audios;
        std::size_t next_particle = 0;
        std::size_t next_audio = 0;

        bool empty() const {
            return particles.empty() && audios.empty();
        }
    };

    LuaScriptWorld m_world;
    LuaScriptUpdate m_update;
    LuaScriptStorage m_storage;
    LuaScriptMessages m_messages;
    LuaScriptAnimation m_animation;
    RenderEvents m_render_events;
    enum class Dispatch { Idle, Collecting, Retired };
    Dispatch m_dispatch = Dispatch::Idle;
};

inline std::expected<void, StarException>
LuaDeploymentScript::collect_render_events(RenderCallback& render_callback, Vec2F const& position) {
    if (m_dispatch != Dispatch::Idle)
        return {};

    auto particle_count = m_animation.m_pending_particles.size();
    auto audio_count = m_animation.m_pending_audios.size();
    if (!m_animation.m_active_audio.empty())
        m_animation.prune_finished_audio();
    if (m_render_events.empty() && particle_count == 0 && audio_count == 0) {
        return {};
    }

    // A reentrant shutdown defers destruction until the sink releases its particle.
    m_dispatch = Dispatch::Collecting;
    auto& batch = m_render_events;
    auto finish = make_scope_exit([&] {
        if (m_dispatch == Dispatch::Retired)
            batch = {};
        m_dispatch = Dispatch::Idle;
    });

    auto submit = [&]() -> std::expected<void, StarException> {
        for (; batch.next_particle < batch.particles.size(); ++batch.next_particle) {
            // The sink leaves a rejected particle intact for the next attempt.
            auto result =
                render_callback.add_particle(std::move(batch.particles[batch.next_particle]));
            if (!result || m_dispatch == Dispatch::Retired)
                return result;
        }
        batch.particles.clear();
        batch.next_particle = 0;

        while (batch.next_audio < batch.audios.size()) {
            // Audio is passed by value and may already be playing on failure.
            auto& audio = batch.audios[batch.next_audio++];
            audio->set_position(position);
            auto result = render_callback.add_audio(std::move(audio));
            if (!result || m_dispatch == Dispatch::Retired)
                return result;
        }
        batch.audios.clear();
        batch.next_audio = 0;
        return {};
    };

    // A failed batch precedes all newer work, even across event types.
    if (!batch.empty()) {
        if (auto result = submit(); !result || m_dispatch == Dispatch::Retired)
            return result;
    }

    auto take_at_entry = []<std::movable Event>(List<Event>& active, List<Event>& pending,
                                                std::size_t count) {
        if (count == 0)
            return;
        active.swap(pending);
        // A resumed batch may have caused new output. Leave that tail queued.
        if (count < active.size()) {
            auto tail = active.begin() + static_cast<std::ptrdiff_t>(count);
            pending.insert(pending.end(), std::make_move_iterator(tail),
                           std::make_move_iterator(active.end()));
            active.erase(tail, active.end());
        }
    };
    take_at_entry(batch.particles, m_animation.m_pending_particles, particle_count);
    take_at_entry(batch.audios, m_animation.m_pending_audios, audio_count);
    return submit();
}

}  // namespace Star

export module star.lua_animation_component;

export namespace Star {
using ::Star::LuaAnimationComponentExceptionTag;
using ::Star::LuaAnimationComponentException;
using ::Star::LuaScriptAnimation;
using ::Star::LuaAnimationScript;
using ::Star::LuaDeploymentScript;
}  // namespace Star
