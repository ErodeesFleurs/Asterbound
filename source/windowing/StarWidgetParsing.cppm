module;
import std;
import star.format;
import star.json;

import star.casting;
import star.input_event;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.color;
import star.font;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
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

namespace Star {

class Widget;
class Pane;

struct WidgetParserExceptionTag {
    static constexpr std::string_view name() {
        return "WidgetParserException";
    }
};
using WidgetParserException = StarError<WidgetParserExceptionTag, StarException>;

struct WidgetConstructResult {
    WidgetConstructResult();
    WidgetConstructResult(std::shared_ptr<Widget> obj, String const& name, float zlevel);

    std::shared_ptr<Widget> obj;
    String name;
    float zlevel;
};

class WidgetParser {
public:
    WidgetParser(GuiContext& context);
    WidgetParser(WidgetParser const&) = delete;
    WidgetParser& operator=(WidgetParser const&) = delete;
    virtual ~WidgetParser() = default;

    [[nodiscard]] virtual std::expected<void, StarException> construct(Json const& config,
                                                                       Widget& widget);
    [[nodiscard]] std::expected<void, StarException> construct_temporary(Json const& config,
                                                                         Widget& widget);
    void register_callback(String const& name, WidgetCallbackFunc callback);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    make_single(String const& name, Json const& config);
protected:
    [[nodiscard]] virtual std::expected<WidgetConstructResult, StarException>
    dispatch(String const& type, String const& name, Json const& config);
    [[nodiscard]] std::expected<void, StarException> construct_impl(Json const& config,
                                                                    Widget& widget);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    finish_widget_(std::shared_ptr<Widget> widget, String const& name, Json const& config);

    // Parents
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    stack_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    scroll_area_handler(String const& name, Json const& config);

    // Interactive
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    radio_group_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    button_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    spinner_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    textbox_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    item_slot_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    item_grid_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    list_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    slider_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    large_char_plate_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    tab_set_handler(String const& name, Json const& config);

    // Non-interactive
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    widget_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    image_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    image_stretch_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    portrait_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    label_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    canvas_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    fuel_gauge_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    progress_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    container_handler(String const& name, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    layout_handler(String const& name, Json const& config);

    // Utilities
    [[nodiscard]] std::expected<void, StarException>
    apply_common_(Widget& widget, Json const& config, bool getChildren = true);
    [[nodiscard]] std::expected<ImageStretchSet, StarException>
    parse_image_stretch_set(Json const& config);

    GuiContext& context;
    std::weak_ptr<Pane> ownerPane_;
    StringMap<WidgetCallbackFunc> callbacks;
private:
    [[nodiscard]] std::expected<void, StarException>
    collect_widgets_(Json const& config, List<WidgetConstructResult>& widgets);
    [[nodiscard]] std::expected<void, StarException>
    construct_root_(Json const& config, Widget& widget, bool retainOwner);
    [[nodiscard]] std::expected<std::shared_ptr<Widget>, StarException>
    construct_page_(Json const& children);
    class ButtonBatch;
    std::optional<std::reference_wrapper<ButtonBatch>> buttonBatch_;
};

}  // namespace Star

export module star.widget_parsing;

export namespace Star {
using ::Star::WidgetParserExceptionTag;
using ::Star::WidgetConstructResult;
using ::Star::WidgetParser;
using ::Star::Widget;
using ::Star::Pane;
using ::Star::WidgetParserException;
}  // namespace Star
