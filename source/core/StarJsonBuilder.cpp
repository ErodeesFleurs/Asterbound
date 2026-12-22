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
    : stack_(std::move(other.stack_)),
      keys_(std::move(other.keys_)),
      activeSentry_(std::exchange(other.activeSentry_, NO_INDEX)) {}

JsonBuilderStream& JsonBuilderStream::operator=(JsonBuilderStream&& other) noexcept {
    if (this != std::addressof(other)) {
        stack_ = std::move(other.stack_);
        keys_ = std::move(other.keys_);
        activeSentry_ = std::exchange(other.activeSentry_, NO_INDEX);
    }
    return *this;
}

std::expected<void, StarException> JsonBuilderStream::begin_object() {
    push_sentry_(keys_.size());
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
    auto duplicateKey = [](String const& key) {
        return std::unexpected(JsonParsingException(
            Star::format("Json object contains a duplicate entry for key '{}'", key)));
    };
    while (!is_sentry_()) {
        auto value = pop_();
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!stack_.empty() && std::holds_alternative<OwnedKey>(stack_.back())) {
            if (!object.try_emplace(std::move(keys_.back()), std::move(*value)).second) {
                // try_emplace leaves the duplicate key intact for the diagnostic.
                auto error = duplicateKey(keys_.back());
                discard_owned_key_();
                return error;
            }
            discard_owned_key_();
            continue;
        }
        auto keyJson = pop_();
        if (!keyJson)
            return std::unexpected(std::move(keyJson.error()));
        auto keyRef = keyJson->string_ref();
        if (!keyRef)
            return std::unexpected(std::move(keyRef.error()));
        auto const& key = keyRef->get();
        if (!object.try_emplace(key, std::move(*value)).second)
            return duplicateKey(key);
    }
    return set_(Json(std::move(object)));
}
std::expected<void, StarException> JsonBuilderStream::begin_array() {
    push_sentry_(NO_INDEX);
    return {};
}
std::expected<void, StarException> JsonBuilderStream::end_array() {
    JsonArray array;
    if (activeSentry_ == NO_INDEX) {
        // A missing container historically consumes every value before failing.
        while (true) {
            auto value = pop_();
            if (!value)
                return std::unexpected(std::move(value.error()));
        }
    }
    auto firstValue = activeSentry_ + 1;
    auto firstKey = std::get<Sentry>(stack_[activeSentry_]).firstKey;
    array.reserve(stack_.size() - firstValue);
    if (firstKey == NO_INDEX || firstKey == keys_.size()) {
        for (auto index = firstValue; index < stack_.size(); ++index)
            array.push_back(std::move(std::get<Json>(stack_[index])));
    } else {
        // A mismatched end_array still treats the open object's keys as values.
        auto keyIndex = firstKey;
        for (auto index = firstValue; index < stack_.size(); ++index) {
            auto& entry = stack_[index];
            if (std::holds_alternative<OwnedKey>(entry))
                array.emplace_back(std::move(keys_[keyIndex++]));
            else
                array.push_back(std::move(std::get<Json>(entry)));
        }
        keys_.resize(firstKey);
    }
    stack_.resize(activeSentry_ + 1);
    return set_(Json(std::move(array)));
}
std::expected<void, StarException> JsonBuilderStream::put_string(std::span<char32_t const> s) {
    auto value = String::create(std::u32string_view(s.data(), s.size()));
    if (!value)
        return std::unexpected(std::move(value.error()));
    push_string_(std::move(*value));
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_string_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    push_string_(String(s));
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
    push_(Json(value));
}
void JsonBuilderStream::push_integer(std::int64_t value) {
    push_(Json(value));
}
std::expected<void, StarException> JsonBuilderStream::put_boolean(bool value) {
    push_(Json(value));
    return {};
}
std::expected<void, StarException> JsonBuilderStream::put_null() {
    push_(Json());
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
    return stack_.size();
}
std::expected<Json, StarException> JsonBuilderStream::take_top() {
    if (stack_.size() != 1)
        return std::unexpected(JsonParsingException("Incomplete JSON builder stream"));
    return pop_();
}
void JsonBuilderStream::push_(Json value) {
    stack_.push_back(std::move(value));
}
void JsonBuilderStream::push_string_(String&& value) {
    // Keep object_key(_utf8) forwarding to the virtual string callbacks. The
    // slot's position decides storage only; malformed callers still see a string.
    if (activeSentry_ != NO_INDEX && (stack_.size() - activeSentry_) % 2 == 1 &&
        std::get<Sentry>(stack_[activeSentry_]).firstKey != NO_INDEX) {
        keys_.push_back(std::move(value));
        stack_.emplace_back(OwnedKey{});
    } else {
        push_(Json(std::move(value)));
    }
}
std::expected<Json, StarException> JsonBuilderStream::pop_() {
    if (!stack_.empty()) {
        if (std::holds_alternative<Json>(stack_.back())) {
            Json value = std::move(std::get<Json>(stack_.back()));
            stack_.pop_back();
            return value;
        }
        if (std::holds_alternative<OwnedKey>(stack_.back())) {
            Json value(std::move(keys_.back()));
            discard_owned_key_();
            return value;
        }
    }
    return std::unexpected(JsonParsingException("Incomplete JSON builder stream"));
}
void JsonBuilderStream::discard_owned_key_() {
    keys_.pop_back();
    stack_.pop_back();
}
std::expected<void, StarException> JsonBuilderStream::set_(Json value) {
    if (!is_sentry_())
        return std::unexpected(JsonParsingException("Missing JSON builder container"));
    auto previousSentry = std::get<Sentry>(stack_.back()).previous;
    stack_.back() = std::move(value);
    activeSentry_ = previousSentry;
    return {};
}
void JsonBuilderStream::push_sentry_(std::size_t firstKey) {
    stack_.emplace_back(Sentry{activeSentry_, firstKey});
    activeSentry_ = stack_.size() - 1;
}
bool JsonBuilderStream::is_sentry_() const {
    return !stack_.empty() && std::holds_alternative<Sentry>(stack_.back());
}

namespace {
template <auto writeChild>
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
                auto value = val.as<bool>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return stream.put_boolean(*value);
            }
        case Json::Type::Float:
            {
                auto value = val.as<double>();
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
                auto value = val.as<std::int64_t>();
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

template <auto writeChild>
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
        return writeChild(pair.second, stream, sort);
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
