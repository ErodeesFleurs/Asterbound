module;
import std;
import star.format;
import star.type_identity;
import star.list;
import star.map;
import star.widget;

namespace Star {

class ButtonWidget;

// Interactive changes are exclusive; silent set_checked() writes need not be.
class ButtonGroup {
public:
    // Also the first automatic ID. Membership is determined by the group link.
    static constexpr int NO_BUTTON = -1;

    ButtonGroup() = default;
    ButtonGroup(ButtonGroup const&) = delete;
    ButtonGroup& operator=(ButtonGroup const&) = delete;

    void set_callback(WidgetCallbackFunc callback);

    [[nodiscard]] std::optional<std::reference_wrapper<ButtonWidget>> button(int id) const;
    [[nodiscard]] List<std::reference_wrapper<ButtonWidget>> buttons() const;
    [[nodiscard]] std::size_t button_count() const {
        return buttons_.size();
    }
    [[nodiscard]] int id(ButtonWidget const& button) const;

    // Inspect in ID order without mutating the group. Select only after this returns.
    template <typename Predicate>
    [[nodiscard]] std::expected<std::optional<int>, StarException>
    find_button_id(Predicate&& predicate) const {
        for (auto const& [id, link] : buttons_) {
            if (auto button = link.lock()) {
                auto matches = predicate(*button);
                if (!matches)
                    return std::unexpected(std::move(matches.error()));
                if (*matches)
                    return id;
            }
        }
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> select(int id);
    [[nodiscard]] std::optional<std::reference_wrapper<ButtonWidget>> checked_button() const;
    [[nodiscard]] int checked_id() const;

    [[nodiscard]] bool toggle() const {
        return toggle_;
    }
    void set_toggle(bool toggleMode) {
        toggle_ = toggleMode;
    }

private:
    friend class ButtonWidget;

    [[nodiscard]] std::expected<int, StarException> register_button_(ButtonWidget& button, int id);
    void unregister_button_(ButtonWidget const& button);
    void invalidate_selection_();
    [[nodiscard]] std::expected<void, StarException>
    check_(std::shared_ptr<ButtonWidget> const& button);

    // After silent writes, a query can cache the first match without forgetting
    // that the next exclusive change must clear *all* checked members.
    enum class Selection { Exclusive, Dirty, Multiple };

    std::shared_ptr<WidgetCallbackFunc const> callback_;
    Map<int, std::weak_ptr<ButtonWidget>> buttons_;
    mutable std::weak_ptr<ButtonWidget> checkedButton_;
    mutable Selection selection_ = Selection::Exclusive;
    bool toggle_ = false;
};

class ButtonGroupWidget : public ButtonGroup, public Widget {
public:
    void query_type(TypeQuery& query) const noexcept override {
        // ButtonGroup is a non-polymorphic sibling, not a query-protocol base.
        if (query.match(static_cast<ButtonGroup const&>(*this)))
            return;
        query_type_of<ButtonGroupWidget, Widget>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<ButtonGroupWidget>();
    }

    explicit ButtonGroupWidget(GuiContext& context) : Widget(context) {}
};
}  // namespace Star

export module star.button_group;

export namespace Star {
using ::Star::ButtonGroup;
using ::Star::ButtonGroupWidget;
using ::Star::ButtonWidget;
}  // namespace Star
