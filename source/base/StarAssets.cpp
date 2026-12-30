import std;
import star.algorithm;
import star.optional;
import star.format;
import star.output_proxy;
import star.json;
import star.json_diagnostic;
import star.json_fields;
import star.json_extra;
import star.ordered_map;
import star.rect;
import star.bi_map;
import star.thread;
import star.ref_ptr;
import star.list;
import star.image;
import star.image_processing;
import star.hash;
import star.map;
import star.set;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.file;
import star.io_device;
import star.string;
import star.json_parser;
import star.json_builder;
import star.logging;
import star.random;
import star.font;
import star.audio;

import star.lexical_cast;
import star.data_stream_devices;
import star.lua;
import star.path_embed;
import star.buffer;

import star.asset_dependencies;
import star.asset_changes;
import star.resource_budget;
import star.assets;
import star.asset_source;
import star.directory_asset_source;
import star.image_lua_bindings;
import star.utility_lua_bindings;

import star.sha256;
import star.memory_asset_source;
import star.packed_asset_source;
import star.json_patch;

import star.byte_array;
import star.vector;
import star.version;
namespace Star {

namespace {
// A patch can re-enter Assets while the asset mutex is released, and even
// enter another service. Keep the task chain on the stack, not the heap.
struct LoadEpochScope {
    using Link = std::optional<std::reference_wrapper<LoadEpochScope const>>;
    static inline constinit thread_local Link gActive;

    LoadEpochScope(Assets const& owner, std::uint64_t epoch)
        : service(owner),
          epoch(epoch),
          previous(gActive) {
        gActive.emplace(std::cref(*this));
    }
    LoadEpochScope(LoadEpochScope const&) = delete;
    LoadEpochScope& operator=(LoadEpochScope const&) = delete;
    ~LoadEpochScope() {
        gActive = previous;
    }

    Assets const& service;
    std::uint64_t const epoch;
    Link const previous;
};

std::unexpected<StarException> superseded_load() {
    return std::unexpected<StarException>(AssetException("Asset loading superseded by reload"));
}
}  // namespace

std::uint64_t Assets::current_load_epoch_() const {
    for (auto scope = LoadEpochScope::gActive; scope; scope = scope->get().previous)
        if (std::addressof(scope->get().service) == this)
            return scope->get().epoch;
    return loadEpoch_;
}

template <typename T>
concept cached_asset_data =
    std::same_as<T, Assets::JsonData> || std::same_as<T, Assets::ImageData> ||
    std::same_as<T, Assets::AudioData> || std::same_as<T, Assets::FontData> ||
    std::same_as<T, Assets::BytesData>;

template <cached_asset_data T>
static std::optional<std::reference_wrapper<T>> cached_data_ref(Assets::AssetData& data) noexcept {
    if (data.type != T::KIND)
        return std::nullopt;
    return std::ref(static_cast<T&>(data));
}

// An empty diagnostic means the base path is valid.
static std::optional<std::string_view> validate_base_path(std::string_view const& basePath) {
    if (basePath.empty() || basePath[0] != '/')
        return "Path '<path>' must be absolute";

    bool first = true;
    bool slashed = true;
    bool dotted = false;
    for (auto c : basePath) {
        if (c == '/') {
            if (!first) {
                if (slashed)
                    return "Path '<path>' contains consecutive //, not allowed";
                else if (dotted)
                    return "Path '<path>' '.' and '..' not allowed";
            }
            slashed = true;
            dotted = false;
        } else if (c == ':') {
            if (slashed)
                return "Path '<path>' has ':' after directory";
            break;
        } else if (c == '?') {
            if (slashed)
                return "Path '<path>' has '?' after directory";
            break;
        } else {
            slashed = false;
            dotted = c == '.';
        }
        first = false;
    }
    if (slashed)
        return "Path '<path>' cannot be a file";

    return std::nullopt;
}

[[nodiscard]] static std::expected<void, StarException>
validate_path(AssetPath const& components, bool canContainSubPath, bool canContainDirectives) {
    if (auto error = validate_base_path(components.basePath.utf8())) {
        std::array<std::pair<std::string_view, std::string_view>, 1> tags{
            {{"path", components.basePath.utf8()}}};
        auto text = Star::format_tags(*error, tags);
        if (!text)
            return std::unexpected(std::move(text.error()));
        return std::unexpected(AssetException(std::move(*text)));
    }
    if (!canContainSubPath && components.subPath)
        return std::unexpected(
            AssetException::format("Path '{}' cannot contain sub-path", components));
    if (!canContainDirectives && !components.directives.empty())
        return std::unexpected(
            AssetException::format("Path '{}' cannot contain directives", components));
    return {};
}

static std::expected<EmbeddedData, StarException>
read_embedded(String const& path, bool allowed, DecodeMode mode = DecodeMode::Asset) {
    if (!allowed)
        return std::unexpected(
            AssetException("Embedded assets are disabled by safe.allowRemoteAssets"));
    auto data = decode_embedded_data(path, mode);
    if (!data)
        return std::unexpected(AssetException("Invalid embedded asset", data.error()));
    return data;
}

// Only a confirmed vanished directory entry is optional. A dangling symlink,
// permission failure, corrupt package or unreadable existing file stays an error.
static std::expected<std::optional<ByteArray>, StarException>
read_patch(AssetSource& source, String const& path, Logger& logger) {
    AssetReadScope::record(path);
    auto bytes = source.read(path);
    if (bytes)
        return std::optional<ByteArray>(std::move(*bytes));
    if (bytes.error().is<IOException>()) {
        if (auto filesystem = source.missing_file_path(path)) {
            if (auto logged = logger.warn("Skipping vanished patch '{}' ({})", path, *filesystem);
                !logged)
                return std::unexpected(std::move(logged.error()));
            return std::nullopt;
        }
    }
    return std::unexpected(std::move(bytes.error()));
}

namespace {
std::string_view provider_field(AssetSource const& source, String const& key) {
    if (auto value = source.metadata().find_ref(key);
        value && value->get().is_type(Json::Type::String))
        return value->get().string_ref()->get().utf8();
    return {};
}

std::string describe_provider(std::optional<std::reference_wrapper<String const>> sourcePath,
                              std::string_view friendlyName, std::string_view name) {
    auto result = sourcePath ? Star::format("asset source '{}'", sourcePath->get())
                             : std::string("unregistered asset source");
    if (!friendlyName.empty())
        result += Star::format(", friendlyName '{}'", friendlyName);
    if (!name.empty())
        result += Star::format(", name '{}'", name);
    return result;
}
}  // namespace

std::string
Assets::source_diagnostic(AssetSource const& source,
                          std::optional<std::reference_wrapper<String const>> sourcePath) {
    return describe_provider(sourcePath, provider_field(source, "friendlyName"),
                             provider_field(source, "name"));
}

struct AssetOrigin::Provider {
    String path;
    std::string friendlyName;
    std::string name;
};

std::string AssetOrigin::provider_diagnostic() const {
    return describe_provider(std::cref(provider->path), provider->friendlyName, provider->name);
}

std::shared_ptr<AssetOrigin const> Assets::origin(String const& path) const {
    if (AssetPath::is_embedded(path))
        return {};
    if (path.utf8().find_first_of(":?") != std::string::npos)
        return origin(AssetPath::split(path).basePath);
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return {};
    std::lock_guard lock(assetsMutex_);
    auto file = files_.find_ref(*key);
    if (!file)
        return {};
    auto const& descriptor = file->get();
    auto const& source = descriptor.source;
    auto& provider = originProviders_[source];
    if (!provider) {
        auto sourcePath = assetSourcePaths_.find_left_ref(source);
        if (!sourcePath)
            return {};
        provider =
            std::make_shared<AssetOrigin::Provider const>(sourcePath->get(),
                                                          std::string(
                                                              provider_field(*source,
                                                                             "friendlyName")),
                                                          std::string(
                                                              provider_field(*source, "name")));
    }
    return std::make_shared<AssetOrigin const>(descriptor.sourceName, provider);
}

std::shared_ptr<AssetOrigin const> Assets::reference_origin(Json const& value,
                                                            String const& directory) const {
    if (!value.is_type(Json::Type::String))
        return AssetReferenceScope::current();
    auto const& path = value.string_ref()->get();
    return origin(AssetPath::relative_to(directory, path));
}

// Asset scripts are loaded from a particular package, not necessarily the
// winning provider of their virtual path. Resolve only on an actual failure.
struct AssetScript {
    static inline constinit thread_local std::optional<std::reference_wrapper<AssetScript const>>
        gActive;
    String const& path;
    AssetSource const& source;
    std::optional<std::reference_wrapper<String const>> package;
    decltype(gActive) previous;

    AssetScript(String const& path, AssetSource const& source,
                std::optional<std::reference_wrapper<String const>> package)
        : path(path),
          source(source),
          package(package),
          previous(gActive) {
        gActive.emplace(std::cref(*this));
    }
    AssetScript(AssetScript const&) = delete;
    AssetScript& operator=(AssetScript const&) = delete;
    ~AssetScript() {
        gActive = previous;
    }
};

static ImageScriptSource image_call(std::optional<std::size_t> group, AssetPath const& path) {
    auto const& groups = path.directives.list();
    if (group && *group < groups.size()) {
        if (auto call = groups[*group].script_source())
            return call;
    }
    return path.script;
}

static void attach_request(ExceptionSummary& summary,
                           std::shared_ptr<AssetOrigin const> const& origin,
                           AssetRenderContext const& render, ImageScriptSource const& script) {
    if (script && !summary.imageCall) {
        summary.imageCall = script;
        if (auto active = AssetScript::gActive;
            active && script->provider.empty() && active->get().path.utf8() == script->source) {
            auto site = std::make_shared<ExceptionSummary::ImageCall>(*script);
            site->provider = Assets::source_diagnostic(active->get().source, active->get().package);
            summary.imageCall = std::move(site);
        }
    }
    if (origin && summary.referrer.empty() && summary.asset != origin->path.utf8()) {
        summary.referrer = origin->path.utf8();
        summary.referrerProvider = origin->provider_diagnostic();
    }
    if (!summary.render && (!render.type.empty() || render.part)) {
        auto detail = std::make_shared<ExceptionSummary::RenderDetail>();
        detail->type = render.type;
        detail->id = render.id;
        if (render.master)
            detail->mode = *render.master ? "Master" : "Slave";
        detail->layer = render.layer;
        detail->layerName = render.layerName;
        if (render.part) {
            detail->part = render.part->name;
            detail->slot = render.part->slot;
            detail->item = render.part->item;
        }
        summary.render = std::move(detail);
    }
}

// Attach a caller only to the diagnostic being delivered. A cached decoder
// failure is shared by every definition that requests the same locator.
static StarException with_referrer(StarException error,
                                   std::shared_ptr<AssetOrigin const> const& origin,
                                   AssetRenderContext const& render = AssetRenderScope::current(),
                                   ImageScriptSource const& script = {}) {
    if (!origin && render.type.empty() && !render.part && !script)
        return error;
    auto summary = *error.diagnostic_summary();
    attach_request(summary, origin, render, script);
    return std::move(error).with_summary(std::move(summary));
}

static StarException with_request(StarException error, AssetPath const& path) {
    auto script = image_call(error.diagnostic_summary()->directiveGroup, path);
    return with_referrer(std::move(error), path.referrer, path.render, script);
}

namespace {
constexpr std::size_t MAX_MEDIA_CALLERS = 8;

bool same_script(ImageScriptSource const& a, ImageScriptSource const& b) {
    return a == b || (a && b && *a == *b);
}

struct MediaCaller {
    std::shared_ptr<AssetOrigin const> origin;
    AssetRenderContext render;
    ImageScriptSource script;

    bool known() const {
        return origin || !render.type.empty() || render.part || script;
    }

    bool operator==(MediaCaller const& other) const {
        auto const& a = render;
        auto const& b = other.render;
        return a.id == b.id && a.type == b.type && a.master == b.master && a.layer == b.layer &&
               a.layerName == b.layerName &&
               (a.part == b.part ||
                (a.part && b.part && a.part->name == b.part->name && a.part->slot == b.part->slot &&
                 a.part->item == b.part->item)) &&
               (origin == other.origin ||
                (origin && other.origin && origin->provider == other.origin->provider &&
                 origin->path == other.origin->path)) &&
               same_script(script, other.script);
    }
};
}  // namespace

// Keep prospective callers only on collisions. The queue key already owns the
// first one. Don't copy a potentially embedded PNG or parse any directives.
void Assets::QueueEntry::join(AssetPath const& first, AssetPath const& path) {
    // One extra witness lets even an anonymous first load report truncation.
    if (waiters.size() > MAX_MEDIA_CALLERS)
        return;
    MediaCaller caller{path.referrer, path.render, path.script};
    auto const& groups = path.directives.list();
    if (!caller.known() && std::ranges::none_of(groups, [](Directives const& group) {
            return bool(group.script_source());
        }))
        return;
    auto same = [&](AssetPath const& other) {
        if (caller != MediaCaller{other.referrer, other.render, other.script})
            return false;
        return std::ranges::equal(groups, other.directives.list(),
                                  [](Directives const& a, Directives const& b) {
                                      return same_script(a.script_source(), b.script_source());
                                  });
    };
    if (same(first) || std::ranges::any_of(waiters, same))
        return;
    auto& waiter = waiters.emplace_back();
    waiter.referrer = path.referrer;
    waiter.render = path.render;
    waiter.script = path.script;
    waiter.directives = path.directives;
}

// A receipt may outlive the recent-error window or even a complete reload.
// A blend can depend on several failed images, each with its own caller set.
// Only the owning generation reads or mutates these sets, under assetsMutex_.
struct Assets::MediaReport {
    struct Failure {
        std::uint64_t number;
        std::string label;
        std::vector<MediaCaller> callers;
        bool truncated = false;

        void observe(MediaCaller const& caller, MediaLog& messages) {
            if (truncated || !caller.known() || std::ranges::find(callers, caller) != callers.end())
                return;
            auto summary = std::make_shared<ExceptionSummary>();
            if (callers.size() == MAX_MEDIA_CALLERS) {
                truncated = true;
                summary->category = std::format("Media #{}: further requesters omitted (limit {})",
                                                number, MAX_MEDIA_CALLERS);
            } else {
                summary->category = std::format("Additional requester for media #{}", number);
                attach_request(*summary, caller.origin, caller.render, caller.script);
                callers.push_back(caller);
            }
            summary->asset = label;
            messages.push_back(std::move(summary));
        }
    };
    struct Link {
        std::shared_ptr<Failure> failure;
        std::optional<std::size_t> group;
    };
    std::weak_ptr<MediaEpoch const> epoch;
    std::vector<Link> links;
    bool dependencyFailed = false;

    void start(Assets const& assets, AssetId const& id, StarException const& error,
               bool placeholder, MediaLog& messages);

    void inherit(MediaReport const& child, std::optional<std::size_t> group) {
        for (auto const& link : child.links)
            links.push_back({link.failure, group ? group : link.group});
    }

    void observe(AssetPath const& path, MediaLog& messages, bool capture = false) const {
        for (auto const& link : links) {
            if (link.failure->truncated)
                continue;
            MediaCaller caller{path.referrer, path.render, image_call(link.group, path)};
            if (capture) {
                if (!caller.origin)
                    caller.origin = AssetReferenceScope::current();
                AssetRenderScope::capture(caller.render);
                if (!caller.script)
                    caller.script = ImageScriptScope::current();
            }
            link.failure->observe(caller, messages);
        }
    }
};

// Only plain decoder failures are interchangeable. Script, patch and nested
// diagnostics carry extra provenance; leave their identity to the logger.
// Provider resolution is stable within an asset generation.
struct Assets::MediaEpoch {
    struct Entry {
        AssetType type;
        std::string path;
        std::optional<String> frame;
        std::string category, operation, reason;
        bool debug;
        std::shared_ptr<MediaReport::Failure> failure;
        std::uint64_t count = 1;
    };
    static constexpr std::size_t CAPACITY = 128;
    std::vector<Entry> recent;
    std::size_t next = 0;

    void remember(Entry entry) {
        if (recent.size() < CAPACITY)
            recent.push_back(std::move(entry));
        else {
            recent[next] = std::move(entry);
            next = (next + 1) % CAPACITY;
        }
    }
};

static std::string media_label(AssetPath const& path) {
    auto label = [](std::string_view text, std::size_t limit) {
        auto prefix = ExceptionSummary::prefix(text, limit);
        std::string result(prefix);
        if (prefix.size() != text.size())
            result += "...";
        return result;
    };
    auto result = label(path.basePath.utf8(), 256);
    if (path.subPath)
        result += ':' + label(path.subPath->utf8(), 128);
    return result;
}

void Assets::MediaReport::start(Assets const& assets, AssetId const& id, StarException const& error,
                                bool placeholder, MediaLog& messages) {
    if (!assets.mediaEpoch_)
        assets.mediaEpoch_ = std::make_shared<MediaEpoch>();
    auto& history = *assets.mediaEpoch_;
    auto const& path = id.path;
    auto const& summary = *error.diagnostic_summary();
    bool debug = assets.logger_.loggable(LogLevel::Debug);
    bool groupable = summary.kind == ExceptionSummaryKind::Resource && summary.media &&
                     summary.asset == path.basePath.utf8() && summary.patch.empty() &&
                     summary.locations.empty() && !summary.json && !summary.triggers &&
                     !summary.entity && summary.asset.size() <= 512 &&
                     (!path.subPath || path.subPath->utf8().size() <= 128) &&
                     summary.operation.size() <= 64 && summary.reason.size() <= 1024 &&
                     !summary.reason.empty() &&
                     (!path.directives || (summary.directiveGroup && !summary.operation.empty()));
    if (groupable) {
        for (auto& entry : history.recent) {
            if (entry.type != id.type || entry.debug != debug || entry.path != summary.asset ||
                entry.frame != path.subPath || entry.category != summary.category ||
                entry.operation != summary.operation || entry.reason != summary.reason)
                continue;
            links.push_back({entry.failure, summary.directiveGroup});
            // Count failed loads only. A draw of an existing placeholder is not a retry.
            if (entry.count != std::numeric_limits<std::uint64_t>::max() && ++entry.count >= 64 &&
                std::has_single_bit(entry.count)) {
                auto notice = std::make_shared<ExceptionSummary>();
                notice->category = std::format("Media #{}: {} failed loads ({} repeats)",
                                               entry.failure->number, entry.count, entry.count - 1);
                notice->asset = entry.failure->label;
                messages.emplace_back(std::move(notice));
            }
            return;
        }
    }

    static std::atomic<std::uint64_t> next{1};
    auto failure = std::make_shared<Failure>();
    failure->number = next.fetch_add(1, std::memory_order_relaxed);
    failure->label = media_label(path);
    auto script = image_call(summary.directiveGroup, path);
    MediaCaller caller{AssetReferenceScope::current(), AssetRenderScope::current(),
                       script ? script : ImageScriptScope::current()};
    if (caller.known())
        failure->callers.push_back(caller);
    links.push_back({failure, summary.directiveGroup});
    if (groupable && (debug || assets.logger_.loggable(LogLevel::Error)))
        history.remember({id.type, summary.asset, path.subPath, summary.category, summary.operation,
                          summary.reason, debug, failure});

    // Bound normal log output without materializing a long directive string.
    std::size_t bytes = 0, count = 0;
    for (auto const& group : path.directives.list()) {
        bytes += group.maybe_string()->get().utf8().size();
        count += group.entries().size();
    }
    bool compact = bytes > 256 || path.basePath.utf8().size() > 256 ||
                   (path.subPath && path.subPath->utf8().size() > 128);
    auto locator = compact ? failure->label : Star::format("{}", path);
    if (compact && count)
        locator += std::format(" [{} directives, hash {:016x}]", count, path.directives.hash());
    auto operation =
        placeholder
            ? std::format("Could not load {} asset '{}', using placeholder default. [media #{}]",
                          id.type == AssetType::Image ? "image" : "audio", locator, failure->number)
            : std::format("Error loading asset: {} [media #{}]", locator, failure->number);
    auto diagnostic = with_referrer(error, caller.origin, caller.render, caller.script);
    // Some parsers echo the input in their reason. Shorten only the log copy,
    // never the error returned to a script or stored in the asset cache.
    if (summary.reason.size() > 512 || summary.asset.size() > 512) {
        auto limited = *diagnostic.diagnostic_summary();
        auto shorten = [](std::string& field) {
            if (field.size() > 512) {
                field.resize(ExceptionSummary::prefix(field, 512).size());
                field += "...";
            }
        };
        shorten(limited.reason);
        shorten(limited.asset);
        diagnostic = std::move(diagnostic).with_summary(std::move(limited));
    }
    if (compact && debug)
        diagnostic =
            std::move(diagnostic).with_context(Star::format("Full media locator: {}", path));
    messages.emplace_back(MediaError{std::move(operation), std::move(diagnostic), failure->number});
}

void Assets::collect_waiters_(AssetId const& id, MediaTrace const& trace,
                              MediaLog& messages) const {
    // A synchronous request or a recursive dependency can overtake the queue.
    auto queued = queue_.find(id);
    trace->observe(id.path, messages, true);
    trace->observe(queued->first.path, messages);
    for (auto const& waiter : queued->second.waiters)
        trace->observe(waiter, messages);
    queued->second.waiters.clear();
}

std::expected<void, StarException> Assets::deliver_media_log_(MediaLog const& messages) const {
    for (auto const& message : messages) {
        if (std::holds_alternative<MediaError>(message)) {
            auto const& [operation, error, number] = std::get<MediaError>(message);
            if (auto logged = logger_.error_exception(operation, ExceptionDiagnostic(error));
                !logged) {
                std::lock_guard lock(assetsMutex_);
                if (mediaEpoch_)
                    std::erase_if(mediaEpoch_->recent, [number](auto const& entry) {
                        return entry.failure->number == number;
                    });
                return logged;
            }
        } else {
            auto const& summary = std::get<std::shared_ptr<ExceptionSummary const>>(message);
            if (auto logged = logger_.error("{}", exception_summary(summary)); !logged)
                return logged;
        }
    }
    return {};
}

std::expected<void, StarException> Assets::report_media_request(MediaTrace const& trace,
                                                                AssetPath const& path) const {
    if (!trace)
        return {};
    MediaLog messages;
    {
        std::lock_guard lock(assetsMutex_);
        if (!mediaEpoch_ || trace->epoch.lock() != mediaEpoch_)
            return {};
        trace->observe(path, messages, true);
    }
    return deliver_media_log_(messages);
}

StarException Assets::with_asset_context(StarException error, String const& path,
                                         std::string_view operation) const {
    auto const& current = *error.diagnostic_summary();
    bool addAsset = current.asset.empty();
    bool addOperation = current.operation.empty() && !operation.empty();
    bool addProvider = current.assetProvider.empty() && (addAsset || current.asset == path.utf8());
    if (!addAsset && !addOperation && !addProvider)
        return error;
    std::string provider;
    auto summary = current;
    if (addProvider) {
        // A JSON selector identifies the input, but only its base file has a provider.
        auto descriptor = path.utf8().contains(':')
                              ? asset_descriptor(AssetPath::split(path).basePath)
                              : asset_descriptor(path);
        if (descriptor && *descriptor) {
            auto describe = [&](auto const& source) {
                auto sourcePath = asset_source_path(source);
                return source_diagnostic(*source,
                                         sourcePath
                                             ? std::optional<std::reference_wrapper<String const>>(
                                                   std::cref(*sourcePath))
                                             : std::nullopt);
            };
            provider = describe((*descriptor)->source);
            if (summary.json && !(*descriptor)->patchSources.empty()) {
                auto detail = std::make_shared<ExceptionSummary::JsonDetail>(*summary.json);
                for (auto const& [patch, source] : (*descriptor)->patchSources)
                    detail->patchSources.emplace_back(patch.utf8(), describe(source));
                summary.json = std::move(detail);
            }
        }
    }
    if (!addAsset && !addOperation && provider.empty())
        return error;
    if (addAsset)
        summary.asset = path.utf8();
    if (addOperation)
        summary.operation = operation;
    if (addAsset || !provider.empty()) {
        auto context = provider.empty()
                           ? Star::format("{} '{}'", operation, path)
                           : Star::format("{} '{}' from {}", operation, path, provider);
        error = std::move(error).with_context(std::move(context));
    }
    if (!provider.empty())
        summary.assetProvider = std::move(provider);
    return std::move(error).with_summary(std::move(summary));
}

StarException Assets::with_original_declaration(StarException error, String const& path,
                                                std::string_view operation) const {
    auto original =
        with_asset_context(StarException("Original declaration", false), path, operation);
    auto const& provider = original.diagnostic_summary()->assetProvider;
    if (!provider.empty()) {
        auto summary = *error.diagnostic_summary();
        summary.reason += "; first declaration provider: ";
        summary.reason += provider;
        error = std::move(error).with_summary(std::move(summary));
    }
    return std::move(error).with_related(original, "Original declaration");
}

static void add_summary_source(ExceptionSummary& summary, std::string_view source,
                               std::string_view provider) {
    for (auto& location : summary.locations) {
        if (location.source == source &&
            (location.provider.empty() || location.provider == provider)) {
            if (location.provider.empty())
                location.provider = provider;
            return;
        }
    }
    summary.locations.push_back({std::string(source), -1, std::string(provider)});
}

static StarException resource_failure(StarException error, String const& path) {
    auto const& current = *error.diagnostic_summary();
    if (current.kind != ExceptionSummaryKind::Native && !current.asset.empty())
        return error;
    auto summary = *error.diagnostic_summary();
    if (summary.kind == ExceptionSummaryKind::Native)
        summary.kind = ExceptionSummaryKind::Resource;
    if (summary.asset.empty())
        summary.asset = path.utf8();
    return std::move(error).with_summary(std::move(summary));
}

StarException Assets::media_failure_(StarException error, String const& path,
                                     String const& frames) const {
    auto const& current = *error.diagnostic_summary();
    if (current.media)
        return error;
    // Keep the innermost failed dependency, including the actual Lua patch target.
    bool const framesTarget = !frames.empty() && current.asset == frames.utf8();
    if (!current.asset.empty() && current.asset != path.utf8() && !framesTarget)
        return error;

    // As in read_image_, consult the installed index directly. The caller may
    // already hold assetsMutex_; diagnostics must not register new asset reads.
    auto describe = [&](auto const& source) {
        return source_diagnostic(*source, assetSourcePaths_.find_left_ref(source));
    };
    auto resolve = [&](String const& file, std::string& provider, auto& patches) {
        if (AssetPath::is_embedded(file))
            return;
        auto key = CaseInsensitiveStringView::create(file);
        if (!key)
            return;
        auto descriptor = files_.find_ref(*key);
        if (!descriptor)
            return;
        if (provider.empty())
            provider = describe(descriptor->get().source);
        if (current.patch.empty()) {
            for (auto const& [patch, source] : descriptor->get().patchSources)
                patches.emplace_back(patch.utf8(), describe(source));
        }
    };
    auto summary = current;
    if (summary.kind == ExceptionSummaryKind::Native)
        summary.kind = ExceptionSummaryKind::Resource;
    if (summary.asset.empty())
        summary.asset = path.utf8();
    auto media = std::make_shared<ExceptionSummary::MediaDetail>();
    resolve(framesTarget ? frames : path, summary.assetProvider, media->patchSources);
    if (!frames.empty() && !framesTarget) {
        media->frames = frames.utf8();
        resolve(frames, media->framesProvider, media->framePatchSources);
    }
    summary.media = std::move(media);
    return std::move(error).with_summary(std::move(summary));
}

static StarException script_source_failure(StarException error, String const& path,
                                           std::string const& provider) {
    if (std::ranges::any_of(error.diagnostic_summary()->locations,
                            [&](ExceptionSummary::Location const& location) {
                                return location.source == path.utf8() &&
                                       location.provider == provider;
                            }))
        return error;
    auto summary = *error.diagnostic_summary();
    add_summary_source(summary, path.utf8(), provider);
    return std::move(error).with_summary(std::move(summary));
}

static StarException
lua_patch_failure(StarException error, String const& targetPath, String const& patchPath,
                  AssetSource const& source,
                  std::optional<std::reference_wrapper<String const>> sourcePath) {
    auto provider = Assets::source_diagnostic(source, sourcePath);
    auto const& current = *error.diagnostic_summary();
    auto patchBasePath = AssetPath::remove_sub_path(patchPath);
    bool changeKind = current.kind != ExceptionSummaryKind::PatchSyntax &&
                      current.kind != ExceptionSummaryKind::PatchRuntime;
    bool changePatch = current.patch.empty();
    bool changeSource =
        std::ranges::none_of(current.locations, [&](ExceptionSummary::Location const& location) {
            return location.source == patchBasePath.utf8() && location.provider == provider;
        });
    if (changeKind || changePatch || changeSource) {
        auto summary = current;
        if (changeKind)
            summary.kind = current.kind == ExceptionSummaryKind::ScriptSyntax
                               ? ExceptionSummaryKind::PatchSyntax
                               : ExceptionSummaryKind::PatchRuntime;
        if (changePatch) {
            summary.asset = targetPath.utf8();
            summary.patch = patchPath.utf8();
            summary.patchProvider = provider;
        }
        if (changeSource)
            add_summary_source(summary, patchBasePath.utf8(), provider);
        error = std::move(error).with_summary(std::move(summary));
    }
    return std::move(error).with_context(
        Star::format("Lua patch provider: target '{}', patch '{}', {}", targetPath, patchPath,
                     provider));
}

std::expected<std::optional<RectU>, StarException>
FramesSpecification::get_rect(String const& frame) const {
    if (auto alias = aliases.find_ref(frame)) {
        if (auto rect = frames.find_ref(alias->get()))
            return std::optional<RectU>(rect->get());
        return std::unexpected(AssetException(
            Star::format("No such frame '{}' found for alias '{}'", alias->get(), frame)));
    } else {
        return frames.maybe(frame);
    }
}

std::expected<Json, StarException> FramesSpecification::to_json() const {
    auto aliasJson = json_from_map(aliases);
    if (!aliasJson)
        return aliasJson;
    auto frameJson = json_from_map_v(frames, json_from_rectu);
    if (!frameJson)
        return frameJson;
    return JsonObject{{"aliases", std::move(*aliasJson)},
                      {"frames", std::move(*frameJson)},
                      {"file", framesFile}};
}

Assets::Assets(Logger& logger) : logger_(logger) {}

std::shared_ptr<AssetSource> Assets::physical_source_(String const& path, bool directory) const {
    auto source = assetSourcePaths_.find_right_ref(path);
    // The same map includes generated memory sources; never cast one of
    // those to a directory merely because it also has a byte snapshot.
    if (!source || !assetSources_.contains(path))
        return {};
    auto snapshot = source->get()->snapshot_();
    using Directory = std::reference_wrapper<AssetSource::Entries const>;
    using Packed = std::reference_wrapper<File::Revision const>;
    if (directory ? std::holds_alternative<Directory>(snapshot)
                  : std::holds_alternative<Packed>(snapshot))
        return source->get();
    return {};
}

namespace {
// The dirty list contains native names, not virtual paths. A provider or
// ancestor event, metadata change or ambiguous spelling requires rediscovery
// before duplicate names, dependencies and priorities are resolved.
std::optional<StringList> provider_changes(String const& root, StringList const& dirty) {
    auto childOf = [](std::string_view file, std::string_view parent) {
        return file.size() > parent.size() && file.starts_with(parent) &&
               file[parent.size()] == '/';
    };
    StringList result;
    for (auto const& file : dirty) {
        if (file == root || childOf(root.utf8(), file.utf8()))
            return {};
        if (!childOf(file.utf8(), root.utf8()))
            continue;
        auto name = std::string_view(file.utf8()).substr(root.utf8_size());
        if (name.find_first_of("\\:") != name.npos)
            return {};
        String path(name);
        auto metadata = path.equals("/_metadata", String::CaseInsensitive);
        auto dotMetadata = path.equals("/.metadata", String::CaseInsensitive);
        if (!metadata || !dotMetadata || *metadata || *dotMetadata)
            return {};
        result.push_back(std::move(path));
    }
    return result;
}

std::expected<ContentHash, StarException> metadata_hash(AssetSource const& source) {
    // Binary JSON retains numeric types that compare equal or print alike.
    auto data = DataStreamBuffer::serialize(source.metadata());
    if (!data)
        return std::unexpected(std::move(data.error()));
    return ContentHash::of(data->span());
}
}  // namespace

std::expected<Assets::SourceSelection, StarException>
Assets::discover_sources_(Logger& logger, StringList const& directories, StringList const& manual,
                          bool freeze, Settings const& settings,
                          std::shared_ptr<Assets const> previous,
                          std::optional<StringList> dirtyFiles) {
    SourceSelection sources;
    sources.freeze = freeze;
    if (freeze && previous && previous->blobs_)
        sources.previous = std::move(previous);
    else
        dirtyFiles.reset();
    if (dirtyFiles) {
        for (auto& file : *dirtyFiles) {
            auto native = File::filesystem_path(file);
            auto normalized = absolute_asset_path(file);
            if (!native || !native->is_absolute() || !normalized) {
                dirtyFiles.reset();
                break;
            }
            file = std::move(*normalized);
        }
    }
    if (dirtyFiles) {
        dirtyFiles->sort();
        dirtyFiles->erase(std::unique(dirtyFiles->begin(), dirtyFiles->end()), dirtyFiles->end());
    }

    enum class VisitState { Unseen, Visiting, Done };
    struct Candidate {
        String path;
        PreparedSource prepared;
        std::optional<String> name;
        std::optional<String> version;
        float priority = 0;
        StringList requirements;
        StringList includes;
        VisitState visitState = VisitState::Unseen;
    };
    std::vector<Candidate> candidates;
    StringMap<std::size_t> namedSources;

    auto processEntry = [&](String sourcePath,
                            bool isDirectory) -> std::expected<void, StarException> {
        auto name = File::base_name(sourcePath);
        auto hidden = name.starts_with(".");
        if (!hidden)
            return std::unexpected(std::move(hidden.error()));
        if (!*hidden) {
            hidden = name.starts_with("_");
            if (!hidden)
                return std::unexpected(std::move(hidden.error()));
        }
        if (*hidden)
            return logger.info("Root: Skipping hidden '{}' in asset directory", name);

        Candidate candidate;
        candidate.path = std::move(sourcePath);
        std::shared_ptr<AssetSource> prior;
        if (dirtyFiles) {
            auto path = File::convert_dir_separators(candidate.path);
            prior = sources.previous->physical_source_(path, isDirectory);
            if (prior) {
                auto root = absolute_asset_path(candidate.path);
                auto changes = root ? provider_changes(*root, *dirtyFiles) : std::nullopt;
                if (!changes || prior->metadata().contains("scripts")) {
                    prior.reset();
                } else if (isDirectory) {
                    auto const& directory = static_cast<DirectoryAssetSource const&>(*prior);
                    if (directory.watchRoot_ == *root &&
                        settings.pathIgnore == sources.previous->settings_.pathIgnore)
                        candidate.prepared = {prior, true, std::move(changes)};
                } else if (!changes->empty()) {
                    prior.reset();
                }
            }
        }
        if (isDirectory) {
            if (!candidate.prepared.provider) {
                // Walk discarded directories too, but apply pathIgnore only
                // when a selected source is installed, as in direct loading.
                auto scanned =
                    DirectoryAssetSource::scan_source_(logger, candidate.path, {}, freeze);
                if (!scanned)
                    return std::unexpected(std::move(scanned.error()));
                sources.stats.scannedDirectories += (*scanned)->scannedDirectories_;
                candidate.prepared = {std::move(*scanned), true};
            }
        } else {
            auto packed = candidate.path.ends_with(".pak");
            if (!packed)
                return std::unexpected(std::move(packed.error()));
            if (!*packed)
                return logger.warn("Root: Unrecognized file in asset directory '{}', skipping",
                                   name);
            // Validate even discarded packages. An unchanged open-file
            // identity can reuse the complete index, never just its metadata.
            auto opened =
                PackedAssetSource::create(candidate.path, freeze,
                                          std::static_pointer_cast<PackedAssetSource>(prior));
            if (!opened)
                return std::unexpected(std::move(opened.error()));
            candidate.prepared.provider = std::move(*opened);
        }

        auto const& metadata = candidate.prepared.provider->metadata();
        if (auto value = metadata.find_ref("name")) {
            auto parsed = value->get().as<String>();
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            candidate.name = std::move(*parsed);
        }
        if (auto value = metadata.find_ref("version")) {
            auto printed = value->get().print_string();
            if (!printed)
                return std::unexpected(std::move(printed.error()));
            candidate.version = std::move(*printed);
        }
        if (auto value = metadata.find_ref("priority")) {
            auto priority = value->get().as<float>();
            if (!priority)
                return std::unexpected(std::move(priority.error()));
            candidate.priority = *priority;
        }
        if (auto value = metadata.find_ref("requires")) {
            auto requirements = json_decode<StringList>(value->get());
            if (!requirements)
                return std::unexpected(std::move(requirements.error()));
            candidate.requirements = std::move(*requirements);
        }
        if (auto value = metadata.find_ref("includes")) {
            auto includes = json_decode<StringList>(value->get());
            if (!includes)
                return std::unexpected(std::move(includes.error()));
            candidate.includes = std::move(*includes);
        }

        std::string_view version =
            candidate.version ? std::string_view(candidate.version->utf8()) : std::string_view{};
        if (candidate.name && *candidate.name == "asterbound_base" &&
            version != BUNDLED_ASSETS_VERSION) {
            return std::unexpected(
                AssetSourceException(Star::format("\n\nAsterbound bundled assets version "
                                                  "mismatch!\nAsterbound v{} requires "
                                                  "asterbound_base v{}, but the loaded assets are "
                                                  "v{}\n",
                                                  PRODUCT_VERSION, BUNDLED_ASSETS_VERSION, version),
                                     false));
        }

        if (candidate.name) {
            if (auto found = namedSources.find_ref(*candidate.name)) {
                auto& previous = candidates[found->get()];
                if (previous.priority <= candidate.priority) {
                    if (auto logged =
                            logger.warn("Root: Overriding duplicate asset source '{}' named "
                                        "'{}' with higher or equal priority source '{}'",
                                        previous.path, *candidate.name, candidate.path);
                        !logged)
                        return logged;
                    previous = std::move(candidate);
                    return {};
                }
                return logger.warn("Root: Skipping duplicate asset source '{}' named '{}', "
                                   "previous source '{}' has higher priority",
                                   candidate.path, *candidate.name, previous.priority);
            }
            namedSources.try_emplace(*candidate.name, candidates.size());
        }
        candidates.push_back(std::move(candidate));
        return {};
    };

    for (auto const& directory : directories) {
        auto exists = File::is_directory(directory);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists) {
            if (auto logged =
                    logger.info("Root: Skipping asset directory '{}', directory not found",
                                directory);
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        if (auto logged =
                logger.info("Root: Scanning for asset sources in directory '{}'", directory);
            !logged)
            return std::unexpected(std::move(logged.error()));
        auto entries = File::directory_entries(directory, true);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        entries->sort();
        for (auto const& [name, isDirectory] : *entries) {
            if (auto processed = processEntry(File::relative_to(directory, name), isDirectory);
                !processed)
                return std::unexpected(std::move(processed.error()));
        }
    }
    for (auto const& path : manual) {
        auto isDirectory = File::is_directory(path);
        if (!isDirectory)
            return std::unexpected(std::move(isDirectory.error()));
        if (auto processed = processEntry(path, *isDirectory); !processed)
            return std::unexpected(std::move(processed.error()));
    }

    // Keep candidate IDs stable for dependency lookup and duplicate replacement.
    std::vector<std::size_t> priorityOrder(candidates.size());
    std::iota(priorityOrder.begin(), priorityOrder.end(), std::size_t{0});
    std::ranges::sort(priorityOrder, [&](std::size_t left, std::size_t right) {
        auto const& a = candidates[left];
        auto const& b = candidates[right];
        if (a.priority != b.priority)
            return a.priority < b.priority;
        return (a.name ? *a.name : a.path) < (b.name ? *b.name : b.path);
    });

    std::vector<std::size_t> dependencyOrder;
    dependencyOrder.reserve(candidates.size());
    auto visit = [&](this auto const& recurse,
                     std::size_t index) -> std::expected<void, StarException> {
        auto& candidate = candidates[index];
        if (candidate.visitState == VisitState::Visiting)
            return std::unexpected(AssetSourceException("Asset dependencies form a cycle"));
        if (candidate.visitState == VisitState::Done)
            return {};
        candidate.visitState = VisitState::Visiting;
        for (auto const& name : candidate.includes) {
            if (auto included = namedSources.find_ref(name)) {
                if (auto visited = recurse(included->get()); !visited)
                    return visited;
            }
        }
        for (auto const& name : candidate.requirements) {
            auto required = namedSources.find_ref(name);
            if (!required) {
                std::string_view sourceName =
                    candidate.name ? std::string_view(candidate.name->utf8()) : "<unnamed>";
                return std::unexpected(
                    AssetSourceException(Star::format("Asset source '{}' is missing dependency "
                                                      "'{}'{}",
                                                      sourceName, name,
                                                      name != "base"
                                                          ? ""
                                                          : "\n\nThe base Starbound asset package "
                                                            "could not be found, please copy it "
                                                            "from another Starbound install!\n"
                                                            "(Locate 'packed.pak' in vanilla "
                                                            "Starbound's assets folder, then copy "
                                                            "it to Asterbound's assets folder.)\n"),
                                         false));
            }
            if (auto visited = recurse(required->get()); !visited)
                return visited;
        }
        candidate.visitState = VisitState::Done;
        dependencyOrder.push_back(index);
        return {};
    };
    for (auto index : priorityOrder) {
        if (auto visited = visit(index); !visited)
            return std::unexpected(std::move(visited.error()));
    }

    sources.paths.reserve(candidates.size());
    sources.providers.reserve(candidates.size());
    for (auto index : dependencyOrder) {
        auto& source = candidates[index];
        auto path = File::convert_dir_separators(source.path);
        if (auto logged =
                source.name
                    ? logger.info("Root: Detected asset source named '{}'{} at '{}'", *source.name,
                                  source.version ? Star::format(" version '{}'", *source.version)
                                                 : "",
                                  path)
                    : logger.info("Root: Detected unnamed asset source at '{}'", path);
            !logged)
            return std::unexpected(std::move(logged.error()));
        // A backslash may be a literal POSIX filename component. Preserve the
        // old activation lookup if normalizing it changed the physical path.
        if constexpr (std::filesystem::path::preferred_separator == '/') {
            if (path != source.path)
                source.prepared = {};
        }
        sources.paths.push_back(std::move(path));
        sources.providers.push_back(std::move(source.prepared));
    }
    return sources;
}

std::expected<std::shared_ptr<Assets>, StarException>
Assets::create_discovered(Logger& logger, RandomService& random, LogMap& logMap, Settings settings,
                          StringList const& directories, StringList const& manual, bool freeze,
                          std::shared_ptr<Assets const> previous,
                          std::optional<StringList> dirtyFiles) {
    auto sources = discover_sources_(logger, directories, manual, freeze, settings,
                                     std::move(previous), std::move(dirtyFiles));
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    return create_with_sources_(logger, random, logMap, std::move(settings), std::move(*sources));
}

std::expected<std::shared_ptr<Assets>, StarException>
Assets::create(Logger& logger, RandomService& random, LogMap& logMap, Settings settings,
               StringList assetSources) {
    return create_with_sources_(logger, random, logMap, std::move(settings),
                                {std::move(assetSources), {}});
}

std::expected<std::shared_ptr<Assets>, StarException>
Assets::create_with_sources_(Logger& logger, RandomService& random, LogMap& logMap,
                             Settings settings, SourceSelection sources) {
    auto assets = std::shared_ptr<Assets>(new Assets(logger));
    if (auto initialized =
            assets->initialize_(random, logMap, std::move(settings), std::move(sources));
        !initialized)
        return std::unexpected(std::move(initialized.error()));
    return assets;
}

std::expected<void, StarException> Assets::initialize_(RandomService& random, LogMap& logMap,
                                                       Settings settings, SourceSelection sources) {
    constexpr std::string_view ASSETS_PATCH_SUFFIX = ".patch";
    constexpr std::string_view ASSETS_PATCH_LIST_SUFFIX = ".patchlist";
    constexpr std::string_view ASSETS_LUA_PATCH_SUFFIX = ".patch.lua";

    auto fontLibrary = FontLibrary::create();
    if (!fontLibrary)
        return std::unexpected(std::move(fontLibrary.error()));
    fontLibrary_.emplace(std::move(*fontLibrary));
    settings_ = std::move(settings);
    assetSources_ = std::move(sources.paths);
    indexStats_ = sources.stats;
    if (sources.freeze) {
        if (sources.previous) {
            blobs_ = sources.previous->blobs_;
            blobs_->collect();
        } else {
            blobs_ = std::make_shared<asset_source_detail::BlobStore>();
        }
    }

    auto createdLuaEngine = LuaEngine::create();
    if (!createdLuaEngine)
        return std::unexpected(std::move(createdLuaEngine.error()));
    luaEngine_ = std::move(*createdLuaEngine);
    luaEngine_->set_image_resolver([this](String const& path) { return image(path); });
    auto pushGlobalContext =
        [this](String const& name,
               LuaCallbacks const& callbacks) -> std::expected<void, StarException> {
        auto table = luaEngine_->create_table();
        if (!table)
            return std::unexpected(std::move(table.error()));
        for (auto const& p : callbacks.callbacks()) {
            auto function = luaEngine_->create_wrapped_function(p.second);
            if (!function)
                return std::unexpected(std::move(function.error()));
            if (auto set = table->set(p.first, std::move(*function)); !set)
                return set;
        }
        return luaEngine_->set_global(name, std::move(*table));
    };

    auto makeBaseAssetCallbacks = [this]() -> std::expected<LuaCallbacks, StarException> {
        LuaCallbacks callbacks;
        if (auto registered =
                callbacks.register_callback("byExtension",
                                            [this](String const& extension)
                                                -> std::expected<StringSet, StarException> {
                                                auto paths = scan_extension(extension);
                                                if (!paths)
                                                    return std::unexpected(
                                                        std::move(paths.error()));
                                                StringSet result;
                                                result.reserve(paths->get().size());
                                                for (auto const& path : paths->get())
                                                    result.insert(path.string());
                                                return result;
                                            });
            !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered =
                callbacks.register_callback("json",
                                            [this](String const& path) { return json(path); });
            !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = callbacks.register_callback("exists",
                                                          [this](String const& path) {
                                                              return asset_exists(path);
                                                          });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks
                    .register_callback("sourcePaths",
                                       [this](LuaEngine& engine, std::optional<bool> withMetadata)
                                           -> std::expected<LuaTable, StarException> {
                                           auto assetSources = this->asset_sources();
                                           auto table = engine.create_table(assetSources.size(), 0);
                                           if (!table)
                                               return table;
                                           if (withMetadata.value_or(false)) {
                                               for (auto const& assetSource : assetSources) {
                                                   auto metadata =
                                                       this->asset_source_metadata(assetSource);
                                                   if (!metadata)
                                                       return std::unexpected(
                                                           std::move(metadata.error()));
                                                   if (auto set = table->set(assetSource,
                                                                             std::move(*metadata));
                                                       !set)
                                                       return std::unexpected(
                                                           std::move(set.error()));
                                               }
                                           } else {
                                               std::size_t i = 0;
                                               for (auto const& assetSource : assetSources) {
                                                   if (auto set = table->set(++i, assetSource);
                                                       !set)
                                                       return std::unexpected(
                                                           std::move(set.error()));
                                               }
                                           }
                                           return table;
                                       });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_callback("sourceMetadata",
                                            [this](String const& sourcePath)
                                                -> std::optional<JsonObject> {
                                                AssetReadScope::record_sources();
                                                if (auto assetSource =
                                                        assetSourcePaths_.find_right_ref(
                                                            sourcePath))
                                                    return assetSource->get()->metadata();
                                                return {};
                                            });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks
                    .register_callback("origin",
                                       [this](String const& path)
                                           -> std::expected<std::optional<String>, StarException> {
                                           auto descriptor = this->asset_descriptor(path);
                                           if (!descriptor)
                                               return std::unexpected(
                                                   std::move(descriptor.error()));
                                           if (*descriptor)
                                               return this->asset_source_path(
                                                   (*descriptor)->source);
                                           return std::optional<String>{};
                                       });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_callback("bytes",
                                            [this](String const& path,
                                                   std::optional<bool> allowRemote)
                                                -> std::expected<String, StarException> {
                                                auto assetBytes =
                                                    bytes(path, allowRemote.value_or(false));
                                                if (!assetBytes)
                                                    return std::unexpected(
                                                        std::move(assetBytes.error()));
                                                return String(
                                                    std::string_view((*assetBytes)->begin(),
                                                                     (*assetBytes)->end()));
                                            });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_callback("sourceBytes",
                                            [this](String const& sourcePath, String const& path) {
                                                return source_bytes(sourcePath, path);
                                            });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_image_callback("image",
                                                  [this](String const& path)
                                                      -> std::expected<Image, StarException> {
                                                      auto assetImage = image(path);
                                                      if (!assetImage)
                                                          return std::unexpected(
                                                              std::move(assetImage.error()));
                                                      if ((*assetImage)->bytes_per_pixel() == 3)
                                                          return (*assetImage)
                                                              ->convert(PixelFormat::RGBA32);
                                                      return **assetImage;
                                                  });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_image_callback("frames",
                                                  [this](String const& path)
                                                      -> std::expected<Json, StarException> {
                                                      auto frames = image_frames(path);
                                                      if (!frames)
                                                          return std::unexpected(
                                                              std::move(frames.error()));
                                                      if (*frames)
                                                          return (*frames)->to_json();
                                                      return Json();
                                                  });
            !registered)
            return std::unexpected(std::move(registered.error()));

        if (auto registered =
                callbacks.register_callback("scan",
                                            [this](std::optional<String> const& a,
                                                   std::optional<String> const& b)
                                                -> std::expected<StringList, StarException> {
                                                return b ? scan(a.value_or(String{}), *b)
                                                         : scan(a.value_or(String{}));
                                            });
            !registered)
            return std::unexpected(std::move(registered.error()));
        return callbacks;
    };

    auto utilityCallbacks = lua_bindings::make_utility_callbacks(random, logger_, logMap);
    if (!utilityCallbacks)
        return std::unexpected(std::move(utilityCallbacks.error()));
    if (auto pushedUtility = pushGlobalContext("sb", *utilityCallbacks); !pushedUtility)
        return pushedUtility;
    auto baseCallbacks = makeBaseAssetCallbacks();
    if (!baseCallbacks)
        return std::unexpected(std::move(baseCallbacks.error()));
    if (auto pushedAssets = pushGlobalContext("assets", *baseCallbacks); !pushedAssets)
        return pushedAssets;

    struct LoadScriptReference {
        std::shared_ptr<AssetSource> source;
        String path;

        bool operator==(LoadScriptReference const&) const = default;
    };
    struct LoadScriptReplacement {
        LoadScriptReference original;
        LoadScriptReference replacement;
    };
    struct LoadScriptState {
        List<LoadScriptReplacement> replacements;
        List<LoadScriptReference> unavailable;
        bool active = true;
    };
    // Callbacks retain their state even if a script retains a function past its group.
    auto loadScriptState = std::make_shared<LoadScriptState>();

    auto decorateLuaContext =
        [&](LuaContext& context,
            std::shared_ptr<MemoryAssetSource> newFiles) -> std::expected<void, StarException> {
        if (!newFiles)
            return {};
        // Re-add the assets callbacks with the load-script mutation functions.
        if (auto removed = context.remove("assets"); !removed)
            return removed;
        auto callbacks = makeBaseAssetCallbacks();
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        // A staged file is invisible until its group finishes, except when it has
        // already been attached as a patch to an indexed descriptor.
        auto setStagedFile =
            [this, newFiles]<typename T>(String const& path,
                                         T&& contents) -> std::expected<void, StarException>
        requires(std::same_as<std::remove_cvref_t<T>, Image> ||
                 std::same_as<std::remove_cvref_t<T>, std::shared_ptr<Image const>> ||
                 std::same_as<std::remove_cvref_t<T>, ByteArray>)
        {
            if (newFiles->contains(path)) {
                bool changed = false;
                for (auto const& [image, file] : frameFilesByImage_) {
                    if (file.shareable || file.path.empty())
                        continue;
                    auto key = CaseInsensitiveStringView::create(file.path);
                    if (!key)
                        return std::unexpected(std::move(key.error()));
                    auto descriptor = files_.find_ref(*key);
                    if (descriptor &&
                        std::ranges::any_of(descriptor->get().patchSources,
                                            [&](std::pair<String,
                                                          std::shared_ptr<AssetSource>> const&
                                                    patch) {
                                                return patch.second == newFiles &&
                                                       patch.first == path;
                                            })) {
                        patchedFramesByImage_.remove(image);
                        changed = true;
                    }
                }
                if (changed)
                    clear_asset_data_cache_();
            }
            if constexpr (std::same_as<T, std::shared_ptr<Image const>>) {
                newFiles->set_(path, std::move(contents));
            } else if constexpr (std::same_as<std::remove_cvref_t<T>, ByteArray>) {
                if (blobs_)
                    newFiles->files_[path] = blobs_->intern(std::forward<T>(contents));
                else
                    newFiles->set(path, std::forward<T>(contents));
            } else {
                newFiles->set(path, std::forward<T>(contents));
            }
            return {};
        };
        if (auto registered =
                callbacks
                    ->register_callback("add",
                                        [setStagedFile](LuaEngine& engine, String const& path,
                                                        LuaValue const& data)
                                            -> std::expected<void, StarException> {
                                            auto str = engine.lua_maybe_to<String>(data);
                                            if (!str)
                                                return std::unexpected(std::move(str.error()));
                                            if (*str)
                                                return setStagedFile(path, (*str)->utf8_bytes());
                                            auto image = engine.lua_maybe_to<Image>(data);
                                            if (!image)
                                                return std::unexpected(std::move(image.error()));
                                            if (*image)
                                                return setStagedFile(path, std::move(**image));
                                            auto json = engine.lua_to<Json>(data);
                                            if (!json)
                                                return std::unexpected(std::move(json.error()));
                                            auto text = json->repr();
                                            if (!text)
                                                return std::unexpected(std::move(text.error()));
                                            return setStagedFile(path, text->utf8_bytes());
                                        });
            !registered)
            return registered;

        if (auto registered = callbacks->register_callback(
                "patch",
                [this, newFiles, setStagedFile](String const& path, String const& patchPath)
                    -> std::expected<bool, StarException> {
                    if (auto target = newFiles->files_.maybe(path)) {
                        std::shared_ptr<AssetSource> patchSource;
                        if (newFiles->contains(patchPath)) {
                            patchSource = newFiles;
                        } else {
                            auto patchKey = CaseInsensitiveStringView::create(patchPath);
                            if (!patchKey)
                                return std::unexpected(std::move(patchKey.error()));
                            if (auto asset = files_.find_ref(*patchKey))
                                patchSource = asset->get().source;
                        }
                        if (!patchSource)
                            return false;
                        if (auto image = std::get_if<std::shared_ptr<Image const>>(&*target)) {
                            auto patched =
                                apply_image_patches_(**image, path,
                                                     {std::make_pair(patchPath, patchSource)});
                            if (!patched)
                                return std::unexpected(std::move(patched.error()));
                            if (auto stored = setStagedFile(path, std::move(*patched)); !stored)
                                return std::unexpected(std::move(stored.error()));
                        } else {
                            auto const& bytes =
                                std::get<std::shared_ptr<AssetBlob const>>(*target)->bytes;
                            auto json =
                                input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Top);
                            if (!json)
                                return std::unexpected(std::move(json.error()));
                            auto patched =
                                apply_json_patches_(*json, path,
                                                    {std::make_pair(patchPath, patchSource)});
                            if (!patched)
                                return std::unexpected(std::move(patched.error()));
                            auto text = patched->repr();
                            if (!text)
                                return std::unexpected(std::move(text.error()));
                            if (auto stored = setStagedFile(path, text->utf8_bytes()); !stored)
                                return std::unexpected(std::move(stored.error()));
                        }
                        return true;
                    }
                    auto pathKey = CaseInsensitiveStringView::create(path);
                    if (!pathKey)
                        return std::unexpected(std::move(pathKey.error()));
                    auto file = files_.find_ref(*pathKey);
                    if (!file)
                        return false;
                    std::shared_ptr<AssetSource> patchSource;
                    if (newFiles->contains(patchPath)) {
                        patchSource = newFiles;
                    } else {
                        auto patchKey = CaseInsensitiveStringView::create(patchPath);
                        if (!patchKey)
                            return std::unexpected(std::move(patchKey.error()));
                        auto asset = files_.find_ref(*patchKey);
                        if (!asset)
                            return false;
                        patchSource = asset->get().source;
                    }
                    if (auto invalidated = invalidate_frame_file_(path); !invalidated)
                        return std::unexpected(std::move(invalidated.error()));
                    file->get().patchSources.emplace_back(patchPath, std::move(patchSource));
                    return true;
                });
            !registered)
            return registered;

        if (auto registered =
                callbacks
                    ->register_callback("patchReplace",
                                        [this,
                                         newFiles](String const& target,
                                                   String const& originalPatchPath,
                                                   String const& sourcePath,
                                                   String const& replacementPatchPath,
                                                   std::optional<String> const& replacementTarget)
                                            -> std::expected<bool, StarException> {
                                            auto originalSource =
                                                assetSourcePaths_.find_right_ref(sourcePath);
                                            if (!originalSource)
                                                return false;
                                            auto targetKey =
                                                CaseInsensitiveStringView::create(target);
                                            if (!targetKey)
                                                return std::unexpected(
                                                    std::move(targetKey.error()));
                                            auto file = files_.find_ref(*targetKey);
                                            if (!file)
                                                return false;
                                            using PatchSource =
                                                std::pair<String, std::shared_ptr<AssetSource>>;
                                            auto matches = [&](PatchSource const& patch) {
                                                return patch.first == originalPatchPath &&
                                                       patch.second == originalSource->get();
                                            };
                                            if (!std::ranges::any_of(file->get().patchSources,
                                                                     matches))
                                                return false;
                                            auto destination = *file;
                                            if (replacementTarget) {
                                                auto destinationKey =
                                                    CaseInsensitiveStringView::create(
                                                        *replacementTarget);
                                                if (!destinationKey)
                                                    return std::unexpected(
                                                        std::move(destinationKey.error()));
                                                auto descriptor = files_.find_ref(*destinationKey);
                                                if (!descriptor)
                                                    return false;
                                                destination = *descriptor;
                                            }
                                            PatchSource replacement{replacementPatchPath, newFiles};
                                            if (!newFiles->contains(replacementPatchPath)) {
                                                auto replacementKey =
                                                    CaseInsensitiveStringView::create(
                                                        replacementPatchPath);
                                                if (!replacementKey)
                                                    return std::unexpected(
                                                        std::move(replacementKey.error()));
                                                auto descriptor = files_.find_ref(*replacementKey);
                                                if (!descriptor)
                                                    return false;
                                                replacement = {descriptor->get().sourceName,
                                                               descriptor->get().source};
                                            }
                                            if (std::addressof(destination.get()) ==
                                                std::addressof(file->get())) {
                                                for (auto& patch : file->get().patchSources) {
                                                    if (matches(patch))
                                                        patch = replacement;
                                                }
                                            } else {
                                                for (auto const& patch : file->get().patchSources) {
                                                    if (matches(patch))
                                                        destination.get().patchSources.push_back(
                                                            replacement);
                                                }
                                                file->get().patchSources.filter(
                                                    std::not_fn(matches));
                                            }
                                            // Invalidate dependent assets now so this context sees the replacement.
                                            clear_frame_catalog_cache_();
                                            clear_asset_data_cache_();
                                            return true;
                                        });
            !registered)
            return registered;

        if (auto registered =
                callbacks
                    ->register_callback("loadScriptReplace",
                                        [this, newFiles,
                                         loadScriptState](String const& sourcePath,
                                                          String const& originalScriptPath,
                                                          String const& replacementScriptPath)
                                            -> std::expected<bool, StarException> {
                                            if (!loadScriptState->active)
                                                return false;
                                            auto originalSource =
                                                assetSourcePaths_.find_right_ref(sourcePath);
                                            if (!originalSource || !originalSource->get()->contains(
                                                                       originalScriptPath))
                                                return false;
                                            LoadScriptReference original{.source =
                                                                             originalSource->get(),
                                                                         .path =
                                                                             originalScriptPath};
                                            if (loadScriptState->unavailable.contains(original))
                                                return false;
                                            auto const& metadata = original.source->metadata();
                                            auto scripts = metadata.find_ref("scripts");
                                            if (!scripts)
                                                return false;
                                            bool declared = false;
                                            for (String const& group :
                                                 {String("onLoad"), String("postLoad")}) {
                                                auto paths = scripts->get().opt(group);
                                                if (!paths)
                                                    return std::unexpected(
                                                        std::move(paths.error()));
                                                if (*paths) {
                                                    auto entries = (*paths)->array_ref();
                                                    if (!entries)
                                                        return std::unexpected(
                                                            json_diagnostic::at(std::move(
                                                                                    entries
                                                                                        .error()),
                                                                                group.utf8()));
                                                    for (auto const& path : entries->get()) {
                                                        auto text = path.as<String>();
                                                        if (!text)
                                                            return std::unexpected(
                                                                std::move(text.error()));
                                                        declared =
                                                            declared || *text == originalScriptPath;
                                                    }
                                                }
                                            }
                                            if (!declared)
                                                return false;
                                            LoadScriptReference
                                                replacement{.source = newFiles,
                                                            .path = replacementScriptPath};
                                            if (!newFiles->contains(replacementScriptPath)) {
                                                auto replacementKey =
                                                    CaseInsensitiveStringView::create(
                                                        replacementScriptPath);
                                                if (!replacementKey)
                                                    return std::unexpected(
                                                        std::move(replacementKey.error()));
                                                auto descriptor = files_.find_ref(*replacementKey);
                                                if (!descriptor)
                                                    return false;
                                                replacement = {.source = descriptor->get().source,
                                                               .path =
                                                                   descriptor->get().sourceName};
                                            }
                                            for (auto& entry : loadScriptState->replacements) {
                                                if (entry.original == original) {
                                                    entry.replacement = std::move(replacement);
                                                    return true;
                                                }
                                            }
                                            loadScriptState->replacements.push_back(
                                                {.original = std::move(original),
                                                 .replacement = std::move(replacement)});
                                            return true;
                                        });
            !registered)
            return registered;

        if (auto registered =
                callbacks
                    ->register_callback("erase",
                                        [this](String const& path)
                                            -> std::expected<bool, StarException> {
                                            auto pathKey = CaseInsensitiveStringView::create(path);
                                            if (!pathKey)
                                                return std::unexpected(std::move(pathKey.error()));
                                            auto file = files_.find(*pathKey);
                                            bool erased = file != files_.end();
                                            if (erased) {
                                                if (auto invalidated = invalidate_frame_file_(path);
                                                    !invalidated)
                                                    return std::unexpected(
                                                        std::move(invalidated.error()));
                                                if (auto lists = patchLists_.find(*pathKey);
                                                    lists != patchLists_.end())
                                                    patchLists_.erase(lists);
                                                files_.erase(file);
                                                auto extension = AssetPath::extension(path);
                                                auto extensionKey =
                                                    CaseInsensitiveStringView::create(extension);
                                                if (!extensionKey)
                                                    return std::unexpected(
                                                        std::move(extensionKey.error()));
                                                if (auto paths =
                                                        filesByExtension_.find_ref(*extensionKey)) {
                                                    auto indexed = paths->get().find(*pathKey);
                                                    if (indexed != paths->get().end())
                                                        paths->get().erase(indexed);
                                                }
                                            }
                                            return erased;
                                        });
            !registered)
            return registered;
        return context.set_callbacks("assets", *callbacks);
    };

    auto addSource =
        [&](String const& sourcePath,
            std::shared_ptr<AssetSource> source) -> std::expected<void, StarException> {
        if (auto added = assetSourcePaths_.add(sourcePath, source); !added)
            return added;
        if (sources.freeze) {
            std::optional<ContentHash> reused;
            if (sources.previous) {
                auto const& hashes = sources.previous->metadataHashes_;
                if (auto previous = hashes.find(source); previous != hashes.end())
                    reused = previous->second;
            }
            if (reused) {
                metadataHashes_.emplace(source, *reused);
                ++indexStats_.reusedProviders;
            } else {
                auto hash = metadata_hash(*source);
                if (!hash)
                    return std::unexpected(std::move(hash.error()));
                metadataHashes_.emplace(source, *hash);
            }
        }

        return source->for_each_path([&](String const& filename)
                                         -> std::expected<void, StarException> {
            auto filenameKey = CaseInsensitiveString::create(filename);
            if (!filenameKey)
                return std::unexpected(std::move(filenameKey.error()));
            auto indexPatch = [&](std::size_t suffixSize) -> std::expected<void, StarException> {
                auto size = filename.size();
                if (!size)
                    return std::unexpected(std::move(size.error()));
                auto targetPatchFile = filename.substr(0, *size - suffixSize);
                if (!targetPatchFile)
                    return std::unexpected(std::move(targetPatchFile.error()));
                auto targetKey = CaseInsensitiveStringView::create(*targetPatchFile);
                if (!targetKey)
                    return std::unexpected(std::move(targetKey.error()));
                if (auto p = files_.find_ref(*targetKey))
                    p->get().patchSources.push_back({filename, source});
                return {};
            };
            auto containsPatch = filename.contains(ASSETS_PATCH_SUFFIX, String::CaseInsensitive);
            if (!containsPatch)
                return std::unexpected(std::move(containsPatch.error()));
            if (*containsPatch) {
                auto endsPatch = filename.ends_with(ASSETS_PATCH_SUFFIX, String::CaseInsensitive);
                if (!endsPatch)
                    return std::unexpected(std::move(endsPatch.error()));
                if (*endsPatch) {
                    if (auto indexed = indexPatch(ASSETS_PATCH_SUFFIX.size()); !indexed)
                        return indexed;
                } else {
                    auto endsLuaPatch =
                        filename.ends_with(ASSETS_LUA_PATCH_SUFFIX, String::CaseInsensitive);
                    if (!endsLuaPatch)
                        return std::unexpected(std::move(endsLuaPatch.error()));
                    if (*endsLuaPatch) {
                        if (auto indexed = indexPatch(ASSETS_LUA_PATCH_SUFFIX.size()); !indexed)
                            return indexed;
                    } else {
                        auto endsPatchList =
                            filename.ends_with(ASSETS_PATCH_LIST_SUFFIX, String::CaseInsensitive);
                        if (!endsPatchList)
                            return std::unexpected(std::move(endsPatchList.error()));
                        if (*endsPatchList) {
                            auto stream = source->read(filename);
                            if (!stream)
                                return std::unexpected(std::move(stream.error()));
                            auto patchList =
                                input_utf8_json(stream->begin(), stream->end(), JsonParseType::Top);
                            if (!patchList)
                                return std::unexpected(std::move(patchList.error()));
                            auto patchPairs = patchList->iterate_array();
                            if (!patchPairs)
                                return std::unexpected(std::move(patchPairs.error()));
                            std::size_t patchIndex = 0;
                            for (auto const& patchPair : *patchPairs) {
                                using namespace json_fields;
                                Json::IteratorWrapper<JsonArray> patches, paths;
                                auto fields =
                                    read_fields(patchPair,
                                                required("patches", patches, &Json::iterate_array),
                                                required("paths", paths, &Json::iterate_array));
                                if (!fields)
                                    return std::unexpected(
                                        json_diagnostic::at(std::move(fields.error()), patchIndex));
                                for (auto const& path : paths) {
                                    auto targetPath = path.string_ref();
                                    if (!targetPath)
                                        return std::unexpected(std::move(targetPath.error()));
                                    auto targetKey =
                                        CaseInsensitiveStringView::create(targetPath->get());
                                    if (!targetKey)
                                        return std::unexpected(std::move(targetKey.error()));
                                    if (auto p = files_.find(*targetKey); p != files_.end()) {
                                        if (!patches.container->empty())
                                            patchLists_[p->first].push_back(filename);
                                        for (std::size_t i = 0; i != patches.container->size();
                                             ++i) {
                                            auto const& patch = (*patches.container)[i];
                                            if (patch.is_type(Json::Type::String)) {
                                                auto patchPath = patch.as<String>();
                                                if (!patchPath)
                                                    return std::unexpected(
                                                        std::move(patchPath.error()));
                                                p->second.patchSources.push_back(
                                                    {std::move(*patchPath), source});
                                            } else {
                                                p->second.patchSources.push_back(
                                                    {Star::format("{}:[{}].patches[{}]", filename,
                                                                  patchIndex, i),
                                                     source});
                                            }
                                        }
                                    }
                                }
                                ++patchIndex;
                            }
                        } else {
                            for (int i = 0; i < 10; ++i) {
                                auto endsNumberedPatch =
                                    filename.ends_with(String(ASSETS_PATCH_SUFFIX) +
                                                           Star::to_string(i),
                                                       String::CaseInsensitive);
                                if (!endsNumberedPatch)
                                    return std::unexpected(std::move(endsNumberedPatch.error()));
                                if (*endsNumberedPatch) {
                                    if (auto indexed = indexPatch(ASSETS_PATCH_SUFFIX.size() + 1);
                                        !indexed)
                                        return indexed;
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            auto& descriptor = files_[*filenameKey];
            descriptor.sourceName = filename;
            descriptor.source = source;
            auto extension = AssetPath::extension(filename).to_lower();
            if (!extension)
                return std::unexpected(std::move(extension.error()));
            auto extensionKey = CaseInsensitiveString::create(std::move(*extension));
            if (!extensionKey)
                return std::unexpected(std::move(extensionKey.error()));
            filesByExtension_[*extensionKey].insert(std::move(*filenameKey));
            return {};
        });
    };

    // Keep providers through their postLoad groups, even if their assets have
    // been overridden by a later source.
    auto& providers = sources.providers;
    bool pendingDiscovery = !providers.empty();
    if (!pendingDiscovery)
        providers.resize(assetSources_.size());

    auto runLoadScripts = [&](std::size_t sourceIndex,
                              bool onLoad) -> std::expected<void, StarException> {
        String const groupName(std::string_view(onLoad ? "onLoad" : "postLoad"));
        auto const& sourcePath = assetSources_[sourceIndex];
        auto const& source = providers[sourceIndex].provider;
        auto const& metadata = source->metadata();
        if (auto scripts = metadata.find_ref("scripts")) {
            auto scriptGroup = scripts->get().opt(groupName);
            if (!scriptGroup)
                return std::unexpected(std::move(scriptGroup.error()));
            if (*scriptGroup) {
                auto scriptPaths = (*scriptGroup)->array_ref();
                if (!scriptPaths)
                    return std::unexpected(
                        json_diagnostic::at(std::move(scriptPaths.error()), groupName.utf8()));
                if (onLoad && pendingDiscovery && !scriptPaths->get().empty()) {
                    // Release pending pak handles before any script can try to change
                    // them. Reopen later providers at their original activation points.
                    pendingDiscovery = false;
                    std::fill(providers.begin() + sourceIndex + 1, providers.end(),
                              PreparedSource{});
                }
                auto sourceName = metadata.value("name", File::base_name(sourcePath)).repr();
                if (!sourceName)
                    return std::unexpected(std::move(sourceName.error()));
                auto memoryName = Star::format("{}::{}", *sourceName, groupName);
                JsonObject memoryMetadata{{"name", memoryName}};
                auto memoryAssets = std::make_shared<MemoryAssetSource>(memoryName, memoryMetadata);
                auto now = std::chrono::time_point_cast<std::chrono::duration<double>>(
                    std::chrono::steady_clock::now());
                auto scriptGroupText = (*scriptGroup)->repr();
                if (!scriptGroupText)
                    return std::unexpected(std::move(scriptGroupText.error()));
                if (auto logged =
                        logger_.info("Running {} scripts {}", groupName, *scriptGroupText);
                    !logged)
                    return logged;
                auto runScripts = [&]() -> std::expected<void, StarException> {
                    auto context = luaEngine_->create_context();
                    if (!context)
                        return std::unexpected(std::move(context.error()));
                    if (auto decorated = decorateLuaContext(*context, memoryAssets); !decorated)
                        return decorated;
                    for (auto const& scriptPath : scriptPaths->get()) {
                        auto path = scriptPath.as<String>();
                        if (!path)
                            return std::unexpected(std::move(path.error()));
                        LoadScriptReference selected{.source = source, .path = *path};
                        loadScriptState->unavailable.push_back(selected);
                        for (auto const& entry : loadScriptState->replacements) {
                            if (entry.original == selected) {
                                selected = entry.replacement;
                                break;
                            }
                        }
                        auto provider =
                            source_diagnostic(*selected.source,
                                              assetSourcePaths_.find_left_ref(selected.source));
                        // Metadata may explicitly load a script excluded by pathIgnore.
                        // This is a discovery-only read; never reopen a file via a
                        // published directory source.
                        auto script = sources.freeze && providers[sourceIndex].directory &&
                                              selected.source == source &&
                                              !source->contains(selected.path)
                                          ? static_cast<DirectoryAssetSource&>(*source).read_disk_(
                                                selected.path)
                                          : selected.source->read(selected.path);
                        if (!script)
                            return std::unexpected(script_source_failure(std::move(script.error()),
                                                                         selected.path, provider));
                        AssetScript executing(selected.path, *selected.source,
                                              assetSourcePaths_.find_left_ref(selected.source));
                        auto loaded = context->load(script->span(), selected.path);
                        if (!loaded)
                            return std::unexpected(script_source_failure(std::move(loaded.error()),
                                                                         selected.path, provider));
                    }
                    return {};
                };
                auto ran = runScripts();
                // A failed script closes the rest of its group too; those declarations
                // will not be executed later and must not report a successful replacement.
                for (auto const& scriptPath : scriptPaths->get()) {
                    auto path = scriptPath.as<String>();
                    if (!path)
                        return std::unexpected(std::move(path.error()));
                    LoadScriptReference closed{.source = source, .path = std::move(*path)};
                    if (!loadScriptState->unavailable.contains(closed))
                        loadScriptState->unavailable.push_back(std::move(closed));
                }
                if (!ran) {
                    if (!ran.error().is<LuaException>())
                        return std::unexpected(std::move(ran.error()));
                    auto summary = *ran.error().diagnostic_summary();
                    if (summary.operation.empty())
                        summary.operation = Star::format("Running {} scripts", groupName);
                    ran.error() = std::move(ran.error()).with_summary(std::move(summary));
                    if (auto logged =
                            logger_
                                .error_exception(Star::format("Exception while running {} scripts "
                                                              "from {}",
                                                              groupName,
                                                              source_diagnostic(*source,
                                                                                std::cref(
                                                                                    sourcePath))),
                                                 ExceptionDiagnostic(ran.error()));
                        !logged)
                        return logged;
                }
                if (auto logged =
                        logger_.info("Took {} seconds to run {} scripts {}",
                                     (std::chrono::time_point_cast<std::chrono::duration<double>>(
                                          std::chrono::steady_clock::now()) -
                                      now)
                                         .count(),
                                     groupName, *scriptGroupText);
                    !logged)
                    return logged;
                if (!memoryAssets->empty()) {
                    if (auto added =
                            addSource(Star::format("{}::{}", sourcePath, groupName), memoryAssets);
                        !added)
                        return added;
                }
            }
        }
        // Load scripts may have cached results for assets they subsequently changed.
        clear_frame_catalog_cache_();
        clear_asset_data_cache_();
        return {};
    };

    for (std::size_t i = 0; i < assetSources_.size(); ++i) {
        auto const& sourcePath = assetSources_[i];
        if (auto logged = logger_.info("Loading assets from: '{}'", sourcePath); !logged)
            return logged;
        auto& prepared = providers[i];
        auto& source = prepared.provider;
        if (prepared.changes) {
            if (!prepared.changes->empty()) {
                auto refreshed =
                    DirectoryAssetSource::refresh_(std::static_pointer_cast<DirectoryAssetSource>(
                                                       source),
                                                   *prepared.changes, settings_.pathIgnore, *blobs_,
                                                   indexStats_);
                if (!refreshed)
                    return std::unexpected(std::move(refreshed.error()));
                source = std::move(*refreshed);
            }
        } else if (source && prepared.directory) {
            if (auto finished =
                    static_cast<DirectoryAssetSource&>(*source)
                        .finish_paths_(settings_.pathIgnore, settings_.directoryIndex, indexStats_);
                !finished)
                return finished;
        }
        if (!source) {
            auto isDirectory = File::is_directory(sourcePath);
            if (!isDirectory)
                return std::unexpected(std::move(isDirectory.error()));
            prepared.directory = *isDirectory;
            if (*isDirectory) {
                auto created = DirectoryAssetSource::scan_source_(logger_, sourcePath,
                                                                  std::cref(settings_.pathIgnore),
                                                                  sources.freeze);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                indexStats_.scannedDirectories += (*created)->scannedDirectories_;
                source = std::move(*created);
            } else {
                auto created = PackedAssetSource::create(sourcePath, sources.freeze);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                source = std::move(*created);
            }
        }
        if (sources.freeze && prepared.directory) {
            auto& directory = static_cast<DirectoryAssetSource&>(*source);
            if (!directory.frozen_) {
                if (auto frozen = directory.freeze_(*blobs_, indexStats_); !frozen)
                    return frozen;
                // Missing event coverage forces a real walk and capture.
                // Reuse the index only after exact member/byte comparison.
                if (sources.previous) {
                    auto prior = sources.previous->physical_source_(sourcePath, true);
                    if (prior &&
                        directory.same_snapshot_(static_cast<DirectoryAssetSource const&>(*prior)))
                        source = std::move(prior);
                }
            }
        }
        if (auto added = addSource(sourcePath, source); !added)
            return added;
        auto const& metadata = source->metadata();
        if (auto entry = metadata.find_ref("name");
            entry && entry->get().is_type(Json::Type::String)) {
            auto name = entry->get().as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            assetSourcePathsByName_.try_emplace(std::move(*name), std::cref(sourcePath));
        }
        if (auto loaded = runLoadScripts(i, true); !loaded)
            return loaded;
    }
    for (std::size_t i = 0; i < assetSources_.size(); ++i) {
        if (auto loaded = runLoadScripts(i, false); !loaded)
            return loaded;
    }

    loadScriptState->active = false;
    buildingIndex_ = false;

    if (sources.freeze) {
        // Include overridden and erased paths: sourceBytes can still read
        // those snapshots. Count each allocation only once across providers.
        for (auto const& [path, source] : assetSourcePaths_) {
            auto snapshot = source->snapshot_();
            using Files = std::reference_wrapper<AssetSource::Entries const>;
            if (auto entries = std::get_if<Files>(&snapshot)) {
                for (auto const& [name, entry] : entries->get()) {
                    auto account = [&](auto const& owner, std::uint64_t size) {
                        auto [it, inserted] = rawBlobs_.try_emplace(owner, size);
                        if (inserted)
                            indexStats_.rawBytes += size;
                        if (!inserted ||
                            (sources.previous && sources.previous->rawBlobs_.contains(it->first))) {
                            ++indexStats_.reusedBlobs;
                            indexStats_.reusedBytes += size;
                        }
                    };
                    if (auto bytes = std::get_if<std::shared_ptr<AssetBlob const>>(&entry))
                        account(*bytes, (*bytes)->bytes.size());
                    else {
                        auto const& image = std::get<std::shared_ptr<Image const>>(entry);
                        account(image, image->span().size());
                    }
                }
            }
        }
    }

    Sha256Hasher digest;
    StringList digestPaths;
    digestPaths.reserve(files_.size());
    for (auto const& entry : files_) {
        auto lower = entry.first.string().to_lower();
        if (!lower)
            return std::unexpected(std::move(lower.error()));
        digestPaths.push_back(std::move(*lower));
    }
    digestPaths.sort();
    struct SizeGroup {
        std::reference_wrapper<AssetSource> source;
        std::vector<std::reference_wrapper<String const>> paths;
        std::vector<std::expected<StreamOffset, StarException>> sizes;
    };
    struct DigestEntry {
        std::optional<std::reference_wrapper<String const>> path;
        std::size_t group;
        std::size_t index;
    };
    std::vector<SizeGroup> sizeGroups;
    std::unordered_map<std::shared_ptr<AssetSource>, std::size_t> sourceGroups;
    std::vector<DigestEntry> digestEntries;
    digestEntries.reserve(digestPaths.size());
    // Patch subpaths need owned stripped names; deque keeps borrows stable.
    std::deque<String> patchNames;
    auto addSize = [&](std::shared_ptr<AssetSource> const& source, String const& path,
                       std::optional<std::reference_wrapper<String const>> digestPath = {}) {
        auto [group, inserted] = sourceGroups.try_emplace(source, sizeGroups.size());
        if (inserted)
            sizeGroups.push_back({*source, {}, {}});
        auto& requests = sizeGroups[group->second].paths;
        digestEntries.push_back({digestPath, group->second, requests.size()});
        requests.emplace_back(path);
    };
    // Retain a preparation error until all preceding metadata results have been
    // consumed. Group traversal must never determine the first reported error.
    auto prepared = [&]() -> std::expected<void, StarException> {
        // Only the reached prefix is compiled: an earlier match can hide an invalid later pattern.
        std::vector<CompiledRegex> ignorePatterns;
        if (!digestPaths.empty())
            ignorePatterns.reserve(settings_.digestIgnore.size());
        for (auto const& assetPath : digestPaths) {
            bool digestFile = true;
            for (std::size_t i = 0; i < settings_.digestIgnore.size(); ++i) {
                if (i == ignorePatterns.size()) {
                    auto pattern = CompiledRegex::compile(settings_.digestIgnore[i], false);
                    if (!pattern)
                        return std::unexpected(std::move(pattern.error()));
                    ignorePatterns.push_back(std::move(*pattern));
                }
                if (ignorePatterns[i].matches(assetPath, false)) {
                    digestFile = false;
                    break;
                }
            }
            auto assetKey = CaseInsensitiveStringView::create(assetPath);
            if (!assetKey)
                return std::unexpected(std::move(assetKey.error()));
            auto descriptor = files_.get(*assetKey);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            if (digestFile) {
                addSize(descriptor->get().source, descriptor->get().sourceName,
                        std::cref(assetPath));
                for (auto const& pair : descriptor->get().patchSources) {
                    if (pair.first.utf8().find_first_of(":?") == std::string::npos) {
                        addSize(pair.second, pair.first);
                    } else {
                        patchNames.push_back(AssetPath::remove_sub_path(pair.first));
                        addSize(pair.second, patchNames.back());
                    }
                }
            }
        }
        return {};
    }();
    for (auto& group : sizeGroups)
        group.sizes = group.source.get().file_sizes(group.paths);
    for (auto const& entry : digestEntries) {
        if (entry.path)
            digest.push(entry.path->get());
        auto& size = sizeGroups[entry.group].sizes[entry.index];
        if (!size)
            return std::unexpected(std::move(size.error()));
        auto serialized = DataStreamBuffer::serialize(*size);
        if (!serialized)
            return std::unexpected(std::move(serialized.error()));
        digest.push(*serialized);
    }
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    digest_ = digest.compute();

    // The owning factory destroys this object on failure, stopping and joining
    // all workers while their mutexes, Lua engine, and asset sources are alive.
    workerThreads_.reserve(settings_.workerPoolSize);
    workerStopSource_ = std::stop_source{};
    for (unsigned i = 0; i < settings_.workerPoolSize; ++i) {
        auto worker = Thread::invoke("Assets::workerMain", std::mem_fn(&Assets::worker_main_),
                                     std::ref(*this), workerStopSource_.get_token());
        if (!worker)
            return std::unexpected(std::move(worker.error()));
        workerThreads_.push_back(std::move(*worker));
    }

    // preload.config contains files which will be loaded and then told to persist.
    auto preload = json("/preload.config");
    if (!preload)
        return std::unexpected(std::move(preload.error()));
    if (auto logged = logger_.info("Preloading assets"); !logged)
        return logged;
    auto preloadScripts = preload->iterate_array();
    if (!preloadScripts)
        return std::unexpected(std::move(preloadScripts.error()));
    constexpr std::array<std::pair<std::string_view, AssetType>, 5> ASSET_TYPES{
        {{"json", AssetType::Json},
         {"image", AssetType::Image},
         {"audio", AssetType::Audio},
         {"font", AssetType::Font},
         {"bytes", AssetType::Bytes}}};
    auto preloadOrigin = origin("/preload.config");
    for (auto const& script : *preloadScripts) {
        auto typeName = script.get<String>("type");
        if (!typeName)
            return std::unexpected(std::move(typeName.error()));
        auto lowerTypeName = typeName->to_lower();
        if (!lowerTypeName)
            return std::unexpected(std::move(lowerTypeName.error()));
        std::optional<AssetType> type;
        for (auto const& [name, candidate] : ASSET_TYPES) {
            if (lowerTypeName->utf8() == name) {
                type = candidate;
                break;
            }
        }
        if (!type)
            return std::unexpected(
                AssetException::format("Unknown asset type '{}' in preload.config", *typeName));
        auto path = script.get<String>("path");
        if (!path)
            return std::unexpected(std::move(path.error()));
        auto components = AssetPath::split(*path);
        if (auto validated =
                validate_path(components, *type == AssetType::Json || *type == AssetType::Image,
                              *type == AssetType::Image);
            !validated)
            return validated;
        if (*type == AssetType::Json) {
            auto value = json_(std::move(components), true);
            if (!value)
                return std::unexpected(std::move(value.error()));
            continue;
        }
        if (*type == AssetType::Image || *type == AssetType::Audio)
            components.referrer = preloadOrigin;
        auto asset = get_asset_(AssetId{.type = *type, .path = std::move(components)}, true);
        if (!asset)
            return std::unexpected(std::move(asset.error()));
    }
    if (sources.freeze) {
        for (auto const& prepared : providers) {
            if (!prepared.directory) {
                if (auto valid =
                        static_cast<PackedAssetSource&>(*prepared.provider).validate_snapshot();
                    !valid)
                    return valid;
            }
        }
    }
    return {};
}

std::uint64_t Assets::shared_raw_bytes(Assets const& previous) const {
    if (this == std::addressof(previous))
        return indexStats_.rawBytes;
    if (rawBlobs_.size() > previous.rawBlobs_.size())
        return previous.shared_raw_bytes(*this);
    std::uint64_t shared = 0;
    for (auto const& [blob, size] : rawBlobs_)
        if (previous.rawBlobs_.contains(blob))
            shared += size;
    return shared;
}

std::expected<std::optional<AssetFingerprint>, StarException>
Assets::fingerprint(String const& path) const {
    auto descriptor = asset_descriptor(path);
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    if (!*descriptor)
        return std::nullopt;
    AssetReadScope::record_sources();
    auto input = [&](std::shared_ptr<AssetSource> const& source, String const& name,
                     bool patch) -> std::expected<AssetFingerprint::Input, StarException> {
        AssetFingerprint::Input result;
        auto provider = assetSourcePaths_.get_left(source);
        if (!provider)
            return std::unexpected(std::move(provider.error()));
        result.provider = provider->get();
        result.path = name;
        if (auto found = metadataHashes_.find(source); found != metadataHashes_.end()) {
            result.metadata = found->second;
        } else {
            auto hash = metadata_hash(*source);
            if (!hash)
                return std::unexpected(std::move(hash.error()));
            result.metadata = *hash;
        }
        std::optional<String> stripped;
        if (patch && name.utf8().find_first_of(":?") != std::string::npos)
            stripped = AssetPath::remove_sub_path(name);
        auto const& base = stripped ? *stripped : name;
        if (auto blob = source->blob(base)) {
            result.payload = blob->hash;
            result.size = blob->bytes.size();
            return result;
        }

        // A diagnostic request may hash an individual packed member. Neither
        // discovery nor delta comparison reads a whole package for a hash.
        Sha256Hasher payload;
        auto image = source->image(base);
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (*image) {
            result.image = true;
            auto header = Star::format("{}:{}:{}:", (*image)->width(), (*image)->height(),
                                       std::to_underlying((*image)->pixel_format()));
            payload.push(std::span<char const>(header));
        }
        auto reader = source->open(base);
        if (!reader)
            return std::unexpected(std::move(reader.error()));
        auto size = (*reader)->size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        result.size = *size;
        std::array<char, 16384> buffer;
        for (auto remaining = result.size; remaining > 0;) {
            auto chunk = std::span(buffer).first(std::min<std::uint64_t>(remaining, buffer.size()));
            if (auto read = (*reader)->read_full(chunk); !read)
                return std::unexpected(std::move(read.error()));
            payload.push(chunk);
            remaining -= chunk.size();
        }
        payload.compute(result.payload.bytes);
        return result;
    };
    auto const& file = **descriptor;
    auto primary = input(file.source, file.sourceName, false);
    if (!primary)
        return std::unexpected(std::move(primary.error()));
    AssetFingerprint result{std::move(*primary), {}};
    result.patches.reserve(file.patchSources.size());
    for (auto const& [name, source] : file.patchSources) {
        auto patch = input(source, name, true);
        if (!patch)
            return std::unexpected(std::move(patch.error()));
        result.patches.push_back(std::move(*patch));
    }
    return result;
}

Assets::~Assets() {
    if (auto result = stop_workers_(); !result) {
        if (auto logged = logger_.error_exception("Asset worker failed during shutdown",
                                                  ExceptionDiagnostic(result.error()));
            !logged) {
            EmergencyLog::error("Asset worker failed during shutdown: {}",
                                Star::exception_report(result.error()));
            EmergencyLog::error("Asset worker shutdown logging failed: {}",
                                Star::exception_report(logged.error()));
        }
    }
}

std::expected<void, StarException> Assets::stop_workers_() {
    {
        std::lock_guard locker(assetsMutex_);
        workerStopSource_.request_stop();
        assetsQueued_.notify_all();
        assetsDone_.notify_all();
    }
    std::optional<StarException> error;
    for (auto& worker : workerThreads_) {
        auto result = worker.finish();
        if (!result && !error)
            error = std::move(result.error());
    }
    workerThreads_.clear();
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void Assets::hot_reload() {
    auto resetFaults = make_scope_exit([&] { logger_.reset_exception_repeats(); });
    CacheIndex retired;
    std::lock_guard lock(assetsMutex_);
    retired = std::move(assetsCache_);
    clear_asset_data_cache_();
    queue_.clear();
    // The source index is unchanged; only parsed contents become stale.
    framesByFile_.clear();
    patchedFramesByImage_.clear();
    loadEpoch_.fetch_add(1, std::memory_order_release);
    assetsDone_.notify_all();
    assetsQueued_.notify_all();
}

StringList Assets::asset_sources() const {
    AssetReadScope::record_sources();
    std::lock_guard assetsLocker(assetsMutex_);
    return assetSources_;
}

std::expected<JsonObject, StarException>
Assets::asset_source_metadata(String const& sourceName) const {
    AssetReadScope::record_sources();
    std::lock_guard assetsLocker(assetsMutex_);
    auto source = assetSourcePaths_.get_right(sourceName);
    if (!source)
        return std::unexpected(std::move(source.error()));
    return source->get()->metadata();
}

std::optional<std::reference_wrapper<String const>>
Assets::asset_source_path_for_name(String const& name) const& {
    AssetReadScope::record_sources();
    auto source = assetSourcePathsByName_.find(name);
    if (source != assetSourcePathsByName_.end())
        return source->second;
    return {};
}

std::expected<String, StarException> Assets::source_bytes(String const& sourcePath,
                                                          String const& path) const {
    AssetReadScope::record(path);
    AssetReadScope::record_sources();
    auto source = assetSourcePaths_.find_right_ref(sourcePath);
    if (!source)
        return std::unexpected(
            AssetException::format("Cannot read asset '{}' from unknown asset source '{}'", path,
                                   sourcePath));
    // DirectoryAssetSource::read also accepts unindexed filesystem-relative paths.
    if (!source->get()->contains(path))
        return std::unexpected(
            AssetException::format("Asset '{}' is not indexed in {}", path,
                                   source_diagnostic(*source->get(), std::cref(sourcePath))));
    auto data = source->get()->read(path);
    if (!data) {
        auto provider = source_diagnostic(*source->get(), std::cref(sourcePath));
        auto error = std::move(data.error())
                         .with_context(Star::format("Reading asset '{}' from {}", path, provider));
        auto summary = *error.diagnostic_summary();
        summary.kind = ExceptionSummaryKind::Resource;
        summary.asset = path.utf8();
        summary.assetProvider = std::move(provider);
        summary.operation = "Reading source asset bytes";
        return std::unexpected(std::move(error).with_summary(std::move(summary)));
    }
    return String(std::string_view(data->begin(), data->end()));
}

ByteArray Assets::digest() const {
    std::lock_guard assetsLocker(assetsMutex_);
    return digest_;
}

std::expected<bool, StarException> Assets::asset_exists(String const& path) const {
    AssetReadScope::record(path);
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    std::lock_guard assetsLocker(assetsMutex_);
    return files_.contains(*key);
}

void Assets::record_patch_lists_(CaseInsensitiveStringView const& key) const {
    if (auto lists = patchLists_.find_ref(key))
        for (auto const& list : lists->get())
            AssetReadScope::record(list);
}

std::expected<std::optional<Assets::AssetFileDescriptor>, StarException>
Assets::asset_descriptor(String const& path) const {
    AssetReadScope::record(path);
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    std::lock_guard assetsLocker(assetsMutex_);
    auto descriptor = files_.maybe(*key);
    if (descriptor && AssetReadScope::active()) {
        for (auto const& patch : descriptor->patchSources)
            AssetReadScope::record(patch.first);
        record_patch_lists_(*key);
    }
    return descriptor;
}

std::expected<String, StarException> Assets::asset_source(String const& path) const {
    AssetReadScope::record(path);
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    std::lock_guard assetsLocker(assetsMutex_);
    if (auto p = files_.find_ref(*key)) {
        auto source = assetSourcePaths_.get_left(p->get().source);
        if (!source)
            return std::unexpected(std::move(source.error()));
        return source->get();
    }
    return std::unexpected(AssetException(Star::format("No such asset '{}'", path)));
}

std::optional<String> Assets::asset_source_path(std::shared_ptr<AssetSource> const& source) const {
    std::lock_guard assetsLocker(assetsMutex_);
    return assetSourcePaths_.maybe_left(source);
}

std::expected<StringList, StarException> Assets::scan(String const& suffix) const {
    return scan(String{}, suffix);
}

std::expected<StringList, StarException> Assets::scan(String const& prefix,
                                                      String const& suffix) const {
    // Index keys are validated UTF-8. String's case-insensitive prefix/suffix
    // comparisons fold ASCII bytes only; validate the query once, not per key.
    auto equalByte = [](unsigned char lhs, unsigned char rhs) {
        return String::char_equal(lhs, rhs, String::CaseInsensitive);
    };
    auto prefixBytes = std::string_view(prefix.utf8());
    auto suffixBytes = std::string_view(suffix.utf8());
    bool prefixChecked = prefixBytes.empty();
    StringList result;
    auto appendCandidate = [&](String const& path) -> std::expected<void, StarException> {
        // A malformed prefix was never examined when the suffix had no hits.
        if (!prefixChecked) {
            if (auto valid = prefix.size(); !valid)
                return std::unexpected(std::move(valid.error()));
            prefixChecked = true;
        }
        if (prefixBytes.empty() ||
            std::ranges::equal(std::string_view(path.utf8()).substr(0, prefixBytes.size()),
                               prefixBytes, equalByte))
            result.push_back(path);
        return {};
    };

    if (suffixBytes.starts_with('.') && suffixBytes.find('.', 1) == std::string_view::npos) {
        auto extension = scan_extension_(prefix, suffix);
        if (!extension)
            return std::unexpected(std::move(extension.error()));
        if (prefixBytes.empty())
            result.reserve(extension->get().size());
        for (auto const& key : extension->get()) {
            if (auto appended = appendCandidate(key.string()); !appended)
                return std::unexpected(std::move(appended.error()));
        }
    } else {
        AssetReadScope::record_scan(prefix, suffix, false);
        if (!suffixBytes.empty() && !files_.empty()) {
            if (auto valid = suffix.size(); !valid)
                return std::unexpected(std::move(valid.error()));
        }
        if (suffixBytes.empty() && prefixBytes.empty())
            result.reserve(files_.size());
        for (auto const& file : files_) {
            auto const& path = file.first.string();
            auto bytes = std::string_view(path.utf8());
            if (!suffixBytes.empty() &&
                (bytes.size() < suffixBytes.size() ||
                 !std::ranges::equal(bytes.substr(bytes.size() - suffixBytes.size()), suffixBytes,
                                     equalByte)))
                continue;
            if (auto appended = appendCandidate(path); !appended)
                return std::unexpected(std::move(appended.error()));
        }
    }
    return result;
}

const CaseInsensitiveStringSet EMPTY_EXTENSION_SCAN;

std::expected<std::reference_wrapper<CaseInsensitiveStringSet const>, StarException>
Assets::scan_extension(String const& extension) const {
    return scan_extension_({}, extension);
}

std::expected<std::reference_wrapper<CaseInsensitiveStringSet const>, StarException>
Assets::scan_extension_(String const& prefix, String const& extension) const {
    AssetReadScope::record_scan(prefix, extension, true);
    auto bytes = std::string_view(extension.utf8());
    // The extension separator is ASCII; stripping it never splits a UTF8 scalar.
    auto key = CaseInsensitiveStringView::create(bytes.starts_with('.') ? bytes.substr(1) : bytes);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = filesByExtension_.find(*key);
    return std::cref(found != filesByExtension_.end() ? found->second : EMPTY_EXTENSION_SCAN);
}

std::expected<Json, StarException> Assets::json(String const& path) const {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, true, false); !valid)
        return std::unexpected(std::move(valid.error()));
    return json_(std::move(components), false);
}

std::expected<Json, StarException> Assets::json_(AssetPath path, bool persist) const {
    // A selector reads the same immutable document. Pin it across the unlocked query,
    // refresh its recency and replay its dependencies exactly once.
    auto selector = std::exchange(path.subPath, std::nullopt);
    AssetId id{.type = AssetType::Json, .path = std::move(path)};
    auto data = get_asset_(id, persist);
    if (!data)
        return std::unexpected(std::move(data.error()));
    auto const& document = cached_data_ref<JsonData>(**data)->get().json;
    if (!selector)
        return document;
    auto value = document.query(*selector);
    if (!value) {
        id.path.subPath = std::move(selector);
        return std::unexpected(
            resource_failure(AssetException(Star::format("Could not read JSON value {}", id.path),
                                            value.error()),
                             id.path.basePath));
    }
    return value;
}

std::expected<Json, StarException> Assets::fetch_json(Json const& v, String const& dir) const {
    if (!v.is_type(Json::Type::String))
        return v;
    auto path = v.as<String>();
    if (!path)
        return std::unexpected(std::move(path.error()));
    return json(AssetPath::relative_to(dir, *path));
}

std::expected<Assets::AssetId, StarException> Assets::prepare_queued_asset_(AssetType type,
                                                                            String const& path) {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, type != AssetType::Audio, type == AssetType::Image);
        !valid)
        return std::unexpected(std::move(valid.error()));
    if (type == AssetType::Json)
        return AssetId{.type = type, .path = {std::move(components.basePath), {}, {}}};
    components.referrer = AssetReferenceScope::current();
    components.render = AssetRenderScope::current();
    return AssetId{.type = type, .path = std::move(components)};
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::image(AssetPath const& path) const {
    return image_(path, false, std::nullopt);
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::try_image(AssetPath const& path) const {
    return image_(path, true, std::nullopt);
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::image_for_cache(AssetPath const& path, bool tryImage, MediaTrace& trace) const {
    trace.reset();
    return image_(path, tryImage, std::ref(trace));
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::image_(AssetPath const& path, bool tryImage,
               std::optional<std::reference_wrapper<MediaTrace>> receipt) const {
    AssetId id{.type = AssetType::Image, .path = path};
    if (!id.path.referrer)
        id.path.referrer = AssetReferenceScope::current();
    AssetRenderScope::capture(id.path.render);
    if (!id.path.script)
        id.path.script = ImageScriptScope::current();
    auto data = tryImage ? try_asset_(id) : get_asset_(id);
    if (!data)
        return std::unexpected(std::move(data.error()));
    if (!*data)
        return std::shared_ptr<Image const>{};
    if (receipt)
        receipt->get() = (*data)->mediaTrace_;
    return cached_data_ref<ImageData>(**data)->get().image;
}

std::expected<std::shared_ptr<FramesSpecification const>, StarException>
Assets::image_frames(String const& path) const {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, false, false); !valid)
        return std::unexpected(std::move(valid.error()));
    if (AssetPath::is_embedded(components.basePath)) {
        components.render = AssetRenderScope::current();
        auto image = get_asset_({.type = AssetType::Image, .path = std::move(components)});
        if (!image)
            return std::unexpected(std::move(image.error()));
        return cached_data_ref<ImageData>(**image)->get().frames;
    }
    std::unique_lock assetsLocker(assetsMutex_);
    auto frames = best_frames_specification_(path);
    if (!frames)
        return std::unexpected(
            with_referrer(std::move(frames.error()), AssetReferenceScope::current(),
                          AssetRenderScope::current(), ImageScriptScope::current()));
    return frames;
}

std::expected<std::shared_ptr<Audio const>, StarException> Assets::audio(String const& path) const {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, false, false); !valid)
        return std::unexpected(std::move(valid.error()));
    components.referrer = AssetReferenceScope::current();
    components.render = AssetRenderScope::current();
    auto data = get_asset_({.type = AssetType::Audio, .path = std::move(components)});
    if (!data)
        return std::unexpected(std::move(data.error()));
    return cached_data_ref<AudioData>(**data)->get().audio;
}

std::expected<std::shared_ptr<Audio const>, StarException>
Assets::try_audio(String const& path) const {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, false, false); !valid)
        return std::unexpected(std::move(valid.error()));
    components.referrer = AssetReferenceScope::current();
    components.render = AssetRenderScope::current();
    auto data = try_asset_({.type = AssetType::Audio, .path = std::move(components)});
    if (!data)
        return std::unexpected(std::move(data.error()));
    if (*data)
        return cached_data_ref<AudioData>(**data)->get().audio;
    return std::shared_ptr<Audio const>{};
}

std::expected<std::shared_ptr<Font const>, StarException> Assets::font(String const& path) const {
    auto components = AssetPath::split(path);
    if (auto valid = validate_path(components, false, false); !valid)
        return std::unexpected(std::move(valid.error()));
    auto data = get_asset_({.type = AssetType::Font, .path = std::move(components)});
    if (!data)
        return std::unexpected(std::move(data.error()));
    return cached_data_ref<FontData>(**data)->get().font;
}

std::expected<std::shared_ptr<ByteArray const>, StarException>
Assets::bytes(String const& path, bool allowRemote) const {
    auto components = AssetPath::split(path);
    if (AssetPath::is_remote(components.basePath) && !allowRemote)
        return std::unexpected(
            AssetException("Reading embedded bytes requires explicit allowRemote permission"));
    if (auto valid = validate_path(components, false, false); !valid)
        return std::unexpected(std::move(valid.error()));
    auto data = get_asset_({.type = AssetType::Bytes, .path = std::move(components)});
    if (!data)
        return std::unexpected(std::move(data.error()));
    return cached_data_ref<BytesData>(**data)->get().bytes;
}

std::expected<std::unique_ptr<IODevice>, StarException>
Assets::open_file(String const& path) const {
    AssetReadScope::record(path);
    return open_(path);
}

namespace {
auto& cache_bytes(auto& counters, Assets::AssetType type) {
    switch (type) {
        case Assets::AssetType::Json:
            return counters.jsonBytes;
        case Assets::AssetType::Image:
            return counters.imageBytes;
        case Assets::AssetType::Audio:
            return counters.audioBytes;
        case Assets::AssetType::Font:
            return counters.fontBytes;
        case Assets::AssetType::Bytes:
            return counters.rawBytes;
    }
    std::unreachable();
}

// Estimate resident DOM storage, not the length of the serialized document.
// Count nested values in their container and non-inline UTF-8 allocations only.
std::uint64_t json_storage_bytes(Json const& value) {
    auto textStorage = [](String const& text) -> std::size_t {
        auto capacity = text.utf8().capacity();
        return capacity > std::string{}.capacity() ? capacity + 1 : 0;
    };
    std::uint64_t bytes = sizeof(Json);
    switch (value.type()) {
        case Json::Type::String:
            return bytes + sizeof(String) + textStorage(value.string_ref()->get());
        case Json::Type::Array:
            {
                auto const& array = value.array_ref()->get();
                bytes += sizeof(JsonArray) + (array.capacity() - array.size()) * sizeof(Json);
                for (auto const& child : array)
                    bytes += json_storage_bytes(child);
                break;
            }
        case Json::Type::Object:
            {
                auto const& object = value.object_ref()->get();
                bytes += sizeof(JsonObject);
                for (auto const& [key, child] : object)
                    bytes += sizeof(String) + textStorage(key) + json_storage_bytes(child);
                break;
            }
        default:
            break;
    }
    return bytes;
}
}  // namespace

ResourceUsage Assets::cache_usage() const {
    std::lock_guard lock(assetsMutex_);
    return cacheUsage_;
}

ResourceUsage Assets::inherit_cache(Assets const& previous, AssetChanges const& changes) const {
    if (this == std::addressof(previous) || changes.permissions)
        return {};

    HashSet<CaseInsensitiveStringView, CaseInsensitiveStringHash, CaseInsensitiveStringCompare>
        changed;
    changed.reserve(changes.paths.size());
    bool framesChanged = false;
    for (auto const& path : changes.paths) {
        changed.insert(path.view());
        if (!framesChanged)
            framesChanged =
                path.string().ends_with(".frames", String::CaseInsensitive).value_or(true);
    }
    auto modified = [&](std::string_view path) {
        if (changed.empty())
            return false;
        auto key = CaseInsensitiveStringView::create(path);
        return !key || changed.contains(*key);
    };
    auto invalidated = [&](AssetReads const& reads) {
        return reads.generationLocal || (changes.sources && reads.sources) ||
               std::ranges::any_of(reads.paths,
                                   [&](String const& path) { return modified(path.utf8()); }) ||
               (framesChanged && reads.matches_frames(modified)) ||
               std::ranges::any_of(changes.membership,
                                   [&](String const& path) { return reads.matches_scan(path); });
    };

    ResourceUsage inherited;
    // Discovery and preloading have already run. Don't overtake either
    // generation's workers, replace new preloads/failures, or copy old pins.
    std::scoped_lock lock(assetsMutex_, previous.assetsMutex_);
    if (loadEpoch_ != 0 || previous.loadEpoch_ != 0)
        return {};
    for (auto const& [id, old] : previous.assetsCache_) {
        if ((id.type != AssetType::Json && id.type != AssetType::Image) || old->mediaTrace_ ||
            (old->reads && invalidated(*old->reads)) || modified(id.path.basePath.utf8()) ||
            previous.queue_.contains(id) || queue_.contains(id) || assetsCache_.contains(id) ||
            assetErrors_.contains(id))
            continue;
        std::shared_ptr<AssetData> copy;
        if (id.type == AssetType::Json) {
            copy = std::make_shared<JsonData>(cached_data_ref<JsonData>(*old)->get());
            ++inherited.reusedJson;
        } else {
            copy = std::make_shared<ImageData>(cached_data_ref<ImageData>(*old)->get());
            ++inherited.reusedImages;
        }
        copy->forcePersist = false;
        cache_bytes(inherited, id.type) += copy->storageBytes;
        admit_(id, copy, old->tier_ == &previous.working_set_(id.type).hot);
    }
    cacheUsage_.reusedImages += inherited.reusedImages;
    cacheUsage_.reusedJson += inherited.reusedJson;
    return inherited;
}

Assets::WorkingSet& Assets::working_set_(AssetType type) const {
    return workingSets_[std::to_underlying(type)];
}

void Assets::move_to_(Tier& tier, Entry entry) {
    auto& data = *entry->second;
    if (auto* old = data.tier_) {
        tier.order.splice(tier.order.end(), old->order, data.position_);
        old->bytes -= data.storageBytes;
    } else {
        data.position_ = tier.order.insert(tier.order.end(), entry);
    }
    tier.bytes += data.storageBytes;
    data.tier_ = &tier;
}

void Assets::admit_(AssetId const& id, std::shared_ptr<AssetData> const& asset,
                    bool expensive) const {
    // Inherited payloads share immutable backing, never queue links or pins.
    auto entry = assetsCache_.try_emplace(id, asset).first;
    asset->tier_ = nullptr;
    if (id.type == AssetType::Image && asset->probe_) {
        cached_data_ref<ImageData>(*asset)->get().extendedTtl = false;
        asset->probe_ = references_.insert(references_.end(), entry);
    } else if (id.type == AssetType::Audio &&
               cached_data_ref<AudioData>(*asset)->get().promotionBytes) {
        asset->probe_ = promotions_.insert(promotions_.end(), entry);
    } else {
        asset->probe_.reset();
    }
    cache_bytes(cacheUsage_, id.type) += asset->storageBytes;
    // Cost can bypass probation, but a single slow read must not displace proven hits.
    auto limit = cache_bytes(settings_.budget, id.type);
    auto free = limit - limit / 4 - working_set_(id.type).hot.bytes;
    freshen_(entry, expensive && asset->storageBytes <= free);
}

void Assets::freshen_(Entry entry, bool promote) const {
    auto& data = *entry->second;
    data.time = std::chrono::steady_clock::now();
    assetsCache_.move_to_back(entry);
    if (data.probe_) {
        auto& probes = data.type == AssetType::Image ? references_ : promotions_;
        probes.splice(probes.end(), probes, *data.probe_);
    }

    auto& set = working_set_(data.type);
    if (data.forcePersist)
        return move_to_(set.preloaded, entry);
    if (!data.storageBytes)
        return move_to_(set.uncharged, entry);

    auto limit = cache_bytes(settings_.budget, data.type);
    auto capacity = limit - limit / 4;
    if ((!promote && data.tier_ != &set.hot) || data.storageBytes > capacity)
        return move_to_(set.probation, entry);
    move_to_(set.hot, entry);
    while (set.hot.bytes > capacity)
        move_to_(set.probation, set.hot.order.front());
}

void Assets::detach_(Entry entry) const {
    auto& data = *entry->second;
    if (data.probe_) {
        auto& probes = data.type == AssetType::Image ? references_ : promotions_;
        probes.erase(*data.probe_);
        data.probe_.reset();
    }
    data.tier_->order.erase(data.position_);
    data.tier_->bytes -= data.storageBytes;
    cache_bytes(cacheUsage_, data.type) -= data.storageBytes;
}

bool Assets::eligible_(Entry entry) const {
    return entry->second.use_count() == 1 && !entry->second->should_persist() &&
           !queue_.contains(entry->first);
}

void Assets::retire_(Entry entry, Retired& retired) const {
    detach_(entry);
    retired.push_back(std::move(entry->second));
    assetsCache_.erase(entry);
    ++cacheUsage_.evictions;
}

namespace {
// Never carry an iterator across a lock boundary, including across a generation reset.
constexpr std::size_t RETIRE_BATCH = 256;
void release_batch(std::unique_lock<std::mutex>& lock, auto& retired) {
    lock.unlock();
    retired.clear();
    lock.lock();
}
}  // namespace

void Assets::retire_image_aliases_(std::unique_lock<std::mutex>& lock, Retired& retired,
                                   std::optional<std::chrono::steady_clock::time_point> now) const {
    // A frame alias owns the same pixels as its target. Release expired aliases
    // before checking target ownership, or the target gets another full TTL.
    auto& order = working_set_(AssetType::Image).uncharged.order;
    auto const ttl = std::chrono::duration<float>(settings_.assetTimeToLive);
    auto const extended = std::chrono::duration<float>(settings_.referenceImageTimeToLive);
    auto remaining = order.size();
    while (remaining-- && !order.empty()) {
        auto entry = order.front();
        auto const& image = cached_data_ref<ImageData>(*entry->second)->get();
        if (!image.alias || (now && *now - image.time <= (image.extendedTtl ? extended : ttl)) ||
            !eligible_(entry)) {
            // Keep survivors in order without revisiting them after a batch release.
            order.splice(order.end(), order, order.begin());
            continue;
        }
        retire_(entry, retired);
        if (retired.size() == RETIRE_BATCH)
            release_batch(lock, retired);
    }
    if (!retired.empty())
        release_batch(lock, retired);
}

void Assets::clear_cache() const {
    Retired retired;
    std::unique_lock lock(assetsMutex_);
    retire_image_aliases_(lock, retired, std::nullopt);
    for (auto it = assetsCache_.begin(); it != assetsCache_.end();) {
        auto entry = it++;
        if (eligible_(entry))
            retire_(entry, retired);
    }
}

void Assets::trim_(AssetType type, std::unique_lock<std::mutex>& lock, Retired& retired) const {
    auto& set = working_set_(type);
    auto limit = cache_bytes(settings_.budget, type);
    auto& resident = cache_bytes(cacheUsage_, type);
    if (limit && resident <= limit)
        return;

    // Drop image aliases first: their backing can become eligible only after destruction.
    auto aliases = std::min(RETIRE_BATCH, set.uncharged.order.size());
    while (aliases--) {
        auto entry = set.uncharged.order.front();
        if (eligible_(entry))
            retire_(entry, retired);
        else
            move_to_(set.uncharged, entry);
    }
    if (!retired.empty())
        release_batch(lock, retired);

    // External owners can disappear without a cache hit. Rotate a bounded sample rather
    // than rediscovering the entire pinned population at every maintenance tick.
    auto probes = std::min(RETIRE_BATCH, set.held.order.size());
    while (probes--) {
        auto entry = set.held.order.front();
        move_to_(eligible_(entry) ? set.probation : set.held, entry);
    }

    // Trim slightly below the high watermark (whole pages only). Keep a bounded JSON
    // working set even if mandatory content alone exceeds its soft target.
    auto low = limit - (limit / 16 / 4096) * 4096;
    auto reserve = type == AssetType::Json ? limit / 4 : 0;
    auto count = set.probation.order.size() + set.hot.order.size();
    for (std::size_t i = 0; i < count && resident > low; ++i) {
        if (set.probation.bytes + set.hot.bytes <= reserve)
            break;
        auto entry =
            set.probation.order.empty() ? set.hot.order.front() : set.probation.order.front();
        if (eligible_(entry))
            retire_(entry, retired);
        else
            move_to_(set.held, entry);
        if ((i + 1) % RETIRE_BATCH == 0)
            release_batch(lock, retired);
    }
}

void Assets::cleanup() {
    Retired retired;
    std::unique_lock lock(assetsMutex_);
    // Cloning a cursor doesn't require another asset lookup.
    for (auto entry : promotions_)
        queue_hot_audio_(entry->first, cached_data_ref<AudioData>(*entry->second)->get());

    auto pixels = settings_.referenceImagePixelBudget;
    for (auto entry : references_ | std::views::reverse) {
        auto& image = cached_data_ref<ImageData>(*entry->second)->get();
        auto size = std::uint64_t(image.image->width()) * image.image->height();
        image.extendedTtl =
            settings_.referenceImageTimeToLive > settings_.assetTimeToLive && size <= pixels;
        if (image.extendedTtl)
            pixels -= size;
    }

    auto now = std::chrono::steady_clock::now();
    auto ttl = std::chrono::duration<float>(settings_.assetTimeToLive);
    auto referenceTtl = std::chrono::duration<float>(settings_.referenceImageTimeToLive);
    if (!assetsCache_.empty() && now - assetsCache_.begin()->second->time > ttl)
        retire_image_aliases_(lock, retired, now);
    auto remaining = assetsCache_.size();
    auto it = assetsCache_.begin();
    while (remaining-- && it != assetsCache_.end()) {
        auto entry = it++;
        auto& data = *entry->second;
        auto age = now - data.time;
        if (age <= ttl)
            break;
        if (data.type == AssetType::Image && cached_data_ref<ImageData>(data)->get().extendedTtl &&
            age <= referenceTtl)
            continue;
        if (eligible_(entry))
            retire_(entry, retired);
        else {
            data.time = now;
            assetsCache_.move_to_back(entry);
        }
        if (retired.size() == RETIRE_BATCH) {
            release_batch(lock, retired);
            it = assetsCache_.begin();
        }
    }
    for (auto type :
         {AssetType::Json, AssetType::Image, AssetType::Audio, AssetType::Font, AssetType::Bytes})
        trim_(type, lock, retired);
}

bool Assets::AssetId::operator==(AssetId const& assetId) const {
    return std::tie(type, path) == std::tie(assetId.type, assetId.path);
}

std::size_t Assets::AssetIdHash::operator()(AssetId const& id) const {
    return hash_of(id.type, id.path.basePath, id.path.subPath, id.path.directives);
}

bool Assets::JsonData::should_persist() const {
    return forcePersist || !json.unique();
}

bool Assets::ImageData::should_persist() const {
    return forcePersist || (!alias && image.use_count() != 1);
}

bool Assets::AudioData::should_persist() const {
    return forcePersist || audio.use_count() != 1 || audio->promotion.use_count() > 1 ||
           audio->shares_pcm_storage();
}

bool Assets::FontData::should_persist() const {
    return forcePersist || font.use_count() != 1 || font->shares_backing_buffer();
}

bool Assets::BytesData::should_persist() const {
    return forcePersist || bytes.use_count() != 1;
}

std::expected<FramesSpecification, StarException>
Assets::parse_frames_specification_(Json const& frameConfig, String path) {
    FramesSpecification spec;
    spec.framesFile = std::move(path);
    auto frameList = frameConfig.find("frameList");
    if (!frameList)
        return std::unexpected(std::move(frameList.error()));
    if (*frameList) {
        auto list = (*frameList)->get().iterate_object();
        if (!list)
            return std::unexpected(std::move(list.error()));
        for (auto const& pair : *list) {
            auto parsedRect = json_decode<RectI>(pair.second);
            if (!parsedRect)
                return std::unexpected(std::move(parsedRect.error()));
            RectU rect(*parsedRect);
            if (rect.is_empty())
                return std::unexpected(AssetException(
                    Star::format("Empty rect in frame specification in image {} frame {}",
                                 spec.framesFile, pair.first)));
            spec.frames[pair.first] = rect;
        }
    }
    auto frameGrid = frameConfig.find("frameGrid");
    if (!frameGrid)
        return std::unexpected(std::move(frameGrid.error()));
    if (*frameGrid) {
        auto gridResult = (*frameGrid)->get().object_ptr();
        if (!gridResult)
            return std::unexpected(std::move(gridResult.error()));
        auto const& grid = **gridResult;
        Vec2I beginValue{};
        auto beginResult = grid.find_ref("begin");
        if (beginResult) {
            auto parsedBegin = json_decode<Vec2I>(beginResult->get());
            if (!parsedBegin)
                return std::unexpected(std::move(parsedBegin.error()));
            beginValue = *parsedBegin;
        }
        auto sizeConfig = grid.get("size");
        if (!sizeConfig)
            return std::unexpected(std::move(sizeConfig.error()));
        auto sizeResult = json_decode<Vec2I>(sizeConfig->get());
        if (!sizeResult)
            return std::unexpected(std::move(sizeResult.error()));
        auto dimensionsConfig = grid.get("dimensions");
        if (!dimensionsConfig)
            return std::unexpected(std::move(dimensionsConfig.error()));
        auto dimensionsResult = json_decode<Vec2I>(dimensionsConfig->get());
        if (!dimensionsResult)
            return std::unexpected(std::move(dimensionsResult.error()));
        Vec2U begin(beginValue), size(*sizeResult), dimensions(*dimensionsResult);
        if (dimensions[0] == 0 || dimensions[1] == 0)
            return std::unexpected(
                AssetException(Star::format("Image {} \"dimensions\" in frameGrid cannot be zero",
                                            spec.framesFile)));
        if (auto namesConfig = grid.find_ref("names")) {
            auto names = namesConfig->get().array_ptr();
            if (!names)
                return std::unexpected(std::move(names.error()));
            for (std::size_t y = 0; y < (*names)->size(); ++y) {
                if (y >= dimensions[1])
                    return std::unexpected(AssetException(
                        Star::format("Image {} row {} is out of bounds for y-dimension {}",
                                     spec.framesFile, y + 1, dimensions[1])));
                auto const& rowConfig = (**names)[y];
                if (rowConfig.is_null())
                    continue;
                auto row = rowConfig.array_ptr();
                if (!row)
                    return std::unexpected(std::move(row.error()));
                for (std::size_t x = 0; x < (*row)->size(); ++x) {
                    if (x >= dimensions[0])
                        return std::unexpected(AssetException(
                            Star::format("Image {} column {} is out of bounds for x-dimension {}",
                                         spec.framesFile, x + 1, dimensions[0])));
                    auto const& frame = (**row)[x];
                    if (frame.is_null())
                        continue;
                    auto name = frame.as<String>();
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    if (!name->empty())
                        spec.frames[*name] =
                            RectU::with_size(Vec2U(begin[0] + x * size[0], begin[1] + y * size[1]),
                                             size);
                }
            }
        } else {
            for (std::size_t y = 0; y < dimensions[1]; ++y)
                for (std::size_t x = 0; x < dimensions[0]; ++x)
                    spec.frames[Star::to_string(y * dimensions[0] + x)] =
                        RectU::with_size(Vec2U(begin[0] + x * size[0], begin[1] + y * size[1]),
                                         size);
        }
    }
    auto aliasesConfig = frameConfig.find("aliases");
    if (!aliasesConfig)
        return std::unexpected(std::move(aliasesConfig.error()));
    if (*aliasesConfig && !(*aliasesConfig)->get().is_null()) {
        auto const& config = (*aliasesConfig)->get();
        auto aliases = config.object_ref();
        if (!aliases)
            return std::unexpected(json_diagnostic::element<JsonObject>(std::move(aliases.error()),
                                                                        "aliases", config));
        auto const& definitions = aliases->get();
        using FrameName = std::reference_wrapper<String const>;
        auto readAlias = [](String const& key,
                            Json const& value) -> std::expected<FrameName, StarException> {
            auto target = value.string_ref();
            if (!target)
                return std::unexpected(
                    json_diagnostic::at(json_diagnostic::element<String>(std::move(target.error()),
                                                                         key.utf8(), value),
                                        "aliases"));
            return target;
        };
        HashMap<std::string_view, FrameName> compressed;
        std::vector<FrameName> aliasPath;
        for (auto const& [name, definition] : definitions) {
            if (auto cached = compressed.find_ref(name.utf8())) {
                spec.aliases.try_emplace(name, cached->get().get());
                continue;
            }

            auto target = readAlias(name, definition);
            if (!target)
                return std::unexpected(std::move(target.error()));
            aliasPath.clear();
            for (;;) {
                auto alias = definitions.find(target->get());
                if (alias == definitions.end()) {
                    if (!spec.frames.contains(target->get()))
                        return std::unexpected(
                            AssetException(Star::format("No such frame '{}' found for alias '{}'",
                                                        target->get(), name)));
                    break;
                }
                if (auto cached = compressed.find_ref(alias->first.utf8())) {
                    target = cached->get();
                    break;
                }
                if (auto published = spec.aliases.find_ref(alias->first)) {
                    // Borrow the frame key, not a value in the map we are about to grow.
                    target = std::cref(spec.frames.find(published->get())->first);
                    break;
                }
                if (alias->first == name || aliasPath.size() == definitions.size() - 1)
                    return std::unexpected(AssetException(
                        Star::format("Infinite alias loop detected for alias '{}'", name)));
                aliasPath.emplace_back(alias->first);
                target = readAlias(alias->first, alias->second);
                if (!target)
                    return std::unexpected(std::move(target.error()));
            }

            // Keep publication in definition order. Only validated endpoints enter the cache.
            for (auto alias : aliasPath)
                compressed.try_emplace(alias.get().utf8(), *target);
            spec.aliases.try_emplace(name, target->get());
        }
    }
    return spec;
}

std::expected<void, StarException> Assets::publish_queued_assets_(std::span<AssetId> ids) const {
    std::size_t queued = 0;
    MediaLog messages;
    {
        std::lock_guard lock(assetsMutex_);
        if (current_load_epoch_() != loadEpoch_)
            return superseded_load();
        for (auto& id : ids) {
            if (auto entry = assetsCache_.find(id); entry != assetsCache_.end()) {
                ++cacheUsage_.hits;
                freshen_(entry, true);
                if (auto const& trace = entry->second->mediaTrace_)
                    trace->observe(id.path, messages);
            } else if (auto failure = assetErrors_.find_ref(id)) {
                if (auto const& trace = failure->get().mediaTrace)
                    trace->observe(id.path, messages);
            } else {
                ++cacheUsage_.misses;
                auto [task, inserted] =
                    queue_.try_emplace(std::move(id), QueueEntry{QueuePriority::Load, {}});
                if (inserted)
                    ++queued;
                else if (task->first.type == AssetType::Image ||
                         task->first.type == AssetType::Audio)
                    task->second.join(task->first.path, id.path);
            }
        }
    }
    if (queued == 1)
        assetsQueued_.notify_one();
    else if (queued > 1)
        assetsQueued_.notify_all();
    return deliver_media_log_(messages);
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::try_asset_(AssetId const& id) const {
    AssetReadScope::record(id.path.basePath);
    std::lock_guard assetsLocker(assetsMutex_);
    if (current_load_epoch_() != loadEpoch_)
        return superseded_load();
    if (workerError_)
        return std::unexpected(*workerError_);
    if (workerStopSource_.stop_requested())
        return std::unexpected(AssetException("Asset loading stopped"));
    if (auto error = assetErrors_.find_ref(id)) {
        AssetReadScope::replay(error->get().reads);
        return deliver_failure_(id, error->get());
    }
    if (auto entry = assetsCache_.find(id); entry != assetsCache_.end()) {
        ++cacheUsage_.hits;
        freshen_(entry, true);
        if (id.type == AssetType::Audio)
            queue_hot_audio_(id, cached_data_ref<AudioData>(*entry->second)->get());
        AssetReadScope::replay(entry->second->reads);
        if (entry->second->mediaTrace_)
            return deliver_cached_(id, entry->second);
        return entry->second;
    }
    ++cacheUsage_.misses;
    auto [task, inserted] = queue_.try_emplace(id, QueueEntry{QueuePriority::Load, {}});
    if (inserted)
        assetsQueued_.notify_one();
    else if (id.type == AssetType::Image || id.type == AssetType::Audio)
        task->second.join(task->first.path, id.path);
    return std::shared_ptr<AssetData>{};
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::get_asset_(AssetId const& id, bool persist) const {
    AssetReadScope::record(id.path.basePath);
    std::unique_lock assetsLocker(assetsMutex_);
    bool firstProbe = true;
    while (true) {
        if (current_load_epoch_() != loadEpoch_)
            return superseded_load();
        if (workerError_)
            return std::unexpected(*workerError_);
        if (workerStopSource_.stop_requested())
            return std::unexpected(AssetException("Asset loading stopped"));
        if (auto error = assetErrors_.find_ref(id)) {
            AssetReadScope::replay(error->get().reads);
            return deliver_failure_(id, error->get());
        }
        if (auto entry = assetsCache_.find(id); entry != assetsCache_.end()) {
            if (firstProbe)
                ++cacheUsage_.hits;
            AssetReadScope::replay(entry->second->reads);
            if (persist)
                entry->second->forcePersist = true;
            if (firstProbe || persist)
                freshen_(entry, firstProbe);
            if (id.type == AssetType::Audio)
                queue_hot_audio_(id, cached_data_ref<AudioData>(*entry->second)->get());
            if (entry->second->mediaTrace_)
                return deliver_cached_(id, entry->second);
            return entry->second;
        }
        if (std::exchange(firstProbe, false))
            ++cacheUsage_.misses;
        auto worked = do_load_(id);
        if (!worked)
            return std::unexpected(std::move(worked.error()));
        if (!*worked && !workerStopSource_.stop_requested())
            assetsDone_.wait(assetsLocker);
    }
}

static std::uint64_t promotion_growth(Assets::AudioData const& data) {
    return data.promotionBytes - std::min(data.promotionBytes, data.storageBytes);
}

void Assets::queue_hot_audio_(AssetId const& id, AudioData const& data) const {
    // The cached decoder owns one handle; each independent compressed cursor owns another.
    if (!data.promotionBytes || data.audio->promotion.use_count() < 3 ||
        !settings_.workerPoolSize || workerStopSource_.stop_requested())
        return;

    auto limit = settings_.budget.audioBytes;
    auto other = cacheUsage_.audioBytes - data.storageBytes;
    if (other > limit || pendingAudioBytes_ > limit - other ||
        data.promotionBytes > limit - other - pendingAudioBytes_)
        return;

    if (queue_.try_emplace(id, QueueEntry{QueuePriority::PostProcess, {}}).second) {
        pendingAudioBytes_ += promotion_growth(data);
        assetsQueued_.notify_one();
    }
}

std::optional<Assets::WorkerTask> Assets::next_worker_task_() const {
    auto post = queue_.end();
    for (auto it = queue_.begin(); it != queue_.end(); ++it) {
        if (it->second.priority == QueuePriority::Load)
            return WorkerTask{it->first, {}};  // load_asset_ claims it under the same lock.
        if (it->second.priority == QueuePriority::PostProcess)
            post = it;
    }
    if (post == queue_.end())
        return {};
    post->second.priority = QueuePriority::Working;
    return WorkerTask{post->first, PostTask{loadEpoch_, assetsCache_.value(post->first)}};
}

std::expected<void, StarException> Assets::worker_main_(std::stop_token stopToken) {
    while (true) {
        std::unique_lock assetsLocker(assetsMutex_);
        if (stopToken.stop_requested())
            break;

        auto task = next_worker_task_();
        if (!task) {
            // Only one worker collects a fully drained load burst. In particular,
            // queued Working entries still need the shared Lua VM, not an idle GC.
            if (queue_.empty() && luaGcPending_) {
                luaGcPending_ = false;
                assetsLocker.unlock();
                std::expected<void, StarException> collected;
                {
                    std::unique_lock luaLocker(luaMutex_, std::defer_lock);
                    lock_with_diagnostics(luaLocker);
                    collected = luaEngine_->collect_garbage();
                }
                assetsLocker.lock();
                if (!collected) {
                    if (!workerError_)
                        workerError_ = collected.error();
                    workerStopSource_.request_stop();
                    assetsQueued_.notify_all();
                    assetsDone_.notify_all();
                    return std::unexpected(std::move(collected.error()));
                }
            }
            // Queueing and shutdown can happen while the asset mutex is released.
            assetsQueued_.wait(assetsLocker, [&] {
                if (stopToken.stop_requested())
                    return true;
                if (queue_.empty() && luaGcPending_)
                    return true;
                for (auto const& entry : queue_)
                    if (entry.second.priority == QueuePriority::Load ||
                        entry.second.priority == QueuePriority::PostProcess)
                        return true;
                return false;
            });
            continue;
        }

        std::expected<bool, StarException> worked;
        if (task->post) {
            assetsLocker.unlock();
            auto processed = post_process_audio_(*task->post);
            assetsLocker.lock();
            worked = publish_post_(task->id, std::move(*task->post), std::move(processed));
        } else {
            worked = do_load_(task->id);
        }
        if (!worked) {
            if (!workerError_)
                workerError_ = worked.error();
            workerStopSource_.request_stop();
            assetsQueued_.notify_all();
            assetsDone_.notify_all();
            return std::unexpected(std::move(worked.error()));
        }
        if (!*worked && !stopToken.stop_requested()) {
            // We are blocking on some sort of busy asset, so need to wait on
            // something to complete here, rather than spinning and burning cpu.
            assetsDone_.wait(assetsLocker);
            continue;
        }

        // After processing an asset, unlock the main asset mutex and yield so we
        // don't starve other threads.
        assetsLocker.unlock();
        std::this_thread::yield();
    }
    return {};
}

template <typename Function>
requires std::invocable<Function&>
[[nodiscard]] auto Assets::unlock_during_(Function&& function) const {
    // Borrow the caller's ownership: checked callbacks return before we restore
    // the mutex, including on failure, so its guard never outlives an unlocked mutex.
    assetsMutex_.unlock();
    auto result = std::invoke(function);
    assetsMutex_.lock();
    return result;
}

// Take ownership before logging. A sink may re-enter the cache, evict the
// current entry or reload the catalog while the asset mutex is released.
std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::deliver_cached_(AssetId const& id, std::shared_ptr<AssetData> data) const {
    MediaLog messages;
    data->mediaTrace_->observe(id.path, messages);
    if (!messages.empty()) {
        if (auto logged = unlock_during_([&] { return deliver_media_log_(messages); }); !logged)
            return std::unexpected(std::move(logged.error()));
    }
    return data;
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::deliver_failure_(AssetId const& id, AssetFailure const& failure) const {
    auto error = with_request(failure.error, id.path);
    if (failure.mediaTrace) {
        MediaLog messages;
        failure.mediaTrace->observe(id.path, messages);
        if (!messages.empty()) {
            if (auto logged = unlock_during_([&] { return deliver_media_log_(messages); }); !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return std::unexpected(std::move(error));
}

std::expected<void, StarException> Assets::invalidate_frame_file_(String const& path) const {
    auto isFrames = path.ends_with(".frames", String::CaseInsensitive);
    if (!isFrames)
        return std::unexpected(std::move(isFrames.error()));
    if (!*isFrames)
        return {};
    // Load scripts can attach a patch or erase an indexed frame file and query
    // it again in the same group. Leave unrelated stateful patch results alone.
    for (auto it = frameFilesByImage_.begin(); it != frameFilesByImage_.end();) {
        auto matches = it->second.path.equals_ignore_case(path);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (*matches) {
            framesByFile_.remove(it->second.path);
            patchedFramesByImage_.remove(it->first);
            it = frameFilesByImage_.erase(it);
        } else {
            ++it;
        }
    }
    // Decoded images (and errors for their sub-frames) also depend on the spec.
    clear_asset_data_cache_();
    return {};
}

void Assets::clear_asset_data_cache_() const {
    workingSets_ = {};
    references_.clear();
    promotions_.clear();
    assetsCache_.clear();
    assetErrors_.clear();
    mediaEpoch_.reset();
    cacheUsage_.rawBytes = cacheUsage_.jsonBytes = cacheUsage_.imageBytes = 0;
    cacheUsage_.audioBytes = cacheUsage_.fontBytes = 0;
    pendingAudioBytes_ = 0;
}

void Assets::clear_frame_catalog_cache_() const {
    frameFilesByImage_.clear();
    framesByFile_.clear();
    patchedFramesByImage_.clear();
}

std::expected<Assets::FrameFile, StarException>
Assets::find_frame_file_(String const& image) const {
    AssetReads::FrameSearch search(image);
    FrameFile result;
    for (auto candidate = search.next(); !candidate.empty(); candidate = search.next()) {
        ++result.probes;
        auto key = CaseInsensitiveStringView::create(candidate);
        if (!key)
            return std::unexpected(std::move(key.error()));
        if (auto file = files_.find_ref(*key)) {
            // Only unpatched files are independent of patch state and request spelling.
            result.shareable = file->get().patchSources.empty();
            result.path = result.shareable ? file->get().sourceName : String(candidate);
            break;
        }
    }
    return result;
}

std::expected<std::shared_ptr<FramesSpecification const>, StarException>
Assets::best_frames_specification_(String const& image) const {
    for (;;) {
        if (current_load_epoch_() != loadEpoch_)
            return superseded_load();
        auto selected = frameFilesByImage_.find(image);
        if (selected == frameFilesByImage_.end()) {
            auto found = find_frame_file_(image);
            if (!found)
                return std::unexpected(std::move(found.error()));
            if (found->path.empty()) {
                // A frames query need not name a catalog image. Do not intern
                // arbitrary missing names (or spelling variants) indefinitely.
                auto key = CaseInsensitiveStringView::create(image);
                if (!key)
                    return std::unexpected(std::move(key.error()));
                auto file = files_.find_ref(*key);
                if (!file || file->get().sourceName != image) {
                    AssetReadScope::record_frames(image, found->probes);
                    return std::shared_ptr<FramesSpecification const>{};
                }
            }
            selected = frameFilesByImage_.try_emplace(image, std::move(*found)).first;
        }
        auto const& file = selected->second;
        AssetReadScope::record_frames(image, file.probes);
        if (file.path.empty())
            return std::shared_ptr<FramesSpecification const>{};
        auto& cache = file.shareable ? framesByFile_ : patchedFramesByImage_;
        if (auto cached = cache.find_ref(file.shareable ? file.path : image)) {
            AssetReadScope::replay(cached->get().reads);
            return cached->get().spec;
        }

        // Do not borrow a map entry across unlock: another image can rehash it.
        String framesFile = file.path;
        bool shareable = file.shareable;
        LoadEpochScope task(*this, loadEpoch_);
        AssetReadScope::Snapshot frameReads;
        auto parsed = unlock_during_(
            [&]() -> std::expected<std::shared_ptr<FramesSpecification const>, StarException> {
                AssetReads reads;
                AssetReadScope capture(reads, framesFile.utf8());
                auto save = make_scope_exit([&] { frameReads = capture.finish(); });
                auto config = read_json_(framesFile);
                if (!config)
                    return std::unexpected(std::move(config.error()));
                auto spec = parse_frames_specification_(*config, framesFile);
                if (!spec)
                    return std::unexpected(std::move(spec.error()));
                return std::make_shared<FramesSpecification>(std::move(*spec));
            });
        if (task.epoch != loadEpoch_)
            continue;  // Drop stale success or failure; only top-level lookups may retry.
        AssetReadScope::replay(frameReads);
        if (!parsed)
            return std::unexpected(media_failure_(std::move(parsed.error()), image, framesFile));
        FrameEntry entry{std::move(*parsed), std::move(frameReads)};
        if (shareable)
            return cache.try_emplace(std::move(framesFile), std::move(entry)).first->second.spec;
        auto& cached = cache[image];
        cached = std::move(entry);
        return cached.spec;
    }
}

std::expected<std::unique_ptr<IODevice>, StarException> Assets::open_(String const& path) const {
    if (AssetPath::is_embedded(path)) {
        auto data = read_embedded(path, settings_.allowRemoteAssets, DecodeMode::RawBytes);
        if (!data)
            return std::unexpected(std::move(data.error()));
        return std::make_unique<Buffer>(std::move(data->bytes));
    }
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (auto p = files_.find_ref(*key))
        return p->get().source->open(p->get().sourceName);
    return std::unexpected(AssetException(Star::format("No such asset '{}'", path)));
}

std::shared_ptr<ByteArray const> Assets::ReadBytes::share() && {
    if (!blob)
        return std::make_shared<ByteArray>(std::move(owned));
    // Share the payload, not the provider's pin count. Font clones and bytes
    // clients keep this handle alive independently of the frozen index.
    auto owner = std::make_shared<std::shared_ptr<AssetBlob const>>(std::move(blob));
    return std::shared_ptr<ByteArray const>(owner, std::addressof((*owner)->bytes));
}

std::expected<Assets::ReadBytes, StarException> Assets::read_(String const& path) const {
    if (AssetPath::is_embedded(path)) {
        auto data = read_embedded(path, settings_.allowRemoteAssets, DecodeMode::RawBytes);
        if (!data)
            return std::unexpected(std::move(data.error()));
        return ReadBytes{{}, std::move(data->bytes)};
    }
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto file = files_.find_ref(*key);
    if (!file)
        return std::unexpected(AssetException(Star::format("No such asset '{}'", path)));
    auto const& descriptor = file->get();
    if (auto blob = descriptor.source->blob(descriptor.sourceName))
        return ReadBytes{std::move(blob), {}};
    auto bytes = descriptor.source->read(descriptor.sourceName);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return ReadBytes{{}, std::move(*bytes)};
}

std::expected<std::optional<std::pair<Vec2U, PixelFormat>>, StarException>
Assets::image_size_hint(String const& path) const {
    AssetReadScope::record(path);
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto file = files_.find_ref(*key);
    if (!file || !file->get().patchSources.empty())
        return std::nullopt;
    auto const& descriptor = file->get();
    auto failure = [&](StarException error) {
        return std::unexpected(with_referrer(media_failure_(std::move(error), path, {}),
                                             AssetReferenceScope::current(),
                                             AssetRenderScope::current(),
                                             ImageScriptScope::current()));
    };
    auto stored = descriptor.source->image(descriptor.sourceName);
    if (!stored)
        return failure(std::move(stored.error()));
    if (*stored)
        return std::pair{(*stored)->size(), (*stored)->pixel_format()};
    auto device = descriptor.source->open(descriptor.sourceName);
    if (!device)
        return failure(std::move(device.error()));
    auto png = Image::is_png(**device);
    if (!png)
        return failure(std::move(png.error()));
    if (!*png)
        return std::nullopt;
    auto metadata = Image::read_png_metadata(logger_, **device);
    if (!metadata)
        return failure(std::move(metadata.error()));
    return std::pair{std::get<0>(*metadata), std::get<1>(*metadata)};
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::read_image_(String const& path) const {
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto file = files_.find_ref(*key);
    if (!file)
        return std::unexpected(AssetException(Star::format("No such asset '{}'", path)));
    auto stored = file->get().source->image(file->get().sourceName);
    if (!stored)
        return stored;
    auto image = std::move(*stored);
    if (!image) {
        auto device = file->get().source->open(file->get().sourceName);
        if (!device)
            return std::unexpected(std::move(device.error()));
        auto decoded = Image::read_png(logger_, **device);
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        image = std::make_shared<Image>(std::move(*decoded));
    }
    if (!file->get().patchSources.empty()) {
        record_patch_lists_(*key);
        auto const& patches = file->get().patchSources;
        if (buildingIndex_)
            return apply_image_patches_(*image, path, PatchSources(patches));
        return apply_image_patches_(*image, path, patches);
    }
    if (image.use_count() != 1) {
        // A generated image is permanently owned by its source. As for
        // frozen bytes, count only decoder clients as cache pins.
        auto owner = std::make_shared<std::shared_ptr<Image const>>(std::move(image));
        return std::shared_ptr<Image const>(owner, owner->get());
    }
    return image;
}

std::expected<std::shared_ptr<LuaContext>, StarException>
Assets::load_patch_context_(std::span<char const> contents, String const& scriptPath,
                            std::shared_ptr<AssetSource> const& source, String const& targetPath,
                            String const& patchPath) const {
    AssetReadScope::record_generation_local();
    PatchContextKey key{.source = std::ref(*source), .path = scriptPath};
    if (auto cached = patchContexts_.find_ref(key)) {
        AssetReadScope::replay(cached->get().chunkReads);
        return cached->get().context;
    }

    auto context = luaEngine_->create_context();
    if (!context)
        return std::unexpected(std::move(context.error()));
    // The chunk may load other assets and grow the cache. Keep the context in
    // local ownership and look up its slot again only after the chunk succeeds.
    AssetReadScope::Snapshot chunkReads;
    auto loaded = [&] {
        AssetReads reads;
        AssetReadScope capture(reads, scriptPath.utf8());
        auto result = context->load(contents, scriptPath);
        chunkReads = capture.finish();
        return result;
    }();
    AssetReadScope::replay(chunkReads);
    if (!loaded)
        return std::unexpected(lua_patch_failure(std::move(loaded.error()), targetPath, patchPath,
                                                 *source, assetSourcePaths_.find_left_ref(source)));
    auto owned = std::make_shared<LuaContext>(std::move(*context));
    // A new context can itself cross a reload while running its chunk. Keep
    // existing stateful contexts, but never install one from a retired load.
    if (current_load_epoch_() == loadEpoch_)
        patchContexts_.insert_or_assign(std::move(key), PatchContext{owned, std::move(chunkReads)});
    return owned;
}

std::expected<std::shared_ptr<Image const>, StarException>
Assets::apply_image_patches_(Image const& image, String const& path,
                             PatchSources const& patches) const {
    std::unique_lock luaLocker(luaMutex_, std::defer_lock);
    lock_with_diagnostics(luaLocker);
    auto result = luaEngine_->create_userdata(image);
    if (!result)
        return std::unexpected(std::move(result.error()));
    // The result lives across patch reads, but its registry handle must be
    // destroyed under the lock even when native I/O or logging fails.
    auto lockForDestruction = make_scope_exit([&] {
        if (!luaLocker.owns_lock())
            lock_with_diagnostics(luaLocker);
    });
    luaLocker.unlock();
    for (auto const& pair : patches) {
        auto& patchPath = pair.first;
        auto& patchSource = pair.second;
        auto patchStream = read_patch(*patchSource, patchPath, logger_);
        if (!patchStream)
            return std::unexpected(std::move(patchStream.error()));
        if (!*patchStream) {
            AssetReadScope::record_generation_local();
            continue;
        }
        auto isLua = patchPath.ends_with(".lua");
        if (!isLua)
            return std::unexpected(std::move(isLua.error()));
        if (!*isLua) {
            if (auto logged = logger_.warn("Patch '{}' for image '{}' isn't a Lua script, ignoring",
                                           patchPath, path);
                !logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }

        std::string_view ignoredType;
        lock_with_diagnostics(luaLocker);
        {
            AssetScript executing(patchPath, *patchSource,
                                  assetSourcePaths_.find_left_ref(patchSource));
            auto context = load_patch_context_((**patchStream).span(), patchPath, patchSource, path,
                                               patchPath);
            if (!context)
                return std::unexpected(std::move(context.error()));
            auto newResult = (*context)->invoke_path<LuaValue>("patch", *result, path);
            if (!newResult)
                return std::unexpected(
                    lua_patch_failure(std::move(newResult.error()), path, patchPath, *patchSource,
                                      assetSourcePaths_.find_left_ref(patchSource)));
            if (!std::holds_alternative<LuaNilType>(*newResult)) {
                if (std::holds_alternative<LuaUserData>(*newResult)) {
                    auto& userData = std::get<LuaUserData>(*newResult);
                    auto isImage = userData.is<Image>();
                    if (!isImage)
                        return std::unexpected(std::move(isImage.error()));
                    if (*isImage)
                        *result = std::move(userData);
                    else
                        ignoredType = "non-Image userdata value";
                } else {
                    ignoredType = "non-Image value";
                }
            }
        }
        luaLocker.unlock();
        if (!ignoredType.empty()) {
            if (auto logged = logger_.warn("Patch '{}' for image '{}' returned a {}, ignoring",
                                           patchPath, path, ignoredType);
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    lock_with_diagnostics(luaLocker);
    auto resultImage = result->get<Image>();
    if (!resultImage)
        return std::unexpected(std::move(resultImage.error()));
    return std::make_shared<Image>(std::move(resultImage->get()));
}

std::expected<void, StarException>
Assets::report_patch_rejection_(String const& path, std::shared_ptr<AssetSource> const& source,
                                StarException const& error) const {
    auto provider = source_diagnostic(*source, assetSourcePaths_.find_left_ref(source));
    if (error.is<JsonPatchTestFail>())
        return logger_.log_exception(LogLevel::Debug,
                                     Star::format("Patch test failure from file {} in {}", path,
                                                  provider),
                                     ExceptionDiagnostic(error));
    return logger_.error_exception(Star::format("Could not apply patch from file {} in {}", path,
                                                provider),
                                   ExceptionDiagnostic(error));
}

std::expected<void, StarException>
Assets::check_patch_array_(String const& path, std::shared_ptr<AssetSource> const& source,
                           json_patching::Builder& builder, JsonArray const& patchData,
                           Json externalRef) const {
    json_patching::Builder::Group group(builder);
    for (auto const& patch : patchData) {
        switch (patch.type()) {
            case Json::Type::Array:
                {  // Nested groups commit only if the whole group succeeds.
                    auto nested = patch.array_ref();
                    if (!nested)
                        return std::unexpected(std::move(nested.error()));
                    auto patched =
                        check_patch_array_(path, source, builder, nested->get(), externalRef);
                    if (!patched) {
                        auto const& error = patched.error();
                        if (!error.is<JsonPatchTestFail>() && !error.is<JsonPatchException>())
                            return std::unexpected(std::move(patched.error()));
                        if (auto logged = report_patch_rejection_(path, source, error); !logged)
                            return logged;
                    }
                    break;
                }
            case Json::Type::Object:
                {
                    if (auto patched = builder.apply(patch); !patched)
                        return patched;
                    break;
                }
            case Json::Type::String:
                {
                    auto referencePath = patch.string_ref();
                    if (!referencePath)
                        return std::unexpected(std::move(referencePath.error()));
                    builder.seal();
                    auto reference = json(referencePath->get());
                    if (!reference)
                        return std::unexpected(
                            JsonPatchTestFail(Star::format("Unable to load reference asset: {}",
                                                           referencePath->get()),
                                              reference.error()));
                    externalRef = std::move(*reference);
                    break;
                }
            default:
                return std::unexpected(JsonPatchException(
                    Star::format("Patch data is wrong type: {}", Json::type_name(patch.type()))));
        }
    }
    group.commit();
    return {};
}

std::expected<Json, StarException> Assets::read_json_(String const& path) const {
    if (AssetPath::is_embedded(path)) {
        auto data = read_embedded(path, settings_.allowRemoteAssets);
        if (!data)
            return std::unexpected(std::move(data.error()));
        return embedded_data_to_json(*data);
    }
    auto streamData = read_(path);
    if (!streamData)
        return std::unexpected(std::move(streamData.error()));
    auto const& contents = streamData->data();
    auto parsed = input_utf8_json(contents.begin(), contents.end(), JsonParseType::Top);
    if (!parsed)
        return std::unexpected(
            JsonParsingException(Star::format("Cannot parse json file: {}", path), parsed.error()));
    auto key = CaseInsensitiveStringView::create(path);
    if (!key)
        return std::unexpected(
            JsonParsingException(Star::format("Cannot parse json file: {}", path), key.error()));
    auto file = files_.get(*key);
    if (!file)
        return std::unexpected(
            JsonParsingException(Star::format("Cannot parse json file: {}", path), file.error()));
    auto const& patches = file->get().patchSources;
    if (patches.empty())
        return parsed;
    record_patch_lists_(*key);
    auto patched = buildingIndex_ ? apply_json_patches_(*parsed, path, PatchSources(patches))
                                  : apply_json_patches_(*parsed, path, patches);
    if (!patched)
        return std::unexpected(
            JsonParsingException(Star::format("Cannot parse json file: {}", path),
                                 patched.error()));
    return std::move(*patched);
}

std::expected<Json, StarException> Assets::apply_json_patches_(Json const& input,
                                                               String const& path,
                                                               PatchSources const& patches) const {
    json_patching::Builder builder(input);
    for (auto const& pair : patches) {
        auto patchAssetPath = AssetPath::split(pair.first);
        auto& patchBasePath = patchAssetPath.basePath;
        auto& patchSource = pair.second;
        auto patchStream = read_patch(*patchSource, patchBasePath, logger_);
        if (!patchStream)
            return std::unexpected(std::move(patchStream.error()));
        if (!*patchStream) {
            AssetReadScope::record_generation_local();
            continue;
        }
        auto isLua = patchBasePath.ends_with(".lua");
        if (!isLua)
            return std::unexpected(std::move(isLua.error()));
        if (*isLua) {
            std::unique_lock luaLocker(luaMutex_, std::defer_lock);
            lock_with_diagnostics(luaLocker);
            AssetScript executing(patchBasePath, *patchSource,
                                  assetSourcePaths_.find_left_ref(patchSource));
            auto context = load_patch_context_((**patchStream).span(), patchBasePath, patchSource,
                                               path, pair.first);
            if (!context)
                return std::unexpected(std::move(context.error()));
            auto result = builder.take();
            if (!result)
                return result;
            auto newResult = (*context)->invoke_path<Json>("patch", *result, path);
            if (!newResult)
                return std::unexpected(
                    lua_patch_failure(std::move(newResult.error()), path, pair.first, *patchSource,
                                      assetSourcePaths_.find_left_ref(patchSource)));
            builder.reset(*newResult ? std::move(*newResult) : std::move(*result));
        } else {
            auto applyPatch = [&]() -> std::expected<void, StarException> {
                auto& bytes = **patchStream;
                auto patchJson = input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Top);
                if (!patchJson)
                    return std::unexpected(std::move(patchJson.error()));
                if (patchAssetPath.subPath) {
                    auto selected = patchJson->query(*patchAssetPath.subPath);
                    if (!selected)
                        return std::unexpected(std::move(selected.error()));
                    *patchJson = std::move(*selected);
                }
                if (patchJson->is_type(Json::Type::Array)) {
                    auto patchData = patchJson->array_ref();
                    if (!patchData)
                        return std::unexpected(std::move(patchData.error()));
                    auto patched =
                        check_patch_array_(pair.first, patchSource, builder, patchData->get(), {});
                    if (!patched) {
                        auto const& error = patched.error();
                        if (!error.is<JsonPatchTestFail>() && !error.is<JsonPatchException>())
                            return std::unexpected(std::move(patched.error()));
                        if (auto logged = report_patch_rejection_(pair.first, patchSource, error);
                            !logged)
                            return logged;
                    }
                } else if (patchJson->is_type(Json::Type::Object)) {
                    builder.merge_nulling(*patchJson);
                }
                return {};
            };
            auto applied = applyPatch();
            if (!applied) {
                return std::unexpected(
                    JsonParsingException(Star::format("Cannot parse json patch file '{}' from {}",
                                                      patchBasePath,
                                                      source_diagnostic(*patchSource,
                                                                        assetSourcePaths_
                                                                            .find_left_ref(
                                                                                patchSource))),
                                         applied.error()));
            }
        }
    }
    return builder.take();
}

std::expected<bool, StarException> Assets::do_load_(AssetId const& id) const {
    // Also covers recursive frame, alias and directive dependency fallbacks.
    AssetReferenceScope reference(id.path.referrer);
    AssetRenderScope rendering(id.path.render);
    ImageScriptScope script(id.type == AssetType::Image ? id.path.script : ImageScriptSource{});
    auto const epoch = reload_epoch();
    MediaLog messages;
    auto loaded = load_asset_(id, messages);
    if (epoch != loadEpoch_)
        return true;  // Recheck the new epoch instead of waiting for or logging an obsolete task.
    if (!loaded) {
        // Media failures are recorded at their innermost failed dependency.
        auto failed = assetErrors_.find_ref(id);
        if (!failed || !failed->get().mediaTrace) {
            auto operation = Star::format("Error loading asset: {}", id.path);
            auto error = with_request(std::move(loaded.error()), id.path);
            if (auto logged = unlock_during_(
                    [&] { return logger_.error_exception(operation, ExceptionDiagnostic(error)); });
                !logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    if (!messages.empty() && epoch == loadEpoch_) {
        if (auto logged = unlock_during_([&] { return deliver_media_log_(messages); }); !logged)
            return std::unexpected(std::move(logged.error()));
        // A blocking dependency may have finished while the sink ran.
        return true;
    }
    return !loaded || static_cast<bool>(*loaded);
}

std::expected<bool, StarException>
Assets::publish_post_(AssetId const& id, PostTask task,
                      std::expected<std::shared_ptr<AssetData>, StarException> processed) const {
    if (task.epoch != loadEpoch_ || workerStopSource_.stop_requested())
        return true;

    auto& source = cached_data_ref<AudioData>(*task.original)->get();
    pendingAudioBytes_ -= promotion_growth(source);
    // Optional decompression failure retains the readable compressed original.
    std::expected<void, StarException> logged;
    if (!processed) {
        source.promotionBytes = 0;
        auto error = media_failure_(std::move(processed.error()), source.audio->name(), {});
        logged = logger_.error_exception(Star::format("Error post-processing asset: {}", id.path),
                                         ExceptionDiagnostic(with_referrer(std::move(error),
                                                                           id.path.referrer,
                                                                           id.path.render)));
    } else if (*processed != task.original) {
        auto other = cacheUsage_.audioBytes - source.storageBytes;
        auto limit = settings_.budget.audioBytes;
        auto& pcm = cached_data_ref<AudioData>(**processed)->get();
        // Decoder capacity can exceed the frame estimate and other loads can race the
        // decode. Remember the actual cost so a rejected clip won't thrash the workers.
        if (source.promotionBytes && (other > limit || pcm.storageBytes > limit - other)) {
            source.promotionBytes = pcm.storageBytes;
        } else {
            pcm.forcePersist = source.forcePersist;
            pcm.reads = source.reads;
            pcm.mediaTrace_ = source.mediaTrace_;
            source.audio->promotion->pcm.store(pcm.audio);
            task.original = std::move(*processed);
        }
    }
    task.original->needsPostProcessing = false;
    auto entry = assetsCache_.find(id);
    bool hot = entry->second->tier_ == &working_set_(id.type).hot;
    detach_(entry);
    assetsCache_.erase(entry);
    admit_(id, task.original, hot);
    queue_.remove(id);
    assetsDone_.notify_all();
    if (queue_.empty() && luaGcPending_)
        assetsQueued_.notify_one();
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return true;
}

void Assets::publish_asset_failure_(AssetId const& id, StarException const& error,
                                    AssetReadScope::Snapshot reads, MediaTrace trace) const {
    queue_.remove(id);
    assetErrors_.set(id, AssetFailure{error, std::move(reads), std::move(trace)});
    assetsDone_.notify_all();
    if (queue_.empty() && luaGcPending_)
        assetsQueued_.notify_one();
}

// Unlike the queue driver, recursive decoders consume the returned value
// directly, including any nested failure that makes them select a fallback.
std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_dependency_(AssetId const& id, MediaLog& messages, MediaReport& trace,
                         std::optional<std::size_t> group) const {
    AssetReadScope::record(id.path.basePath);
    auto loaded = load_asset_(id, messages);
    if (loaded && *loaded) {
        AssetReadScope::replay((*loaded)->reads);
        if ((*loaded)->mediaTrace_)
            trace.inherit(*(*loaded)->mediaTrace_, group);
    } else if (!loaded && current_load_epoch_() == loadEpoch_) {
        if (auto error = assetErrors_.find_ref(id)) {
            AssetReadScope::replay(error->get().reads);
            if (auto const& child = error->get().mediaTrace) {
                trace.inherit(*child, group);
                trace.dependencyFailed = true;
            }
        }
    }
    return loaded;
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_asset_(AssetId const& id, MediaLog& messages) const {
    if (current_load_epoch_() != loadEpoch_)
        return superseded_load();
    if (auto error = assetErrors_.find_ref(id))
        return std::unexpected(error->get().error);
    if (auto entry = assetsCache_.find(id); entry != assetsCache_.end()) {
        freshen_(entry, true);
        return entry->second;
    }
    auto& taskEntry = queue_[id];
    if (taskEntry.priority == QueuePriority::Working)
        return std::shared_ptr<AssetData>{};
    taskEntry.priority = QueuePriority::Working;
    LoadEpochScope task(*this, loadEpoch_);
    AssetReads reads;
    AssetReadScope capture(reads, id.path.basePath.utf8());
    luaGcPending_ = true;
    MediaReport report;
    auto started = std::chrono::steady_clock::now();
    auto loaded = [&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
        switch (id.type) {
            case AssetType::Json:
                return load_json_(id.path);
            case AssetType::Image:
                return load_image_(id.path, messages, report);
            case AssetType::Audio:
                return load_audio_(id.path);
            case AssetType::Font:
                return load_font_(id.path);
            case AssetType::Bytes:
                return load_bytes_(id.path);
        }
        return std::unexpected(AssetException("Unrecognized asset type"));
    }();
    if (task.epoch != loadEpoch_)
        return superseded_load();
    if (!loaded) {
        AssetReadScope::record_generation_local();
        loaded.error() = id.type == AssetType::Image || id.type == AssetType::Audio
                             ? media_failure_(std::move(loaded.error()), id.path.basePath, {})
                             : resource_failure(std::move(loaded.error()), id.path.basePath);
        bool imageFallback = id.type == AssetType::Image && settings_.missingImage;
        bool audioFallback = id.type == AssetType::Audio && settings_.missingAudio;
        if (!report.dependencyFailed &&
            (id.type == AssetType::Image || id.type == AssetType::Audio))
            report.start(*this, id, loaded.error(), imageFallback || audioFallback, messages);
        if (imageFallback) {
            AssetReadScope::record(*settings_.missingImage);
            loaded = load_image_({*settings_.missingImage, {}, {}}, messages, report);
            if (!loaded)
                loaded.error() =
                    media_failure_(std::move(loaded.error()), *settings_.missingImage, {});
        } else if (audioFallback) {
            AssetReadScope::record(*settings_.missingAudio);
            loaded = load_audio_({*settings_.missingAudio, {}, {}});
            if (!loaded)
                loaded.error() =
                    media_failure_(std::move(loaded.error()), *settings_.missingAudio, {});
        }
        if (task.epoch != loadEpoch_)  // The placeholder load may also have unlocked.
            return superseded_load();
        if (!loaded && (imageFallback || audioFallback)) {
            auto const& fallback =
                imageFallback ? *settings_.missingImage : *settings_.missingAudio;
            report.start(*this, {.type = id.type, .path = {fallback, {}, {}}}, loaded.error(),
                         false, messages);
        }
    }
    MediaTrace trace;
    if (!report.links.empty() && (!loaded || *loaded)) {
        report.epoch = mediaEpoch_;
        trace = std::make_shared<MediaReport const>(std::move(report));
        collect_waiters_(id, trace, messages);
    }
    if (!loaded) {
        publish_asset_failure_(id, loaded.error(), capture.finish(), std::move(trace));
        return std::unexpected(std::move(loaded.error()));
    }
    auto asset = std::move(*loaded);
    if (asset) {
        asset->mediaTrace_ = std::move(trace);
        asset->reads = capture.finish();
        if (asset->needsPostProcessing) {
            queue_[id].priority = QueuePriority::PostProcess;
            assetsQueued_.notify_one();
        } else
            queue_.remove(id);
        if (id.type == AssetType::Image) {
            auto const& image = cached_data_ref<ImageData>(*asset)->get();
            if (!image.alias)
                asset->storageBytes = image.image->span().size_bytes();
        }
        // A frame-sized decode can use spare protected space on the first access.
        auto elapsed = std::chrono::steady_clock::now() - started;
        admit_(id, asset, elapsed >= std::chrono::milliseconds(16));
        assetsDone_.notify_all();
        if (queue_.empty() && luaGcPending_)
            assetsQueued_.notify_one();
    } else {
        queue_[id].priority = QueuePriority::Load;
        assetsQueued_.notify_one();
        if (auto moved = queue_.move_to_back(id); !moved) {
            publish_asset_failure_(id, moved.error(), capture.finish(), {});
            return std::unexpected(std::move(moved.error()));
        }
    }
    return asset;
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_json_(AssetPath const& path) const {
    return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
        auto value = read_json_(path.basePath);
        if (!value)
            return std::unexpected(
                AssetException(Star::format("Could not read JSON asset {}", path), value.error()));
        auto data = std::make_shared<JsonData>();
        data->json = std::move(*value);
        data->storageBytes = json_storage_bytes(data->json);
        return data;
    });
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_image_(AssetPath const& path, MediaLog& messages, MediaReport& trace) const {
    if (auto valid = validate_path(path, true, true); !valid)
        return std::unexpected(std::move(valid.error()));
    if (!path.directives.empty()) {
        auto loaded =
            load_dependency_({.type = AssetType::Image, .path = {path.basePath, path.subPath, {}}},
                             messages, trace, {});
        if (!loaded)
            return loaded;
        if (!*loaded)
            return std::shared_ptr<AssetData>{};
        // Keep loaded owning the wrapper throughout the unlocked image operation.
        auto& source = cached_data_ref<ImageData>(**loaded)->get();
        StringMap<std::shared_ptr<Image const>> references;
        StringList referencePaths;
        auto const& groups = path.directives.list();
        for (std::size_t group = 0; group < groups.size(); ++group) {
            referencePaths.clear();
            for (auto const& operation : groups[group].operations())
                add_image_operation_references(operation, referencePaths);
            if (referencePaths.empty())
                continue;
            auto site = groups[group].script_source();
            if (!site)
                site = ImageScriptScope::current();
            ImageScriptScope script(std::move(site));
            auto failed = [group](StarException error) {
                auto summary = *error.diagnostic_summary();
                summary.directiveGroup = group;
                return std::unexpected(std::move(error).with_summary(std::move(summary)));
            };
            for (auto const& ref : referencePaths) {
                auto components = AssetPath::split(ref);
                if (auto valid = validate_path(components, true, false); !valid)
                    return failed(std::move(valid.error()));
                auto reference =
                    load_dependency_({.type = AssetType::Image, .path = std::move(components)},
                                     messages, trace, group);
                if (!reference)
                    return failed(std::move(reference.error()));
                if (!*reference)
                    return std::shared_ptr<AssetData>{};
                auto& image = cached_data_ref<ImageData>(**reference)->get();
                if (!image.probe_ && settings_.referenceImagePixelBudget &&
                    settings_.referenceImageTimeToLive > settings_.assetTimeToLive)
                    image.probe_ = references_.insert(references_.end(), *image.position_);
                references[ref] = image.image;
            }
        }
        return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
            auto image =
                path.directives
                    .apply_new_image(*source.image,
                                     [&](String const& ref)
                                         -> std::expected<
                                             std::optional<std::reference_wrapper<Image const>>,
                                             StarException> {
                                         if (auto reference = references.find_ref(ref))
                                             return std::optional{std::cref(*reference->get())};
                                         return std::unexpected(AssetException(
                                             Star::format("No such image directive reference '{}'",
                                                          ref)));
                                     });
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto data = std::make_shared<ImageData>();
            data->image = std::make_shared<Image>(std::move(*image));
            return data;
        });
    }
    if (path.subPath) {
        auto loaded = load_dependency_({.type = AssetType::Image, .path = {path.basePath, {}, {}}},
                                       messages, trace, {});
        if (!loaded)
            return loaded;
        if (!*loaded)
            return std::shared_ptr<AssetData>{};
        auto& source = cached_data_ref<ImageData>(**loaded)->get();
        if (!source.frames)
            return std::unexpected(
                AssetException::format("No associated frames file found for image '{}' while "
                                       "resolving image frame '{}'",
                                       path.basePath, path));
        if (auto alias = source.frames->aliases.find_ref(*path.subPath)) {
            auto target = load_dependency_({.type = AssetType::Image,
                                            .path = {path.basePath, alias->get(), path.directives}},
                                           messages, trace, {});
            if (!target)
                return target;
            if (!*target)
                return std::shared_ptr<AssetData>{};
            auto data = std::make_shared<ImageData>();
            data->image = cached_data_ref<ImageData>(**target)->get().image;
            data->alias = true;
            return data;
        }
        auto frame = source.frames->frames.find_ref(*path.subPath);
        if (!frame)
            return std::unexpected(
                media_failure_(AssetException(Star::format("No such frame {} in frames spec {}",
                                                           *path.subPath,
                                                           source.frames->framesFile)),
                               path.basePath, source.frames->framesFile));
        return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
            auto image =
                source.image->sub_image(Vec2U(frame->get().x_min(),
                                              source.image->height() - frame->get().y_max()),
                                        frame->get().size());
            if (!image)
                return std::unexpected(media_failure_(std::move(image.error()), path.basePath,
                                                      source.frames->framesFile));
            auto data = std::make_shared<ImageData>();
            data->image = std::make_shared<Image>(std::move(*image));
            return data;
        });
    }
    if (AssetPath::is_embedded(path.basePath)) {
        return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
            auto embedded = read_embedded(path.basePath, settings_.allowRemoteAssets);
            if (!embedded)
                return std::unexpected(std::move(embedded.error()));
            if (embedded->type != EmbeddedAssetType::Binary &&
                embedded->type != EmbeddedAssetType::Image)
                return std::unexpected(AssetException("Embedded image requires PNG binary data"));
            ExternalBuffer device(embedded->bytes.span());
            auto metadata = Image::read_png_metadata(logger_, device);
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto size = std::get<0>(*metadata);
            if (std::uint64_t(size[0]) * size[1] > MAX_EMBEDDED_DATA_SIZE / 4)
                return std::unexpected(
                    AssetException("Embedded PNG exceeds the 64 MiB decoded pixel limit"));
            if (auto rewound = device.seek(0); !rewound)
                return std::unexpected(std::move(rewound.error()));
            auto image = Image::read_png(logger_, device);
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto data = std::make_shared<ImageData>();
            data->image = std::make_shared<Image>(std::move(*image));
            std::optional<Json> frameConfig;
            String frameName;
            if (std::holds_alternative<ExternalFramesPath>(embedded->frameSource)) {
                frameName = std::move(std::get<ExternalFramesPath>(embedded->frameSource).path);
                auto frames = json(frameName);
                if (!frames)
                    return std::unexpected(
                        media_failure_(std::move(frames.error()), frameName, {}));
                frameConfig = std::move(*frames);
            } else if (std::holds_alternative<EmbeddedFramesPath>(embedded->frameSource)) {
                frameName = "<embedded frames>";
                auto frames =
                    read_embedded(std::get<EmbeddedFramesPath>(embedded->frameSource).path,
                                  settings_.allowRemoteAssets);
                if (!frames)
                    return std::unexpected(std::move(frames.error()));
                auto config = embedded_data_to_json(*frames);
                if (!config)
                    return std::unexpected(std::move(config.error()));
                frameConfig = std::move(*config);
            }
            if (frameConfig) {
                auto frames = parse_frames_specification_(*frameConfig, frameName);
                if (!frames)
                    return std::unexpected(
                        media_failure_(std::move(frames.error()), path.basePath, frameName));
                data->frames = std::make_shared<FramesSpecification>(std::move(*frames));
            }
            return data;
        });
    }
    auto image = unlock_during_([&]() { return read_image_(path.basePath); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto frames = best_frames_specification_(path.basePath);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto data = std::make_shared<ImageData>();
    data->image = std::move(*image);
    data->frames = std::move(*frames);
    return data;
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_audio_(AssetPath const& path) const {
    return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
        auto device = [&]() -> std::expected<std::unique_ptr<IODevice>, StarException> {
            if (!AssetPath::is_embedded(path.basePath))
                return open_(path.basePath);
            auto embedded = read_embedded(path.basePath, settings_.allowRemoteAssets);
            if (!embedded)
                return std::unexpected(std::move(embedded.error()));
            if (embedded->type != EmbeddedAssetType::Binary)
                return std::unexpected(AssetException("Embedded audio requires binary data"));
            return std::make_unique<Buffer>(std::move(embedded->bytes));
        }();
        if (!device)
            return std::unexpected(std::move(device.error()));
        auto audio = Audio::create(std::move(*device), path.basePath);
        if (!audio)
            return std::unexpected(std::move(audio.error()));
        auto data = std::make_shared<AudioData>();
        if (audio->compressed()) {
            audio->promotion = std::make_shared<AudioPromotion>();
            auto duration = audio->total_time();
            if (!duration)
                return std::unexpected(std::move(duration.error()));
            data->needsPostProcessing = *duration < settings_.audioDecompressLimit;
            if (!data->needsPostProcessing) {
                auto frames = audio->total_samples();
                if (!frames)
                    return std::unexpected(std::move(frames.error()));
                auto frameBytes = std::uint64_t(audio->channels()) * sizeof(std::int16_t);
                if (*frames <= settings_.budget.audioBytes / frameBytes)
                    data->promotionBytes = *frames * frameBytes;
            }
        }
        data->audio = std::make_shared<Audio>(std::move(*audio));
        data->storageBytes = data->audio->storage_bytes();
        return data;
    });
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_font_(AssetPath const& path) const {
    return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
        auto bytes = [&]() -> std::expected<ReadBytes, StarException> {
            if (!AssetPath::is_embedded(path.basePath))
                return read_(path.basePath);
            auto embedded = read_embedded(path.basePath, settings_.allowRemoteAssets);
            if (!embedded)
                return std::unexpected(std::move(embedded.error()));
            if (embedded->type != EmbeddedAssetType::Binary)
                return std::unexpected(AssetException("Embedded font requires binary data"));
            return ReadBytes{{}, std::move(embedded->bytes)};
        }();
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        auto size = bytes->data().capacity();
        auto font = Font::load(*fontLibrary_, std::move(*bytes).share());
        if (!font)
            return std::unexpected(std::move(font.error()));
        auto data = std::make_shared<FontData>();
        data->storageBytes = size;
        data->font = std::move(*font);
        return data;
    });
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::load_bytes_(AssetPath const& path) const {
    return unlock_during_([&]() -> std::expected<std::shared_ptr<AssetData>, StarException> {
        auto bytes = read_(path.basePath);
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        auto data = std::make_shared<BytesData>();
        data->bytes = std::move(*bytes).share();
        data->storageBytes = data->bytes->capacity();
        return data;
    });
}

std::expected<std::shared_ptr<Assets::AssetData>, StarException>
Assets::post_process_audio_(PostTask const& task) const {
    LoadEpochScope scope(*this, task.epoch);
    auto audioData = cached_data_ref<AudioData>(*task.original);
    if (!audioData)
        return std::unexpected(AssetException("Expected cached audio for post-processing"));
    // A burst can finish while the task is queued behind regular asset loads.
    if (audioData->get().promotionBytes && audioData->get().audio->promotion.use_count() < 3)
        return task.original;
    auto audio = audioData->get().audio->uncompressed_copy();
    if (!audio)
        return std::unexpected(std::move(audio.error()));
    auto data = std::make_shared<AudioData>();
    data->audio = std::make_shared<Audio>(std::move(*audio));
    data->storageBytes = data->audio->storage_bytes();
    return data;
}

}  // namespace Star
