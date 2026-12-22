import std;
import star.ai_database;
import star.ai_interface;
import star.ai_types;
import star.animation;
import star.assets;
import star.audio;
import star.button_widget;
import star.canvas_widget;
import star.client_context;
import star.drawable;
import star.format;
import star.gui_context;
import star.gui_reader;
import star.image_stretch_widget;
import star.image_widget;
import star.json;
import star.label_widget;
import star.list;
import star.list_widget;
import star.mixer;
import star.ordered_set;
import star.pane;
import star.player;
import star.player_companions;
import star.player_types;
import star.content_runtime;
import star.stack_widget;
import star.string;
import star.text;
import star.universe_client;
import star.uuid;
import star.vector;
import star.warping;
import star.widget;
import star.widget_parsing;

namespace Star {

AiInterface::AiInterface(ConstructionKey, GuiContext& guiContext,
                         std::shared_ptr<UniverseClient> client, AiDatabase const& database,
                         Animation staticAnimation, Animation scanlineAnimation,
                         Animation faceAnimation)
    : Pane(guiContext),
      currentPage_(AiPages::StatusPage),
      client_(std::move(client)),
      publication_(guiContext.content().publication()),
      charactersPerSecond_(database.characters_per_second()),
      staticAnimation_(std::move(staticAnimation)),
      scanlineAnimation_(std::move(scanlineAnimation)),
      faceAnimation_("", std::move(faceAnimation)) {}

std::expected<std::shared_ptr<AiInterface>, StarException>
AiInterface::create(GuiContext& guiContext, std::shared_ptr<UniverseClient> client) {
    auto binding = guiContext.content().pin();
    auto database = binding.snapshot().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto staticAnimation = (*database)->static_animation(client->main_player()->ship_species());
    if (!staticAnimation)
        return std::unexpected(std::move(staticAnimation.error()));
    auto faceAnimation = Animation::create(guiContext.root());
    if (!faceAnimation)
        return std::unexpected(std::move(faceAnimation.error()));
    auto scanlineAnimation = (*database)->scanline_animation();
    auto pane =
        std::make_shared<AiInterface>(ConstructionKey{}, guiContext, std::move(client), **database,
                                      std::move(*staticAnimation), std::move(scanlineAnimation),
                                      std::move(*faceAnimation));
    auto initialized = pane->initialize_pane();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    initialized = pane->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException> AiInterface::initialize_() {
    auto assetsResult = context().content().get<Assets>();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto const& assets = *assetsResult;
    auto config = assets->json("/interface/ai/ai.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    GuiReader reader(context());
    reader.register_callback("close", [this](Widget&) -> std::expected<void, StarException> {
        dismiss();
        return {};
    });
    reader.register_callback("missionItemList", [this](Widget&) { return select_mission_(); });
    reader.register_callback("startMission", [this](Widget&) { return start_mission_(); });
    reader.register_callback("crewItemList", [this](Widget&) -> std::expected<void, StarException> {
        if (currentPage_ != AiPages::CrewList ||
            crewListWidget_->selected_item() >= crewListWidget_->list_size())
            return {};
        return show_crew_(ListAction::Refresh);
    });
    reader.register_callback("dismissRecruit", [this](Widget&) { return dismiss_recruit_(); });
    reader.register_callback("showMissions",
                             [this](Widget&) { return show_missions_(ListAction::Open); });
    reader.register_callback("showCrew", [this](Widget&) { return show_crew_(ListAction::Open); });
    reader.register_callback("goBack", [this](Widget&) { return go_back_(); });
    auto layout = config->get("guiConfig");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    auto constructed = reader.construct(*layout, *this);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));

    auto mainStack = fetch_child<StackWidget>("mainStack");
    if (!mainStack)
        return std::unexpected(std::move(mainStack.error()));
    mainStack_ = std::move(*mainStack);
    auto missionStack = find_child<StackWidget>("missionStack");
    if (!missionStack)
        return std::unexpected(std::move(missionStack.error()));
    missionStack_ = std::move(*missionStack);
    auto crewStack = find_child<StackWidget>("crewStack");
    if (!crewStack)
        return std::unexpected(std::move(crewStack.error()));
    crewStack_ = std::move(*crewStack);
    // SAIL refreshes its lists and speech explicitly on navigation.
    for (auto const& stack : {std::ref(mainStack_), std::ref(missionStack_), std::ref(crewStack_)})
        if (stack.get())
            stack.get()->set_pause_hidden_pages(true);
    auto leftPadding = config->get<std::int64_t>("breadcrumbLeftPadding");
    if (!leftPadding)
        return std::unexpected(std::move(leftPadding.error()));
    breadcrumbLeftPadding_ = *leftPadding;
    auto rightPadding = config->get<std::int64_t>("breadcrumbRightPadding");
    if (!rightPadding)
        return std::unexpected(std::move(rightPadding.error()));
    breadcrumbRightPadding_ = *rightPadding;
    auto homeBg = fetch_child<ImageStretchWidget>("homeBreadcrumbBg");
    if (!homeBg)
        return std::unexpected(std::move(homeBg.error()));
    homeBreadcrumbBackground_ = std::move(*homeBg);
    auto pageBg = fetch_child<ImageStretchWidget>("pageBreadcrumbBg");
    if (!pageBg)
        return std::unexpected(std::move(pageBg.error()));
    pageBreadcrumbBackground_ = std::move(*pageBg);
    auto itemBg = fetch_child<ImageStretchWidget>("itemBreadcrumbBg");
    if (!itemBg)
        return std::unexpected(std::move(itemBg.error()));
    itemBreadcrumbBackground_ = std::move(*itemBg);
    auto home = fetch_child<LabelWidget>("homeBreadcrumb");
    if (!home)
        return std::unexpected(std::move(home.error()));
    homeBreadcrumbWidget_ = std::move(*home);
    auto page = fetch_child<LabelWidget>("pageBreadcrumb");
    if (!page)
        return std::unexpected(std::move(page.error()));
    pageBreadcrumbWidget_ = std::move(*page);
    auto item = fetch_child<LabelWidget>("itemBreadcrumb");
    if (!item)
        return std::unexpected(std::move(item.error()));
    itemBreadcrumbWidget_ = std::move(*item);
    auto canvas = find_child<CanvasWidget>("aiFaceCanvas");
    if (!canvas)
        return std::unexpected(std::move(canvas.error()));
    aiFaceCanvasWidget_ = std::move(*canvas);
    auto missions = find_child<ListWidget>("missionItemList");
    if (!missions)
        return std::unexpected(std::move(missions.error()));
    missionListWidget_ = std::move(*missions);
    auto crew = find_child<ListWidget>("crewItemList");
    if (!crew)
        return std::unexpected(std::move(crew.error()));
    crewListWidget_ = std::move(*crew);
    auto showMissions = find_child<ButtonWidget>("showMissions");
    if (!showMissions)
        return std::unexpected(std::move(showMissions.error()));
    showMissionsButton_ = std::move(*showMissions);
    auto showCrew = find_child<ButtonWidget>("showCrew");
    if (!showCrew)
        return std::unexpected(std::move(showCrew.error()));
    showCrewButton_ = std::move(*showCrew);
    auto back = find_child<ButtonWidget>("backButton");
    if (!back)
        return std::unexpected(std::move(back.error()));
    backButton_ = std::move(*back);
    auto missionName = find_child<LabelWidget>("missionName");
    if (!missionName)
        return std::unexpected(std::move(missionName.error()));
    missionNameLabel_ = std::move(*missionName);
    auto missionIcon = find_child<ImageWidget>("missionIcon");
    if (!missionIcon)
        return std::unexpected(std::move(missionIcon.error()));
    missionIcon_ = std::move(*missionIcon);
    auto start = find_child<ButtonWidget>("startMission");
    if (!start)
        return std::unexpected(std::move(start.error()));
    auto recruitName = find_child<LabelWidget>("recruitName");
    if (!recruitName)
        return std::unexpected(std::move(recruitName.error()));
    recruitNameLabel_ = std::move(*recruitName);
    auto recruitIcon = find_child<ImageWidget>("recruitIcon");
    if (!recruitIcon)
        return std::unexpected(std::move(recruitIcon.error()));
    recruitIcon_ = std::move(*recruitIcon);
    auto dismissRecruit = find_child<ButtonWidget>("dismissRecruit");
    if (!dismissRecruit)
        return std::unexpected(std::move(dismissRecruit.error()));
    species_ = client_->main_player()->ship_species();
    auto missionBreadcrumb = config->get<String>("missionBreadcrumbText");
    if (!missionBreadcrumb)
        return std::unexpected(std::move(missionBreadcrumb.error()));
    missionBreadcrumbText_ = std::move(*missionBreadcrumb);
    auto missionDeploy = config->get<String>("missionDeployText");
    if (!missionDeploy)
        return std::unexpected(std::move(missionDeploy.error()));
    missionDeployText_ = std::move(*missionDeploy);
    auto crewBreadcrumb = config->get<String>("crewBreadcrumbText");
    if (!crewBreadcrumb)
        return std::unexpected(std::move(crewBreadcrumb.error()));
    crewBreadcrumbText_ = std::move(*crewBreadcrumb);
    auto recruitNameText = config->get<String>("defaultRecruitName");
    if (!recruitNameText)
        return std::unexpected(std::move(recruitNameText.error()));
    defaultRecruitName_ = std::move(*recruitNameText);
    auto description = config->get<String>("defaultRecruitDescription");
    if (!description)
        return std::unexpected(std::move(description.error()));
    defaultRecruitDescription_ = std::move(*description);
    return {};
}

std::expected<void, StarException> AiInterface::refresh_assets_(ContentSnapshot const& content) {
    if (publication_ == content.publication())
        return {};
    auto database = content.get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto staticAnimation = (*database)->static_animation(species_);
    if (!staticAnimation)
        return std::unexpected(std::move(staticAnimation.error()));
    staticAnimation_ = std::move(*staticAnimation);
    scanlineAnimation_ = (*database)->scanline_animation();
    charactersPerSecond_ = (*database)->characters_per_second();
    faceAnimation_.first.clear();
    missionRows_.reset();
    crewRows_.reset();
    if (chatterSound_) {
        chatterSound_->stop();
        chatterSound_.reset();
    }
    publication_ = content.publication();
    return {};
}

std::expected<void, StarException> AiInterface::update(float dt) {
    if (!client_->player_on_own_ship())
        dismiss();
    auto binding = context().content().pin();
    auto result = Pane::update(dt);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (auto refreshed = refresh_assets_(binding.snapshot()); !refreshed)
        return refreshed;
    staticAnimation_.update(dt);
    scanlineAnimation_.update(dt);

    static String const idle("idle");
    if (speech_) {
        auto& speech = *speech_;
        if (speech.progress < speech.length)
            speech.progress += speech.speedModifier * charactersPerSecond_ * dt;
        bool speaking = speech.progress < speech.length;
        unsigned visible =
            speaking ? static_cast<unsigned>(std::max(0.0f, speech.progress)) : speech.length;
        if (speech.label->get_text_char_limit() != visible) {
            result = speech.label->set_text_char_limit(visible);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        result = set_face_animation_(speaking ? speech.animation : idle);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (speaking) {
            if (!chatterSound_ || chatterSound_->finished()) {
                auto assets = binding.snapshot().get<Assets>();
                if (!assets)
                    return std::unexpected(std::move(assets.error()));
                auto soundConfig = (*assets)->json("/interface/ai/ai.config:chatterSound");
                if (!soundConfig)
                    return std::unexpected(std::move(soundConfig.error()));
                auto soundName = soundConfig->as<String>();
                if (!soundName)
                    return std::unexpected(std::move(soundName.error()));
                auto sound = (*assets)->audio(*soundName);
                if (!sound)
                    return std::unexpected(std::move(sound.error()));
                auto chatter = AudioInstance::create(**sound);
                if (!chatter)
                    return std::unexpected(std::move(chatter.error()));
                chatterSound_ = std::move(*chatter);
                chatterSound_->set_loops(-1);
                auto played = context().play_audio(chatterSound_);
                if (!played)
                    return std::unexpected(std::move(played.error()));
            }
        } else if (chatterSound_) {
            chatterSound_->stop();
            chatterSound_.reset();
        }
        faceAnimation_.second.update(dt * speech.speedModifier);
    } else {
        result = set_face_animation_(idle);
        if (!result)
            return std::unexpected(std::move(result.error()));
        faceAnimation_.second.update(dt);
        if (chatterSound_) {
            chatterSound_->stop();
            chatterSound_.reset();
        }
    }

    if (currentPage_ == AiPages::MissionList || currentPage_ == AiPages::MissionPage)
        result = show_missions_(ListAction::Refresh);
    else if (currentPage_ == AiPages::CrewList || currentPage_ == AiPages::CrewPage)
        result = show_crew_(ListAction::Refresh);
    if (!result)
        return std::unexpected(std::move(result.error()));
    aiFaceCanvasWidget_->clear();
    auto face = faceAnimation_.second.drawable(1.0f);
    if (!face)
        return std::unexpected(std::move(face.error()));
    aiFaceCanvasWidget_->draw_drawable(std::move(*face), Vec2F(0, 0));
    auto staticDrawable = staticAnimation_.drawable(1.0f);
    if (!staticDrawable)
        return std::unexpected(std::move(staticDrawable.error()));
    aiFaceCanvasWidget_->draw_drawable(std::move(*staticDrawable), Vec2F(0, 0));
    auto scanline = scanlineAnimation_.drawable(1.0f);
    if (!scanline)
        return std::unexpected(std::move(scanline.error()));
    aiFaceCanvasWidget_->draw_drawable(std::move(*scanline), Vec2F(0, 0));
    return {};
}

std::expected<void, StarException> AiInterface::update_breadcrumbs_(AiPages page) {
    bool const detail = page == AiPages::MissionPage || page == AiPages::CrewPage;
    bool const home = page == AiPages::StatusPage;
    if (auto refreshed = homeBreadcrumbWidget_->refresh_layout(); !refreshed)
        return refreshed;
    if (!home) {
        if (auto refreshed = pageBreadcrumbWidget_->refresh_layout(); !refreshed)
            return refreshed;
    }
    if (detail) {
        if (auto refreshed = itemBreadcrumbWidget_->refresh_layout(); !refreshed)
            return refreshed;
    }

    // Home breadcrumb
    auto width = homeBreadcrumbWidget_->size()[0];
    width += breadcrumbLeftPadding_ + breadcrumbRightPadding_;
    homeBreadcrumbBackground_->set_size(Vec2I(width, homeBreadcrumbBackground_->size()[1]));

    // Middle breadcrumb
    if (!home) {
        Vec2I pagePosition = homeBreadcrumbBackground_->position() + Vec2I(width, 0);
        pageBreadcrumbWidget_->set_position(
            Vec2I(pagePosition[0] + breadcrumbLeftPadding_, homeBreadcrumbWidget_->position()[1]));
        pageBreadcrumbBackground_->set_position(pagePosition - Vec2I(breadcrumbRightPadding_, 0));
        width =
            pageBreadcrumbWidget_->size()[0] + (2 * breadcrumbRightPadding_) +
            breadcrumbLeftPadding_;  // Add right padding twice because of the overlap to the left
        pageBreadcrumbBackground_->set_size(Vec2I(width, pageBreadcrumbBackground_->size()[1]));

        // End breadcrumb
        if (detail) {
            Vec2I itemPosition = pageBreadcrumbBackground_->position() + Vec2I(width, 0);
            itemBreadcrumbWidget_->set_position(Vec2I(itemPosition[0] + breadcrumbLeftPadding_,
                                                      homeBreadcrumbWidget_->position()[1]));
            itemBreadcrumbBackground_->set_position(itemPosition -
                                                    Vec2I(breadcrumbRightPadding_, 0));
            width = itemBreadcrumbWidget_->size()[0] + (2 * breadcrumbRightPadding_) +
                    breadcrumbLeftPadding_;
            itemBreadcrumbBackground_->set_size(Vec2I(width, itemBreadcrumbBackground_->size()[1]));
        }
    }

    auto result = showCrewButton_->set_visibility(home);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = showMissionsButton_->set_visibility(home);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = backButton_->set_visibility(!home);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = pageBreadcrumbBackground_->set_visibility(!home);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = pageBreadcrumbWidget_->set_visibility(!home);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = itemBreadcrumbBackground_->set_visibility(detail);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return itemBreadcrumbWidget_->set_visibility(detail);
}

std::expected<void, StarException> AiInterface::displayed() {
    if (!client_->player_on_own_ship())
        return {};
    auto binding = context().content().pin();
    auto result = Pane::displayed();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (auto refreshed = refresh_assets_(binding.snapshot()); !refreshed)
        return refreshed;
    return show_status_();
}

std::expected<void, StarException> AiInterface::dismissed() {
    if (chatterSound_) {
        chatterSound_->stop();
        chatterSound_.reset();
    }
    speech_.reset();
    selectedMission_ = {};
    selectedRecruit_.reset();
    return Pane::dismissed();
}

std::expected<void, StarException> AiInterface::show_status_() {
    auto database = context().content().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto speech = (*database)->ship_status(client_->client_context()->ship_level());
    if (!speech)
        return std::unexpected(std::move(speech.error()));
    currentPage_ = AiPages::StatusPage;
    auto result = set_current_speech_("shipStatusText", std::move(*speech));
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = mainStack_->show_page(0);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return update_breadcrumbs_(currentPage_);
}

std::expected<void, StarException> AiInterface::show_missions_(ListAction action) {
    auto binding = context().content().pin();
    auto const& state = client_->main_player()->ai_state();
    if (action == ListAction::Refresh && currentPage_ == AiPages::MissionPage && selectedMission_ &&
        (state.availableMissions.contains(*selectedMission_) ||
         state.completedMissions.contains(*selectedMission_)))
        return {};
    if (!missionRows_ || !std::ranges::equal(state.availableMissions, missionRows_->available) ||
        !std::ranges::equal(state.completedMissions, missionRows_->completed)) {
        missionRows_.reset();
        auto populated = populate_missions_(state);
        if (!populated)
            return std::unexpected(std::move(populated.error()));
        missionRows_.emplace(state.availableMissions.values(), state.completedMissions.values());
    } else if (action == ListAction::Refresh && currentPage_ == AiPages::MissionList) {
        return {};
    }
    currentPage_ = AiPages::MissionList;
    speech_.reset();
    auto result = pageBreadcrumbWidget_->set_text(missionBreadcrumbText_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = missionListWidget_->clear_selected();
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = mainStack_->show_page(1);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (state.availableMissions.empty() && state.completedMissions.empty()) {
        result = missionStack_->show_page(0);
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto database = binding.snapshot().get<AiDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        result = set_current_speech_("noMissionsText", (*database)->no_missions_speech());
    } else {
        result = missionStack_->show_page(1);
    }
    if (!result)
        return std::unexpected(std::move(result.error()));
    return update_breadcrumbs_(currentPage_);
}

std::expected<void, StarException> AiInterface::select_mission_() {
    std::size_t selectedItem = missionListWidget_->selected_item();
    selectedMission_ = {};
    if (!missionRows_)
        return {};
    if (selectedItem < missionRows_->available.size())
        selectedMission_ = missionRows_->available[selectedItem];
    else if (selectedItem - missionRows_->available.size() < missionRows_->completed.size())
        selectedMission_ = missionRows_->completed[selectedItem - missionRows_->available.size()];
    if (!selectedMission_)
        return {};
    auto binding = context().content().pin();
    auto database = binding.snapshot().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto mission = (*database)->mission(*selectedMission_);
    if (!mission)
        return std::unexpected(std::move(mission.error()));
    auto const& missionText = (*database)->mission_text(mission->get(), species_);
    currentPage_ = AiPages::MissionPage;
    auto result = set_current_speech_("missionText", missionText.selectSpeech);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = missionNameLabel_->set_text(missionText.buttonText);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = missionIcon_->set_image(mission->get().icon);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = itemBreadcrumbWidget_->set_text(missionDeployText_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = missionStack_->show_page(2);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return update_breadcrumbs_(currentPage_);
}

namespace {
bool same_recruit(std::shared_ptr<Companion const> const& left,
                  std::shared_ptr<Companion const> const& right) {
    return left == right || left->to_json() == right->to_json();
}
}  // namespace

std::expected<void, StarException> AiInterface::show_crew_(ListAction action) {
    auto binding = context().content().pin();
    auto crew = client_->main_player()->companions()->category_snapshot("crew");
    if (action == ListAction::Refresh && currentPage_ == AiPages::CrewPage && selectedRecruit_) {
        if (crew == selectedRecruit_->snapshot)
            return {};
        auto const& previous = (*selectedRecruit_->snapshot)[selectedRecruit_->index];
        auto selected = std::ranges::find_if(*crew, [&](auto const& recruit) {
            return same_recruit(recruit, previous);
        });
        if (selected != crew->end()) {
            // The list is hidden. Keep the detail and reconcile its rows when reopened.
            auto index = static_cast<std::size_t>(selected - crew->begin());
            selectedRecruit_.emplace(std::move(crew), index);
            return {};
        }
    }

    bool rowsChanged =
        crewRows_ != crew && (!crewRows_ || !std::ranges::equal(*crewRows_, *crew, same_recruit));
    if (!rowsChanged && action == ListAction::Refresh && currentPage_ == AiPages::CrewList) {
        if (crewRows_ != crew)
            crewRows_ = std::move(crew);
        // A failed selection callback leaves the row selected. Retry the detail.
        return select_recruit_();
    }
    crewRows_.reset();
    if (rowsChanged) {
        auto populated = populate_crew_(*crew);
        if (!populated)
            return std::unexpected(std::move(populated.error()));
    }
    auto result = pageBreadcrumbWidget_->set_text(crewBreadcrumbText_);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = crewListWidget_->clear_selected();
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = mainStack_->show_page(2);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (crew->empty()) {
        result = crewStack_->show_page(0);
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto database = binding.snapshot().get<AiDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        result = set_current_speech_("noCrewText", (*database)->no_crew_speech());
    } else {
        result = crewStack_->show_page(1);
    }
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = update_breadcrumbs_(AiPages::CrewList);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!crew->empty())
        speech_.reset();
    currentPage_ = AiPages::CrewList;
    crewRows_ = std::move(crew);
    selectedRecruit_.reset();
    return {};
}

std::expected<void, StarException> AiInterface::select_recruit_() {
    auto selectedItem = crewListWidget_->selected_item();
    if (currentPage_ != AiPages::CrewList || !crewRows_ || selectedItem >= crewRows_->size())
        return {};
    auto const& recruit = *(*crewRows_)[selectedItem];
    auto description = recruit.description();
    if (!description)
        return std::unexpected(std::move(description.error()));
    auto name = recruit.name();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto const& recruitName = *name ? **name : defaultRecruitName_;
    auto result = recruitNameLabel_->set_text(recruitName);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = recruitIcon_->set_drawables(recruit.portrait());
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = itemBreadcrumbWidget_->set_text(recruitName);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto database = context().content().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    result =
        set_current_speech_("recruitText",
                            {.animation = (*database)->default_animation(),
                             .text = std::move(*description).value_or(defaultRecruitDescription_),
                             .speedModifier = 1.0f});
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = crewStack_->show_page(2);
    if (!result)
        return std::unexpected(std::move(result.error()));
    result = update_breadcrumbs_(AiPages::CrewPage);
    if (!result)
        return std::unexpected(std::move(result.error()));
    currentPage_ = AiPages::CrewPage;
    selectedRecruit_.emplace(crewRows_, selectedItem);
    return {};
}

std::expected<void, StarException> AiInterface::populate_missions_(AiState const& state) {
    auto result = missionListWidget_->clear();
    if (!result)
        return std::unexpected(std::move(result.error()));
    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(state.availableMissions.size() + state.completedMissions.size());
    ListWidget::RowDefaults rowDefaults;
    auto database = context().content().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto addMission = [&](String const& missionName,
                          bool completed) -> std::expected<void, StarException> {
        auto widget = missionListWidget_->construct_widget(rowDefaults);
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto label = (*widget)->fetch_child<LabelWidget>("itemName");
        if (!label)
            return std::unexpected(std::move(label.error()));
        auto icon = (*widget)->fetch_child<ImageWidget>("itemIcon");
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        auto mission = (*database)->mission(missionName);
        if (!mission)
            return std::unexpected(std::move(mission.error()));
        auto image = (*icon)->set_image(mission->get().icon);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto const& missionText = (*database)->mission_text(mission->get(), species_);
        rows.push_back(std::move(*widget));
        return (*label)->set_text(completed ? missionText.repeatButtonText
                                            : missionText.buttonText);
    };
    for (auto const& missionName : state.availableMissions) {
        result = addMission(missionName, false);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    for (auto const& missionName : state.completedMissions) {
        result = addMission(missionName, true);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return missionListWidget_->add_items(rows);
}

std::expected<void, StarException> AiInterface::start_mission_() {
    if (!selectedMission_)
        return {};
    auto binding = context().content().pin();
    auto database = binding.snapshot().get<AiDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto mission = (*database)->mission(*selectedMission_);
    if (!mission)
        return std::unexpected(std::move(mission.error()));
    auto result =
        client_->warp_player(WarpToWorld{InstanceWorldId(mission->get().missionUniqueWorld,
                                                         client_->team_uuid()),
                                         {}},
                             true, mission->get().warpAnimation.value_or("default"),
                             mission->get().warpDeploy.value_or(false));
    if (!result)
        return std::unexpected(std::move(result.error()));
    dismiss();
    return {};
}

std::expected<void, StarException> AiInterface::populate_crew_(CompanionGroup const& crew) {
    auto result = crewListWidget_->clear();
    if (!result)
        return std::unexpected(std::move(result.error()));
    std::vector<std::shared_ptr<Widget>> rows;
    rows.reserve(crew.size());
    ListWidget::RowDefaults rowDefaults;
    for (auto const& recruit : crew) {
        auto widget = crewListWidget_->construct_widget(rowDefaults);
        if (!widget)
            return std::unexpected(std::move(widget.error()));
        auto label = (*widget)->fetch_child<LabelWidget>("itemName");
        if (!label)
            return std::unexpected(std::move(label.error()));
        auto icon = (*widget)->fetch_child<ImageWidget>("itemIcon");
        if (!icon)
            return std::unexpected(std::move(icon.error()));
        result = (*icon)->set_drawables(recruit->portrait());
        if (!result)
            return std::unexpected(std::move(result.error()));
        auto name = recruit->name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        result = (*label)->set_text(std::move(*name).value_or(defaultRecruitName_));
        if (!result)
            return std::unexpected(std::move(result.error()));
        rows.push_back(std::move(*widget));
    }
    return crewListWidget_->add_items(rows);
}

std::expected<void, StarException> AiInterface::dismiss_recruit_() {
    if (currentPage_ != AiPages::CrewPage || !selectedRecruit_)
        return {};
    auto refreshed = show_crew_(ListAction::Refresh);
    if (!refreshed)
        return std::unexpected(std::move(refreshed.error()));
    if (!selectedRecruit_)
        return {};
    auto const& recruit = *(*selectedRecruit_->snapshot)[selectedRecruit_->index];
    auto podUuid = recruit.pod_uuid();
    if (!podUuid)
        return std::unexpected(std::move(podUuid.error()));
    auto result = client_->main_player()->companions()->dismiss_companion("crew", *podUuid);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return show_crew_(ListAction::Open);
}

std::expected<void, StarException> AiInterface::go_back_() {
    if (currentPage_ == AiPages::MissionPage)
        return show_missions_(ListAction::Open);
    if (currentPage_ == AiPages::CrewPage)
        return show_crew_(ListAction::Open);
    if (currentPage_ == AiPages::MissionList || currentPage_ == AiPages::CrewList)
        return show_status_();
    return {};
}

std::expected<void, StarException> AiInterface::set_face_animation_(String const& name) {
    if (faceAnimation_.first != name) {
        auto database = context().content().get<AiDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto animation = (*database)->animation(species_, name);
        if (!animation)
            return std::unexpected(std::move(animation.error()));
        faceAnimation_ = {name, std::move(*animation)};
    }
    return {};
}

std::expected<void, StarException> AiInterface::set_current_speech_(String const& textWidget,
                                                                    AiSpeech speech) {
    auto widget = find_child<LabelWidget>(textWidget);
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    auto length = text::reveal_length(speech.text);
    if (!length)
        return std::unexpected(std::move(length.error()));
    auto result = (*widget)->set_limited_text(std::move(speech.text), 0u);
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto limit =
        static_cast<unsigned>(std::min<std::size_t>(*length, std::numeric_limits<unsigned>::max()));
    speech_.emplace(std::move(*widget), std::move(speech.animation), speech.speedModifier, limit);
    return {};
}

}  // namespace Star
