module;
import std;
import star.type_identity;
import star.format;
import star.string;
import star.audio;

namespace Star {
class UniverseClient;
class AiDatabase;
class ContentSnapshot;
class LabelWidget;
class ImageWidget;
class ImageStretchWidget;
class CanvasWidget;
class ListWidget;
class ButtonWidget;
class StackWidget;
}  // namespace Star

import star.ai_types;
import star.gui_context;
import star.pane;
import star.animation;
import star.player_companions;

namespace Star {

struct AiInterfaceExceptionTag {
    static constexpr std::string_view name() {
        return "AiInterfaceException";
    }
};
using AiInterfaceException = StarError<AiInterfaceExceptionTag, StarException>;

class AiInterface : public Pane {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<AiInterface, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<AiInterface>();
    }

    AiInterface(ConstructionKey, GuiContext& guiContext, std::shared_ptr<UniverseClient> client,
                AiDatabase const& database, Animation staticAnimation, Animation scanlineAnimation,
                Animation faceAnimation);
    [[nodiscard]] static std::expected<std::shared_ptr<AiInterface>, StarException>
    create(GuiContext& guiContext, std::shared_ptr<UniverseClient> client);

    [[nodiscard]] std::expected<void, StarException> update(float dt) override;

    [[nodiscard]] std::expected<void, StarException> displayed() override;
    [[nodiscard]] std::expected<void, StarException> dismissed() override;
private:
    [[nodiscard]] std::expected<void, StarException> initialize_();
    [[nodiscard]] std::expected<void, StarException>
    refresh_assets_(ContentSnapshot const& content);

    enum class AiPages : std::uint8_t { StatusPage, MissionList, MissionPage, CrewList, CrewPage };

    enum class ListAction { Open, Refresh };

    struct MissionRows {
        StringList available;
        StringList completed;
    };

    struct CrewSelection {
        std::shared_ptr<CompanionGroup const> snapshot;
        std::size_t index;
    };

    struct SpeechPlayback {
        std::shared_ptr<LabelWidget> label;
        String animation;
        float speedModifier;
        unsigned length;
        float progress = 0;
    };

    [[nodiscard]] std::expected<void, StarException> update_breadcrumbs_(AiPages page);
    [[nodiscard]] std::expected<void, StarException> show_status_();

    [[nodiscard]] std::expected<void, StarException> populate_missions_(AiState const& state);
    [[nodiscard]] std::expected<void, StarException> show_missions_(ListAction action);
    [[nodiscard]] std::expected<void, StarException> select_mission_();
    [[nodiscard]] std::expected<void, StarException> start_mission_();

    [[nodiscard]] std::expected<void, StarException> populate_crew_(CompanionGroup const& crew);
    [[nodiscard]] std::expected<void, StarException> show_crew_(ListAction action);
    [[nodiscard]] std::expected<void, StarException> select_recruit_();
    [[nodiscard]] std::expected<void, StarException> dismiss_recruit_();

    [[nodiscard]] std::expected<void, StarException> go_back_();

    [[nodiscard]] std::expected<void, StarException> set_face_animation_(String const& name);
    [[nodiscard]] std::expected<void, StarException> set_current_speech_(String const& textWidget,
                                                                         AiSpeech speech);

    AiPages currentPage_;

    std::shared_ptr<UniverseClient> client_;
    std::uint64_t publication_;
    float charactersPerSecond_;

    Animation staticAnimation_;
    Animation scanlineAnimation_;
    std::pair<String, Animation> faceAnimation_;

    std::shared_ptr<AudioInstance> chatterSound_;

    std::shared_ptr<StackWidget> mainStack_;
    std::shared_ptr<StackWidget> missionStack_;
    std::shared_ptr<StackWidget> crewStack_;

    std::shared_ptr<ButtonWidget> showMissionsButton_;
    std::shared_ptr<ButtonWidget> showCrewButton_;
    std::shared_ptr<ButtonWidget> backButton_;

    int breadcrumbLeftPadding_;
    int breadcrumbRightPadding_;
    std::shared_ptr<ImageStretchWidget> homeBreadcrumbBackground_;
    std::shared_ptr<ImageStretchWidget> pageBreadcrumbBackground_;
    std::shared_ptr<ImageStretchWidget> itemBreadcrumbBackground_;
    std::shared_ptr<LabelWidget> homeBreadcrumbWidget_;
    std::shared_ptr<LabelWidget> pageBreadcrumbWidget_;
    std::shared_ptr<LabelWidget> itemBreadcrumbWidget_;

    std::shared_ptr<CanvasWidget> aiFaceCanvasWidget_;

    std::shared_ptr<ListWidget> missionListWidget_;
    std::shared_ptr<LabelWidget> missionNameLabel_;
    std::shared_ptr<ImageWidget> missionIcon_;

    std::shared_ptr<ListWidget> crewListWidget_;
    std::shared_ptr<LabelWidget> recruitNameLabel_;
    std::shared_ptr<ImageWidget> recruitIcon_;

    String species_;

    String missionBreadcrumbText_;
    String missionDeployText_;
    String crewBreadcrumbText_;
    String defaultRecruitName_;
    String defaultRecruitDescription_;

    std::optional<MissionRows> missionRows_;
    std::optional<String> selectedMission_;

    std::shared_ptr<CompanionGroup const> crewRows_;
    std::optional<CrewSelection> selectedRecruit_;

    std::optional<SpeechPlayback> speech_;
};

}  // namespace Star

export module star.ai_interface;

export namespace Star {
using ::Star::UniverseClient;
using ::Star::AiDatabase;
using ::Star::LabelWidget;
using ::Star::ImageWidget;
using ::Star::ImageStretchWidget;
using ::Star::CanvasWidget;
using ::Star::ListWidget;
using ::Star::ButtonWidget;
using ::Star::StackWidget;
using ::Star::Companion;
using ::Star::AiInterface;
using ::Star::AiInterfaceExceptionTag;
using ::Star::AiInterfaceException;
}  // namespace Star
