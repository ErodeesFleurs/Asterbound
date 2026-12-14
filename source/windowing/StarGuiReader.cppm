module;
import std;
import star.format;
import star.json;

import star.string;
import star.gui_context;
import star.widget_parsing;

namespace Star {

struct GUIBuilderExceptionTag {
    static constexpr std::string_view name() {
        return "GUIBuilderException";
    }
};
using GUIBuilderException = StarError<GUIBuilderExceptionTag, StarException>;

class GuiReader : public WidgetParser {
public:
    using WidgetParser::WidgetParser;
protected:
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    dispatch(String const& type, String const& name, Json const& config) override;
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    title_handler(String const& unused, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    pane_feature_handler(String const& unused, Json const& config);
    [[nodiscard]] std::expected<WidgetConstructResult, StarException>
    background_handler(String const& unused, Json const& config);
};

}  // namespace Star

export module star.gui_reader;

export namespace Star {
using ::Star::GUIBuilderExceptionTag;
using ::Star::GuiReader;
using ::Star::GUIBuilderException;
}  // namespace Star
