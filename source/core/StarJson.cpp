import std;
import star.json;
import star.json_diagnostic;
import star.unicode;
import star.hash;
import star.xx_hash;
import star.string;
import star.list;
import star.small_vector;
import star.map;
import star.data_stream;
import star.algorithm;
import star.lexical_cast;
import star.format;
import star.text_formatter;

import star.json_parser;
import star.json_builder;
import star.json_path;
import star.file;

namespace Star {

namespace {
using JsonReference = std::expected<std::reference_wrapper<Json const>, StarException>;

JsonReference require_json(Json const& owner, std::size_t index) {
    auto value = owner.find(index);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return **value;
    return std::unexpected(JsonException::format("Json::get({}) out of range", index));
}

JsonReference require_json(Json const& owner, json_detail::KeyView key) {
    auto value = json_detail::lookup(std::cref(owner), key, true);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return **value;
}

// The checked entry points validate bounds before this single result allocation.
Json rebuild_array(JsonArray const& source, std::size_t index, std::size_t erased,
                   std::optional<Json> replacement = {}) {
    JsonArray result;
    result.reserve(source.size() - erased + replacement.has_value());
    std::span<Json const> values(source);
    result.append_range(values.first(index));
    if (replacement)
        result.push_back(std::move(*replacement));
    result.append_range(values.subspan(index + erased));
    return Json(std::move(result));
}

struct JsonTextSink {
    TextBuffer& output;

    std::expected<void, StarException> push(char value) {
        output.push_back(value);
        return {};
    }

    std::expected<void, StarException> append(std::string_view bytes) {
        output.append(bytes);
        return {};
    }
};

// Classify binary64 without floating predicates, which production fast-math
// may fold for nonfinite values. Only exactly represented int64 values share
// the integer hash; large adjacent integers must not collapse through double.
std::optional<std::int64_t> exact_json_integer(double value) {
    static_assert(std::numeric_limits<double>::is_iec559 &&
                  sizeof(double) == sizeof(std::uint64_t));
    auto bits = std::bit_cast<std::uint64_t>(value);
    auto exponent = (bits >> 52) & 0x7ff;
    auto fraction = bits & 0x000fffffffffffff;
    if (exponent == 0)
        return fraction == 0 ? std::optional<std::int64_t>(0) : std::nullopt;
    if (exponent < 1023 || exponent > 1086)
        return {};
    unsigned power = static_cast<unsigned>(exponent - 1023);
    auto magnitude = fraction | 0x0010000000000000;
    if (power < 52) {
        unsigned shift = 52 - power;
        if ((magnitude & ((std::uint64_t{1} << shift) - 1)) != 0)
            return {};
        magnitude >>= shift;
    } else {
        magnitude <<= power - 52;
    }
    constexpr auto LIMIT = std::uint64_t{1} << 63;
    if ((bits >> 63) != 0) {
        if (magnitude == LIMIT)
            return std::numeric_limits<std::int64_t>::min();
        if (magnitude < LIMIT)
            return -static_cast<std::int64_t>(magnitude);
    } else if (magnitude < LIMIT) {
        return static_cast<std::int64_t>(magnitude);
    }
    return {};
}
}  // namespace

namespace json_detail {
Lookup lookup(std::reference_wrapper<Json const> source, KeyView& key, bool required,
              bool retainKey) {
    auto const& owner = source.get();
    if (owner.type() != Json::Type::Object)
        return std::unexpected(
            JsonException::format("Cannot call get with key on Json type {}, must be Object type",
                                  owner.type_name()));
    auto const& object = *std::get<std::shared_ptr<JsonObject const>>(owner.data_);
    auto entry = object.find(key.bytes);
    if (entry == object.end()) {
        if (required)
            return std::unexpected(
                JsonException::format("No such key in Json::get(\"{}\")", key.bytes));
        return std::nullopt;
    }
    // A failing user decoder can invalidate the caller's text. Diagnostics
    // must refer to the matched key in the retained document instead.
    if (retainKey)
        key = entry->first;
    return std::cref(entry->second);
}

Lookup lookup(std::reference_wrapper<Json const> source, std::size_t index, bool required) {
    if (required)
        return require_index(source.get(), index);
    return source.get().find(index);
}

Lookup lookup(std::reference_wrapper<Json const> source, Query query, bool required) {
    if (required)
        return json_path::path_get_ref(source.get(), json_path::parse_query_path, query.path);
    return json_path::path_find_ref(source.get(), json_path::parse_query_path, query.path);
}

StarException decode_error(StarException error, Json const& value, std::string_view expected) {
    return json_diagnostic::leaf(std::move(error), value, expected);
}

StarException lookup_error(StarException error, Json const& source, json_detail::KeyView key,
                           std::string_view expected) {
    return json_diagnostic::child(std::move(error), source, key, expected);
}

StarException lookup_error(StarException error, Json const& source, std::size_t index,
                           std::string_view expected) {
    return json_diagnostic::child(std::move(error), source, index, expected);
}

// Reconstruct only the visited prefix on failure. A numeric component means a
// key on an object and an index on an array, regardless of its spelling.
StarException lookup_error(StarException error, Json const& source, Query query,
                           std::string_view expected) {
    if (!error.diagnostic_summary()->asset.empty() || query.path.empty())
        return error;

    using Segment = ExceptionSummary::JsonDetail::Segment;
    std::vector<std::variant<std::string, std::size_t>> parts;
    auto current = std::cref(source);
    Utf8Cursor cursor(query.path.utf8());
    String key;
    while (!cursor.at_end()) {
        auto hint = json_path::parse_query_path(key, query.path, cursor);
        if (!hint)
            break;
        auto const& parent = current.get();
        if (parent.is_type(Json::Type::Array)) {
            auto index = maybe_lexical_cast<std::size_t>(key);
            if (!index)
                break;
            parts.emplace_back(*index);
            auto child = *parent.find(*index);
            if (!child) {
                error = json_diagnostic::missing(std::move(error), expected);
                break;
            }
            current = *child;
        } else if (parent.is_type(Json::Type::Object)) {
            parts.emplace_back(key.utf8());
            auto child = *parent.find(key);
            if (!child) {
                error = json_diagnostic::missing(std::move(error), expected);
                break;
            }
            current = *child;
        } else {
            error = json_diagnostic::leaf(std::move(error), parent,
                                          *hint == json_path::TypeHint::Array ? "array" : "object");
            break;
        }
    }
    if (parts.empty())
        return error;
    auto summary = *error.diagnostic_summary();
    auto detail = summary.json ? std::make_shared<ExceptionSummary::JsonDetail>(*summary.json)
                               : std::make_shared<ExceptionSummary::JsonDetail>();
    for (auto& part : parts | std::views::reverse)
        detail->first = std::make_shared<Segment const>(std::move(part), std::move(detail->first));
    summary.json = std::move(detail);
    return std::move(error).with_summary(std::move(summary));
}
}  // namespace json_detail

JsonReference json_detail::require_index(Json const& owner, std::size_t index) {
    return require_json(owner, index);
}

JsonReference json_detail::require_field(Json const& owner, json_detail::KeyView key) {
    return require_json(owner, key);
}

std::expected<std::reference_wrapper<String const>, StarException>
json_detail::string_field(Json const& owner, json_detail::KeyView key) {
    auto value = require_json(owner, key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get().string_ref();
}

std::expected<Json::Type, StarException> Json::type_from_name(String const& t) {
    if (t == "float")
        return Type::Float;
    else if (t == "bool")
        return Type::Bool;
    else if (t == "int")
        return Type::Int;
    else if (t == "string")
        return Type::String;
    else if (t == "array")
        return Type::Array;
    else if (t == "object")
        return Type::Object;
    else if (t == "null")
        return Type::Null;
    else
        return std::unexpected(
            JsonException(Star::format("String '{}' is not a valid json type", t)));
}

String Json::type_name(Type t) {
    switch (t) {
        case Type::Float:
            return "float";
        case Type::Bool:
            return "bool";
        case Type::Int:
            return "int";
        case Type::String:
            return "string";
        case Type::Array:
            return "array";
        case Type::Object:
            return "object";
        default:
            return "null";
    }
}

bool Json::operator==(const Json& v) const {
    if (type() == Type::Null && v.type() == Type::Null) {
        return true;
    } else if (type() != v.type()) {
        if ((type() == Type::Float || type() == Type::Int) &&
            (v.type() == Type::Float || v.type() == Type::Int)) {
            auto const& integer = type() == Type::Int ? *this : v;
            auto const& floating = type() == Type::Float ? *this : v;
            auto i = std::get<std::int64_t>(integer.data_);
            auto d = std::get<double>(floating.data_);
            return d >= -0x1p63 && d < 0x1p63 && d == static_cast<double>(i) &&
                   static_cast<std::int64_t>(d) == i;
        }
        return false;
    } else {
        if (type() == Type::Float)
            return std::get<double>(data_) == std::get<double>(v.data_);
        else if (type() == Type::Bool)
            return std::get<bool>(data_) == std::get<bool>(v.data_);
        else if (type() == Type::Int)
            return std::get<std::int64_t>(data_) == std::get<std::int64_t>(v.data_);
        else if (type() == Type::String)
            return *std::get<std::shared_ptr<String const>>(data_) ==
                   *std::get<std::shared_ptr<String const>>(v.data_);
        else if (type() == Type::Array)
            return *std::get<std::shared_ptr<JsonArray const>>(data_) ==
                   *std::get<std::shared_ptr<JsonArray const>>(v.data_);
        else if (type() == Type::Object)
            return *std::get<std::shared_ptr<JsonObject const>>(data_) ==
                   *std::get<std::shared_ptr<JsonObject const>>(v.data_);
    }
    return false;
}

bool Json::operator!=(const Json& v) const {
    return !(*this == v);
}

bool Json::unique() const {
    if (std::holds_alternative<std::shared_ptr<String const>>(data_))
        return std::get<std::shared_ptr<String const>>(data_).use_count() == 1;
    else if (std::holds_alternative<std::shared_ptr<JsonArray const>>(data_))
        return std::get<std::shared_ptr<JsonArray const>>(data_).use_count() == 1;
    else if (std::holds_alternative<std::shared_ptr<JsonObject const>>(data_))
        return std::get<std::shared_ptr<JsonObject const>>(data_).use_count() == 1;
    else
        return true;
}

Json Json::of_type(Type t) {
    switch (t) {
        case Type::Float:
            return Json(0.0);
        case Type::Bool:
            return Json(false);
        case Type::Int:
            return Json(0);
        case Type::String:
            return Json("");
        case Type::Array:
            return Json(JsonArray());
        case Type::Object:
            return Json(JsonObject());
        default:
            return Json();
    }
}

std::expected<Json, StarException> Json::parse(String const& string) {
    auto const& bytes = string.utf8();
    return input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Value);
}

std::expected<Json, StarException> Json::parse_sequence(String const& sequence) {
    auto const& bytes = sequence.utf8();
    return input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Sequence);
}

std::expected<Json, StarException> Json::parse_json(String const& json) {
    auto const& bytes = json.utf8();
    return input_utf8_json(bytes.begin(), bytes.end(), JsonParseType::Top);
}

Json::Json() = default;

Json::Json(double d) {
    data_ = d;
}

Json::Json(int i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(long i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(long long i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(unsigned int i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(unsigned long i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(unsigned long long i) {
    data_ = static_cast<std::int64_t>(i);
}

Json::Json(std::string_view s) {
    data_ = std::make_shared<String const>(s);
}

std::expected<Json, StarException> Json::create(std::span<String::Char const> s) {
    auto string = String::create(std::u32string_view(s.data(), s.size()));
    if (!string)
        return std::unexpected(std::move(string.error()));
    return Json(std::move(*string));
}

Json::Json(String s) {
    data_ = std::make_shared<String const>(std::move(s));
}

Json::Json(std::string s) {
    data_ = std::make_shared<String const>((std::move(s)));
}

Json::Json(JsonArray l) {
    data_ = std::make_shared<JsonArray const>(std::move(l));
}

Json::Json(JsonObject m) {
    data_ = std::make_shared<JsonObject const>(std::move(m));
}

std::expected<double, StarException> Json::to_double_() const {
    if (type() == Type::Float)
        return std::get<double>(data_);
    if (type() == Type::Int)
        return static_cast<double>(std::get<std::int64_t>(data_));
    return std::unexpected(
        JsonException::format("Improper conversion to double from {}", type_name()));
}

std::expected<float, StarException> Json::to_float_() const {
    auto value = to_double_();
    if (!value)
        return std::unexpected(std::move(value.error()));
    return static_cast<float>(*value);
}

std::expected<bool, StarException> Json::to_bool_() const {
    if (type() != Type::Bool)
        return std::unexpected(
            JsonException::format("Improper conversion to bool from {}", type_name()));
    return std::get<bool>(data_);
}

std::optional<std::int64_t> Json::exact_int() const {
    if (type() == Type::Int)
        return std::get<std::int64_t>(data_);
    if (type() == Type::Float)
        return exact_json_integer(std::get<double>(data_));
    return {};
}

std::expected<std::int64_t, StarException> Json::to_int_() const {
    if (type() == Type::Float) {
        auto value = std::get<double>(data_);
        if (!(value >= -0x1p63 && value < 0x1p63))
            return std::unexpected(
                JsonException::format("Cannot convert out-of-range float {} to int", value));
        return static_cast<std::int64_t>(value);
    }
    if (type() == Type::Int)
        return static_cast<std::int64_t>(std::get<std::int64_t>(data_));
    return std::unexpected(
        JsonException::format("Improper conversion to int from {}", type_name()));
}

std::expected<std::uint64_t, StarException> Json::to_uint_() const {
    if (type() == Type::Float) {
        auto value = std::get<double>(data_);
        if (!(value > -1.0 && value < 0x1p64))
            return std::unexpected(
                JsonException::format("Cannot convert out-of-range float {} to unsigned int",
                                      value));
        return static_cast<std::uint64_t>(value);
    }
    if (type() == Type::Int)
        return static_cast<std::uint64_t>(std::get<std::int64_t>(data_));
    return std::unexpected(
        JsonException::format("Improper conversion to unsigned int from {}", type_name()));
}

std::expected<std::reference_wrapper<String const>, StarException> Json::string_ref() const& {
    if (type() != Type::String)
        return std::unexpected(
            JsonException::format("Cannot convert from {} to string", type_name()));
    return std::cref(*std::get<std::shared_ptr<String const>>(data_));
}

std::expected<String, StarException> Json::to_string_() const {
    auto string = string_ref();
    if (!string)
        return std::unexpected(std::move(string.error()));
    return string->get();
}

std::expected<std::shared_ptr<String const>, StarException> Json::string_ptr() const {
    if (type() != Type::String)
        return std::unexpected(
            JsonException::format("Cannot convert from {} to string", type_name()));
    return std::get<std::shared_ptr<String const>>(data_);
}

std::expected<std::reference_wrapper<JsonArray const>, StarException> Json::array_ref() const& {
    if (type() != Type::Array)
        return std::unexpected(
            JsonException::format("Improper conversion to JsonArray from {}", type_name()));
    return std::cref(*std::get<std::shared_ptr<JsonArray const>>(data_));
}

std::expected<JsonArray, StarException> Json::to_array_() const {
    auto array = array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    return array->get();
}

std::expected<std::shared_ptr<JsonArray const>, StarException> Json::array_ptr() const {
    if (type() != Type::Array)
        return std::unexpected(
            JsonException::format("Improper conversion to JsonArray from {}", type_name()));
    return std::get<std::shared_ptr<JsonArray const>>(data_);
}

std::expected<Json::IteratorWrapper<JsonArray>, StarException> Json::iterate_array() const {
    auto pointer = array_ptr();
    if (!pointer)
        return std::unexpected(std::move(pointer.error()));
    return IteratorWrapper<JsonArray>{std::move(*pointer)};
}

std::expected<std::reference_wrapper<JsonObject const>, StarException> Json::object_ref() const& {
    if (type() != Type::Object)
        return std::unexpected(
            JsonException::format("Improper conversion to JsonObject from {}", type_name()));
    return std::cref(*std::get<std::shared_ptr<JsonObject const>>(data_));
}

std::expected<JsonObject, StarException> Json::to_object_() const {
    auto object = object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return object->get();
}

std::expected<std::shared_ptr<JsonObject const>, StarException> Json::object_ptr() const {
    if (type() != Type::Object)
        return std::unexpected(
            JsonException::format("Improper conversion to JsonObject from {}", type_name()));
    return std::get<std::shared_ptr<JsonObject const>>(data_);
}

std::expected<Json::IteratorWrapper<JsonObject>, StarException> Json::iterate_object() const {
    auto pointer = object_ptr();
    if (!pointer)
        return std::unexpected(std::move(pointer.error()));
    return IteratorWrapper<JsonObject>{std::move(*pointer)};
}

std::optional<Json> Json::opt() const {
    if (is_null())
        return {};
    return *this;
}

std::expected<std::size_t, StarException> Json::size() const {
    if (type() == Type::Array)
        return std::get<std::shared_ptr<JsonArray const>>(data_)->size();
    if (type() == Type::Object)
        return std::get<std::shared_ptr<JsonObject const>>(data_)->size();
    return std::unexpected(JsonException("size() called on improper json type"));
}

std::expected<bool, StarException> Json::contains(json_detail::KeyView key) const {
    if (type() == Type::Object)
        return std::get<std::shared_ptr<JsonObject const>>(data_)->contains(key.bytes);
    return std::unexpected(JsonException("contains() called on improper json type"));
}

std::expected<Json, StarException> Json::get(std::size_t index) const {
    auto value = require_json(*this, index);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get();
}
std::expected<Json, StarException> Json::get(std::size_t index, Json def) const {
    auto value = find(index);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return (*value)->get();
    return def;
}

std::expected<Json, StarException> Json::get(json_detail::KeyView key) const {
    auto value = require_json(*this, key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return value->get();
}
std::expected<Json, StarException> Json::get(json_detail::KeyView key, Json def) const {
    auto value = find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return (*value)->get();
    return def;
}

std::expected<std::optional<Json>, StarException> Json::opt(json_detail::KeyView key) const {
    auto value = find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value && !(*value)->get().is_null())
        return std::optional<Json>((*value)->get());
    return std::optional<Json>{};
}

std::expected<Json, StarException> Json::query(String const& path) const {
    return json_path::path_get(*this, json_path::parse_query_path, path);
}
std::expected<Json, StarException> Json::query(String const& path, Json def) const {
    auto value = json_path::path_find_ref(*this, json_path::parse_query_path, path);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return (*value)->get();
    return def;
}
std::expected<std::optional<Json>, StarException> Json::opt_query(String const& path) const {
    auto value = json_path::path_find_ref(*this, json_path::parse_query_path, path);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value && !(*value)->get().is_null())
        return std::optional<Json>((*value)->get());
    return std::optional<Json>{};
}

std::expected<Json, StarException> Json::set(String key, Json value) const {
    auto map = to_object_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    (*map)[std::move(key)] = std::move(value);
    return Json(std::move(*map));
}

std::expected<Json, StarException> Json::set_path(String path, Json value) const {
    return json_path::path_set(*this, json_path::parse_query_path, path, value);
}

std::expected<Json, StarException> Json::erase_path(String path) const {
    return json_path::path_remove(*this, json_path::parse_query_path, path);
}

std::expected<Json, StarException> Json::set_all(JsonObject values) const {
    auto map = to_object_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    for (auto&& p : values)
        (*map)[std::move(p.first)] = std::move(p.second);
    return Json(std::move(*map));
}

std::expected<Json, StarException> Json::erase(String key) const {
    auto map = to_object_();
    if (!map)
        return std::unexpected(std::move(map.error()));
    map->erase(key);
    return Json(std::move(*map));
}

std::expected<Json, StarException> Json::set(std::size_t index, Json value) const {
    auto array = array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if (index >= array->get().size())
        return std::unexpected(JsonException::format("Json::set({}) out of range", index));
    return rebuild_array(array->get(), index, 1, std::move(value));
}

std::expected<Json, StarException> Json::insert(std::size_t index, Json value) const {
    auto array = array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if (index > array->get().size())
        return std::unexpected(JsonException::format("Json::insert({}) out of range", index));
    return rebuild_array(array->get(), index, 0, std::move(value));
}

std::expected<Json, StarException> Json::append(Json value) const {
    auto array = array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    return rebuild_array(array->get(), array->get().size(), 0, std::move(value));
}

std::expected<Json, StarException> Json::erase(std::size_t index) const {
    auto array = array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if (index >= array->get().size())
        return std::unexpected(JsonException::format("Json::eraseIndex({}) out of range", index));
    return rebuild_array(array->get(), index, 1);
}

Json::Type Json::type() const {
    return static_cast<Type>(data_.index());
}

String Json::type_name() const {
    return type_name(type());
}

std::expected<Json, StarException> Json::convert(Type target) const {
    if (type() == target)
        return *this;
    switch (target) {
        case Type::Null:
            return Json();
        case Type::Float:
            {
                auto value = to_double_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        case Type::Bool:
            {
                auto value = to_bool_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        case Type::Int:
            {
                auto value = to_int_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        case Type::String:
            {
                auto value = to_string_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        case Type::Array:
            {
                auto value = to_array_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        case Type::Object:
            {
                auto value = to_object_();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return Json(std::move(*value));
            }
        default:
            return std::unexpected(
                JsonException::format("Improper conversion to type {}", type_name(target)));
    }
}

bool Json::is_type(Type t) const {
    return type() == t;
}

bool Json::can_convert(Type t) const {
    if (type() == t)
        return true;

    if (t == Type::Null)
        return true;

    if ((type() == Type::Float || type() == Type::Int) && (t == Type::Float || t == Type::Int))
        return true;

    return false;
}

bool Json::is_null() const {
    return type() == Type::Null;
}

Json::operator bool() const {
    return !is_null();
}

std::expected<String, StarException> Json::repr(int pretty, bool sort) const {
    std::string result;
    auto written = output_utf8_json(*this, JsonUtf8StringOutputIterator(result), pretty, sort);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return String(std::move(result));
}

std::expected<String, StarException> Json::print_json(int pretty, bool sort) const {
    if (type() != Type::Object && type() != Type::Array)
        return std::unexpected(JsonException("printJson called on non-top-level JSON type"));

    return repr(pretty, sort);
}

std::expected<String, StarException> Json::print_string() const {
    if (type() == Type::String)
        return *std::get<std::shared_ptr<String const>>(data_);
    return repr(0, false);
}

std::expected<void, StarException> write_text(TextBuffer& output, Json const& value) {
    return output_utf8_json(value, JsonTextSink{output}, 0, false);
}

std::expected<void, StarException> write_text(TextBuffer& output, JsonObject const& value) {
    JsonWriter<JsonTextSink, true> writer(JsonTextSink{output}, 0);
    return JsonStreamer<Json>::stream_object(value, writer, false);
}

namespace {
std::expected<void, StarException> write_binary_json_header(DataStream& ds, Json::Type type) {
    return ds.write<std::uint8_t>(static_cast<std::uint8_t>(type) + 1);
}

std::expected<void, StarException> write_binary_json_payload(DataStream& ds, Json const& value,
                                                             Json::Type type);

std::expected<void, StarException> write_binary_json_child(DataStream& ds, Json const& value) {
    auto type = value.type();
    auto header = write_binary_json_header(ds, type);
    if (!header)
        return header;
    return write_binary_json_payload(ds, value, type);
}

std::expected<void, StarException> write_binary_json_payload(DataStream& ds, Json const& value,
                                                             Json::Type type) {
    switch (type) {
        case Json::Type::Float:
            {
                auto converted = value.as<double>();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write<double>(*converted);
            }
        case Json::Type::Bool:
            {
                auto converted = value.as<bool>();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write<bool>(*converted);
            }
        case Json::Type::Int:
            {
                auto converted = value.as<std::int64_t>();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write_vlq_i(*converted).transform([](auto) {});
            }
        case Json::Type::String:
            {
                auto converted = value.string_ref();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write<String>(converted->get());
            }
        case Json::Type::Array:
            {
                auto converted = value.array_ref();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write_container(converted->get(),
                                          [](DataStream& stream, Json const& item) {
                                              return write_binary_json_child(stream, item);
                                          });
            }
        case Json::Type::Object:
            {
                auto converted = value.object_ref();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                return ds.write_map_container(converted->get(),
                                              [](DataStream& stream, String const& key,
                                                 Json const& item) {
                                                  auto written = stream.write<String>(key);
                                                  if (!written)
                                                      return written;
                                                  return write_binary_json_child(stream, item);
                                              });
            }
        default:
            return {};
    }
}
}  // namespace

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            Json const& value) {
    auto header = write_binary_json_header(ds, value.type());
    if (!header)
        return std::unexpected(std::move(header.error()));

    // The header write can replace the caller's value. Retain the current shared
    // root only now, so later writes can borrow the entire immutable subtree.
    auto type = value.type();
    auto payload =
        (type == Json::Type::String || type == Json::Type::Array || type == Json::Type::Object)
            ? write_binary_json_payload(ds, Json(value), type)
            : write_binary_json_payload(ds, value, type);
    if (!payload)
        return std::unexpected(std::move(payload.error()));
    return std::ref(ds);
}

namespace {
std::expected<std::reference_wrapper<DataStream>, StarException>
read_binary_json(DataStream& ds, Json& value, unsigned depth) {
    auto header = ds.read<std::uint8_t>();
    if (!header)
        return std::unexpected(std::move(header.error()));
    auto typeIndex = *header;
    if (typeIndex > 0)
        --typeIndex;
    auto type = static_cast<Json::Type>(typeIndex);
    // Bound recursion both while reading and when releasing the decoded tree.
    constexpr unsigned MAX_DEPTH = 256;
    if (depth == MAX_DEPTH && (type == Json::Type::Array || type == Json::Type::Object))
        return std::unexpected(JsonException("Binary JSON exceeds nesting depth 256"));
    switch (type) {
        case Json::Type::Float:
            {
                auto item = ds.read<double>();
                if (!item)
                    return std::unexpected(std::move(item.error()));
                value = Json(std::move(*item));
                break;
            }
        case Json::Type::Bool:
            {
                auto item = ds.read<bool>();
                if (!item)
                    return std::unexpected(std::move(item.error()));
                value = Json(std::move(*item));
                break;
            }
        case Json::Type::Int:
            {
                auto item = ds.read_vlq_i();
                if (!item)
                    return std::unexpected(std::move(item.error()));
                value = Json(std::move(*item));
                break;
            }
        case Json::Type::String:
            {
                auto item = ds.read<String>();
                if (!item)
                    return std::unexpected(std::move(item.error()));
                value = Json(std::move(*item));
                break;
            }
        case Json::Type::Array:
            {
                auto count = ds.read_vlq_u();
                if (!count)
                    return std::unexpected(std::move(count.error()));
                JsonArray items;
                for (std::uint64_t index = 0; index < *count; ++index) {
                    Json item;
                    if (auto read = read_binary_json(ds, item, depth + 1); !read)
                        return read;
                    items.push_back(std::move(item));
                }
                value = Json(std::move(items));
                break;
            }
        case Json::Type::Object:
            {
                auto count = ds.read_vlq_u();
                if (!count)
                    return std::unexpected(std::move(count.error()));
                JsonObject items;
                for (std::uint64_t index = 0; index < *count; ++index) {
                    auto key = ds.read<String>();
                    if (!key)
                        return std::unexpected(std::move(key.error()));
                    Json item;
                    if (auto read = read_binary_json(ds, item, depth + 1); !read)
                        return read;
                    items[std::move(*key)] = std::move(item);
                }
                value = Json(std::move(items));
                break;
            }
        default:
            break;
    }
    return std::ref(ds);
}

}  // namespace

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            Json& value) {
    return read_binary_json(ds, value, 0);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, JsonArray const& value) {
    auto result = ds.write_container(value);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            JsonArray& value) {
    auto result = ds.read_container(value);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, JsonObject const& value) {
    auto result = ds.write_map_container(value);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            JsonObject& value) {
    auto result = ds.read_map_container(value);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::ref(ds);
}

namespace {
// Keep inline scratch local to multi-key objects, not every array or scalar
// frame. References stay valid while recursively hashing the immutable tree.
void hash_object_members(JsonObject const& object, XXHash3& hasher) {
    SmallVector<JsonObject::const_iterator, 8> order;
    order.reserve(object.size());
    for (auto it = object.begin(); it != object.end(); ++it)
        order.push_back(it);
    std::sort(order.begin(), order.end(), [](auto a, auto b) { return a->first < b->first; });
    for (auto it : order) {
        hasher.push(std::span<char const>(it->first.utf8()));
        it->second.get_hash(hasher);
    }
}
}  // namespace

void Json::get_hash(XXHash3& hasher) const {
    auto pushScalar = [&hasher](auto const& value) {
        hasher.push(std::bit_cast<std::array<char, sizeof(value)>>(value));
    };
    Json::Type type = static_cast<Json::Type>(data_.index());
    if (type == Json::Type::Float) {
        if (auto integer = exact_json_integer(std::get<double>(data_))) {
            // Preserve the old integer domain and bytes, recursively for containers.
            auto integerType = Json::Type::Int;
            pushScalar(integerType);
            pushScalar(*integer);
            return;
        }
    }
    if (type == Json::Type::Bool)
        hasher.push(std::span<char const>(std::get<bool>(data_) ? "\2\1" : "\2\0", 2));
    else {
        // Hash native scalar bytes, matching the historical representation.
        pushScalar(type);
        if (type == Json::Type::Float)
            pushScalar(std::get<double>(data_));
        else if (type == Json::Type::Int)
            pushScalar(std::get<std::int64_t>(data_));
        else if (type == Json::Type::String) {
            const String& str = *std::get<std::shared_ptr<String const>>(data_);
            hasher.push(std::span<char const>(str.utf8()));
        } else if (type == Json::Type::Array) {
            for (Json const& json : *std::get<std::shared_ptr<JsonArray const>>(data_))
                json.get_hash(hasher);
        } else if (type == Json::Type::Object) {
            auto& object = *std::get<std::shared_ptr<JsonObject const>>(data_);
            // The type byte already represents an empty object; one member is
            // already in key order and needs no iterator scratch storage.
            if (object.empty())
                return;
            if (object.size() == 1) {
                auto iter = object.begin();
                hasher.push(std::span<char const>(iter->first.utf8()));
                iter->second.get_hash(hasher);
                return;
            }
            hash_object_members(object, hasher);
        }
    }
}

std::size_t ValueHash<Json>::operator()(Json const& v) const {
    XXHash3 hasher;
    v.get_hash(hasher);
    return hasher.digest();
}

std::expected<std::optional<std::reference_wrapper<Json const>>, StarException>
Json::find(std::size_t index) const& {
    if (type() != Type::Array)
        return std::unexpected(
            JsonException::format("Cannot call get with index on Json type {}, must be Array type",
                                  type_name()));

    auto const& list = *std::get<std::shared_ptr<JsonArray const>>(data_);
    if (index >= list.size())
        return std::nullopt;
    return std::cref(list[index]);
}

std::expected<std::optional<std::reference_wrapper<Json const>>, StarException>
Json::find(json_detail::KeyView key) const& {
    return json_detail::lookup(std::cref(*this), key, false);
}

namespace {
JsonObject merged_object_members(JsonObject const& base, JsonObject const& overrides) {
    JsonObject merged = base;
    for (auto const& [key, value] : overrides) {
        auto [entry, inserted] = merged.try_emplace(key, value);
        if (!inserted)
            entry->second = json_merge(entry->second, value);
    }
    return merged;
}
}  // namespace

Json json_merge(Json const& base, Json const& merger) {
    switch (merger.type()) {
        case Json::Type::Null:
            return base;
        case Json::Type::Object:
            if (base.type() == Json::Type::Object) {
                auto const& overrides = *std::get<std::shared_ptr<JsonObject const>>(merger.data_);
                if (overrides.empty())
                    return base;
                return merged_object_members(*std::get<std::shared_ptr<JsonObject const>>(
                                                 base.data_),
                                             overrides);
            }
            [[fallthrough]];
        default:
            return merger;
    }
}

std::expected<JsonObject, StarException> json_merge_object(Json const& base, Json const& merger) {
    if (base.type() == Json::Type::Object && merger.type() == Json::Type::Object)
        return merged_object_members(*std::get<std::shared_ptr<JsonObject const>>(base.data_),
                                     *std::get<std::shared_ptr<JsonObject const>>(merger.data_));
    return (merger.is_null() ? base : merger).as<JsonObject>();
}

Json json_merge_nulling(Json const& base, Json const& merger) {
    if (base.type() == Json::Type::Object && merger.type() == Json::Type::Object) {
        JsonObject merged = *std::get<std::shared_ptr<JsonObject const>>(base.data_);
        for (auto const& p : *std::get<std::shared_ptr<JsonObject const>>(merger.data_)) {
            if (p.second.is_null())
                merged.erase(p.first);
            else {
                auto res = merged.insert(p);
                if (!res.second)
                    res.first->second = json_merge_nulling(res.first->second, p.second);
            }
        }
        return merged;
    }
    return merger;
}

bool json_partial_match(Json const& base, Json const& compare) {
    if (base.type() == Json::Type::Object && compare.type() == Json::Type::Object) {
        auto const& object = *std::get<std::shared_ptr<JsonObject const>>(base.data_);
        auto const& pattern = *std::get<std::shared_ptr<JsonObject const>>(compare.data_);
        if (&object == &pattern)
            return true;
        for (auto const& [key, value] : pattern) {
            auto entry = object.find(key);
            if (entry == object.end() || !json_partial_match(entry->second, value))
                return false;
        }
        return true;
    }
    if (base == compare)
        return true;
    if (base.type() == Json::Type::Array && compare.type() == Json::Type::Array) {
        for (auto const& c : *std::get<std::shared_ptr<JsonArray const>>(compare.data_)) {
            bool similar = false;
            for (auto const& b : *std::get<std::shared_ptr<JsonArray const>>(base.data_)) {
                if (json_partial_match(c, b)) {
                    similar = true;
                    break;
                }
            }
            if (!similar)
                return false;
        }
        return true;
    }
    return false;
}

}  // namespace Star