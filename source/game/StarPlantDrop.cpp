import std;
import star.asset_path;
import star.assets;
import star.audio;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.directives;
import star.drawable;
import star.entity;
import star.entity_rendering;
import star.entity_rendering_types;
import star.format;
import star.game_types;
import star.image_metadata_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.list;
import star.math_common;
import star.matrix3;
import star.mixer;
import star.movement_controller;
import star.net_compatibility;
import star.particle;
import star.particle_database;
import star.plant;
import star.plant_drop;
import star.poly;
import star.random;
import star.rect;
import star.root;
import star.set;
import star.string;
import star.vector;
import star.world;

namespace Star {

namespace {
// Account for misses as well as emissions, and share the budget between the
// initial break and impact. An unfinished sample sequence resumes next tick.
constexpr std::size_t PARTICLE_SAMPLE_BUDGET = 256;

Vec2F particle_world_position(Vec2F const& local, Vec2F const& origin, float rotation) {
    // Keep the legacy Release grouping when a burst stores its position
    // across ticks. Adding the origin after the completed rotation rounds
    // differently in world coordinates.
#pragma clang fp reassociate(off)
    float const cosine = std::cos(rotation);
    float const sine = std::sin(rotation);
    return {(origin.x() + local.x() * cosine) - local.y() * sine,
            (origin.y() + local.x() * sine) + local.y() * cosine};
}
}  // namespace

PlantDrop::PlantDrop(Root& root) : Entity(root) {}

std::expected<void, StarException> PlantDrop::initialize_net_elements_(Root& root) {
    auto controller = MovementController::create(root);
    if (!controller)
        return std::unexpected(std::move(controller.error()));
    movementController_ = std::move(*controller);
    if (auto added = netGroup_.add_net_element(*movementController_); !added)
        return added;
    return netGroup_.add_net_element(spawnedDrops_);
}

std::expected<std::shared_ptr<PlantDrop>, StarException>
PlantDrop::create(Root& root, List<Plant::PlantPiece> pieces, Vec2F const& position,
                  Vec2F const& strikeVector, String const& description, bool upsideDown,
                  Json stemConfig, Json foliageConfig, Json saplingConfig, bool master,
                  float random) {
    return create_fall_<false>(root, std::as_const(pieces), Vec2F(), position, strikeVector,
                               description, upsideDown, std::move(stemConfig),
                               std::move(foliageConfig), std::move(saplingConfig), master, random);
}

std::expected<std::shared_ptr<PlantDrop>, StarException>
PlantDrop::create_segment_(Root& root, List<Plant::PlantPiece> const& pieces,
                           std::span<std::size_t const> indices, Vec2F const& breakPoint,
                           Vec2F const& position, Vec2F const& strikeVector,
                           String const& description, bool upsideDown, Json stemConfig,
                           Json foliageConfig, Json saplingConfig, bool master, float random) {
    auto segment =
        indices | std::views::transform([&pieces](std::size_t index) -> Plant::PlantPiece const& {
            return pieces[index];
        });
    return create_fall_<true>(root, segment, breakPoint, position, strikeVector, description,
                              upsideDown, std::move(stemConfig), std::move(foliageConfig),
                              std::move(saplingConfig), master, random);
}

template <bool preparedPaths, std::ranges::sized_range Pieces>
requires std::ranges::input_range<Pieces> &&
         std::same_as<std::ranges::range_reference_t<Pieces>, Plant::PlantPiece const&>
std::expected<std::shared_ptr<PlantDrop>, StarException>
PlantDrop::create_fall_(Root& root, Pieces&& pieces, Vec2F const& breakPoint, Vec2F const& position,
                        Vec2F const& strikeVector, String const& description, bool upsideDown,
                        Json stemConfig, Json foliageConfig, Json saplingConfig, bool master,
                        float random) {
    struct MakeShared final : PlantDrop {
        explicit MakeShared(Root& root) : Entity(root), PlantDrop(root) {}
    };
    auto entity = std::make_shared<MakeShared>(root);
    if (auto initialized = entity->initialize_net_elements_(root); !initialized)
        return std::unexpected(std::move(initialized.error()));

    entity->stemConfig_ = stemConfig.is_null() ? Json(JsonObject()) : std::move(stemConfig);
    entity->foliageConfig_ =
        foliageConfig.is_null() ? Json(JsonObject()) : std::move(foliageConfig);
    entity->saplingConfig_ = std::move(saplingConfig);
    entity->master_ = master;
    entity->observedLive_ = true;
    entity->breakPending_ = true;
    entity->spawnedDrops_.set(false);
    entity->description_ = description;
    entity->movementController_->set_position(position);
    if (!upsideDown) {
        entity->rotationRate_ = std::copysign(0.00001f, -strikeVector[0] + random);
        entity->rotationFallThreshold_ = std::numbers::pi / (3 + random);
        entity->rotationCap_ = std::numbers::pi - entity->rotationFallThreshold_;
    }

    auto tileOffset = Vec2I::round(breakPoint);
    RectF stemBounds = RectF::null();
    RectF fullBounds = RectF::null();
    entity->pieces_.reserve(std::ranges::size(pieces));
    for (auto const& piece : pieces) {
        RectF bounds = RectF::null();
        for (auto const& space : piece.spaces) {
            auto min = Vec2F(space - tileOffset);
            bounds.combine(min);
            bounds.combine(min + Vec2F(1, 1));
        }
        if (!bounds.is_null()) {
            fullBounds.combine(bounds);
            if (piece.structuralSegment)
                stemBounds.combine(bounds);
        }
        if constexpr (preparedPaths)
            entity->pieces_.push_back(
                {piece.imagePath, piece.offset - breakPoint, piece.kind, piece.flip});
        else
            entity->pieces_.push_back(
                {AssetPath(piece.image), piece.offset, piece.kind, piece.flip});
    }

    entity->boundingBox_ = fullBounds.is_null() ? RectF(position, position) : fullBounds;
    entity->collisionRect_ = stemBounds.is_null() ? entity->boundingBox_ : stemBounds;
    return entity;
}

std::expected<std::shared_ptr<PlantDrop>, StarException>
PlantDrop::create(Root& root, ByteArray const& netStore, NetCompatibilityRules rules) {
    struct MakeShared final : PlantDrop {
        explicit MakeShared(Root& root) : Entity(root), PlantDrop(root) {}
    };
    auto entity = std::make_shared<MakeShared>(root);
    if (auto initialized = entity->initialize_net_elements_(root); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto initialized = entity->initialize_(netStore, rules); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return entity;
}

std::expected<void, StarException> PlantDrop::initialize_(ByteArray const& netStore,
                                                          NetCompatibilityRules rules) {
    DataStreamReader stream(netStore.span());
    stream.set_stream_compatibility_version(rules);
    if (auto read = stream.read(time_); !read)
        return read;
    if (auto read = stream.read(master_); !read)
        return read;
    if (auto read = stream.read(description_); !read)
        return read;
    if (auto read = stream.read(boundingBox_); !read)
        return read;
    if (auto read = stream.read(collisionRect_); !read)
        return read;
    if (auto read = stream.read(rotationRate_); !read)
        return read;
    auto pieces =
        stream.read_container(pieces_,
                              [](DataStream& stream,
                                 PlantDropPiece& piece) -> std::expected<void, StarException> {
                                  if (auto read = stream.read(piece.image); !read)
                                      return read;
                                  if (auto read = stream.read(piece.offset[0]); !read)
                                      return read;
                                  if (auto read = stream.read(piece.offset[1]); !read)
                                      return read;
                                  if (auto read = stream.read(piece.flip); !read)
                                      return read;
                                  return stream.read(piece.kind);
                              });
    if (!pieces)
        return pieces;
    if (auto read = stream.read(stemConfig_); !read)
        return read;
    if (auto read = stream.read(foliageConfig_); !read)
        return read;
    return stream.read(saplingConfig_);
}

std::expected<ByteArray, StarException> PlantDrop::net_store(NetCompatibilityRules) {
    DataStreamBuffer stream;
    if (auto written = stream.write(time_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(master_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(description_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(boundingBox_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(collisionRect_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(rotationRate_); !written)
        return std::unexpected(std::move(written.error()));
    auto pieces =
        stream.write_container(pieces_,
                               [](DataStream& stream, PlantDropPiece const& piece)
                                   -> std::expected<void, StarException> {
                                   if (auto written = stream.write(piece.image); !written)
                                       return written;
                                   if (auto written = stream.write(piece.offset[0]); !written)
                                       return written;
                                   if (auto written = stream.write(piece.offset[1]); !written)
                                       return written;
                                   if (auto written = stream.write(piece.flip); !written)
                                       return written;
                                   return stream.write(piece.kind);
                               });
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (auto written = stream.write(stemConfig_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(foliageConfig_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = stream.write(saplingConfig_); !written)
        return std::unexpected(std::move(written.error()));
    return stream.take_data();
}

EntityType PlantDrop::entity_type() const {
    return EntityType::PlantDrop;
}

void PlantDrop::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    Plant::describe_definition_(detail, definition_, saplingConfig_);
    if (detail.configPath.empty() && !pieces_.empty())
        add_entity_image(detail, root(), pieces_.front().image.basePath);
}

std::expected<void, StarException> PlantDrop::init(World& world, EntityId entityId,
                                                   EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return initialized;
    movementController_->init(world);

    MovementParameters parameters;
    parameters.collisionPoly =
        PolyF(RectF::with_center(collisionRect_.center(), collisionRect_.size() / 2.0f));
    parameters.ignorePlatformCollision = true;
    parameters.gravityMultiplier = 0.2f;
    parameters.physicsEffectCategories = StringSet({"plantdrop"});
    return movementController_->apply_parameters(parameters);
}

std::expected<void, StarException> PlantDrop::uninit() {
    if (auto uninitialized = Entity::uninit(); !uninitialized)
        return uninitialized;
    movementController_->uninit();
    return {};
}

std::expected<String, StarException> PlantDrop::description() const {
    return description_;
}

Vec2F PlantDrop::position() const {
    return movementController_->position();
}

RectF PlantDrop::meta_bound_box() const {
    return boundingBox_;
}

RectF PlantDrop::collision_rect_(float rotation) const {
    PolyF shape(collisionRect_);
    shape.rotate(rotation);
    return shape.bounding_box();
}

std::optional<std::reference_wrapper<Json const>>
PlantDrop::piece_config_(Plant::PlantPieceKind kind) const {
    switch (kind) {
        case Plant::PlantPieceKind::Stem:
            return std::cref(stemConfig_);
        case Plant::PlantPieceKind::Foliage:
            return std::cref(foliageConfig_);
        default:
            return std::nullopt;
    }
}

std::expected<void, StarException> PlantDrop::deliver_items_(World& world, ItemDelivery& delivery) {
    std::shared_ptr<ImageMetadataDatabase const> metadata;
    for (; delivery.pieceIndex < pieces_.size(); ++delivery.pieceIndex) {
        auto const& piece = pieces_[delivery.pieceIndex];
        if (!delivery.items) {
            if (!delivery.selection) {
                auto config = piece_config_(piece.kind);
                if (!config)
                    continue;
                auto drops = config->get().find("drops");
                if (!drops)
                    return std::unexpected(std::move(drops.error()));
                if (!*drops || (*drops)->get().is_null())
                    continue;
                auto options = (*drops)->get().array_ptr();
                if (!options)
                    return std::unexpected(std::move(options.error()));
                if ((*options)->empty())
                    continue;
                auto selected = root().random().sample_ref(**options);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                delivery.selection = selected->get();
            }
            auto items = delivery.selection->array_ptr();
            if (!items)
                return std::unexpected(std::move(items.error()));
            delivery.items = std::move(*items);
            delivery.selection.reset();
        }

        for (; delivery.itemIndex < delivery.items->size(); ++delivery.itemIndex) {
            if (!delivery.pendingItem) {
                auto const& item = (*delivery.items)[delivery.itemIndex];
                auto name = item.get<String>("item");
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto count = item.get<std::int64_t>("count", 1);
                if (!count)
                    return std::unexpected(std::move(count.error()));
                if (*count < 0)
                    return std::unexpected(PlantException("Plant drop count must not be negative"));
                bool sapling = *name == "sapling";
                auto descriptor =
                    ItemDescriptor::create(std::move(*name), static_cast<std::uint64_t>(*count),
                                           sapling ? saplingConfig_ : Json());
                if (!descriptor)
                    return std::unexpected(std::move(descriptor.error()));

                if (!delivery.center) {
                    if (!metadata) {
                        auto loaded = root().content().get<ImageMetadataDatabase>();
                        if (!loaded)
                            return std::unexpected(std::move(loaded.error()));
                        metadata = std::move(*loaded);
                    }
                    auto size = metadata->image_size(piece.image);
                    if (!size)
                        return std::unexpected(std::move(size.error()));
                    delivery.center =
                        (piece.offset + Vec2F(*size) * .5f / TILE_PIXELS).rotate(delivery.rotation);
                }
                if (!delivery.position) {
                    auto x = root().random().uniform_float(-0.2f, 0.2f);
                    if (!x)
                        return std::unexpected(std::move(x.error()));
                    auto y = root().random().uniform_float(-0.2f, 0.2f);
                    if (!y)
                        return std::unexpected(std::move(y.error()));
                    delivery.position = delivery.origin + (*delivery.center + Vec2F(*x, *y));
                }
                auto drop =
                    ItemDrop::create_randomized_drop(root(), *descriptor, *delivery.position);
                if (!drop)
                    return std::unexpected(std::move(drop.error()));
                delivery.pendingItem = std::move(*drop);
            }
            if (delivery.pendingItem) {
                if (auto published = world.add_entity(delivery.pendingItem); !published)
                    return published;
                delivery.pendingItem.reset();
            }
            delivery.position.reset();
        }
        delivery.center.reset();
        delivery.items.reset();
        delivery.itemIndex = 0;
    }
    return {};
}

void PlantDrop::observe_replica_effects_() {
    if (observedLive_ || hitFinished_)
        return;
    if (spawnedDrops_.get()) {
        // The initial snapshot already acknowledges impact. Late joiners see
        // neither the original break nor the completed impact.
        hitFinished_ = true;
    } else {
        observedLive_ = true;
        breakPending_ = true;
    }
}

std::expected<void, StarException> PlantDrop::update(float dt, std::uint64_t) {
    auto& controller = *movementController_;
    auto const tickEpoch = presentation_epoch();
    auto const initialRotation = controller.rotation();
    time_ -= dt;
    controller.set_timestep(dt);
    if (!is_master()) {
        if (auto advanced = netGroup_.tick_net_interpolation(dt); !advanced)
            return advanced;
        observe_replica_effects_();
        if (auto ticked = controller.tick_slave(dt); !ticked)
            return ticked;
        presentationRotation_.advance(tickEpoch, initialRotation, controller.rotation());
        return {};
    }

    auto owner = world();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    auto& world = owner->get();
    if (!itemDelivery_) {
        auto gravity = world.gravity(position());
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
        auto acceleration = 0.01f * *gravity * std::copysign(1.0f, rotationRate_) * dt;
        auto rotation = std::abs(controller.rotation());
        if (rotation > rotationCap_)
            rotationRate_ -= acceleration;
        else if (rotation < rotationFallThreshold_)
            rotationRate_ += acceleration;

        presentationRotationTravel_ = rotationRate_ * dt;
        controller.rotate(rotationRate_);
        if (time_ > 0) {
            bool gravityEnabled = std::fabs(controller.rotation()) >= rotationFallThreshold_;
            if (controller.parameters().gravityEnabled != gravityEnabled) {
                MovementParameters parameters;
                parameters.gravityEnabled = gravityEnabled;
                if (auto applied = controller.apply_parameters(parameters); !applied)
                    return applied;
            }
            if (auto ticked = controller.tick_master(dt); !ticked)
                return ticked;
            if (controller.on_ground())
                time_ = 0;
        }
        presentationRotation_.advance(tickEpoch, initialRotation, controller.rotation());
        if (spawnedDrops_.get())
            return {};
        if (time_ > 0) {
            // This is the post-movement position; its gravity may differ from the
            // pre-movement gravity used to accelerate the falling spin.
            auto gravityAtImpact = world.gravity(position());
            if (!gravityAtImpact)
                return std::unexpected(std::move(gravityAtImpact.error()));
            if (*gravityAtImpact != 0)
                return {};
        }
        ItemDelivery delivery{position(), controller.rotation()};
        if (auto delivered = deliver_items_(world, delivery); !delivered) {
            itemDelivery_ = std::make_unique<ItemDelivery>(std::move(delivery));
            return delivered;
        }
    } else {
        presentationRotationTravel_ = 0.0f;
        presentationRotation_.advance(tickEpoch, initialRotation, controller.rotation());
        if (auto delivered = deliver_items_(world, *itemDelivery_); !delivered)
            return delivered;
        itemDelivery_.reset();
    }
    spawnedDrops_.set(true);
    return {};
}

std::expected<PlantDrop::ParticleBurst, StarException>
PlantDrop::prepare_particles_(PlantDropPiece const& piece, Json const& config, String const& mode) {
    ParticleBurst particles;
    auto particleConfig = config.get("particles", JsonObject()).and_then([&](Json const& effects) {
        return effects.get(mode, JsonObject());
    });
    if (!particleConfig)
        return std::unexpected(std::move(particleConfig.error()));
    auto options = particleConfig->find("options");
    if (!options)
        return std::unexpected(std::move(options.error()));
    if (!*options || (*options)->get().is_null())
        return particles;
    auto array = (*options)->get().array_ptr();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if ((*array)->empty())
        return particles;

    auto density = particleConfig->get<float>("density", 1);
    if (!density)
        return std::unexpected(std::move(density.error()));
    if (!is_finite(*density) || *density <= 0)
        return std::unexpected(
            PlantException("Plant drop particle density divisor must be positive and finite"));
    auto metadata = root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto size = (*metadata)->image_size(piece.image);
    if (!size)
        return std::unexpected(std::move(size.error()));
    particles.imageSize = Vec2F(*size) / TILE_PIXELS;
    float count = (particles.imageSize.x() * particles.imageSize.y()) / *density;
    double roundedCount = std::ceil(static_cast<double>(count));
    if (!is_finite(count) || roundedCount > std::numeric_limits<std::uint32_t>::max())
        return std::unexpected(PlantException("Plant drop particle count is out of range"));
    if (roundedCount == 0)
        return particles;

    auto spaces = (*metadata)->image_spaces(piece.image, piece.offset * TILE_PIXELS,
                                            Plant::PLANT_SCAN_THRESHOLD, piece.flip);
    if (!spaces)
        return std::unexpected(std::move(spaces.error()));
    if (spaces->empty())
        return particles;
    auto hueShift = config.get<float>("hueshift", 0);
    if (!hueShift)
        return std::unexpected(std::move(hueShift.error()));
    if (!is_finite(*hueShift))
        return std::unexpected(PlantException("Plant drop particle hue shift must be finite"));
    particles.remaining = static_cast<std::uint32_t>(roundedCount);
    particles.options = std::move(*array);
    particles.spaces = Set<Vec2I>::from(std::move(*spaces));
    particles.hueShift = *hueShift / 360.0f;
    return particles;
}

std::expected<void, StarException> PlantDrop::submit_particles_(RenderCallback& callback,
                                                                RenderBurst const& burst,
                                                                PlantDropPiece const& piece,
                                                                ParticleBurst& particles,
                                                                std::size_t& budget) {
    std::shared_ptr<ParticleDatabase const> database;
    while (particles.remaining != 0) {
        if (!particles.pendingParticle) {
            if (!particles.sampledPosition) {
                if (budget == 0)
                    break;
                --budget;
                auto x = root().random().normal_float(particles.imageSize.x() / 8.0f, 0);
                if (!x)
                    return std::unexpected(std::move(x.error()));
                auto y = root().random().normal_float(particles.imageSize.y() / 8.0f, 0);
                if (!y)
                    return std::unexpected(std::move(y.error()));
                Vec2F position = piece.offset + particles.imageSize / 2.0f + Vec2F(*x, *y);
                Vec2F tile = position.floor();
                auto representable = [](float coord) {
                    return is_finite(coord) &&
                           static_cast<double>(coord) >= std::numeric_limits<int>::min() &&
                           static_cast<double>(coord) <= std::numeric_limits<int>::max();
                };
                if (!representable(tile.x()) || !representable(tile.y()) ||
                    !particles.spaces.contains(Vec2I(tile)))
                    continue;
                particles.sampledPosition =
                    particle_world_position(position, burst.origin, burst.rotation);
            }
            if (!particles.sampledConfig) {
                auto selected = root().random().sample_ref(*particles.options);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                particles.sampledConfig = selected->get();
            }
            if (!database) {
                auto loaded = root().content().get<ParticleDatabase>();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                database = std::move(*loaded);
            }
            auto particle = database->particle(*particles.sampledConfig);
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            particle->color.hue_shift(particles.hueShift);
            for (Directives const& directives : piece.image.directives.list())
                particle->directives.append(directives);
            particle->position = *particles.sampledPosition;
            particles.pendingParticle = std::move(*particle);
        }
        if (auto added = callback.add_particle(std::move(*particles.pendingParticle)); !added)
            return added;
        particles.pendingParticle.reset();
        particles.sampledPosition.reset();
        particles.sampledConfig.reset();
        --particles.remaining;
    }
    return {};
}

std::expected<bool, StarException> PlantDrop::submit_render_burst_(RenderCallback& callback,
                                                                   RenderBurst& burst,
                                                                   String const& mode,
                                                                   std::size_t& budget) {
    for (; burst.soundIndex < 2; ++burst.soundIndex) {
        if (!burst.pendingAudio) {
            if (!burst.selectedSound) {
                auto const& config = burst.soundIndex == 0 ? stemConfig_ : foliageConfig_;
                auto sounds = config.get("sounds", JsonObject());
                if (!sounds)
                    return std::unexpected(std::move(sounds.error()));
                auto options = sounds->find(mode);
                if (!options)
                    return std::unexpected(std::move(options.error()));
                if (!*options || (*options)->get().is_null())
                    continue;
                auto array = (*options)->get().array_ptr();
                if (!array)
                    return std::unexpected(std::move(array.error()));
                if ((*array)->empty())
                    continue;
                auto selected = root().random().sample_ref(**array);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                burst.selectedSound = selected->get();
            }
            auto file = burst.selectedSound->get<String>("file");
            if (!file)
                return std::unexpected(std::move(file.error()));
            auto volume = burst.selectedSound->get<float>("volume", 1.0f);
            if (!volume)
                return std::unexpected(std::move(volume.error()));
            auto assets = root().assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto audio = (*assets)->audio(*file);
            if (!audio)
                return std::unexpected(std::move(audio.error()));
            auto instance = AudioInstance::create(**audio);
            if (!instance)
                return std::unexpected(std::move(instance.error()));
            (*instance)->set_position(collision_rect_(burst.rotation).center() + burst.origin);
            (*instance)->set_volume(*volume);
            burst.pendingAudio = std::move(*instance);
        }
        if (auto added = callback.add_audio(burst.pendingAudio); !added)
            return std::unexpected(std::move(added.error()));
        burst.pendingAudio.reset();
        burst.selectedSound.reset();
    }

    for (; burst.pieceIndex < pieces_.size(); ++burst.pieceIndex) {
        auto const& piece = pieces_[burst.pieceIndex];
        if (!burst.particles) {
            auto config = piece_config_(piece.kind);
            if (!config)
                continue;
            auto prepared = prepare_particles_(piece, config->get(), mode);
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
            burst.particles = std::move(*prepared);
        }
        if (auto submitted = submit_particles_(callback, burst, piece, *burst.particles, budget);
            !submitted)
            return std::unexpected(std::move(submitted.error()));
        if (burst.particles->remaining != 0)
            return false;
        burst.particles.reset();
    }
    return true;
}

std::uint64_t PlantDrop::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

bool PlantDrop::has_pending_render_events() const {
    return breakPending_ || (spawnedDrops_.get() && !hitFinished_);
}

std::expected<void, StarException> PlantDrop::collect_render_events(RenderCallback& callback) {
    observe_replica_effects_();
    if (spawnedDrops_.get() && !hitFinished_ && !impactPose_)
        impactPose_.emplace(position(), movementController_->rotation());
    std::size_t budget = PARTICLE_SAMPLE_BUDGET;
    auto submit = [&](Vec2F origin, float rotation, std::size_t soundIndex, String const& mode) {
        if (renderBurst_) {
            auto completed = submit_render_burst_(callback, *renderBurst_, mode, budget);
            if (completed && *completed)
                renderBurst_.reset();
            return completed;
        }
        RenderBurst burst{origin, rotation, soundIndex};
        auto completed = submit_render_burst_(callback, burst, mode, budget);
        if (!completed || !*completed)
            renderBurst_ = std::make_unique<RenderBurst>(std::move(burst));
        return completed;
    };
    if (breakPending_) {
        auto completed =
            submit(position(), movementController_->rotation(), master_ ? 0u : 2u, "breakTree");
        if (!completed)
            return std::unexpected(std::move(completed.error()));
        if (!*completed)
            return {};
        breakPending_ = false;
    }
    if (impactPose_) {
        auto completed = submit(impactPose_->first, impactPose_->second, 0, "hitGround");
        if (!completed)
            return std::unexpected(std::move(completed.error()));
        if (*completed) {
            hitFinished_ = true;
            impactPose_.reset();
        }
    }
    return {};
}

std::expected<void, StarException> PlantDrop::render(RenderCallback& callback) {
    AssetRenderScope rendering(entity_render_context(*this, RENDER_LAYER_PLANT_DROP));
    if (time_ <= 0 || spawnedDrops_.get() || pieces_.empty())
        return {};
    float alpha = callback.presentation().interpolation();
    float rotation = movementController_->rotation();
    if (alpha != 1.0f && presentationRotation_.epoch == presentation_epoch())
        rotation = is_master() ? presentationRotation_.sample(alpha, presentationRotationTravel_)
                               : presentationRotation_.sample(alpha);
    Vec2F origin = position();
    auto baseTransform = Mat3F::scaling(1.0f / TILE_PIXELS);
    for (auto const& piece : pieces_) {
        Drawable drawable;
        drawable.part = Drawable::ImagePart{piece.image, baseTransform};
        drawable.position = piece.offset;
        if (piece.flip)
            drawable.scale(Vec2F(-1, 1));
        drawable.rotate(rotation);
        drawable.translate(origin);
        if (auto submitted = callback.add_drawable(std::move(drawable), RENDER_LAYER_PLANT_DROP);
            !submitted)
            return submitted;
    }
    return {};
}

MovementController& PlantDrop::movement_controller() {
    return *movementController_;
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
PlantDrop::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
PlantDrop::snapshot_net_state(NetCompatibilityRules rules) const {
    return netGroup_.snapshot_net_state(rules);
}

std::expected<void, StarException> PlantDrop::read_net_state(ByteArray const& data,
                                                             float interpolationTime,
                                                             NetCompatibilityRules rules) {
    if (auto read = netGroup_.read_net_state(data, interpolationTime, rules); !read)
        return read;
    observe_replica_effects_();
    return {};
}

std::expected<void, StarException> PlantDrop::enable_interpolation(float extrapolationHint) {
    return netGroup_.enable_net_interpolation(extrapolationHint);
}

std::expected<void, StarException> PlantDrop::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<bool, StarException> PlantDrop::should_destroy() const {
    // Servers never collect presentation events; their destruction gate is
    // authoritative item publication, not local sound or particle delivery.
    return time_ <= 0.0f && spawnedDrops_.get();
}

}  // namespace Star
