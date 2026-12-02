module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;

import star.game_types;
import star.data_stream;
import star.item_descriptor;
import star.celestial_coordinate;

import star.rect;
namespace Star {

class Root;

// Item name - always one single item. QuestItem and QuestItemList are
// distinct due to how the surrounding text interacts with the parameter
// in the quest text. For a single item we might want to say "the <bandage>" or
// "any <bandage>", whereas the text for QuestItemList is always a list, e.g.
// "<1 bandage, 3 apple>."
struct QuestItem {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestItem& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestItem const& param);

    bool operator==(QuestItem const&) const = default;
    [[nodiscard]] std::expected<ItemDescriptor, StarException> descriptor() const;

    String item_name;
    Json parameters;
};

// An item tag, indicating a set of possible items
struct QuestItemTag : String {
    using String::String;
    QuestItemTag() = default;
    explicit QuestItemTag(String const& value) : String(value) {}
    explicit QuestItemTag(String&& value) : String(std::move(value)) {}
};

// A collection of items
struct QuestItemList : List<ItemDescriptor> {
    using List<ItemDescriptor>::List;
    QuestItemList() = default;
    explicit QuestItemList(List<ItemDescriptor> const& value) : List<ItemDescriptor>(value) {}
    explicit QuestItemList(List<ItemDescriptor>&& value) : List<ItemDescriptor>(std::move(value)) {}
};

// The unique ID of a specific entity
struct QuestEntity {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestEntity& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestEntity const& param);

    bool operator==(QuestEntity const&) const = default;

    std::optional<String> unique_id;
    std::optional<String> species;
    std::optional<Gender> gender;
};

// A location within the world, which could represent a spawn point or a dungeon
struct QuestLocation {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestLocation& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestLocation const& param);
    bool operator==(QuestLocation const&) const = default;

    std::optional<String> unique_id;
    RectF region;
};

struct QuestMonsterType {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestMonsterType& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestMonsterType const& param);

    bool operator==(QuestMonsterType const&) const = default;

    String type_name;
    JsonObject parameters;
};

struct QuestNpcType {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestNpcType& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestNpcType const& param);

    bool operator==(QuestNpcType const&) const = default;

    String species;
    String type_name;
    JsonObject parameters;
    std::optional<std::uint64_t> seed;
};

struct QuestCoordinate {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestCoordinate& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestCoordinate const& param);

    bool operator==(QuestCoordinate const&) const = default;

    CelestialCoordinate coordinate;
};

using QuestJson = Json;

// The alternative indices are part of the legacy wire format.
using QuestParamDetail =
    std::variant<std::monostate, QuestItem, QuestItemTag, QuestItemList, QuestEntity, QuestLocation,
                 QuestMonsterType, QuestNpcType, QuestCoordinate, QuestJson>;

struct QuestParam {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestParam& param);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestParam const& param);

    [[nodiscard]] static std::expected<QuestParam, StarException> from_json(Json const& json);
    [[nodiscard]] static std::expected<QuestParam, StarException> disk_load(Root& root,
                                                                            Json const& json);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    [[nodiscard]] std::expected<Json, StarException> disk_store(Root& root) const;

    bool operator==(QuestParam const&) const = default;

    QuestParamDetail detail;
    std::optional<String> name;
    std::optional<Json> portrait;
    std::optional<String> indicator;
};

struct QuestDescriptor {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestDescriptor& quest);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestDescriptor const& quest);

    [[nodiscard]] static std::expected<QuestDescriptor, StarException> from_json(Root& root,
                                                                                 Json const& json);
    [[nodiscard]] static std::expected<QuestDescriptor, StarException> disk_load(Root& root,
                                                                                 Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    [[nodiscard]] std::expected<Json, StarException> disk_store(Root& root) const;

    bool operator==(QuestDescriptor const&) const = default;

    String quest_id;
    String template_id;
    StringMap<QuestParam> parameters;
    std::uint64_t seed;
};

struct QuestArcDescriptor {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, QuestArcDescriptor& arc);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, QuestArcDescriptor const& arc);

    [[nodiscard]] static std::expected<QuestArcDescriptor, StarException>
    from_json(Root& root, Json const& json);
    [[nodiscard]] static std::expected<QuestArcDescriptor, StarException>
    disk_load(Root& root, Json const& json);
    [[nodiscard]] std::expected<Json, StarException> to_json() const;
    [[nodiscard]] std::expected<Json, StarException> disk_store(Root& root) const;

    bool operator==(QuestArcDescriptor const&) const = default;

    List<QuestDescriptor> quests;
    std::optional<String> stagehand_unique_id;
private:
    friend class Quest;
    [[nodiscard]] static std::expected<QuestArcDescriptor, StarException>
    disk_load(Root& root, Json const& json, List<std::size_t>& default_seed_indices,
              bool& migration_used);
};

[[nodiscard]] std::expected<StringMap<QuestParam>, StarException>
quest_params_from_json(Json const& json);
[[nodiscard]] std::expected<StringMap<QuestParam>, StarException>
quest_params_disk_load(Root& root, Json const& json);
[[nodiscard]] std::expected<Json, StarException>
quest_params_to_json(StringMap<QuestParam> const& parameters);
[[nodiscard]] std::expected<Json, StarException>
quest_params_disk_store(Root& root, StringMap<QuestParam> const& parameters);

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestItem& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestItem const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestEntity& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestEntity const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestLocation& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestLocation const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestMonsterType& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestMonsterType const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestNpcType& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestNpcType const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestCoordinate& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestCoordinate const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestParam& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestParam const& param);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestDescriptor& quest);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestDescriptor const& quest);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, QuestArcDescriptor& arc);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, QuestArcDescriptor const& arc);
}  // namespace Star

export module star.quest_descriptor;

export namespace Star {
using ::Star::QuestItem;
using ::Star::QuestItemTag;
using ::Star::QuestItemList;
using ::Star::QuestEntity;
using ::Star::QuestLocation;
using ::Star::QuestMonsterType;
using ::Star::QuestNpcType;
using ::Star::QuestCoordinate;
using ::Star::QuestJson;
using ::Star::QuestParamDetail;
using ::Star::QuestParam;
using ::Star::QuestDescriptor;
using ::Star::QuestArcDescriptor;
using ::Star::quest_params_from_json;
using ::Star::quest_params_disk_load;
using ::Star::quest_params_to_json;
using ::Star::quest_params_disk_store;
}  // namespace Star
