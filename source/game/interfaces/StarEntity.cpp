import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.id_map;
import star.casting;
import star.data_stream;
import star.game_types;
import star.message_types;
import star.poly;
import star.strong_typedef;
import star.bi_map;
import star.net_compatibility;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;

import star.byte_array;
import star.rect;
namespace Star {

class Root;

extern std::expected<EnumMap<ClientEntityMode>, StarException> const CLIENT_ENTITY_MODE_NAMES =
    EnumMap<ClientEntityMode>::create(
        {{ClientEntityMode::ClientSlaveOnly, "ClientSlaveOnly"},
         {ClientEntityMode::ClientMasterAllowed, "ClientMasterAllowed"},
         {ClientEntityMode::ClientPresenceMaster, "ClientPresenceMaster"}});

extern std::expected<EnumMap<EntityType>, StarException> const ENTITY_TYPE_NAMES =
    EnumMap<EntityType>::create({{EntityType::Plant, "plant"},
                                 {EntityType::Object, "object"},
                                 {EntityType::Vehicle, "vehicle"},
                                 {EntityType::ItemDrop, "itemDrop"},
                                 {EntityType::PlantDrop, "plantDrop"},
                                 {EntityType::Projectile, "projectile"},
                                 {EntityType::Stagehand, "stagehand"},
                                 {EntityType::Monster, "monster"},
                                 {EntityType::Npc, "npc"},
                                 {EntityType::Player, "player"}});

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
    previousPresentationRotation_.reset();
}

void Entity::capture_presentation_rotation(float rotation) {
    previousPresentationRotation_ = rotation;
}

float Entity::sample_presentation_rotation(float rotation, float interpolation) const {
    if (!previousPresentationRotation_)
        return rotation;
    float difference =
        std::remainder(*previousPresentationRotation_ - rotation, 2.0f * std::numbers::pi_v<float>);
    return rotation + difference * (1.0f - std::clamp(interpolation, 0.0f, 1.0f));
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
