import std;
import star.list;
import star.game_types;
import star.bi_map;
import star.json;
import star.json_codec;
import star.json_schema;
import star.rect;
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
    List<std::size_t>& defaultSeedIndices;
    bool& migrationUsed;
    std::size_t nextIndex = 0;
};

// A raw codec needs no Root service. A disk codec pins one database generation
// for the nested records, but parameter-only payloads may not contain any items.
class QuestCodec {
public:
    QuestCodec() = default;
    explicit QuestCodec(Root& root) : diskRoot_(std::ref(root)) {}
    QuestCodec(Root& root, DiskArcTrace trace) : diskRoot_(std::ref(root)), arcTrace_(trace) {}

    bool is_disk() const noexcept {
        return diskRoot_.has_value();
    }

    void record_seed(bool defaulted) {
        if (arcTrace_) {
            if (defaulted)
                arcTrace_->defaultSeedIndices.push_back(arcTrace_->nextIndex);
            ++arcTrace_->nextIndex;
        }
    }

    std::optional<std::reference_wrapper<bool>> migration_used() const {
        if (arcTrace_)
            return std::ref(arcTrace_->migrationUsed);
        return std::nullopt;
    }

    std::expected<VersioningDatabaseRef, StarException> versioning_database() {
        if (!database_) {
            auto database = diskRoot_->get().content().get<VersioningDatabase>();
            if (!database)
                return std::unexpected(std::move(database.error()));
            database_ = std::move(*database);
        }
        return std::cref(*database_);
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
    std::optional<std::reference_wrapper<Root>> diskRoot_;
    std::shared_ptr<VersioningDatabase const> database_;
    std::optional<DiskArcTrace> arcTrace_;
};

std::expected<Json, StarException> read_versioned(VersioningDatabase const& database,
                                                  String const& identifier, Json const& spec,
                                                  QuestCodec const& codec) {
    auto versioned = VersionedJson::from_json(spec);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return database.load_versioned_json(*versioned, identifier, std::nullopt,
                                        codec.migration_used());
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
    auto versioned = database->get().make_current_versioned_json(String(identifier), *content);
    if (!versioned)
        return std::unexpected(std::move(versioned.error()));
    return versioned->to_json();
}

constexpr auto ENTITY = json_schema(json_fields::optional("uniqueId", &QuestEntity::uniqueId),
                                    json_fields::optional("species", &QuestEntity::species),
                                    json_fields::optional("gender", &QuestEntity::gender,
                                                          json_fields::enum_codec<GENDER_NAMES>()));
constexpr auto LOCATION = json_schema(json_fields::optional("uniqueId", &QuestLocation::uniqueId),
                                      json_fields::required("region", &QuestLocation::region));
constexpr auto MONSTER_TYPE =
    json_schema(json_fields::required("typeName", &QuestMonsterType::typeName),
                json_fields::defaulted("parameters", &QuestMonsterType::parameters));
constexpr auto NPC_TYPE =
    json_schema(json_fields::required("species", &QuestNpcType::species),
                json_fields::required("typeName", &QuestNpcType::typeName),
                json_fields::defaulted("parameters", &QuestNpcType::parameters),
                json_fields::optional("seed", &QuestNpcType::seed));
constexpr auto PARAM = json_schema(json_fields::optional("name", &QuestParam::name),
                                   json_fields::optional("portrait", &QuestParam::portrait),
                                   json_fields::optional("indicator", &QuestParam::indicator));
constexpr auto QUEST_IDS =
    json_schema(json_fields::required("questId", &QuestDescriptor::questId),
                json_fields::required("templateId", &QuestDescriptor::templateId));
constexpr auto ARC =
    json_schema(json_fields::optional("stagehandUniqueId", &QuestArcDescriptor::stagehandUniqueId));

template <typename T>
std::expected<QuestParamDetail, StarException> read_detail(Json const& json, auto const& schema) {
    QuestParamDetail detail(std::in_place_type<T>);
    if (auto read = schema.read_into(json, std::get<T>(detail)); !read)
        return std::unexpected(std::move(read.error()));
    return detail;
}

std::expected<JsonObject, StarException> write_detail(String const& type, auto const& value,
                                                      auto const& schema) {
    JsonObject fields{{"type", type}};
    if (auto write = schema.encode_into(fields, value); !write)
        return std::unexpected(std::move(write.error()));
    return fields;
}

std::expected<QuestParamDetail, StarException> read_param_detail(Json const& json,
                                                                 QuestCodec& codec) {
    auto type = json.get<String>("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (*type == "item" || *type == "itemList") {
        auto versioning = codec.item_versioning();
        if (!versioning)
            return std::unexpected(std::move(versioning.error()));
        auto readItem = [&database = *versioning, &codec](Json const& spec) {
            if (!database)
                return ItemDescriptor::create(spec);
            return read_versioned(database->get(), "Item", spec, codec)
                .and_then([](Json const& content) { return ItemDescriptor::create(content); });
        };
        if (*type == "item") {
            auto spec = json.get("item");
            if (!spec)
                return std::unexpected(std::move(spec.error()));
            auto item = readItem(*spec);
            if (!item)
                return std::unexpected(std::move(item.error()));
            return QuestParamDetail(
                QuestItem{std::move(*item).name(), std::move(*item).parameters()});
        }

        auto specs = json.get("items");
        if (!specs)
            return std::unexpected(std::move(specs.error()));
        auto items = json_to_list<ItemDescriptor>(*specs, readItem);
        if (!items)
            return std::unexpected(std::move(items.error()));
        return QuestParamDetail(std::in_place_type<QuestItemList>, std::move(*items));
    } else if (*type == "itemTag") {
        auto tag = json.get<String>("tag");
        if (!tag)
            return std::unexpected(std::move(tag.error()));
        return QuestParamDetail(std::in_place_type<QuestItemTag>, std::move(*tag));
    } else if (*type == "entity") {
        return read_detail<QuestEntity>(json, ENTITY);
    } else if (*type == "location") {
        return read_detail<QuestLocation>(json, LOCATION);
    } else if (*type == "monsterType") {
        return read_detail<QuestMonsterType>(json, MONSTER_TYPE);
    } else if (*type == "npcType") {
        return read_detail<QuestNpcType>(json, NPC_TYPE);
    } else if (*type == "coordinate") {
        auto spec = json.get("coordinate");
        if (!spec)
            return std::unexpected(std::move(spec.error()));
        auto coordinate = CelestialCoordinate::create(*spec);
        if (!coordinate)
            return std::unexpected(std::move(coordinate.error()));
        return QuestParamDetail(QuestCoordinate{*coordinate});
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
    QuestParam param{std::move(*detail), {}, {}, {}};
    if (auto read = PARAM.read_into(json, param); !read)
        return std::unexpected(std::move(read.error()));
    return param;
}

std::expected<JsonObject, StarException> write_param_detail(QuestParamDetail const& detail,
                                                            QuestCodec& codec) {
    if (std::holds_alternative<QuestItem>(detail) ||
        std::holds_alternative<QuestItemList>(detail)) {
        auto versioning = codec.item_versioning();
        if (!versioning)
            return std::unexpected(std::move(versioning.error()));
        auto writeItem = [&database = *versioning](
                             ItemDescriptor const& item) -> std::expected<Json, StarException> {
            if (database)
                return item.disk_store(database->get());
            return item.to_json();
        };
        if (std::holds_alternative<QuestItem>(detail)) {
            auto descriptor = std::get<QuestItem>(detail).descriptor();
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            auto item = writeItem(*descriptor);
            if (!item)
                return std::unexpected(std::move(item.error()));
            JsonObject fields{{"type", "item"}};
            fields.set("item", std::move(*item));
            return fields;
        }

        auto items = json_from_list<ItemDescriptor>(std::get<QuestItemList>(detail), writeItem);
        if (!items)
            return std::unexpected(std::move(items.error()));
        JsonObject fields{{"type", "itemList"}};
        fields.set("items", std::move(*items));
        return fields;
    } else if (std::holds_alternative<QuestItemTag>(detail)) {
        return JsonObject{{"type", "itemTag"}, {"tag", std::get<QuestItemTag>(detail)}};
    } else if (std::holds_alternative<QuestEntity>(detail)) {
        return write_detail("entity", std::get<QuestEntity>(detail), ENTITY);
    } else if (std::holds_alternative<QuestLocation>(detail)) {
        return write_detail("location", std::get<QuestLocation>(detail), LOCATION);
    } else if (std::holds_alternative<QuestMonsterType>(detail)) {
        return write_detail("monsterType", std::get<QuestMonsterType>(detail), MONSTER_TYPE);
    } else if (std::holds_alternative<QuestNpcType>(detail)) {
        return write_detail("npcType", std::get<QuestNpcType>(detail), NPC_TYPE);
    } else if (std::holds_alternative<QuestCoordinate>(detail)) {
        return JsonObject{{"type", "coordinate"},
                          {"coordinate", std::get<QuestCoordinate>(detail).coordinate.to_json()}};
    } else if (std::holds_alternative<QuestJson>(detail)) {
        auto fields = std::get<QuestJson>(detail).as<JsonObject>();
        if (!fields)
            return fields;
        fields->set("type", "json");
        return fields;
    }
    return JsonObject{{"type", "noDetail"}};
}

std::expected<Json, StarException> write_param(QuestParam const& param, QuestCodec& codec) {
    auto fields = write_param_detail(param.detail, codec);
    if (!fields)
        return std::unexpected(std::move(fields.error()));
    // A JSON detail carries the original envelope. Explicit metadata wins.
    if (std::holds_alternative<QuestJson>(param.detail)) {
        fields->set("name", json_from_optional(param.name));
        fields->set("portrait", json_from_optional(param.portrait));
        fields->set("indicator", json_from_optional(param.indicator));
    } else if (auto write = PARAM.encode_into(*fields, param); !write) {
        return std::unexpected(std::move(write.error()));
    }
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
    QuestDescriptor quest{};
    if (auto read = QUEST_IDS.read_into(json, quest); !read)
        return std::unexpected(std::move(read.error()));
    auto params = json.get("parameters");
    if (!params)
        return std::unexpected(std::move(params.error()));
    auto parameters = read_params(*params, codec);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    // An explicit seed still consumes the legacy default draw.
    auto defaultSeed = root.random().next_u64();
    auto seed = json.opt<std::uint64_t>("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    codec.record_seed(!seed->has_value());
    quest.parameters = std::move(*parameters);
    quest.seed = seed->value_or(defaultSeed);
    return quest;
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
        auto name = spec.as<String>();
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
        return params;
    JsonObject fields;
    if (auto write = QUEST_IDS.encode_into(fields, quest); !write)
        return std::unexpected(std::move(write.error()));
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
    QuestArcDescriptor arc{std::move(*quests), {}};
    if (auto read = ARC.read_into(json, arc); !read)
        return std::unexpected(std::move(read.error()));
    return arc;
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
        return quests;
    JsonObject fields;
    fields.set("quests", std::move(*quests));
    if (auto write = ARC.encode_into(fields, arc); !write)
        return std::unexpected(std::move(write.error()));
    return Json(std::move(fields));
}

}  // namespace

std::expected<ItemDescriptor, StarException> QuestItem::descriptor() const {
    return ItemDescriptor::create(itemName, 1, parameters);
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
QuestArcDescriptor::disk_load_(Root& root, Json const& spec, List<std::size_t>& defaultSeedIndices,
                               bool& migrationUsed) {
    QuestCodec codec(root, DiskArcTrace{defaultSeedIndices, migrationUsed});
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
    return ds >> item.itemName >> item.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator<<(DataStream& ds,
                                                                            QuestItem const& item) {
    return ds << item.itemName << item.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestEntity& entity) {
    return ds >> entity.uniqueId >> entity.species >> entity.gender;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestEntity const& entity) {
    return ds << entity.uniqueId << entity.species << entity.gender;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestLocation& location) {
    return ds >> location.uniqueId >> location.region;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestLocation const& location) {
    return ds << location.uniqueId << location.region;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestMonsterType& monster) {
    return ds >> monster.typeName >> monster.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestMonsterType const& monster) {
    return ds << monster.typeName << monster.parameters;
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& ds,
                                                                            QuestNpcType& npc) {
    return ds >> npc.species >> npc.typeName >> npc.parameters >> npc.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestNpcType const& npc) {
    return ds << npc.species << npc.typeName << npc.parameters << npc.seed;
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
    return ds >> quest.questId >> quest.templateId >> quest.parameters >> quest.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestDescriptor const& quest) {
    return ds << quest.questId << quest.templateId << quest.parameters << quest.seed;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestArcDescriptor& arc) {
    return ds >> arc.quests >> arc.stagehandUniqueId;
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestArcDescriptor const& arc) {
    return ds << arc.quests << arc.stagehandUniqueId;
}
}  // namespace Star
