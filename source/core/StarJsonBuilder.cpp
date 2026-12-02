import std;
import star.string;
import star.list;
import star.format;
import star.unicode;
import star.json;
import star.lexical_cast;
import star.json_parser;
import star.json_builder;

namespace Star {

JsonBuilderStream::JsonBuilderStream(JsonBuilderStream&& other) noexcept
    : m_stack(std::move(other.m_stack)),
      m_keys(std::move(other.m_keys)),
      m_active_sentry(std::exchange(other.m_active_sentry, m_no_index)) {}

JsonBuilderStream& JsonBuilderStream::operator=(JsonBuilderStream&& other) noexcept {
    if (this != std::addressof(other)) {
        m_stack = std::move(other.m_stack);
        m_keys = std::move(other.m_keys);
        m_active_sentry = std::exchange(other.m_active_sentry, m_no_index);
    }
    return *this;
}

std::expected<void, StarException> JsonBuilderStream::begin_object() {
    push_sentry(m_keys.size());
    return {};
}
std::expected<void, StarException> JsonBuilderStream::object_key(std::span<char32_t const> s) {
    return put_string(s);
}
std::expected<void, StarException> JsonBuilderStream::object_key_utf8(std::string_view s) {
    return put_string_utf8(s);
}
std::expected<void, StarException> JsonBuilderStream::end_object() {
    JsonObject object;
    auto duplicate_key = [](String const& key) {
        return std::unexpected(JsonParsingException(
            Star::format("Json object contains a duplicate entry for key '{}'", key)));
    };
    while (!is_sentry()) {
        auto value = pop();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!m_stack.empty() && std::holds_alternative<OwnedKey>(m_stack.back())) {
            if (!object.try_emplace(std::move(m_keys.back()), std::move(*value)).second) {
                // try_emplace leaves the duplicate key intact for the diagnostic.
                auto error = duplicate_key(m_keys.back());
                discard_owned_key();
                return error;
            }
            discard_owned_key();
            continue;
        }
        auto key_json = pop();
        if (!key_json)
            return std::unexpected(std::move(key_json.error()));
        auto key_ref = key_json->string_ref();
        if (!key_ref)
            return std::unexpected(std::move(key_ref.error()));
        auto const& key = key_ref->get();
        if (!object.try_emplace(key, std::move(*value)).second)
            return duplicate_key(key);
    }
    return set(Json(std::move(object)));
}
std::expected<void, StarException> JsonBuilderStream::begin_array() {
    push_sentry(m_no_index);
    return {};
}
std::expected<void, StarException> JsonBuilderStream::end_array() {
    JsonArray array;
    if (m_active_sentry == m_no_index) {
        // A missing container historically consumes every value before failing.
        while (true) {
            auto value = pop();
            if (!value)
                return std::unexpected(std::move(value.error()));
        }
    }
    auto first_value = m_active_sentry + 1;
    auto first_key = std::get<Sentry>(m_stack[m_active_sentry]).m_first_key;
    array.reserve(m_stack.size() - first_value);
    if (first_key == m_no_index || first_key == m_keys.size()) {
        for (auto index = first_value; index < m_stack.size(); ++index)
            array.push_back(std::move(std::get<Json>(m_stack[index])));
    } else {
        // A mismatched end_array still treats the open object's keys as values.
        auto key_index = first_key;
        for (auto index = first_value; index < m_stack.size(); ++index) {
            auto& entry = m_stack[index];
            if (std::holds_alternative<OwnedKey>(entry))
                array.emplace_back(std::move(m_keys[key_index++]));
            else
                array.push_back(std::move(std::get<Json>(entry)));
        }
        m_keys.resize(first_key);
    }
    m_stack.resize(m_active_sentry + 1);
    return set(Json(std::move(array)));
}
std::expected<void, StarException> JsonBuilderStream::put_string(std::span<char32_t const> s) {
    auto value = String::create(std::u32string_view(s.data(), s.size()));
    if (!value)
        return std::unexpected(std::move(value.error()));
    push_string(std::move(*value));
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_string_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    push_string(String(s));
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_double(std::string_view s) {
    auto value = lexical_cast<double>(s);
    if (!value)
        return std::unexpected(
            JsonParserException("bad double", ExceptionDiagnostic(value.error())));
    push_double(*value);
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_integer(std::string_view s) {
    auto value = lexical_cast<long long>(s);
    if (!value)
        return std::unexpected(
            JsonParserException("bad integer", ExceptionDiagnostic(value.error())));
    push_integer(*value);
    return {};
}
void JsonBuilderStream::push_double(double value) {
    push(Json(value));
}
void JsonBuilderStream::push_integer(std::int64_t value) {
    push(Json(value));
}
std::expected<void, StarException> JsonBuilderStream::put_boolean(bool value) {
    push(Json(value));
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_null() {
    push(Json());
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_whitespace(std::span<char32_t const>) {
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_colon() {
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_comma() {
    return {};
}
std::size_t JsonBuilderStream::stack_size() {
    return m_stack.size();
}
std::expected<Json, StarException> JsonBuilderStream::take_top() {
    if (m_stack.size() != 1)
        return std::unexpected(JsonParsingException("Incomplete JSON builder stream"));
    return pop();
}
void JsonBuilderStream::push(Json value) {
    m_stack.push_back(std::move(value));
}
void JsonBuilderStream::push_string(String&& value) {
    // Keep object_key(_utf8) forwarding to the virtual string callbacks. The
    // slot's position decides storage only; malformed callers still see a string.
    if (m_active_sentry != m_no_index && (m_stack.size() - m_active_sentry) % 2 == 1 &&
        std::get<Sentry>(m_stack[m_active_sentry]).m_first_key != m_no_index) {
        m_keys.push_back(std::move(value));
        m_stack.emplace_back(OwnedKey{});
    } else {
        push(Json(std::move(value)));
    }
}
std::expected<Json, StarException> JsonBuilderStream::pop() {
    if (!m_stack.empty()) {
        if (std::holds_alternative<Json>(m_stack.back())) {
            Json value = std::move(std::get<Json>(m_stack.back()));
            m_stack.pop_back();
            return value;
        }
        if (std::holds_alternative<OwnedKey>(m_stack.back())) {
            Json value(std::move(m_keys.back()));
            discard_owned_key();
            return value;
        }
    }
    return std::unexpected(JsonParsingException("Incomplete JSON builder stream"));
}
void JsonBuilderStream::discard_owned_key() {
    m_keys.pop_back();
    m_stack.pop_back();
}
std::expected<void, StarException> JsonBuilderStream::set(Json value) {
    if (!is_sentry())
        return std::unexpected(JsonParsingException("Missing JSON builder container"));
    auto previous_sentry = std::get<Sentry>(m_stack.back()).m_previous;
    m_stack.back() = std::move(value);
    m_active_sentry = previous_sentry;
    return {};
}
void JsonBuilderStream::push_sentry(std::size_t first_key) {
    m_stack.emplace_back(Sentry{m_active_sentry, first_key});
    m_active_sentry = m_stack.size() - 1;
}
bool JsonBuilderStream::is_sentry() const {
    return !m_stack.empty() && std::holds_alternative<Sentry>(m_stack.back());
}

namespace {
template <auto write_child>
std::expected<void, StarException> stream_members(JsonObject const& object, JsonStream& stream,
                                                  bool sort);

std::expected<void, StarException> stream_borrowed(Json const& val, JsonStream& stream, bool sort,
                                                   Json::Type type);

std::expected<void, StarException> stream_child(Json const& val, JsonStream& stream, bool sort) {
    return stream_borrowed(val, stream, sort, val.type());
}

std::expected<void, StarException> stream_borrowed(Json const& val, JsonStream& stream, bool sort,
                                                   Json::Type type) {
    switch (type) {
        case Json::Type::Null:
            return stream.put_null();
        case Json::Type::Bool:
            {
                auto value = val.to_bool();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return stream.put_boolean(*value);
            }
        case Json::Type::Float:
            {
                auto value = val.to_double();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                // Binary64's shortest default form needs at most 17 significant digits,
                // a sign, decimal point and e+/-ddd (24 characters); fixed form is no longer.
                static_assert(std::numeric_limits<double>::is_iec559 &&
                              std::numeric_limits<double>::digits == 53 &&
                              std::numeric_limits<double>::max_exponent == 1024);
                std::array<char, 32> text;
                auto formatted = std::format_to_n(text.data(), text.size(), "{}", *value);
                if (formatted.size > static_cast<decltype(formatted.size)>(text.size()))
                    return std::unexpected(
                        JsonException("JSON floating-point formatting buffer exhausted"));
                return stream.put_double(
                    std::string_view(text.data(), static_cast<std::size_t>(formatted.size)));
            }
        case Json::Type::Int:
            {
                auto value = val.to_int();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                // digits10 excludes the final decimal digit; reserve that digit and a sign.
                std::array<char, std::numeric_limits<std::int64_t>::digits10 + 2> text;
                auto formatted = std::format_to_n(text.data(), text.size(), "{}", *value);
                if (formatted.size > static_cast<decltype(formatted.size)>(text.size()))
                    return std::unexpected(
                        JsonException("JSON integer formatting buffer exhausted"));
                return stream.put_integer(
                    std::string_view(text.data(), static_cast<std::size_t>(formatted.size)));
            }
        case Json::Type::String:
            {
                auto value = val.string_ref();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return stream.put_string_utf8(value->get().utf8());
            }
        case Json::Type::Array:
            {
                auto elements = val.array_ref();
                if (!elements)
                    return std::unexpected(std::move(elements.error()));
                auto begun = stream.begin_array();
                if (!begun)
                    return std::unexpected(std::move(begun.error()));
                bool first = true;
                for (auto const& element : elements->get()) {
                    if (!first) {
                        auto comma = stream.put_comma();
                        if (!comma)
                            return std::unexpected(std::move(comma.error()));
                    }
                    first = false;
                    auto written = stream_child(element, stream, sort);
                    if (!written)
                        return std::unexpected(std::move(written.error()));
                }
                return stream.end_array();
            }
        case Json::Type::Object:
            {
                auto object = val.object_ref();
                if (!object)
                    return std::unexpected(std::move(object.error()));
                return stream_members<stream_child>(object->get(), stream, sort);
            }
    }
    return std::unexpected(JsonException("Invalid Json type"));
}

template <auto write_child>
std::expected<void, StarException> stream_members(JsonObject const& object, JsonStream& stream,
                                                  bool sort) {
    auto begun = stream.begin_object();
    if (!begun)
        return std::unexpected(std::move(begun.error()));
    auto entry = [&](JsonObject::value_type const& pair,
                     bool first) -> std::expected<void, StarException> {
        if (!first) {
            auto comma = stream.put_comma();
            if (!comma)
                return std::unexpected(std::move(comma.error()));
        }
        auto written = stream.object_key_utf8(pair.first.utf8());
        if (!written)
            return std::unexpected(std::move(written.error()));
        written = stream.put_colon();
        if (!written)
            return std::unexpected(std::move(written.error()));
        return write_child(pair.second, stream, sort);
    };
    bool first = true;
    if (sort) {
        List<JsonObject::const_iterator> iterators;
        iterators.reserve(object.size());
        for (auto iterator = object.begin(); iterator != object.end(); ++iterator)
            iterators.push_back(iterator);
        iterators.sort([](JsonObject::const_iterator left, JsonObject::const_iterator right) {
            return left->first < right->first;
        });
        for (auto iterator : iterators) {
            auto written = entry(*iterator, first);
            if (!written)
                return std::unexpected(std::move(written.error()));
            first = false;
        }
    } else {
        for (auto const& pair : object) {
            auto written = entry(pair, first);
            if (!written)
                return std::unexpected(std::move(written.error()));
            first = false;
        }
    }
    return stream.end_object();
}
}  // namespace

std::expected<void, StarException>
JsonStreamer<Json>::to_json_stream(Json const& val, JsonStream& stream, bool sort) {
    // Any stream callback may replace val; one root owner protects its immutable descendants.
    auto type = val.type();
    if (type == Json::Type::String || type == Json::Type::Array || type == Json::Type::Object)
        return stream_borrowed(Json(val), stream, sort, type);
    return stream_borrowed(val, stream, sort, type);
}

std::expected<void, StarException>
JsonStreamer<Json>::stream_object(JsonObject const& object, JsonStream& stream, bool sort) {
    // A standalone map has no immutable root owner. Pin each member before streaming its payload.
    return stream_members<to_json_stream>(object, stream, sort);
}
}  // namespace Star
