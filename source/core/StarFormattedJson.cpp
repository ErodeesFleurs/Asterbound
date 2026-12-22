import std;
import star.memory;
import star.string;
import star.list;
import star.format;
import star.text_formatter;
import star.json;
import star.lexical_cast;
import star.unicode;

import star.json_parser;
import star.json_builder;
import star.formatted_json;

namespace Star {

// Mutable state is confined to construction. Every completed FormattedJson owns
// one frozen semantic container, while duplicate object tokens remain intact and
// the semantic payload and lookup index retain their last occurrence.
class FormattedJson::Builder {
public:
    explicit Builder(bool object, std::size_t values = 0, std::size_t tokens = 0,
                     std::optional<std::reference_wrapper<Json const>> original = {})
        : object_(object) {
        if (original) {
            result_.value_ = original->get();
        } else if (object) {
            values_.emplace(std::in_place_type<JsonObject>);
            std::get<JsonObject>(*values_).reserve(values);
        } else {
            values_.emplace(std::in_place_type<JsonArray>);
            std::get<JsonArray>(*values_).reserve(values);
        }
        result_.elements_.reserve(tokens);
        if (object)
            result_.objectEntryLocations_.reserve(values);
        else
            result_.arrayElementLocations_.reserve(values);
    }
    Builder(Builder&&) = default;
    Builder& operator=(Builder&&) = default;
    Builder(Builder const&) = delete;
    Builder& operator=(Builder const&) = delete;

    std::expected<void, StarException> append(JsonElement elem) {
        auto indexed = index_(elem, result_.elements_.size());
        if (!indexed)
            return indexed;
        result_.elements_.push_back(std::move(elem));
        return {};
    }

    static std::expected<FormattedJson, StarException>
    rebuild(bool object, ElementList elements, std::optional<std::size_t> arrayValueCount = {}) {
        std::size_t values;
        if (!object && arrayValueCount)
            values = *arrayValueCount;
        else
            values = std::ranges::count_if(elements, [](JsonElement const& elem) {
                return std::holds_alternative<ValueElement>(elem);
            });
        Builder builder(object, values);
        builder.result_.elements_ = std::move(elements);
        for (std::size_t loc = 0; loc < builder.result_.elements_.size(); ++loc) {
            auto indexed = builder.index_(builder.result_.elements_[loc], loc);
            if (!indexed)
                return std::unexpected(std::move(indexed.error()));
        }
        return builder.finish();
    }

    FormattedJson finish() {
        if (values_)
            result_.value_ =
                std::visit([](auto& values) { return Json(std::move(values)); }, *values_);
        return std::move(result_);
    }
private:
    std::expected<void, StarException> index_(JsonElement const& elem, ElementLocation loc) {
        if (!object_ && (std::holds_alternative<ColonElement>(elem) ||
                         std::holds_alternative<ObjectKeyElement>(elem)))
            return std::unexpected(JsonException("Invalid FormattedJson element in Json array"));
        if (std::holds_alternative<ObjectKeyElement>(elem)) {
            if (!object_)
                return std::unexpected(
                    JsonException("Invalid FormattedJson object key outside object"));
            lastKey_ = loc;
        } else if (std::holds_alternative<ValueElement>(elem)) {
            auto const& value = std::get<ValueElement>(elem).value;
            if (!value)
                return std::unexpected(JsonException("Invalid empty FormattedJson value element"));
            if (lastKey_) {
                if (!object_ || *lastKey_ >= result_.elements_.size())
                    return std::unexpected(JsonException("Invalid FormattedJson object entry"));
                auto const& keyElement = result_.elements_[*lastKey_];
                if (!std::holds_alternative<ObjectKeyElement>(keyElement))
                    return std::unexpected(
                        JsonException("Invalid FormattedJson object key element"));
                auto const& key = std::get<ObjectKeyElement>(keyElement).key;
                if (values_)
                    std::get<JsonObject>(*values_).insert_or_assign(key, value->to_json());
                result_.objectEntryLocations_.insert_or_assign(key, std::pair{*lastKey_, loc});
                lastKey_.reset();
            } else {
                if (object_)
                    return std::unexpected(JsonException("Invalid FormattedJson array entry"));
                if (values_)
                    std::get<JsonArray>(*values_).push_back(value->to_json());
                result_.arrayElementLocations_.push_back(loc);
            }
        }
        return {};
    }

    bool object_;
    FormattedJson result_;
    std::optional<std::variant<JsonArray, JsonObject>> values_;
    std::optional<ElementLocation> lastKey_;
};

class FormattedJsonBuilderStream : public JsonStream {
public:
    std::expected<void, StarException> begin_object() override;
    std::expected<void, StarException> object_key(std::span<String::Char const> s) override;
    std::expected<void, StarException> object_key_utf8(std::string_view s) override;
    std::expected<void, StarException> end_object() override;
    std::expected<void, StarException> begin_array() override;
    std::expected<void, StarException> end_array() override;
    std::expected<void, StarException> put_string(std::span<String::Char const> s) override;
    std::expected<void, StarException> put_string_utf8(std::string_view s) override;
    std::expected<void, StarException> put_double(std::string_view s) override;
    std::expected<void, StarException> put_integer(std::string_view s) override;
    std::expected<void, StarException> put_boolean(bool b) override;
    std::expected<void, StarException> put_null() override;
    std::expected<void, StarException> put_whitespace(std::span<String::Char const> s) override;
    std::expected<void, StarException> put_whitespace_utf8(std::string_view s) override;
    std::expected<void, StarException> put_comma() override;
    std::expected<void, StarException> put_colon() override;
    std::expected<FormattedJson, StarException> take_top();
private:
    void push_(bool object);
    std::expected<FormattedJson, StarException> pop_();
    std::expected<std::reference_wrapper<FormattedJson::Builder>, StarException> current_();
    std::expected<void, StarException> put_value_(Json value,
                                                  std::optional<String> formatting = {});
    std::optional<FormattedJson> root_;
    List<FormattedJson::Builder> stack_;
};

template <>
class JsonStreamer<FormattedJson> {
public:
    static std::expected<void, StarException> to_json_stream(FormattedJson const& val,
                                                             JsonStream& stream, bool sort);
};

ValueElement::ValueElement(FormattedJson json)
    : value(std::make_shared<FormattedJson const>(std::move(json))) {}

bool ValueElement::operator==(ValueElement const& v) const {
    return *value == *v.value;
}

bool ObjectKeyElement::operator==(ObjectKeyElement const& v) const {
    return key == v.key;
}

bool WhitespaceElement::operator==(WhitespaceElement const& v) const {
    return whitespace == v.whitespace;
}

bool ColonElement::operator==(ColonElement const&) const {
    return true;
}

bool CommaElement::operator==(CommaElement const&) const {
    return true;
}

std::expected<FormattedJson, StarException> FormattedJson::parse(String const& string) {
    auto const& bytes = string.utf8();
    return input_utf8_json<std::string::const_iterator, FormattedJsonBuilderStream,
                           FormattedJson>(bytes.begin(), bytes.end(), JsonParseType::Value);
}

std::expected<FormattedJson, StarException> FormattedJson::parse_json(String const& string) {
    auto const& bytes = string.utf8();
    return input_utf8_json<std::string::const_iterator, FormattedJsonBuilderStream,
                           FormattedJson>(bytes.begin(), bytes.end(), JsonParseType::Top);
}

FormattedJson FormattedJson::of_type(Json::Type type) {
    FormattedJson json;
    json.value_ = Json::of_type(type);
    return json;
}

FormattedJson::FormattedJson() = default;

FormattedJson::FormattedJson(FormattedJson&& other)
    : value_(std::move(other.value_)),
      elements_(std::move(other.elements_)),
      formatting_(std::move(other.formatting_)),
      objectEntryLocations_((other.formatting_.reset(), std::move(other.objectEntryLocations_))),
      arrayElementLocations_(std::move(other.arrayElementLocations_)) {}

FormattedJson& FormattedJson::operator=(FormattedJson&& other) {
    if (this != &other) {
        value_ = std::move(other.value_);
        elements_ = std::move(other.elements_);
        formatting_ = std::move(other.formatting_);
        other.formatting_.reset();
        objectEntryLocations_ = std::move(other.objectEntryLocations_);
        arrayElementLocations_ = std::move(other.arrayElementLocations_);
    }
    return *this;
}

std::expected<FormattedJson, StarException> FormattedJson::create(Json const& json) {
    auto createValue = [](auto&& self, Json const& value,
                          bool nested) -> std::expected<FormattedJson, StarException> {
        bool object = value.is_type(Json::Type::Object);
        bool array = value.is_type(Json::Type::Array);
        if (!object && !array) {
            if (nested && value.is_type(Json::Type::String)) {
                auto text = value.string_ref();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                auto valid = utf8_length(text->get().utf8());
                if (!valid)
                    return std::unexpected(std::move(valid.error()));
            }
            if (nested && value.is_type(Json::Type::Float)) {
                auto number = value.as<double>();
                if (!number)
                    return std::unexpected(std::move(number.error()));
                if (!std::isfinite(*number)) {
                    // Keep the builder's existing rejection of unparseable numeric text
                    // when converting a container, without formatting ordinary numbers.
                    FormattedJsonBuilderStream stream;
                    auto written = JsonStreamer<Json>::to_json_stream(value, stream, false);
                    if (!written)
                        return std::unexpected(std::move(written.error()));
                }
            }
            FormattedJson result;
            result.value_ = value;
            return result;
        }
        auto appendValue = [&](Builder& builder, Json const& child,
                               bool first) -> std::expected<void, StarException> {
            if (!first) {
                auto comma = builder.append(CommaElement{});
                if (!comma)
                    return comma;
            }
            auto formatted = self(self, child, true);
            if (!formatted)
                return std::unexpected(std::move(formatted.error()));
            return builder.append(ValueElement{std::move(*formatted)});
        };
        bool first = true;
        if (object) {
            auto entries = value.object_ref();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            auto const& members = entries->get();
            auto size = members.size();
            Builder builder(true, size, size * 4, std::cref(value));
            for (auto const& [key, child] : members) {
                if (!first) {
                    auto comma = builder.append(CommaElement{});
                    if (!comma)
                        return std::unexpected(std::move(comma.error()));
                }
                auto valid = utf8_length(key.utf8());
                if (!valid)
                    return std::unexpected(std::move(valid.error()));
                auto added = builder.append(ObjectKeyElement{key});
                if (!added)
                    return std::unexpected(std::move(added.error()));
                added = builder.append(ColonElement{});
                if (!added)
                    return std::unexpected(std::move(added.error()));
                added = appendValue(builder, child, true);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                first = false;
            }
            return builder.finish();
        } else {
            auto children = value.array_ref();
            if (!children)
                return std::unexpected(std::move(children.error()));
            auto const& elements = children->get();
            auto size = elements.size();
            Builder builder(false, size, size * 2, std::cref(value));
            for (auto const& child : elements) {
                auto added = appendValue(builder, child, first);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                first = false;
            }
            return builder.finish();
        }
    };
    return createValue(createValue, json, false);
}

std::expected<FormattedJson, StarException>
FormattedJson::create_array(std::span<FormattedJson const> values) {
    Builder builder(false, values.size(), values.size() * 2);
    bool first = true;
    for (auto const& value : values) {
        if (!first) {
            auto comma = builder.append(CommaElement{});
            if (!comma)
                return std::unexpected(std::move(comma.error()));
        }
        auto appended = builder.append(ValueElement{value});
        if (!appended)
            return std::unexpected(std::move(appended.error()));
        first = false;
    }
    return builder.finish();
}

Json const& FormattedJson::to_json() const {
    return value_;
}

std::expected<FormattedJson, StarException> FormattedJson::get(String const& key) const {
    auto value = find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value)
        return std::unexpected(
            JsonException::format("No such key in FormattedJson::get(\"{}\")", key));
    return (*value)->get();
}

std::expected<FormattedJson, StarException> FormattedJson::get(std::size_t index) const {
    auto value = find(index);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value)
        return std::unexpected(JsonException::format("FormattedJson::get({}) out of range", index));
    return (*value)->get();
}

std::expected<std::optional<std::reference_wrapper<FormattedJson const>>, StarException>
FormattedJson::find(String const& key) const& {
    if (type() != Json::Type::Object)
        return std::unexpected(
            JsonException::
                format("Cannot call get with key on FormattedJson type {}, must be Object type",
                       type_name()));
    auto entry = objectEntryLocations_.find_ref(key);
    if (!entry)
        return std::nullopt;
    return get_formatted_json_(entry->get().second).transform([](auto child) {
        return std::optional{child};
    });
}

std::expected<std::optional<std::reference_wrapper<FormattedJson const>>, StarException>
FormattedJson::find(std::size_t index) const& {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call get with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index >= arrayElementLocations_.size())
        return std::nullopt;
    return get_formatted_json_(arrayElementLocations_[index]).transform([](auto child) {
        return std::optional{child};
    });
}

struct WhitespaceStyle {
    String beforeKey;
    String beforeColon;
    String beforeValue;
    String beforeComma;
};

template <class Element>
concept formatted_json_element =
    std::same_as<Element, ValueElement> || std::same_as<Element, ObjectKeyElement> ||
    std::same_as<Element, WhitespaceElement> || std::same_as<Element, ColonElement> ||
    std::same_as<Element, CommaElement>;

template <formatted_json_element ElementType>
FormattedJson::ElementLocation index_of(FormattedJson::ElementList const& elements,
                                        FormattedJson::ElementLocation pos) {
    for (; pos < elements.size(); ++pos) {
        if (std::holds_alternative<ElementType>(elements[pos]))
            return pos;
    }
    return npos;
}

template <formatted_json_element ElementType>
FormattedJson::ElementLocation last_index_of(FormattedJson::ElementList const& elements,
                                             FormattedJson::ElementLocation pos) {
    while (pos > 0) {
        --pos;
        if (std::holds_alternative<ElementType>(elements[pos]))
            return pos;
    }
    return npos;
}

String concat_whitespace(FormattedJson::ElementList const& elements,
                         FormattedJson::ElementLocation from, FormattedJson::ElementLocation to) {
    String whitespace;
    for (auto i = from; i < to; ++i) {
        if (std::holds_alternative<WhitespaceElement>(elements[i]))
            whitespace += std::get<WhitespaceElement>(elements[i]).whitespace;
    }
    return whitespace;
}

std::expected<WhitespaceStyle, StarException>
detect_whitespace(FormattedJson::ElementList const& elements,
                  FormattedJson::ElementLocation insertLoc, bool array) {
    WhitespaceStyle style;

    // Find a nearby value as a reference location to learn whitespace from.
    FormattedJson::ElementLocation valueLoc = last_index_of<ValueElement>(elements, insertLoc);
    if (valueLoc == npos)
        valueLoc = index_of<ValueElement>(elements, insertLoc);

    if (valueLoc == npos) {
        // This object/array is empty. Pre-key/value whitespace will be the total of
        // the whitespace already present, plus some guessed indentation if it
        // contained a newline.
        String beforeValue = concat_whitespace(elements, 0, elements.size());
        auto newline = beforeValue.find('\n');
        if (!newline)
            return std::unexpected(std::move(newline.error()));
        if (*newline != npos)
            beforeValue += "  ";
        if (array)
            return WhitespaceStyle{.beforeKey = "",
                                   .beforeColon = "",
                                   .beforeValue = beforeValue,
                                   .beforeComma = ""};
        return WhitespaceStyle{.beforeKey = beforeValue,
                               .beforeColon = "",
                               .beforeValue = "",
                               .beforeComma = ""};
    }

    FormattedJson::ElementLocation commaLoc = index_of<CommaElement>(elements, valueLoc);
    if (commaLoc != npos) {
        style.beforeComma = concat_whitespace(elements, valueLoc + 1, commaLoc);
    }

    FormattedJson::ElementLocation colonLoc = last_index_of<ColonElement>(elements, valueLoc);
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed(((colonLoc == npos) == array));
    }
    if (colonLoc != npos) {
        style.beforeValue = concat_whitespace(elements, colonLoc + 1, valueLoc);

        FormattedJson::ElementLocation keyLoc = last_index_of<ObjectKeyElement>(elements, colonLoc);
        if constexpr (Star::DEBUG_ENABLED) {
            Star::star_assert_failed((keyLoc != npos));
        }
        style.beforeColon = concat_whitespace(elements, keyLoc + 1, colonLoc);

        FormattedJson::ElementLocation prevValueLoc = last_index_of<ValueElement>(elements, keyLoc);
        if (prevValueLoc == npos)
            prevValueLoc = 0;
        style.beforeKey = concat_whitespace(elements, prevValueLoc, keyLoc);

    } else {
        FormattedJson::ElementLocation prevValueLoc =
            last_index_of<ValueElement>(elements, valueLoc);
        if (prevValueLoc == npos)
            prevValueLoc = 0;
        style.beforeValue = concat_whitespace(elements, prevValueLoc, valueLoc);
    }

    return style;
}

String& whitespace_before(WhitespaceStyle& style, JsonElement const& element) {
    if (std::holds_alternative<ValueElement>(element))
        return style.beforeValue;
    if (std::holds_alternative<ObjectKeyElement>(element))
        return style.beforeKey;
    if (std::holds_alternative<ColonElement>(element))
        return style.beforeColon;
    return style.beforeComma;
}

void append_with_whitespace(FormattedJson::ElementList& result, WhitespaceStyle& style,
                            JsonElement&& element) {
    auto& whitespace = whitespace_before(style, element);
    if (!whitespace.empty())
        result.push_back(WhitespaceElement{std::move(whitespace)});
    result.push_back(std::move(element));
}

template <std::size_t count>
std::expected<FormattedJson::ElementList, StarException>
insert_with_comma_and_formatting(FormattedJson::ElementList const& source,
                                 FormattedJson::ElementLocation at, bool array,
                                 std::array<JsonElement, count> elements) {
    // Resolve the original token boundary before constructing the replacement.
    at = last_index_of<ValueElement>(source, at);
    if (at == npos)
        at = 0;
    else
        at += 1;
    bool empty = last_index_of<ValueElement>(source, source.size()) == npos;
    bool appendComma = at == 0 && !empty;
    bool prependComma = !appendComma && !empty;
    auto style = detect_whitespace(source, at, array);
    if (!style)
        return std::unexpected(std::move(style.error()));

    auto insertedCount = elements.size();
    for (auto const& element : elements)
        insertedCount += !whitespace_before(*style, element).empty();
    if (!empty)
        insertedCount += 1 + !style->beforeComma.empty();

    FormattedJson::ElementList result;
    result.reserve(source.size() + insertedCount);
    std::span<JsonElement const> original(source);
    result.append_range(original.first(at));
    // Each inserted token kind occurs once, so its inferred whitespace can be moved.
    if (prependComma)
        append_with_whitespace(result, *style, CommaElement{});
    for (auto& element : elements)
        append_with_whitespace(result, *style, std::move(element));
    if (appendComma)
        append_with_whitespace(result, *style, CommaElement{});
    result.append_range(original.subspan(at));
    return result;
}

std::expected<FormattedJson, StarException>
FormattedJson::prepend(String const& key, FormattedJson const& value) const {
    return insert_object_(key, value, 0);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_before(String const& key, FormattedJson const& value,
                             String const& beforeKey) const {
    auto entry = objectEntryLocations_.find_ref(beforeKey);
    if (!entry)
        return std::unexpected(
            JsonException::format("Cannot insert before key \"{}\", which does not exist",
                                  beforeKey));
    return insert_object_(key, value, entry->get().first);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_after(String const& key, FormattedJson const& value,
                            String const& afterKey) const {
    auto entry = objectEntryLocations_.find_ref(afterKey);
    if (!entry)
        return std::unexpected(
            JsonException::format("Cannot insert after key \"{}\", which does not exist",
                                  afterKey));
    return insert_object_(key, value, entry->get().second + 1);
}

std::expected<FormattedJson, StarException>
FormattedJson::append(String const& key, FormattedJson const& value) const {
    return insert_object_(key, value, elements_.size());
}

std::expected<FormattedJson, StarException> FormattedJson::set(String const& key,
                                                               FormattedJson const& value) const {
    return insert_object_(key, value, elements_.size());
}

static FormattedJson::ElementList with_replaced_value(std::span<JsonElement const> original,
                                                      std::size_t loc, FormattedJson const& value) {
    FormattedJson::ElementList result;
    result.reserve(original.size());
    result.append_range(original.first(loc));
    result.push_back(ValueElement{value});
    result.append_range(original.subspan(loc + 1));
    return result;
}

static FormattedJson::ElementList without_value(FormattedJson::ElementList const& elements,
                                                std::size_t prefixLoc, std::size_t valueLoc) {
    // Calculate the complete interval in the original token coordinates. A
    // following comma owns subsequent whitespace; a final value owns its prefix.
    auto commaLoc = index_of<CommaElement>(elements, valueLoc);
    std::size_t begin = prefixLoc;
    std::size_t end = valueLoc + 1;
    if (commaLoc != npos) {
        end = commaLoc + 1;
        while (end < elements.size() && std::holds_alternative<WhitespaceElement>(elements[end]))
            ++end;
    } else {
        commaLoc = last_index_of<CommaElement>(elements, prefixLoc);
        begin = commaLoc == npos ? 0 : commaLoc;
    }
    FormattedJson::ElementList result;
    result.reserve(elements.size() - (end - begin));
    std::span<JsonElement const> original(elements);
    result.append_range(original.first(begin));
    result.append_range(original.subspan(end));
    return result;
}

std::expected<FormattedJson, StarException> FormattedJson::erase(String const& key) const {
    if (type() != Json::Type::Object)
        return std::unexpected(
            JsonException::
                format("Cannot call erase with key on FormattedJson type {}, must be Object type",
                       type_name()));

    std::optional<std::pair<ElementLocation, ElementLocation>> maybeEntry =
        objectEntryLocations_.maybe(key);
    if (!maybeEntry.has_value())
        return *this;

    return object_(without_value(elements_, maybeEntry->first, maybeEntry->second));
}

std::expected<FormattedJson, StarException>
FormattedJson::insert(std::size_t index, FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call insert with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index > arrayElementLocations_.size())
        return std::unexpected(
            JsonException::format("FormattedJson::insert({}) out of range", index));
    ElementLocation insertPosition =
        index < arrayElementLocations_.size() ? arrayElementLocations_[index] : elements_.size();
    auto inserted =
        insert_with_comma_and_formatting(elements_, insertPosition, true,
                                         std::array<JsonElement, 1>{ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return array_(std::move(*inserted), arrayElementLocations_.size() + 1);
}

std::expected<FormattedJson, StarException>
FormattedJson::append(FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::format("Cannot call append on FormattedJson type {}, must be Array type",
                                  type_name()));
    auto inserted =
        insert_with_comma_and_formatting(elements_, elements_.size(), true,
                                         std::array<JsonElement, 1>{ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return array_(std::move(*inserted), arrayElementLocations_.size() + 1);
}

std::expected<FormattedJson, StarException> FormattedJson::set(std::size_t index,
                                                               FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call set with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index >= arrayElementLocations_.size())
        return std::unexpected(JsonException::format("FormattedJson::set({}) out of range", index));
    return array_(with_replaced_value(elements_, arrayElementLocations_[index], value),
                  arrayElementLocations_.size());
}

std::expected<FormattedJson, StarException> FormattedJson::erase(std::size_t index) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call set with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index >= arrayElementLocations_.size())
        return std::unexpected(
            JsonException::format("FormattedJson::eraseIndex({}) out of range", index));
    auto loc = arrayElementLocations_[index];
    return array_(without_value(elements_, loc, loc), arrayElementLocations_.size() - 1);
}

std::expected<std::size_t, StarException> FormattedJson::size() const {
    return value_.size();
}

std::expected<bool, StarException> FormattedJson::contains(String const& key) const {
    return value_.contains(key);
}

Json::Type FormattedJson::type() const {
    return value_.type();
}

bool FormattedJson::is_type(Json::Type type) const {
    return value_.is_type(type);
}

String FormattedJson::type_name() const {
    return value_.type_name();
}

std::expected<String, StarException> FormattedJson::to_formatted_double() const {
    if (!is_type(Json::Type::Float))
        return std::unexpected(
            JsonException::format("Cannot call toFormattedDouble on Json type {}, must be Float",
                                  type_name()));
    if (formatting_.has_value())
        return *formatting_;
    return to_json().repr();
}

std::expected<String, StarException> FormattedJson::to_formatted_int() const {
    if (!is_type(Json::Type::Int))
        return std::unexpected(
            JsonException::format("Cannot call toFormattedInt on Json type {}, must be Int",
                                  type_name()));
    if (formatting_.has_value())
        return *formatting_;
    return to_json().repr();
}

std::expected<String, StarException> FormattedJson::repr() const {
    if (formatting_.has_value())
        return *formatting_;
    std::string result;
    JsonWriter<JsonUtf8StringOutputIterator, true> writer{JsonUtf8StringOutputIterator(result)};
    auto written = JsonStreamer<FormattedJson>::to_json_stream(*this, writer, false);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return String(std::move(result));
}

std::expected<String, StarException>
FormattedJson::repr_array(std::span<FormattedJson const> values) {
    std::string result;
    JsonWriter<JsonUtf8StringOutputIterator, true> writer{JsonUtf8StringOutputIterator(result)};
    if (auto begun = writer.begin_array(); !begun)
        return std::unexpected(std::move(begun.error()));
    bool first = true;
    for (auto const& value : values) {
        if (!first) {
            if (auto comma = writer.put_comma(); !comma)
                return std::unexpected(std::move(comma.error()));
        }
        if (auto written = JsonStreamer<FormattedJson>::to_json_stream(value, writer, false);
            !written)
            return std::unexpected(std::move(written.error()));
        first = false;
    }
    if (auto ended = writer.end_array(); !ended)
        return std::unexpected(std::move(ended.error()));
    return String(std::move(result));
}

std::expected<String, StarException> FormattedJson::print_json() const {
    if (type() != Json::Type::Object && type() != Json::Type::Array)
        return std::unexpected(JsonException("printJson called on non-top-level JSON type"));
    return repr();
}

FormattedJson::ElementList const& FormattedJson::elements() const {
    return elements_;
}

bool FormattedJson::operator==(FormattedJson const& v) const {
    return value_ == v.value_;
}

bool FormattedJson::operator!=(FormattedJson const& v) const {
    return !(*this == v);
}

std::expected<FormattedJson, StarException> FormattedJson::object_(ElementList elements) {
    return Builder::rebuild(true, std::move(elements));
}

std::expected<FormattedJson, StarException>
FormattedJson::array_(ElementList elements, std::optional<std::size_t> valueCount) {
    return Builder::rebuild(false, std::move(elements), valueCount);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_object_(String const& key, FormattedJson const& value,
                              ElementLocation loc) const {
    if (type() != Json::Type::Object)
        return std::unexpected(
            JsonException::
                format("Cannot call set with key on FormattedJson type {}, must be Object type",
                       type_name()));
    auto entry = objectEntryLocations_.maybe(key);
    if (entry)
        return object_(with_replaced_value(elements_, entry->second, value));
    auto inserted =
        insert_with_comma_and_formatting(elements_, loc, false,
                                         std::array<JsonElement, 3>{ObjectKeyElement{key},
                                                                    ColonElement{},
                                                                    ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return object_(std::move(*inserted));
}

std::expected<std::reference_wrapper<FormattedJson const>, StarException>
FormattedJson::get_formatted_json_(ElementLocation loc) const {
    if (loc >= elements_.size())
        return std::unexpected(JsonException("FormattedJson element location out of range"));
    if (!std::holds_alternative<ValueElement>(elements_[loc]))
        return std::unexpected(JsonException("Invalid FormattedJson value element"));
    auto const& value = std::get<ValueElement>(elements_[loc]).value;
    if (!value)
        return std::unexpected(JsonException("Invalid FormattedJson value element"));
    return std::cref(*value);
}

std::expected<void, StarException> FormattedJsonBuilderStream::begin_object() {
    push_(true);
    return {};
}

std::expected<void, StarException>
FormattedJsonBuilderStream::object_key(std::span<String::Char const> s) {
    auto key = String::create(std::u32string_view(s.data(), s.size()));
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto container = current_();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ObjectKeyElement{std::move(*key)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::object_key_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    auto container = current_();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ObjectKeyElement{String(s)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::end_object() {
    auto value = pop_();
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!stack_.empty())
        return stack_.back().append(ValueElement{std::move(*value)});
    root_ = std::move(*value);
    return {};
}

std::expected<void, StarException> FormattedJsonBuilderStream::begin_array() {
    push_(false);
    return {};
}

std::expected<void, StarException> FormattedJsonBuilderStream::end_array() {
    return end_object();
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_string(std::span<String::Char const> s) {
    auto text = String::create(std::u32string_view(s.data(), s.size()));
    if (!text)
        return std::unexpected(std::move(text.error()));
    return put_value_(Json(std::move(*text)));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_string_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    return put_value_(Json(String(s)));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_double(std::string_view s) {
    auto number = lexical_cast<double>(s);
    if (!number)
        return std::unexpected(
            JsonParserException("bad double", ExceptionDiagnostic(number.error())));
    return put_value_(Json(*number), String(s));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_integer(std::string_view s) {
    auto number = lexical_cast<long long>(s);
    if (!number)
        return std::unexpected(
            JsonParserException("bad integer", ExceptionDiagnostic(number.error())));
    return put_value_(Json(*number), String(s));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_boolean(bool b) {
    return put_value_(Json(b));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_null() {
    return put_value_(Json());
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_whitespace(std::span<String::Char const> s) {
    if (stack_.empty())
        return {};
    auto whitespace = String::create(std::u32string_view(s.data(), s.size()));
    if (!whitespace)
        return std::unexpected(std::move(whitespace.error()));
    return stack_.back().append(WhitespaceElement{std::move(*whitespace)});
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_whitespace_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (stack_.empty())
        return {};
    return stack_.back().append(WhitespaceElement{String(s)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_colon() {
    auto container = current_();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ColonElement{});
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_comma() {
    auto container = current_();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(CommaElement{});
}

std::expected<FormattedJson, StarException> FormattedJsonBuilderStream::take_top() {
    if (!root_ || !stack_.empty())
        return std::unexpected(JsonParsingException("Incomplete formatted JSON builder stream"));
    FormattedJson result = std::move(*root_);
    root_.reset();
    return result;
}

void FormattedJsonBuilderStream::push_(bool object) {
    stack_.emplace_back(object);
}

std::expected<FormattedJson, StarException> FormattedJsonBuilderStream::pop_() {
    if (stack_.empty())
        return std::unexpected(JsonParsingException("Missing formatted JSON builder container"));
    FormattedJson result = stack_.back().finish();
    stack_.pop_back();
    return result;
}

std::expected<std::reference_wrapper<FormattedJson::Builder>, StarException>
FormattedJsonBuilderStream::current_() {
    if (stack_.empty())
        return std::unexpected(JsonParsingException("Missing formatted JSON builder container"));
    return std::ref(stack_.back());
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_value_(Json value, std::optional<String> formatting) {
    FormattedJson formatted;
    formatted.value_ = std::move(value);
    if (formatting) {
        if constexpr (DEBUG_ENABLED) {
            auto parsed = Json::parse(*formatting);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            Star::star_assert_failed(*parsed == formatted.to_json());
        }
        formatted.formatting_ = std::move(*formatting);
    }
    if (!stack_.empty())
        return stack_.back().append(ValueElement{std::move(formatted)});
    root_ = std::move(formatted);
    return {};
}

std::expected<void, StarException>
JsonStreamer<FormattedJson>::to_json_stream(FormattedJson const& val, JsonStream& stream,
                                            bool sort) {
    bool object = val.is_type(Json::Type::Object);
    bool array = val.is_type(Json::Type::Array);
    if (!object && !array) {
        if (val.formatting_) {
            auto const& text = val.formatting_->utf8();
            return val.is_type(Json::Type::Float) ? stream.put_double(text)
                                                  : stream.put_integer(text);
        }
        return JsonStreamer<Json>::to_json_stream(val.to_json(), stream, sort);
    }
    auto begun = object ? stream.begin_object() : stream.begin_array();
    if (!begun)
        return std::unexpected(std::move(begun.error()));
    for (auto const& elem : val.elements()) {
        std::expected<void, StarException> written;
        if (std::holds_alternative<ObjectKeyElement>(elem)) {
            written = stream.object_key_utf8(std::get<ObjectKeyElement>(elem).key.utf8());
        } else if (std::holds_alternative<WhitespaceElement>(elem)) {
            written =
                stream.put_whitespace_utf8(std::get<WhitespaceElement>(elem).whitespace.utf8());
        } else if (std::holds_alternative<ColonElement>(elem)) {
            written = stream.put_colon();
        } else if (std::holds_alternative<CommaElement>(elem)) {
            written = stream.put_comma();
        } else {
            auto const& value = std::get<ValueElement>(elem).value;
            if (!value)
                return std::unexpected(JsonException("Invalid empty FormattedJson value element"));
            written = to_json_stream(*value, stream, sort);
        }
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    return object ? stream.end_object() : stream.end_array();
}

std::expected<void, StarException> write_text(TextBuffer& output, JsonElement const& elem) {
    if (std::holds_alternative<ValueElement>(elem)) {
        output.append("ValueElement{");
        auto const& value = std::get<ValueElement>(elem).value;
        if (value)
            std::format_to(std::back_inserter(output), "{}", static_cast<void const*>(value.get()));
        else
            output.push_back('0');
        output.push_back('}');
    } else if (std::holds_alternative<ObjectKeyElement>(elem)) {
        output.append("ObjectKeyElement{");
        append_text(output, std::get<ObjectKeyElement>(elem).key);
        output.push_back('}');
    } else if (std::holds_alternative<WhitespaceElement>(elem)) {
        output.append("WhitespaceElement{");
        append_text(output, std::get<WhitespaceElement>(elem).whitespace);
        output.push_back('}');
    } else if (std::holds_alternative<ColonElement>(elem)) {
        output.append("ColonElement{}");
    } else {
        output.append("CommaElement{}");
    }
    return {};
}

std::expected<void, StarException> write_text(TextBuffer& output, FormattedJson const& json) {
    auto text = json.repr();
    if (!text)
        return std::unexpected(std::move(text.error()));
    append_text(output, *text);
    return {};
}

}  // namespace Star
