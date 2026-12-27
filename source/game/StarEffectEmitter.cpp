import std;
import star.data_stream_extra;
import star.effect_emitter;
import star.effect_source_database;
import star.entity_rendering;
import star.format;
import star.fault_isolation;
import star.event_isolation;
import star.logging;
import star.map;
import star.game_types;
import star.json;
import star.json_extra;
import star.particle;
import star.particle_database;
import star.root;
import star.set;
import star.string;
import star.vector;

namespace Star {

struct EffectEmitter::RunningSource {
    using Key = std::pair<String, EffectSourceDatabase::CanonicalKind>;
    Key key;
    // A rejected definition occupies its key until the request goes away.
    std::unique_ptr<EffectSource> source;
    bool waitingForPosition = false;
};

// Keep this on the stack on the normal path. Only a failed batch needs to
// outlive collection. Its source cannot expire until its final stage is acknowledged.
struct EffectEmitter::PendingEvents {
    EffectSource& source;
    EffectSource::Stages stages;
    Vec2F position;
    Vec2F baseVelocity;
    Direction direction;
    std::array<std::span<String const>, 3> definitions{};
    std::size_t selectedStages = 0;
    std::optional<std::size_t> choice{};
    std::size_t particleStage = 0;
    std::size_t particleIndex = 0;
    std::optional<Particle> rejectedParticle{};
    EffectSource::SoundBatch audio{};
    std::size_t audioIndex = 0;

    std::expected<void, StarException> submit(Root& root, RenderCallback& sink,
                                              std::shared_ptr<ParticleDatabase const>& database) {
        // Select every enabled particle stage before drawing any variance, just as
        // in the original emission order. These spans borrow immutable decoded options.
        for (; selectedStages < stages.size(); ++selectedStages) {
            if (stages[selectedStages]) {
                auto selected = source.select_particles_(selectedStages, choice, true);
                if (selected)
                    definitions[selectedStages] = *selected;
                else if (auto skipped = recover_event_error(root.logger(), "Skipping particle stage",
                                                            std::move(selected.error()));
                         !skipped)
                    return skipped;
                choice.reset();
            }
        }
        for (; particleStage < stages.size(); ++particleStage) {
            auto names = definitions[particleStage];
            for (; particleIndex < names.size(); ++particleIndex) {
                if (rejectedParticle) {
                    auto added = sink.add_particle(std::move(*rejectedParticle));
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                    rejectedParticle.reset();
                } else {
                    if (!database) {
                        auto loaded = root.content().get<ParticleDatabase>();
                        if (!loaded)
                            return std::unexpected(std::move(loaded.error()));
                        database = std::move(*loaded);
                    }
                    auto config = database->config(names[particleIndex]);
                    if (!config) {
                        if (auto skipped = recover_event_error(root.logger(), "Skipping effect particle",
                                                               std::move(config.error()));
                            !skipped)
                            return skipped;
                        continue;
                    }
                    auto particle = (*config)->instance();
                    if (direction == Direction::Left) {
                        particle.flip = true;
                        particle.position[0] = -particle.position[0];
                        particle.velocity[0] = -particle.velocity[0];
                        particle.finalVelocity[0] = -particle.finalVelocity[0];
                    }
                    particle.velocity += baseVelocity;
                    particle.finalVelocity += baseVelocity;
                    particle.position += position;
                    auto added = sink.add_particle(std::move(particle));
                    if (!added) {
                        rejectedParticle.emplace(std::move(particle));
                        return std::unexpected(std::move(added.error()));
                    }
                }
            }
            particleIndex = 0;
        }
        auto prepared = source.prepare_sounds_(stages, audio, position);
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        for (; audioIndex < audio.sounds.size(); ++audioIndex) {
            auto added = sink.add_audio(audio.sounds[audioIndex]);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        source.finish_stages_(stages);
        return {};
    }
};

EffectEmitter::EffectEmitter(ConstructionKey, Root& root) : root_(root) {}
EffectEmitter::~EffectEmitter() = default;

std::expected<std::shared_ptr<EffectEmitter>, StarException> EffectEmitter::create(Root& root) {
    auto emitter = std::make_shared<EffectEmitter>(ConstructionKey{}, root);
    auto registered = emitter->add_net_element(emitter->activeSources_);
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return emitter;
}

void EffectEmitter::add_effect_sources(String const& position, StringSet const& effectSources) {
    for (auto const& name : effectSources)
        newSources_.emplace(position, name);
}

void EffectEmitter::set_source_position(String name, Vec2F const& position) {
    positions_[std::move(name)] = position;
}

void EffectEmitter::set_direction(Direction direction) {
    direction_ = direction;
}

void EffectEmitter::set_base_velocity(Vec2F const& velocity) {
    baseVelocity_ = velocity;
}

std::expected<void, StarException> EffectEmitter::tick(float dt, EntityMode mode) {
    if (!collectsEvents_ && newSources_.empty() && activeSources_.get().empty())
        return {};
    if (mode == EntityMode::Master) {
        if (activeSources_.get() != newSources_)
            activeSources_.push(std::move(newSources_));
        newSources_.clear();
    } else if (!newSources_.empty()) {
        return std::unexpected(
            StarException("EffectEmitters can only be added to the master entity."));
    }
    if (!collectsEvents_)
        return {};

    if (activeSources_.pull_updated())
        reconcile_ = true;
    bool expired = false;
    for (auto const& running : sources_) {
        if (!running.source)
            continue;
        if (running.source->expired())
            expired = true;
        else
            running.source->tick(dt);
    }
    if (expired) {
        sources_.erase(std::remove_if(sources_.begin(), sources_.end(),
                                      [](RunningSource const& running) {
                                          return running.source && running.source->expired();
                                      }),
                       sources_.end());
        reconcile_ = true;
    }
    if (reconcile_) {
        auto reconciled = reconcile_sources_();
        if (!reconciled)
            return reconciled;
        reconcile_ = false;
    }
    return {};
}

std::expected<void, StarException> EffectEmitter::reconcile_sources_() {
    std::map<RunningSource::Key, bool> requested;
    struct Request {
        decltype(requested)::iterator entry;
        String const& spelling;
    };
    std::vector<Request> ordered;
    ordered.reserve(activeSources_.get().size());
    for (auto const& [position, name] : activeSources_.get()) {
        auto kind = EffectSourceDatabase::canonical_kind_(name);
        if (!kind)
            return std::unexpected(std::move(kind.error()));
        auto [entry, inserted] =
            requested.try_emplace(RunningSource::Key{position, std::move(*kind)}, false);
        if (inserted)
            ordered.push_back({entry, name});
    }
    std::erase_if(sources_, [&](RunningSource const& running) {
        auto wanted = requested.find(running.key);
        if (wanted != requested.end()) {
            wanted->second = true;
        } else {
            // An unpositioned source has never submitted a batch and cannot
            // drain a stop stage. Other sources must finish pending delivery.
            if (!running.source || running.waitingForPosition)
                return true;
            running.source->stop();
        }
        return false;
    });
    std::shared_ptr<EffectSourceDatabase const> database;
    // Visit raw keys in wire order, but match only (exact position, canonical kind).
    for (auto const& request : ordered) {
        auto const& [key, running] = *request.entry;
        if (running)
            continue;
        if (!database) {
            auto loaded = root_.content().get<EffectSourceDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }
        auto source = database->create_source_(key.second, request.spelling, key.first);
        if (!source) {
            if (!recoverable_content_error<MapException>(source.error()))
                return std::unexpected(std::move(source.error()));
            if (auto logged = root_.logger().warn_exception(
                    "Skipping effect source", source.error().with_context(Star::format(
                                                  "Effect '{}' at '{}'", request.spelling, key.first)));
                !logged)
                return logged;
        }
        auto entry = requested.extract(request.entry);
        sources_.push_back({std::move(entry.key()), source ? std::move(*source) : nullptr});
    }
    return {};
}

void EffectEmitter::reset() {
    pendingEvents_.reset();
    reconcile_ = true;
    sources_.clear();
    newSources_.clear();
    activeSources_.set({});
}

std::expected<void, StarException>
EffectEmitter::collect_render_events(RenderCallback& renderCallback) {
    collectsEvents_ = true;
    std::shared_ptr<ParticleDatabase const> database;
    if (pendingEvents_) {
        auto submitted = pendingEvents_->submit(root_, renderCallback, database);
        if (!submitted)
            return submitted;
        pendingEvents_.reset();
    }
    for (auto& running : sources_) {
        auto const& source = running.source;
        if (!source || !source->has_pending_events())
            continue;
        auto const& location = source->effect_spawn_location();
        auto position = positions_.find_ref(location);
        if (!position) {
            if (!running.waitingForPosition) {
                if (auto logged = root_.logger().warn(
                        "Deferring effect source at missing position '{}'", location);
                    !logged)
                    return logged;
                running.waitingForPosition = true;
                // The request may already have ended before this first collection.
                if (source->stop_)
                    reconcile_ = true;
            }
            continue;
        }
        running.waitingForPosition = false;
        PendingEvents batch{*source, source->take_stages_(), position->get(), baseVelocity_,
                            direction_};
        auto submitted = batch.submit(root_, renderCallback, database);
        if (!submitted) {
            pendingEvents_ = std::make_unique<PendingEvents>(std::move(batch));
            return submitted;
        }
    }
    return {};
}

std::expected<Json, StarException> EffectEmitter::to_json() const {
    auto sources =
        json_from_set<Set<RequestedSource>>(activeSources_.get(), [](RequestedSource const& entry) {
            return JsonObject{{"position", entry.first}, {"source", entry.second}};
        });
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    return JsonObject{{"activeSources", std::move(*sources)}};
}

std::expected<void, StarException> EffectEmitter::from_json(Json const& diskStore) {
    auto config = diskStore.get("activeSources");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto sources =
        json_to_set<Set<RequestedSource>>(*config,
                                          [](Json const& value)
                                              -> std::expected<RequestedSource, StarException> {
                                              auto position = value.get<String>("position");
                                              if (!position)
                                                  return std::unexpected(
                                                      std::move(position.error()));
                                              auto source = value.get<String>("source");
                                              if (!source)
                                                  return std::unexpected(std::move(source.error()));
                                              return std::pair{std::move(*position),
                                                               std::move(*source)};
                                          });
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    activeSources_.set(std::move(*sources));
    return {};
}

}  // namespace Star
