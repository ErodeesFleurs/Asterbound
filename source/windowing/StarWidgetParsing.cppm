module;
import std;
import star.format;
import star.json;

import star.string;
import star.list;
import star.map;
import star.gui_types;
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
    std::shared_ptr<Widget> obj;
    String name;
    float zlevel{};
};

class WidgetParser {
public:
    struct Defaults;
    using RowDefaults = std::shared_ptr<Defaults>;
    [[nodiscard]] std::expected<void, StarException>
    construct_row(Json const& config, Widget& widget, RowDefaults& defaults);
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
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    apply_and_finish_(std::shared_ptr<Widget> widget, String const& name, Json const& config);
    class ParseBatch;
    std::optional<std::reference_wrapper<ParseBatch>> batch_;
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
