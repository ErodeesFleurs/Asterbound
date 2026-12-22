module;
import star.game_test;
#include "gtest/gtest.h"

#if defined(__linux__)
import star.application;

namespace Star::frontend_test {
using SurfaceScenario = void(GameTest&, Application const&);
void run_surface_scenario(GameTest& fixture, SurfaceScenario& scenario,
                          char const* audioDriver = "dummy");
}  // namespace Star::frontend_test
#endif

export module star.frontend_test;
import std;
import star.input_event;
import star.format;
import star.json;
import star.string;
import star.root;
import star.configuration;
import star.gui_context;
import star.widget;
import star.text_box_widget;
import star.base_script_pane;
import star.lua;
import star.lua_root;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.pane;
import star.game_types;
import star.file;
import star.logging;
import star.renderer;
import star.mixer;
#if defined(__linux__)
import star.application_controller;
import star.input;
#endif

export namespace Star::frontend_test {

#if defined(__linux__)
using ::Star::frontend_test::SurfaceScenario;
using ::Star::frontend_test::run_surface_scenario;

std::expected<std::shared_ptr<GuiContext>, StarException>
make_creation_context(Root& root, Application const& application, Input& input) {
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!context)
        return std::unexpected(std::move(context.error()));
    (*context)->bind_input(input);
    if (auto initialized = (*context)->render_init(application.renderer()); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return context;
}
#endif

auto create_private_overlay_root(Root::Settings settings, String const& directory,
                                 String const& overlay, String runtimeConfig) {
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = std::move(runtimeConfig);
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(settings);
}

std::expected<std::shared_ptr<GuiContext>, StarException> text_editor_context(GameTest& fixture) {
    auto configuration = fixture.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto configured = (*configuration)->set("bindings", JsonObject{});
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return GuiContext::create(fixture.root(), {}, {});
}

std::expected<std::shared_ptr<TextBoxWidget>, StarException> text_editor(GuiContext& context,
                                                                         String const& text) {
    return TextBoxWidget::create(context, text, "",
                                 [](Widget&) -> std::expected<void, StarException> { return {}; });
}

void send_editor_event(TextBoxWidget& editor, InputEvent const& event) {
    auto handled = editor.send_event(event);
    ASSERT_TRUE(handled) << handled.error().what();
    EXPECT_TRUE(*handled);
}

class ScriptTestPane : public BaseScriptPane {
public:
    using BaseScriptPane::build_script_tooltip;
    using BaseScriptPane::construct;
    using BaseScriptPane::reader;
    static std::expected<std::shared_ptr<ScriptTestPane>, StarException>
    create(GuiContext& context, bool interactive = true) {
        return create(context, JsonObject{{"gui", JsonObject{}}, {"interactive", interactive}});
    }
    static std::expected<std::shared_ptr<ScriptTestPane>, StarException> create(GuiContext& context,
                                                                                Json config) {
        auto pane = std::shared_ptr<ScriptTestPane>(new ScriptTestPane(context));
        auto configured = pane->init(std::move(config));
        if (!configured)
            return std::unexpected(std::move(configured.error()));
        return pane;
    }
    std::expected<std::optional<Json>, StarException> evaluate(String const& code) {
        return script.eval<Json>(code);
    }
    bool scripts_initialized() const {
        return script.initialized();
    }
private:
    explicit ScriptTestPane(GuiContext& context) : BaseScriptPane(context) {}
};

}  // namespace Star::frontend_test
