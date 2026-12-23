import std;
import star.format;
import star.json;
import star.string;
import star.list;
import star.image;
import star.renderer;
import star.resource_budget;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.casting;
import star.type_identity;
import star.ref_ptr;
import star.vector;
import star.matrix3;
import star.rect;

namespace Star {
namespace {
using ResourceId = std::uint64_t;
enum class Operation {
    Begin,
    End,
    Resize,
    Parameter,
    Scriptable,
    EffectTexture,
    SharedTexture,
    Switch,
    Scissor,
    Texture,
    GroupTexture,
    Group,
    Buffer,
    BufferSet,
    Immediate,
    DrawBuffer,
    Embers,
    TerrainBounce,
    Flush,
    SizeLimit,
    MultiTexture,
    MultiSampling,
    HDR,
    FrameSettings,
    OutputSettings,
    DeleteTexture,
    DeleteGroup,
    DeleteBuffer
};
enum class SlotStatus { Available, Sealed, Consuming, Consumed };

// No intrusive references, borrowed views, callbacks or live frontend objects
// occur in a command. Variable-sized data lives in the slot's reusable arenas.
struct Command {
    Command() = default;
    Command(Command&&) = default;
    Command& operator=(Command&&) = default;
    Command(Command const&) = delete;
    Command& operator=(Command const&) = delete;
    Operation operation = Operation::Begin;
    ResourceId id = 0;
    ResourceId parent = 0;
    std::size_t first = 0;
    std::size_t count = 0;
    unsigned number = 0;
    bool flag = false;
    bool synchronous = false;
    TextureAddressing addressing = TextureAddressing::Clamp;
    TextureFiltering filtering = TextureFiltering::Nearest;
    TextureGroupSize groupSize = TextureGroupSize::Medium;
    Vec2U size;
    std::optional<RectI> rect;
    Mat3F transform = Mat3F::identity();
    std::size_t payload = 0;
};
struct NamedValue {
    String name;
    String effect;
    RenderEffectParameter parameter = 0.0f;
};
using OwnedImage = std::variant<Image, std::shared_ptr<Image const>>;

Image const& upload_image(OwnedImage const& upload) {
    if (std::holds_alternative<Image>(upload))
        return std::get<Image>(upload);
    return *std::get<std::shared_ptr<Image const>>(upload);
}
struct EffectImage {
    String name;
    Vec2U size;
    PixelFormat format = PixelFormat::RGBA32;
    std::vector<std::uint8_t> pixels;

    void capture(ImageView const& source) {
        // Slot storage is independent of the backend's rotating images. Capture all
        // bytes, but reuse capacity as the visible light map grows and shrinks.
        pixels.assign(source.data.begin(), source.data.end());
        size = source.size;
        format = source.format;
    }
    ImageView view() const {
        ImageView image;
        image.size = size;
        image.format = format;
        image.data = pixels;
        return image;
    }
};
struct CommandSlot {
    std::vector<Command> commands;
    std::size_t commandCount = 0;
    bool resizePending = false;
    std::vector<DetachedRenderPrimitive> primitives;
    std::vector<RenderVertex> vertices;
    std::vector<EmberPose> embers;
    std::vector<NamedValue> namedValues;
    std::size_t namedCount = 0;
    std::vector<RenderOutputSettings> outputSettings;
    // Creation uploads are released after consumption. Only recurring effect
    // uploads retain pixel storage, independently of the command high-water mark.
    std::vector<OwnedImage> creationImages;
    std::vector<EffectImage> effectImages;
    std::size_t effectImageCount = 0;
    std::uint64_t generation = 0;
    std::atomic<SlotStatus> status{SlotStatus::Available};

    Command& append(Operation operation) {
        if (commandCount == commands.size())
            commands.emplace_back();
        Command& command = commands[commandCount++];
        command.operation = operation;
        command.synchronous = false;
        return command;
    }
    NamedValue& named(Command& command) {
        command.payload = namedCount++;
        if (command.payload == namedValues.size())
            namedValues.emplace_back();
        return namedValues[command.payload];
    }
    EffectImage& effect_image(Command& command) {
        command.payload = effectImageCount++;
        if (command.payload == effectImages.size())
            effectImages.emplace_back();
        return effectImages[command.payload];
    }
    void reset() {
        commandCount = 0;
        resizePending = false;
        primitives.clear();
        vertices.clear();
        embers.clear();
        namedCount = 0;
        effectImageCount = 0;
        outputSettings.clear();
        creationImages.clear();
    }
};

struct ProxyTexture;
struct ProxyGroup;
struct ProxyBuffer;
}  // namespace

struct ThreadedRendererState : std::enable_shared_from_this<ThreadedRendererState> {
    explicit ThreadedRendererState(std::shared_ptr<NativeRenderer> renderer,
                                   MainThreadDispatcher& main)
        : dispatcher(main),
          backend(std::move(renderer)),
          screen(backend->screen_size()),
          scissor(backend->scissor_rect()),
          surfaceRevision(backend->surface_effect_revision()) {
        knownEffects["internal"] = true;
    }

    MainThreadDispatcher& dispatcher;
    // Accessed only by main, including destruction. releaseResources clears it
    // before the last worker-owned proxy can release its shared state.
    std::shared_ptr<NativeRenderer> backend;
    std::unordered_map<ResourceId, TexturePtr> textures;
    std::unordered_map<ResourceId, std::shared_ptr<TextureGroup>> groups;
    std::unordered_map<ResourceId, std::shared_ptr<RenderBuffer>> buffers;

    std::array<CommandSlot, 2> slots;
    unsigned producer = 0;
    std::uint64_t nextGeneration = 1;
    ResourceId nextResource = 1;
    std::optional<ThreadedRenderer::FrameTicket> outstanding;
    bool preparing = false;
    std::atomic<bool> active{true};
    Vec2U screen;
    std::optional<RectI> scissor;
    bool surfaceBarrierPending = false;
    std::atomic<std::uint64_t> surfaceRevision;
    StringMap<bool> knownEffects;
    List<RenderPrimitive> immediate;
    mutable std::mutex errorMutex;
    std::optional<StarException> deviceError;
    std::atomic<bool> failed{false};

    std::expected<void, StarException> status() const {
        if (failed.load(std::memory_order_acquire)) {
            std::lock_guard lock(errorMutex);
            return std::unexpected(*deviceError);
        }
        if (!active.load(std::memory_order_acquire))
            return std::unexpected(RendererException("Threaded renderer has been released"));
        return {};
    }
    void fail(StarException error) {
        std::lock_guard lock(errorMutex);
        if (!deviceError)
            deviceError.emplace(std::move(error));
        failed.store(true, std::memory_order_release);
    }
    CommandSlot& writing() {
        return slots[producer];
    }
    void destroy(Operation operation, ResourceId resource) {
        // Proxy destruction is a worker operation; native owners remain on main.
        // After the explicit main-thread release no deletion command is needed.
        if (active.load(std::memory_order_acquire))
            writing().append(operation).id = resource;
    }
    std::expected<void, StarException> capture(List<RenderPrimitive> const& source,
                                               Command& command);
    std::expected<void, StarException> capture_immediate() {
        if (immediate.empty())
            return {};
        auto& command = writing().append(Operation::Immediate);
        auto captured = capture(immediate, command);
        if (!captured) {
            --writing().commandCount;
            return captured;
        }
        // Clearing can enqueue texture deletions. They must follow the command
        // which now owns the texture's ID, never precede it.
        immediate.clear();
        return {};
    }
    std::expected<std::reference_wrapper<Command>, StarException> append(Operation operation) {
        auto ready = status();
        if (!ready)
            return std::unexpected(std::move(ready.error()));
        auto captured = capture_immediate();
        if (!captured)
            return std::unexpected(std::move(captured.error()));
        return std::ref(writing().append(operation));
    }
    std::expected<TexturePtr, StarException> texture(auto&& image, TextureAddressing addressing,
                                                     TextureFiltering filtering,
                                                     ResourceId group = 0);
    std::expected<void, StarException> set_buffer(ResourceId resource,
                                                  List<RenderPrimitive> const& primitives) {
        auto command = append(Operation::BufferSet);
        if (!command)
            return std::unexpected(std::move(command.error()));
        command->get().id = resource;
        auto captured = capture(primitives, command->get());
        if (!captured)
            --writing().commandCount;
        return captured;
    }
    std::expected<void, StarException> execute(CommandSlot& slot);
    std::expected<void, StarException> check_synchronous_access() const {
        if (!backend)
            return std::unexpected(RendererException("Threaded renderer has been released"));
        // Main services update N+1 RPCs after pending N's backend/ImGui/swap.
        for (auto const& slot : slots) {
            auto state = slot.status.load(std::memory_order_acquire);
            if (state == SlotStatus::Sealed || state == SlotStatus::Consuming)
                return std::unexpected(RendererException(
                    "Renderer barrier serviced before pending frame consumption"));
        }
        return {};
    }
    std::expected<void, StarException> flush_synchronous_commands() {
        auto result = execute(writing());
        writing().reset();
        surfaceBarrierPending = false;
        return result;
    }
    std::expected<void, StarException> synchronize() {
        auto access = check_synchronous_access();
        if (!access)
            return access;
        return flush_synchronous_commands();
    }
    std::expected<void, StarException> barrier() {
        auto captured = capture_immediate();
        if (!captured)
            return captured;
        return dispatcher.invoke([this] { return synchronize(); });
    }
    template <typename Function>
    auto query(Function&& function) -> std::invoke_result_t<Function&, NativeRenderer&> {
        using Result = std::invoke_result_t<Function&, NativeRenderer&>;
        if (!active.load(std::memory_order_acquire))
            return {};
        auto captured = capture_immediate();
        if (!captured)
            fail(std::move(captured.error()));
        // invoke waits for completion, so the request may borrow its caller's arguments.
        return dispatcher.invoke([this, &function]() -> Result {
            auto access = check_synchronous_access();
            if (!access) {
                fail(std::move(access.error()));
                return {};
            }
            // A prior asynchronous failure must not mask the reachable backend's value.
            auto result = flush_synchronous_commands();
            if (!result)
                fail(std::move(result.error()));
            return std::invoke(function, *backend);
        });
    }
};

namespace {
struct ProxyTexture final : Texture {
    ProxyTexture(std::shared_ptr<ThreadedRendererState> state, ResourceId id, Vec2U size,
                 TextureAddressing addressing, TextureFiltering filtering)
        : state(std::move(state)),
          resource(id),
          dimensions(size),
          address(addressing),
          filter(filtering) {}
    ~ProxyTexture() override {
        state->destroy(Operation::DeleteTexture, resource);
    }
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ProxyTexture, Texture>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ProxyTexture>();
    }
    Vec2U size() const override {
        return dimensions;
    }
    TextureFiltering filtering() const override {
        return filter;
    }
    TextureAddressing addressing() const override {
        return address;
    }
    std::shared_ptr<ThreadedRendererState> state;
    ResourceId resource;
    Vec2U dimensions;
    TextureAddressing address;
    TextureFiltering filter;
};
struct ProxyGroup final : TextureGroup {
    ProxyGroup(std::shared_ptr<ThreadedRendererState> state, ResourceId id,
               TextureFiltering filtering)
        : state(std::move(state)),
          resource(id),
          filter(filtering) {}
    ~ProxyGroup() override {
        state->destroy(Operation::DeleteGroup, resource);
    }
    TextureFiltering filtering() const override {
        return filter;
    }
    std::expected<TexturePtr, StarException> create(Image const& image) override {
        return state->texture(image, TextureAddressing::Clamp, filter, resource);
    }
    std::expected<TexturePtr, StarException>
    create_immutable(std::shared_ptr<Image const> const& image) override {
        return state->texture(image, TextureAddressing::Clamp, filter, resource);
    }
    std::expected<TexturePtr, StarException> create_owned(Image&& image) override {
        return state->texture(std::move(image), TextureAddressing::Clamp, filter, resource);
    }
    std::shared_ptr<ThreadedRendererState> state;
    ResourceId resource;
    TextureFiltering filter;
};
struct ProxyBuffer final : RenderBuffer {
    ProxyBuffer(std::shared_ptr<ThreadedRendererState> state, ResourceId id)
        : state(std::move(state)),
          resource(id) {}
    ~ProxyBuffer() override {
        state->destroy(Operation::DeleteBuffer, resource);
    }
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ProxyBuffer, RenderBuffer>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ProxyBuffer>();
    }
    std::expected<void, StarException> set(List<RenderPrimitive>& primitives) override {
        // The public buffer setter borrows this list. Record an owned detached
        // version on every mutation, in call order.
        return state->set_buffer(resource, primitives);
    }
    std::shared_ptr<ThreadedRendererState> state;
    ResourceId resource;
};
}  // namespace

std::expected<void, StarException>
ThreadedRendererState::capture(List<RenderPrimitive> const& source, Command& command) {
    auto& slot = writing();
    auto firstPrimitive = slot.primitives.size();
    auto firstVertex = slot.vertices.size();
    for (auto const& primitive : source) {
        auto result = std::visit(
            [&](auto const& shape) -> std::expected<void, StarException> {
                using Shape = std::remove_cvref_t<decltype(shape)>;
                if constexpr (std::is_same_v<Shape, RenderPoly>) {
                    // The backend ignores degenerate polygons before inspecting textures.
                    if (shape.vertexes.size() <= 2) {
                        slot.primitives.push_back(DetachedRenderPrimitive{0, 0, 0, 2});
                        return {};
                    }
                }
                ResourceId textureId = 0;
                if (shape.texture) {
                    auto proxy = as_ref<ProxyTexture>(*shape.texture);
                    if (!proxy || proxy->get().state.get() != this)
                        return std::unexpected(RendererException(
                            "Render primitive uses a texture from another renderer"));
                    textureId = proxy->get().resource;
                }
                DetachedRenderPrimitive detached;
                detached.texture = textureId;
                detached.first = slot.vertices.size();
                if constexpr (std::is_same_v<Shape, RenderTriangle>) {
                    detached.kind = 0;
                    detached.count = 3;
                    slot.vertices.insert(slot.vertices.end(), {shape.a, shape.b, shape.c});
                } else if constexpr (std::is_same_v<Shape, RenderQuad>) {
                    detached.kind = 1;
                    detached.count = 4;
                    slot.vertices.insert(slot.vertices.end(), {shape.a, shape.b, shape.c, shape.d});
                } else {
                    detached.kind = 2;
                    detached.count = shape.vertexes.size();
                    slot.vertices.insert(slot.vertices.end(), shape.vertexes.begin(),
                                         shape.vertexes.end());
                }
                slot.primitives.push_back(detached);
                return {};
            },
            primitive);
        if (!result) {
            slot.primitives.resize(firstPrimitive);
            slot.vertices.resize(firstVertex);
            return result;
        }
    }
    command.first = firstPrimitive;
    command.count = source.size();
    return {};
}

std::expected<TexturePtr, StarException>
ThreadedRendererState::texture(auto&& image, TextureAddressing addressing,
                               TextureFiltering filtering, ResourceId group) {
    auto command = append(group ? Operation::GroupTexture : Operation::Texture);
    if (!command)
        return std::unexpected(std::move(command.error()));
    ResourceId resource = nextResource++;
    command->get().id = resource;
    command->get().parent = group;
    command->get().addressing = addressing;
    command->get().filtering = filtering;
    command->get().payload = writing().creationImages.size();
    auto const& upload =
        writing().creationImages.emplace_back(std::forward<decltype(image)>(image));
    auto const size = upload_image(upload).size();
    return TexturePtr(
        make_ref<ProxyTexture>(shared_from_this(), resource, size, addressing, filtering));
}

static DetachedRenderGeometry geometry_view(ThreadedRendererState const& state,
                                            CommandSlot const& slot, Command const& command) {
    return {std::span(slot.primitives).subspan(command.first, command.count), slot.vertices,
            state.textures};
}

std::expected<void, StarException> ThreadedRendererState::execute(CommandSlot& slot) {
    std::optional<StarException> synchronousError;
    for (std::size_t index = 0; index != slot.commandCount; ++index) {
        auto const& command = slot.commands[index];
        // Deletions remain executable after a failed device operation. All other
        // commands stop: a failed creation must never turn into a bogus draw.
        bool deletion = command.operation == Operation::DeleteTexture ||
                        command.operation == Operation::DeleteGroup ||
                        command.operation == Operation::DeleteBuffer;
        if (!deletion && (synchronousError || failed.load(std::memory_order_acquire)))
            continue;
        auto result = [&]() -> std::expected<void, StarException> {
            switch (command.operation) {
                case Operation::Begin:
                    return backend->start_frame();
                case Operation::End:
                    return backend->finish_frame();
                case Operation::Resize:
                    return backend->set_screen_size(command.size);
                case Operation::Parameter:
                    {
                        auto const& payload = slot.namedValues[command.payload];
                        return backend->set_effect_parameter(payload.name, payload.parameter);
                    }
                case Operation::Scriptable:
                    {
                        auto const& payload = slot.namedValues[command.payload];
                        return backend->set_effect_scriptable_parameter(payload.effect,
                                                                        payload.name,
                                                                        payload.parameter);
                    }
                case Operation::SharedTexture:
                case Operation::EffectTexture:
                    {
                        auto const& payload = slot.effectImages[command.payload];
                        if (command.operation == Operation::SharedTexture)
                            return backend->set_shared_texture(payload.name, payload.view());
                        return backend->set_effect_texture(payload.name, payload.view());
                    }
                case Operation::Switch:
                    {
                        auto switched =
                            backend->switch_effect_config(slot.namedValues[command.payload].name);
                        if (!switched)
                            return std::unexpected(std::move(switched.error()));
                        return {};
                    }
                case Operation::Scissor:
                    return backend->set_scissor_rect(command.rect);
                case Operation::Texture:
                case Operation::GroupTexture:
                    {
                        auto const& image = upload_image(slot.creationImages[command.payload]);
                        auto created = [&]() -> std::expected<TexturePtr, StarException> {
                            if (command.operation == Operation::Texture)
                                return backend->create_texture(image, command.addressing,
                                                               command.filtering);
                            auto group = groups.find(command.parent);
                            if (group == groups.end())
                                return std::unexpected(
                                    RendererException("Missing detached texture group"));
                            return group->second->create(image);
                        }();
                        if (!created)
                            return std::unexpected(std::move(created.error()));
                        textures.emplace(command.id, std::move(*created));
                        return {};
                    }
                case Operation::Group:
                    {
                        auto created =
                            backend->create_texture_group(command.groupSize, command.filtering);
                        if (!created)
                            return std::unexpected(std::move(created.error()));
                        groups.emplace(command.id, std::move(*created));
                        return {};
                    }
                case Operation::Buffer:
                    {
                        auto created = backend->create_render_buffer();
                        if (!created)
                            return std::unexpected(std::move(created.error()));
                        buffers.emplace(command.id, std::move(*created));
                        return {};
                    }
                case Operation::BufferSet:
                case Operation::Immediate:
                    {
                        auto geometry = geometry_view(*this, slot, command);
                        if (command.operation == Operation::Immediate)
                            return backend->append_immediate(geometry);
                        auto buffer = buffers.find(command.id);
                        if (buffer == buffers.end())
                            return std::unexpected(
                                RendererException("Missing detached render buffer"));
                        return backend->set_render_buffer(buffer->second, geometry);
                    }
                case Operation::DrawBuffer:
                    {
                        auto buffer = buffers.find(command.id);
                        if (buffer == buffers.end())
                            return std::unexpected(
                                RendererException("Missing detached render buffer"));
                        return backend->render_buffer(buffer->second, command.transform);
                    }
                case Operation::Embers:
                    return backend->render_embers(std::span(slot.embers)
                                                      .subspan(command.first, command.count),
                                                  {command.transform[0][2],
                                                   command.transform[1][2]},
                                                  command.transform[0][0], command.transform[1][1]);
                case Operation::TerrainBounce:
                    return backend->render_terrain_bounce(command.number);
                case Operation::Flush:
                    return backend->flush(command.transform);
                case Operation::SizeLimit:
                    backend->set_size_limit_enabled(command.flag);
                    return {};
                case Operation::MultiTexture:
                    backend->set_multi_texturing_enabled(command.flag);
                    return {};
                case Operation::MultiSampling:
                    return backend->set_multi_sampling(command.number);
                case Operation::HDR:
                    return backend->set_main_hdr(command.flag);
                case Operation::FrameSettings:
                    return backend->set_frame_settings(command.number, command.flag);
                case Operation::OutputSettings:
                    return backend->set_output_settings(slot.outputSettings[command.payload]);
                case Operation::DeleteTexture:
                    textures.erase(command.id);
                    return {};
                case Operation::DeleteGroup:
                    groups.erase(command.id);
                    return {};
                case Operation::DeleteBuffer:
                    buffers.erase(command.id);
                    return {};
            }
            std::unreachable();
        }();
        if (!result) {
            if (command.synchronous)
                synchronousError.emplace(std::move(result.error()));
            else
                fail(std::move(result.error()));
        }
    }
    surfaceRevision.store(backend->surface_effect_revision(), std::memory_order_relaxed);
    if (synchronousError)
        return std::unexpected(std::move(*synchronousError));
    return status();
}

ThreadedRenderer::ThreadedRenderer(std::shared_ptr<NativeRenderer> backend,
                                   MainThreadDispatcher& dispatcher)
    : state_(std::make_shared<ThreadedRendererState>(std::move(backend), dispatcher)) {
    inherit_texture_registry(*state_->backend);
}
ThreadedRenderer::~ThreadedRenderer() = default;
Vec2U ThreadedRenderer::screen_size() const {
    return state_->screen;
}
std::uint64_t ThreadedRenderer::surface_effect_revision() const {
    if (state_->failed.load(std::memory_order_acquire) ||
        !state_->active.load(std::memory_order_acquire))
        return 0;
    // Only a possible target replacement needs to wait for Begin before
    // reusing pixels. On stable frames the GPU slot wait stays on the consumer.
    if (state_->surfaceBarrierPending &&
        (can_cache_terrain_pass(false) || can_cache_terrain_pass(true))) {
        if (auto ordered = state_->barrier(); !ordered) {
            state_->fail(std::move(ordered.error()));
            return 0;
        }
    }
    return state_->surfaceRevision.load(std::memory_order_relaxed);
}
std::optional<RectI> ThreadedRenderer::scissor_rect() const {
    return state_->scissor;
}
List<RenderPrimitive>& ThreadedRenderer::immediate_primitives() {
    return state_->immediate;
}
void ThreadedRenderer::render(RenderPrimitive primitive) {
    state_->immediate.push_back(std::move(primitive));
}

std::expected<void, StarException> ThreadedRenderer::start_frame(bool surfaceStable) {
    if (state_->preparing || state_->outstanding)
        return std::unexpected(RendererException("A renderer frame is already in flight"));
    auto command = state_->append(Operation::Begin);
    if (!command)
        return std::unexpected(std::move(command.error()));
    state_->preparing = true;
    state_->surfaceBarrierPending = !surfaceStable || state_->writing().resizePending;
    return {};
}
std::expected<void, StarException> ThreadedRenderer::finish_frame() {
    if (!state_->preparing || state_->outstanding)
        return std::unexpected(RendererException("No renderer frame is being prepared"));
    auto command = state_->append(Operation::End);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& slot = state_->writing();
    slot.generation = state_->nextGeneration++;
    state_->outstanding = FrameTicket{slot.generation, state_->producer};
    slot.status.store(SlotStatus::Sealed, std::memory_order_release);
    state_->producer ^= 1;
    state_->preparing = false;
    state_->surfaceBarrierPending = false;
    return {};
}
ThreadedRenderer::FrameTicket ThreadedRenderer::frame_ticket() const {
    return state_->outstanding.value_or(FrameTicket{});
}
std::expected<void, StarException> ThreadedRenderer::consume_frame(FrameTicket ticket) {
    if (!state_->dispatcher.is_main_thread())
        return std::unexpected(RendererException("Renderer consumption requires the main thread"));
    if (ticket.slot >= state_->slots.size())
        return std::unexpected(RendererException("Invalid renderer frame ticket"));
    auto& slot = state_->slots[ticket.slot];
    auto expected = SlotStatus::Sealed;
    if (!slot.status.compare_exchange_strong(expected, SlotStatus::Consuming,
                                             std::memory_order_acq_rel))
        return std::unexpected(RendererException("Renderer frame ticket is not sealed"));
    if (slot.generation != ticket.generation) {
        slot.status.store(SlotStatus::Sealed, std::memory_order_release);
        return std::unexpected(RendererException("Stale renderer frame ticket"));
    }
    auto result = state_->execute(slot);
    slot.status.store(SlotStatus::Consumed, std::memory_order_release);
    return result;
}
std::expected<void, StarException> ThreadedRenderer::retire(FrameTicket ticket) {
    if (!state_->outstanding || *state_->outstanding != ticket)
        return std::unexpected(
            RendererException("Retiring a renderer frame that is not in flight"));
    auto& slot = state_->slots[ticket.slot];
    if (slot.status.load(std::memory_order_acquire) != SlotStatus::Consumed)
        return std::unexpected(RendererException("Retiring a renderer frame before consumption"));
    slot.reset();
    slot.status.store(SlotStatus::Available, std::memory_order_release);
    state_->outstanding.reset();
    return state_->status();
}
std::expected<void, StarException> ThreadedRenderer::drain() {
    if (!state_->active.load(std::memory_order_acquire)) {
        // Main has already destroyed every native owner. Remaining
        // Application/frontend handles can only retire CPU-side storage.
        state_->immediate.clear();
        state_->writing().reset();
        return {};
    }
    // Complete update-time commands or an abandoned preparation without
    // publishing/presenting a synthetic frame. finishFrame also releases the
    // backend immediate buffer's atlas locks after its final flush.
    auto captured = state_->capture_immediate();
    if (!captured) {
        state_->fail(std::move(captured.error()));
        state_->immediate.clear();
    }
    state_->writing().append(Operation::End);
    state_->preparing = false;
    return state_->barrier();
}
std::expected<void, StarException> ThreadedRenderer::release_resources() {
    if (!state_->dispatcher.is_main_thread())
        return std::unexpected(RendererException("Renderer release requires the main thread"));
    auto result = state_->status();
    state_->active.store(false, std::memory_order_release);
    state_->buffers.clear();
    state_->textures.clear();
    state_->groups.clear();
    state_->backend.reset();
    return result;
}

std::expected<void, StarException> ThreadedRenderer::set_screen_size(Vec2U size) {
    auto command = state_->append(Operation::Resize);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().size = size;
    state_->writing().resizePending = true;
    state_->screen = size;
    return {};
}
std::expected<void, StarException>
ThreadedRenderer::set_resource_budget(ResourceBudget const& budget,
                                      std::shared_ptr<ResourceLedger> ledger) {
    if (auto ready = state_->status(); !ready)
        return ready;
    if (auto captured = state_->capture_immediate(); !captured)
        return captured;
    return state_->dispatcher.invoke([&] {
        if (auto ordered = state_->synchronize(); !ordered)
            return ordered;
        return state_->backend->set_resource_budget(budget, std::move(ledger));
    });
}
std::expected<void, StarException> ThreadedRenderer::load_config(Json const& config) {
    if (auto ready = state_->status(); !ready)
        return ready;
    if (auto captured = state_->capture_immediate(); !captured)
        return captured;
    auto result = state_->dispatcher.invoke([&] {
        if (auto ordered = state_->synchronize(); !ordered)
            return ordered;
        auto loaded = state_->backend->load_config(config);
        if (loaded)
            inherit_texture_registry(*state_->backend);
        return loaded;
    });
    // Config reload is an ordered, quiescent boundary for stale effect-upload
    // caches. Do not shrink streaming storage during ordinary frames.
    if (result) {
        surfaceCulling = {};
        state_->knownEffects.clear();
        state_->knownEffects["internal"] = true;
        for (auto& slot : state_->slots)
            slot.effectImages.clear();
    }
    return result;
}
std::expected<void, StarException>
ThreadedRenderer::load_effect_config(String const& name, Json const& config,
                                     StringMap<String> const& shaders) {
    if (auto ready = state_->status(); !ready)
        return ready;
    if (auto captured = state_->capture_immediate(); !captured)
        return captured;
    // The worker waits for invoke; no shader source needs to outlive this call.
    auto result = state_->dispatcher.invoke([&] {
        if (auto ordered = state_->synchronize(); !ordered)
            return ordered;
        auto loaded = state_->backend->load_effect_config(name, config, shaders);
        if (loaded) {
            inherit_surface_culling(*state_->backend);
            state_->surfaceRevision.store(state_->backend->surface_effect_revision(),
                                          std::memory_order_relaxed);
        }
        return loaded;
    });
    if (result)
        state_->knownEffects[name] = true;
    return result;
}
std::expected<void, StarException>
ThreadedRenderer::set_effect_parameter(String const& name, RenderEffectParameter const& value) {
    auto command = state_->append(Operation::Parameter);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& payload = state_->writing().named(command->get());
    payload.name = name;
    payload.parameter = value;
    return {};
}
std::expected<void, StarException>
ThreadedRenderer::set_effect_scriptable_parameter(String const& effect, String const& name,
                                                  RenderEffectParameter const& value) {
    auto command = state_->append(Operation::Scriptable);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& payload = state_->writing().named(command->get());
    payload.effect = effect;
    payload.name = name;
    payload.parameter = value;
    // Lua pcall must see authored type errors here, not as a later frame failure.
    command->get().synchronous = true;
    return state_->barrier();
}
std::optional<RenderEffectParameter>
ThreadedRenderer::get_effect_scriptable_parameter(String const& effect, String const& name) {
    return state_->query([&effect, &name](NativeRenderer& backend) {
        return backend.get_effect_scriptable_parameter(effect, name);
    });
}
std::expected<void, StarException> ThreadedRenderer::set_effect_texture(String const& name,
                                                                        ImageView const& image) {
    auto ready = state_->status();
    if (!ready)
        return std::unexpected(std::move(ready.error()));

    auto bytes = Image::size_bytes(image.size, image.format);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    if (image.data.size() != *bytes)
        return std::unexpected(RendererException("Invalid effect texture image byte count"));

    auto captured = state_->capture_immediate();
    if (!captured)
        return std::unexpected(std::move(captured.error()));
    auto& slot = state_->writing();
    auto& payload = slot.effect_image(slot.append(Operation::EffectTexture));
    payload.name = name;
    payload.capture(image);
    return {};
}
std::expected<void, StarException> ThreadedRenderer::publish_texture(String const& name,
                                                                     ImageView const& image) {
    auto command = state_->append(Operation::SharedTexture);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& payload = state_->writing().effect_image(command->get());
    payload.name = name;
    payload.capture(image);
    return {};
}
std::expected<bool, StarException> ThreadedRenderer::switch_effect_config(String const& name) {
    auto command = state_->append(Operation::Switch);
    if (!command)
        return std::unexpected(std::move(command.error()));
    state_->writing().named(command->get()).name = name;
    return state_->knownEffects.find(name) != state_->knownEffects.end();
}
std::expected<void, StarException>
ThreadedRenderer::set_scissor_rect(std::optional<RectI> const& rect) {
    if (rect == state_->scissor)
        return state_->status();
    // Nested, non-painting containers can change clip several times before
    // the first child draws. Never fold past pending primitives or a barrier.
    if (auto ready = state_->status(); !ready)
        return ready;
    auto& slot = state_->writing();
    if (state_->immediate.empty() && slot.commandCount &&
        slot.commands[slot.commandCount - 1].operation == Operation::Scissor) {
        slot.commands[slot.commandCount - 1].rect = rect;
    } else {
        if (auto captured = state_->capture_immediate(); !captured)
            return captured;
        slot.append(Operation::Scissor).rect = rect;
    }
    state_->scissor = rect;
    return {};
}
std::expected<TexturePtr, StarException>
ThreadedRenderer::create_texture(Image const& image, TextureAddressing addressing,
                                 TextureFiltering filtering) {
    return state_->texture(image, addressing, filtering);
}
void ThreadedRenderer::set_size_limit_enabled(bool enabled) {
    auto command = state_->append(Operation::SizeLimit);
    if (!command) {
        state_->fail(std::move(command.error()));
        return;
    }
    command->get().flag = enabled;
}
void ThreadedRenderer::set_multi_texturing_enabled(bool enabled) {
    auto command = state_->append(Operation::MultiTexture);
    if (!command) {
        state_->fail(std::move(command.error()));
        return;
    }
    command->get().flag = enabled;
}
std::expected<void, StarException> ThreadedRenderer::set_multi_sampling(unsigned samples) {
    auto command = state_->append(Operation::MultiSampling);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().number = samples;
    command->get().synchronous = true;
    return state_->barrier();
}
std::expected<void, StarException> ThreadedRenderer::set_main_hdr(bool enabled) {
    auto command = state_->append(Operation::HDR);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().flag = enabled;
    command->get().synchronous = true;
    return state_->barrier();
}
std::expected<void, StarException> ThreadedRenderer::set_frame_settings(unsigned samples,
                                                                        bool hdr) {
    auto command = state_->append(Operation::FrameSettings);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().number = samples;
    command->get().flag = hdr;
    command->get().synchronous = true;
    return state_->barrier();
}
std::expected<void, StarException>
ThreadedRenderer::set_output_settings(RenderOutputSettings const& settings) {
    auto command = state_->append(Operation::OutputSettings);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& values = state_->writing().outputSettings;
    command->get().payload = values.size();
    values.push_back(settings);
    command->get().synchronous = true;
    return state_->barrier();
}
std::expected<std::shared_ptr<TextureGroup>, StarException>
ThreadedRenderer::create_texture_group(TextureGroupSize size, TextureFiltering filtering) {
    auto command = state_->append(Operation::Group);
    if (!command)
        return std::unexpected(std::move(command.error()));
    ResourceId resource = state_->nextResource++;
    command->get().id = resource;
    command->get().groupSize = size;
    command->get().filtering = filtering;
    return std::shared_ptr<TextureGroup>(std::make_shared<ProxyGroup>(state_, resource, filtering));
}
std::expected<std::shared_ptr<RenderBuffer>, StarException>
ThreadedRenderer::create_render_buffer() {
    auto command = state_->append(Operation::Buffer);
    if (!command)
        return std::unexpected(std::move(command.error()));
    ResourceId resource = state_->nextResource++;
    command->get().id = resource;
    return std::shared_ptr<RenderBuffer>(std::make_shared<ProxyBuffer>(state_, resource));
}
std::expected<void, StarException>
ThreadedRenderer::render_buffer(std::shared_ptr<RenderBuffer> const& buffer,
                                Mat3F const& transform) {
    if (!buffer)
        return std::unexpected(RendererException("Cannot render a null render buffer"));
    auto proxy = as_ref<ProxyBuffer>(*buffer);
    if (!proxy || proxy->get().state != state_)
        return std::unexpected(RendererException("Render buffer belongs to another renderer"));
    auto command = state_->append(Operation::DrawBuffer);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().id = proxy->get().resource;
    command->get().transform = transform;
    return {};
}
std::expected<void, StarException> ThreadedRenderer::render_embers(std::span<EmberPose const> poses,
                                                                   Vec2F center, float scale,
                                                                   float pixelRatio) {
    auto command = state_->append(Operation::Embers);
    if (!command)
        return std::unexpected(std::move(command.error()));
    auto& data = state_->writing().embers;
    auto& packet = command->get();
    packet.first = data.size();
    packet.count = poses.size();
    packet.transform[0][0] = scale;
    packet.transform[1][1] = pixelRatio;
    packet.transform[0][2] = center.x();
    packet.transform[1][2] = center.y();
    data.insert(data.end(), poses.begin(), poses.end());
    return {};
}

std::expected<void, StarException> ThreadedRenderer::render_terrain_bounce(unsigned dirtyMask) {
    auto command = state_->append(Operation::TerrainBounce);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().number = dirtyMask;
    return {};
}
std::expected<void, StarException> ThreadedRenderer::flush(Mat3F const& transform) {
    auto command = state_->append(Operation::Flush);
    if (!command)
        return std::unexpected(std::move(command.error()));
    command->get().transform = transform;
    return {};
}
}  // namespace Star
