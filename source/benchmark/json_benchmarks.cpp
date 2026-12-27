#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.formatted_json;
import star.json;
import star.json_codec;
import star.json_schema;
import star.performance;
import star.vector;
import star.json_patch;
import star.json_path;
import star.list;
import star.map;
import star.benchmark_runner;
import star.string;
import star.text_formatter;

namespace {

using Star::FormattedJson;
using Star::Json;
using Star::JsonArray;
using Star::JsonObject;
using Star::String;

// The same source and deterministic fixtures are used against both production
// versions. Fixed complete batches bound the old flat FormattedJson builder's
// quadratic work: calibration must not repeatedly reconstruct 4096-entry trees.
// Setup and independent semantic checks precede State iteration. Each timed
// operation includes its output (where named) and destruction of all results.
template <typename T>
bool checked(benchmark::State& state, std::expected<T, Star::StarException> const& result) {
    if (result)
        return true;
    std::string message(result.error().what());
    state.SkipWithError(message.c_str());
    return false;
}

bool require(benchmark::State& state, bool condition, char const* message) {
    if (!condition)
        state.SkipWithError(message);
    return condition;
}

void label(benchmark::State& state, String const& input, std::size_t batch) {
    // Byte FNV-1a is intentionally unrelated to Json's numeric equality/hash fix.
    std::uint64_t fingerprint = 14695981039346656037ull;
    for (unsigned char byte : input.utf8()) {
        fingerprint ^= byte;
        fingerprint *= 1099511628211ull;
    }
    state.SetLabel(std::format("fixture-fnv1a={:016x}; bytes={}; batch={}; includes destruction",
                               fingerprint, input.utf8_size(), batch));
}

struct Fixture {
    String text;
    Json expected;
};

enum class ParseKind { Numbers, Unicode, Comments };

template <ParseKind kind>
Fixture parse_fixture(std::size_t count) {
    std::string text = "[";
    JsonArray expected;
    expected.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (i)
            text += ',';
        if constexpr (kind == ParseKind::Numbers) {
            constexpr std::array<std::string_view, 6> SPELLING{"0",    "-17",
                                                               "1.25", "6.25e2",
                                                               "-0.0", "9223372036854775807"};
            std::array<Json, 6> values{Json(0),
                                       Json(-17),
                                       Json(1.25),
                                       Json(625.0),
                                       Json(-0.0),
                                       Json(static_cast<std::int64_t>(9223372036854775807ll))};
            text += SPELLING[i % SPELLING.size()];
            expected.push_back(values[i % values.size()]);
        } else if constexpr (kind == ParseKind::Unicode) {
            constexpr std::array<std::string_view, 3> SPELLING{"\"日本語🌟\"",
                                                               "\"caf\\u00e9\\n\\t\\\"\\\\\"",
                                                               "\"\\ud83d\\ude80\""};
            std::array<Json, 3> values{Json(String("日本語🌟")), Json(String("café\n\t\"\\")),
                                       Json(String("🚀"))};
            text += SPELLING[i % SPELLING.size()];
            expected.push_back(values[i % values.size()]);
        } else {
            text += " /* config 注釈 */ " + std::to_string(i) + " // setting\n";
            expected.push_back(Json(i));
        }
    }
    text += ']';
    return {String(std::move(text)), Json(std::move(expected))};
}

template <ParseKind kind>
void bm_parse_destroy(benchmark::State& state) {
    auto fixture = parse_fixture<kind>(static_cast<std::size_t>(state.range(0)));
    auto validation = Json::parse(fixture.text);
    if (!checked(state, validation) ||
        !require(state, *validation == fixture.expected,
                 "parse semantic output differs from independent values"))
        return;
    // Numeric conversion equality alone would miss a lost floating-point tag.
    if constexpr (kind == ParseKind::Numbers) {
        auto values = validation->array_ptr();
        if (!checked(state, values))
            return;
        for (std::size_t i = 0; i < (*values)->size(); ++i) {
            auto expectedType = i % 6 >= 2 && i % 6 <= 4 ? Json::Type::Float : Json::Type::Int;
            if (!require(state, (**values)[i].type() == expectedType,
                         "parsed numeric type tag changed"))
                return;
        }
    }
    constexpr std::size_t BATCH = 64;
    label(state, fixture.text, BATCH);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i < BATCH; ++i) {
            auto result = Json::parse(fixture.text);
            if (!checked(state, result))
                return;
            benchmark::DoNotOptimize(*result);
        }
    }
    state.SetItemsProcessed(state.iterations() * BATCH);
    state.SetBytesProcessed(state.iterations() * BATCH * fixture.text.utf8_size());
}

// Padded keys make independently generated compact object text lexically sorted.
// Noncanonical spelling and comments are only used by the preservation fixture.
Fixture flat_fixture(bool object, std::size_t count, bool preserve) {
    std::string text = object ? "{" : "[";
    JsonArray array;
    JsonObject entries;
    array.reserve(count);
    entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (i)
            text += preserve ? ", /* retained */ " : ",";
        auto key = std::format("k{:06}", i);
        if (object)
            text += '"' + key + (preserve ? "\" : " : "\":");
        Json value;
        if (preserve) {
            constexpr std::array<std::string_view, 3> SPELLINGS{"-0", "1.00", "6.25e2"};
            text += SPELLINGS[i % 3];
            value = i % 3 == 0 ? Json(0) : i % 3 == 1 ? Json(1.0) : Json(625.0);
        } else {
            text += std::to_string(i);
            value = Json(i);
        }
        if (object)
            entries[String(key)] = std::move(value);
        else
            array.push_back(std::move(value));
    }
    text += object ? '}' : ']';
    return {String(std::move(text)), object ? Json(std::move(entries)) : Json(std::move(array))};
}

bool validate_formatted(benchmark::State& state, FormattedJson const& value, Fixture const& fixture,
                        bool preserved) {
    if (!require(state, value.to_json() == fixture.expected,
                 "formatted semantic output differs from independent values"))
        return false;
    auto output = value.repr();
    if (!checked(state, output))
        return false;
    if (preserved)
        return require(state, *output == fixture.text,
                       "formatted output lost comments, spacing, or numeric spelling");
    // create() is free to use the production object's iteration order. Compare a
    // sorted semantic rendering with independently generated lexically sorted text.
    auto reparsed = Json::parse(*output);
    if (!checked(state, reparsed))
        return false;
    auto canonical = reparsed->repr(0, true);
    return checked(state, canonical) &&
           require(state, *canonical == fixture.text,
                   "formatted create/serialize produced unexpected values");
}

template <bool object, bool create>
void bm_formatted_build_serialize_destroy(benchmark::State& state) {
    auto fixture = flat_fixture(object, static_cast<std::size_t>(state.range(0)), !create);
    auto snapshot = fixture.expected;
    auto validation =
        create ? FormattedJson::create(fixture.expected) : FormattedJson::parse(fixture.text);
    if (!checked(state, validation) || !validate_formatted(state, *validation, fixture, !create))
        return;
    label(state, fixture.text, 1);
    for (auto _ : state) {
        (void)_;
        auto result =
            create ? FormattedJson::create(fixture.expected) : FormattedJson::parse(fixture.text);
        if (!checked(state, result))
            return;
        auto output = result->repr();
        if (!checked(state, output))
            return;
        benchmark::DoNotOptimize(*output);
    }
    require(state, fixture.expected == snapshot,
            "formatted operation changed its old Json snapshot");
    state.SetItemsProcessed(state.iterations());
}

template <bool object>
void bm_formatted_serialize_destroy(benchmark::State& state) {
    auto fixture = flat_fixture(object, 1024, true);
    auto formatted = FormattedJson::parse(fixture.text);
    if (!checked(state, formatted) || !validate_formatted(state, *formatted, fixture, true))
        return;
    label(state, fixture.text, 16);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i < 16; ++i) {
            auto output = formatted->repr();
            if (!checked(state, output))
                return;
            benchmark::DoNotOptimize(*output);
        }
    }
    state.SetItemsProcessed(state.iterations() * 16);
}

Json path_document(std::size_t depth, std::size_t width, int value) {
    Json document = JsonObject{{"value", value}, {"keep", 11}};
    for (std::size_t level = 0; level < depth; ++level) {
        JsonObject object;
        object.reserve(width + 1);
        for (std::size_t i = 0; i < width; ++i)
            object[String(std::format("sibling{:06}", i))] = Json(i);
        object["next"] = std::move(document);
        document = Json(std::move(object));
    }
    return document;
}

void bm_path_set_serialize_destroy(benchmark::State& state) {
    auto depth = static_cast<std::size_t>(state.range(0));
    auto width = static_cast<std::size_t>(state.range(1));
    auto base = path_document(depth, width, 7);
    auto oldSnapshot = base;
    auto expected = path_document(depth, width, 99);
    std::string path;
    for (std::size_t i = 0; i < depth; ++i)
        path += "/next";
    path += "/value";
    Star::json_path::Pointer pointer{String(path)};
    Json replacement(99);
    auto oldOutput = base.repr(0, true);
    auto expectedOutput = expected.repr(0, true);
    auto validation = pointer.set(base, replacement);
    if (!checked(state, oldOutput) || !checked(state, expectedOutput) ||
        !checked(state, validation) ||
        !require(state, *validation == expected, "path set changed the wrong subtree"))
        return;
    auto validationOutput = validation->repr(0, true);
    auto snapshotOutput = oldSnapshot.repr(0, true);
    auto baseOutput = base.repr(0, true);
    if (!checked(state, validationOutput) || !checked(state, snapshotOutput) ||
        !checked(state, baseOutput) ||
        !require(state,
                 *validationOutput == *expectedOutput && *snapshotOutput == *oldOutput &&
                     *baseOutput == *oldOutput,
                 "path set output or immutable old snapshot differs"))
        return;
    label(state, *oldOutput, 16);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i < 16; ++i) {
            auto result = pointer.set(base, replacement);
            if (!checked(state, result))
                return;
            auto output = result->repr(0, true);
            if (!checked(state, output))
                return;
            benchmark::DoNotOptimize(*output);
        }
    }
    state.SetItemsProcessed(state.iterations() * 16);
}

Json search_document(std::size_t count, bool changed) {
    JsonArray rows;
    rows.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        bool target = changed && i + 1 == count;
        rows.push_back(
            JsonObject{{"id", Json(i)},
                       {"config",
                        JsonObject{{"enabled", target}, {"keep", 23}, {"level", target ? 9 : 1}}}});
    }
    return JsonObject{{"rows", std::move(rows)}, {"untouched", "snapshot"}};
}

template <bool hit>
void bm_patch_search_merge_serialize_destroy(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    auto base = search_document(count, false);
    auto oldSnapshot = base;
    auto expected = search_document(count, hit);
    JsonArray patch{
        JsonObject{{"op", "merge"},
                   {"path", "/rows"},
                   {"search", JsonObject{{"id", Json(hit ? count - 1 : count + 1)}}},
                   {"value", JsonObject{{"config", JsonObject{{"enabled", true}, {"level", 9}}}}}}};
    auto oldOutput = base.repr(0, true);
    auto expectedOutput = expected.repr(0, true);
    auto validation = Star::json_patch(base, patch);
    if (!checked(state, oldOutput) || !checked(state, expectedOutput) ||
        !checked(state, validation) ||
        !require(state, *validation == expected,
                 "patch search/merge differs from independent expected rows"))
        return;
    auto output = validation->repr(0, true);
    auto snapshotOutput = oldSnapshot.repr(0, true);
    auto baseOutput = base.repr(0, true);
    if (!checked(state, output) || !checked(state, snapshotOutput) || !checked(state, baseOutput) ||
        !require(state,
                 *output == *expectedOutput && *snapshotOutput == *oldOutput &&
                     *baseOutput == *oldOutput,
                 "patch search/merge output or old snapshot changed"))
        return;
    label(state, *oldOutput, 8);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i < 8; ++i) {
            auto result = Star::json_patch(base, patch);
            if (!checked(state, result))
                return;
            auto text = result->repr(0, true);
            if (!checked(state, text))
                return;
            benchmark::DoNotOptimize(*text);
        }
    }
    state.SetItemsProcessed(state.iterations() * 8);
}

void bm_patch_sequence_serialize_destroy(benchmark::State& state) {
    Json base = JsonObject{{"rows", JsonArray{10, 20, 30}}, {"meta", JsonObject{{"name", "old"}}}};
    auto oldSnapshot = base;
    Json expected =
        JsonObject{{"rows", JsonArray{10, 15, 30, 10}}, {"meta", JsonObject{{"name", "new"}}}};
    JsonArray patch{JsonObject{{"op", "test"}, {"path", "/rows/1"}, {"value", 20}},
                    JsonObject{{"op", "add"}, {"path", "/rows/1"}, {"value", 15}},
                    JsonObject{{"op", "remove"}, {"path", "/rows/2"}},
                    JsonObject{{"op", "copy"}, {"from", "/rows/0"}, {"path", "/rows/-"}},
                    JsonObject{{"op", "replace"}, {"path", "/meta/name"}, {"value", "new"}}};
    auto validation = Star::json_patch(base, patch);
    if (!checked(state, validation) ||
        !require(state, *validation == expected && base == oldSnapshot,
                 "patch sequence output or old snapshot differs"))
        return;
    auto output = validation->repr(0, true);
    auto oldOutput = oldSnapshot.repr(0, true);
    auto baseOutput = base.repr(0, true);
    if (!checked(state, output) || !checked(state, oldOutput) || !checked(state, baseOutput) ||
        !require(state,
                 *output == "{\"meta\":{\"name\":\"new\"},\"rows\":[10,15,30,10]}" &&
                     *oldOutput == "{\"meta\":{\"name\":\"old\"},\"rows\":[10,20,30]}" &&
                     *baseOutput == *oldOutput,
                 "patch sequence canonical bytes or immutable snapshot differ"))
        return;
    label(state, *oldOutput, 64);
    for (auto _ : state) {
        (void)_;
        for (std::size_t i = 0; i < 64; ++i) {
            auto result = Star::json_patch(base, patch);
            if (!checked(state, result))
                return;
            auto text = result->repr(0, true);
            if (!checked(state, text))
                return;
            benchmark::DoNotOptimize(*text);
        }
    }
    state.SetItemsProcessed(state.iterations() * 64);
}

// Additional bounded batches isolate the production entry points being changed.
// Expected bytes below are assembled from fixture rules, never from edit output.
std::uint64_t byte_fingerprint(std::string_view text) {
    std::uint64_t fingerprint = 14695981039346656037ull;
    for (unsigned char byte : text) {
        fingerprint ^= byte;
        fingerprint *= 1099511628211ull;
    }
    return fingerprint;
}

void label_result(benchmark::State& state, String const& input, String const& expected,
                  std::size_t batch) {
    state.SetLabel(std::format("fixture-fnv1a={:016x}; result-fnv1a={:016x}; bytes={}; batch={}; "
                               "includes destruction",
                               byte_fingerprint(input.utf8()), byte_fingerprint(expected.utf8()),
                               input.utf8_size(), batch));
}

void bm_object_write_text_destroy(benchmark::State& state) {
    auto fixture = flat_fixture(true, static_cast<std::size_t>(state.range(0)), false);
    auto object = fixture.expected.as<JsonObject>();
    if (!checked(state, object))
        return;
    auto snapshot = *object;
    Star::TextBuffer validation;
    auto written = Star::write_text(validation, *object);
    if (!checked(state, written))
        return;
    auto parsed = Json::parse(String(validation.view()));
    if (!checked(state, parsed) ||
        !require(state, *parsed == fixture.expected,
                 "direct object writer changed complete semantic output"))
        return;
    // Unsorted output follows this map's real iteration order. These fixtures have
    // safe ASCII keys and integer values, so independent byte assembly is exact.
    std::string expected = "{";
    for (auto const& [key, value] : *object) {
        if (expected.size() != 1)
            expected += ',';
        auto integer = value.as<std::int64_t>();
        if (!checked(state, integer))
            return;
        expected += '"' + key.utf8() + "\":" + std::to_string(*integer);
    }
    expected += '}';
    if (!require(state, validation.view() == expected,
                 "direct object writer bytes differ from map traversal"))
        return;
    constexpr std::size_t BATCH = 64;
    label_result(state, fixture.text, String(expected), BATCH);
    for (auto _ : state) {
        (void)_;
        for (std::size_t index = 0; index < BATCH; ++index) {
            Star::TextBuffer output;
            auto result = Star::write_text(output, *object);
            if (!checked(state, result))
                return;
            benchmark::DoNotOptimize(output.view());
        }
    }
    require(state, *object == snapshot, "direct object writer changed its input map");
    state.SetItemsProcessed(state.iterations() * BATCH);
}

enum class ArrayEdit { Append, Insert, Erase };

template <ArrayEdit edit>
std::expected<Json, Star::StarException> edit_array(Json const& base, Json const& replacement,
                                                    std::size_t index) {
    if constexpr (edit == ArrayEdit::Append)
        return base.append(replacement);
    else if constexpr (edit == ArrayEdit::Insert)
        return base.insert(index, replacement);
    else
        return base.erase(index);
}

template <ArrayEdit edit>
void bm_array_edit_destroy(benchmark::State& state) {
    auto count = static_cast<std::size_t>(state.range(0));
    auto fixture = flat_fixture(false, count, false);
    auto snapshot = fixture.expected;
    auto editIndex = count / 2;
    Json replacement = JsonObject{{"inserted", JsonArray{Json(), "日本語", 91}}};
    JsonArray expectedValues;
    for (std::size_t index = 0; index < count; ++index) {
        if constexpr (edit == ArrayEdit::Insert) {
            if (index == editIndex)
                expectedValues.push_back(replacement);
        }
        if (edit != ArrayEdit::Erase || index != editIndex)
            expectedValues.push_back(Json(index));
    }
    if constexpr (edit == ArrayEdit::Append)
        expectedValues.push_back(replacement);
    Json expected(std::move(expectedValues));
    // Text oracle is independent of both the edit and the expected DOM renderer.
    std::string expectedText = "[";
    auto appendExpected = [&](std::string_view value) {
        if (expectedText.size() != 1)
            expectedText += ',';
        expectedText += value;
    };
    constexpr std::string_view REPLACEMENT_TEXT = "{\"inserted\":[null,\"日本語\",91]}";
    for (std::size_t index = 0; index < count; ++index) {
        if (edit == ArrayEdit::Insert && index == editIndex)
            appendExpected(REPLACEMENT_TEXT);
        if (edit != ArrayEdit::Erase || index != editIndex)
            appendExpected(std::to_string(index));
    }
    if constexpr (edit == ArrayEdit::Append)
        appendExpected(REPLACEMENT_TEXT);
    expectedText += ']';
    auto validation = edit_array<edit>(fixture.expected, replacement, editIndex);
    if (!checked(state, validation) ||
        !require(state, *validation == expected,
                 "array edit differs from independent complete values"))
        return;
    auto output = validation->repr(0, true);
    auto oldOutput = snapshot.repr(0, true);
    if (!checked(state, output) || !checked(state, oldOutput) ||
        !require(state, *output == String(expectedText) && *oldOutput == fixture.text,
                 "array edit bytes or old snapshot differ"))
        return;
    constexpr std::size_t BATCH = 64;
    label_result(state, fixture.text, String(expectedText), BATCH);
    for (auto _ : state) {
        (void)_;
        for (std::size_t index = 0; index < BATCH; ++index) {
            auto result = edit_array<edit>(fixture.expected, replacement, editIndex);
            if (!checked(state, result))
                return;
            benchmark::DoNotOptimize(*result);
        }
    }
    auto baseOutput = fixture.expected.repr(0, true);
    auto snapshotOutput = snapshot.repr(0, true);
    if (!checked(state, baseOutput) || !checked(state, snapshotOutput))
        return;
    require(state, *baseOutput == fixture.text && *snapshotOutput == fixture.text,
            "array edit mutated its immutable source or retained snapshot");
    state.SetItemsProcessed(state.iterations() * BATCH);
}

enum class FormattedEdit { ArrayInsert, ArrayErase, ObjectInsert, ObjectEraseDuplicate };

constexpr std::size_t FORMATTED_COUNT = 128;
constexpr std::size_t FORMATTED_TAIL = 32;
constexpr std::string_view EDIT_WHITESPACE = " \t/* adjacent 注釈 */\n ";

// Parsing coalesces a whitespace run into one token. Erasing final entries
// retains each preceding pre-comma token, producing 33 genuinely adjacent
// comment/whitespace tokens through public immutable production operations.
template <bool useObject>
Fixture formatted_edit_fixture(std::size_t count, std::size_t tail, bool insert, bool erase) {
    std::string text = useObject ? "{" : "[";
    JsonArray array;
    JsonObject object;
    auto appendEntry = [&](std::string const& key, std::string_view spelling, Json value) {
        if (text.size() != 1) {
            text += EDIT_WHITESPACE;
            text += ',';
        }
        text += EDIT_WHITESPACE;
        if constexpr (useObject) {
            text += '"' + key + '"';
            text += EDIT_WHITESPACE;
            text += ':';
            text += EDIT_WHITESPACE;
            object[String(key)] = value;
        } else {
            array.push_back(value);
        }
        text += spelling;
    };
    if (insert)
        appendEntry("new", "-0.0", Json(-0.0));
    for (std::size_t index = 0; index < count; ++index) {
        bool duplicate = useObject && (index == 0 || index == FORMATTED_COUNT / 2);
        if (erase && index == (useObject ? FORMATTED_COUNT / 2 : 0))
            continue;
        auto key = duplicate ? std::string("duplicate") : std::format("k{:06}", index);
        appendEntry(key, std::to_string(index), Json(index));
    }
    for (std::size_t index = 0; index <= tail; ++index)
        text += EDIT_WHITESPACE;
    text += useObject ? '}' : ']';
    return {String(std::move(text)), useObject ? Json(std::move(object)) : Json(std::move(array))};
}

template <FormattedEdit edit>
std::expected<FormattedJson, Star::StarException> edit_formatted(FormattedJson const& base,
                                                                 FormattedJson const& replacement) {
    if constexpr (edit == FormattedEdit::ArrayInsert)
        return base.insert(0, replacement);
    else if constexpr (edit == FormattedEdit::ArrayErase)
        return base.erase(0);
    else if constexpr (edit == FormattedEdit::ObjectInsert)
        return base.prepend("new", replacement);
    else
        return base.erase("duplicate");
}

template <FormattedEdit edit, bool serialize>
void bm_formatted_edit_destroy(benchmark::State& state) {
    constexpr bool OBJECT =
        edit == FormattedEdit::ObjectInsert || edit == FormattedEdit::ObjectEraseDuplicate;
    constexpr bool INSERT =
        edit == FormattedEdit::ArrayInsert || edit == FormattedEdit::ObjectInsert;
    auto seedFixture =
        formatted_edit_fixture<OBJECT>(FORMATTED_COUNT + FORMATTED_TAIL, 0, false, false);
    auto fixture = formatted_edit_fixture<OBJECT>(FORMATTED_COUNT, FORMATTED_TAIL, false, false);
    auto expected =
        formatted_edit_fixture<OBJECT>(FORMATTED_COUNT, FORMATTED_TAIL, INSERT, !INSERT);
    auto base = FormattedJson::parse(seedFixture.text);
    auto replacement = FormattedJson::parse("-0.0");
    if (!checked(state, base) || !checked(state, replacement))
        return;
    for (std::size_t index = FORMATTED_COUNT + FORMATTED_TAIL; index > FORMATTED_COUNT; --index) {
        auto trimmed = [&]() {
            if constexpr (OBJECT)
                return base->erase(String(std::format("k{:06}", index - 1)));
            else
                return base->erase(index - 1);
        }();
        if (!checked(state, trimmed))
            return;
        base = std::move(trimmed);
    }
    std::size_t adjacent = 0;
    std::size_t longest = 0;
    for (auto const& token : base->elements()) {
        adjacent = std::holds_alternative<Star::WhitespaceElement>(token) ? adjacent + 1 : 0;
        longest = std::max(longest, adjacent);
    }
    if (!require(state, longest >= FORMATTED_TAIL + 1,
                 "formatted fixture lacks adjacent whitespace tokens") ||
        !validate_formatted(state, *base, fixture, true))
        return;
    auto snapshot = *base;
    auto validation = edit_formatted<edit>(*base, *replacement);
    if (!checked(state, validation) || !validate_formatted(state, *validation, expected, true) ||
        !validate_formatted(state, snapshot, fixture, true))
        return;
    constexpr std::size_t BATCH = 16;
    label_result(state, fixture.text, expected.text, BATCH);
    for (auto _ : state) {
        (void)_;
        for (std::size_t index = 0; index < BATCH; ++index) {
            auto result = edit_formatted<edit>(*base, *replacement);
            if (!checked(state, result))
                return;
            if constexpr (serialize) {
                auto output = result->repr();
                if (!checked(state, output))
                    return;
                benchmark::DoNotOptimize(*output);
            } else {
                benchmark::DoNotOptimize(*result);
            }
        }
    }
    if (!validate_formatted(state, *base, fixture, true) ||
        !validate_formatted(state, snapshot, fixture, true))
        return;
    state.SetItemsProcessed(state.iterations() * BATCH);
}

}  // namespace

// Optional ELF diagnostic relink: -Wl,--wrap=mi_malloc. Normal timing builds
// keep the production allocator untouched. Cross-check against StarMemory's
// thread-local total so an aligned allocation or realloc cannot go unnoticed.
#if defined(__ELF__)
static thread_local std::uint64_t gMallocCalls{};
static thread_local std::uint64_t gRequestedBytes{};
extern "C" [[gnu::weak]] void* __real_mi_malloc(std::size_t size) noexcept;
extern "C" void* __wrap_mi_malloc(std::size_t size) noexcept {
    ++gMallocCalls;
    gRequestedBytes += size;
    return __real_mi_malloc(size);
}
#endif

namespace {
struct SpawnSettings {
    String name;
    int count{};
    bool respawn{};
    std::optional<int> level;
    bool operator==(SpawnSettings const&) const = default;

    static constexpr auto schema() {
        using namespace Star::json_fields;
        return Star::json_schema(required("name", &SpawnSettings::name),
                                 required("count", &SpawnSettings::count),
                                 defaulted("respawn", &SpawnSettings::respawn, true),
                                 optional("level", &SpawnSettings::level));
    }
};

enum class SettingsCodec { ManualRead, FieldsRead, SchemaRead, ManualWrite, SchemaWrite };

template <SettingsCodec codec>
std::expected<SpawnSettings, Star::StarException> read_settings(Json const& input) {
    if constexpr (codec == SettingsCodec::SchemaRead) {
        return input.as<SpawnSettings>();
    } else if constexpr (codec == SettingsCodec::FieldsRead) {
        using namespace Star::json_fields;
        SpawnSettings result;
        if (auto read = read_fields(input, required("name", result.name),
                                    required("count", result.count),
                                    defaulted("respawn", result.respawn, true),
                                    optional("level", result.level)); !read)
            return std::unexpected(std::move(read.error()));
        return result;
    } else {
        auto name = input.get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto count = input.get<int>("count");
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto respawn = input.get<bool>("respawn", true);
        if (!respawn)
            return std::unexpected(std::move(respawn.error()));
        auto level = input.opt<int>("level");
        if (!level)
            return std::unexpected(std::move(level.error()));
        return SpawnSettings{std::move(*name), *count, *respawn, *level};
    }
}

template <SettingsCodec codec>
std::expected<Json, Star::StarException> write_settings(SpawnSettings const& value) {
    if constexpr (codec == SettingsCodec::SchemaWrite) {
        return Star::json_encode(value);
    } else {
        JsonObject output;
        output.reserve(4);
        output.try_emplace(String("name"), Json(value.name));
        output.try_emplace(String("count"), Json(value.count));
        output.try_emplace(String("respawn"), Json(value.respawn));
        output.try_emplace(String("level"), value.level ? Json(*value.level) : Json());
        return Json(std::move(output));
    }
}

template <SettingsCodec codec>
void bm_settings(benchmark::State& state) {
    constexpr bool WRITE =
        codec == SettingsCodec::ManualWrite || codec == SettingsCodec::SchemaWrite;
    bool sparse = state.range(0) != 0;
    SpawnSettings const settings = sparse
        ? SpawnSettings{"guard", 2, true, std::nullopt}
        : SpawnSettings{"guard-captain-of-the-outer-colonies", 17, false, 6};
    std::string_view const fixture = sparse
        ? (WRITE ? R"({"name":"guard","count":2,"respawn":true,"level":null})"
                 : R"({"name":"guard","count":2})")
        : R"({"name":"guard-captain-of-the-outer-colonies","count":17,"respawn":false,"level":6})";
    String const text(fixture);
    auto document = Json::parse(text);
    if (!checked(state, document))
        return;
    auto operation = [&] {
        if constexpr (WRITE)
            return write_settings<codec>(settings);
        else
            return read_settings<codec>(*document);
    };
    auto validation = operation();
    if (!checked(state, validation))
        return;
    if constexpr (WRITE) {
        if (!require(state, *validation == *document &&
                                validation->get("count")->type() == Json::Type::Int &&
                                (sparse || validation->get("level")->type() == Json::Type::Int),
                     "Encoded settings differ from the expected object or integer tags"))
            return;
    } else if (!require(state, *validation == settings, "Decoded settings differ from fixture")) {
        return;
    }
    label(state, text, 1);
    if (Star::performance::ENABLED) {
        constexpr unsigned SAMPLES = 1024;
        auto before = Star::performance::gAllocations;
#if defined(__ELF__)
        auto calls = gMallocCalls;
        auto bytes = gRequestedBytes;
#endif
        for (unsigned i = 0; i < SAMPLES; ++i) {
            auto result = operation();
            if (!checked(state, result))
                return;
            benchmark::DoNotOptimize(*result);
        }
        auto allocations = Star::performance::gAllocations - before;
#if defined(__ELF__)
        if (__real_mi_malloc) {
            if (!require(state, gMallocCalls - calls == allocations,
                         "Allocator probe missed requests"))
                return;
            auto requested = gRequestedBytes - bytes;
            state.counters["requested_bytes_per_op"] = double(requested) / SAMPLES;
        }
#endif
        state.counters["allocs_per_op"] = double(allocations) / SAMPLES;
    }
    for (auto _ : state) {
        (void)_;
        auto result = operation();
        if (!checked(state, result))
            return;
        benchmark::DoNotOptimize(*result);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_TEMPLATE(bm_settings, SettingsCodec::ManualRead)
    ->Name("Json/Schema/Read/Manual")->ArgName("sparse")->Arg(0)->Arg(1);
BENCHMARK_TEMPLATE(bm_settings, SettingsCodec::FieldsRead)
    ->Name("Json/Schema/Read/Fields")->ArgName("sparse")->Arg(0)->Arg(1);
BENCHMARK_TEMPLATE(bm_settings, SettingsCodec::SchemaRead)
    ->Name("Json/Schema/Read/Static")->ArgName("sparse")->Arg(0)->Arg(1);
BENCHMARK_TEMPLATE(bm_settings, SettingsCodec::ManualWrite)
    ->Name("Json/Schema/Write/Manual")->ArgName("sparse")->Arg(0)->Arg(1);
BENCHMARK_TEMPLATE(bm_settings, SettingsCodec::SchemaWrite)
    ->Name("Json/Schema/Write/Static")->ArgName("sparse")->Arg(0)->Arg(1);

enum class ReadKind { Literal, Slice, Vector, Repeated, Alternating };

template <ReadKind kind>
void bm_read(benchmark::State& state) {
    constexpr std::string_view KEY = "anObjectMemberLongerThanInlineCapacity";
    std::string backing = std::string(KEY) + ":ignored";
    std::string_view slice(backing.data(), KEY.size());
    Json const root = JsonObject{{"count", 42},
                                 {String(KEY), 42},
                                 {"position", JsonArray{42, 5}},
                                 {"nested", JsonObject{{"values", JsonArray{42, 73}}}}};
    std::array<String, 2> paths{"nested.values[0]", "nested.values[1]"};
    auto read = [&](std::size_t i) {
        if constexpr (kind == ReadKind::Literal)
            return root.get<int>("count");
        else if constexpr (kind == ReadKind::Slice)
            return root.get<int>(slice);
        else if constexpr (kind == ReadKind::Vector)
            return root.get<Star::Vec2I>("position").transform([](auto v) { return v[0]; });
        else
            return root.query<int>(paths[kind == ReadKind::Repeated ? 0 : i % 2]);
    };
    for (std::size_t i = 0; i < 2; ++i) {
        auto result = read(i);
        if (!checked(state, result) ||
            !require(state, *result == (kind == ReadKind::Alternating && i ? 73 : 42),
                     "Unexpected JSON selection"))
            return;
    }
    std::size_t i = 0;
    for (auto _ : state) {
        (void)_;
        auto result = read(i++);
        if (!checked(state, result))
            return;
        benchmark::DoNotOptimize(*result);
    }
}

BENCHMARK_TEMPLATE(bm_read, ReadKind::Literal)->Name("Json/Read/Literal");
BENCHMARK_TEMPLATE(bm_read, ReadKind::Slice)->Name("Json/Read/LongSlice");
BENCHMARK_TEMPLATE(bm_read, ReadKind::Vector)->Name("Json/Read/Vec2I");
BENCHMARK_TEMPLATE(bm_read, ReadKind::Repeated)->Name("Json/Read/RepeatedQuery");
BENCHMARK_TEMPLATE(bm_read, ReadKind::Alternating)->Name("Json/Read/AlternatingQueries");

BENCHMARK_TEMPLATE(bm_parse_destroy, ParseKind::Numbers)
    ->Name("Json/Parse/AsciiNumbersDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_parse_destroy, ParseKind::Unicode)
    ->Name("Json/Parse/UnicodeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_parse_destroy, ParseKind::Comments)
    ->Name("Json/Parse/CommentHeavyDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_build_serialize_destroy, false, false)
    ->Name("Json/Formatted/FlatArrayParseSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Arg(4096)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_build_serialize_destroy, true, false)
    ->Name("Json/Formatted/FlatObjectParseSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Arg(4096)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_build_serialize_destroy, false, true)
    ->Name("Json/Formatted/FlatArrayCreateSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Arg(4096)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_build_serialize_destroy, true, true)
    ->Name("Json/Formatted/FlatObjectCreateSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Arg(4096)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_serialize_destroy, false)
    ->Name("Json/Formatted/ArraySerializeDestroy/1024")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_serialize_destroy, true)
    ->Name("Json/Formatted/ObjectSerializeDestroy/1024")
    ->Iterations(1);
BENCHMARK(bm_path_set_serialize_destroy)
    ->Name("Json/Path/SetSerializeDestroy")
    ->Args({4, 8})
    ->Args({16, 4})
    ->Args({4, 128})
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_patch_search_merge_serialize_destroy, true)
    ->Name("Json/Patch/SearchMergeLastHitSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_patch_search_merge_serialize_destroy, false)
    ->Name("Json/Patch/SearchMergeMissSerializeDestroy")
    ->Arg(128)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK(bm_patch_sequence_serialize_destroy)
    ->Name("Json/Patch/SequenceSerializeDestroy")
    ->Iterations(1);
BENCHMARK(bm_object_write_text_destroy)
    ->Name("Json/Object/WriteTextBufferDestroy")
    ->Arg(8)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_array_edit_destroy, ArrayEdit::Append)
    ->Name("Json/Array/AppendDestroy")
    ->Arg(32)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_array_edit_destroy, ArrayEdit::Insert)
    ->Name("Json/Array/InsertMiddleDestroy")
    ->Arg(32)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_array_edit_destroy, ArrayEdit::Erase)
    ->Name("Json/Array/EraseMiddleDestroy")
    ->Arg(32)
    ->Arg(1024)
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ArrayInsert, false)
    ->Name("Json/Formatted/ArrayInsertAdjacentTriviaDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ArrayInsert, true)
    ->Name("Json/Formatted/ArrayInsertAdjacentTriviaSerializeDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ArrayErase, false)
    ->Name("Json/Formatted/ArrayEraseAdjacentTriviaDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ArrayErase, true)
    ->Name("Json/Formatted/ArrayEraseAdjacentTriviaSerializeDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ObjectInsert, false)
    ->Name("Json/Formatted/ObjectInsertAdjacentTriviaDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ObjectInsert, true)
    ->Name("Json/Formatted/ObjectInsertAdjacentTriviaSerializeDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ObjectEraseDuplicate, false)
    ->Name("Json/Formatted/ObjectEraseRevealDuplicateAdjacentTriviaDestroy/128")
    ->Iterations(1);
BENCHMARK_TEMPLATE(bm_formatted_edit_destroy, FormattedEdit::ObjectEraseDuplicate, true)
    ->Name("Json/Formatted/ObjectEraseRevealDuplicateAdjacentTriviaSerializeDestroy/128")
    ->Iterations(1);

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv);
}
