import star.hash;
import star.text_formatter;
import star.json;
import star.data_stream;
import star.string;
import std;
import star.format;

import star.item_descriptor;
import star.item;

import star.versioning_database;

namespace Star {

namespace {

Json const& empty_parameters() {
    static Json const empty = JsonObject{};
    return empty;
}

StarException invalid_parameters(Json const& value) {
    return JsonException::format("Improper conversion to JsonObject from {}", value.type_name());
}

}  // namespace

ItemDescriptor::ItemDescriptor() : count_(0), parameters_(empty_parameters()) {}

std::expected<ItemDescriptor, StarException>
ItemDescriptor::create(String name, std::uint64_t count, Json parameters) {
    if (parameters.is_null())
        parameters = empty_parameters();
    if (!parameters.is_type(Json::Type::Object))
        return std::unexpected(
            StarException("Item parameters not map in ItemDescriptor constructor"));
    return ItemDescriptor(std::move(name), count, std::move(parameters));
}

std::expected<ItemDescriptor, StarException> ItemDescriptor::create(Json const& spec) {
    if (spec.type() == Json::Type::Array) {
        auto name = spec.get<String>(0);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto count = spec.get<std::int64_t>(1, 1);
        if (!count)
            return std::unexpected(std::move(count.error()));
        auto parameters = spec.find(2);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto const& value = *parameters ? (**parameters).get() : empty_parameters();
        if (!value.is_type(Json::Type::Object))
            return std::unexpected(invalid_parameters(value));
        return ItemDescriptor(std::move(*name), *count, value);
    }
    if (spec.type() == Json::Type::Object) {
        auto object = spec.object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        auto const& entries = **object;
        auto key = entries.find_ref("name");
        if (!key)
            key = entries.find_ref("item");
        if (!key)
            return std::unexpected(StarException("Item name missing."));
        auto name = key->get().as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto count = spec.get<std::int64_t>("count", 1);
        if (!count)
            return std::unexpected(std::move(count.error()));
        // Validate legacy data even when parameters replaces it. Named nulls use the fallback.
        auto data = entries.find_ref("data");
        if (data && !data->get().is_null() && !data->get().is_type(Json::Type::Object))
            return std::unexpected(invalid_parameters(data->get()));
        auto parameters = entries.find_ref("parameters");
        if (!parameters || parameters->get().is_null())
            parameters = data;
        if (!parameters || parameters->get().is_null())
            return ItemDescriptor(std::move(*name), *count, empty_parameters());
        if (!parameters->get().is_type(Json::Type::Object))
            return std::unexpected(invalid_parameters(parameters->get()));
        return ItemDescriptor(std::move(*name), *count, parameters->get());
    }
    if (spec.type() == Json::Type::String) {
        auto name = spec.as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return ItemDescriptor(std::move(*name), 1, empty_parameters());
    }
    if (spec.is_null())
        return ItemDescriptor();
    return std::unexpected(
        ItemException("ItemDescriptor spec variant not list, map, string, or null"));
}

std::expected<ItemDescriptor, StarException>
ItemDescriptor::load_store(VersioningDatabase const& versioningDatabase, Json const& spec) {
    auto versioned = VersionedJson::from_json(spec);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    auto content = versioningDatabase.load_versioned_json(*versioned, "Item");
    if (!content)
        return std::unexpected(std::move(content.error()));
    return create(*content);
}

String const& ItemDescriptor::name() const& {
    return name_;
}

String ItemDescriptor::name() && {
    return std::move(name_);
}

std::uint64_t ItemDescriptor::count() const {
    return count_;
}

Json const& ItemDescriptor::parameters() const& {
    return parameters_;
}

Json ItemDescriptor::parameters() && {
    return std::move(parameters_);
}

ItemDescriptor ItemDescriptor::singular() const {
    return with_count(1);
}

ItemDescriptor ItemDescriptor::with_count(std::uint64_t count) const& {
    return ItemDescriptor(name_, count, parameters_);
}

ItemDescriptor ItemDescriptor::with_count(std::uint64_t count) && {
    return ItemDescriptor(std::move(name_), count, std::move(parameters_));
}

std::expected<ItemDescriptor, StarException>
ItemDescriptor::apply_parameters(JsonObject const& overrides) const {
    if (overrides.empty() && parameters_.is_type(Json::Type::Object))
        return *this;
    auto merged = parameters_.as<JsonObject>();
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    for (auto const& [key, value] : overrides)
        (*merged)[key] = value;
    return ItemDescriptor(name_, count_, std::move(*merged));
}

bool ItemDescriptor::is_null() const {
    return name_.empty();
}

ItemDescriptor::operator bool() const {
    return !is_null();
}

bool ItemDescriptor::is_empty() const {
    return name_.empty() || count_ == 0;
}

bool ItemDescriptor::matches(ItemDescriptor const& other, bool exactMatch) const {
    return name_ == other.name_ && (!exactMatch || parameters_ == other.parameters_);
}

bool ItemDescriptor::matches(Item const& other, bool exactMatch) const {
    return other.matches(*this, exactMatch);
}

Json ItemDescriptor::fields_() const {
    return JsonObject{{"name", name_}, {"count", count_}, {"parameters", parameters_}};
}

std::expected<Json, StarException>
ItemDescriptor::disk_store(VersioningDatabase const& versioningDatabase) const {
    auto versioned = versioningDatabase.make_current_versioned_json("Item", fields_());
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->to_json();
}

Json ItemDescriptor::to_json() const {
    return is_null() ? Json() : fields_();
}

ItemDescriptor::ItemDescriptor(String name, std::uint64_t count, Json parameters)
    : name_(std::move(name)),
      count_(count),
      parameters_(std::move(parameters)) {}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ItemDescriptor& descriptor) {
    auto name = ds.read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto count = ds.read_vlq_u();
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto parameters = ds.read<Json>();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    // A fresh legacy descriptor decoded a wire null as empty parameters.
    descriptor =
        ItemDescriptor(std::move(*name), *count,
                       parameters->is_null() ? empty_parameters() : std::move(*parameters));
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ItemDescriptor const& descriptor) {
    auto name = ds.write(descriptor.name());
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto count = ds.write_vlq_u(descriptor.count());
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto parameters = ds.write(descriptor.parameters());
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return std::ref(ds);
}

std::expected<void, StarException> write_text(TextBuffer& output,
                                              ItemDescriptor const& descriptor) {
    auto parameters = descriptor.parameters().repr();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    output.push_back('[');
    append_text(output, descriptor.name());
    output.append(", ");
    append_text(output, descriptor.count());
    output.append(", ");
    append_text(output, *parameters);
    output.push_back(']');
    return {};
}

std::size_t ValueHash<ItemDescriptor>::operator()(ItemDescriptor const& v) const {
    return hash_of(v.name(), v.count(), v.parameters());
}

}  // namespace Star
