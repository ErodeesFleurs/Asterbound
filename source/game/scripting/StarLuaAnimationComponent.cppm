module;
import std;
import star.json_extra;
import star.json;
import star.vector;
import star.string;
import star.color;
import star.list;
import star.small_vector;
import star.map;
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
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.mixer;
import star.particle;
import star.assets;
import star.content_runtime;
import star.image_metadata_database;
import star.particle_database;
import star.light_source;
import star.algorithm;

namespace Star {

class Root;

struct LuaAnimationComponentExceptionTag {
    static constexpr std::string_view name() {
        return "LuaAnimationComponentException";
    }
};
using LuaAnimationComponentException =
    StarError<LuaAnimationComponentExceptionTag, LuaComponentException>;

// Keep the input table borrowed only for the duration of addDrawable. Its identity
// distinguishes even identical sprites submitted in a different order next tick.
struct LocalDrawableArgument {
    LuaStackValue source;
    Drawable drawable;
};

template <>
struct LuaConverter<LocalDrawableArgument> {
    static std::expected<LocalDrawableArgument, StarException> to(LuaStackValue source) {
        auto drawable = source.to<Drawable>();
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        return LocalDrawableArgument{source, std::move(*drawable)};
    }
};

class DeploymentDrawableMotion {
public:
    LuaBaseComponent::EntityOwner owner;
    std::optional<Vec2F> tickStart;
    bool updating = false;

    std::expected<void, StarException> submit(LuaStackValue source) {
        // Weak keys neither pin a mod's tables nor confuse recycled Lua addresses.
        if (!identities_) {
            auto& engine = source.stack().engine();
            auto keys = engine.create_table();
            if (!keys)
                return std::unexpected(std::move(keys.error()));
            auto meta = engine.create_table();
            if (!meta)
                return std::unexpected(std::move(meta.error()));
            if (auto result = meta->raw_set("__mode", "k"); !result)
                return result;
            if (auto result = keys->set_metatable(*meta); !result)
                return result;
            identities_ = std::move(*keys);
        }
        auto id = identities_->raw_get<std::optional<LuaInt>>(source);
        if (!id)
            return std::unexpected(std::move(id.error()));
        if (!*id) {
            *id = ++lastId_;
            if (auto result = identities_->raw_set(source, **id); !result)
                return result;
        }
        submit(**id);
        return {};
    }

    // Shared callbacks can be invoked by a different script after movement.
    void submit(LuaInt id = 0) {
        submissions_.push_back(
            {id, owner ? std::optional{owner->get().position()} : std::nullopt, updating, {}, {}});
    }

    void clear() {
        submissions_.clear();
    }

    // Capture the final list once per simulation tick, not at clearDrawables
    // (which may run several times) or render (which may not run at all).
    void capture(List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables,
                 Vec2F const& position) {
        auto const start = tickStart.value_or(position);
        tickStart.reset();
        auto const shift = start - position;
        bool const snap = discontinuous_(shift) ||
                          (previousPosition_ && discontinuous_(position - *previousPosition_));
        auto const parentDelta = previousPosition_.value_or(position) - position;
        previousPosition_ = position;
        current_.clear();
        outputs_.clear();
        for (std::size_t i = 0; i < submissions_.size(); ++i) {
            auto& part = submissions_[i];
            auto const origin = part.origin.value_or(position);
            part.origin.reset();  // Retained drawables follow the parent, not a stale world point.
            part.offset = origin - position;
            bool const reset = snap || discontinuous_(part.offset);
            if (reset)
                part.offset = {};
            // Fresh tables still use the parent's trajectory for their submission phase.
            bool const beforeMove = origin == start && (part.updating || origin != position);
            part.updating = false;
            part.delta =
                !reset && beforeMove ? previousShift_.value_or(shift) - part.offset : Vec2F{};
            auto const& [drawable, layer] = drawables[i];
            Pose pose{drawable.position, part.offset, i, part.id};
            // Frame names and directives may change within one sprite sheet.
            // A repeated signature on either tick is never paired by draw order.
            Output key{layer.value_or(RENDER_LAYER_PLAYER), drawable.part.index(),
                       drawable.is_image() ? drawable.image_part().image.basePath : String{}};
            auto [output, first] = outputs_.try_emplace(std::move(key));
            auto& group = output->second;
            // An empty existing bucket stays disabled for the rest of this tick.
            if ((reset && !snap) || group.size() == MAX_GROUP)
                group.clear();
            else if (first || !group.empty())
                group.push_back(pose);
            if (!part.id)
                continue;
            auto [it, inserted] = current_.try_emplace(part.id, pose);
            if (!inserted || (reset && !snap))
                it->second.reset();  // Ambiguous or discontinuous samples have no trajectory.
        }
        previousShift_ = snap ? Vec2F{} : shift;
        if (!snap) {
            auto interpolate = [&](Pose const& old, Pose const& pose) {
                auto const relative = old.position - pose.position;
                if (!discontinuous_(relative))
                    submissions_[pose.index].delta = relative + (old.offset - pose.offset);
            };
            for (auto const& [id, pose] : current_) {
                if (!pose)
                    continue;
                auto old = previous_.find(id);
                if (old == previous_.end() || !old->second)
                    continue;
                interpolate(*old->second, *pose);
            }
            for (auto const& [key, group] : outputs_) {
                if (group.empty())
                    continue;
                auto old = previousOutputs_.find(key);
                if (old == previousOutputs_.end() || old->second.size() != group.size())
                    continue;
                auto const& prior = old->second;
                for (auto const& pose : group) {
                    // Never reassign continuing, returning or scratch tables.
                    if (pose.id && (pose.id <= capturedId_ || !current_.find(pose.id)->second))
                        continue;
                    std::size_t match = 0;
                    if (group.size() > 1) {
                        // Compare both endpoints in the current parent's coordinate frame.
                        auto const point = pose.position + pose.offset;
                        auto candidate = only_neighbor_(prior, point - parentDelta);
                        if (!candidate)
                            continue;
                        match = *candidate;
                        auto const& from = prior[match];
                        auto reverse = only_neighbor_(group, from.position + from.offset + parentDelta);
                        if (!reverse || group[*reverse].index != pose.index)
                            continue;
                    }
                    auto const& from = prior[match];
                    if (from.id && (current_.contains(from.id) || !previous_.find(from.id)->second))
                        continue;
                    interpolate(from, pose);
                }
            }
        }
        std::swap(previous_, current_);
        std::swap(previousOutputs_, outputs_);
        capturedId_ = lastId_;
    }

    Vec2F offset(std::size_t index, float alpha) const {
        auto const& part = submissions_[index];
        return part.offset + part.delta * (1.f - alpha);
    }
private:
    static bool discontinuous_(Vec2F const& delta) {
        return delta.magnitude_squared() > 8.f * 8.f;
    }
    struct Submission {
        LuaInt id;
        std::optional<Vec2F> origin;
        bool updating;
        Vec2F offset;
        Vec2F delta;
    };
    struct Pose {
        Vec2F position;
        Vec2F offset;
        std::size_t index;
        LuaInt id;
    };
    using Output = std::tuple<EntityRenderLayer, std::size_t, String>;
    static constexpr std::size_t MAX_GROUP = 16;
    using Group = SmallVector<Pose, 2>;

    static std::optional<std::size_t> only_neighbor_(Group const& group, Vec2F point) {
        std::optional<std::size_t> match;
        for (std::size_t i = 0; i < group.size(); ++i) {
            auto const& pose = group[i];
            if ((pose.position + pose.offset - point).magnitude_squared() > 0.25f)
                continue;
            if (match)
                return {};
            match = i;
        }
        return match;
    }

    HashMap<Output, Group> previousOutputs_;
    HashMap<Output, Group> outputs_;
    std::optional<LuaTable> identities_;
    LuaInt lastId_ = 0;
    LuaInt capturedId_ = 0;
    std::optional<Vec2F> previousPosition_;
    std::optional<Vec2F> previousShift_;
    List<Submission> submissions_;
    HashMap<LuaInt, std::optional<Pose>> previous_;
    HashMap<LuaInt, std::optional<Pose>> current_;
};

// Local animation output is a value owned by its script host, not a context base.
class LuaScriptAnimation {
public:
    explicit LuaScriptAnimation(LuaBaseComponent& host) : host_(host) {}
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
    void prune_finished_audio_();

    LuaBaseComponent& host_;
    std::optional<std::reference_wrapper<DeploymentDrawableMotion>> motion_;
    List<Particle> pendingParticles_;
    List<std::shared_ptr<AudioInstance>> pendingAudios_;
    List<std::shared_ptr<AudioInstance>> activeAudio_;
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> drawables_;
    List<LightSource> lightSources_;
};

[[nodiscard]] inline std::expected<void, StarException> LuaScriptAnimation::context_setup() {
    if (host_.has_callbacks("localAnimator"))
        return {};
    LuaCallbacks callbacks;
    if (auto result =
            callbacks.register_callback("playAudio",
                                        [&self = *this](String const& sound,
                                                        std::optional<int> loops,
                                                        std::optional<float> volume)
                                            -> std::expected<std::shared_ptr<AudioInstance>,
                                                             StarException> {
                                            auto assets = self.host_.content().get<Assets>();
                                            if (!assets)
                                                return std::unexpected(std::move(assets.error()));
                                            auto source = (*assets)->audio(sound);
                                            if (!source)
                                                return std::unexpected(std::move(source.error()));
                                            auto audio = AudioInstance::create(**source);
                                            if (!audio)
                                                return audio;
                                            (*audio)->set_loops(loops.value_or(0));
                                            (*audio)->set_volume(volume.value_or(1.0f));
                                            self.pendingAudios_.push_back(*audio);
                                            self.activeAudio_.push_back(*audio);
                                            return audio;
                                        });
        !result)
        return result;
    if (auto result =
            callbacks.register_image_callback("spawnParticle",
                                              [&self = *this](Json const& config,
                                                              std::optional<Vec2F> const& position)
                                                  -> std::expected<void, StarException> {
                                                  auto database =
                                                      self.host_.content().get<ParticleDatabase>();
                                                  if (!database)
                                                      return std::unexpected(
                                                          std::move(database.error()));
                                                  auto particle = (*database)->particle(config);
                                                  if (!particle)
                                                      return std::unexpected(
                                                          std::move(particle.error()));
                                                  particle->translate(position.value_or(Vec2F{}));
                                                  self.pendingParticles_.push_back(
                                                      std::move(*particle));
                                                  return {};
                                              });
        !result)
        return result;
    if (auto result = callbacks.register_callback("clearDrawables",
                                                  [&self = *this]() {
                                                      self.drawables_.clear();
                                                      if (self.motion_)
                                                          self.motion_->get().clear();
                                                  });
        !result)
        return result;
    if (auto result =
            callbacks.register_image_callback("addDrawable",
                                              [&self = *this](LocalDrawableArgument input,
                                                              std::optional<String> layerName)
                                                  -> std::expected<void, StarException> {
                                                  std::optional<EntityRenderLayer> layer;
                                                  if (layerName) {
                                                      auto parsed = parse_render_layer(*layerName);
                                                      if (!parsed)
                                                          return std::unexpected(
                                                              std::move(parsed.error()));
                                                      layer = *parsed;
                                                  }
                                                  if (self.motion_) {
                                                      if (auto tracked = self.motion_->get().submit(
                                                              input.source);
                                                          !tracked)
                                                          return tracked;
                                                  }
                                                  auto& drawable = input.drawable;
                                                  if (std::holds_alternative<Drawable::ImagePart>(
                                                          drawable.part))
                                                      std::get<Drawable::ImagePart>(drawable.part)
                                                          .transformation.scale(0.125f);
                                                  self.drawables_.push_back(
                                                      {std::move(drawable), layer});
                                                  return {};
                                              });
        !result)
        return result;
    if (auto result =
            callbacks.register_image_callback("addJsonDrawable",
                                              [&self = *this](Json config,
                                                              std::optional<String> layerName)
                                                  -> std::expected<void, StarException> {
                                                  auto metadata = self.host_.content()
                                                                      .get<ImageMetadataDatabase>();
                                                  if (!metadata)
                                                      return std::unexpected(
                                                          std::move(metadata.error()));
                                                  auto drawable =
                                                      Drawable::create(**metadata, config);
                                                  if (!drawable)
                                                      return std::unexpected(
                                                          std::move(drawable.error()));
                                                  std::optional<EntityRenderLayer> layer;
                                                  if (layerName) {
                                                      auto parsed = parse_render_layer(*layerName);
                                                      if (!parsed)
                                                          return std::unexpected(
                                                              std::move(parsed.error()));
                                                      layer = *parsed;
                                                  }
                                                  if (std::holds_alternative<Drawable::ImagePart>(
                                                          drawable->part))
                                                      std::get<Drawable::ImagePart>(drawable->part)
                                                          .transformation.scale(0.125f);
                                                  if (self.motion_)
                                                      self.motion_->get().submit();
                                                  self.drawables_.push_back(
                                                      {std::move(*drawable), layer});
                                                  return {};
                                              });
        !result)
        return result;
    if (auto result =
            callbacks.register_callback("clearLightSources",
                                        [&self = *this]() { self.lightSources_.clear(); });
        !result)
        return result;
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
                                            self.lightSources_.push_back(
                                                {.position = *position,
                                                 .color = color->to_rgb_f(),
                                                 .type = point->value_or(false) ? LightType::Point
                                                                                : LightType::Spread,
                                                 .pointBeam = beam->value_or(float{}),
                                                 .beamAngle = angle->value_or(float{}),
                                                 .beamAmbience = ambience->value_or(float{})});
                                            return {};
                                        });
        !result)
        return result;
    return host_.add_callbacks("localAnimator", std::move(callbacks));
}

inline List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const&
LuaScriptAnimation::drawables() {
    return drawables_;
}

inline List<LightSource> const& LuaScriptAnimation::light_sources() {
    return lightSources_;
}

inline List<Particle> LuaScriptAnimation::pull_new_particles() {
    return std::exchange(pendingParticles_, {});
}

inline List<std::shared_ptr<AudioInstance>> LuaScriptAnimation::pull_new_audios() {
    prune_finished_audio_();
    return std::exchange(pendingAudios_, {});
}

inline void LuaScriptAnimation::prune_finished_audio_() {
    activeAudio_.filter(
        [](std::shared_ptr<AudioInstance> const& audio) { return !audio->finished(); });
}

inline void LuaScriptAnimation::context_shutdown() {
    for (auto const& audio : activeAudio_)
        audio->set_loops(0);
    activeAudio_.clear();
    pendingParticles_.clear();
    pendingAudios_.clear();
    drawables_.clear();
    lightSources_.clear();
}

// Animation-only contexts do not carry message handlers or persistent storage.
class LuaAnimationScript final : public LuaBaseComponent {
public:
    explicit LuaAnimationScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          animation_(*this) {}
    ~LuaAnimationScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        return world_.uninit();
    }
    unsigned update_delta() const {
        return update_.update_delta();
    }
    float update_dt(float dt) const {
        return update_.update_dt(dt);
    }
    float update_dt() const {
        return update_.update_dt();
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    bool update_ready() const {
        return update_.update_ready();
    }
    template <typename Ret = LuaValue, typename... V>
    [[nodiscard]] std::expected<std::optional<Ret>, StarException> update(V&&... args) {
        return update_.template update<Ret>(std::forward<V>(args)...);
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables() {
        return animation_.drawables();
    }
    List<LightSource> const& light_sources() {
        return animation_.light_sources();
    }
    List<Particle> pull_new_particles() {
        return animation_.pull_new_particles();
    }
    List<std::shared_ptr<AudioInstance>> pull_new_audios() {
        return animation_.pull_new_audios();
    }
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return result;
        if (auto result = update_.context_setup(); !result)
            return result;
        return animation_.context_setup();
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        animation_.context_shutdown();
        auto stopped = update_.context_shutdown();
        return LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                LuaBaseComponent::context_shutdown());
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return callbacks;
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptAnimation animation_;
};

// Deployment scripts combine persistent entity behavior with local animation.
class LuaDeploymentScript final : public LuaBaseComponent {
public:
    explicit LuaDeploymentScript(Root& root)
        : LuaBaseComponent(root),
          world_(*this),
          update_(*this),
          storage_(*this),
          messages_(*this),
          animation_(*this) {
        animation_.motion_ = motion_;
    }
    ~LuaDeploymentScript() override {
        update_.destroy();
    }
    [[nodiscard]] std::expected<void, StarException> init(World& world, EntityOwner owner = {}) {
        motion_.owner = owner;
        return world_.init(world, owner);
    }
    [[nodiscard]] std::expected<void, StarException> uninit() {
        auto result = world_.uninit();
        motion_.owner.reset();
        return result;
    }
    void begin_tick(Vec2F const& position) {
        motion_.tickStart = position;
    }
    void set_update_delta(unsigned delta) {
        update_.set_update_delta(delta);
    }
    [[nodiscard]] std::expected<std::optional<LuaValue>, StarException> update(float dt) {
        motion_.updating = true;
        auto finish = make_scope_exit([&] { motion_.updating = false; });
        return update_.update(update_.update_dt(dt));
    }
    RpcPromise<Json> thread_pass_message(String const& thread, String const& message,
                                         JsonArray const& args) override {
        return update_.thread_pass_message(thread, message, args);
    }
    [[nodiscard]] std::expected<JsonObject, StarException> get_script_storage() const {
        return storage_.get_script_storage();
    }
    [[nodiscard]] std::expected<void, StarException> set_script_storage(JsonObject storage) {
        return storage_.set_script_storage(std::move(storage));
    }
    [[nodiscard]] MessageResponseResult handle_message(String const& message, bool localMessage,
                                                       JsonArray const& args = {}) {
        return messages_.handle_message(message, localMessage, args);
    }
    Vec2F drawable_offset(std::size_t index, float alpha) const {
        return motion_.offset(index, alpha);
    }
    List<std::pair<Drawable, std::optional<EntityRenderLayer>>> const& drawables() {
        return animation_.drawables();
    }
    List<LightSource> const& light_sources() {
        return animation_.light_sources();
    }
    [[nodiscard]] std::expected<void, StarException>
    collect_render_events(RenderCallback& renderCallback, Vec2F const& position);
protected:
    using LuaBaseComponent::set_lua_root;
    [[nodiscard]] std::expected<void, StarException> context_setup() override {
        if (auto result = LuaBaseComponent::context_setup(); !result)
            return result;
        if (auto result = update_.context_setup(); !result)
            return result;
        if (auto result = storage_.context_setup(); !result)
            return result;
        if (auto result = messages_.context_setup(); !result)
            return result;
        return animation_.context_setup();
    }
    [[nodiscard]] std::expected<void, StarException> context_shutdown() override {
        if (dispatch_ == Dispatch::Idle)
            renderEvents_ = {};
        else
            dispatch_ = Dispatch::Retired;
        animation_.context_shutdown();
        auto owner = motion_.owner;
        motion_ = {};
        motion_.owner = owner;
        messages_.context_shutdown();
        auto storage = storage_.read_storage();
        auto stopped = update_.context_shutdown();
        auto shutdown = LuaScriptUpdate::finish_shutdown(std::move(stopped),
                                                         LuaBaseComponent::context_shutdown());
        return storage_.finish_shutdown(std::move(storage), std::move(shutdown));
    }
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_threads_callbacks() override {
        auto callbacks = LuaBaseComponent::make_threads_callbacks();
        if (!callbacks)
            return callbacks;
        if (auto result = update_.add_threads_callbacks(*callbacks); !result)
            return std::unexpected(std::move(result.error()));
        return callbacks;
    }
private:
    struct RenderEvents {
        List<Particle> particles;
        List<std::shared_ptr<AudioInstance>> audios;
        std::size_t nextParticle = 0;
        std::size_t nextAudio = 0;

        bool empty() const {
            return particles.empty() && audios.empty();
        }
    };

    LuaScriptWorld world_;
    LuaScriptUpdate update_;
    LuaScriptStorage storage_;
    LuaScriptMessages messages_;
    DeploymentDrawableMotion motion_;
    LuaScriptAnimation animation_;
    RenderEvents renderEvents_;
    enum class Dispatch { Idle, Collecting, Retired };
    Dispatch dispatch_ = Dispatch::Idle;
};

inline std::expected<void, StarException>
LuaDeploymentScript::collect_render_events(RenderCallback& renderCallback, Vec2F const& position) {
    if (dispatch_ != Dispatch::Idle)
        return {};

    motion_.capture(animation_.drawables(), position);
    auto particleCount = animation_.pendingParticles_.size();
    auto audioCount = animation_.pendingAudios_.size();
    if (!animation_.activeAudio_.empty())
        animation_.prune_finished_audio_();
    if (renderEvents_.empty() && particleCount == 0 && audioCount == 0) {
        return {};
    }

    // A reentrant shutdown defers destruction until the sink releases its particle.
    dispatch_ = Dispatch::Collecting;
    auto& batch = renderEvents_;
    auto finish = make_scope_exit([&] {
        if (dispatch_ == Dispatch::Retired)
            batch = {};
        dispatch_ = Dispatch::Idle;
    });

    auto submit = [&]() -> std::expected<void, StarException> {
        for (; batch.nextParticle < batch.particles.size(); ++batch.nextParticle) {
            // The sink leaves a rejected particle intact for the next attempt.
            auto result =
                renderCallback.add_particle(std::move(batch.particles[batch.nextParticle]));
            if (!result || dispatch_ == Dispatch::Retired)
                return result;
        }
        batch.particles.clear();
        batch.nextParticle = 0;

        while (batch.nextAudio < batch.audios.size()) {
            // Audio is passed by value and may already be playing on failure.
            auto& audio = batch.audios[batch.nextAudio++];
            audio->set_position(position);
            auto result = renderCallback.add_audio(std::move(audio));
            if (!result || dispatch_ == Dispatch::Retired)
                return result;
        }
        batch.audios.clear();
        batch.nextAudio = 0;
        return {};
    };

    // A failed batch precedes all newer work, even across event types.
    if (!batch.empty()) {
        if (auto result = submit(); !result || dispatch_ == Dispatch::Retired)
            return result;
    }

    auto takeAtEntry = []<std::movable Event>(List<Event>& active, List<Event>& pending,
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
    takeAtEntry(batch.particles, animation_.pendingParticles_, particleCount);
    takeAtEntry(batch.audios, animation_.pendingAudios_, audioCount);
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
