import star.json_extra;
import star.json;
import star.random;
import star.casting;
import star.game_types;
import star.vector;
import star.rect;
import star.bi_map;
import star.data_stream;
import star.list;
import star.set;
import star.color;
import star.string;
import star.directives;
import star.data_stream_extra;
import star.lua;
import star.logging;
import std;
import star.format;
import star.optional;
import star.algorithm;

import star.lua_root;

import star.lua_components;
import star.world_geometry;
import star.entity;
import star.world;
import star.movement_controller;

import star.game_timers;
import star.item;
import star.item_descriptor;
import star.item_database;
import star.item_drop;
import star.assets;
import star.root;
import star.image_metadata_database;
import star.drawable;
import star.entity_rendering_types;
import star.light_source;
import star.entity_rendering;
import star.player;

import star.material_item;
import star.config_lua_bindings;
import star.entity_lua_bindings;
import star.item_lua_bindings;
import star.movement_controller_lua_bindings;
import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.line;
import star.math_common;
namespace Star {

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::create_randomized_drop(Root& rootContext, std::shared_ptr<Item> const& item,
                                 Vec2F const& position, bool eternal) {
    if (!item)
        return std::shared_ptr<ItemDrop>();
    auto drop = create(rootContext, item);
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    auto distance = (*drop)->config_.get_float("randomizedDistance");
    if (!distance)
        return std::unexpected(std::move(distance.error()));
    auto offset =
        Vec2F(*distance, 0).rotate(std::numbers::pi * 2.0 * rootContext.random().uniform_float());
    offset[1] = std::fabs(offset[1]);
    (*drop)->set_position(position + offset / TILE_PIXELS);
    auto speed = (*drop)->config_.get_float("randomizedSpeed");
    if (!speed)
        return std::unexpected(std::move(speed.error()));
    (*drop)->set_velocity(offset * *speed);
    (*drop)->set_eternal(eternal);
    return drop;
}

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::create_randomized_drop(Root& rootContext, ItemDescriptor const& descriptor,
                                 Vec2F const& position, bool eternal) {
    if (descriptor.is_empty())
        return std::shared_ptr<ItemDrop>();
    auto database = rootContext.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(descriptor);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return create_randomized_drop(rootContext, *item, position, eternal);
}

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::throw_drop(Root& rootContext, std::shared_ptr<Item> const& item, Vec2F const& position,
                     Vec2F const& velocity, Vec2F const& direction, bool eternal) {
    if (!item)
        return std::shared_ptr<ItemDrop>();
    auto drop = create(rootContext, item);
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    (*drop)->set_position(position);
    if (direction != Vec2F()) {
        auto speed = (*drop)->config_.get_float("throwSpeed");
        if (!speed)
            return std::unexpected(std::move(speed.error()));
        (*drop)->set_velocity(velocity + vnorm(direction) * *speed);
    }
    (*drop)->set_eternal(eternal);
    auto intangibleTime = (*drop)->config_.get_float("throwIntangibleTime");
    if (!intangibleTime)
        return std::unexpected(std::move(intangibleTime.error()));
    (*drop)->set_intangible_time(*intangibleTime);
    return drop;
}

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::throw_drop(Root& rootContext, ItemDescriptor const& descriptor, Vec2F const& position,
                     Vec2F const& velocity, Vec2F const& direction, bool eternal) {
    if (descriptor.is_empty())
        return std::shared_ptr<ItemDrop>();
    auto database = rootContext.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(descriptor);
    if (!item)
        return std::unexpected(std::move(item.error()));
    return throw_drop(rootContext, *item, position, velocity, direction, eternal);
}

std::expected<void, StarException> ItemDrop::initialize_item_(std::shared_ptr<Item> item) {
    if (!item)
        return std::unexpected(ItemException("Cannot construct an item drop without an item"));
    auto parameters = item->instance_value_of_type("itemDrop", Json::Type::Object, JsonObject{});
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    item_ = std::move(item);
    parameters_ = std::move(*parameters);
    itemDescriptor_.set(item_->descriptor());
    auto modeName =
        config_value("clientEntityMode", "ClientSlaveOnly").and_then([](Json const& value) {
            return value.to_string();
        });
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    if (!CLIENT_ENTITY_MODE_NAMES)
        return std::unexpected(CLIENT_ENTITY_MODE_NAMES.error());
    auto mode = CLIENT_ENTITY_MODE_NAMES->get_left(*modeName);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    clientEntityMode_ = mode->get();
    return {};
}

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::create(Root& rootContext, std::shared_ptr<Item> item) {
    auto drop = std::make_shared<ItemDrop>(ConstructionKey{}, rootContext);
    if (auto initialized = drop->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto initialized = drop->initialize_item_(std::move(item)); !initialized)
        return std::unexpected(std::move(initialized.error()));
    drop->owningEntity_.set(NULL_ENTITY_ID);
    drop->mode_.set(Mode::Available);
    return drop;
}

std::expected<std::shared_ptr<ItemDrop>, StarException> ItemDrop::create(Root& rootContext,
                                                                         Json const& store) {
    auto drop = std::make_shared<ItemDrop>(ConstructionKey{}, rootContext);
    if (auto initialized = drop->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    auto database = rootContext.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto itemStore = store.get("item");
    if (!itemStore)
        return std::unexpected(std::move(itemStore.error()));
    auto item = (*database)->disk_load(*itemStore);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (auto initialized = drop->initialize_item_(std::move(*item)); !initialized)
        return std::unexpected(std::move(initialized.error()));
    auto position =
        store.get("position").and_then([](Json const& value) { return json_to_vec2f(value); });
    if (!position)
        return std::unexpected(std::move(position.error()));
    drop->movementController_->set_position(*position);
    auto modeName = store.get_string("mode");
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    if (!MODE_NAMES)
        return std::unexpected(MODE_NAMES.error());
    auto mode = MODE_NAMES->get_left(*modeName);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    drop->mode_.set(mode->get());
    auto eternal = store.get_bool("eternal");
    if (!eternal)
        return std::unexpected(std::move(eternal.error()));
    drop->eternal_ = *eternal;
    auto age = store.get("dropAge").and_then(EpochTimer::from_json);
    if (!age)
        return std::unexpected(std::move(age.error()));
    drop->dropAge_ = *age;
    auto aging = store.get("ageItemsTimer").and_then(EpochTimer::from_json);
    if (!aging)
        return std::unexpected(std::move(aging.error()));
    drop->ageItemsTimer_ = *aging;
    drop->owningEntity_.set(NULL_ENTITY_ID);
    return drop;
}

std::expected<std::shared_ptr<ItemDrop>, StarException>
ItemDrop::create(Root& rootContext, ByteArray store, NetCompatibilityRules rules) {
    auto drop = std::make_shared<ItemDrop>(ConstructionKey{}, rootContext);
    if (auto initialized = drop->initialize_(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    DataStreamBuffer ds(std::move(store));
    ds.set_stream_compatibility_version(rules);
    auto descriptor = ds.read<ItemDescriptor>();
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    auto database = rootContext.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->item(*descriptor);
    if (!item)
        return std::unexpected(std::move(item.error()));
    // The master may hold an overfilled stack; a replica is not an inventory slot.
    if (*item)
        (*item)->set_count(descriptor->count(), true);
    if (auto initialized = drop->initialize_item_(std::move(*item)); !initialized)
        return std::unexpected(std::move(initialized.error()));
    if (auto read = ds.read(drop->eternal_); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(drop->dropAge_); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(drop->intangibleTimer_); !read)
        return std::unexpected(std::move(read.error()));
    return drop;
}

std::expected<Json, StarException> ItemDrop::disk_store() const {
    auto database = root().content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto stored = (*database)->disk_store(item_);
    if (!stored)
        return std::unexpected(std::move(stored.error()));
    if (!MODE_NAMES)
        return std::unexpected(MODE_NAMES.error());
    auto mode = MODE_NAMES->get_right(mode_.get());
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    return Json(JsonObject{{"item", std::move(*stored)},
                           {"position", json_from_vec2f(movementController_->position())},
                           {"mode", mode->get()},
                           {"eternal", eternal_},
                           {"dropAge", dropAge_.to_json()},
                           {"ageItemsTimer", ageItemsTimer_.to_json()}});
}

std::expected<ByteArray, StarException> ItemDrop::net_store(NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);
    if (auto written = ds.write(item_safe_descriptor(item_)); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(eternal_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(dropAge_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(intangibleTimer_); !written)
        return std::unexpected(std::move(written.error()));
    return ds.take_data();
}

EntityType ItemDrop::entity_type() const {
    return EntityType::ItemDrop;
}

std::expected<void, StarException> ItemDrop::init(World& world, EntityId entityId,
                                                  EntityMode mode) {
    auto initialized = Entity::init(world, entityId, mode);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    movementController_->init(world);
    auto setup = [&]() -> std::expected<void, StarException> {
        if (!is_master())
            return {};
        auto scripts =
            config_value("scripts").and_then([](Json const& value) { return value.opt_array(); });
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        if (!*scripts)
            return {};
        auto scriptPaths = json_to_string_list(Json(**scripts));
        if (!scriptPaths)
            return std::unexpected(std::move(scriptPaths.error()));
        if (scriptPaths->empty())
            return {};
        if (auto set = scriptComponent_.set_scripts(std::move(*scriptPaths)); !set)
            return std::unexpected(std::move(set.error()));
        auto delta = config_value("scriptDelta", 1).and_then([](Json const& value) {
            return value.to_uint();
        });
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        scriptComponent_.set_update_delta(*delta);
        auto add = [&](String name, std::expected<LuaCallbacks, StarException> callbacks)
            -> std::expected<void, StarException> {
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            return scriptComponent_.add_callbacks(std::move(name), std::move(*callbacks));
        };
        if (auto added = add("itemDrop", make_item_drop_callbacks_()); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = add("item", lua_bindings::make_item_slot_callbacks(std::cref(item_)));
            !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = add("config", lua_bindings::make_config_callbacks(
                                           [this](String const& name, Json const& def) {
                                               return config_value(name, def);
                                           }));
            !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = add("entity", lua_bindings::make_entity_callbacks(*this)); !added)
            return std::unexpected(std::move(added.error()));
        if (auto added = add("mcontroller", lua_bindings::make_movement_controller_callbacks(
                                                *movementController_));
            !added)
            return std::unexpected(std::move(added.error()));
        return recover_lua_script_error(scriptComponent_.init(world));
    }();
    if (!setup) {
        auto cleaned = uninit();
        if (!cleaned)
            return std::unexpected(
                cleaned.error().with_context(Star::print_exception(setup.error(), true)));
    }
    return setup;
}

ClientEntityMode ItemDrop::client_entity_mode() const {
    return clientEntityMode_;
}

std::expected<void, StarException> ItemDrop::uninit() {
    std::optional<StarException> error;
    auto remember = [&]<typename T>(std::expected<T, StarException> result)
    requires(std::same_as<T, void> || std::same_as<T, bool>)
    {
        if (!result) {
            if (error)
                error = result.error().with_context(Star::print_exception(*error, true));
            else
                error = std::move(result.error());
        }
    };
    if (is_master()) {
        remember(recover_lua_script_error(scriptComponent_.uninit()));
        remember(scriptComponent_.remove_callbacks("itemDrop"));
        remember(scriptComponent_.remove_callbacks("item"));
        remember(scriptComponent_.remove_callbacks("config"));
        remember(scriptComponent_.remove_callbacks("entity"));
        remember(scriptComponent_.remove_callbacks("mcontroller"));
    }
    movementController_->uninit();
    remember(Entity::uninit());
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

std::expected<String, StarException> ItemDrop::name() const {
    if (item_)
        return item_->name();
    return Entity::name();
}

std::expected<String, StarException> ItemDrop::description() const {
    return item_->description();
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
ItemDrop::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> ItemDrop::read_net_state(ByteArray const& data,
                                                            float interpolationTime,
                                                            NetCompatibilityRules rules) {
    return netGroup_.read_net_state(data, interpolationTime, rules);
}

std::expected<void, StarException> ItemDrop::enable_interpolation(float extrapolationHint) {
    if (auto enabled = netGroup_.enable_net_interpolation(extrapolationHint); !enabled)
        return std::unexpected(std::move(enabled.error()));
    if (auto disabled = mode_.disable_net_interpolation(); !disabled)
        return std::unexpected(std::move(disabled.error()));
    return owningEntity_.disable_net_interpolation();
}

std::expected<void, StarException> ItemDrop::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

Vec2F ItemDrop::position() const {
    return movementController_->position();
}

RectF ItemDrop::meta_bound_box() const {
    return boundBox_;
}

bool ItemDrop::ephemeral() const {
    return true;
}

RectF ItemDrop::collision_area() const {
    return boundBox_;
}

std::expected<void, StarException> ItemDrop::update(float dt, std::uint64_t) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto& world = currentWorld->get();
    dropAge_.update(world.epoch_time());
    if (is_master()) {
        auto updated =
            recover_lua_script_error(scriptComponent_.update(scriptComponent_.update_dt(dt)));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (owningEntity_.get() != NULL_ENTITY_ID) {
            if (auto taken = update_taken_(true); !taken)
                return std::unexpected(std::move(taken.error()));
        } else {
            auto takeable = can_take();
            if (!takeable)
                return std::unexpected(std::move(takeable.error()));
            if (*takeable && root().random().uniform_float() < combineChance_ &&
                combineRadius_ > 0.0f) {
                auto const radiusSquared = combineRadius_ * combineRadius_;
                auto found =
                    world.find_entity(RectF::with_center(position(),
                                                         Vec2F::filled(2.0f * combineRadius_)),
                                      [&](std::shared_ptr<Entity> const& entity)
                                          -> std::expected<bool, StarException> {
                                          auto closeDropRef = as_ref<ItemDrop>(*entity);
                                          if (!closeDropRef)
                                              return false;
                                          auto& closeDrop = closeDropRef->get();
                                          if (std::addressof(closeDrop) == this ||
                                              !closeDrop.is_master())
                                              return false;
                                          auto allowed = closeDrop.can_take();
                                          if (!allowed)
                                              return std::unexpected(std::move(allowed.error()));
                                          // The source's script can change either drop before the transfer.
                                          if (!*allowed || !is_master() || !pickup_available() ||
                                              item_ == closeDrop.item_)
                                              return false;
                                          auto const receiverPosition = position();
                                          auto const displacement =
                                              world.geometry().diff(closeDrop.position(),
                                                                    receiverPosition);
                                          if (!(displacement.magnitude_squared() < radiusSquared))
                                              return false;
                                          auto& source = *closeDrop.item_;
                                          auto const count = source.count();
                                          if (item_->could_stack(std::cref(source)) != count ||
                                              !source.consume(count))
                                              return false;

                                          // Capacity was checked for the whole stack; no clone or partial pickup is needed.
                                          item_->set_count(item_->count() + count);
                                          closeDrop.mode_.set(Mode::Taken);
                                          itemDescriptor_.set(item_->descriptor());
                                          dropAge_.set_elapsed_time(
                                              std::min(dropAge_.elapsed_time(),
                                                       closeDrop.dropAge_.elapsed_time()));
                                          movementController_->set_position(receiverPosition +
                                                                            displacement / 2.0f);
                                          movementController_->set_velocity(
                                              (movementController_->velocity() +
                                               closeDrop.velocity()) /
                                              2.0f);
                                          return true;
                                      });
                if (!found)
                    return std::unexpected(std::move(found.error()));
            }
            auto const& current = movementController_->parameters();
            if (current.collisionEnabled != true || current.gravityEnabled != true) {
                MovementParameters parameters;
                parameters.collisionEnabled = true;
                parameters.gravityEnabled = true;
                if (auto applied = movementController_->apply_parameters(parameters); !applied)
                    return std::unexpected(std::move(applied.error()));
            }
        }
        if (auto ticked = movementController_->tick_master(dt); !ticked)
            return std::unexpected(std::move(ticked.error()));
        intangibleTimer_.tick(dt);
        ageItemsTimer_.update(world.epoch_time());
        if ((mode_.get() == Mode::Intangible || mode_.get() == Mode::Available) &&
            movementController_->at_world_limit())
            mode_.set(Mode::Dead);
        if (mode_.get() == Mode::Intangible && intangibleTimer_.ready())
            mode_.set(Mode::Available);
        if (!eternal_ && mode_.get() == Mode::Available &&
            dropAge_.elapsed_time() > item_->time_to_live())
            mode_.set(Mode::Dead);
        if (mode_.get() == Mode::Taken && dropAge_.elapsed_time() > afterTakenLife_)
            mode_.set(Mode::Dead);
        if (overrideMode_)
            mode_.set(*overrideMode_);
        if (clientEntityMode_ != ClientEntityMode::ClientSlaveOnly &&
            mode_.get() == Mode::Available)
            mode_.set(Mode::Intangible);
        if (mode_.get() <= Mode::Available && ageItemsTimer_.elapsed_time() > ageItemsEvery_) {
            auto database = root().content().get<ItemDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            auto replacement = item_;
            auto aged = (*database)->age_item(replacement, ageItemsTimer_.elapsed_time());
            if (!aged)
                return std::unexpected(std::move(aged.error()));
            if (*aged) {
                if (!replacement)
                    return std::unexpected(ItemException("Item drop aging produced no item"));
                itemDescriptor_.set(replacement->descriptor());
                replace_item_(std::move(replacement));
            }
            ageItemsTimer_.set_elapsed_time(0.0);
        }
    } else {
        if (auto ticked = netGroup_.tick_net_interpolation(dt); !ticked)
            return std::unexpected(std::move(ticked.error()));
        // Pulling the field consumes its notification, not the pending load.
        itemDescriptorPending_ |= itemDescriptor_.pull_updated();
        if (itemDescriptorPending_) {
            ItemDescriptor const& descriptor = itemDescriptor_.get();
            if (descriptor.is_null())
                return std::unexpected(ItemException("Item drop network state contains no item"));
            // Drops may contain authoritative overflow. The inventory loader would
            // clamp an exact match or a new item to its nominal stack limit.
            if (item_->matches(descriptor, true)) {
                if (item_->count() != descriptor.count())
                    item_->set_count(descriptor.count(), true);
            } else {
                auto database = root().content().get<ItemDatabase>();
                if (!database)
                    return std::unexpected(std::move(database.error()));
                auto replacement = (*database)->item(descriptor);
                if (!replacement)
                    return std::unexpected(std::move(replacement.error()));
                if (!*replacement)
                    return std::unexpected(
                        ItemException("Item drop network state contains no item"));
                (*replacement)->set_count(descriptor.count(), true);
                replace_item_(std::move(*replacement));
            }
            itemDescriptorPending_ = false;
        }
        if (owningEntity_.get() != NULL_ENTITY_ID) {
            if (dropAge_.elapsed_time() > 1.0f) {
                owningEntity_.set(NULL_ENTITY_ID);
            } else {
                if (auto taken = update_taken_(false); !taken)
                    return std::unexpected(std::move(taken.error()));
                if (auto ticked = movementController_->tick_master(dt); !ticked)
                    return std::unexpected(std::move(ticked.error()));
            }
        } else if (auto ticked = movementController_->tick_slave(dt); !ticked) {
            return std::unexpected(std::move(ticked.error()));
        }
    }
    if (world.is_client() && root().spatial_logger().observed()) {
        auto takeable = can_take();
        if (!takeable)
            return std::unexpected(std::move(takeable.error()));
        root().spatial_logger().log_poly("world", movementController_->collision_body(),
                                         (*takeable ? Color::PALETTE_GREEN : Color::PALETTE_RED)
                                             .to_rgba());
    }
    return {};
}

void ItemDrop::replace_item_(std::shared_ptr<Item> replacement) {
    if (item_ == replacement)
        return;
    drawables_.reset();
    overForeground_ = false;
    reset_presentation();
    item_ = std::move(replacement);
}

std::expected<bool, StarException> ItemDrop::should_destroy() const {
    return mode_.get() == Mode::Dead || (item_->empty() && owningEntity_.get() == NULL_ENTITY_ID);
}

std::uint64_t ItemDrop::presentation_epoch() const {
    return Entity::presentation_epoch() + movementController_->presentation_epoch();
}

std::expected<void, StarException> ItemDrop::render(RenderCallback& renderCallback) {
    if (mode_.get() != Mode::Taken && drawRarityBeam_) {
        Color beamColor;
        switch (item_->rarity()) {
            case Rarity::Uncommon:
                beamColor = Color::rgb(87, 255, 81);
                break;
            case Rarity::Rare:
                beamColor = Color::rgb(87, 220, 255);
                break;
            case Rarity::Legendary:
                beamColor = Color::rgb(176, 81, 255);
                break;
            case Rarity::Essential:
                beamColor = Color::rgb(255, 255, 81);
                break;
            default:
                beamColor = Color::PALETTE_WHITE;
        }

        beamColor.set_alpha_f(0.8f);
        Line2F line = {Vec2F(), Vec2F(0.0f, 1.0f + boundBox_.height() / 2)};
        float width = std::min(2.0f, boundBox_.width() * TILE_PIXELS);
        auto drawable = Drawable::make_line(line, width, beamColor, position());
        (drawable.line_part().endColor = beamColor)->set_alpha_f(0.0f);
        drawable.fullbright = true;
        if (auto added = renderCallback.add_drawable(std::move(drawable), RENDER_LAYER_ITEM_DROP);
            !added)
            return std::unexpected(std::move(added.error()));
    }

    if (!drawables_) {
        auto mat = as_ref<MaterialItem>(*item_);
        List<Drawable> generated;
        if (mat) {
            auto preview = mat->get().generated_preview(renderCallback.tile_drawer(),
                                                        Vec2I(position().floor()));
            if (!preview)
                return std::unexpected(std::move(preview.error()));
            generated = preview->get();
        } else {
            auto drawables = item_->drop_drawables(renderCallback.tile_drawer());
            if (!drawables)
                return std::unexpected(std::move(drawables.error()));
            generated = std::move(*drawables);
        }
        auto directives = config_.get_string("directives", "");
        if (!directives)
            return std::unexpected(std::move(directives.error()));
        if (Directives dropDirectives = *directives) {
            auto metadata = root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            for (auto& drawable : generated) {
                if (drawable.is_image()) {
                    auto added =
                        drawable.image_part().add_directives(**metadata, dropDirectives, true);
                    if (!added)
                        return std::unexpected(std::move(added.error()));
                }
            }
        }
        drawables_ = std::move(generated);
        overForeground_ = mat.has_value();
    }
    EntityRenderLayer renderLayer = mode_.get() == Mode::Taken || overForeground_
                                        ? RENDER_LAYER_FOREGROUND_TILE
                                        : RENDER_LAYER_ITEM_DROP;
    Vec2F dropPosition = position();
    for (Drawable drawable : *drawables_) {
        drawable.position += dropPosition;
        if (auto added = renderCallback.add_drawable(std::move(drawable), renderLayer); !added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::expected<void, StarException> ItemDrop::render_light_sources(RenderCallback& renderCallback) {
    return renderCallback.add_light_source({
        .position = position(),
        .color = Vec3F::filled(20.f / 255.f),
    });
}

MovementController& ItemDrop::movement_controller() {
    return *movementController_;
}

std::shared_ptr<Item> ItemDrop::item() const {
    return item_;
}

void ItemDrop::set_eternal(bool eternal) {
    eternal_ = eternal;
}

void ItemDrop::set_intangible_time(float intangibleTime) {
    intangibleTimer_ = GameTimer(intangibleTime);
    if (mode_.get() == Mode::Available)
        mode_.set(Mode::Intangible);
}

bool ItemDrop::pickup_available() const {
    return !checkingPickup_ && mode_.get() == Mode::Available &&
           owningEntity_.get() == NULL_ENTITY_ID && item_ && !item_->empty();
}

std::expected<bool, StarException> ItemDrop::can_take() const {
    if (!pickup_available())
        return false;
    if (!is_master())
        return true;

    auto result = [&] {
        checkingPickup_ = true;
        auto restore = make_scope_exit([this] { checkingPickup_ = false; });
        return recover_lua_script_error(scriptComponent_.invoke<bool>("canTake"));
    }();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return result->value_or(true) && is_master() && pickup_available();
}

std::expected<std::shared_ptr<Item>, StarException> ItemDrop::take_by(EntityId entityId,
                                                                      float timeOffset) {
    auto taken = take();
    if (!taken || !*taken || !item_->empty())
        return taken;
    owningEntity_.set(entityId);
    dropAge_.set_elapsed_time(timeOffset);
    set_persistent(false);
    return taken;
}

std::expected<std::shared_ptr<Item>, StarException> ItemDrop::take() {
    auto takeable = can_take();
    if (!takeable)
        return std::unexpected(std::move(takeable.error()));
    if (!*takeable)
        return std::shared_ptr<Item>();
    auto taken = item_->take();
    if (!taken)
        return std::unexpected(std::move(taken.error()));
    if (!*taken || (*taken)->empty())
        return std::shared_ptr<Item>();
    if (item_->empty())
        mode_.set(Mode::Taken);
    else if (is_master())
        itemDescriptor_.set(item_->descriptor());
    return taken;
}

void ItemDrop::set_position(Vec2F const& position) {
    reset_presentation();
    movementController_->set_position(position);
}

Vec2F ItemDrop::velocity() const {
    return movementController_->velocity();
}

void ItemDrop::set_velocity(Vec2F const& velocity) {
    movementController_->set_velocity(velocity);
}

std::expected<EnumMap<ItemDrop::Mode>, StarException> const ItemDrop::MODE_NAMES =
    EnumMap<Mode>::create({{ItemDrop::Mode::Intangible, "Intangible"},
                           {ItemDrop::Mode::Available, "Available"},
                           {ItemDrop::Mode::Taken, "Taken"},
                           {ItemDrop::Mode::Dead, "Dead"}});

std::expected<Json, StarException> ItemDrop::config_value(String const& name,
                                                          Json const& def) const {
    auto config = config_.query(name, def);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return parameters_.query(name, std::move(*config));
}

ItemDrop::ItemDrop(ConstructionKey, Root& rootContext)
    : Entity(rootContext),
      parameters_(JsonObject{}),
      scriptComponent_(rootContext) {
    set_persistent(true);
}

std::expected<void, StarException> ItemDrop::initialize_() {
    auto controller = MovementController::create(root());
    if (!controller)
        return std::unexpected(std::move(controller.error()));
    movementController_ = std::move(*controller);
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/itemdrop.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    config_ = std::move(*config);
    auto parameters = config_.get("movementSettings", JsonObject()).and_then([](Json const& value) {
        return MovementParameters::create(value);
    });
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!parameters->physicsEffectCategories)
        parameters->physicsEffectCategories = StringSet({"itemdrop"});
    if (parameters->collisionPoly)
        boundBox_ = parameters->collisionPoly->bounding_box();
    else
        boundBox_ = RectF{-0.499, -0.499, 0.499, 0.499};
    if (auto applied = movementController_->apply_parameters(*parameters); !applied)
        return std::unexpected(std::move(applied.error()));
    if (auto added = netGroup_.add_net_element(mode_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(owningEntity_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(*movementController_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = netGroup_.add_net_element(itemDescriptor_); !added)
        return std::unexpected(std::move(added.error()));
    auto loadFloat = [&](String const& key, float& target) -> std::expected<void, StarException> {
        auto value = config_.get_float(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        target = *value;
        return {};
    };
    if (auto loaded = loadFloat("afterTakenLife", afterTakenLife_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("overheadTime", overheadTime_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("pickupDistance", pickupDistance_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("velocity", velocity_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("velocityApproach", velocityApproach_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("overheadApproach", overheadApproach_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    auto overheadDistance = config_.get_float("overheadRandomizedDistance");
    if (!overheadDistance)
        return std::unexpected(std::move(overheadDistance.error()));
    overheadOffset_ = Vec2F(*overheadDistance, 0)
                          .rotate(std::numbers::pi * 2.0 * root().random().uniform_float());
    if (auto loaded = loadFloat("combineChance", combineChance_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    if (auto loaded = loadFloat("combineRadius", combineRadius_); !loaded)
        return std::unexpected(std::move(loaded.error()));
    auto ageEvery = config_.get_double("ageItemsEvery", 10);
    if (!ageEvery)
        return std::unexpected(std::move(ageEvery.error()));
    ageItemsEvery_ = *ageEvery;
    auto rarityBeam = config_.get_bool("drawRarityBeam", false);
    if (!rarityBeam)
        return std::unexpected(std::move(rarityBeam.error()));
    drawRarityBeam_ = *rarityBeam;
    eternal_ = false;
    overForeground_ = false;
    clientEntityMode_ = ClientEntityMode::ClientSlaveOnly;
    return {};
}

std::expected<void, StarException> ItemDrop::update_taken_(bool master) {
    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    auto& world = currentWorld->get();
    if (auto owningEntity = world.entity(owningEntity_.get())) {
        Vec2F position = movementController_->position();
        bool overhead = dropAge_.elapsed_time() < overheadTime_;
        Vec2F targetPosition = owningEntity->position();
        if (overhead) {
            targetPosition += overheadOffset_;
            auto rect = owningEntity->collision_area();
            if (!rect.is_null())
                targetPosition[1] += rect.y_max() + 1.5f;
            else
                targetPosition[1] += 1.5f;
        }
        Vec2F diff = world.geometry().diff(targetPosition, position);
        float magnitude = diff.magnitude();
        Vec2F velocity = diff.normalized() * velocity_ * std::min(1.0f, magnitude);
        if (auto playerEntity = as_ref<Player>(*owningEntity))
            velocity += playerEntity->get().velocity();
        movementController_->approach_velocity(velocity,
                                               overhead ? overheadApproach_ : velocityApproach_);
        if (master && !overhead && magnitude < pickupDistance_)
            mode_.set(Mode::Dead);

    } else if (master) {
        // Our owning entity left, disappear quickly
        mode_.set(Mode::Dead);
    }

    auto const& current = movementController_->parameters();
    if (current.maxMovementPerStep == 1000.0f && current.collisionEnabled == false &&
        current.gravityEnabled == false)
        return {};
    MovementParameters parameters;
    parameters.maxMovementPerStep = 1000.0f;
    parameters.collisionEnabled = false;
    parameters.gravityEnabled = false;
    return movementController_->apply_parameters(parameters);
}

std::expected<std::optional<LuaValue>, StarException>
ItemDrop::call_script(String const& func, LuaVariadic<LuaValue> const& args) {
    return recover_lua_script_error(scriptComponent_.invoke(func, args));
}

std::expected<std::optional<LuaValue>, StarException> ItemDrop::eval_script(String const& code) {
    return recover_lua_script_error(scriptComponent_.eval(code));
}

std::expected<LuaCallbacks, StarException> ItemDrop::make_item_drop_callbacks_() {
    LuaCallbacks callbacks;
    if (auto registered = callbacks.register_callback("takingEntity",
                                                      [this]() -> std::optional<EntityId> {
                                                          if (owningEntity_.get() == NULL_ENTITY_ID)
                                                              return {};
                                                          return owningEntity_.get();
                                                      });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setEternal",
                                        [this](bool eternal) { set_eternal(eternal); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = callbacks.register_callback("eternal", [this]() { return eternal_; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setIntangibleTime",
                                        [this](float time) { set_intangible_time(time); });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("intangibleTime",
                                        [this]() { return intangibleTimer_.remaining; });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("setOverrideMode",
                                        [this](std::optional<String> const& mode)
                                            -> std::expected<void, StarException> {
                                            if (!mode) {
                                                overrideMode_.reset();
                                                return {};
                                            }
                                            if (!MODE_NAMES)
                                                return std::unexpected(MODE_NAMES.error());
                                            auto value = MODE_NAMES->get_left(*mode);
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            overrideMode_ = value->get();
                                            return {};
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered =
            callbacks.register_callback("overrideMode",
                                        [this]()
                                            -> std::expected<std::optional<String>, StarException> {
                                            if (!overrideMode_)
                                                return std::optional<String>();
                                            if (!MODE_NAMES)
                                                return std::unexpected(MODE_NAMES.error());
                                            auto value = MODE_NAMES->get_right(*overrideMode_);
                                            if (!value)
                                                return std::unexpected(std::move(value.error()));
                                            return std::optional<String>(value->get());
                                        });
        !registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}

}  // namespace Star
