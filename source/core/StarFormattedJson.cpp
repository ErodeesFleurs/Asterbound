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
        : m_object(object) {
        if (original) {
            m_result.m_value = original->get();
        } else if (object) {
            m_values.emplace(std::in_place_type<JsonObject>);
            std::get<JsonObject>(*m_values).reserve(values);
        } else {
            m_values.emplace(std::in_place_type<JsonArray>);
            std::get<JsonArray>(*m_values).reserve(values);
        }
        m_result.m_elements.reserve(tokens);
        if (object)
            m_result.m_object_entry_locations.reserve(values);
        else
            m_result.m_array_element_locations.reserve(values);
    }
    Builder(Builder&&) = default;
    Builder& operator=(Builder&&) = default;
    Builder(Builder const&) = delete;
    Builder& operator=(Builder const&) = delete;

    std::expected<void, StarException> append(JsonElement elem) {
        auto indexed = index(elem, m_result.m_elements.size());
        if (!indexed)
            return indexed;
        m_result.m_elements.push_back(std::move(elem));
        return {};
    }

    static std::expected<FormattedJson, StarException>
    rebuild(bool object, ElementList elements, std::optional<std::size_t> array_value_count = {}) {
        std::size_t values;
        if (!object && array_value_count)
            values = *array_value_count;
        else
            values = std::ranges::count_if(elements, [](JsonElement const& elem) {
                return std::holds_alternative<ValueElement>(elem);
            });
        Builder builder(object, values);
        builder.m_result.m_elements = std::move(elements);
        for (std::size_t loc = 0; loc < builder.m_result.m_elements.size(); ++loc) {
            auto indexed = builder.index(builder.m_result.m_elements[loc], loc);
            if (!indexed)
                return std::unexpected(std::move(indexed.error()));
        }
        return builder.finish();
    }

    FormattedJson finish() {
        if (m_values)
            m_result.m_value =
                std::visit([](auto& values) { return Json(std::move(values)); }, *m_values);
        return std::move(m_result);
    }
private:
    std::expected<void, StarException> index(JsonElement const& elem, ElementLocation loc) {
        if (!m_object && (std::holds_alternative<ColonElement>(elem) ||
                          std::holds_alternative<ObjectKeyElement>(elem)))
            return std::unexpected(JsonException("Invalid FormattedJson element in Json array"));
        if (std::holds_alternative<ObjectKeyElement>(elem)) {
            if (!m_object)
                return std::unexpected(
                    JsonException("Invalid FormattedJson object key outside object"));
            m_last_key = loc;
        } else if (std::holds_alternative<ValueElement>(elem)) {
            auto const& value = std::get<ValueElement>(elem).value;
            if (!value)
                return std::unexpected(JsonException("Invalid empty FormattedJson value element"));
            if (m_last_key) {
                if (!m_object || *m_last_key >= m_result.m_elements.size())
                    return std::unexpected(JsonException("Invalid FormattedJson object entry"));
                auto const& key_element = m_result.m_elements[*m_last_key];
                if (!std::holds_alternative<ObjectKeyElement>(key_element))
                    return std::unexpected(
                        JsonException("Invalid FormattedJson object key element"));
                auto const& key = std::get<ObjectKeyElement>(key_element).key;
                if (m_values)
                    std::get<JsonObject>(*m_values).insert_or_assign(key, value->to_json());
                m_result.m_object_entry_locations.insert_or_assign(key,
                                                                   std::pair{*m_last_key, loc});
                m_last_key.reset();
            } else {
                if (m_object)
                    return std::unexpected(JsonException("Invalid FormattedJson array entry"));
                if (m_values)
                    std::get<JsonArray>(*m_values).push_back(value->to_json());
                m_result.m_array_element_locations.push_back(loc);
            }
        }
        return {};
    }

    bool m_object;
    FormattedJson m_result;
    std::optional<std::variant<JsonArray, JsonObject>> m_values;
    std::optional<ElementLocation> m_last_key;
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
    void push(bool object);
    std::expected<FormattedJson, StarException> pop();
    std::expected<std::reference_wrapper<FormattedJson::Builder>, StarException> current();
    std::expected<void, StarException> put_value(Json value, std::optional<String> formatting = {});
    std::optional<FormattedJson> m_root;
    List<FormattedJson::Builder> m_stack;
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
    json.m_value = Json::of_type(type);
    return json;
}

FormattedJson::FormattedJson() = default;

FormattedJson::FormattedJson(FormattedJson&& other)
    : m_value(std::move(other.m_value)),
      m_elements(std::move(other.m_elements)),
      m_formatting(std::move(other.m_formatting)),
      m_object_entry_locations(
          (other.m_formatting.reset(), std::move(other.m_object_entry_locations))),
      m_array_element_locations(std::move(other.m_array_element_locations)) {}

FormattedJson& FormattedJson::operator=(FormattedJson&& other) {
    if (this != &other) {
        m_value = std::move(other.m_value);
        m_elements = std::move(other.m_elements);
        m_formatting = std::move(other.m_formatting);
        other.m_formatting.reset();
        m_object_entry_locations = std::move(other.m_object_entry_locations);
        m_array_element_locations = std::move(other.m_array_element_locations);
    }
    return *this;
}

std::expected<FormattedJson, StarException> FormattedJson::create(Json const& json) {
    auto create_value = [](auto&& self, Json const& value,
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
                auto number = value.to_double();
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
            result.m_value = value;
            return result;
        }
        auto append_value = [&](Builder& builder, Json const& child,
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
                added = append_value(builder, child, true);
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
                auto added = append_value(builder, child, first);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                first = false;
            }
            return builder.finish();
        }
    };
    return create_value(create_value, json, false);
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
    return m_value;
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
    auto entry = m_object_entry_locations.find_ref(key);
    if (!entry)
        return std::nullopt;
    return get_formatted_json(entry->get().second).transform([](auto child) {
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
    if (index >= m_array_element_locations.size())
        return std::nullopt;
    return get_formatted_json(m_array_element_locations[index]).transform([](auto child) {
        return std::optional{child};
    });
}

struct WhitespaceStyle {
    String before_key;
    String before_colon;
    String before_value;
    String before_comma;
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
                  FormattedJson::ElementLocation insert_loc, bool array) {
    WhitespaceStyle style;

    // Find a nearby value as a reference location to learn whitespace from.
    FormattedJson::ElementLocation value_loc = last_index_of<ValueElement>(elements, insert_loc);
    if (value_loc == npos)
        value_loc = index_of<ValueElement>(elements, insert_loc);

    if (value_loc == npos) {
        // This object/array is empty. Pre-key/value whitespace will be the total of
        // the whitespace already present, plus some guessed indentation if it
        // contained a newline.
        String before_value = concat_whitespace(elements, 0, elements.size());
        auto newline = before_value.find('\n');
        if (!newline)
            return std::unexpected(std::move(newline.error()));
        if (*newline != npos)
            before_value += "  ";
        if (array)
            return WhitespaceStyle{.before_key = "",
                                   .before_colon = "",
                                   .before_value = before_value,
                                   .before_comma = ""};
        return WhitespaceStyle{.before_key = before_value,
                               .before_colon = "",
                               .before_value = "",
                               .before_comma = ""};
    }

    FormattedJson::ElementLocation comma_loc = index_of<CommaElement>(elements, value_loc);
    if (comma_loc != npos) {
        style.before_comma = concat_whitespace(elements, value_loc + 1, comma_loc);
    }

    FormattedJson::ElementLocation colon_loc = last_index_of<ColonElement>(elements, value_loc);
    if constexpr (Star::debug_enabled) {
        Star::star_assert_failed(((colon_loc == npos) == array));
    }
    if (colon_loc != npos) {
        style.before_value = concat_whitespace(elements, colon_loc + 1, value_loc);

        FormattedJson::ElementLocation key_loc =
            last_index_of<ObjectKeyElement>(elements, colon_loc);
        if constexpr (Star::debug_enabled) {
            Star::star_assert_failed((key_loc != npos));
        }
        style.before_colon = concat_whitespace(elements, key_loc + 1, colon_loc);

        FormattedJson::ElementLocation prev_value_loc =
            last_index_of<ValueElement>(elements, key_loc);
        if (prev_value_loc == npos)
            prev_value_loc = 0;
        style.before_key = concat_whitespace(elements, prev_value_loc, key_loc);

    } else {
        FormattedJson::ElementLocation prev_value_loc =
            last_index_of<ValueElement>(elements, value_loc);
        if (prev_value_loc == npos)
            prev_value_loc = 0;
        style.before_value = concat_whitespace(elements, prev_value_loc, value_loc);
    }

    return style;
}

String& whitespace_before(WhitespaceStyle& style, JsonElement const& element) {
    if (std::holds_alternative<ValueElement>(element))
        return style.before_value;
    if (std::holds_alternative<ObjectKeyElement>(element))
        return style.before_key;
    if (std::holds_alternative<ColonElement>(element))
        return style.before_colon;
    return style.before_comma;
}

void append_with_whitespace(FormattedJson::ElementList& result, WhitespaceStyle& style,
                            JsonElement&& element) {
    auto& whitespace = whitespace_before(style, element);
    if (!whitespace.empty())
        result.push_back(WhitespaceElement{std::move(whitespace)});
    result.push_back(std::move(element));
}

template <std::size_t Count>
std::expected<FormattedJson::ElementList, StarException>
insert_with_comma_and_formatting(FormattedJson::ElementList const& source,
                                 FormattedJson::ElementLocation at, bool array,
                                 std::array<JsonElement, Count> elements) {
    // Resolve the original token boundary before constructing the replacement.
    at = last_index_of<ValueElement>(source, at);
    if (at == npos)
        at = 0;
    else
        at += 1;
    bool empty = last_index_of<ValueElement>(source, source.size()) == npos;
    bool append_comma = at == 0 && !empty;
    bool prepend_comma = !append_comma && !empty;
    auto style = detect_whitespace(source, at, array);
    if (!style)
        return std::unexpected(std::move(style.error()));

    auto inserted_count = elements.size();
    for (auto const& element : elements)
        inserted_count += !whitespace_before(*style, element).empty();
    if (!empty)
        inserted_count += 1 + !style->before_comma.empty();

    FormattedJson::ElementList result;
    result.reserve(source.size() + inserted_count);
    std::span<JsonElement const> original(source);
    result.append_range(original.first(at));
    // Each inserted token kind occurs once, so its inferred whitespace can be moved.
    if (prepend_comma)
        append_with_whitespace(result, *style, CommaElement{});
    for (auto& element : elements)
        append_with_whitespace(result, *style, std::move(element));
    if (append_comma)
        append_with_whitespace(result, *style, CommaElement{});
    result.append_range(original.subspan(at));
    return result;
}

std::expected<FormattedJson, StarException>
FormattedJson::prepend(String const& key, FormattedJson const& value) const {
    return insert_object(key, value, 0);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_before(String const& key, FormattedJson const& value,
                             String const& before_key) const {
    auto entry = m_object_entry_locations.find_ref(before_key);
    if (!entry)
        return std::unexpected(
            JsonException::format("Cannot insert before key \"{}\", which does not exist",
                                  before_key));
    return insert_object(key, value, entry->get().first);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_after(String const& key, FormattedJson const& value,
                            String const& after_key) const {
    auto entry = m_object_entry_locations.find_ref(after_key);
    if (!entry)
        return std::unexpected(
            JsonException::format("Cannot insert after key \"{}\", which does not exist",
                                  after_key));
    return insert_object(key, value, entry->get().second + 1);
}

std::expected<FormattedJson, StarException>
FormattedJson::append(String const& key, FormattedJson const& value) const {
    return insert_object(key, value, m_elements.size());
}

std::expected<FormattedJson, StarException> FormattedJson::set(String const& key,
                                                               FormattedJson const& value) const {
    return insert_object(key, value, m_elements.size());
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
                                                std::size_t prefix_loc, std::size_t value_loc) {
    // Calculate the complete interval in the original token coordinates. A
    // following comma owns subsequent whitespace; a final value owns its prefix.
    auto comma_loc = index_of<CommaElement>(elements, value_loc);
    std::size_t begin = prefix_loc;
    std::size_t end = value_loc + 1;
    if (comma_loc != npos) {
        end = comma_loc + 1;
        while (end < elements.size() && std::holds_alternative<WhitespaceElement>(elements[end]))
            ++end;
    } else {
        comma_loc = last_index_of<CommaElement>(elements, prefix_loc);
        begin = comma_loc == npos ? 0 : comma_loc;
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

    std::optional<std::pair<ElementLocation, ElementLocation>> maybe_entry =
        m_object_entry_locations.maybe(key);
    if (!maybe_entry.has_value())
        return *this;

    return object(without_value(m_elements, maybe_entry->first, maybe_entry->second));
}

std::expected<FormattedJson, StarException>
FormattedJson::insert(std::size_t index, FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call insert with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index > m_array_element_locations.size())
        return std::unexpected(
            JsonException::format("FormattedJson::insert({}) out of range", index));
    ElementLocation insert_position = index < m_array_element_locations.size()
                                          ? m_array_element_locations[index]
                                          : m_elements.size();
    auto inserted =
        insert_with_comma_and_formatting(m_elements, insert_position, true,
                                         std::array<JsonElement, 1>{ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return array(std::move(*inserted), m_array_element_locations.size() + 1);
}

std::expected<FormattedJson, StarException>
FormattedJson::append(FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::format("Cannot call append on FormattedJson type {}, must be Array type",
                                  type_name()));
    auto inserted =
        insert_with_comma_and_formatting(m_elements, m_elements.size(), true,
                                         std::array<JsonElement, 1>{ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return array(std::move(*inserted), m_array_element_locations.size() + 1);
}

std::expected<FormattedJson, StarException> FormattedJson::set(std::size_t index,
                                                               FormattedJson const& value) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call set with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index >= m_array_element_locations.size())
        return std::unexpected(JsonException::format("FormattedJson::set({}) out of range", index));
    return array(with_replaced_value(m_elements, m_array_element_locations[index], value),
                 m_array_element_locations.size());
}

std::expected<FormattedJson, StarException> FormattedJson::erase(std::size_t index) const {
    if (type() != Json::Type::Array)
        return std::unexpected(
            JsonException::
                format("Cannot call set with index on FormattedJson type {}, must be Array type",
                       type_name()));
    if (index >= m_array_element_locations.size())
        return std::unexpected(
            JsonException::format("FormattedJson::eraseIndex({}) out of range", index));
    auto loc = m_array_element_locations[index];
    return array(without_value(m_elements, loc, loc), m_array_element_locations.size() - 1);
}

std::expected<std::size_t, StarException> FormattedJson::size() const {
    return m_value.size();
}

std::expected<bool, StarException> FormattedJson::contains(String const& key) const {
    return m_value.contains(key);
}

Json::Type FormattedJson::type() const {
    return m_value.type();
}

bool FormattedJson::is_type(Json::Type type) const {
    return m_value.is_type(type);
}

String FormattedJson::type_name() const {
    return m_value.type_name();
}

std::expected<String, StarException> FormattedJson::to_formatted_double() const {
    if (!is_type(Json::Type::Float))
        return std::unexpected(
            JsonException::format("Cannot call toFormattedDouble on Json type {}, must be Float",
                                  type_name()));
    if (m_formatting.has_value())
        return *m_formatting;
    return to_json().repr();
}

std::expected<String, StarException> FormattedJson::to_formatted_int() const {
    if (!is_type(Json::Type::Int))
        return std::unexpected(
            JsonException::format("Cannot call toFormattedInt on Json type {}, must be Int",
                                  type_name()));
    if (m_formatting.has_value())
        return *m_formatting;
    return to_json().repr();
}

std::expected<String, StarException> FormattedJson::repr() const {
    if (m_formatting.has_value())
        return *m_formatting;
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
    return m_elements;
}

bool FormattedJson::operator==(FormattedJson const& v) const {
    return m_value == v.m_value;
}

bool FormattedJson::operator!=(FormattedJson const& v) const {
    return !(*this == v);
}

std::expected<FormattedJson, StarException> FormattedJson::object(ElementList elements) {
    return Builder::rebuild(true, std::move(elements));
}

std::expected<FormattedJson, StarException>
FormattedJson::array(ElementList elements, std::optional<std::size_t> value_count) {
    return Builder::rebuild(false, std::move(elements), value_count);
}

std::expected<FormattedJson, StarException>
FormattedJson::insert_object(String const& key, FormattedJson const& value,
                             ElementLocation loc) const {
    if (type() != Json::Type::Object)
        return std::unexpected(
            JsonException::
                format("Cannot call set with key on FormattedJson type {}, must be Object type",
                       type_name()));
    auto entry = m_object_entry_locations.maybe(key);
    if (entry)
        return object(with_replaced_value(m_elements, entry->second, value));
    auto inserted =
        insert_with_comma_and_formatting(m_elements, loc, false,
                                         std::array<JsonElement, 3>{ObjectKeyElement{key},
                                                                    ColonElement{},
                                                                    ValueElement{value}});
    if (!inserted)
        return std::unexpected(std::move(inserted.error()));
    return object(std::move(*inserted));
}

std::expected<std::reference_wrapper<FormattedJson const>, StarException>
FormattedJson::get_formatted_json(ElementLocation loc) const {
    if (loc >= m_elements.size())
        return std::unexpected(JsonException("FormattedJson element location out of range"));
    if (!std::holds_alternative<ValueElement>(m_elements[loc]))
        return std::unexpected(JsonException("Invalid FormattedJson value element"));
    auto const& value = std::get<ValueElement>(m_elements[loc]).value;
    if (!value)
        return std::unexpected(JsonException("Invalid FormattedJson value element"));
    return std::cref(*value);
}

std::expected<void, StarException> FormattedJsonBuilderStream::begin_object() {
    push(true);
    return {};
}

std::expected<void, StarException>
FormattedJsonBuilderStream::object_key(std::span<String::Char const> s) {
    auto key = String::create(std::u32string_view(s.data(), s.size()));
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto container = current();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ObjectKeyElement{std::move(*key)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::object_key_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    auto container = current();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ObjectKeyElement{String(s)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::end_object() {
    auto value = pop();
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!m_stack.empty())
        return m_stack.back().append(ValueElement{std::move(*value)});
    m_root = std::move(*value);
    return {};
}

std::expected<void, StarException> FormattedJsonBuilderStream::begin_array() {
    push(false);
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
    return put_value(Json(std::move(*text)));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_string_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    return put_value(Json(String(s)));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_double(std::string_view s) {
    auto number = lexical_cast<double>(s);
    if (!number)
        return std::unexpected(
            JsonParserException("bad double", ExceptionDiagnostic(number.error())));
    return put_value(Json(*number), String(s));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_integer(std::string_view s) {
    auto number = lexical_cast<long long>(s);
    if (!number)
        return std::unexpected(
            JsonParserException("bad integer", ExceptionDiagnostic(number.error())));
    return put_value(Json(*number), String(s));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_boolean(bool b) {
    return put_value(Json(b));
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_null() {
    return put_value(Json());
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_whitespace(std::span<String::Char const> s) {
    if (m_stack.empty())
        return {};
    auto whitespace = String::create(std::u32string_view(s.data(), s.size()));
    if (!whitespace)
        return std::unexpected(std::move(whitespace.error()));
    return m_stack.back().append(WhitespaceElement{std::move(*whitespace)});
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_whitespace_utf8(std::string_view s) {
    auto valid = utf8_length(s);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (m_stack.empty())
        return {};
    return m_stack.back().append(WhitespaceElement{String(s)});
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_colon() {
    auto container = current();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(ColonElement{});
}

std::expected<void, StarException> FormattedJsonBuilderStream::put_comma() {
    auto container = current();
    if (!container)
        return std::unexpected(std::move(container.error()));
    return container->get().append(CommaElement{});
}

std::expected<FormattedJson, StarException> FormattedJsonBuilderStream::take_top() {
    if (!m_root || !m_stack.empty())
        return std::unexpected(JsonParsingException("Incomplete formatted JSON builder stream"));
    FormattedJson result = std::move(*m_root);
    m_root.reset();
    return result;
}

void FormattedJsonBuilderStream::push(bool object) {
    m_stack.emplace_back(object);
}

std::expected<FormattedJson, StarException> FormattedJsonBuilderStream::pop() {
    if (m_stack.empty())
        return std::unexpected(JsonParsingException("Missing formatted JSON builder container"));
    FormattedJson result = m_stack.back().finish();
    m_stack.pop_back();
    return result;
}

std::expected<std::reference_wrapper<FormattedJson::Builder>, StarException>
FormattedJsonBuilderStream::current() {
    if (m_stack.empty())
        return std::unexpected(JsonParsingException("Missing formatted JSON builder container"));
    return std::ref(m_stack.back());
}

std::expected<void, StarException>
FormattedJsonBuilderStream::put_value(Json value, std::optional<String> formatting) {
    FormattedJson formatted;
    formatted.m_value = std::move(value);
    if (formatting) {
        if constexpr (debug_enabled) {
            auto parsed = Json::parse(*formatting);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            Star::star_assert_failed(*parsed == formatted.to_json());
        }
        formatted.m_formatting = std::move(*formatting);
    }
    if (!m_stack.empty())
        return m_stack.back().append(ValueElement{std::move(formatted)});
    m_root = std::move(formatted);
    return {};
}

std::expected<void, StarException>
JsonStreamer<FormattedJson>::to_json_stream(FormattedJson const& val, JsonStream& stream,
                                            bool sort) {
    bool object = val.is_type(Json::Type::Object);
    bool array = val.is_type(Json::Type::Array);
    if (!object && !array) {
        if (val.m_formatting) {
            auto const& text = val.m_formatting->utf8();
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
