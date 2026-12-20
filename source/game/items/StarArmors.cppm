module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.id_map;
import star.game_types;
import star.strong_typedef;
import star.data_stream;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.bi_map;
import star.rpc_promise;
import star.a_star;
import star.set;

namespace Star {
class ArmorItem;
class HeadArmor;
class ChestArmor;
class LegsArmor;
class BackArmor;
}  // namespace Star

import star.drawable;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.status_types;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;

namespace Star {

enum class ArmorType : std::uint8_t { Head, Chest, Legs, Back };
inline constexpr auto ARMOR_TYPE_NAMES =
    sorted_enum_names(std::to_array<std::pair<ArmorType, std::string_view>>({
        {ArmorType::Head, "Head"},
        {ArmorType::Chest, "Chest"},
        {ArmorType::Legs, "Legs"},
        {ArmorType::Back, "Back"},
    }));

class ArmorItem : public Item, public EffectSourceItem, public SwingableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ArmorItem, Item, EffectSourceItem, SwingableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ArmorItem>();
    }

    ~ArmorItem() override = default;

    [[nodiscard]]
    std::expected<List<PersistentStatusEffect>, StarException> status_effects() const override;
    [[nodiscard]] bool status_effects_in_cosmetic_slot() const noexcept;
    [[nodiscard]] List<PersistentStatusEffect> const& cosmetic_status_effects() const& noexcept;
    List<PersistentStatusEffect> const& cosmetic_status_effects() const&& = delete;

    [[nodiscard]]
    std::expected<StringSet, StarException> effect_sources() const override;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException> drawables() const override;

    [[nodiscard]]
    std::expected<float, StarException> get_angle(float aimAngle) override;

    [[nodiscard]]
    std::expected<void, StarException> fire(FireMode mode, bool shifting,
                                            bool edgeTriggered) override;
    [[nodiscard]]
    std::expected<void, StarException> fire_triggered() override;

    virtual ArmorType armor_type() const = 0;

    List<String> const& color_options();

    Directives const& directives(bool flip = false) const;
    bool fullbright() const;
    bool flipping() const;
    bool visible(bool extraCosmetics = false) const;
    HashSet<ArmorType> const& armor_types_to_hide();
    bool hide_body() const;
    bool bypass_nude() const;

    std::optional<String> const& tech_module() const;
protected:
    explicit ArmorItem(Root& root) : Item(root) {}
    [[nodiscard]]
    std::expected<void, StarException> initialize_armor(Json const& config, String const& directory,
                                                        Json const& data);
private:
    [[nodiscard]]
    std::expected<void, StarException> refresh_icon_drawables_();
    [[nodiscard]]
    std::expected<void, StarException> refresh_status_effects_();

    List<String> colorOptions_;
    List<PersistentStatusEffect> statusEffects_;
    StringSet effectSources_;
    Directives directives_;
    std::optional<Directives> flipDirectives_;
    bool hideBody_;
    bool bypassNude_;
    bool hideInVanillaSlots_;
    bool statusEffectsInCosmeticSlot_;
    bool fullbright_;
    List<PersistentStatusEffect> cosmeticStatusEffects_;
    std::optional<HashSet<ArmorType>> armorTypesToHide_;
    std::optional<String> techModule_;
};

class HeadArmor : public ArmorItem, public PreviewableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<HeadArmor, ArmorItem, PreviewableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<HeadArmor>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<HeadArmor>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);
    ~HeadArmor() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    ArmorType armor_type() const override;

    String const& frameset(Gender gender) const;
    Directives const& mask_directives() const;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>>,
            std::shared_ptr<Player> const& viewer = {}) const override;
private:
    explicit HeadArmor(Root& root) : ArmorItem(root) {}
    String maleImage_;
    String femaleImage_;
    Directives maskDirectives_;
};

class ChestArmor : public ArmorItem, public PreviewableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ChestArmor, ArmorItem, PreviewableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ChestArmor>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<ChestArmor>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);
    ~ChestArmor() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    ArmorType armor_type() const override;

    // Will have :run, :normal, :duck, and :portrait
    String const& body_frameset(Gender gender) const;
    // Will have :idle[1-5], :duck, :rotation, :walk[1-5], :run[1-5], :jump[1-4],
    // :fall[1-4]
    String const& front_sleeve_frameset(Gender gender) const;
    // Same as FSleeve
    String const& back_sleeve_frameset(Gender gender) const;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>>,
            std::shared_ptr<Player> const& viewer = {}) const override;
private:
    explicit ChestArmor(Root& root) : ArmorItem(root) {}
    String maleBodyImage_;
    String maleFrontSleeveImage_;
    String maleBackSleeveImage_;

    String femaleBodyImage_;
    String femaleFrontSleeveImage_;
    String femaleBackSleeveImage_;
};

class LegsArmor : public ArmorItem, public PreviewableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<LegsArmor, ArmorItem, PreviewableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<LegsArmor>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<LegsArmor>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);
    ~LegsArmor() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    ArmorType armor_type() const override;

    // Will have :idle, :duck, :walk[1-8], :run[1-8], :jump[1-4], :fall[1-4]
    String const& frameset(Gender gender) const;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>>,
            std::shared_ptr<Player> const& viewer = {}) const override;
private:
    explicit LegsArmor(Root& root) : ArmorItem(root) {}
    String maleImage_;
    String femaleImage_;
};

class BackArmor : public ArmorItem, public PreviewableItem {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<BackArmor, ArmorItem, PreviewableItem>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<BackArmor>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<BackArmor>, StarException>
    create(Root& root, Json const& config, String const& directory, Json const& data);
    ~BackArmor() override = default;

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    ArmorType armor_type() const override;

    // Will have :idle, :duck, :walk[1-8], :run[1-8], :jump[1-4], :fall[1-4]
    String const& frameset(Gender gender) const;

    [[nodiscard]]
    std::expected<List<Drawable>, StarException>
    preview(std::optional<std::reference_wrapper<TileDrawer>>,
            std::shared_ptr<Player> const& viewer = {}) const override;
private:
    explicit BackArmor(Root& root) : ArmorItem(root) {}
    String maleImage_;
    String femaleImage_;
};

}  // namespace Star

export module star.armors;

export namespace Star {
using ::Star::ArmorType;
using ::Star::ARMOR_TYPE_NAMES;
using ::Star::ArmorItem;
using ::Star::HeadArmor;
using ::Star::ChestArmor;
using ::Star::LegsArmor;
using ::Star::BackArmor;
}  // namespace Star
