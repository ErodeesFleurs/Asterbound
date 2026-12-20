module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.id_map;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.game_types;
import star.strong_typedef;
import star.bi_map;

import star.drawable;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;

import star.portrait_entity;

namespace Star {

enum class DamageBarType : std::uint8_t { Default, None, Special };
inline constexpr auto DAMAGE_BAR_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<DamageBarType, std::string_view>>({
        {DamageBarType::Default, "Default"},
        {DamageBarType::None, "None"},
        {DamageBarType::Special, "Special"},
    }));

class DamageBarEntity : public virtual PortraitEntity {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<DamageBarEntity, PortraitEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<DamageBarEntity>();
    }

    virtual float health() const = 0;
    [[nodiscard]] virtual std::expected<float, StarException> max_health() const = 0;
    virtual DamageBarType damage_bar() const = 0;
    [[nodiscard]] virtual std::optional<String> animation_global_tag(String const&) const {
        return {};
    }
};

}  // namespace Star

export module star.damage_bar_entity;

export namespace Star {
using ::Star::DamageBarEntity;
using ::Star::DamageBarType;
using ::Star::DAMAGE_BAR_TYPE_NAMES;
}  // namespace Star
