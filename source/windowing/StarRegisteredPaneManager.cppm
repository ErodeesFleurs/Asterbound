module;
import std;
import star.format;
import star.casting;
import star.list;
import star.map;
import star.output_proxy;
import star.widget;
import star.pane;
import star.pane_manager;

namespace Star {

// This class inherits PaneManager to allow for registered panes that are kept
// internally by the class even when dismissed.  They can be displayed,
// dismissed, and toggled between the two without being lost.
template <typename KeyT>
class RegisteredPaneManager : public PaneManager {
public:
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
    [[nodiscard]] std::expected<void, StarException> replace_pane(KeyT const& paneId,
                                                                  PaneLayer layer,
                                                                  std::shared_ptr<Pane> pane,
                                                                  DismissCallback onDismiss = {});
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    deregister_pane(KeyT const& paneId);
    // Registrations created by dismissal callbacks are outside this batch.
    [[nodiscard]] std::expected<void, StarException> deregister_all_panes();

    template <typename T = Pane>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    registered_pane(KeyT const& paneId) const;
    template <typename T = Pane>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    maybe_registered_pane(KeyT const& paneId) const;

    // Returns true only for a new display.
    [[nodiscard]] std::expected<bool, StarException> display_registered_pane(KeyT const& paneId);
    [[nodiscard]] std::expected<bool, StarException>
    registered_pane_is_displayed(KeyT const& paneId) const;

    // Returns true only if a display was dismissed.
    [[nodiscard]] std::expected<bool, StarException> dismiss_registered_pane(KeyT const& paneId);

    // Returns whether the pane is now displayed.
    [[nodiscard]] std::expected<bool, StarException> toggle_registered_pane(KeyT const& paneId);
private:
    struct PaneInfo {
        PaneLayer layer;
        std::shared_ptr<Pane> pane;
        DismissCallback dismissCallback;
        std::uint64_t generation;
    };
    using Registrations = HashMap<KeyT, PaneInfo>;

    [[nodiscard]] std::expected<std::reference_wrapper<PaneInfo const>, StarException>
    get_registered_pane_info_(KeyT const& paneId) const;
    [[nodiscard]] std::expected<bool, StarException> display_registered_(PaneInfo const& info);
    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    deregister_(typename Registrations::iterator position);

    Registrations registeredPanes_;
    std::uint64_t generation_{};
};

template <typename KeyT>
template <typename T>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
RegisteredPaneManager<KeyT>::registered_pane(KeyT const& paneId) const {
    auto pane = maybe_registered_pane<T>(paneId);
    if (!pane || *pane)
        return pane;
    return std::unexpected(GuiException::format("No pane named '{}' found in RegisteredPaneManager",
                                                Star::output_any(paneId)));
}

template <typename KeyT>
template <typename T>
[[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
RegisteredPaneManager<KeyT>::maybe_registered_pane(KeyT const& paneId) const {
    auto info = registeredPanes_.find_ref(paneId);
    if (!info)
        return std::shared_ptr<T>{};
    if constexpr (std::same_as<T, Pane>)
        return info->get().pane;
    else
        return convert<T>(info->get().pane);
}

template <typename KeyT>
[[nodiscard]] std::expected<void, StarException>
RegisteredPaneManager<KeyT>::register_pane(KeyT paneId, PaneLayer paneLayer,
                                           std::shared_ptr<Pane> pane, DismissCallback onDismiss) {
    if (!pane)
        return std::unexpected(GuiException("Cannot register a null pane"));
    auto [position, inserted] =
        registeredPanes_.try_emplace(std::move(paneId), paneLayer, std::move(pane),
                                     std::move(onDismiss), ++generation_);
    if (!inserted)
        return std::unexpected(
            GuiException(Star::format("Registered pane with name '{}' registered a second time in "
                                      "RegisteredPaneManager::registerPane",
                                      Star::output_any(position->first))));
    return {};
}

template <typename KeyT>
std::expected<void, StarException>
RegisteredPaneManager<KeyT>::replace_pane(KeyT const& paneId, PaneLayer layer,
                                          std::shared_ptr<Pane> pane, DismissCallback onDismiss) {
    if (!pane)
        return std::unexpected(GuiException("Cannot register a null pane"));
    auto position = registeredPanes_.find(paneId);
    if (position == registeredPanes_.end())
        return std::unexpected(
            GuiException::format("Cannot replace missing pane '{}'", Star::output_any(paneId)));
    // Keep the old registration for retry. A dismissal may replace even the same object.
    auto const generation = position->second.generation;
    auto dismissed = dismiss_if_displayed(position->second.pane);
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    if (*dismissed) {
        position = registeredPanes_.find(paneId);
        if (position == registeredPanes_.end() || position->second.generation != generation ||
            is_displayed(position->second.pane))
            return std::unexpected(GuiException("Pane changed during replacement"));
    }
    PaneInfo replacement{layer, std::move(pane), std::move(onDismiss), ++generation_};
    std::swap(position->second, replacement);
    return {};
}

template <typename KeyT>
[[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
RegisteredPaneManager<KeyT>::deregister_pane(KeyT const& paneId) {
    auto position = registeredPanes_.find(paneId);
    if (position != registeredPanes_.end())
        return deregister_(position);
    return std::unexpected(GuiException(
        Star::format("No pane named '{}' found in RegisteredPaneManager::deregisterPane",
                     Star::output_any(paneId))));
}

template <typename KeyT>
[[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
RegisteredPaneManager<KeyT>::deregister_(typename Registrations::iterator position) {
    auto info = std::move(position->second);
    registeredPanes_.erase(position);
    if (auto dismissed = dismiss_if_displayed(info.pane); !dismissed)
        return std::unexpected(std::move(dismissed.error()));
    return std::move(info.pane);
}

template <typename KeyT>
[[nodiscard]] std::expected<void, StarException>
RegisteredPaneManager<KeyT>::deregister_all_panes() {
    if (registeredPanes_.empty())
        return {};
    // New registrations and replacements always receive a later generation.
    auto const cutoff = generation_;
    for (auto const& key : registeredPanes_.keys()) {
        auto position = registeredPanes_.find(key);
        if (position == registeredPanes_.end() || position->second.generation > cutoff)
            continue;
        auto deregistered = deregister_(position);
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
    if (is_displayed(paneInfo->get().pane))
        return false;
    return display_registered_(paneInfo->get());
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::display_registered_(PaneInfo const& info) {
    return display_known_absent(info.layer, info.pane, info.dismissCallback).transform([] {
        return true;
    });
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
    return dismiss_if_displayed(paneInfo->get().pane);
}

template <typename KeyT>
[[nodiscard]] std::expected<bool, StarException>
RegisteredPaneManager<KeyT>::toggle_registered_pane(KeyT const& paneId) {
    auto paneInfo = get_registered_pane_info_(paneId);
    if (!paneInfo)
        return std::unexpected(std::move(paneInfo.error()));
    auto dismissed = dismiss_if_displayed(paneInfo->get().pane);
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    if (*dismissed)
        return false;
    // Only the absent path ran no callbacks, so the registration is still valid.
    return display_registered_(paneInfo->get());
}

template <typename KeyT>
[[nodiscard]] std::expected<
    std::reference_wrapper<typename RegisteredPaneManager<KeyT>::PaneInfo const>, StarException>
RegisteredPaneManager<KeyT>::get_registered_pane_info_(KeyT const& paneId) const {
    if (auto p = registeredPanes_.find_ref(paneId))
        return *p;
    return std::unexpected(GuiException(
        Star::format("No registered pane with name '{}' found in RegisteredPaneManager",
                     Star::output_any(paneId))));
}
}  // namespace Star

export module star.registered_pane_manager;

export namespace Star {
using ::Star::RegisteredPaneManager;
}
