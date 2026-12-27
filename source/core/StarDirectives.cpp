import std;
import star.string;
import star.format;
import star.hash;
import star.json;
import star.xx_hash;
import star.list;
import star.image_processing;
import star.image_operation_budget;
import star.data_stream;
import star.string_view;
import star.directives;
import star.image;
import star.logging;
import star.vector;
import star.rect;

namespace Star {

ImageScriptSource& ImageScriptScope::storage_() noexcept {
    // Keep non-trivial TLS initialization and teardown in one TU on MinGW.
    static constinit thread_local ImageScriptSource source;
    return source;
}

struct Directives::Shared {
    Shared(List<Entry>&& entries, String&& string)
        : entries(std::move(entries)),
          string(std::move(string)),
          hash(xx_hash3(std::span<char const>(this->string.utf8()))) {}

    void load_operations() const {
        std::call_once(loaded, [&] {
            List<ImageOperation> parsed;
            parsed.reserve(entries.size());
            bool hasErrors = false;
            for (auto const& entry : entries) {
                auto operation = image_operation_from_string(
                    std::string_view(string.utf8()).substr(entry.begin, entry.length));
                hasErrors |= std::holds_alternative<ErrorImageOperation>(operation);
                parsed.push_back(std::move(operation));
            }
            if (hasErrors)
                reported = std::make_unique<std::atomic<bool>[]>(entries.size());
            operations = std::move(parsed);
        });
    }

    List<Entry> entries;
    String string;
    std::size_t hash;
    ImageScriptSource script = ImageScriptScope::current();
    mutable std::once_flag loaded;
    mutable List<ImageOperation> operations;
    mutable std::unique_ptr<std::atomic<bool>[]> reported;
};

Directives::Directives() = default;

Directives::Directives(String const& directives) {
    parse_(String(directives));
}

Directives::Directives(String&& directives) {
    parse_(std::move(directives));
}

Directives::Directives(std::string_view directives) {
    parse_(String(directives));
}

Directives::Directives(Directives&& directives) noexcept = default;

Directives::Directives(Directives const& directives) = default;

Directives::~Directives() = default;

Directives& Directives::operator=(String const& s) {
    if (shared_ && shared_->string == s && shared_->script == ImageScriptScope::current())
        return *this;

    parse_(String(s));
    return *this;
}

Directives& Directives::operator=(String&& s) {
    if (shared_ && shared_->string == s && shared_->script == ImageScriptScope::current()) {
        s.clear();
        return *this;
    }

    parse_(std::move(s));
    return *this;
}

Directives& Directives::operator=(std::string_view s) {
    if (shared_ && shared_->string.utf8().compare(s) == 0 &&
        shared_->script == ImageScriptScope::current())
        return *this;

    parse_(String(s));
    return *this;
}

Directives& Directives::operator=(Directives&& other) noexcept = default;

Directives& Directives::operator=(Directives const& other) = default;

ImageScriptSource Directives::script_source() const noexcept {
    return shared_ ? shared_->script : nullptr;
}

void Directives::load_operations() const {
    if (shared_)
        shared_->load_operations();
}

void Directives::parse_(String&& directives) {
    if (directives.empty()) {
        shared_.reset();
        return;
    }

    List<Entry> entries;
    auto bytes = std::string_view(directives.utf8());
    for (std::size_t begin = 0; begin < bytes.size();) {
        auto end = bytes.find('?', begin);
        if (end == std::string_view::npos)
            end = bytes.size();
        if (end != begin)
            entries.push_back(Entry{begin, end - begin, entries.size()});
        begin = end + 1;
    }

    if (entries.empty()) {
        shared_.reset();
        return;
    }

    bool preload = bytes.size() < 1000;
    shared_ = std::make_shared<Shared const>(std::move(entries), std::move(directives));
    if (preload)
        load_operations();
}

std::span<Directives::Entry const> Directives::entries() const& {
    return shared_ ? std::span<Entry const>(shared_->entries) : std::span<Entry const>{};
}

std::span<ImageOperation const> Directives::operations() const& {
    load_operations();
    return shared_ ? std::span<ImageOperation const>(shared_->operations)
                   : std::span<ImageOperation const>{};
}

StringView Directives::entry_string(Entry const& entry) const& {
    return std::string_view(shared_->string.utf8()).substr(entry.begin, entry.length);
}

ImageOperation const& Directives::entry_operation(Entry const& entry) const& {
    load_operations();
    return shared_->operations[entry.index];
}

bool Directives::error_reported_(Entry const& entry) const {
    if (!std::holds_alternative<ErrorImageOperation>(entry_operation(entry)))
        return true;
    return shared_->reported[entry.index].load(std::memory_order_relaxed);
}

void Directives::mark_error_reported_(Entry const& entry) const {
    shared_->reported[entry.index].store(true, std::memory_order_relaxed);
}

StringView Directives::prefix() const& {
    if (!shared_ || shared_->string.utf8()[0] == '?')
        return "";
    return entry_string(shared_->entries.front());
}

String Directives::string() const {
    if (!shared_)
        return "";
    else
        return shared_->string;
}

std::optional<std::reference_wrapper<String const>> Directives::maybe_string() const& {
    if (!shared_)
        return std::nullopt;
    else
        return std::cref(shared_->string);
}

String Directives::build_string() const {
    String built;
    if (shared_) {
        built.reserve(shared_->string.utf8().size());
        for (auto const& entry : shared_->entries) {
            if (entry.begin > 0)
                built += "?";
            built += entry_string(entry);
        }
    }
    return built;
}

String& Directives::append_to(String& out) const {
    if (shared_) {
        out.reserve(out.utf8().size() + shared_->string.utf8().size());
        out += shared_->string;
    }
    return out;
}

std::size_t Directives::hash() const {
    return shared_ ? shared_->hash : 0;
}

std::size_t Directives::size() const {
    return shared_ ? shared_->entries.size() : 0;
}

bool Directives::empty() const {
    return !shared_;
}

Directives::operator bool() const {
    return !empty();
}

bool Directives::equals(Directives const& other) const {
    if (shared_ == other.shared_)
        return true;
    return hash() == other.hash() && shared_ && other.shared_ &&
           shared_->string == other.shared_->string;
}

bool Directives::equals(String const& string) const {
    auto directiveString = maybe_string();
    return directiveString ? string == directiveString->get() : string.empty();
}

bool Directives::operator==(Directives const& other) const {
    return equals(other);
}

bool Directives::operator==(String const& string) const {
    return equals(string);
}

bool Directives::operator!=(Directives const& other) const {
    return !equals(other);
}

bool Directives::operator!=(String const& string) const {
    return !equals(string);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, Directives& directives) {
    String string;
    auto read = ds.read(string);
    if (!read)
        return std::unexpected(std::move(read.error()));
    ImageScriptScope wire({});
    directives.parse_(std::move(string));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, Directives const& directives) {
    Directives const owner = directives;
    if (auto text = owner.maybe_string())
        return ds << text->get();
    return ds << String{};
}

DirectivesGroup::DirectivesGroup() = default;

DirectivesGroup::DirectivesGroup(String const& directives) {
    append(Directives(directives));
}

DirectivesGroup::DirectivesGroup(String&& directives) {
    append(Directives(std::move(directives)));
}

DirectivesGroup::DirectivesGroup(DirectivesGroup const& directives)
    : directives_(directives.directives_),
      count_(directives.count_),
      hash_(directives.hash_.load(std::memory_order_relaxed)) {}

DirectivesGroup::DirectivesGroup(DirectivesGroup&& directives) noexcept
    : directives_(std::move(directives.directives_)),
      count_(std::exchange(directives.count_, 0)),
      hash_(directives.hash_.exchange(0, std::memory_order_relaxed)) {
    directives.directives_.clear();
}

DirectivesGroup& DirectivesGroup::operator=(DirectivesGroup const& directives) {
    if (this != &directives) {
        directives_ = directives.directives_;
        count_ = directives.count_;
        hash_.store(directives.hash_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    return *this;
}

DirectivesGroup& DirectivesGroup::operator=(DirectivesGroup&& directives) noexcept {
    if (this != &directives) {
        directives_ = std::move(directives.directives_);
        count_ = std::exchange(directives.count_, 0);
        hash_.store(directives.hash_.exchange(0, std::memory_order_relaxed),
                    std::memory_order_relaxed);
        directives.directives_.clear();
    }
    return *this;
}

DirectivesGroup::~DirectivesGroup() = default;

bool DirectivesGroup::empty() const {
    return count_ == 0;
}

DirectivesGroup::operator bool() const {
    return !empty();
}

bool DirectivesGroup::compare(DirectivesGroup const& other) const {
    if (count_ != other.count_ || directives_.size() != other.directives_.size() ||
        hash() != other.hash())
        return false;
    return std::equal(directives_.begin(), directives_.end(), other.directives_.begin());
}

void DirectivesGroup::append(Directives directives) {
    if (directives.empty())
        return;
    count_ += directives.size();
    directives_.emplace_back(std::move(directives));
    hash_.store(0, std::memory_order_relaxed);
}

void DirectivesGroup::clear() {
    directives_.clear();
    count_ = 0;
    hash_.store(0, std::memory_order_relaxed);
}

DirectivesGroup& DirectivesGroup::operator+=(Directives other) {
    append(std::move(other));
    return *this;
}

String DirectivesGroup::to_string() const {
    String string;
    append_to(string);
    return string;
}

void DirectivesGroup::append_to(String& string) const {
    std::size_t capacity = string.utf8().size();
    for (auto const& directives : directives_)
        capacity += directives.maybe_string()->get().utf8().size() + 1;
    string.reserve(capacity);
    for (auto const& directives : directives_) {
        auto const& text = directives.maybe_string()->get();
        if (!string.empty() && string.utf8().back() != '?' && text.utf8()[0] != '?')
            string.append("?");
        string += text;
    }
}

// Capture the opcode at the point of failure, not the last directive in a
// generated image. Never copy a replacement table into the operation field.
static std::unexpected<StarException> directive_failure(StarException error, std::size_t group,
                                                        Directives const& owner,
                                                        Directives::Entry const& entry) {
    auto summary = *error.diagnostic_summary();
    summary.directiveGroup = group;
    auto text = owner.entry_string(entry).utf8();
    auto name = text.substr(0, text.find_first_of("=;"));
    if (summary.operation.empty() && name.size() <= 64)
        summary.operation = name;
    return std::unexpected(std::move(error).with_summary(std::move(summary)));
}

// When a callback is present, callers pin the owners before borrowing here:
// even copying the callback can replace or clear the original group.
static std::expected<void, StarException>
collect_image_operations(List<Directives> const& owners,
                         List<std::reference_wrapper<ImageOperation const>>& operations) {
    bool first = true;
    for (std::size_t group = 0; group < owners.size(); ++group) {
        auto const& directives = owners[group];
        auto parsed = directives.operations();
        for (auto const& entry : directives.entries()) {
            ImageOperation const& operation = parsed[entry.index];
            if (std::holds_alternative<ErrorImageOperation>(operation))
                return directive_failure(std::get<ErrorImageOperation>(operation).cause, group,
                                         directives, entry);
            if (!first && entry.begin != 0 && std::holds_alternative<NullImageOperation>(operation))
                return directive_failure(DirectivesException::format("Invalid image operation: {}",
                                                                     directives.entry_string(
                                                                         entry)),
                                         group, directives, entry);
            // Accepted group prefixes only promote 24-bit input, already done by any
            // preceding executable operation. Omit redundant prefixes across groups.
            if (!std::holds_alternative<NullImageOperation>(operation) || operations.empty())
                operations.push_back(std::cref(operation));
            first = false;
        }
    }
    return {};
}

// On failure only, map the borrowed operation back to the group that owns it.
// A shrinking crop and redundant prefixes can already be absent from the sequence.
static std::expected<void, StarException>
apply_image_sequence(List<Directives> const& owners,
                     List<std::reference_wrapper<ImageOperation const>> const& operations,
                     Image& image, ImageReferenceCallback refCallback) {
    std::size_t failedIndex{};
    auto applied =
        process_image_operations(std::span<std::reference_wrapper<ImageOperation const> const>(
                                     operations),
                                 image, std::move(refCallback), std::ref(failedIndex));
    if (applied)
        return {};
    auto const& failed = operations[failedIndex].get();
    for (std::size_t group = 0; group < owners.size(); ++group) {
        auto const& owner = owners[group];
        auto parsed = owner.operations();
        for (auto const& entry : owner.entries()) {
            if (std::addressof(parsed[entry.index]) == std::addressof(failed))
                return directive_failure(std::move(applied.error()), group, owner, entry);
        }
    }
    return applied;
}

std::expected<Image, StarException>
DirectivesGroup::apply_new_image(Image const& image, ImageReferenceCallback refCallback) const {
    List<std::reference_wrapper<ImageOperation const>> operations;
    operations.reserve(count_);
    auto owners = refCallback ? std::optional(directives_) : std::nullopt;
    auto collected = collect_image_operations(owners ? *owners : directives_, operations);
    std::optional<Image> result;
    if (image.bytes_per_pixel() == 3 || image.bytes_per_pixel() == 4) {
        for (std::size_t i = 0; i < operations.size(); ++i) {
            auto const& operation = operations[i].get();
            if (std::holds_alternative<CropImageOperation>(operation)) {
                auto const& crop = std::get<CropImageOperation>(operation);
                auto min = crop.subset.min(), max = crop.subset.max();
                if (min[0] >= 0 && min[1] >= 0 && max[0] >= min[0] && max[1] >= min[1] &&
                    std::uint64_t(max[0]) <= image.width() &&
                    std::uint64_t(max[1]) <= image.height() &&
                    std::uint64_t(max[0] - min[0]) * (max[1] - min[1]) <
                        std::uint64_t(image.width()) * image.height()) {
                    // Exactly the in-place optimizer's safe reorder, seeded from the
                    // original source instead of first copying all of its pixels.
                    [[maybe_unused]] auto operationCallback = refCallback;
                    if (!ImageOperationBudget{}.fits(Vec2U(crop.subset.size()), 4))
                        return std::unexpected(ImageOperationBudget::error());
                    auto cropped = image.sub_image(Vec2U(min), Vec2U(crop.subset.size()));
                    if (!cropped)
                        return std::unexpected(std::move(cropped.error()));
                    result.emplace(std::move(*cropped));
                    if (result->bytes_per_pixel() == 3)
                        *result = result->convert(result->pixel_format() == PixelFormat::BGR24
                                                      ? PixelFormat::BGRA32
                                                      : PixelFormat::RGBA32);
                    operations.erase(operations.begin() + i);
                }
                break;
            }
            // Scanlines depend on absolute y, and references can alias the original.
            if (!std::holds_alternative<NullImageOperation>(operation) &&
                !std::holds_alternative<HueShiftImageOperation>(operation) &&
                !std::holds_alternative<SaturationShiftImageOperation>(operation) &&
                !std::holds_alternative<BrightnessMultiplyImageOperation>(operation) &&
                !std::holds_alternative<FadeToColorImageOperation>(operation) &&
                !std::holds_alternative<SetColorImageOperation>(operation) &&
                !std::holds_alternative<ColorReplaceImageOperation>(operation) &&
                !std::holds_alternative<MultiplyImageOperation>(operation))
                break;
        }
    }
    if (!result) {
        if (!operations.empty() &&
            !ImageOperationBudget{}.fits(image.size(), image.bytes_per_pixel()))
            return std::unexpected(ImageOperationBudget::error());
        result.emplace(image);
    }
    auto applied = apply_image_sequence(owners ? *owners : directives_, operations, *result,
                                        std::move(refCallback));
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    if (!collected)
        return std::unexpected(std::move(collected.error()));
    return std::move(*result);
}

std::expected<void, StarException>
DirectivesGroup::apply_existing_image(Image& image, ImageReferenceCallback refCallback) const {
    List<std::reference_wrapper<ImageOperation const>> operations;
    operations.reserve(count_);
    auto owners = refCallback ? std::optional(directives_) : std::nullopt;
    auto collected = collect_image_operations(owners ? *owners : directives_, operations);
    // A later parse error must not hide an earlier execution error or discard
    // the successfully applied prefix of an existing-image operation.
    auto applied = apply_image_sequence(owners ? *owners : directives_, operations, image,
                                        std::move(refCallback));
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    return collected;
}

std::size_t DirectivesGroup::hash() const {
    auto cached = hash_.load(std::memory_order_relaxed);
    if (cached != 0)
        return cached;
    XXHash3 hasher;
    for (auto const& directives : directives_) {
        auto bytes = std::bit_cast<std::array<char, sizeof(std::size_t)>>(directives.hash());
        hasher.push(bytes);
    }

    auto result = hasher.digest();
    hash_.store(result, std::memory_order_relaxed);
    return result;
}

List<Directives> const& DirectivesGroup::list() const& {
    return directives_;
}

bool operator==(DirectivesGroup const& a, DirectivesGroup const& b) {
    return a.compare(b);
}

bool operator!=(DirectivesGroup const& a, DirectivesGroup const& b) {
    return !a.compare(b);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, DirectivesGroup& directivesGroup) {
    String string;
    auto read = ds.read(string);
    if (!read)
        return std::unexpected(std::move(read.error()));
    ImageScriptScope wire({});
    directivesGroup = DirectivesGroup(std::move(string));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, DirectivesGroup const& directivesGroup) {
    // The historical flattened string codec preserves ordinary bytes, but not
    // arbitrary child boundaries or prefixes used by structural group identity.
    auto written = ds.write(directivesGroup.to_string());
    if (!written)
        return std::unexpected(std::move(written.error()));
    return std::ref(ds);
}

std::size_t ValueHash<DirectivesGroup>::operator()(DirectivesGroup const& s) const {
    return s.hash();
}

}  // namespace Star