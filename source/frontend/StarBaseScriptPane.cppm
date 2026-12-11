module;
import std;
import star.type_identity;
import star.format;
import star.json;

import star.vector;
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
import star.lua;
import star.lua_root;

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

namespace Star {

class CanvasWidget;

// A more 'raw' script pane that doesn't depend on a world being present.
// Requires a derived class to provide a Lua root.
// Should maybe move into windowing?

class BaseScriptPane : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<BaseScriptPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<BaseScriptPane>();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<BaseScriptPane>, StarException>
    create(GuiContext& guiContext, Json config, bool construct = true);

    [[nodiscard]] std::expected<void, StarException> add_callbacks(String name,
                                                                   LuaCallbacks callbacks);
    [[nodiscard]] std::expected<bool, StarException> remove_callbacks(String const& name);
    [[nodiscard]] std::expected<void, StarException> set_lua_root(std::shared_ptr<LuaRoot> root);
    // Retire borrowed script capabilities without dismissing the presentation.
    [[nodiscard]] std::expected<void, StarException> stop_scripts();
    [[nodiscard]] std::expected<void, StarException> resume_scripts();
    [[nodiscard]] std::expected<std::optional<Json>, StarException>
    call(String const& method, JsonArray const& args = {});
    [[nodiscard]] std::expected<bool, StarException> has_method(String const& method);
    [[nodiscard]] std::expected<Json, StarException> input_json(InputEvent const& event) const;
    [[nodiscard]] std::expected<bool, StarException> forward_event(InputEvent const& event);

    [[nodiscard]] std::expected<void, StarException> show() override;
    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<void, StarException> dismissed() override;

    [[nodiscard]] std::expected<void, StarException> tick(float dt) override;

    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> cancel_pointer_input() override;

    Json const& config() const;
    Json const& raw_config() const;

    bool interactive() const override;

    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const& screenPosition) override;
    [[nodiscard]] std::expected<std::optional<String>, StarException>
    cursor_override(Vec2I const& screenPosition) override;
    [[nodiscard]] std::expected<std::optional<std::shared_ptr<Item>>, StarException>
    shift_item_from_inventory(std::shared_ptr<Item> const& input) override;
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_pane_callbacks() override;
protected:
    explicit BaseScriptPane(GuiContext& guiContext);
    [[nodiscard]] std::expected<void, StarException> init(Json config, bool construct = true);
    std::shared_ptr<GuiReader> reader() override;
    [[nodiscard]] std::expected<void, StarException> construct(Json config);
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    build_script_tooltip(Json const& value);
    [[nodiscard]] std::expected<void, StarException> render_impl() override;

    Json resolvedConfig;
    Json rawConfig;

    std::shared_ptr<GuiReader> guiReader;

    Map<std::shared_ptr<CanvasWidget>, String> canvasClickCallbacks;
    Map<std::shared_ptr<CanvasWidget>, String> canvasKeyCallbacks;

    bool paneInteractive;

    bool callbacksAdded;
    mutable LuaUpdateScript script;
};

}  // namespace Star

export module star.base_script_pane;

export namespace Star {
using ::Star::CanvasWidget;
using ::Star::BaseScriptPane;
}  // namespace Star
