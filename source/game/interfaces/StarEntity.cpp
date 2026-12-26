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
import star.asset_path;
import star.entity_rendering_types;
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
        auto const& origin = entity.operation_origin();
        if (origin.connection() != SERVER_CONNECTION_ID) {
            detail->fields.emplace_back("Origin connection", std::to_string(origin.connection()));
            if (origin.player() != NULL_ENTITY_ID)
                detail->fields.emplace_back("Origin player ID", std::to_string(origin.player()));
        }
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
    if (!summary.triggers) {
        summary.triggers = capture_entity_trace();
        if (!summary.triggers && source)
            summary.triggers = source->get().spawn_trace();
    }
    return std::move(error).with_summary(std::move(summary));
}
}  // namespace

struct OperationOrigin::Identity {
    ConnectionId connection;
    EntityId player;
    std::shared_ptr<Identity const> admission;
};

OperationOrigin OperationOrigin::client(ConnectionId connection) {
    if (connection == SERVER_CONNECTION_ID)
        return {};
    return OperationOrigin(std::make_shared<Identity>(connection, NULL_ENTITY_ID, nullptr));
}

OperationOrigin OperationOrigin::for_player(EntityId player) const {
    if (!identity_ || connection_for_entity(player) != connection())
        return *this;
    return OperationOrigin(
        std::make_shared<Identity>(connection(), player,
                                   identity_->admission ? identity_->admission : identity_));
}

ConnectionId OperationOrigin::connection() const {
    return identity_ ? identity_->connection : SERVER_CONNECTION_ID;
}

EntityId OperationOrigin::player() const {
    return identity_ ? identity_->player : NULL_ENTITY_ID;
}

bool OperationOrigin::same_session(OperationOrigin const& other) const {
    auto admission = [](OperationOrigin const& origin) -> auto const& {
        auto const& id = origin.identity_;
        return id && id->admission ? id->admission : id;
    };
    return admission(*this) == admission(other);
}

thread_local OperationScope::Link OperationScope::gCurrent;

OperationScope::OperationScope(Context context)
    : previous_(std::exchange(gCurrent, std::cref(*this))),
      context_(std::move(context)) {}

OperationScope::OperationScope(World const& world, OperationOrigin origin)
    : OperationScope(Context{world.operationDomain_, std::move(origin)}) {}

OperationScope::OperationScope(Entity const& entity)
    : previous_(std::exchange(gCurrent, std::cref(*this))) {
    if (auto world = entity.maybe_world())
        context_ = Context{world->get().operationDomain_, entity.operation_origin()};
}

OperationScope::~OperationScope() {
    gCurrent = previous_;
}

OperationScope::Context OperationScope::capture() {
    return current_(0);
}

OperationScope::Context OperationScope::current_(std::uint64_t domain) {
    for (auto frame = gCurrent; frame; frame = frame->get().previous_) {
        auto const& context = frame->get().context_;
        if (context.domain && (!domain || context.domain == domain))
            return context;
    }

    // Borrow the initiating entity, not a nested call's target. Never infer
    // authority from diagnostic IDs, serialized fields or truncated history.
    std::optional<std::reference_wrapper<Entity const>> caller;
    for (auto frame = EntityTraceScope::gCurrent; frame; frame = frame->get().previous_) {
        auto const& scope = frame->get();
        if (scope.operation_.empty())
            break;
        if (!scope.entity_)
            continue;
        if (auto world = scope.entity_->get().maybe_world()) {
            if (!domain)
                domain = world->get().operationDomain_;
            if (world->get().operationDomain_ == domain)
                caller = scope.entity_;
        }
    }
    return caller ? Context{domain, caller->get().operation_origin()} : Context{};
}

thread_local EntityTraceScope::Link EntityTraceScope::gCurrent;

EntityTraceScope::EntityTraceScope(Entity const& entity, std::string_view operation,
                                   std::string_view detail)
    : EntityTraceScope(entity.entity_id(), operation, detail) {
    entity_ = std::cref(entity);
}

EntityTraceScope::EntityTraceScope(EntityId id, std::string_view operation, std::string_view detail)
    : previous_(std::exchange(gCurrent, std::cref(*this))),
      id_(id),
      operation_(operation),
      detail_(detail) {}

EntityTraceScope::EntityTraceScope(std::string_view operation, std::string_view detail)
    : EntityTraceScope(NULL_ENTITY_ID, operation, detail) {}

EntityTraceScope::EntityTraceScope(EntityTrace saved)
    : previous_(std::exchange(gCurrent, std::cref(*this))),
      saved_(std::move(saved)) {}

EntityTraceScope::~EntityTraceScope() {
    gCurrent = previous_;
}

EntityTrace EntityTraceScope::capture(EntityTrace const& prefix) {
    using Chain = ExceptionSummary::TriggerChain;
    using Trigger = ExceptionSummary::Trigger;
    if (!gCurrent)
        return prefix;

    // Walk from the fault outwards without recursion. A delayed callback must
    // never inherit the unrelated entity that happened to drain its queue.
    std::array<Link, Chain::MAX_DEPTH> pending;
    std::size_t count = 0;
    auto cursor = gCurrent;
    while (cursor && count < pending.size() && !cursor->get().operation_.empty()) {
        pending[count++] = cursor;
        cursor = cursor->get().previous_;
    }
    if (!count && !prefix)
        return gCurrent->get().saved_;

    auto chain = std::make_shared<Chain>();
    auto& frames = chain->frames;
    std::size_t inheritedCount = 0;
    auto append = [&](Trigger frame, bool inherited) {
        auto match = std::ranges::find(frames, frame);
        if (match != frames.end()) {
            // Shared history (e.g. registering a completion in the sending
            // function) is not a recursive call.
            if (!inherited && match != frames.end() - 1 &&
                std::size_t(match - frames.begin()) >= inheritedCount)
                chain->cycle = true;
            return;
        }
        if (frames.size() == Chain::MAX_DEPTH) {
            frames.erase(frames.begin());
            if (inheritedCount)
                --inheritedCount;
            chain->truncated = true;
        }
        frames.push_back(std::move(frame));
    };
    auto inherit = [&](EntityTrace const& trace) {
        if (!trace)
            return;
        chain->cycle |= trace->cycle;
        chain->truncated |= trace->truncated;
        frames.reserve(std::min(Chain::MAX_DEPTH, count + frames.size() + trace->frames.size()));
        for (auto const& step : trace->frames)
            append(step, true);
        inheritedCount = frames.size();
    };
    inherit(prefix);
    if (cursor) {
        if (cursor->get().operation_.empty())
            inherit(cursor->get().saved_);
        else
            chain->truncated = true;
    }
    auto label = [](std::string_view text) {
        return ExceptionSummary::prefix(diagnostic_label(text), 128);
    };
    // Only the initiating actor contributes its history. An unrelated target's
    // old spawn chain must not displace the actual caller of a message.
    for (auto index = count; index; --index) {
        if (auto owner = pending[index - 1]->get().entity_) {
            inherit(owner->get().spawn_trace());
            break;
        }
    }
    frames.reserve(std::max(frames.size(), count));
    while (count) {
        auto const& scope = pending[--count]->get();
        Trigger frame;
        if (scope.entity_) {
            auto const& owner = scope.entity_->get();
            frame.type = PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(owner.entity_type())
                             .value_or("unknown");
            frame.name = label(owner.trace_name());
        }
        if (scope.id_ != NULL_ENTITY_ID)
            frame.id = scope.id_;
        frame.operation = scope.operation_;
        frame.detail = label(scope.detail_);
        if (frame.operation == "lua" && !frames.empty()) {
            auto const& last = frames.back();
            if (frame.id == last.id && frame.type == last.type &&
                ((last.operation == "callScriptedEntity" && last.detail == frame.detail) ||
                 (last.operation == "update" && frame.detail == "update")))
                continue;
        }
        append(std::move(frame), false);
    }
    return chain;
}

StarException with_entity_trace(StarException error) {
    if (!error.diagnostic_summary()->triggers) {
        if (auto trace = capture_entity_trace()) {
            auto summary = *error.diagnostic_summary();
            summary.triggers = std::move(trace);
            return std::move(error).with_summary(std::move(summary));
        }
    }
    return error;
}

AssetRenderContext entity_render_context(Entity const& entity, std::optional<std::uint32_t> layer) {
    AssetRenderContext context;
    context.type =
        PerfectEnumMap<ENTITY_TYPE_NAMES>::find_name(entity.entity_type()).value_or("unknown");
    context.id = entity.entity_id();
    if (auto mode = entity.entity_mode())
        context.master = *mode == EntityMode::Master;
    if (layer) {
        context.layer = layer;
        context.layerName = render_layer_group(*layer);
    }
    return context;
}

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

    operationOrigin_ = world.operation_origin();
    if (auto owner = connection_for_entity(entityId); owner && *owner != SERVER_CONNECTION_ID) {
        auto admission = world.connection_origin(*owner);
        // A remote replica may not have a local admission. Keep it distinct
        // from both server work and any future login with this numeric ID.
        if (admission.connection() != *owner)
            admission = OperationOrigin::client(*owner);
        if (entity_type() == EntityType::Player)
            operationOrigin_ = admission.for_player(entityId);
        else if (!operationOrigin_.same_session(admission))
            operationOrigin_ = std::move(admission);
    }
    spawnTrace_ = capture_entity_trace();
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
    operationOrigin_ = {};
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
    EntityTraceScope trace(*this, "message", message.utf8());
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
    return damageState_.team;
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
    if (uniqueId_ == uniqueId)
        return;
    ++uniqueIdVersion_;
    uniqueId_ = std::move(uniqueId);
}

void Entity::set_team(EntityDamageTeam newTeam) {
    damageState_.team = newTeam;
}

}  // namespace Star
