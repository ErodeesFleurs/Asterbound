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

    [[nodiscard]] std::expected<Json, StarException> configValue(String const& name) const;

    List<Overlay> const& backgroundOverlays() const;
    List<Overlay> const& foregroundOverlays() const;

    List<Block> const& backgroundBlocks() const;
    List<Block> const& foregroundBlocks() const;

    List<Object> const& objects() const;

    List<Vec2I> flaggedBlocks(String const& flag) const;

    RectI region() const;
    Vec2I anchorPosition() const;

    void setAnchorPosition(Vec2I const& anchorPosition);
    void translate(Vec2I const& distance);

    [[nodiscard]] std::expected<Json, StarException> store() const;
private:
    struct BlockKey {
        bool anchor;
        bool foregroundBlock;
        MaterialId foregroundMat;
        bool foregroundResidual;
        bool backgroundBlock;
        MaterialId backgroundMat;
        bool backgroundResidual;
        String object;
        Direction objectDirection;
        Json objectParameters;
        bool objectResidual;
        StringList flags;
        MaterialColorVariant foregroundMatColor;
        MaterialColorVariant backgroundMatColor;
        MaterialHue foregroundMatHue;
        MaterialHue backgroundMatHue;
        ModId foregroundMatMod;
        ModId backgroundMatMod;
    };

    RectI m_region;
    Vec2I m_anchorPosition;
    Json m_config;

    List<Overlay> m_backgroundOverlays;
    List<Overlay> m_foregroundOverlays;

    List<Block> m_backgroundBlocks;
    List<Block> m_foregroundBlocks;

    List<Object> m_objects;
    StringMap<List<Vec2I>> m_flaggedBlocks;
};

}  // namespace Star

export module star.world_structure;

export namespace Star {
using ::Star::WorldStructureExceptionTag;
using ::Star::WorldStructureException;
using ::Star::WorldStructure;
}  // namespace Star
