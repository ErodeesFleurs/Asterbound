#if defined(__linux__)
import std;
import star.main_interface_types;
import star.rpc_promise;
import star.test_universe;
import star.universe_client;
import star.warping;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.list;
import star.rect;
import star.vector;
import star.set;
import star.string;
import star.root;
import star.image_metadata_database;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface;
import star.assets;
import star.asset_path;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.player;
import star.player_factory;
import star.image_widget;
import star.image_stretch_widget;
import star.progress_widget;
import star.item;
import star.item_database;
import star.item_slot_widget;
import star.color;
import star.drawable;
import star.cinematic;
import star.casting;
import star.logging;
import star.camera_lua_bindings;
import star.world_camera;
import star.entity_rendering_types;
import star.voice;
import star.image;
import star.renderer;
import star.buffer;
import star.mixer;
import star.fuel_widget;
import star.crafting_interface;
import star.merchant_interface;
import star.world_client;
import star.interaction_types;
import star.world_painter;
import star.item_bag;
import star.item_descriptor;
import star.player_blueprints;
import star.player_inventory;
import star.inventory_types;
import star.player_log;
import star.application;
import star.application_controller;
import star.input;
import star.label_widget;
import star.tab_set;
import star.ordered_set;
import star.player_types;
import star.gui_types;
import star.player_companions;
import star.player_tech;
import star.tech_database;
import star.asset_texture_group;
import star.armors;
import star.item_tooltip;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

void exercise_inventory_pet_panel(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    auto configs = File::relative_to(overlay, "interface/windowconfig");
    ASSERT_TRUE(File::create_directories(configs));
    String const fallback = "Missing pet (fixture)";
    Json patch = JsonArray{
        JsonObject{{"op", "replace"}, {"path", "/defaultPetNameLabel"}, {"value", fallback}}};
    auto encoded = patch.print_json();
    ASSERT_TRUE(encoded);
    ASSERT_TRUE(
        File::write_file(*encoded, File::relative_to(configs, "playerinventory.config.patch")));
    auto settings = fixture.root_settings();
    settings.assetsSettings.missingImage.reset();
    auto privateRoot = create_private_overlay_root(std::move(settings), *directory, overlay,
                                                   "inventory-pets.config");
    ASSERT_TRUE(privateRoot) << privateRoot.error().what();
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto playerId = player->uuid();
    ASSERT_TRUE(playerId);
    auto warped = (*universe)->warp_player(ClientShipWorldId(*playerId));
    ASSERT_TRUE(warped) << warped.error().what();
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(cinema) << cinema.error().what();
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto& manager = (*interface)->pane_manager();
    auto opened = manager.display_registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(opened && *opened);
    auto inventory = manager.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(inventory) << inventory.error().what();
    auto& pane = **inventory;
    ASSERT_TRUE(pane.visibility());

    auto portrait = pane.require_child<ImageWidget>("companionSlot");
    auto name = pane.require_child<LabelWidget>("companionName");
    auto attack = pane.require_child<LabelWidget>("companionAttackStat");
    auto defense = pane.require_child<LabelWidget>("companionDefenseStat");
    ASSERT_TRUE(portrait && name && attack && defense);

    String const firstImage = "/interface/title/joinserverUp.png";
    String const secondImage = "/assetmissing.png";
    // Use a real progress widget with a single fill quad, independent of
    // whether the assets supply the optional bar or how its skin is composed.
    pane.remove_child("companionHealthBar");
    ImageStretchSet fill{{}, AssetPath(firstImage), {}};
    auto health = ProgressWidget::create(**context, {}, {}, fill, GuiDirection::Horizontal);
    ASSERT_TRUE(health) << health.error().what();
    (*health)->set_size({40, 5});
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    auto expectLabels = [&](String const& expectedName, String const& expectedAttack,
                            String const& expectedDefense) {
        EXPECT_TRUE((*name)->visibility());
        EXPECT_TRUE((*attack)->visibility());
        EXPECT_TRUE((*defense)->visibility());
        EXPECT_EQ((*name)->text(), expectedName);
        EXPECT_EQ((*attack)->text(), expectedAttack);
        EXPECT_EQ((*defense)->text(), expectedDefense);
    };
    auto expectPortrait = [&](bool visible, String const& expectedImage) {
        EXPECT_EQ((*portrait)->visibility(), visible);
        auto image = (*portrait)->image();
        ASSERT_TRUE(image) << image.error().what();
        EXPECT_EQ(*image, expectedImage);
    };
    auto expectHealth = [&](float fraction) {
        auto& renderer = *application.renderer();
        ASSERT_TRUE(renderer.flush());
        auto rendered = (*health)->render((*health)->screen_bound_rect());
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto const& primitives = renderer.immediate_primitives();
        ASSERT_EQ(primitives.size(), 1u);
        ASSERT_TRUE(std::holds_alternative<RenderQuad>(primitives.back()));
        auto const& quad = std::get<RenderQuad>(primitives.back());
        EXPECT_FLOAT_EQ(quad.b.screenCoordinate[0] - quad.a.screenCoordinate[0],
                        fraction * (*health)->size()[0] * (*context)->interface_scale());
    };
    auto companions = player->companions();
    auto publish = [&](JsonArray pets) {
        return companions->disk_load(
            JsonObject{{"companions", JsonObject{{"pets", std::move(pets)}}}});
    };
    ASSERT_TRUE(companions->disk_load(JsonObject{}));
    ASSERT_TRUE(pane.update(0));
    EXPECT_FALSE((*portrait)->visibility());
    expectLabels(fallback, "", "");
    expectHealth(0);

    String const podId = "9234567890abcdef1234567890abcdef";
    Json first =
        JsonObject{{"name", "Flame"},
                   {"podUuid", podId},
                   {"portrait", JsonArray{JsonObject{{"image", firstImage}}}},
                   {"status", JsonObject{{"stats", JsonObject{{"attack", 12.5}, {"defense", 0}}},
                                         {"resources", JsonObject{{"health", 5}}},
                                         {"resourceMax", JsonObject{{"health", 20}}}}}};
    Json other = JsonObject{{"name", "Not the first pet"},
                            {"portrait", JsonArray{JsonObject{{"image", secondImage}}}}};
    ASSERT_TRUE(publish(JsonArray{first, other}));
    auto updated = pane.update(0);
    ASSERT_TRUE(updated) << updated.error().what();
    expectPortrait(true, firstImage);
    expectLabels("FLAME", "12.5", "0.0");
    expectHealth(0.25f);
    // setDrawables recomputes widget size. A stable companion must not undo a
    // layout change; a rebuilt widget must receive the unchanged portrait.
    Vec2I const resized{3, 7};
    (*portrait)->set_size(resized);
    ASSERT_TRUE(pane.update(0));
    EXPECT_EQ((*portrait)->size(), resized);
    auto rebuilt = ImageWidget::create(**context);
    ASSERT_TRUE(rebuilt) << rebuilt.error().what();
    (*rebuilt)->set_position((*portrait)->relative_position());
    ASSERT_TRUE(pane.remove_child("companionSlot"));
    ASSERT_TRUE(pane.add_child("companionSlot", *rebuilt));
    portrait = std::move(rebuilt);
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, firstImage);

    // Same pod identifier, newly published immutable companion, no name or
    // stats, and only half the health input: no stale text or fill survives.
    Json replacement = JsonObject{{"podUuid", podId},
                                  {"portrait", JsonArray{JsonObject{{"image", secondImage}}}},
                                  {"status", JsonObject{{"resources", JsonObject{{"health", 5}}}}}};
    ASSERT_TRUE(publish(JsonArray{replacement}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, secondImage);
    expectLabels(fallback, "", "");
    expectHealth(0);

    Json badHealth =
        JsonObject{{"name", ""},
                   {"portrait", JsonArray{JsonObject{{"image", secondImage}}}},
                   {"status", JsonObject{{"resources", JsonObject{{"health", "bad"}}}}}};
    ASSERT_TRUE(publish(JsonArray{badHealth}));
    EXPECT_FALSE(pane.update(0));
    ASSERT_TRUE(pane.remove_child("companionHealthBar"));
    ASSERT_TRUE(pane.update(0));
    expectLabels("", "", "");  // An explicit empty name is not the default.
    ASSERT_TRUE(pane.add_child("companionHealthBar", *health));

    Json badPortrait = JsonObject{
        {"portrait", JsonArray{JsonObject{{"image", "relative.png"}, {"centered", false}}}}};
    ASSERT_TRUE(publish(JsonArray{badPortrait}));
    EXPECT_FALSE(pane.update(0));
    EXPECT_FALSE((*portrait)->visibility());
    EXPECT_FALSE(pane.update(0));  // A failed upload cannot be a cache hit.
    ASSERT_TRUE(publish(JsonArray{first}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(true, firstImage);
    expectHealth(0.25f);

    ASSERT_TRUE(publish({}));
    ASSERT_TRUE(pane.update(0));
    expectPortrait(false, "");
    expectLabels(fallback, "", "");
    expectHealth(0);
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration
    INVENTORY_PET_PANEL("InventoryPane", "PetPanelRefreshesVisibleControls", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_inventory_pet_panel);
    });

void exercise_inventory_tech_icons(GameTest& fixture, Application const& application) {
    auto succeeded = []<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    {
        if (result)
            return true;
        return GameTest::check(false, std::string(operation) + ": " + result.error().what());
    };
    auto directory = File::temporary_directory(fixture.root().random());
    if (!succeeded(directory, "create the temporary inventory directory"))
        return;
    auto cleanup = make_scope_exit([&] {
        succeeded(File::remove_all(*directory), "remove the temporary inventory directory");
    });
    auto overlay = File::relative_to(*directory, "assets");
    auto assetDir = File::relative_to(overlay, "tech-icon-fixture");
    if (!succeeded(File::create_directories(assetDir), "create the private asset source"))
        return;

    auto techFile = [&](String const& name) { return File::relative_to(assetDir, name + ".tech"); };
    auto writeTech = [&](String const& name, String const& type, String const& icon,
                         String const& description) {
        auto bytes = Json(JsonObject{{"name", name},
                                     {"type", type},
                                     {"icon", icon},
                                     {"description", description},
                                     {"shortDescription", name},
                                     {"rarity", "common"},
                                     {"scripts", JsonArray{}}})
                         .print_json();
        return succeeded(bytes, "encode a fixture tech") &&
               succeeded(File::write_file(*bytes, techFile(name)), "write a fixture tech");
    };
    auto writeIcon = [&](String const& filename, Vec2U size) {
        Buffer png;
        return succeeded(Image::filled(size, {255, 255, 255, 255})
                             .write_png(fixture.root().logger(), png),
                         "encode a fixture icon") &&
               succeeded(File::write_file(png.data(), File::relative_to(assetDir, filename)),
                         "write a fixture icon");
    };
    String const firstIcon = "/tech-icon-fixture/one.png";
    String const secondIcon = "/tech-icon-fixture/two.png";
    String const missingIcon = "/tech-icon-fixture/missing.png";
    String const firstHead = "inventory-icon-fixture-head-one";
    String const secondHead = "inventory-icon-fixture-head-two";
    String const sharedHead = "inventory-icon-fixture-head-shared";
    String const missingHead = "inventory-icon-fixture-head-missing";
    String const bodyName = "inventory-icon-fixture-body";
    String const legsName = "inventory-icon-fixture-legs";
    if (!writeIcon("one.png", {8, 8}) || !writeIcon("two.png", {10, 8}) ||
        !writeTech(firstHead, "Head", firstIcon, "First head tech") ||
        !writeTech(secondHead, "Head", secondIcon, "Second head tech") ||
        !writeTech(sharedHead, "Head", secondIcon, "Same icon, different tech") ||
        !writeTech(missingHead, "Head", missingIcon, "Missing image") ||
        !writeTech(bodyName, "Body", firstIcon, "Body tech") ||
        !writeTech(legsName, "Legs", secondIcon, "Legs tech"))
        return;

    auto settings = fixture.root_settings();
    settings.assetsSettings.missingImage.reset();
    auto privateRoot = create_private_overlay_root(std::move(settings), *directory, overlay,
                                                   "inventory-tech-icons.config");
    if (!succeeded(privateRoot, "create the private inventory root"))
        return;
    auto& root = **privateRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "open the private configuration"))
        return;
    for (auto const& [name, value] : JsonObject{{"bindings", JsonObject{}},
                                                {"fullscreenResolution", JsonArray{800, 600}},
                                                {"fullscreen", false},
                                                {"borderless", false},
                                                {"speechBubbles", true},
                                                {"interactiveHighlight", true},
                                                {"monochromeLighting", false}}) {
        if (!succeeded((*configuration)->set(name, value),
                       "initialize the native interface configuration"))
            return;
    }

    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(input, "create input") || !succeeded(voice, "create voice") ||
        !succeeded(context, "create the GUI context"))
        return;
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize the native renderer"))
        return;
    auto painter = WorldPainter::create(root);
    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start the test universe"))
        return;
    auto close =
        make_scope_exit([&] { succeeded((*universe)->close(), "close the test universe"); });
    if (!succeeded(painter, "create the world painter"))
        return;
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto playerId = player->uuid();
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    auto cinema = Cinematic::create(**context);
    if (!succeeded(playerId, "read the character ID") ||
        !succeeded((*universe)->warp_player(ClientShipWorldId(*playerId)),
                   "enter the character's ship") ||
        !succeeded(camera, "create camera callbacks") ||
        !succeeded(client->set_lua_callbacks("camera", *camera), "install camera callbacks") ||
        !succeeded(cinema, "create cinematics"))
        return;
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    if (!succeeded(interface, "create the native main interface"))
        return;
    auto& manager = (*interface)->pane_manager();
    auto opened = manager.display_registered_pane(MainInterfacePanes::Inventory);
    auto inventory = manager.registered_pane(MainInterfacePanes::Inventory);
    if (!succeeded(opened, "display inventory") || !fixture.check(*opened, "inventory opens") ||
        !succeeded(inventory, "get the registered inventory pane"))
        return;
    auto& pane = **inventory;
    auto tabs = pane.require_child<ButtonGroupWidget>("gridModeSelector");
    if (!succeeded(tabs, "find inventory tabs"))
        return;
    auto initialTab = (*tabs)->checked_id();
    for (auto button : (*tabs)->buttons()) {
        if (button.get().is_checked())
            continue;
        auto id = button.get().button_group_id();
        if (!succeeded(button.get().check(), "switch inventory via button callback") ||
            !fixture.check((*tabs)->checked_id() == id, "inventory retains the clicked tab") ||
            !succeeded((*tabs)->select(initialTab), "restore inventory tab") ||
            !fixture.check((*tabs)->checked_id() == initialTab, "inventory restores original tab"))
            return;
        break;
    }
    auto head = pane.require_child<ImageWidget>("techHead");
    auto body = pane.require_child<ImageWidget>("techBody");
    auto legs = pane.require_child<ImageWidget>("techLegs");
    if (!succeeded(head, "get the head widget") || !succeeded(body, "get the body widget") ||
        !succeeded(legs, "get the legs widget"))
        return;

    auto refresh = [&] { return succeeded(pane.update(0), "refresh the visible inventory"); };
    auto expectIcon = [&](ImageWidget const& widget, String const& path) {
        auto image = widget.image();
        return succeeded(image, "read the displayed image") &&
               fixture.check(*image == path, "the displayed icon has the expected path");
    };
    auto expectTooltip = [&](Vec2I position, std::optional<String> expected) {
        auto tooltip = pane.create_tooltip(position);
        if (!succeeded(tooltip, "create the actual inventory tooltip"))
            return false;
        if (!expected)
            return fixture.check(!*tooltip, "no tooltip for a missing widget or unknown tech");
        if (!fixture.check(bool(*tooltip), "the equipped tech has a tooltip"))
            return false;
        auto label = (*tooltip)->require_child<LabelWidget>("contentLabel");
        return succeeded(label, "find the tooltip content") &&
               fixture.check((*label)->text() == *expected,
                             "the tooltip reads the current tech description");
    };
    auto equip = [&](String const& name) {
        auto& techs = player->techs();
        techs.make_available(name);
        return succeeded(techs.enable(name), "enable the fixture tech") &&
               succeeded(techs.equip(root, name), "equip the fixture tech");
    };

    // Assigning an image (even the empty image) recomputes widget size.
    // Keeping this layout adjustment therefore observes the refresh fast path.
    Vec2I const marker{3, 4};
    (*head)->set_size(marker);
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (!refresh() || !expectIcon(**head, "") || !expectIcon(**body, "") ||
        !expectIcon(**legs, "") ||
        !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "the cold empty slots retain their layout"))
        return;
    if (!equip(firstHead) || !equip(bodyName) || !equip(legsName) || !refresh() ||
        !expectIcon(**head, firstIcon) || !expectIcon(**body, firstIcon) ||
        !expectIcon(**legs, secondIcon) ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("First head tech")))
        return;
    (*head)->set_size(marker);
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (!refresh() || !fixture.check((*head)->size() == marker && (*body)->size() == marker &&
                                         (*legs)->size() == marker,
                                     "stable equipped icons do not touch any widget"))
        return;
    if (!equip(secondHead) || !refresh() || !expectIcon(**head, secondIcon) ||
        !fixture.check((*head)->size() != marker && (*body)->size() == marker &&
                           (*legs)->size() == marker,
                       "changing one icon does not redraw the other two") ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("Second head tech")))
        return;
    (*head)->set_size(marker);
    auto headPosition = (*head)->screen_bound_rect().center();
    if (!equip(sharedHead) || !expectTooltip(headPosition, String("Same icon, different tech")) ||
        !refresh() ||
        !fixture.check((*head)->size() == marker,
                       "switching techs with a shared icon does not redraw it"))
        return;

    auto replacement = ImageWidget::create(**context);
    if (!succeeded(replacement, "create the replacement image widget") ||
        !fixture.check(pane.remove_child("techHead"), "remove the optional head widget") ||
        !expectTooltip(headPosition, {}) || !refresh())
        return;
    (*replacement)->set_position((*head)->relative_position());
    if (!succeeded(pane.add_child("techHead", *replacement), "replace the optional head widget") ||
        !refresh() || !expectIcon(**replacement, secondIcon) ||
        !fixture.check((*head)->size() == marker, "the detached widget is not touched"))
        return;
    head = std::move(replacement);

    auto retainedIcon = [&] {
        return expectIcon(**head, secondIcon) &&
               fixture.check((*head)->size() == Vec2I{10, 8}, "failed update retains icon bounds");
    };
    if (!equip(missingHead) || !fixture.check(!pane.update(0), "a missing image is diagnosed") ||
        !retainedIcon() ||
        !fixture.check(!pane.update(0), "an unsuccessful image assignment is not a cache hit") ||
        !retainedIcon() || !equip(sharedHead) || !refresh() || !retainedIcon())
        return;

    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!succeeded(metadata, "get private icon metadata"))
        return;
    auto layer = Drawable::make_image(**metadata, firstIcon, 1, false, {});
    if (!succeeded(layer, "prepare a replacement layer"))
        return;
    auto missing = *layer;
    missing.image_part().image = missingIcon;
    auto const originalBounds = (*head)->screen_bound_rect();
    auto const& draws = application.renderer()->immediate_primitives();
    if (!succeeded(application.renderer()->flush(), "flush before testing the retained image"))
        return;
    auto first = draws.size();
    if (!fixture.check(!(*head)->set_drawables({*layer, missing}, {.scale = 2, .centered = true}),
                       "a missing second layer rejects the whole replacement") ||
        !retainedIcon() ||
        !fixture.check((*head)->screen_bound_rect() == originalBounds, "old alignment survives") ||
        !succeeded((*head)->render((*head)->screen_bound_rect()), "render the retained icon") ||
        !fixture.check(draws.size() == first + 1 &&
                           std::holds_alternative<RenderQuad>(draws.back()) &&
                           std::get<RenderQuad>(draws.back()).c.textureCoordinate == Vec2F{10, 8},
                       "only the old icon is submitted") ||
        !succeeded((*head)->set_rotation(0), "rebuild from the retained base layer") ||
        !retainedIcon() || !succeeded((*head)->set_image(firstIcon), "retry with a valid icon") ||
        !expectIcon(**head, firstIcon) ||
        !fixture.check((*head)->size() == Vec2I{8, 8}, "failed scale was not committed") ||
        !succeeded((*head)->set_image(secondIcon), "restore the equipped tech icon"))
        return;

    auto previousCatalog = root.content().get<TechDatabase>();
    auto bodyPosition = (*body)->screen_bound_rect().center();
    if (!succeeded(previousCatalog, "retain the old catalog through the reload") ||
        !writeIcon("two.png", {12, 9}) ||
        !writeTech(sharedHead, "Head", secondIcon, "Reloaded description") ||
        !succeeded(File::remove(techFile(bodyName)), "retire the equipped body tech") ||
        !succeeded(root.reload(), "reload the private asset root") ||
        !fixture.check(bool((*previousCatalog)->find_tech(bodyName)),
                       "the old catalog still contains the body tech") ||
        !fixture.check(bool(player->techs().equipped_tech(TechType::Body)),
                       "the player still references the retired tech") ||
        !expectTooltip(bodyPosition, {}) ||
        !expectTooltip((*head)->screen_bound_rect().center(), String("Reloaded description")) ||
        !refresh() || !expectIcon(**head, secondIcon) || !expectIcon(**body, "") ||
        !fixture.check((*head)->size() == Vec2I{12, 9},
                       "same-path reload rebuilds the icon from the new PNG"))
        return;

    player->techs().unequip(legsName);
    if (!refresh() || !expectIcon(**legs, ""))
        return;
    (*body)->set_size(marker);
    (*legs)->set_size(marker);
    if (refresh())
        fixture.check((*body)->size() == marker && (*legs)->size() == marker,
                      "unknown and unequipped slots clear only once");
}

const GameTestRegistration INVENTORY_TECH_ICONS(
    "InventoryPane", "TechIconsRebindAndTooltipsFollowEquipment",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_inventory_tech_icons); });

void exercise_tooltip_effect_sources(GameTest& fixture, Application const& application) {
    String const iconPath = "/interface/inventory/portrait.png";
    Json const armorConfig = JsonObject{{"itemName", "fixture-tooltip-effects"},
                                        {"rarity", "common"},
                                        {"shortdescription", "Tooltip effects"},
                                        {"inventoryIcon", iconPath},
                                        {"maleFrames", iconPath},
                                        {"femaleFrames", iconPath},
                                        {"mask", ""},
                                        {"tooltipKind", "/fixture-effects.tooltip"}};
    Json const base = JsonObject{{"stat", "fixturePower"}, {"baseMultiplier", 1.25}};
    Json const amount = JsonObject{{"stat", "fixturePower"}, {"amount", -3.5}};
    Json const effective = JsonObject{{"stat", "fixturePower"}, {"effectiveMultiplier", 0.5}};

    for (bool poisonCatalog : {true, false}) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        if (!fixture.check(bool(File::create_directories(
                               File::relative_to(overlay, "interface/stats"))),
                           "create tooltip asset paths"))
            return;
        auto writeAsset = [&](String const& path, std::string_view data) {
            return File::write_file(String(data), File::relative_to(overlay, path));
        };
        if (!fixture.check(
                writeAsset("_metadata", R"({"priority":1000})") &&
                    writeAsset("preload.config", "[]") && writeAsset("fixture-effects.tooltip", R"({
      "statusList":{"type":"list","schema":{
        "spacing":[0,0],"memberSize":[80,12],"listTemplate":{
          "statusImage":{"type":"image"},"statusLabel":{"type":"label","position":[12,0]}
        }
      }}
    })") && writeAsset("fixture-named.statuseffect", poisonCatalog ? "{}" : R"({
      "name":"fixture-tooltip-named","label":"Named effect","icon":"/interface/inventory/portrait.png"
    })") && writeAsset("fixture-iconless.statuseffect", R"({"name":"fixture-tooltip-iconless"})") &&
                    writeAsset(
                        "interface/stats/stats.config",
                        poisonCatalog
                            ? R"({"fixturePower":{"icon":"/interface/inventory/portrait.png"},"fixtureBroken":{}})"
                            : "{"),
                "write tooltip fixture assets"))
            return;

        auto privateRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "tooltip-effects.config");
        if (!fixture.check(bool(privateRoot), "initialize isolated tooltip root"))
            return;
        auto& root = **privateRoot;
        auto configuration = root.configuration();
        if (!fixture.check(configuration && (*configuration)->set("bindings", JsonObject{}),
                           "initialize tooltip bindings"))
            return;
        auto context = GuiContext::create(root, {}, application.app_controller());
        if (!fixture.check(context && (*context)->render_init(application.renderer()),
                           "initialize tooltip renderer"))
            return;

        auto buildTooltip =
            [&](JsonArray effects) -> std::expected<std::shared_ptr<Pane>, StarException> {
            auto armor = HeadArmor::create(root, armorConfig, "/",
                                           JsonObject{{"statusEffects", std::move(effects)}});
            if (!armor)
                return std::unexpected(std::move(armor.error()));
            return item_tooltip_builder::build_item_tooltip(**context, *armor);
        };
        auto expectRows = [&](JsonArray effects, std::initializer_list<std::string_view> labels) {
            auto tooltip = buildTooltip(std::move(effects));
            if (!fixture.check(tooltip && *tooltip, "build effect tooltip"))
                return;
            auto rows = (*tooltip)->require_child<ListWidget>("statusList");
            if (!fixture.check(rows && (*rows)->list_size() == labels.size(),
                               "match number of visible effect rows"))
                return;
            std::size_t index = 0;
            for (auto expectedLabel : labels) {
                auto row = (*rows)->item_at(index++);
                if (!fixture.check(bool(row), "locate effect row"))
                    return;
                auto label = row->require_child<LabelWidget>("statusLabel");
                auto image = row->require_child<ImageWidget>("statusImage");
                if (!fixture.check(label && image, "locate effect label and image"))
                    return;
                auto path = (*image)->image();
                if (!fixture.check(path && *path == iconPath &&
                                       (*label)->text() == String(expectedLabel),
                                   "match effect icon and label in display order"))
                    return;
            }
        };

        expectRows({}, {});
        if (poisonCatalog) {
            expectRows({base, JsonObject{{"stat", "fixtureUnmapped"}, {"amount", 1}}, amount,
                        effective},
                       {"25.0%", "--3.50", "-50.0%"});
            auto missingIcon = buildTooltip({JsonObject{{"stat", "fixtureBroken"}, {"amount", 1}}});
            fixture.check(!missingIcon &&
                              std::string_view(missingIcon.error().what()).contains("icon"),
                          "missing stat icon fails at the row");
            fixture.check(!buildTooltip({"fixture-tooltip-named"}),
                          "named item reports the malformed catalog");
        } else {
            expectRows({"fixture-tooltip-iconless", "fixture-tooltip-named",
                        "fixture-tooltip-named"},
                       {"Named effect", "Named effect"});
            auto unknownFirst = buildTooltip({"fixture-tooltip-unknown", base});
            fixture.check(!unknownFirst &&
                              std::string_view(unknownFirst.error().what())
                                  .contains("No such unique stat effect 'fixture-tooltip-unknown'"),
                          "unknown first name fails before reading numeric config");
            auto numericFirst = buildTooltip({base, "fixture-tooltip-unknown"});
            auto assets = root.assets();
            if (!fixture.check(bool(assets), "load tooltip fixture assets"))
                return;
            auto stats = (*assets)->json("/interface/stats/stats.config");
            fixture
                .check(!numericFirst && !stats &&
                           std::string_view(numericFirst.error().what()) == stats.error().what(),
                       "first numeric effect reports the stats asset error before an unknown name");
        }
    }
}

const GameTestRegistration TOOLTIP_EFFECT_SOURCES(
    "ItemTooltip", "LazilyLoadsEffectSourcesInRowOrder",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_tooltip_effect_sources); });

void exercise_crafting(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    // This test player has no starter outfit for the tutorial to reclaim on exit.
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto item = ItemDescriptor::create("perfectlygenericitem", 1);
    ASSERT_TRUE(item);
    auto produced = [&] { return player->inventory()->has_count_of_item(*item); };

    constexpr float SHORT_DURATION = 1.0f / 128;
    for (auto [duration, disableTimer] : {std::pair{SHORT_DURATION, false}, std::pair{0.0f, false},
                                          std::pair{SHORT_DURATION, true}}) {
        SCOPED_TRACE(Star::format("duration={}, disableTimer={}", duration, disableTimer));
        Json recipe = JsonObject{{"duration", duration},
                                 {"input", JsonArray{}},
                                 {"output", JsonObject{{"item", item->name()}, {"count", 3}}}};
        Json settings = JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                                   {"craftCount", 2},
                                   {"disableTimer", disableTimer},
                                   {"requiresBlueprint", false}};
        auto created = CraftingPane::create(**context, client->world_client(), player, settings);
        ASSERT_TRUE(created) << created.error().what();
        Pane& pane = **created;
        ASSERT_TRUE(pane.displayed());
        auto list = pane.require_child<ListWidget>("scrollArea.itemList");
        auto count = pane.require_child<TextBoxWidget>("tbSpinCount");
        auto button = pane.require_child<ButtonWidget>("btnCraft");
        ASSERT_TRUE(list && count && button);
        ASSERT_EQ((*list)->list_size(), 1u);
        ASSERT_TRUE((*list)->set_selected(0));
        ASSERT_TRUE(pane.update(0));
        ASSERT_TRUE((*count)->set_text("5"));
        ASSERT_EQ((*count)->get_text(), "x5");
        auto before = produced();
        ASSERT_TRUE((*button)->set_pressed(true));
        auto released = (*button)->set_pressed(false);
        ASSERT_TRUE(released) << released.error().what();
        if (duration > 0 && !disableTimer) {
            EXPECT_EQ(produced(), before);
            ASSERT_TRUE(pane.update(duration / 2));
            EXPECT_EQ(produced(), before);
            ASSERT_TRUE(pane.update(duration / 2));
            EXPECT_EQ(produced(), before + 6);
            EXPECT_EQ((*count)->get_text(), "x3");
            ASSERT_TRUE(pane.update(duration * 8));  // Discard overshoot; only one batch.
            EXPECT_EQ(produced(), before + 12);
            EXPECT_EQ((*count)->get_text(), "x1");
            ASSERT_TRUE(pane.update(0));
            EXPECT_EQ(produced(), before + 12);
            ASSERT_TRUE(pane.update(duration));  // Last batch contains only one craft.
        }
        EXPECT_EQ(produced(), before + 15);
        EXPECT_EQ((*count)->get_text(), "x1");
        ASSERT_TRUE(pane.update(1));
        EXPECT_EQ(produced(), before + 15);
        ASSERT_TRUE(pane.dismissed());
    }
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration CRAFTING_BATCHES("CraftingPane", "TimedBatchesAndInstantQuantity",
                                            [](GameTest& fixture) {
                                                run_surface_scenario(fixture, exercise_crafting);
                                            });

void exercise_crafting_inventory_refresh(GameTest& fixture, Application const& application) {
    auto succeeded = [&]<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    { return fixture.check(bool(result), result ? operation : result.error().what()); };
    auto& root = fixture.root();
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load runtime configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "start with the materials filter off"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize native GUI renderer"))
        return;

    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start test universe"))
        return;
    auto close = make_scope_exit([&] { succeeded((*universe)->close(), "close test universe"); });
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    if (!succeeded((*universe)->warp_player(InstanceWorldId("outpost")), "enter test world"))
        return;
    player->set_admin(false);

    auto inventory = player->inventory();
    auto database = root.content().get<ItemDatabase>();
    auto wrongMaterial = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "wrong"}});
    auto material = ItemDescriptor::create("plantfibre", 4, JsonObject{{"grade", "right"}});
    auto output = ItemDescriptor::create("torch");
    if (!succeeded(database, "load item database") ||
        !succeeded(wrongMaterial, "create the mismatched material descriptor") ||
        !succeeded(material, "create the exact material descriptor") ||
        !succeeded(output, "create output descriptor") ||
        !fixture.check(inventory->consume_currency("money", inventory->currency("money")),
                       "clear initial money"))
        return;
    auto install = [&](ItemDescriptor const& descriptor) {
        auto item = (*database)->item(descriptor);
        if (!succeeded(item, "instantiate exact stock") ||
            !fixture.check(*item && (*item)->descriptor() == descriptor,
                           "stock preserves its requested descriptor"))
            return false;
        auto leftover = inventory->add_to_bags(std::move(*item));
        return succeeded(leftover, "install exact stock in bags") &&
               fixture.check(!*leftover && inventory->has_count_of_item(descriptor, true) ==
                                               descriptor.count(),
                             "all inserted stock is available under the exact descriptor");
    };

    Json recipe = JsonObject{{"duration", 0},
                             {"input", JsonArray{material->with_count(2).to_json()}},
                             {"currencyInputs", JsonObject{{"money", 7}}},
                             {"matchInputParameters", true},
                             {"output", output->with_count(3).to_json()}};
    // Exercise synchronous refresh requests from list selection callbacks too.
    Json itemList = JsonObject{{"callback", "filter"}};
    Json scrollArea = JsonObject{{"children", JsonObject{{"itemList", std::move(itemList)}}}};
    Json settings =
        JsonObject{{"recipes", JsonArray{std::move(recipe)}},
                   {"requiresBlueprint", false},
                   {"paneLayoutOverride", JsonObject{{"scrollArea", std::move(scrollArea)}}}};
    auto created = CraftingPane::create(**context, client->world_client(), player, settings);
    if (!succeeded(created, "construct native crafting pane"))
        return;
    Pane& pane = **created;
    if (!succeeded(pane.displayed(), "display native crafting pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss crafting pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto count = pane.require_child<TextBoxWidget>("tbSpinCount");
    auto craftButton = pane.require_child<ButtonWidget>("btnCraft");
    auto materialsButton = pane.require_child<ButtonWidget>("btnFilterHaveMaterials");
    if (!succeeded(list, "find recipe list") || !succeeded(count, "find count") ||
        !succeeded(craftButton, "find craft button") ||
        !succeeded(materialsButton, "find materials filter") ||
        !fixture.check((*list)->list_size() == 1,
                       "the unfiltered pane includes its configured recipe"))
        return;
    auto row = (*list)->item_at(0);
    auto overlay = row->require_child<ImageWidget>("notcraftableoverlay");
    if (!succeeded(overlay, "find uncraftable overlay") ||
        !succeeded((*list)->set_selected(0), "select the recipe") ||
        !succeeded(pane.update(0), "refresh the selected recipe") ||
        !fixture.check((*overlay)->active(), "the empty inventory is visibly uncraftable"))
        return;

    auto refresh = [&]() {
        for (int i = 0; i < 30; ++i) {
            if (!succeeded(pane.update(0), "advance the pane to its periodic recipe refresh"))
                return false;
        }
        return true;
    };
    auto press = [&](ButtonWidget& button) {
        return succeeded(button.set_pressed(true), "press native button") &&
               succeeded(button.set_pressed(false), "release native button");
    };
    auto produced = [&] { return inventory->has_count_of_item(*output); };
    auto expectBlocked = [&](std::string_view reason) {
        auto before = produced();
        auto money = inventory->currency("money");
        auto exactStock = inventory->has_count_of_item(*material, true);
        return fixture.check((*overlay)->active(), reason) && press(**craftButton) &&
               fixture.check(produced() == before && inventory->currency("money") == money &&
                                 inventory->has_count_of_item(*material, true) == exactStock,
                             "even direct invocation of the blocked craft action cannot debit or "
                             "produce items");
    };

    if (!install(*wrongMaterial) ||
        !succeeded(inventory->add_currency("money", 14), "fund two crafts") || !refresh() ||
        !expectBlocked("a name-only match is visibly uncraftable"))
        return;
    if (!install(*material) ||
        !fixture.check(inventory->consume_currency("money", 8), "leave only six pixels") ||
        !refresh() || !expectBlocked("an insufficient balance is visibly uncraftable"))
        return;
    if (!succeeded(inventory->add_currency("money", 8), "restore balance") || !refresh() ||
        !fixture.check((*list)->selected_widget() == row, "refresh retains the selected row") ||
        !fixture.check(!(*overlay)->active(),
                       "exact stock and sufficient balance hide the overlay") ||
        !succeeded((*count)->set_text("5"), "enter an unaffordable craft count") ||
        !fixture.check((*count)->get_text() == "x2", "quantity is clamped to available batches") ||
        !press(**materialsButton) ||
        !fixture.check((*materialsButton)->is_checked(), "enable the materials filter") ||
        !fixture.check((*list)->selected_widget() == row,
                       "filter retains the selected affordable row"))
        return;

    auto before = produced();
    if (!press(**craftButton))
        return;
    fixture.check(produced() == before + 6, "craft two batches from the selected row");
    fixture.check(inventory->currency("money") == 0, "craft debits the exact money cost");
    fixture.check(inventory->has_count_of_item(*material, true) == 0,
                  "craft consumes only the exact material");
    fixture.check(inventory->has_count_of_item(*wrongMaterial, true) == 4,
                  "craft retains mismatched stock");
    fixture.check((*list)->list_size() == 0, "the refresh after debiting removes the filtered row");
    fixture.check((*count)->get_text() == "x1", "craft count resets after production");
}

const GameTestRegistration CRAFTING_INVENTORY_REFRESH(
    "CraftingPane", "MaterialAndCurrencyRefreshKeepsRowsAndButtonsInSync",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_crafting_inventory_refresh); });

void exercise_crafting_blueprint_reload(GameTest& fixture, Application const& application) {
    auto succeeded = []<typename Result>(Result const& result, std::string_view operation)
    requires requires {
        bool(result);
        { result.error().what() } -> std::convertible_to<std::string_view>;
    }
    { return GameTest::check(bool(result), result ? operation : result.error().what()); };
    auto& root = fixture.root();
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load runtime configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "turn the materials filter off"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize native GUI renderer"))
        return;

    auto universe = TestUniverse::create(root, {800, 600});
    if (!succeeded(universe, "start test universe"))
        return;
    auto close = make_scope_exit([&] { succeeded((*universe)->close(), "close test universe"); });
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    if (!succeeded((*universe)->warp_player(InstanceWorldId("outpost")), "enter test world"))
        return;
    player->set_admin(false);

    // Use a plain stackable item whose instance parameters survive construction.
    // The same item name carries three exact blueprint identities.
    auto output = [](String variant) {
        return ItemDescriptor::create("plantfibre", 1,
                                      JsonObject{{"blueprintReloadProbe", std::move(variant)}});
    };
    auto shared = output("shared");
    auto retired = output("retired");
    auto incoming = output("incoming");
    if (!succeeded(shared, "create retained blueprint descriptor") ||
        !succeeded(retired, "create old-only blueprint descriptor") ||
        !succeeded(incoming, "create new-only blueprint descriptor"))
        return;
    auto oldBlueprints = player->blueprints();
    oldBlueprints->add(*shared);
    oldBlueprints->add(*retired);
    auto recipe = [](ItemDescriptor const& descriptor) -> Json {
        return JsonObject{{"duration", 0},
                          {"input", JsonArray{}},
                          {"output", descriptor.with_count(3).to_json()}};
    };
    Json settings =
        JsonObject{{"recipes", JsonArray{recipe(*shared), recipe(*retired), recipe(*incoming)}},
                   {"requiresBlueprint", true}};
    auto created = CraftingPane::create(**context, client->world_client(), player, settings);
    if (!succeeded(created, "construct native crafting pane"))
        return;
    Pane& pane = **created;
    if (!succeeded(pane.displayed(), "display native crafting pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss crafting pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto craft = pane.require_child<ButtonWidget>("btnCraft");
    if (!succeeded(list, "find recipe list") || !succeeded(craft, "find craft button"))
        return;

    auto rowFor = [&](ItemDescriptor const& descriptor) -> std::shared_ptr<Widget> {
        for (std::size_t i = 0; i < (*list)->list_size(); ++i) {
            auto row = (*list)->item_at(i);
            auto icon = row->require_child<ItemSlotWidget>("itemIcon");
            if (!succeeded(icon, "find row item icon"))
                return {};
            auto item = (*icon)->item();
            if (item && item->descriptor() == descriptor)
                return row;
        }
        return {};
    };
    auto sharedRow = rowFor(*shared);
    if (!fixture.check((*list)->list_size() == 2,
                       "the pane initially lists exactly two blueprints") ||
        !fixture.check(sharedRow && rowFor(*retired) && !rowFor(*incoming),
                       "the open pane lists only the old library's exact blueprints"))
        return;
    auto sharedUnread = sharedRow->require_child<ImageWidget>("newIcon");
    if (!succeeded(sharedUnread, "find retained recipe's unread indicator") ||
        !fixture.check((*sharedUnread)->active(), "the retained recipe begins unread") ||
        !succeeded((*list)->set_selected_widget(sharedRow), "select the retained recipe") ||
        !succeeded(pane.update(0), "update the selected recipe"))
        return;

    auto save = player->disk_store();
    if (!succeeded(save, "save the current player"))
        return;
    auto replacement =
        save->set("blueprints",
                  JsonObject{{"knownBlueprints", JsonArray{shared->to_json(), incoming->to_json()}},
                             {"newBlueprints", JsonArray{shared->to_json(), incoming->to_json()}}});
    if (!succeeded(replacement, "replace the saved blueprint library") ||
        !succeeded(player->disk_load(*replacement), "load the replacement into the same player"))
        return;
    auto currentBlueprints = player->blueprints();
    if (!fixture.check(currentBlueprints != oldBlueprints,
                       "the player publishes a distinct blueprint library"))
        return;
    for (int i = 0; i < 30; ++i) {
        if (!succeeded(pane.update(0), "advance the open pane to its periodic refresh"))
            return;
    }
    auto incomingRow = rowFor(*incoming);
    if (!fixture.check(!pane.is_dismissed() && (*list)->list_size() == 2 && !rowFor(*retired) &&
                           incomingRow,
                       "the same open pane filters using the replacement library") ||
        !fixture.check((*list)->selected_widget() == sharedRow,
                       "the common recipe remains selected"))
        return;
    auto incomingUnread = incomingRow->require_child<ImageWidget>("newIcon");
    if (!succeeded(incomingUnread, "find new recipe's unread indicator") ||
        !fixture.check((*incomingUnread)->active() && (*sharedUnread)->active(),
                       "row indicators query the current library"))
        return;

    auto produced = [&] { return player->inventory()->has_count_of_item(*shared, true); };
    auto before = produced();
    if (!succeeded((*craft)->set_pressed(true), "press the native craft button") ||
        !succeeded((*craft)->set_pressed(false), "release the native craft button"))
        return;
    fixture.check(produced() == before + 3,
                  "the open pane actually crafts the retained multi-output recipe");
    fixture.check(currentBlueprints->is_known(*shared) && !currentBlueprints->is_new(*shared) &&
                      !(*sharedUnread)->active(),
                  "crafting marks the current library's recipe read and hides its indicator");
    fixture.check(currentBlueprints->is_new(*incoming) && (*incomingUnread)->active(),
                  "other current blueprints stay unread");
    fixture.check(oldBlueprints->is_new(*shared) && oldBlueprints->is_new(*retired) &&
                      !oldBlueprints->is_known(*incoming),
                  "the old library retained outside the player remains unchanged");
}

const GameTestRegistration CRAFTING_BLUEPRINT_RELOAD(
    "CraftingPane", "LivePaneUsesReloadedBlueprintLibrary",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_crafting_blueprint_reload); });

void exercise_printer_scan_refresh(GameTest& fixture, Application const& application) {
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
    if (!succeeded(directory, "create temporary printer test directory"))
        return;
    auto cleanup = make_scope_exit(
        [&] { succeeded(File::remove_all(*directory), "remove printer test directory"); });
    auto overlay = File::relative_to(*directory, "assets");
    if (!succeeded(File::create_directory(overlay), "create printer asset overlay"))
        return;

    String const prefix = "printerrefreshprobe";
    String const first = prefix + "a", second = prefix + "b", replacement = prefix + "c";
    String const unprintable = prefix + "excluded", missing = prefix + "missing";
    for (auto const& name : {first, second, replacement, unprintable}) {
        JsonObject object{{"objectName", name},
                          {"shortdescription", name},
                          {"inventoryIcon", "/assetmissing.png"},
                          {"rarity", "common"},
                          {"price", 1},
                          {"printable", name != unprintable},
                          {"orientations",
                           JsonArray{JsonObject{{"image", "/assetmissing.png"},
                                                {"spaces", JsonArray{JsonArray{0, 0}}}}}}};
        if (name == first || name == second)
            object["builder"] = "/printerRefreshProbe.lua";
        auto encoded = Json(std::move(object)).print_json();
        if (!succeeded(encoded, "encode printer probe object") ||
            !succeeded(File::write_file(*encoded, File::relative_to(overlay, name + ".object")),
                       "write printer probe object"))
            return;
    }
    if (!succeeded(File::write_file(String(R"LUA(
    function build(directory, config, parameters)
      sb.logInfo("asterbound printer refresh builder")
      return config, parameters
    end
  )LUA"),
                                    File::relative_to(overlay, "printerRefreshProbe.lua")),
                   "write printer probe builder"))
        return;

    auto ownedRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                 "printer-test.config");
    if (!succeeded(ownedRoot, "open isolated printer test root"))
        return;
    auto& root = **ownedRoot;
    auto configuration = root.configuration();
    if (!succeeded(configuration, "load printer test configuration") ||
        !succeeded((*configuration)->set("bindings", JsonObject{}), "initialize input bindings") ||
        !succeeded((*configuration)->set_path("crafting.filterHaveMaterials", false),
                   "disable the materials filter"))
        return;
    auto input = Input::create(root);
    if (!succeeded(input, "create native input"))
        return;
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    if (!succeeded(context, "create printer GUI context"))
        return;
    (*context)->bind_input(**input);
    if (!succeeded((*context)->render_init(application.renderer()),
                   "initialize the native renderer"))
        return;

    auto factory = root.content().get<PlayerFactory>();
    if (!succeeded(factory, "load player factory"))
        return;
    auto player = (*factory)->create();
    if (!succeeded(player, "create native printer test player") ||
        !succeeded((*player)->finalize_creation(), "initialize player inventory"))
        return;
    (*player)->set_admin(false);
    auto& log = (*player)->log();
    if (!fixture.check(log.add_scanned_object(unprintable), "register an unprintable scan") ||
        !fixture.check(log.add_scanned_object(missing), "register a scan for a missing object"))
        return;

    // The printer has no source entity, so this pane needs no running world.
    Json settings = JsonObject{{"printer", true}, {"requiresBlueprint", false}};
    auto created = CraftingPane::create(**context, {}, *player, settings);
    if (!succeeded(created, "construct native printer pane"))
        return;
    auto& pane = **created;
    if (!succeeded(pane.displayed(), "display native printer pane"))
        return;
    auto dismiss = make_scope_exit([&] { succeeded(pane.dismissed(), "dismiss printer pane"); });
    auto list = pane.require_child<ListWidget>("scrollArea.itemList");
    auto filter = pane.require_child<TextBoxWidget>("filter");
    if (!succeeded(list, "find the printer recipe list") ||
        !succeeded(filter, "find the printer search box"))
        return;
    (*filter)->set_overfill_mode(true);
    if (!fixture.check((*list)->list_size() == 0, "unprintable and missing scans create no rows"))
        return;

    auto expectRows = [&](StringList const& names, std::string_view stage) {
        if (!fixture.check((*list)->list_size() == names.size(),
                           Star::format("{}: expected {} rows, got {}", stage, names.size(),
                                        (*list)->list_size())))
            return false;
        bool matched = true;
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto row = (*list)->item_at(i);
            auto icon = row->require_child<ItemSlotWidget>("itemIcon");
            auto label = row->require_child<LabelWidget>("itemName");
            if (!succeeded(icon, "find the printer row item icon") ||
                !succeeded(label, "find the printer row label"))
                return false;
            auto const& item = (*icon)->item();
            if (!fixture.check(bool(item), "the printer row icon has an item"))
                return false;
            matched &= fixture.check(item->descriptor().name() == names[i],
                                     Star::format("{}: expected row {} item {}, got {}", stage, i,
                                                  names[i], item->descriptor().name()));
            matched &= fixture.check((*label)->text() == names[i],
                                     Star::format("{}: expected row {} label {}, got {}", stage, i,
                                                  names[i], (*label)->text()));
        }
        return matched;
    };
    auto search = [&](String const& text) -> std::expected<void, StarException> {
        auto result = (*filter)->set_text(text);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (!*result)
            return std::unexpected(StarException("Printer search rejected the probe text"));
        return {};
    };
    auto refresh = [&](String const& text, std::string_view operation) {
        return succeeded(search(text), operation);
    };

    if (!fixture.check(log.add_scanned_object(first), "register the first printable scan") ||
        !fixture.check(log.add_scanned_object(second), "register the second printable scan"))
        return;
    auto namesBefore = log.scanned_object_names();
    auto spacedPrefix = prefix + " ";
    bool reentered = false;
    {
        // Both initial items use the same builder, so the first build mutates the
        // live log before enumeration can visit the second, regardless of order.
        class BuilderSink final : public LogSink {
        public:
            explicit BuilderSink(std::function<std::expected<void, StarException>()> callback)
                : callback_(std::move(callback)) {}

            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message == "asterbound printer refresh builder" &&
                    std::this_thread::get_id() == thread_)
                    return callback_();
                return {};
            }
        private:
            std::function<std::expected<void, StarException>()> callback_;
            std::thread::id const thread_ = std::this_thread::get_id();
        };
        auto sink = std::make_shared<BuilderSink>([&]() -> std::expected<void, StarException> {
            if (std::exchange(reentered, true))
                return {};
            log.clear_scanned_objects();
            if (!log.add_scanned_object(replacement))
                return std::unexpected(
                    StarException("Printer probe failed to replace the scan list"));
            return search(spacedPrefix);  // Ask for a second refresh from inside the first.
        });
        root.logger().add_sink(sink);
        auto removeSink = make_scope_exit([&] { root.logger().remove_sink(sink); });
        if (!refresh(prefix, "refresh while the item builder replaces the scans"))
            return;
    }
    if (!fixture.check(reentered, "item construction reentered the printer UI"))
        return;
    fixture.check(log.scanned_object_names() == StringList{replacement},
                  "the live log contains the replacement scan");
    fixture.check(StringSet::from(std::move(namesBefore)) ==
                      StringSet{first, second, unprintable, missing},
                  "the pre-refresh scan snapshot owns its names after replacement");
    if (!expectRows({first, second}, "in-flight refresh retains captured scans") ||
        !refresh(prefix, "refresh after scan replacement") ||
        !expectRows({replacement}, "next refresh replaces both stale rows"))
        return;
    log.clear_scanned_objects();
    if (!refresh(spacedPrefix, "refresh after clearing scans") ||
        !expectRows({}, "clearing scans removes the replacement row"))
        return;

    (*player)->set_admin(true);
    if (!refresh(prefix, "refresh in administrator mode") ||
        !expectRows({first, second, replacement},
                    "administrator lists all matching printable objects"))
        return;
    fixture.check(log.scanned_object_names().empty(),
                  "administrator enumeration leaves scans empty");
    (*player)->set_admin(false);
    if (refresh(spacedPrefix, "refresh after leaving administrator mode"))
        expectRows({}, "ordinary player sees no rows with an empty scan log");
}

const GameTestRegistration CRAFTING_PRINTER_SCAN_REFRESH(
    "CraftingPane", "PrinterRefreshUsesOwnedScanNames",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_printer_scan_refresh); });

void exercise_merchant_purchase(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    ASSERT_TRUE(File::write_file(
        String(
            R"({"itemName":"merchantprobeitem","rarity":"common","shortdescription":"Merchant sample","inventoryIcon":"/assetmissing.png"})"),
        File::relative_to(overlay, "merchantprobe.item")));
    ASSERT_TRUE(File::write_file(
        String(
            R"([{"op":"add","path":"/genericScriptContexts/merchantProbe","value":"/merchantProbe.lua"}])"),
        File::relative_to(overlay, "player.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"([{"op":"add","path":"/money/playerMax","value":-1}])"),
                                 File::relative_to(overlay, "currencies.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      local calls, summary = 0, nil
      message.setHandler("onBuy", function(_, isLocal, purchase)
        assert(isLocal)
        calls, summary = calls + 1, purchase
        return true
      end)
      message.setHandler("merchantProbe", function()
        return {calls = calls, summary = summary}
      end)
    end
  )LUA"),
                                 File::relative_to(overlay, "merchantProbe.lua")));
    auto owned = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                             "merchant-test.config");
    ASSERT_TRUE(owned) << owned.error().what();
    auto& root = **owned;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto inventory = player->inventory();
    ASSERT_TRUE(inventory->add_currency("money", std::numeric_limits<std::uint64_t>::max()));
    auto before = inventory->currency("money");
    ASSERT_EQ(before, std::numeric_limits<std::uint64_t>::max());
    auto report = [&] {
        return client->world_client()
            ->send_entity_message(player->entity_id(), "merchantProbe")
            .and_then([](RpcPromise<Json> const& promise) { return promise.result(); });
    };
    auto initial = report();
    ASSERT_TRUE(initial && *initial);
    ASSERT_EQ(**initial, (JsonObject{{"calls", 0}}));

    constexpr std::uint64_t WIDE_PRICE = 1'500'000'000;
    constexpr std::uint64_t HUGE_BUNDLE = std::uint64_t{1} << 62;
    Json parameters = JsonObject{{"maxStack", 10}, {"merchantProbe", true}};
    auto item = ItemDescriptor::create("merchantprobeitem", 5, parameters);
    ASSERT_TRUE(item);
    JsonObject
        settings{{"buyFactor", 1.0},
                 {"sellFactor", 1.0},
                 {"items",
                  JsonArray{
                      JsonObject{{"item", item->to_json()}, {"price", WIDE_PRICE}},
                      JsonObject{{"item", item->to_json()}, {"price", 0}},
                      JsonObject{{"item", JsonArray{item->name(), 0, parameters}}, {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), 5, JsonObject{{"maxStack", 0}}}},
                                 {"price", 1}},
                      JsonObject{{"item", JsonArray{item->name(), HUGE_BUNDLE,
                                                    JsonObject{{"maxStack", HUGE_BUNDLE}}}},
                                 {"price", 1}},
                      JsonObject{{"item", item->to_json()}, {"price", HUGE_BUNDLE}},
                  }}};
    auto created = MerchantPane::create(**context, client->world_client(), player, settings,
                                        player->entity_id());
    ASSERT_TRUE(created) << created.error().what();
    Pane& pane = **created;
    ASSERT_TRUE(pane.displayed());
    auto merchantTabs = pane.find_child<TabSetWidget>("buySellTabs");
    ASSERT_TRUE(merchantTabs && *merchantTabs);
    ASSERT_TRUE((*merchantTabs)->tab_select(1));
    EXPECT_EQ((*merchantTabs)->selected_tab(), 1u);
    ASSERT_TRUE((*merchantTabs)->tab_select(0));
    auto list = pane.find_child<ListWidget>("itemList");
    auto count = pane.find_child<TextBoxWidget>("tbCount");
    auto total = pane.find_child<LabelWidget>("lblBuyTotal");
    auto button = pane.find_child<ButtonWidget>("btnBuy");
    ASSERT_TRUE(list && *list && count && *count && total && *total && button && *button);
    ASSERT_EQ((*list)->list_size(), 6u);
    auto clickBuy = [&] {
        return (*button)->set_pressed(true).and_then([&] { return (*button)->set_pressed(false); });
    };

    ASSERT_TRUE((*list)->set_selected(0));
    ASSERT_TRUE(pane.update(0));
    ASSERT_TRUE((*count)->set_text("3"));
    ASSERT_EQ((*count)->get_text(), "x3");
    ASSERT_EQ((*total)->text(), "4500000000");
    auto bought = clickBuy();
    ASSERT_TRUE(bought) << bought.error().what();
    EXPECT_EQ(inventory->currency("money"), before - 3 * WIDE_PRICE);
    std::vector<std::uint64_t> received;
    ASSERT_TRUE(std::as_const(*inventory)
                    .for_each_item([&](InventorySlot const&, std::shared_ptr<Item> const& slotItem)
                                       -> std::expected<void, StarException> {
                        if (slotItem->matches(*item, true))
                            received.push_back(slotItem->count());
                        return {};
                    }));
    std::ranges::sort(received);
    EXPECT_EQ(received, (std::vector<std::uint64_t>{5, 10}));
    auto status = report();
    ASSERT_TRUE(status && *status);
    auto summary = JsonObject{{"item", item->with_count(15).to_json()}, {"total", 3 * WIDE_PRICE}};
    EXPECT_EQ(**status, (JsonObject{{"calls", 1}, {"summary", std::move(summary)}}))
        << (**status).repr().value().utf8();

    // Exercise the callback itself even for the invalid rows that disable the button.
    for (std::size_t row = 1; row < (*list)->list_size(); ++row) {
        SCOPED_TRACE(row);
        ASSERT_TRUE((*list)->set_selected(row));
        ASSERT_TRUE(pane.update(0));
        bool priceOverflow = row == 5;
        ASSERT_TRUE((*count)->set_text(priceOverflow ? "3" : "4"));
        ASSERT_EQ((*count)->get_text(), priceOverflow ? "x3" : "x4");
        ASSERT_EQ((*total)->text(), row == 1 || priceOverflow ? "0" : "4");
        auto rejected = clickBuy();
        ASSERT_TRUE(rejected) << rejected.error().what();
        EXPECT_EQ(inventory->currency("money"), before - 3 * WIDE_PRICE);
        EXPECT_EQ(inventory->has_count_of_item(*item), 15u);
        auto unchanged = report();
        ASSERT_TRUE(unchanged && *unchanged);
        EXPECT_EQ(**unchanged, **status);
    }

    ASSERT_TRUE((*merchantTabs)->tab_select(1));
    auto sellTotal = pane.find_child<LabelWidget>("lblSellTotal");
    ASSERT_TRUE(sellTotal && *sellTotal);
    auto database = root.content().get<ItemDatabase>();
    ASSERT_TRUE(database);
    for (int price : {16'777'217, std::numeric_limits<int>::max()}) {
        auto descriptor =
            ItemDescriptor::create("merchantprobeitem", 1, JsonObject{{"price", price}});
        ASSERT_TRUE(descriptor);
        auto stack = (*database)->item(*descriptor);
        ASSERT_TRUE(stack && *stack);
        auto remainder = (*created)->add_items(*stack);
        ASSERT_TRUE(remainder && !*remainder);
        EXPECT_EQ((*sellTotal)->text(), price == 16'777'217 ? String("16777217") : String("0"));
    }

    ASSERT_TRUE(pane.dismissed());
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration MERCHANT_PURCHASE(
    "MerchantPane", "PurchasesFullBundlesAcrossStacksWithExactSummary",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_merchant_purchase); });

}  // namespace
#endif
