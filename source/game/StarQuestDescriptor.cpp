import std;
import star.list;
import star.game_types;
import star.bi_map;
import star.json;
import star.json_extra;
import star.data_stream;
import star.data_stream_extra;
import star.string;
import star.format;
import star.random;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.root;
import star.versioning_database;

namespace Star {
namespace {

using VersioningDatabaseRef = std::reference_wrapper<VersioningDatabase const>;

struct DiskArcTrace {
    List<std::size_t>& default_seed_indices;
    bool& migration_used;
    std::size_t next_index = 0;
};

// A raw codec needs no Root service. A disk codec pins one database generation
// for the nested records, but parameter-only payloads may not contain any items.
class QuestCodec {
public:
    QuestCodec() = default;
    explicit QuestCodec(Root& root) : m_disk_root(std::ref(root)) {}
    QuestCodec(Root& root, DiskArcTrace trace) : m_disk_root(std::ref(root)), m_arc_trace(trace) {}

    bool is_disk() const {
        return m_disk_root.has_value();
    }

    void record_seed(bool defaulted) {
        if (m_arc_trace) {
            if (defaulted)
                m_arc_trace->default_seed_indices.push_back(m_arc_trace->next_index);
            ++m_arc_trace->next_index;
        }
    }

    std::optional<std::reference_wrapper<bool>> migration_used() const {
        if (m_arc_trace)
            return std::ref(m_arc_trace->migration_used);
        return std::nullopt;
    }

    std::expected<VersioningDatabaseRef, StarException> versioning_database() {
        if (!m_database) {
            auto database = m_disk_root->get().versioningDatabase();
            if (!database)
                return std::unexpected(std::move(database.error()));
            m_database = std::move(*database);
        }
        return std::cref(*m_database);
    }

    std::expected<std::optional<VersioningDatabaseRef>, StarException> item_versioning() {
        if (!is_disk())
            return std::nullopt;
        auto database = versioning_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        return std::optional(*database);
    }
private:
    std::optional<std::reference_wrapper<Root>> m_disk_root;
    std::shared_ptr<VersioningDatabase const> m_database;
    std::optional<DiskArcTrace> m_arc_trace;
};

std::expected<Json, StarException> read_versioned(VersioningDatabase const& database,
                                                  String const& identifier, Json const& spec,
                                                  QuestCodec const& codec) {
    auto versioned = VersionedJson::fromJson(spec);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return database.loadVersionedJson(*versioned, identifier, std::nullopt, codec.migration_used());
}

std::expected<Json, StarException> read_versioned(QuestCodec& codec, String const& identifier,
                                                  Json const& spec) {
    auto database = codec.versioning_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    return read_versioned(database->get(), identifier, spec, codec);
}

template <typename Value, typename Encoder>
requires std::same_as<std::invoke_result_t<Encoder, Value const&, QuestCodec&>,
                      std::expected<Json, StarException>>
std::expected<Json, StarException> write_record(QuestCodec& codec, std::string_view identifier,
                                                Value const& value, Encoder&& encode) {
    if (!codec.is_disk())
        return std::invoke(std::forward<Encoder>(encode), value, codec);
    auto database = codec.versioning_database();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto content = std::invoke(std::forward<Encoder>(encode), value, codec);
    if (!content)
        return std::unexpected(std::move(content.error()));
    auto versioned = database->get().makeCurrentVersionedJson(String(identifier), *content);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->toJson();
}

std::expected<QuestParamDetail, StarException> read_param_detail(Json const& json,
                                                                 QuestCodec& codec) {
    auto type = json.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type == "item" || *type == "itemList") {
        auto versioning = codec.item_versioning();
        if (!versioning)
            return std::unexpected(std::move(versioning.error()));
        auto read_item = [&database = *versioning, &codec](Json const& spec) {
            if (!database)
                return ItemDescriptor::create(spec);
            return read_versioned(database->get(), "Item", spec, codec)
                .and_then([](Json const& content) { return ItemDescriptor::create(content); });
        };
        if (*type == "item") {
            auto spec = json.get("item");
            if (!spec)
                return std::unexpected(std::move(spec.error()));
            auto item = read_item(*spec);
            if (!item)
                return std::unexpected(std::move(item.error()));
            return QuestParamDetail(
                QuestItem{std::move(*item).name(), std::move(*item).parameters()});
        }

        auto specs = json.get("items");
        if (!specs)
            return std::unexpected(std::move(specs.error()));
        auto items = json_to_list<ItemDescriptor>(*specs, read_item);
        if (!items)
            return std::unexpected(std::move(items.error()));
        return QuestParamDetail(std::in_place_type<QuestItemList>, std::move(*items));
    } else if (*type == "itemTag") {
        auto tag = json.get_string("tag");
        if (!tag)
            return std::unexpected(std::move(tag.error()));
        return QuestParamDetail(std::in_place_type<QuestItemTag>, std::move(*tag));
    } else if (*type == "entity") {
        auto id = json.opt_string("uniqueId");
        if (!id)
            return std::unexpected(std::move(id.error()));
        auto species = json.opt_string("species");
        if (!species)
            return std::unexpected(std::move(species.error()));
        auto name = json.opt_string("gender");
        if (!name)
            return std::unexpected(std::move(name.error()));
        std::optional<Gender> gender;
        if (*name) {
            auto value = enum_value<gender_names>(**name);
            if (!value)
                return std::unexpected(std::move(value.error()));
            gender = *value;
        }
        return QuestParamDetail(QuestEntity{std::move(*id), std::move(*species), gender});
    } else if (*type == "location") {
        auto id = json.opt_string("uniqueId");
        if (!id)
            return std::unexpected(std::move(id.error()));
        auto region_json = json.get("region");
        if (!region_json)
            return std::unexpected(std::move(region_json.error()));
        auto region = json_to_rectf(*region_json);
        if (!region)
            return std::unexpected(std::move(region.error()));
        return QuestParamDetail(QuestLocation{std::move(*id), *region});
    } else if (*type == "monsterType") {
        auto name = json.get_string("typeName");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parameters = json.get_object("parameters", {});
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        return QuestParamDetail(QuestMonsterType{std::move(*name), std::move(*parameters)});
    } else if (*type == "npcType") {
        auto species = json.get_string("species");
        if (!species)
            return std::unexpected(std::move(species.error()));
        auto name = json.get_string("typeName");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parameters = json.get_object("parameters", {});
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto seed = json.opt_uint("seed");
        if (!seed)
            return std::unexpected(std::move(seed.error()));
        return QuestParamDetail(
            QuestNpcType{std::move(*species), std::move(*name), std::move(*parameters), *seed});
    } else if (*type == "coordinate") {
        auto spec = json.get("coordinate");
        if (!spec)
            return std::unexpected(std::move(spec.error()));
        auto coordinate = CelestialCoordinate::create(*spec);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return QuestParamDetail(QuestCoordinate{std::move(*coordinate)});
    } else if (*type == "json") {
        return QuestParamDetail(json);
    } else if (*type == "noDetail") {
        return QuestParamDetail();
    }
    return std::unexpected(StarException::format("Invalid QuestParam type {}", *type));
}

std::expected<QuestParam, StarException> read_param(Json const& json, QuestCodec& codec) {
    auto detail = read_param_detail(json, codec);
    if (!detail)
        return std::unexpected(std::move(detail.error()));
    auto name = json.opt_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto portrait = json.opt("portrait");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto indicator = json.opt_string("indicator");
    if (!indicator)
        return std::unexpected(std::move(indicator.error()));
    return QuestParam{std::move(*detail), std::move(*name), std::move(*portrait),
                      std::move(*indicator)};
}

std::expected<JsonObject, StarException> write_param_detail(QuestParamDetail const& detail,
                                                            QuestCodec& codec) {
    if (std::holds_alternative<QuestItem>(detail) ||
        std::holds_alternative<QuestItemList>(detail)) {
        auto versioning = codec.item_versioning();
        if (!versioning)
            return std::unexpected(std::move(versioning.error()));
        auto write_item = [&database = *versioning](
                              ItemDescriptor const& item) -> std::expected<Json, StarException> {
            if (database)
                return item.disk_store(database->get());
            return item.to_json();
        };
        if (std::holds_alternative<QuestItem>(detail)) {
            auto descriptor = std::get<QuestItem>(detail).descriptor();
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto item = write_item(*descriptor);
            if (!item)
                return std::unexpected(std::move(item.error()));
            JsonObject fields{{"type", "item"}};
            fields.set("item", std::move(*item));
            return fields;
        }

        auto items = json_from_list<ItemDescriptor>(std::get<QuestItemList>(detail), write_item);
        if (!items)
            return std::unexpected(std::move(items.error()));
        JsonObject fields{{"type", "itemList"}};
        fields.set("items", std::move(*items));
        return fields;
    } else if (std::holds_alternative<QuestItemTag>(detail)) {
        return JsonObject{{"type", "itemTag"}, {"tag", std::get<QuestItemTag>(detail)}};
    } else if (std::holds_alternative<QuestEntity>(detail)) {
        auto const& entity = std::get<QuestEntity>(detail);
        Json gender;
        if (entity.gender) {
            auto name = enum_name<gender_names>(*entity.gender);
            if (!name)
                return std::unexpected(std::move(name.error()));
            gender = String(*name);
        }
        return JsonObject{{"type", "entity"},
                          {"uniqueId", json_from_optional(entity.unique_id)},
                          {"species", json_from_optional(entity.species)},
                          {"gender", std::move(gender)}};
    } else if (std::holds_alternative<QuestLocation>(detail)) {
        auto const& location = std::get<QuestLocation>(detail);
        return JsonObject{{"type", "location"},
                          {"uniqueId", json_from_optional(location.unique_id)},
                          {"region", json_from_rectf(location.region)}};
    } else if (std::holds_alternative<QuestMonsterType>(detail)) {
        auto const& monster = std::get<QuestMonsterType>(detail);
        return JsonObject{{"type", "monsterType"},
                          {"typeName", monster.type_name},
                          {"parameters", monster.parameters}};
    } else if (std::holds_alternative<QuestNpcType>(detail)) {
        auto const& npc = std::get<QuestNpcType>(detail);
        return JsonObject{{"type", "npcType"},
                          {"species", npc.species},
                          {"typeName", npc.type_name},
                          {"parameters", npc.parameters},
                          {"seed", json_from_optional(npc.seed)}};
    } else if (std::holds_alternative<QuestCoordinate>(detail)) {
        return JsonObject{{"type", "coordinate"},
                          {"coordinate", std::get<QuestCoordinate>(detail).coordinate.to_json()}};
    } else if (std::holds_alternative<QuestJson>(detail)) {
        auto fields = std::get<QuestJson>(detail).to_object();
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        fields->set("type", "json");
        return fields;
    }
    return JsonObject{{"type", "noDetail"}};
}

std::expected<Json, StarException> write_param(QuestParam const& param, QuestCodec& codec) {
    auto fields = write_param_detail(param.detail, codec);
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    fields->set("name", json_from_optional(param.name));
    fields->set("portrait", json_from_optional(param.portrait));
    fields->set("indicator", json_from_optional(param.indicator));
    return Json(std::move(*fields));
}

std::expected<StringMap<QuestParam>, StarException> read_params(Json const& json,
                                                                QuestCodec& codec) {
    return json_to_map_v<StringMap<QuestParam>>(json, [&codec](Json const& param) {
        return read_param(param, codec);
    });
}

std::expected<Json, StarException> write_params(StringMap<QuestParam> const& parameters,
                                                QuestCodec& codec) {
    return json_from_map_v(parameters,
                           [&codec](QuestParam const& param) { return write_param(param, codec); });
}

std::expected<QuestDescriptor, StarException> read_quest_fields(Root& root, Json const& json,
                                                                QuestCodec& codec) {
    auto id = json.get_string("questId");
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto template_id = json.get_string("templateId");
    if (!template_id)
        return std::unexpected(std::move(template_id.error()));
    auto params = json.get("parameters");
    if (!params)
        return std::unexpected(std::move(params.error()));
    auto parameters = read_params(*params, codec);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    // An explicit seed still consumes the legacy default draw.
    auto default_seed = root.random().next_u64();
    auto seed = json.opt_uint("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    codec.record_seed(!seed->has_value());
    return QuestDescriptor{std::move(*id), std::move(*template_id), std::move(*parameters),
                           seed->value_or(default_seed)};
}

std::expected<QuestDescriptor, StarException> read_quest(Root& root, Json const& spec,
                                                         QuestCodec& codec) {
    if (codec.is_disk()) {
        auto json = read_versioned(codec, "QuestDescriptor", spec);
        if (!json)
            return std::unexpected(std::move(json.error()));
        return read_quest_fields(root, *json, codec);
    }
    if (spec.is_type(Json::Type::String)) {
        auto name = spec.to_string();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return QuestDescriptor{*name, std::move(*name), {}, root.random().next_u64()};
    }
    return read_quest_fields(root, spec, codec);
}

std::expected<Json, StarException> write_quest_fields(QuestDescriptor const& quest,
                                                      QuestCodec& codec) {
    auto params = write_params(quest.parameters, codec);
    if (!params)
        return std::unexpected(std::move(params.error()));
    JsonObject fields{{"questId", quest.quest_id}, {"templateId", quest.template_id}};
    fields.set("parameters", std::move(*params));
    fields.set("seed", quest.seed);
    return Json(std::move(fields));
}

std::expected<QuestArcDescriptor, StarException>
read_arc_fields(Root& root, Json const& json, Json const& entries, QuestCodec& codec) {
    auto quests = json_to_list<QuestDescriptor>(entries, [&root, &codec](Json const& entry) {
        return read_quest(root, entry, codec);
    });
    if (!quests)
        return std::unexpected(std::move(quests.error()));
    auto id = json.opt_string("stagehandUniqueId");
    if (!id)
        return std::unexpected(std::move(id.error()));
    return QuestArcDescriptor{std::move(*quests), std::move(*id)};
}

std::expected<QuestArcDescriptor, StarException> read_disk_arc(Root& root, Json const& spec,
                                                               QuestCodec& codec) {
    auto json = read_versioned(codec, "QuestArcDescriptor", spec);
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto entries = json->get("quests");
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    return read_arc_fields(root, *json, *entries, codec);
}

std::expected<Json, StarException> write_arc_fields(QuestArcDescriptor const& arc,
                                                    QuestCodec& codec) {
    auto quests = json_from_list(arc.quests, [&codec](QuestDescriptor const& quest) {
        return write_record(codec, "QuestDescriptor", quest, write_quest_fields);
    });
    if (!quests)
        return std::unexpected(std::move(quests.error()));
    JsonObject fields;
    fields.set("quests", std::move(*quests));
    fields.set("stagehandUniqueId", json_from_optional(arc.stagehand_unique_id));
    return Json(std::move(fields));
}

}  // namespace

std::expected<ItemDescriptor, StarException> QuestItem::descriptor() const {
    return ItemDescriptor::create(item_name, 1, parameters);
}

std::expected<QuestParam, StarException> QuestParam::from_json(Json const& json) {
    QuestCodec codec;
    return read_param(json, codec);
}

std::expected<QuestParam, StarException> QuestParam::disk_load(Root& root, Json const& json) {
    QuestCodec codec(root);
    return read_param(json, codec);
}

std::expected<Json, StarException> QuestParam::to_json() const {
    QuestCodec codec;
    return write_param(*this, codec);
}

std::expected<Json, StarException> QuestParam::disk_store(Root& root) const {
    QuestCodec codec(root);
    return write_param(*this, codec);
}

std::expected<QuestDescriptor, StarException> QuestDescriptor::from_json(Root& root,
                                                                         Json const& json) {
    QuestCodec codec;
    return read_quest(root, json, codec);
}

std::expected<QuestDescriptor, StarException> QuestDescriptor::disk_load(Root& root,
                                                                         Json const& spec) {
    QuestCodec codec(root);
    return read_quest(root, spec, codec);
}

std::expected<Json, StarException> QuestDescriptor::to_json() const {
    QuestCodec codec;
    return write_quest_fields(*this, codec);
}

std::expected<Json, StarException> QuestDescriptor::disk_store(Root& root) const {
    QuestCodec codec(root);
    return write_record(codec, "QuestDescriptor", *this, write_quest_fields);
}

std::expected<QuestArcDescriptor, StarException> QuestArcDescriptor::from_json(Root& root,
                                                                               Json const& json) {
    QuestCodec codec;
    if (json.is_type(Json::Type::Object)) {
        auto entries = json.find("quests");
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        if (*entries)
            return read_arc_fields(root, json, (*entries)->get(), codec);
    }
    auto quest = read_quest(root, json, codec);
    if (!quest)
        return std::unexpected(std::move(quest.error()));
    QuestArcDescriptor arc;
    arc.quests.push_back(std::move(*quest));
    return arc;
}

std::expected<QuestArcDescriptor, StarException> QuestArcDescriptor::disk_load(Root& root,
                                                                               Json const& spec) {
    QuestCodec codec(root);
    return read_disk_arc(root, spec, codec);
}

std::expected<QuestArcDescriptor, StarException>
QuestArcDescriptor::disk_load(Root& root, Json const& spec, List<std::size_t>& default_seed_indices,
                              bool& migration_used) {
    QuestCodec codec(root, DiskArcTrace{default_seed_indices, migration_used});
    return read_disk_arc(root, spec, codec);
}

std::expected<Json, StarException> QuestArcDescriptor::to_json() const {
    QuestCodec codec;
    return write_arc_fields(*this, codec);
}

std::expected<Json, StarException> QuestArcDescriptor::disk_store(Root& root) const {
    QuestCodec codec(root);
    return write_record(codec, "QuestArcDescriptor", *this, write_arc_fields);
}

std::expected<StringMap<QuestParam>, StarException> quest_params_from_json(Json const& json) {
    QuestCodec codec;
    return read_params(json, codec);
}

std::expected<StringMap<QuestParam>, StarException> quest_params_disk_load(Root& root,
                                                                           Json const& json) {
    QuestCodec codec(root);
    return read_params(json, codec);
}

std::expected<Json, StarException> quest_params_to_json(StringMap<QuestParam> const& parameters) {
    QuestCodec codec;
    return write_params(parameters, codec);
}

std::expected<Json, StarException>
quest_params_disk_store(Root& root, StringMap<QuestParam> const& parameters) {
    QuestCodec codec(root);
    return write_params(parameters, codec);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestItem& item) {
    return ds >> item.item_name >> item.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            QuestItem const& item) {
    return ds << item.item_name << item.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestEntity& entity) {
    return ds >> entity.unique_id >> entity.species >> entity.gender;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestEntity const& entity) {
    return ds << entity.unique_id << entity.species << entity.gender;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestLocation& location) {
    return ds >> location.unique_id >> location.region;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestLocation const& location) {
    return ds << location.unique_id << location.region;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestMonsterType& monster) {
    return ds >> monster.type_name >> monster.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestMonsterType const& monster) {
    return ds << monster.type_name << monster.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestNpcType& npc) {
    return ds >> npc.species >> npc.type_name >> npc.parameters >> npc.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestNpcType const& npc) {
    return ds << npc.species << npc.type_name << npc.parameters << npc.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestCoordinate& coordinate) {
    return ds >> coordinate.coordinate;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestCoordinate const& coordinate) {
    return ds << coordinate.coordinate;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestParam& param) {
    return ds >> param.detail >> param.name >> param.portrait >> param.indicator;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestParam const& param) {
    return ds << param.detail << param.name << param.portrait << param.indicator;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestDescriptor& quest) {
    return ds >> quest.quest_id >> quest.template_id >> quest.parameters >> quest.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestDescriptor const& quest) {
    return ds << quest.quest_id << quest.template_id << quest.parameters << quest.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestArcDescriptor& arc) {
    return ds >> arc.quests >> arc.stagehand_unique_id;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestArcDescriptor const& arc) {
    return ds << arc.quests << arc.stagehand_unique_id;
}
}  // namespace Star
