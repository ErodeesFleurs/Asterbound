import std;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.stack_widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.map;
import star.pane;
import star.assets;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.player;
import star.player_factory;
import star.renderer;
import star.mixer;
#if defined(__linux__)
import star.application;
import star.application_controller;
import star.input;
import star.label_widget;
import star.player_storage;
import star.player_types;
import star.char_selection;
import star.gui_types;
#endif
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

#if defined(__linux__)
void exercise_stale_character_selection(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto directory = File::temporary_directory(root.random());
    ASSERT_TRUE(directory);
    auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
    auto config = root.configuration();
    ASSERT_TRUE(config);
    ASSERT_TRUE((*config)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    ASSERT_TRUE(storage) << storage.error().what();
    auto factory = root.content().get<PlayerFactory>();
    ASSERT_TRUE(factory);
    auto removed = (*factory)->create();
    auto remaining = (*factory)->create();
    ASSERT_TRUE(removed && remaining);
    for (auto const& player : {*removed, *remaining}) {
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE((*storage)->save_player(*player));
    }
    auto removedId = (*removed)->uuid();
    auto remainingId = (*remaining)->uuid();
    ASSERT_TRUE(removedId && remainingId);
    ASSERT_TRUE((*storage)->move_to_front(*removedId));

    auto const displayed = (*storage)->player_snapshot(*removedId);
    ASSERT_TRUE(displayed);
    std::size_t deleteRequests = 0;
    std::shared_ptr<Player> selected;
    auto pane = CharSelectionPane::create(
        **context, *storage,
        []() -> std::expected<void, StarException> {
            ADD_FAILURE() << "Unexpected create";
            return {};
        },
        [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            selected = player;
            return {};
        },
        [&](Uuid uuid,
            PlayerStorage::StoredPlayerSnapshot snapshot) -> std::expected<void, StarException> {
            ++deleteRequests;
            EXPECT_EQ(uuid, *removedId);
            EXPECT_EQ(snapshot, *displayed);
            return {};
        });
    ASSERT_TRUE(pane) << pane.error().what();
    ASSERT_TRUE((*pane)->show());
    auto first = (*pane)->require_child<ButtonWidget>("charSelector1");
    ASSERT_TRUE(first);
    auto trash = (*first)->require_child<ButtonWidget>("trashButton");
    ASSERT_TRUE(trash);
    ASSERT_TRUE((*pane)->render((*pane)->screen_bound_rect()));
    auto point = (*trash)->screen_bound_rect().center();
    ASSERT_TRUE((*trash)->in_member(point));
    ASSERT_TRUE((*first)->in_member(point));
    ASSERT_EQ((*pane)->get_child_at(point), *first);
    auto const scale = (*context)->interface_scale();
    auto const target = Vec2F((*trash)->screen_bound_rect().center()) * scale;
    auto const row = Vec2F((*first)->screen_bound_rect().center()) * scale;

    // No preceding move: the pane establishes hover and press on the same event.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, target}));
    ASSERT_TRUE((*trash)->is_pressed());
    EXPECT_EQ(deleteRequests, 0u);
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, target}));
    EXPECT_EQ(deleteRequests, 1u);
    EXPECT_FALSE(selected);

    // Leave the trash button but stay on the same plate; neither action should fire.
    ASSERT_TRUE((*pane)->send_event(MouseButtonDownEvent{MouseButton::Left, target}));
    ASSERT_TRUE((*trash)->is_pressed());
    ASSERT_TRUE((*pane)->send_event(MouseMoveEvent{row - target, row}));
    ASSERT_TRUE((*pane)->send_event(MouseButtonUpEvent{MouseButton::Left, row}));
    EXPECT_EQ(deleteRequests, 1u);
    EXPECT_FALSE(selected);

    ASSERT_TRUE((*storage)->delete_player(*removedId));
    ASSERT_TRUE((*first)->set_pressed(true));
    auto staleClick = (*first)->set_pressed(false);
    ASSERT_TRUE(staleClick) << staleClick.error().what();
    EXPECT_FALSE(selected);
    ASSERT_TRUE((*first)->set_pressed(true));
    ASSERT_TRUE((*first)->set_pressed(false));
    ASSERT_TRUE(selected);
    EXPECT_EQ(selected->uuid(), *remainingId);
}

const GameTestRegistration STALE_CHARACTER_SELECTION(
    "CharSelectionPane", "StaleClickRefreshesWithoutSelectingAnotherSave",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_stale_character_selection); });

void exercise_character_preview_revisions(GameTest& fixture, Application const& application) {
    auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation,
                                          std::source_location at = std::source_location::current())
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    {
        return fixture.check(bool(result),
                             result ? operation
                                    : Star::format("{}: {}", operation, result.error().what()),
                             at);
    };
    auto directory = File::temporary_directory(fixture.root().random());
    if (!succeeded(directory, "create isolated preview directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { succeeded(File::remove_all(*directory), "remove isolated preview directory"); });
    auto overlay = File::relative_to(*directory, "assets");
    // Only hardcore presentation is broken; the Player itself is still loadable.
    if (!succeeded(File::create_directory(overlay), "create preview asset overlay") ||
        !succeeded(File::write_file(
                       String(
                           R"([{"op":"replace","path":"/modeTypeTextAndColor/3","value":null}])"),
                       File::relative_to(overlay, "interface.config.patch")),
                   "break one plate presentation mode"))
        return;
    auto ownedRoot =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "preview.config");
    if (!succeeded(ownedRoot, "create isolated preview root"))
        return;
    auto& root = **ownedRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load preview configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}),
                   "initialize preview input bindings"))
        return;
    auto input = Input::create(root);
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(input, "create preview input") ||
        !succeeded(context, "create preview GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()), "initialize preview renderer"))
        return;
    auto storage = PlayerStorage::create(root, File::relative_to(*directory, "player"));
    auto factory = root.content().get<PlayerFactory>();
    if (!succeeded(storage, "open player storage") || !succeeded(factory, "load player factory"))
        return;

    constexpr std::size_t PLAYER_COUNT = 5;
    std::array<String, PLAYER_COUNT> const names{"Broken", "Alpha Pilot", "Bravo Pilot",
                                                 "Charlie Pilot", "Delta Pilot"};
    std::array<std::shared_ptr<Player>, PLAYER_COUNT> players;
    std::array ids{Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil(), Uuid::nil()};
    static_assert(ids.size() == PLAYER_COUNT);
    auto const& brokenName = names[0];
    auto const& alpha = names[1];
    auto const& bravo = names[2];
    for (std::size_t i = 0; i < players.size(); ++i) {
        auto player = (*factory)->create();
        if (!succeeded(player, "construct a saved character") ||
            !succeeded((*player)->set_name(names[i]), "name the saved character") ||
            !succeeded((*player)->set_mode_type(i == 0 ? PlayerMode::Hardcore : PlayerMode::Casual),
                       "choose presentation mode") ||
            !succeeded((*player)->finalize_creation(), "finalize the saved character") ||
            !succeeded((*storage)->save_player(**player), "publish a saved character"))
            return;
        auto uuid = (*player)->uuid();
        if (!succeeded(uuid, "read saved character UUID"))
            return;
        ids[i] = *uuid;
        players[i] = std::move(*player);
    }
    for (auto const& uuid : ids | std::views::reverse) {
        if (!succeeded((*storage)->move_to_front(uuid), "set deterministic character ordering"))
            return;
    }

    std::size_t created = 0;
    List<Uuid> deleted;
    std::shared_ptr<Player> selected;
    auto pane = CharSelectionPane::create(
        **context, *storage,
        [&]() -> std::expected<void, StarException> {
            ++created;
            return {};
        },
        [&](std::shared_ptr<Player> const& player) -> std::expected<void, StarException> {
            selected = player;
            return {};
        },
        [&](Uuid uuid,
            PlayerStorage::StoredPlayerSnapshot snapshot) -> std::expected<void, StarException> {
            fixture.check((*storage)->player_snapshot(uuid) == snapshot,
                          "delete targets the displayed save revision");
            deleted.push_back(uuid);
            return {};
        });
    if (!succeeded(pane, "create real selection pane") ||
        !succeeded((*pane)->displayed(), "display character selection"))
        return;
    auto first = (*pane)->require_child<ButtonWidget>("charSelector1");
    auto second = (*pane)->require_child<ButtonWidget>("charSelector2");
    auto fourth = (*pane)->require_child<ButtonWidget>("charSelector4");
    auto down = (*pane)->require_child<ButtonWidget>("playerDownButton");
    auto create = (*pane)->require_child<ButtonWidget>("createCharButton");
    auto search = (*pane)->require_child<TextBoxWidget>("searchCharacter");
    if (!succeeded(first, "find first plate") || !succeeded(second, "find second plate") ||
        !succeeded(fourth, "find last plate") || !succeeded(down, "find scroll control") ||
        !succeeded(create, "find create control") || !succeeded(search, "find pane search"))
        return;
    auto name = (*first)->require_child<LabelWidget>("player");
    auto secondName = (*second)->require_child<LabelWidget>("player");
    auto trash = (*first)->require_child<ButtonWidget>("trashButton");
    auto click = [&](ButtonWidget& button) {
        return succeeded(button.set_pressed(true), "press a pane control") &&
               succeeded(button.set_pressed(false), "release a pane control");
    };
    auto filter = [&](String const& text) {
        auto result = (*search)->set_text(text);
        return succeeded(result, "edit the real search textbox") &&
               fixture.check(*result, "the textbox accepted the filter");
    };
    if (!succeeded(name, "find first character label") ||
        !succeeded(secondName, "find second character label") ||
        !succeeded(trash, "find writable row delete control") ||
        !fixture.check((*name)->text() == alpha && (*secondName)->text() == bravo &&
                           (*down)->visibility(),
                       "broken presentation does not leave a hole in the visible names") ||
        !fixture.check(bool((*storage)->player_snapshot(ids[0])),
                       "failed presentation does not evict the saved character") ||
        !filter("pilot"))
        return;

    String const unchanged = "unchanged binding";
    if (!succeeded((*name)->set_text(unchanged), "mark the current row binding") ||
        !succeeded((*pane)->update_character_plates(), "refresh unchanged snapshots") ||
        !fixture.check((*name)->text() == unchanged, "unchanged snapshot is not rebound") ||
        !click(**first) || !fixture.check(bool(selected), "select the previewed character"))
        return;
    auto previouslySelected = std::exchange(selected, {});
    if (!succeeded(previouslySelected->set_name("Not published"),
                   "mutate the independently selected player") ||
        !click(**first) ||
        !fixture.check(selected && selected != previouslySelected,
                       "each selection constructs a fresh player"))
        return;
    auto selectedName = selected->name();
    if (!succeeded(selectedName, "read freshly selected name") ||
        !fixture.check(*selectedName == alpha && (*name)->text() == unchanged,
                       "selection cannot mutate the visible preview"))
        return;
    selected.reset();

    if (!succeeded((*first)->set_pressed(true), "press a row before scrolling") || !click(**down) ||
        !succeeded((*first)->set_pressed(false), "release the displaced row") ||
        !fixture.check(!selected && (*name)->text() == bravo,
                       "scroll moves a preview without delivering a stale press") ||
        !click(**trash) ||
        !fixture.check(deleted.empty(), "detached trash control cannot delete the new row"))
        return;
    auto bravoTrash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(bravoTrash, "find the rebound row's delete control") || !click(**bravoTrash) ||
        !fixture.check(deleted == List<Uuid>{ids[2]},
                       "new delete control targets the currently visible UUID") ||
        !filter("   BrAvO   "))
        return;

    String const updatedBravo = "Bravo Updated";
    if (!succeeded(players[2]->set_name(updatedBravo), "change persisted preview name") ||
        !succeeded((*storage)->save_player(*players[2]),
                   "publish a different revision under the same UUID") ||
        !click(**bravoTrash) ||
        !fixture.check(deleted.size() == 1, "a trash control cannot delete the unseen revision") ||
        !click(**first) ||
        !fixture.check(!selected && (*name)->text() == updatedBravo,
                       "a stale click refreshes but does not select the unseen revision"))
        return;
    auto updatedTrash = (*first)->require_child<ButtonWidget>("trashButton");
    if (!succeeded(updatedTrash, "find the replaced row's delete control") ||
        !succeeded((*pane)->set_read_only(true), "switch the live pane to read-only") ||
        !fixture.check((*name)->text() == updatedBravo && !(*second)->visibility() &&
                           !(*fourth)->visibility() && !(*create)->visibility(),
                       "read-only filter hides the spare rows and create control") ||
        !click(**updatedTrash) || !click(**second) ||
        !fixture.check(deleted.size() == 1 && created == 0,
                       "hidden controls cannot delete or create"))
        return;

    if (!succeeded(players[0]->set_mode_type(PlayerMode::Casual),
                   "repair the failed snapshot's presentation mode") ||
        !succeeded((*storage)->save_player(*players[0]),
                   "publish a replacement for the failed snapshot") ||
        !filter("broken") ||
        !fixture.check((*name)->text() == brokenName && (*first)->visibility(),
                       "a replacement for a failed preview can be displayed") ||
        !filter("bravo") ||
        !succeeded((*name)->set_text(unchanged), "mark the pre-reload binding") ||
        !succeeded(root.hot_reload(), "reload native assets") ||
        !succeeded((*pane)->update(0.0f), "update the selection pane after resource reload") ||
        !fixture.check((*name)->text() == updatedBravo,
                       "root reload invalidates an unchanged saved revision") ||
        !succeeded((*name)->set_text(unchanged), "mark the binding before switching tabs") ||
        !succeeded((*pane)->dismissed(), "leave the selection tab") ||
        !fixture.check(!(*first)->visibility(), "dismissing releases the visible layout") ||
        !succeeded((*pane)->displayed(), "re-enter with the same saved characters"))
        return;
    fixture.check((*search)->get_text().empty() && (*name)->text() == brokenName,
                  "re-entering the pane resets the search and binds the newest snapshots");
}

const GameTestRegistration CHARACTER_PREVIEW_REVISIONS(
    "CharSelectionPane", "PreviewRevisionsStayLocalToTheVisiblePane",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_character_preview_revisions); });
#endif

const GameTestRegistration
    STACK_TRANSITION("StackWidget", "FailedSelectionRestoresPageAndHiddenUpdatesAreOptIn",
                     [](GameTest& fixture) {
                         auto context = text_editor_context(fixture);
                         ASSERT_TRUE(context);
                         struct Page final : Widget {
                             using Widget::Widget;
                             int updates{};
                             bool fail{};
                             std::function<void()> onHide;
                             std::expected<void, StarException> update(float) override {
                                 ++updates;
                                 return {};
                             }
                             std::expected<void, StarException> show() override {
                                 auto shown = Widget::show();
                                 if (fail)
                                     return std::unexpected(GuiException("Page rejected"));
                                 return shown;
                             }
                             std::expected<void, StarException> hide() override {
                                 if (onHide)
                                     onHide();
                                 return Widget::hide();
                             }
                         };
                         StackWidget pages(**context);
                         auto first = std::make_shared<Page>(**context);
                         auto next = std::make_shared<Page>(**context);
                         ASSERT_TRUE(pages.add_child("first", first));
                         ASSERT_TRUE(pages.add_child("next", next));
                         ASSERT_TRUE(pages.update(0));
                         EXPECT_EQ(next->updates, 1);
                         pages.set_pause_hidden_pages(true);
                         ASSERT_TRUE(pages.update(0));
                         EXPECT_EQ(next->updates, 1);
                         EXPECT_EQ(first->updates, 2);
                         next->fail = true;
                         EXPECT_FALSE(pages.show_page("next"));
                         EXPECT_TRUE(first->visibility());
                         EXPECT_FALSE(next->visibility());
                         next->fail = false;
                         first->onHide = [&] {
                             EXPECT_FALSE(pages.show_page(0));
                             EXPECT_TRUE(pages.remove_child("next"));
                         };
                         EXPECT_FALSE(pages.show_page("next"));
                         EXPECT_TRUE(first->visibility());
                         EXPECT_FALSE(next->parent());
                         first->onHide = {};
                         ASSERT_TRUE(pages.add_child("next", next));
                         ASSERT_TRUE(pages.show_page(1));
                         EXPECT_TRUE(next->visibility());
                     });

const GameTestRegistration
    STACK_PAGE_VISIBILITY("StackWidget", "PageSelectionPreservesVisibleChild",
                          [](GameTest& fixture) {
                              auto configuration = fixture.root().configuration();
                              ASSERT_TRUE(configuration);
                              ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                              auto context = GuiContext::create(fixture.root(), {}, {});
                              ASSERT_TRUE(context) << context.error().what();
                              auto stack = std::make_shared<StackWidget>(**context);
                              auto first = std::make_shared<Widget>(**context);
                              auto second = std::make_shared<Widget>(**context);
                              ASSERT_TRUE(stack->add_child("one", first));
                              ASSERT_TRUE(stack->add_child("two", second));
                              EXPECT_TRUE(first->active());
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(stack->show_page("two"));
                              EXPECT_FALSE(stack->show_page("missing"));
                              EXPECT_FALSE(stack->show_page(3));
                              EXPECT_FALSE(first->active());
                              EXPECT_TRUE(second->active());
                              ASSERT_TRUE(stack->show_page(std::size_t{0}));
                              EXPECT_TRUE(first->active());
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(first->hide());
                              ASSERT_TRUE(stack->show_page("one"));
                              EXPECT_TRUE(first->active());
                              ASSERT_TRUE(stack->add_child_at("two", second, 0));
                              EXPECT_FALSE(second->active());
                              ASSERT_TRUE(stack->add_child_at("one", first, 0));
                              EXPECT_TRUE(first->active());
                              auto other = std::make_shared<StackWidget>(**context);
                              ASSERT_TRUE(other->add_child("moved", first));
                              ASSERT_TRUE(stack->update(0));
                              EXPECT_TRUE(second->active());
                              EXPECT_TRUE(first->active());
                              std::weak_ptr<Widget> lifetime = first;
                              first.reset();
                              other->remove_all_children();
                              EXPECT_TRUE(lifetime.expired());
                              ASSERT_TRUE(stack->remove_child("two"));
                              ASSERT_TRUE(stack->add_child_at("again", second, 0));
                              EXPECT_TRUE(second->active());
                              ASSERT_TRUE(stack->remove_child_at(0));
                              EXPECT_FALSE(second->parent());
                          });

const GameTestRegistration
    WIDGET_TREE("WidgetBorrow", "PathsAndRejectedMovesPreserveOwnership", [](GameTest& fixture) {
        auto context = text_editor_context(fixture);
        ASSERT_TRUE(context);
        auto root = std::make_shared<Widget>(**context);
        auto left = std::make_shared<Widget>(**context);
        auto right = std::make_shared<Widget>(**context);
        auto leaf = std::make_shared<Widget>(**context);
        ASSERT_TRUE(root->add_child("左", left));
        ASSERT_TRUE(root->add_child("右", right));
        ASSERT_TRUE(left->add_child("叶", leaf));
        EXPECT_FALSE(root->add_child_at("右", leaf, 0));
        EXPECT_FALSE(leaf->add_child("root", root));
        EXPECT_FALSE(root->add_child("self", root));
        EXPECT_EQ(root->fetch_child("左.叶").value_or(nullptr), leaf);
        EXPECT_EQ(root->find_child("叶").value_or(nullptr), leaf);
        EXPECT_EQ(root->fetch_child("右").value_or(nullptr), right);
        EXPECT_EQ(leaf->full_name(), ".左.叶");
        EXPECT_EQ(root->child_ptr(*leaf), leaf);
        auto const invalid = static_cast<char>(0xff);
        EXPECT_FALSE(root->fetch_child(String(std::string("左.") + invalid)));
        EXPECT_EQ(root->contains_child(String(std::string("missing.") + invalid)), false);
        ASSERT_TRUE(root->add_child_at("右", right, 0));
        EXPECT_EQ(root->get_child_num(0).value_or(nullptr), right);
        ASSERT_TRUE(root->remove_child(*leaf));
        EXPECT_FALSE(leaf->parent());
        EXPECT_EQ(root->contains_child("左.叶"), false);
    });

const GameTestRegistration
    WIDGET_PARENT_LIFETIME("WidgetBorrow", "ReparentAndDestructionDetachEscapedChild",
                           [](GameTest& fixture) {
                               auto configuration = fixture.root().configuration();
                               ASSERT_TRUE(configuration);
                               ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                               auto context = GuiContext::create(fixture.root(), {}, {});
                               ASSERT_TRUE(context) << context.error().what();

                               auto first = std::make_shared<Widget>(**context);
                               auto second = std::make_shared<Widget>(**context);
                               auto child = std::make_shared<Widget>(**context);
                               ASSERT_TRUE(first->add_child("old", child));
                               ASSERT_TRUE(second->add_child("new", child));
                               auto oldName = first->contains_child("old");
                               ASSERT_TRUE(oldName);
                               EXPECT_FALSE(*oldName);
                               EXPECT_EQ(second->child_ptr(*child), child);
                               ASSERT_TRUE(child->parent());
                               EXPECT_EQ(child->parent()->get().child_ptr(*child), child);

                               first.reset();
                               EXPECT_TRUE(child->parent());
                               second.reset();
                               EXPECT_FALSE(child->parent());
                               EXPECT_FALSE(child->window());
                           });

const GameTestRegistration
    BUTTON_GROUP_LIFETIME("WidgetBorrow", "ButtonDestructionRemovesWeakGroupEntries",
                          [](GameTest& fixture) {
                              auto configuration = fixture.root().configuration();
                              ASSERT_TRUE(configuration);
                              ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
                              auto context = GuiContext::create(fixture.root(), {}, {});
                              ASSERT_TRUE(context) << context.error().what();
                              auto first = ButtonWidget::create(**context);
                              auto second = ButtonWidget::create(**context);
                              ASSERT_TRUE(first) << first.error().what();
                              ASSERT_TRUE(second) << second.error().what();
                              auto group = std::make_shared<ButtonGroup>();
                              ASSERT_TRUE((*first)->set_button_group(group, 10));
                              ASSERT_TRUE((*second)->set_button_group(group, 20));
                              ASSERT_TRUE(group->select(10));
                              EXPECT_TRUE((*first)->is_checked());
                              EXPECT_FALSE((*second)->is_checked());

                              first->reset();
                              EXPECT_FALSE(group->button(10));
                              EXPECT_EQ(1u, group->button_count());
                              EXPECT_EQ(group->checked_id(), ButtonGroup::NO_BUTTON);
                              ASSERT_TRUE(group->select(20));
                              EXPECT_TRUE((*second)->is_checked());
                              second->reset();
                              EXPECT_TRUE(group->buttons().empty());
                              EXPECT_EQ(0u, group->button_count());
                              EXPECT_EQ(group->checked_id(), ButtonGroup::NO_BUTTON);
                          });

const GameTestRegistration BUTTON_GROUP_SELECTION(
    "WidgetBorrow", "GroupIdsSelectionAndCallbackRecovery", [](GameTest& fixture) {
        auto configuration = fixture.root().configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(fixture.root(), {}, {});
        ASSERT_TRUE(context);
        auto a = ButtonWidget::create(**context);
        auto b = ButtonWidget::create(**context);
        auto c = ButtonWidget::create(**context);
        ASSERT_TRUE(a && b && c);
        auto group = std::make_shared<ButtonGroup>();
        ASSERT_TRUE((*a)->set_button_group(group));
        ASSERT_TRUE((*a)->set_button_group(group, 12));
        ASSERT_TRUE((*b)->set_button_group(group));
        ASSERT_TRUE((*c)->set_button_group(group, 0));
        ASSERT_EQ(group->button_count(), 3u);
        ASSERT_TRUE(group->select(-1));
        EXPECT_TRUE((*a)->is_checked());
        EXPECT_EQ((*b)->button_group_id(), 0);
        EXPECT_EQ((*c)->button_group_id(), 1);
        (*b)->set_checked(true);
        ASSERT_TRUE(group->checked_button());
        EXPECT_EQ(&group->checked_button()->get(), a->get());
        ASSERT_TRUE(group->select(1));
        EXPECT_FALSE((*a)->is_checked());
        EXPECT_FALSE((*b)->is_checked());
        EXPECT_EQ(group->checked_id(), 1);
        auto full = std::make_shared<ButtonGroup>();
        constexpr int MAX_ID = std::numeric_limits<int>::max();
        ASSERT_TRUE((*a)->set_button_group(full, MAX_ID));
        EXPECT_FALSE((*c)->set_button_group(full));
        EXPECT_FALSE((*c)->set_button_group(full, MAX_ID));
        EXPECT_EQ(group->checked_id(), 1);
        EXPECT_EQ((*c)->button_group(), group);
        ASSERT_TRUE((*c)->set_button_group(full, std::numeric_limits<int>::min()));
        EXPECT_FALSE(group->checked_button());
        EXPECT_EQ(full->checked_id(), std::numeric_limits<int>::min());
        full.reset();
        EXPECT_FALSE((*c)->button_group());
        ASSERT_TRUE((*c)->set_button_group(group, 1));
        group->set_toggle(true);
        int calls = 0;
        group->set_callback([&](Widget&) -> std::expected<void, StarException> {
            ++calls;
            if (calls == 1)
                return std::unexpected(GuiException("selection failed"));
            if (calls == 2)
                return group->select(1);
            return {};
        });
        ASSERT_TRUE((*b)->set_pressed(true));
        EXPECT_FALSE((*b)->set_pressed(false));
        EXPECT_FALSE((*b)->is_pressed());
        EXPECT_EQ(group->checked_id(), 0);
        ASSERT_TRUE(group->select(0));
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE((*b)->check());
        EXPECT_EQ(calls, 3);
        EXPECT_EQ(group->checked_id(), 1);
        ASSERT_TRUE((*c)->check());
        EXPECT_FALSE(group->checked_button());
        EXPECT_EQ(calls, 4);
    });

}  // namespace
