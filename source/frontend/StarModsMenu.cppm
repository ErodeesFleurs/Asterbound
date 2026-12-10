module;
import std;
import star.format;
import star.type_identity;
import star.json;

import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.pane;

namespace Star {

class Assets;
class LabelWidget;
class ButtonWidget;
class ListWidget;

class ModsMenu : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<ModsMenu, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ModsMenu>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<ModsMenu>, StarException>
    create(GuiContext& guiContext);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
private:
    explicit ModsMenu(GuiContext& guiContext);
    [[nodiscard]] std::expected<void, StarException> init_();
    [[nodiscard]] static std::expected<String, StarException>
    best_mod_name_(JsonObject const& metadata, String const& sourcePath);

    [[nodiscard]] std::expected<void, StarException> refresh_selection_();
    [[nodiscard]] std::expected<void, StarException> open_link_();
    [[nodiscard]] std::expected<void, StarException> open_workshop_();

    StringList assetsSources_;
    std::optional<std::size_t> displayedItem_;
    std::weak_ptr<Assets const> displayedAssets_;
    std::uint64_t displayedEpoch_ = 0;
    String displayedLink_;

    std::shared_ptr<ListWidget> modList_;
    std::shared_ptr<LabelWidget> modName_;
    std::shared_ptr<LabelWidget> modAuthor_;
    std::shared_ptr<LabelWidget> modVersion_;
    std::shared_ptr<LabelWidget> modPath_;
    std::shared_ptr<LabelWidget> modDescription_;

    std::shared_ptr<ButtonWidget> linkButton_;
    std::shared_ptr<ButtonWidget> copyLinkButton_;
};

}  // namespace Star

export module star.mods_menu;

export namespace Star {
using ::Star::LabelWidget;
using ::Star::ButtonWidget;
using ::Star::ListWidget;
using ::Star::ModsMenu;
}  // namespace Star
