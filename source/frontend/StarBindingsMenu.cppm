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
import star.lua_components;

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
import star.widget_parsing;
import star.gui_reader;
import star.base_script_pane;

namespace Star {

class BindingsMenu : public BaseScriptPane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<BindingsMenu, BaseScriptPane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<BindingsMenu>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<BindingsMenu>, StarException>
    create(GuiContext& guiContext, Json const& config);
private:
    explicit BindingsMenu(GuiContext& guiContext);
};

}  // namespace Star

export module star.bindings_menu;

export namespace Star {
using ::Star::BindingsMenu;
}
