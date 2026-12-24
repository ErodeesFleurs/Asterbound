module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.json;
import star.id_map;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.material_types;
import star.strong_typedef;
import star.bi_map;
import star.list;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;

import star.light_source;

import star.entity;
import star.entity_registry;
import star.tile_damage;

import star.interaction_types;

import star.item_descriptor;
import star.celestial_coordinate;

import star.interactive_entity;
import star.collision_block;

namespace Star {

class Object;
class Plant;

struct MaterialSpace {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, MaterialSpace const& materialSpace);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, MaterialSpace& materialSpace);
    MaterialSpace();
    MaterialSpace(Vec2I space, MaterialId material);

    bool operator==(MaterialSpace const& rhs) const;

    Vec2I space;
    MaterialId material;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MaterialSpace const& materialSpace);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MaterialSpace& materialSpace);

// Entities that derive from TileEntity are those that can be placed in the
// tile grid, and occupy tile spaces, possibly affecting collision.
class TileEntity : public virtual InteractiveEntity {
public:
    // Hot server view. Keep the applied footprint on its owner: storage publishes
    // before registration and removes it after the registration has retired.
    struct Activity {
        std::reference_wrapper<TileEntity> owner;
        EntityChanges::Cursor published;
        // Owner references survive dense-pool repacking, unlike the Activity row.
        using Native = std::variant<std::monostate, std::reference_wrapper<Object>,
                                    std::reference_wrapper<Plant>>;
        Native native{};
        bool pending() const {
            auto& tile = owner.get();
            return !tile.tracked_ || tile.geometry_.pending(published);
        }
    };
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<TileEntity, InteractiveEntity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<TileEntity>();
    }

    TileEntity();

    std::uint64_t spatial_version() const noexcept override {
        return tracked_ ? geometry_.version() : 0;
    }

    // The display history observes geometry independently of server publication.
    std::optional<std::reference_wrapper<EntityChanges const>> tracked_geometry() const& {
        if (tracked_)
            return std::cref(geometry_);
        return {};
    }

    // position() here is simply the tilePosition (but Vec2F)
    Vec2F position() const override;

    // The base tile position of this object.
    virtual Vec2I tile_position() const = 0;
    [[nodiscard]] virtual std::expected<void, StarException>
    set_tile_position(Vec2I const& pos) = 0;

    // TileEntities occupy the given spaces in tile space.  This is relative to
    // the current base position, and may include negative positions.  A 1x1
    // object would occupy just (0, 0).
    virtual List<Vec2I> spaces() const;

    // Blocks that should be marked as "root", so that they are non-destroyable
    // until this entity is destroyable.  Should be outside of spaces(), and
    // after placement should remain static for the lifetime of the entity.
    virtual List<Vec2I> roots() const;

    // TileEntities may register some of their occupied spaces with metamaterials
    // to generate collidable regions
    virtual List<MaterialSpace> material_spaces() const;

    // Returns whether the entity was destroyed
    [[nodiscard]] virtual std::expected<bool, StarException>
    damage_tiles(List<Vec2I> const& positions, Vec2F const& sourcePosition,
                 TileDamage const& tileDamage);
    [[nodiscard]] virtual std::expected<bool, StarException> can_be_damaged() const;

    // Forces the tile entity to do an immediate check if it has been invalidly
    // placed in some way.  The tile entity may do this check on its own, but
    // less often.
    [[nodiscard]] virtual std::expected<bool, StarException> check_broken() = 0;

    // If the entity accepts interaction through right clicking, by default,
    // returns false.
    bool is_interactive() const override;
    // By default, does nothing.  Will be called only on the server.
    [[nodiscard]] std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) override;
    // Specific subset spaces that are interactive, by default, just returns
    // spaces()
    virtual List<Vec2I> interactive_spaces() const;

    [[nodiscard]] std::expected<StringSet, StarException> turn_in_quests() const override;
    [[nodiscard]] std::expected<Vec2F, StarException> quest_indicator_position() const override;
protected:
    // Only opt in when every geometry writer participates. Other tile types
    // keep the value comparison on their original turn.
    void track_footprint() {
        tracked_ = true;
    }
    void footprint_changed() {
        geometry_.mark();
    }

    // Checks whether any of a given spaces list (relative to current tile
    // position) is occupied by a real material.  (Does not include tile
    // entities).
    [[nodiscard]] std::expected<bool, StarException>
    any_spaces_occupied(List<Vec2I> const& relativeSpaces) const;

    // Checks that *all* spaces are occupied by a real material.
    [[nodiscard]] std::expected<bool, StarException>
    all_spaces_occupied(List<Vec2I> const& relativeSpaces) const;

    [[nodiscard]] std::expected<float, StarException>
    spaces_liquid_fill_level(List<Vec2I> const& relativeSpaces) const;
private:
    friend class WorldServer;
    struct Footprint {
        Vec2I origin;
        List<MaterialSpace> materials;
        List<Vec2I> roots;
    };
    EntityChanges geometry_;
    bool tracked_ = false;
    std::optional<Footprint> footprint_;
};

inline MaterialSpace::MaterialSpace() : material(NULL_MATERIAL_ID) {}

inline MaterialSpace::MaterialSpace(Vec2I space, MaterialId material)
    : space(space),
      material(material) {}

inline bool MaterialSpace::operator==(MaterialSpace const& rhs) const {
    return space == rhs.space && material == rhs.material;
}

}  // namespace Star

export module star.tile_entity;

export namespace Star {
using ::Star::TileEntity;
using ::Star::MaterialSpace;
}  // namespace Star
