import std;
import star.format;
import star.formatted_json;
import star.json;
import star.json_path;
import star.json_patch;
import star.string;
import star.unicode;

#include "gtest/gtest.h"

using namespace Star;

namespace {
template <typename T>
concept can_borrow_json_path = requires(T&& value) {
    json_path::path_get_ref(std::forward<T>(value), json_path::parse_pointer, String("/v"));
};
static_assert(can_borrow_json_path<Json&>);
static_assert(can_borrow_json_path<Json const&>);
static_assert(!can_borrow_json_path<Json>);
static_assert(!can_borrow_json_path<Json const>);

template <typename T>
concept can_find_formatted_child = requires(T&& value) {
    std::forward<T>(value).find(String("v"));
    std::forward<T>(value).find(std::size_t{0});
};
static_assert(can_find_formatted_child<FormattedJson&>);
static_assert(can_find_formatted_child<FormattedJson const&>);
static_assert(!can_find_formatted_child<FormattedJson>);
static_assert(!can_find_formatted_child<FormattedJson const>);

struct ReadOnlyPathValue {
    Json value;
    std::reference_wrapper<std::vector<std::string_view>> calls;

    Json::Type type() const {
        return value.type();
    }
    std::expected<std::size_t, StarException> size() const {
        calls.get().push_back("size");
        return value.size();
    }
    std::expected<bool, StarException> contains(String const& key) const {
        calls.get().push_back("contains");
        if (key == "error")
            return std::unexpected(JsonException("adapter contains error"));
        return value.contains(key);
    }
    std::expected<ReadOnlyPathValue, StarException> get(String const& key) const {
        calls.get().push_back("get key");
        return value.get(key).transform(
            [&](Json child) { return ReadOnlyPathValue{std::move(child), calls}; });
    }
    std::expected<ReadOnlyPathValue, StarException> get(std::size_t index) const {
        calls.get().push_back("get index");
        return value.get(index).transform(
            [&](Json child) { return ReadOnlyPathValue{std::move(child), calls}; });
    }
};
}  // namespace

TEST(JsonPathPatchTest, SearchMutationsKeepFirstMatchAndSnapshots) {
    Json first = JsonObject{{"id", "a"}, {"count", 1}};
    Json second = JsonObject{{"id", "b"}, {"count", 2}};
    Json third = JsonObject{{"id", "a"}, {"count", 3}};
    Json original =
        JsonObject{{"root", JsonObject{{"items", JsonArray{first, second, third}}, {"other", 17}}}};
    Json snapshot = original;
    Json search = JsonObject{{"id", "a"}};
    Json replacement = JsonObject{{"id", "new"}};
    auto apply = [&](String const& operation, Json value) {
        return json_patch(original, JsonArray{JsonObject{{"op", operation},
                                                         {"path", "/root/items"},
                                                         {"search", search},
                                                         {"value", std::move(value)}}});
    };
    auto removed = apply("remove", Json());
    ASSERT_TRUE(removed);
    auto removedItems = removed->query("root.items");
    ASSERT_TRUE(removedItems);
    EXPECT_EQ(*removedItems, Json(JsonArray{second, third}));
    auto added = apply("add", replacement);
    ASSERT_TRUE(added);
    auto addedItems = added->query("root.items");
    ASSERT_TRUE(addedItems);
    EXPECT_EQ(*addedItems, Json(JsonArray{replacement, first, second, third}));
    auto replaced = apply("replace", replacement);
    ASSERT_TRUE(replaced);
    auto replacedItems = replaced->query("root.items");
    ASSERT_TRUE(replacedItems);
    EXPECT_EQ(*replacedItems, Json(JsonArray{replacement, second, third}));
    auto merged = apply("merge", JsonObject{{"extra", 9}});
    ASSERT_TRUE(merged);
    auto mergedItems = merged->query("root.items");
    ASSERT_TRUE(mergedItems);
    EXPECT_EQ(*mergedItems,
              Json(JsonArray{JsonObject{{"id", "a"}, {"count", 1}, {"extra", 9}}, second, third}));
    auto sibling = merged->query_int("root.other");
    ASSERT_TRUE(sibling);
    EXPECT_EQ(*sibling, 17);
    EXPECT_EQ(original, snapshot);
    auto originalItems = snapshot.query("root.items");
    ASSERT_TRUE(originalItems);
    EXPECT_EQ(*originalItems, Json(JsonArray{first, second, third}));
}

TEST(JsonPathPatchTest, SearchMergeOnlyValidatesValueAfterMatch) {
    Json base = JsonObject{{"items", JsonArray{JsonObject{{"id", "a"}}}}};
    Json operation =
        JsonObject{{"op", "merge"}, {"path", "/items"}, {"search", JsonObject{{"id", "missing"}}}};
    auto unmatched = json_patch(base, JsonArray{operation});
    ASSERT_TRUE(unmatched);
    EXPECT_EQ(*unmatched, base);
    auto matching = operation.set("search", JsonObject{{"id", "a"}});
    ASSERT_TRUE(matching);
    auto invalid = json_patch(base, JsonArray{*matching});
    ASSERT_FALSE(invalid);
    EXPECT_TRUE(invalid.error().is<JsonPatchException>());
    auto nonArray = json_patch(JsonObject{{"items", 3}}, JsonArray{operation});
    ASSERT_FALSE(nonArray);
    EXPECT_TRUE(nonArray.error().is<JsonPatchException>());
}

TEST(JsonPathPatchTest, ReplaceRequiresExistingLocationButAllowsNullAndRoot) {
    Json base = JsonObject{{"items", JsonArray{Json(), 2}}, {"null", Json()}};
    for (std::string_view path :
         std::array<std::string_view, 3>{"/missing", "/items/2", "/items/-"}) {
        auto replaced = json_patch(base, JsonArray{JsonObject{{"op", "replace"},
                                                              {"path", Json(path)},
                                                              {"value", 7}}});
        ASSERT_FALSE(replaced);
        EXPECT_TRUE(replaced.error().is<JsonPatchException>());
    }
    auto replaced =
        json_patch(base,
                   JsonArray{JsonObject{{"op", "replace"}, {"path", "/items/0"}, {"value", 7}}});
    ASSERT_TRUE(replaced);
    auto items = replaced->get("items");
    ASSERT_TRUE(items);
    EXPECT_EQ(*items, Json(JsonArray{7, 2}));
    auto objectNull =
        json_patch(base, JsonArray{JsonObject{{"op", "replace"}, {"path", "/null"}, {"value", 8}}});
    ASSERT_TRUE(objectNull);
    auto value = objectNull->get_int("null");
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, 8);
    auto root =
        json_patch(base,
                   JsonArray{JsonObject{{"op", "replace"}, {"path", ""}, {"value", JsonArray{9}}}});
    ASSERT_TRUE(root);
    EXPECT_EQ(*root, Json(JsonArray{9}));
}

TEST(JsonPathPatchTest, MergePreservesRootAndStrictTargetRules) {
    Json base = JsonObject{{"nested", JsonObject{{"keep", 1}, {"change", 2}}}};
    auto merged = json_patch(base, JsonArray{JsonObject{{"op", "merge"},
                                                        {"path", "/nested"},
                                                        {"value", JsonObject{{"change", 3}}}}});
    ASSERT_TRUE(merged);
    EXPECT_EQ(*merged, Json(JsonObject{{"nested", JsonObject{{"keep", 1}, {"change", 3}}}}));
    auto missing = json_patch(base, JsonArray{JsonObject{{"op", "merge"},
                                                         {"path", "/missing"},
                                                         {"value", JsonObject{}}}});
    ASSERT_FALSE(missing);
    auto root = json_patch(Json(), JsonArray{JsonObject{{"op", "merge"},
                                                        {"path", ""},
                                                        {"value", JsonObject{{"v", 4}}}}});
    ASSERT_TRUE(root);
    EXPECT_EQ(*root, Json(JsonObject{{"v", 4}}));
}

TEST(JsonPathPatchTest, UpdateRebuildsOriginalTreeWhenCallbackReplacesRoot) {
    Json root = JsonObject{{"items", JsonArray{JsonObject{{"v", 7}, {"keep", 8}}}}, {"other", 9}};
    auto result =
        json_path::Pointer("/items/0/v")
            .update(root,
                    [&](Json const& leaf) -> std::expected<std::optional<Json>, StarException> {
                        root = Json("replacement");
                        EXPECT_EQ(leaf, Json(7));
                        return std::optional<Json>(Json(42));
                    });
    ASSERT_TRUE(result) << result.error().what();
    ASSERT_TRUE(*result);
    EXPECT_EQ(root, Json("replacement"));
    EXPECT_EQ(**result, (Json(JsonObject{{"items", JsonArray{JsonObject{{"v", 42}, {"keep", 8}}}},
                                         {"other", 9}})));
}

TEST(JsonPathPatchTest, UpdateParserCanReplaceRootBeforeFirstLookup) {
    Json root = JsonArray{3};
    auto parser = [&](String& key, String const& path, Utf8Cursor& cursor) {
        root = JsonArray{99};
        return json_path::parse_pointer(key, path, cursor);
    };
    auto result = json_path::path_update(root, parser, "/0",
                                         [](Json const& leaf)
                                             -> std::expected<std::optional<Json>, StarException> {
                                             return std::optional<Json>(leaf);
                                         });
    ASSERT_TRUE(result) << result.error().what();
    ASSERT_TRUE(*result);
    EXPECT_EQ(**result, Json(JsonArray{3}));
    EXPECT_EQ(root, Json(JsonArray{99}));
}

TEST(JsonPathPatchTest, BorrowedLookupKeepsNullAndLazyErrorPrecedence) {
    Json base =
        JsonObject{{"value", Json()}, {"scalar", 1}, {"/", JsonObject{{"~", JsonObject{{"", 2}}}}}};
    auto nullValue = json_path::path_find_ref(base, json_path::parse_pointer, "/value");
    ASSERT_TRUE(nullValue);
    ASSERT_TRUE(*nullValue);
    EXPECT_TRUE((*nullValue)->get().is_null());
    auto missing = json_path::path_find_ref(base, json_path::parse_pointer, "/missing/~2");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(*missing);
    auto traversal = json_path::path_get_ref(base, json_path::parse_pointer, "/missing/~2");
    ASSERT_FALSE(traversal);
    EXPECT_TRUE(traversal.error().is<json_path::TraversalException>());
    auto malformed = json_path::path_find_ref(base, json_path::parse_pointer, "/~2/missing");
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    auto scalar = json_path::path_find_ref(base, json_path::parse_pointer, "/scalar/child/~2");
    ASSERT_TRUE(scalar);
    EXPECT_FALSE(*scalar);
    auto escaped = json_path::path_get_ref(base, json_path::parse_pointer, "/~1/~0/");
    ASSERT_TRUE(escaped);
    EXPECT_EQ(escaped->get(), Json(2));
    auto updated = json_path::Pointer("/~1/~0/").set(base, Json(3));
    ASSERT_TRUE(updated);
    auto changed = json_path::path_get_ref(*updated, json_path::parse_pointer, "/~1/~0/");
    ASSERT_TRUE(changed);
    EXPECT_EQ(changed->get(), Json(3));
    EXPECT_EQ(escaped->get(), Json(2));
}

TEST(JsonPathPatchTest, FormattedBuiltinPathsPreserveTokensAndOwnTheResult) {
    auto base =
        FormattedJson::parse(R"({"items":[{"v":[1],"v":[ 2.00 /* keep */, -0 ]}],"null":null})");
    ASSERT_TRUE(base);
    auto items = base->find("items");
    ASSERT_TRUE(items && *items);
    auto item = (*items)->get().find(std::size_t{0});
    ASSERT_TRUE(item && *item);
    auto borrowed = (*item)->get().find("v");
    ASSERT_TRUE(borrowed && *borrowed);
    auto null = base->find("null");
    ASSERT_TRUE(null && *null);
    EXPECT_TRUE((*null)->get().to_json().is_null());
    auto absent = base->find("missing");
    ASSERT_TRUE(absent);
    EXPECT_FALSE(*absent);

    auto direct = (*item)->get().get("v");
    auto pointer = json_path::Pointer("/items/0/v").get(*base);
    auto query = json_path::QueryPath("items[0].v").get(*base);
    auto optional = json_path::path_find(*base, json_path::parse_query_path, "items[0].v");
    ASSERT_TRUE(direct && pointer && query && optional && *optional);
    for (auto owned :
         {std::cref(*direct), std::cref(*pointer), std::cref(*query), std::cref(**optional)})
        EXPECT_NE(owned.get().elements().data(), (*borrowed)->get().elements().data());

    *base = FormattedJson{};
    for (auto owned :
         {std::cref(*direct), std::cref(*pointer), std::cref(*query), std::cref(**optional)}) {
        auto output = owned.get().repr();
        ASSERT_TRUE(output);
        EXPECT_EQ(*output, String("[ 2.00 /* keep */, -0 ]"));
    }
}

TEST(JsonPathPatchTest, FormattedBuiltinPathsKeepDiagnosticsAndLazyMisses) {
    auto base = FormattedJson::parse(R"({"items":[null],"scalar":1})");
    ASSERT_TRUE(base);
    auto null = json_path::path_find(*base, json_path::parse_pointer, "/items/0");
    ASSERT_TRUE(null && *null);
    EXPECT_TRUE((**null).to_json().is_null());

    constexpr std::pair<std::string_view, std::string_view> MISSES[] = {
        {"/missing/~2", "No such key 'missing' in pathGet(\"/missing/~2\")"},
        {"/items/1/~2", "Index 1 out of range in pathGet(\"/items/1/~2\")"},
        {"/items/name/~2", "Cannot parse 'name' as index in pathGet(\"/items/name/~2\")"},
        {"/items/-/~2", "Tried to get key '-' in non-object type in pathGet(\"/items/-/~2\")"},
        {"/scalar/child/~2",
         "Tried to get key 'child' in non-object type in pathGet(\"/scalar/child/~2\")"},
    };
    for (auto const& [path, message] : MISSES) {
        auto strict = json_path::Pointer(String(path)).get(*base);
        ASSERT_FALSE(strict);
        EXPECT_TRUE(strict.error().is<json_path::TraversalException>());
        EXPECT_EQ(strict.error().what(),
                  json_path::TraversalException(std::string(message)).what());
        auto optional = json_path::path_find(*base, json_path::parse_pointer, String(path));
        ASSERT_TRUE(optional);
        EXPECT_FALSE(*optional);
    }
    auto malformed = json_path::Pointer("/~2/missing").get(*base);
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    auto queryMissing = json_path::QueryPath("items[1].[x]").get(*base);
    ASSERT_FALSE(queryMissing);
    EXPECT_TRUE(queryMissing.error().is<json_path::TraversalException>());
    auto queryMalformed = json_path::QueryPath("items[x]").get(*base);
    ASSERT_FALSE(queryMalformed);
    EXPECT_TRUE(queryMalformed.error().is<json_path::ParsingException>());
    auto emptyParser = json_path::Path(json_path::PathParser{}, "").get(*base);
    ASSERT_FALSE(emptyParser);
    EXPECT_EQ(emptyParser.error().what(),
              json_path::ParsingException("Cannot invoke an empty Json path parser").what());

    auto missing = base->get("missing");
    ASSERT_FALSE(missing);
    EXPECT_EQ(missing.error().what(),
              JsonException("No such key in FormattedJson::get(\"missing\")").what());
    auto items = base->get("items");
    ASSERT_TRUE(items);
    auto outOfRange = items->get(std::size_t{1});
    ASSERT_FALSE(outOfRange);
    EXPECT_EQ(outOfRange.error().what(),
              JsonException("FormattedJson::get(1) out of range").what());
}

TEST(JsonPathPatchTest, FormattedCustomParserRetainsSnapshotAcrossReentry) {
    auto base = FormattedJson::parse(R"({"outer":{"v":1.00}})");
    auto replacement = FormattedJson::parse(R"({"outer":{"v":2.00}})");
    ASSERT_TRUE(base && replacement);
    int segments = 0;
    json_path::Path path(
        [&](String& buffer, String const& path, Utf8Cursor& cursor) {
            if (++segments == 2) {
                // Replacing the root releases its former children while the outer lookup is active.
                *base = std::move(*replacement);
                auto nested = json_path::Pointer("/outer/v").get(*base);
                EXPECT_TRUE(nested);
                if (nested)
                    EXPECT_EQ(nested->to_json(), Json(2.0));
            }
            return json_path::parse_pointer(buffer, path, cursor);
        },
        "/outer/v");
    auto previous = path.get(*base);
    ASSERT_TRUE(previous);
    EXPECT_EQ(segments, 2);
    auto text = previous->repr();
    ASSERT_TRUE(text);
    EXPECT_EQ(*text, String("1.00"));
}

TEST(JsonPathPatchTest, ReadOnlyPathAdapterKeepsOwningAccessOrder) {
    std::vector<std::string_view> calls;
    ReadOnlyPathValue base{JsonObject{{"items", JsonArray{Json()}}}, std::ref(calls)};
    auto present = json_path::QueryPath("items[0]").get(base);
    ASSERT_TRUE(present);
    EXPECT_TRUE(present->value.is_null());
    EXPECT_EQ(calls, (std::vector<std::string_view>{"contains", "get key", "size", "get index"}));

    calls.clear();
    auto missing = json_path::path_find(base, json_path::parse_pointer, "/items/1/~2");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(*missing);
    EXPECT_EQ(calls, (std::vector<std::string_view>{"contains", "get key", "size"}));

    calls.clear();
    auto error = json_path::path_find(base, json_path::parse_pointer, "/error/~2");
    ASSERT_FALSE(error);
    EXPECT_TRUE(error.error().is<JsonException>());
    EXPECT_EQ(error.error().what(), JsonException("adapter contains error").what());
    EXPECT_EQ(calls, (std::vector<std::string_view>{"contains"}));
}

TEST(JsonPathPatchTest, ApplyKeepsLazyErrorsAndBorrowedSnapshots) {
    Json base = JsonObject{{"items", JsonArray{JsonObject{{"value", 1}}, Json()}}, {"scalar", 3}};
    auto snapshot = json_path::path_get_ref(base, json_path::parse_pointer, "/items/0");
    ASSERT_TRUE(snapshot);
    for (std::string_view path :
         std::array<std::string_view, 3>{"/missing/~2", "/items/2/~2", "/scalar/child/~2"}) {
        auto changed = json_path::Pointer(String(path)).set(base, Json(7));
        ASSERT_FALSE(changed);
        EXPECT_TRUE(changed.error().is<json_path::TraversalException>());
    }
    auto malformed = json_path::Pointer("/~2/missing").set(base, Json(7));
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    auto changed = json_path::QueryPath("items[0].value").set(base, Json(7));
    ASSERT_TRUE(changed);
    auto value = changed->query_int("items[0].value");
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, 7);
    EXPECT_EQ(snapshot->get(), Json(JsonObject{{"value", 1}}));
    auto originalValue = base.query_int("items[0].value");
    ASSERT_TRUE(originalValue);
    EXPECT_EQ(*originalValue, 1);
}

TEST(JsonPathPatchTest, MergeChecksTargetBeforeValueAndKeepsUnreachableSuffixLazy) {
    Json base = JsonObject{{"nested", JsonObject{{"value", 1}}}, {"items", JsonArray{Json()}}};
    for (std::string_view path : std::array<std::string_view, 5>{"/missing", "/items/1", "/items/-",
                                                                 "/missing/~2", "/items/1/~2"}) {
        auto merged = json_patching::apply_merge(base, JsonObject{{"path", Json(path)}});
        ASSERT_FALSE(merged);
        EXPECT_TRUE(merged.error().is<json_path::TraversalException>());
    }
    auto malformed = json_patching::apply_merge(base, JsonObject{{"path", "/~2/missing"}});
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    for (std::string_view path : std::array<std::string_view, 3>{"", "/nested", "/items/0"}) {
        auto missingValue = json_patching::apply_merge(base, JsonObject{{"path", Json(path)}});
        ASSERT_FALSE(missingValue);
        EXPECT_TRUE(missingValue.error().is<JsonException>());
        EXPECT_FALSE(missingValue.error().is<json_path::TraversalException>());
        EXPECT_FALSE(missingValue.error().is<json_path::ParsingException>());
    }
}

TEST(JsonPathPatchTest, RepeatedMergeKeepsEarlierResultAndChildSnapshots) {
    Json base = JsonObject{
        {"root", JsonObject{{"target", JsonObject{{"keep", 1}, {"value", 2}}}, {"sibling", 3}}}};
    auto child = json_path::path_get_ref(base, json_path::parse_pointer, "/root/target");
    ASSERT_TRUE(child);
    auto first = json_patch(base, JsonArray{JsonObject{{"op", "merge"},
                                                       {"path", "/root/target"},
                                                       {"value", JsonObject{{"value", 4}}}}});
    ASSERT_TRUE(first);
    auto second = json_patch(*first, JsonArray{JsonObject{{"op", "merge"},
                                                          {"path", "/root/target"},
                                                          {"value", JsonObject{{"added", 5}}}}});
    ASSERT_TRUE(second);
    EXPECT_EQ(child->get(), Json(JsonObject{{"keep", 1}, {"value", 2}}));
    auto firstTarget = first->query("root.target");
    ASSERT_TRUE(firstTarget);
    EXPECT_EQ(*firstTarget, Json(JsonObject{{"keep", 1}, {"value", 4}}));
    EXPECT_EQ(*second,
              Json(JsonObject{
                  {"root",
                   JsonObject{{"target", JsonObject{{"keep", 1}, {"value", 4}, {"added", 5}}},
                              {"sibling", 3}}}}));
}

TEST(JsonPathPatchTest, SearchMissRetainsOriginalOwnerWithoutValidatingDestination) {
    Json base = JsonObject{{"root", JsonObject{{"items", JsonArray{JsonObject{{"id", "a"}}}}}}};
    auto owner = base.object_ptr();
    ASSERT_TRUE(owner);
    for (std::string_view operation :
         std::array<std::string_view, 6>{"remove", "add", "replace", "merge", "copy", "move"}) {
        bool transfer = operation == "copy" || operation == "move";
        Json patch =
            JsonObject{{"op", Json(operation)},
                       {"path",
                        Json(std::string_view(transfer ? "/~2/unreachable" : "/root/items"))},
                       {"from", "/root/items"},
                       {"search", JsonObject{{"id", "missing"}}},
                       {"value", Json()}};
        auto unchanged = json_patch(base, JsonArray{patch});
        ASSERT_TRUE(unchanged);
        auto unchangedOwner = unchanged->object_ptr();
        ASSERT_TRUE(unchangedOwner);
        EXPECT_EQ(*unchangedOwner, *owner);
    }
}

TEST(JsonPathPatchTest, SearchMoveKeepsAddBeforeOverlappingSourceRewrite) {
    Json base = JsonObject{{"items", JsonArray{1, 2, 1}}};
    auto overlapping = json_patch(base, JsonArray{JsonObject{{"op", "move"},
                                                             {"from", "/items"},
                                                             {"path", "/items/-"},
                                                             {"search", 1}}});
    ASSERT_TRUE(overlapping);
    EXPECT_EQ(*overlapping, Json(JsonObject{{"items", JsonArray{2, 1}}}));
    EXPECT_EQ(base, Json(JsonObject{{"items", JsonArray{1, 2, 1}}}));

    Json arrays = JsonArray{JsonArray{1, 2}, JsonArray{3}};
    auto insertedSource = json_patch(arrays, JsonArray{JsonObject{{"op", "move"},
                                                                  {"from", "/0"},
                                                                  {"path", "/1/-"},
                                                                  {"search", 1}}});
    ASSERT_TRUE(insertedSource);
    EXPECT_EQ(*insertedSource, Json(JsonArray{JsonArray{2}, JsonArray{1, 2}, JsonArray{3, 1}}));
    EXPECT_EQ(arrays, Json(JsonArray{JsonArray{1, 2}, JsonArray{3}}));

    auto invalidDestination = json_patch(base, JsonArray{JsonObject{{"op", "move"},
                                                                    {"from", "/items"},
                                                                    {"path", "/items/9"},
                                                                    {"search", 1}}});
    ASSERT_FALSE(invalidDestination);
    EXPECT_TRUE(invalidDestination.error().is<JsonPatchException>());
    EXPECT_EQ(base, Json(JsonObject{{"items", JsonArray{1, 2, 1}}}));
}

TEST(JsonPathPatchTest, SearchValidationKeepsValueAndTraversalErrorPrecedence) {
    Json base = JsonObject{{"items", JsonArray{1}}, {"scalar", Json()}};
    for (std::string_view operation : std::array<std::string_view, 2>{"add", "replace"}) {
        auto missingValue = json_patching::apply_operation(base, JsonObject{{"op", Json(operation)},
                                                                            {"path", "/~2"},
                                                                            {"search", 1}});
        ASSERT_FALSE(missingValue);
        EXPECT_TRUE(missingValue.error().is<JsonPatchException>());
        EXPECT_NE(std::string(missingValue.error().what())
                      .find("No such key in Json::get(\"value\")"),
                  std::string::npos);
    }
    auto missingTarget =
        json_patching::apply_merge(base, JsonObject{{"path", "/missing/~2"}, {"search", 1}});
    ASSERT_FALSE(missingTarget);
    EXPECT_TRUE(missingTarget.error().is<json_path::TraversalException>());
    auto nonArray =
        json_patching::apply_merge(base, JsonObject{{"path", "/scalar"}, {"search", 1}});
    ASSERT_FALSE(nonArray);
    EXPECT_TRUE(nonArray.error().is<JsonPatchException>());
    EXPECT_NE(std::string(nonArray.error().what()).find("is not an array"), std::string::npos);
    auto malformed = json_patching::apply_merge(base, JsonObject{{"path", "/~2"}, {"search", 1}});
    ASSERT_FALSE(malformed);
    EXPECT_TRUE(malformed.error().is<json_path::ParsingException>());
    auto nullValue = json_patching::apply_merge(base, JsonObject{{"path", "/items"},
                                                                 {"search", 1},
                                                                 {"value", Json()}});
    ASSERT_TRUE(nullValue);
    EXPECT_EQ(*nullValue, base);
}

TEST(JsonPathPatchTest, TransferChecksPathThenFromBeforeTraversal) {
    Json const base = JsonArray{1};
    for (std::string_view operation : std::array<std::string_view, 2>{"move", "copy"}) {
        auto missingPath = json_patching::apply_operation(base, JsonObject{{"op", Json(operation)},
                                                                           {"from", Json()}});
        ASSERT_FALSE(missingPath);
        EXPECT_TRUE(missingPath.error().is<JsonPatchException>());
        EXPECT_NE(std::string_view(missingPath.error().what())
                      .find("No such key in Json::get(\"path\")"),
                  std::string_view::npos);
        auto invalidFrom = json_patching::apply_operation(base, JsonObject{{"op", Json(operation)},
                                                                           {"path", "/~2"},
                                                                           {"from", Json()},
                                                                           {"search", 2}});
        ASSERT_FALSE(invalidFrom);
        EXPECT_TRUE(invalidFrom.error().is<JsonPatchException>());
        EXPECT_NE(std::string_view(invalidFrom.error().what())
                      .find("Cannot convert from null to string"),
                  std::string_view::npos);
    }
}
