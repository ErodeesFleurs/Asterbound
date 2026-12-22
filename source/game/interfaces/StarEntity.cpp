import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.id_map;
import star.bi_map;
import star.vector;
import star.casting;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.poly;
import star.strong_typedef;
import star.net_compatibility;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.world;
import star.world_server;
import star.world_client;
import star.assets;
import star.root;
import star.content_runtime;

import star.byte_array;
import star.rect;
namespace Star {

class Root;

namespace {
// Player unique IDs and several world ID components contain private UUIDs.
// Drop the identifying suffix rather than retaining it in the diagnostic.
std::string_view diagnostic_label(std::string_view label) {
    std::size_t digits = 0;
    std::size_t prefix = 0;
    for (std::size_t i = 0; i < label.size(); ++i) {
        char c = label[i];
        if (c == ':')
            prefix = i;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
            if (++digits == 32)
                return label.substr(0, prefix);
        } else if (c != '-') {
            digits = 0;
        }
    }
    return label;
}

EntityDiagnosticBinding binding_of(Entity const& entity) {
    return {entity.maybe_world(), entity.entity_id(), entity.entity_mode()};
}

StarException attach_entity(StarException error, EntityType type, std::string_view stage,
                            EntityDiagnosticBinding binding,
                            std::optional<std::reference_wrapper<Entity const>> source = {},
                            std::string_view worldId = {}) {
    if (error.diagnostic_summary()->entity)
        return error;
    auto detail = std::make_shared<ExceptionSummary::EntityDetail>();
    detail->type = PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(type).value_or("unknown");
    detail->stage = stage;
    if (!worldId.empty())
        detail->world = diagnostic_label(worldId);
    else if (binding.world) {
        auto& world = binding.world->get();
        if (auto server = as_ref<WorldServer>(world))
            detail->world = diagnostic_label(server->get().world_id().utf8());
        else if (auto client = as_ref<WorldClient>(world))
            detail->world = std::format("ClientSubWorld:{}", client->get().sub_world_id());
    }
    if (binding.id != NULL_ENTITY_ID)
        detail->id = binding.id;
    if (binding.mode)
        detail->mode = *binding.mode == EntityMode::Master ? "Master" : "Slave";
    if (source) {
        auto const& entity = source->get();
        entity.describe_entity(*detail);
        detail->name.resize(diagnostic_label(detail->name).size());
        detail->species.resize(diagnostic_label(detail->species).size());
        for (auto& [label, value] : detail->fields)
            value.resize(diagnostic_label(value).size());
        if (type != EntityType::Player) {
            if (auto uniqueId = entity.unique_id()) {
                detail->uniqueId = std::move(*uniqueId).utf8();
                detail->uniqueId.resize(diagnostic_label(detail->uniqueId).size());
            }
        }
        // A detached entity may not have a usable movement controller.
        if (entity.in_world()) {
            auto pos = entity.position();
            detail->position = std::array{pos[0], pos[1]};
        }
    }
    auto summary = *error.diagnostic_summary();
    summary.entity = std::move(detail);
    return std::move(error).with_summary(std::move(summary));
}
}  // namespace

void add_entity_asset(ExceptionSummary::EntityDetail& detail,
                      std::shared_ptr<AssetOrigin const> const& origin) {
    if (origin) {
        detail.configPath = origin->path.utf8();
        detail.configProvider = origin->provider_diagnostic();
    }
}

void add_entity_image(ExceptionSummary::EntityDetail& detail, Root& root, String const& basePath) {
    detail.imagePath = basePath.utf8();
    if (auto assets = root.content().loaded_assets()) {
        if (auto origin = assets->origin(basePath))
            detail.imageProvider = origin->provider_diagnostic();
    }
}

StarException with_entity_context(StarException error, EntityType type, std::string_view stage,
                                  EntityDiagnosticBinding binding) {
    return attach_entity(std::move(error), type, stage, binding);
}

StarException with_entity_context(StarException error, Entity const& entity, std::string_view stage,
                                  std::string_view worldId) {
    return attach_entity(std::move(error), entity.entity_type(), stage, binding_of(entity),
                         std::cref(entity), worldId);
}

std::expected<void, StarException> init_entity_with_context(Entity& entity, World& world,
                                                            EntityId id, EntityMode mode) {
    auto result = entity.init(world, id, mode);
    if (!result)
        return std::unexpected(attach_entity(std::move(result.error()), entity.entity_type(),
                                             "init", {std::ref(world), id, mode},
                                             std::cref(entity)));
    return {};
}

std::expected<void, StarException> uninit_entity_with_context(Entity& entity) {
    auto binding = binding_of(entity);
    auto result = entity.uninit();
    if (!result)
        return std::unexpected(attach_entity(std::move(result.error()), entity.entity_type(),
                                             "uninit", binding, std::cref(entity)));
    return {};
}

Entity::~Entity() = default;

std::expected<void, StarException> Entity::init(World& world, EntityId entityId, EntityMode mode) {
    if (entityId == NULL_ENTITY_ID)
        return std::unexpected(EntityException("Entity::init called with null entity id"));
    if (world_)
        return std::unexpected(EntityException("Entity::init called when already initialized"));

    reset_presentation();
    world_ = std::ref(world);
    entityMode_ = mode;
    entityId_ = entityId;
    return {};
}

std::expected<void, StarException> Entity::uninit() {
    reset_presentation();
    world_.reset();
    entityMode_ = {};
    entityId_ = NULL_ENTITY_ID;
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Entity::write_net_state(std::uint64_t, NetCompatibilityRules) {
    return std::pair<ByteArray, std::uint64_t>{ByteArray(), 0};
}

std::expected<void, StarException> Entity::read_net_state(ByteArray const&, float,
                                                          NetCompatibilityRules) {
    return {};
}

std::expected<void, StarException> Entity::enable_interpolation(float) {
    return {};
}

std::expected<void, StarException> Entity::disable_interpolation() {
    return {};
}

RectF Entity::collision_area() const {
    return RectF::null();
}

bool Entity::ephemeral() const {
    return false;
}

ClientEntityMode Entity::client_entity_mode() const {
    return ClientEntityMode::ClientSlaveOnly;
}

bool Entity::master_only() const {
    return false;
}

std::expected<String, StarException> Entity::name() const {
    return "";
}

std::expected<String, StarException> Entity::description() const {
    return "";
}

std::expected<List<LightSource>, StarException> Entity::light_sources() const {
    return List<LightSource>{};
}

std::expected<List<DamageSource>, StarException> Entity::damage_sources() const {
    return List<DamageSource>{};
}

std::expected<void, StarException> Entity::hit_other(EntityId, DamageRequest const&) {
    return {};
}

std::expected<void, StarException> Entity::damaged_other(DamageNotification const&) {
    return {};
}

std::expected<std::optional<HitType>, StarException> Entity::query_hit(DamageSource const&) const {
    return {};
}

std::expected<std::optional<PolyF>, StarException> Entity::hit_poly() const {
    return {};
}

std::expected<List<DamageNotification>, StarException> Entity::apply_damage(DamageRequest const&) {
    return List<DamageNotification>{};
}

std::expected<List<DamageNotification>, StarException> Entity::self_damage_notifications() {
    return List<DamageNotification>{};
}

std::expected<bool, StarException> Entity::should_destroy() const {
    return false;
}

std::expected<void, StarException>
Entity::destroy(std::optional<std::reference_wrapper<RenderCallback>>) {
    return {};
}

MessageResponseResult Entity::dispatch_message(ConnectionId sendingConnection,
                                               String const& message, JsonArray const& args) {
    auto result = receive_message(sendingConnection, message, args);
    if (!result)
        return std::unexpected(
            with_entity_context(std::move(result.error()), *this, "receiveMessage"));
    return result;
}

MessageResponseResult Entity::receive_message(ConnectionId, String const&, JsonArray const&) {
    return {};
}

std::expected<void, StarException> Entity::update(float, std::uint64_t) {
    return {};
}

std::expected<void, StarException> Entity::collect_render_events(RenderCallback&) {
    return {};
}

std::uint64_t Entity::presentation_epoch() const {
    return presentationEpoch_;
}

void Entity::reset_presentation() {
    ++presentationEpoch_;
}

float Entity::PresentationRotation::sample(float interpolation, std::optional<float> travel) const {
    if (interpolation == 0.0f)
        return previous;
    if (interpolation == 1.0f)
        return current;
    if (travel)
        return current - *travel * (1.0f - interpolation);
    if (previous == current)
        return current;
    float difference = std::remainder(previous - current, 2.0f * std::numbers::pi_v<float>);
    return current + difference * (1.0f - interpolation);
}

std::expected<void, StarException> Entity::render(RenderCallback&) {
    return {};
}

std::expected<void, StarException> Entity::render_light_sources(RenderCallback&) {
    return {};
}

EntityId Entity::entity_id() const {
    return entityId_;
}

EntityDamageTeam Entity::get_team() const {
    return team_;
}

bool Entity::in_world() const {
    if (world_) {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((world_ && entityId_ != NULL_ENTITY_ID && entityMode_));
        }
        return true;
    } else {
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((!world_ && entityId_ == NULL_ENTITY_ID && !entityMode_));
        }
        return false;
    }
}

std::expected<std::reference_wrapper<World>, StarException> Entity::world() const {
    if (!world_)
        return std::unexpected(EntityException("world() called while uninitialized"));

    return *world_;
}

std::optional<std::reference_wrapper<World>> Entity::maybe_world() const {
    return world_;
}

bool Entity::persistent() const {
    return persistent_;
}

bool Entity::keep_alive() const {
    return keepAlive_;
}

std::optional<String> Entity::unique_id() const {
    return uniqueId_;
}

std::optional<EntityMode> Entity::entity_mode() const {
    return entityMode_;
}

bool Entity::is_master() const {
    return entityMode_ == EntityMode::Master;
}

bool Entity::is_slave() const {
    return entityMode_ == EntityMode::Slave;
}

Root& Entity::root() const {
    return root_;
}

Entity::Entity(Root& root) : root_(root) {
    world_.reset();
    entityId_ = NULL_ENTITY_ID;
    persistent_ = false;
    keepAlive_ = false;
}

void Entity::set_persistent(bool persistent) {
    persistent_ = persistent;
}

void Entity::set_keep_alive(bool keepAlive) {
    keepAlive_ = keepAlive;
}

void Entity::set_unique_id(std::optional<String> uniqueId) {
    uniqueId_ = std::move(uniqueId);
}

void Entity::set_team(EntityDamageTeam newTeam) {
    team_ = newTeam;
}

}  // namespace Star
