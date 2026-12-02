module;
import std;
import star.format;
import star.json;

import star.game_types;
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
import star.set;
import star.audio;
import star.map;
import star.ordered_map;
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
import star.game_timers;
import star.pane_manager;

import star.output_proxy;
namespace Star {

// This class inherits PaneManager to allow for registered panes that are kept
// internally by the class even when dismissed.  They can be displayed,
// dismissed, and toggled between the two without being lost.
template <typename KeyT>
class RegisteredPaneManager : public PaneManager {
public:
    using Key = KeyT;

    explicit RegisteredPaneManager(GuiContext& context) : PaneManager(context) {}

    [[nodiscard]] std::expected<void, StarException> initialize() {
        return initialize_pane_manager();
    }

    [[nodiscard]] static std::expected<std::shared_ptr<RegisteredPaneManager>, StarException>
    create(GuiContext& context) {
        auto manager = std::make_shared<RegisteredPaneManager>(context);
        auto initialized = manager->initialize();
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
        return manager;
    }

    [[nodiscard]] std::expected<void, StarException> register_pane(KeyT paneId, PaneLayer paneLayer,
                                                                   std::shared_ptr<Pane> pane,
                                                                   DismissCallback onDismiss = {});
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    deregister_pane(KeyT const& paneId);
    [[nodiscard]] std::expected<void, StarException> deregister_all_panes();

    template <typename T = Pane>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    registered_pane(KeyT const& paneId) const;
    template <typename T = Pane>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    maybe_registered_pane(KeyT const& paneId) const;

    // Displays a registred pane if it is not already displayed.  Returns true
    // if it is newly displayed.
    [[nodiscard]] std::expected<bool, StarException> display_registered_pane(KeyT const& paneId);
    [[nodiscard]] std::expected<bool, StarException>
    registered_pane_is_displayed(KeyT const& paneId) const;

    // Dismisses a registred pane if it is displayed.  Returns true if it
    // has been dismissed.
    [[nodiscard]] std::expected<bool, StarException> dismiss_registered_pane(KeyT const& paneId);

    // Returns whether the pane is now displayed.
    [[nodiscard]] std::expected<bool, StarException> toggle_registered_pane(KeyT const& paneId);
private:
    struct PaneInfo {
        PaneLayer layer;
        std::shared_ptr<Pane> pane;
        DismissCallback dismissCallback;
    };

    [[nodiscard]] std::expected<std::reference_wrapper<PaneInfo const>, StarException>
    get_registered_pane_info_(KeyT const& paneId) const;

    // Map of registered panes by name.
    HashMap<KeyT, PaneInfo> registeredPanes_;
};

template <typename KeyT>
template <typename T>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
RegisteredPaneManager<KeyT>::registered_pane(KeyT const& paneId) const {
    if (auto v = registeredPanes_.find_ref(paneId))
        return convert<T>(v->get().pane);
    return std::unexpected(
        GuiException(Star::format("No pane named '{}' found in RegisteredPaneManager",
                                  Star::output_any(paneId))));
}

template <typename KeyT>
template <typename T>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
RegisteredPaneManager<KeyT>::maybe_registered_pane(KeyT const& paneId) const {
    if (auto v = registeredPanes_.find_ref(paneId))
        return convert<T>(v->get().pane);
    return std::shared_ptr<T>{};
}

template <typename KeyT>
[[nodiscard]] std::expected<void, StarException>
RegisteredPaneManager<KeyT>::register_pane(KeyT paneId, PaneLayer paneLayer,
                                           std::shared_ptr<Pane> pane, DismissCallback onDismiss) {
    if (!registeredPanes_
             .insert(std::move(paneId),
                     {std::move(paneLayer), std::move(pane), std::move(onDismiss)})
             .second)
        return std::unexpected(
            GuiException(Star::format("Registered pane with name '{}' registered a second time in "
                                      "RegisteredPaneManager::registerPane",
                                      Star::output_any(paneId))));
    return {};
}

template <typename KeyT>
[[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
RegisteredPaneManager<KeyT>::deregister_pane(KeyT const& paneId) {
    if (auto v = registeredPanes_.try_extract_value(paneId)) {
        if (is_displayed(v->pane)) {
            auto dismissed = dismiss_pane(v->pane);
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
        return v->pane;
    }
    return std::unexpected(GuiException(
        Star::format("No pane named '{}' found in RegisteredPaneManager::deregisterPane",
                     Star::output_any(paneId))));
}

template <typename KeyT>
[[nodiscard]] std::expected<void, StarException>
RegisteredPaneManager<KeyT>::deregister_all_panes() {
    for (auto const& k : registeredPanes_.keys()) {
        auto deregistered = deregister_pane(k);
        if (!deregistered)
            return std::unexpected(std::move(deregistered.error()));
    }
    return {};
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::display_registered_pane(KeyT const& paneId) {
    auto paneInfo = get_registered_pane_info_(paneId);
    if (!paneInfo)
        return std::unexpected(std::move(paneInfo.error()));
    if (!is_displayed(paneInfo->get().pane)) {
        auto displayed = display_pane(paneInfo->get().layer, paneInfo->get().pane,
                                      paneInfo->get().dismissCallback);
        if (!displayed)
            return std::unexpected(std::move(displayed.error()));
        return true;
    }
    return false;
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::registered_pane_is_displayed(KeyT const& paneId) const {
    auto paneInfo = get_registered_pane_info_(paneId);
    if (!paneInfo)
        return std::unexpected(std::move(paneInfo.error()));
    return is_displayed(paneInfo->get().pane);
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::dismiss_registered_pane(KeyT const& paneId) {
    auto paneInfo = get_registered_pane_info_(paneId);
    if (!paneInfo)
        return std::unexpected(std::move(paneInfo.error()));
    if (is_displayed(paneInfo->get().pane)) {
        auto dismissed = dismiss_pane(paneInfo->get().pane);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
        return true;
    }
    return false;
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::toggle_registered_pane(KeyT const& paneId) {
    auto displayed = registered_pane_is_displayed(paneId);
    if (!displayed)
        return std::unexpected(std::move(displayed.error()));
    if (*displayed) {
        auto dismissed = dismiss_registered_pane(paneId);
        if (!dismissed)
            return std::unexpected(std::move(dismissed.error()));
        return false;
    }
    auto shown = display_registered_pane(paneId);
    if (!shown)
        return std::unexpected(std::move(shown.error()));
    return true;
}

template <typename KeyT>
[[nodiscard]] std::expected<
    std::reference_wrapper<typename RegisteredPaneManager<KeyT>::PaneInfo const>, StarException>
RegisteredPaneManager<KeyT>::get_registered_pane_info_(KeyT const& paneId) const {
    if (auto p = registeredPanes_.find_ref(paneId))
        return *p;
    return std::unexpected(GuiException(
        Star::format("No registered pane with name '{}' found in  RegisteredPaneManager",
                     Star::output_any(paneId))));
}
}  // namespace Star

export module star.registered_pane_manager;

export namespace Star {
using ::Star::RegisteredPaneManager;
}
