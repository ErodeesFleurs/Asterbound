module;
import std;
import star.string;
import star.list;
import star.format;
import star.json;

import star.rect;
import star.vector;
import star.game_types;
import star.material_types;

namespace Star {
class Root;

struct WorldStructureExceptionTag {
    static constexpr std::string_view name() {
        return "WorldStructureException";
    }
};
using WorldStructureException = StarError<WorldStructureExceptionTag, StarException>;

class WorldStructure {
public:
    struct Overlay {
        Vec2F min;
        String image;
        bool fullbright;
    };

    struct Block {
        Vec2I position;
        MaterialId materialId;
        // If the material here should not be removed on upgrade, this flag will be
        // set to true.
        bool residual;
        MaterialColorVariant materialColor;
        MaterialHue materialHue;
        ModId materialMod;
    };

    struct Object {
        Vec2I position;
        String name;
        Direction direction;
        Json parameters;
        // If an object is not designed to be removed on upgrade, this flag will be
        // set to true.
        bool residual;
    };

    WorldStructure();
    [[nodiscard]] static std::expected<WorldStructure, StarException>
    create(Root& root, String const& configPath);
    [[nodiscard]] static std::expected<WorldStructure, StarException> create(Json const& store);

    [[nodiscard]] std::expected<Json, StarException> config_value(String const& name) const;

    List<Overlay> const& background_overlays() const;
    List<Overlay> const& foreground_overlays() const;

    List<Block> const& background_blocks() const;
    List<Block> const& foreground_blocks() const;

    List<Object> const& objects() const;

    List<Vec2I> const& flagged_blocks(String const& flag) const&;
    void flagged_blocks(String const&) const&& = delete;

    RectI region() const;
    Vec2I anchor_position() const;

    void set_anchor_position(Vec2I const& anchorPosition);
    void translate(Vec2I const& distance);

    [[nodiscard]] std::expected<Json, StarException> store() const;
private:
    RectI region_;
    Vec2I anchorPosition_;
    Json config_;

    List<Overlay> backgroundOverlays_;
    List<Overlay> foregroundOverlays_;

    List<Block> backgroundBlocks_;
    List<Block> foregroundBlocks_;

    List<Object> objects_;
    StringMap<List<Vec2I>> flaggedBlocks_;
};

}  // namespace Star

export module star.world_structure;

export namespace Star {
using ::Star::WorldStructureExceptionTag;
using ::Star::WorldStructureException;
using ::Star::WorldStructure;
}  // namespace Star
