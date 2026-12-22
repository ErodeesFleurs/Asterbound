module;
import std;
import star.string;
import star.format;
import star.json;
import star.json_path;

namespace Star {
// Only a fresh copy can acquire a mutable owner. The Json view of that copy
// stays private to the builder until it drops all write access.
class JsonPatchStorage {
public:
    template <json_container Container>
    static Container const& read(Json const& value) {
        return *std::get<std::shared_ptr<Container const>>(value.data_);
    }

    template <json_container Container>
    static std::shared_ptr<Container> detach(Json& value) {
        auto const& source = read<Container>(value);
        std::shared_ptr<Container> copy;
        if constexpr (std::same_as<Container, JsonArray>) {
            // Leave room for the first insertion instead of immediately
            // reallocating and moving the just-copied elements.
            copy = std::make_shared<JsonArray>();
            copy->reserve(source.size() + 1);
            copy->insert(copy->end(), source.begin(), source.end());
        } else {
            copy = std::make_shared<JsonObject>(source);
        }
        value.data_ = copy;
        return copy;
    }

    static void const* identity(Json const& value) {
        if (value.type() == Json::Type::Array)
            return &read<JsonArray>(value);
        if (value.type() == Json::Type::Object)
            return &read<JsonObject>(value);
        return nullptr;
    }
};
}  // namespace Star

export module star.json_patch;

export namespace Star {
struct JsonPatchExceptionTag {
    static constexpr std::string_view name() {
        return "JsonPatchException";
    }
};
using JsonPatchException = StarError<JsonPatchExceptionTag, JsonException>;
struct JsonPatchTestFailTag {
    static constexpr std::string_view name() {
        return "JsonPatchTestFail";
    }
};
using JsonPatchTestFail = StarError<JsonPatchTestFailTag, StarException>;

// Applies RFC6902 operations, preserving patch diagnostics and test-failure categories.
std::expected<Json, StarException> json_patch(Json const& base, JsonArray const& patch);
namespace json_patching {
std::expected<Json, StarException> apply_operation(Json const& base, Json const& op);
// Raw merge preserves traversal/parsing errors without the dispatch failure wrapper.
std::expected<Json, StarException> apply_merge(Json const& base, Json const& op);

// A sequence of patch files shares one draft. Only explicit groups need an
// undo log; json_patch itself discards the whole builder on failure.
class Builder {
private:
    enum class Change { Add, Remove, Replace, Merge };
    struct ArrayEdit {
        std::shared_ptr<JsonArray> array;
        std::size_t index;
        Change change;
        Json previous;
        void undo(Builder& builder);
    };
    struct ObjectEdit {
        std::shared_ptr<JsonObject> object;
        String key;
        std::optional<Json> previous;
        void undo(Builder& builder);
    };

    struct Draft {
        std::weak_ptr<void> owner;
        std::size_t opened;
    };

    Json root_;
    std::unordered_map<void const*, Draft> drafts_;
    std::vector<std::variant<ArrayEdit, ObjectEdit>> undo_;
    std::size_t depth_ = 0;
    std::size_t groupId_ = 0;
public:
    explicit Builder(Json base) : root_(std::move(base)) {}
    Builder(Builder const&) = delete;
    Builder& operator=(Builder const&) = delete;

    class Group {
    private:
        Builder& builder_;
        Json root_;
        std::size_t mark_;
        bool committed_ = false;
    public:
        explicit Group(Builder& builder);
        Group(Group const&) = delete;
        Group& operator=(Group const&) = delete;
        ~Group();
        void commit() {
            committed_ = true;
        }
    };

    [[nodiscard]] std::expected<void, StarException> apply(Json const& op);
    void merge_nulling(Json const& patch);
    void seal() {
        drafts_.clear();
    }
    [[nodiscard]] std::expected<Json, StarException> take() {
        // No published snapshot can still be reachable by an undo operation.
        if (depth_)
            return std::unexpected(JsonPatchException("Cannot publish an open patch group"));
        seal();
        return std::exchange(root_, Json());
    }
    void reset(Json base) {
        seal();
        root_ = std::move(base);
    }
private:
    friend std::expected<Json, StarException> apply_merge(Json const& base, Json const& op);

    template <json_container Container>
    std::pair<std::shared_ptr<Container>, bool> write_(Json& parent);
    Json object_(Json parent, String const& key, std::optional<Json> value);
    Json array_(Json parent, std::size_t index, Change change, Json value);
    Json merge_(Json target, Json const& overrides, bool nulling);
    void share_(Json const& subtree);
    std::expected<void, StarException> edit_(String const& path, Change change,
                                             Json const& argument, Json const* search = nullptr);
    std::expected<void, StarException> change_(Json const& op, Change change);
    std::expected<void, StarException> transfer_(Json const& op, bool move);
};
}  // namespace json_patching
}  // namespace Star

namespace Star {
namespace {
StarException patch_failure(StarException error, std::string_view context) {
    if (error.is<JsonException>())
        return JsonPatchException(Star::format("{} {}", context, error.what()), false);
    return error;
}
}  // namespace

std::expected<Json, StarException> json_patch(Json const& base, JsonArray const& patch) {
    json_patching::Builder builder(base);
    for (auto const& operation : patch) {
        auto applied = builder.apply(operation);
        if (!applied)
            return std::unexpected(
                patch_failure(std::move(applied.error()), "Could not apply patch to base."));
    }
    return builder.take();
}

namespace json_patching {
namespace {
using json_detail::require_field;
using json_detail::string_field;

std::expected<std::optional<std::size_t>, StarException>
find_match(Json const& searchable, Json const& value, String const& path) {
    if (!searchable.is_type(Json::Type::Array))
        return std::unexpected(JsonPatchException(Star::format("Search operation failure, value at "
                                                               "'{}' is not an array.",
                                                               path),
                                                  false));
    auto array = searchable.array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    auto const& entries = array->get();
    for (std::size_t index = 0; index < entries.size(); ++index)
        if (json_partial_match(entries[index], value))
            return index;
    return std::nullopt;
}

std::expected<void, StarException> apply_test(Json const& base, Json const& op) {
    auto path = string_field(op, "path");
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto inverse = op.get<bool>("inverse", false);
    if (!inverse)
        return std::unexpected(std::move(inverse.error()));
    auto tested = [&]() -> std::expected<void, StarException> {
        auto search = op.find("search");
        if (!search)
            return std::unexpected(std::move(search.error()));
        if (*search) {
            auto searchable = json_path::path_get_ref(base, json_path::parse_pointer, path->get());
            if (!searchable)
                return std::unexpected(std::move(searchable.error()));
            auto const& value = (**search).get();
            auto found = find_match(searchable->get(), value, path->get());
            if (!found)
                return std::unexpected(std::move(found.error()));
            if (found->has_value() == *inverse) {
                auto text = value.repr();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                if (*inverse)
                    return std::unexpected(
                        JsonPatchTestFail(Star::format("Test operation failure, expected {} to be "
                                                       "missing.",
                                                       *text),
                                          false));
                return std::unexpected(
                    JsonPatchTestFail(Star::format("Test operation failure, could not find {}.",
                                                   *text),
                                      false));
            }
            return {};
        }
        auto value = op.find("value");
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto actual = json_path::path_get_ref(base, json_path::parse_pointer, path->get());
        if (!actual)
            return std::unexpected(std::move(actual.error()));
        if (!*value || (**value).get().is_null()) {
            if (*inverse)
                return std::unexpected(JsonPatchTestFail(Star::format("Test operation failure, "
                                                                      "expected {} to be missing.",
                                                                      path->get()),
                                                         false));
            return {};
        }
        if (((**value).get() == actual->get()) != *inverse)
            return {};
        auto expectedText = (**value).get().repr();
        if (!expectedText)
            return std::unexpected(std::move(expectedText.error()));
        auto actualText = actual->get().repr();
        if (!actualText)
            return std::unexpected(std::move(actualText.error()));
        return std::unexpected(
            JsonPatchTestFail(Star::format("Test operation failure, expected Just ({}) found {}.",
                                           *expectedText, *actualText),
                              false));
    }();
    if (!tested && tested.error().is<json_path::TraversalException>()) {
        if (*inverse)
            return {};
        return std::unexpected(
            JsonPatchTestFail(Star::format("Test operation failure: {}", tested.error().what()),
                              false));
    }
    return tested;
}

bool same_container(Json const& a, Json const& b) {
    auto storage = JsonPatchStorage::identity(a);
    return storage && storage == JsonPatchStorage::identity(b);
}
}  // namespace

Builder::Group::Group(Builder& builder)
    : builder_(builder),
      root_(builder.root_),
      mark_(builder.undo_.size()) {
    ++builder_.depth_;
    ++builder_.groupId_;
}

Builder::Group::~Group() {
    auto& log = builder_.undo_;
    if (!committed_) {
        while (log.size() > mark_) {
            std::visit([this](auto& edit) { edit.undo(builder_); }, log.back());
            log.pop_back();
        }
        builder_.root_ = std::move(root_);
    }
    // Successful inner groups are still reversible by their enclosing group.
    if (--builder_.depth_ == 0)
        log.clear();
}

void Builder::ArrayEdit::undo(Builder& builder) {
    // A copy may have sealed the parent while this child was detached.
    // Restoring it must not hide a writable descendant below a shared node.
    if (!builder.drafts_.contains(array.get()))
        builder.share_(previous);
    if (change == Change::Add)
        array->erase(array->begin() + index);
    else if (change == Change::Remove)
        array->insert(array->begin() + index, std::move(previous));
    else
        (*array)[index] = std::move(previous);
}

void Builder::ObjectEdit::undo(Builder& builder) {
    if (previous) {
        if (!builder.drafts_.contains(object.get()))
            builder.share_(*previous);
        (*object)[std::move(key)] = std::move(*previous);
    } else {
        object->erase(key);
    }
}

template <json_container Container>
std::pair<std::shared_ptr<Container>, bool> Builder::write_(Json& parent) {
    auto found = drafts_.find(&JsonPatchStorage::read<Container>(parent));
    if (found != drafts_.end()) {
        auto const& entry = found->second;
        if (auto draft = entry.owner.lock())
            return {std::static_pointer_cast<Container>(std::move(draft)),
                    depth_ && entry.opened < groupId_};
    }
    // A new draft is already undone by dropping its first link. Record only
    // in-place edits to storage that might predate the current group.
    auto draft = JsonPatchStorage::detach<Container>(parent);
    drafts_[draft.get()] = Draft{draft, groupId_};
    return {std::move(draft), false};
}

Json Builder::object_(Json parent, String const& key, std::optional<Json> value) {
    auto const& before = JsonPatchStorage::read<JsonObject>(parent);
    auto old = before.find(key);
    if (old != before.end() && value && same_container(old->second, *value))
        return parent;
    if (old == before.end() && !value)
        return parent;

    auto [object, record] = write_<JsonObject>(parent);
    if (record) {
        std::optional<Json> previous;
        if (old != before.end())
            previous = old->second;
        undo_.emplace_back(ObjectEdit{object, key, std::move(previous)});
    }
    if (value)
        (*object)[key] = std::move(*value);
    else
        object->erase(key);
    return parent;
}

Json Builder::array_(Json parent, std::size_t index, Change change, Json value) {
    auto const& before = JsonPatchStorage::read<JsonArray>(parent);
    if (change == Change::Replace && same_container(before[index], value))
        return parent;
    auto [array, record] = write_<JsonArray>(parent);
    if (record)
        undo_.emplace_back(ArrayEdit{array, index, change,
                                     change == Change::Add ? Json() : std::move((*array)[index])});
    if (change == Change::Add)
        array->insert(array->begin() + index, std::move(value));
    else if (change == Change::Remove)
        array->erase(array->begin() + index);
    else
        (*array)[index] = std::move(value);
    return parent;
}

Json Builder::merge_(Json target, Json const& overrides, bool nulling) {
    if (!nulling && overrides.is_null())
        return target;
    if (target.type() != Json::Type::Object || overrides.type() != Json::Type::Object)
        return overrides;
    for (auto const& [key, value] : JsonPatchStorage::read<JsonObject>(overrides)) {
        if (nulling && value.is_null()) {
            target = object_(std::move(target), key, std::nullopt);
            continue;
        }
        auto const& members = JsonPatchStorage::read<JsonObject>(target);
        auto old = members.find(key);
        auto merged = old == members.end() ? value : merge_(old->second, value, nulling);
        target = object_(std::move(target), key, std::move(merged));
    }
    return target;
}

void Builder::merge_nulling(Json const& patch) {
    root_ = merge_(std::move(root_), patch, true);
}

std::expected<void, StarException> Builder::edit_(String const& path, Change change,
                                                  Json const& argument, Json const* search) {
    using json_path::TraversalException;
    // Only merge defers reading its value until after locating the target.
    auto replacement = [&](Json const& target) -> std::expected<Json, StarException> {
        if (change != Change::Merge)
            return argument;
        auto value = require_field(argument, "value");
        if (!value)
            return std::unexpected(std::move(value.error()));
        return merge_(target, value->get(), false);
    };
    auto array = [&](Json const& parent,
                     std::optional<std::size_t> index) -> std::expected<Json, StarException> {
        if (change == Change::Add)
            return array_(parent, index.value_or(JsonPatchStorage::read<JsonArray>(parent).size()),
                          change, argument);
        if (!index) {
            if (change == Change::Merge)
                return std::unexpected(TraversalException("Index out of range in merge"));
            return std::unexpected(
                TraversalException("Could not remove element after end of array"));
        }
        if (change == Change::Remove)
            return array_(parent, *index, change, {});
        auto value = replacement(JsonPatchStorage::read<JsonArray>(parent)[*index]);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return array_(parent, *index, Change::Replace, std::move(*value));
    };

    if (search) {
        auto target = json_path::path_get_ref(root_, json_path::parse_pointer, path);
        if (!target)
            return std::unexpected(std::move(target.error()));
        auto index = find_match(target->get(), *search, path);
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (!*index)
            return {};
        auto edited = array(target->get(), *index);
        if (!edited)
            return std::unexpected(std::move(edited.error()));
        if (same_container(target->get(), *edited))
            return {};
        return edit_(path, Change::Replace, *edited);
    }

    auto root = [&](Json const& document) -> std::expected<Json, StarException> {
        if (change == Change::Add && !document.is_null())
            return std::unexpected(
                JsonException("Cannot add a value to the entire document, it is not empty."));
        if (change == Change::Remove)
            return Json();
        return replacement(document);
    };
    auto object = [&](Json const& parent, String const& key) -> std::expected<Json, StarException> {
        if (change == Change::Add)
            return object_(parent, key, argument);
        auto const& members = JsonPatchStorage::read<JsonObject>(parent);
        auto old = members.find(key);
        if (old == members.end()) {
            if (change == Change::Merge)
                return std::unexpected(
                    TraversalException::format("No such key '{}' in merge", key));
            return std::unexpected(
                TraversalException::format("Could not find \"{}\" to remove", key));
        }
        if (change == Change::Remove)
            return object_(parent, key, std::nullopt);
        auto value = replacement(old->second);
        if (!value)
            return std::unexpected(std::move(value.error()));
        return object_(parent, key, std::move(*value));
    };
    auto rebuild = [&](Json const& parent, auto const& key, Json child) {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(key)>, String>)
            return object_(parent, key, std::move(child));
        else
            return array_(parent, key, Change::Replace, std::move(child));
    };
    auto result = json_path::path_apply(root_, path, root, object, array, rebuild);
    if (!result)
        return std::unexpected(std::move(result.error()));
    root_ = std::move(*result);
    return {};
}

std::expected<void, StarException> Builder::change_(Json const& op, Change change) {
    auto path = string_field(op, "path");
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto argument = std::cref(op);
    if (change == Change::Add || change == Change::Replace) {
        auto value = require_field(op, "value");
        if (!value)
            return std::unexpected(std::move(value.error()));
        argument = *value;
    }
    auto search = op.find("search");
    if (!search)
        return std::unexpected(std::move(search.error()));
    return edit_(path->get(), change, argument.get(), *search ? &(**search).get() : nullptr);
}

// Every draft has a draft path to the root. Stop at immutable branches and
// keep unrelated working containers writable when sharing a subtree.
void Builder::share_(Json const& subtree) {
    auto storage = JsonPatchStorage::identity(subtree);
    if (!storage || !drafts_.erase(storage) || drafts_.empty())
        return;
    if (subtree.type() == Json::Type::Array) {
        for (auto const& child : JsonPatchStorage::read<JsonArray>(subtree))
            share_(child);
    } else {
        for (auto const& [key, child] : JsonPatchStorage::read<JsonObject>(subtree))
            share_(child);
    }
}

std::expected<void, StarException> Builder::transfer_(Json const& op, bool move) {
    auto path = string_field(op, "path");
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto from = string_field(op, "from");
    if (!from)
        return std::unexpected(std::move(from.error()));
    auto search = op.find("search");
    if (!search)
        return std::unexpected(std::move(search.error()));
    auto source = json_path::path_get_ref(root_, json_path::parse_pointer, from->get());
    if (!source)
        return std::unexpected(std::move(source.error()));

    Json value = source->get();
    if (*search) {
        auto index = find_match(value, (**search).get(), from->get());
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (!*index)
            return {};
        Json item = JsonPatchStorage::read<JsonArray>(value)[**index];
        if (move) {
            // Search moves add first, then reinsert the rewritten ORIGINAL
            // array. The destination can overlap either it or one of its parents.
            share_(value);
            auto added = edit_(path->get(), Change::Add, item);
            if (!added)
                return added;
            auto changed = value.erase(**index);
            if (!changed)
                return std::unexpected(std::move(changed.error()));
            return edit_(from->get(), Change::Add, *changed);
        }
        value = std::move(item);
    } else if (move) {
        auto removed = edit_(from->get(), Change::Remove, {});
        if (!removed)
            return removed;
    }

    // Copying a draft makes two paths share a snapshot. Future writes must
    // detach, including when copying a parent into its own descendant.
    if (!move)
        share_(value);
    return edit_(path->get(), Change::Add, value);
}

std::expected<void, StarException> Builder::apply(Json const& op) {
    auto operation = string_field(op, "op");
    if (!operation)
        return std::unexpected(
            patch_failure(std::move(operation.error()), "Could not apply operation to base."));
    auto const& name = operation->get();
    std::expected<void, StarException> result;
    if (name == "test")
        result = apply_test(root_, op);
    else if (name == "add")
        result = change_(op, Change::Add);
    else if (name == "remove")
        result = change_(op, Change::Remove);
    else if (name == "replace")
        result = change_(op, Change::Replace);
    else if (name == "merge")
        result = change_(op, Change::Merge);
    else if (name == "move" || name == "copy")
        result = transfer_(op, name == "move");
    else
        return std::unexpected(
            JsonPatchException(Star::format("Invalid operation: {}", name), false));
    if (!result)
        return std::unexpected(
            patch_failure(std::move(result.error()), "Could not apply operation to base."));
    return {};
}

std::expected<Json, StarException> apply_operation(Json const& base, Json const& op) {
    Builder builder(base);
    auto result = builder.apply(op);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return builder.take();
}

std::expected<Json, StarException> apply_merge(Json const& base, Json const& op) {
    Builder builder(base);
    auto result = builder.change_(op, Builder::Change::Merge);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return builder.take();
}
}  // namespace json_patching
}  // namespace Star
