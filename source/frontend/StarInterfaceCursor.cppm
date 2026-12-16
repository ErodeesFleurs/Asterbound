module;
import std;
import star.json;
import star.format;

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

import star.drawable;
import star.animation;

import star.vector;
namespace Star {

class GuiContext;
class ContentSnapshot;
class Assets;
class ImageMetadataDatabase;

class InterfaceCursor {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<InterfaceCursor>, StarException>
    create(GuiContext& context);

    // Sets the cursor to the default defined in interface.config
    [[nodiscard]] std::expected<void, StarException> reset_cursor();

    // Sets the cursor config to the given config IF the config is different than
    // the current one.  Expects a full asset path to the cursor config.
    [[nodiscard]] std::expected<void, StarException> set_cursor(String const& configFile);

    [[nodiscard]] std::expected<Drawable, StarException> drawable() const;
    Vec2I size() const;
    Vec2I offset() const;
    float scale(float interfaceScale = 0) const;

    [[nodiscard]] std::expected<void, StarException> update(float dt);
private:
    explicit InterfaceCursor(GuiContext& context);
    std::expected<void, StarException> select_cursor_(ContentSnapshot const& content,
                                                      String const& configFile, bool optional);
    std::expected<void, StarException> load_cursor_(String const& configFile, Assets const& assets,
                                                    ImageMetadataDatabase const& metadata);
    std::reference_wrapper<GuiContext> guiContext_;
    String configFile_;
    std::uint64_t publication_ = 0;
    bool defaultCursor_ = true;
    std::optional<String> rejectedOverride_;
    std::uint64_t rejectedPublication_ = 0;
    Vec2I offset_;
    Vec2I size_;
    unsigned int scale_;
    float interfaceScaleFactor_ = 1.0f;
    std::variant<std::monostate, String, Animation> drawable_;
};

}  // namespace Star

export module star.interface_cursor;

export namespace Star {
using ::Star::InterfaceCursor;
}
