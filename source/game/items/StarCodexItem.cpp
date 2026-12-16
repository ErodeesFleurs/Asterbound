import std;
import star.asset_path;
import star.assets;
import star.casting;
import star.codex_item;
import star.drawable;
import star.format;
import star.game_types;
import star.item;
import star.json;
import star.list;
import star.player;
import star.player_codexes;
import star.root;
import star.image_metadata_database;
import star.string;
import star.swingable_item;
import star.tool_user_entity;
import star.type_identity;
import star.vector;

namespace Star {

CodexItem::CodexItem(ConstructionKey, Root& root) : Item(root) {}

void CodexItem::query_type(TypeQuery& query) const noexcept {
    query_type_of<CodexItem, Item, SwingableItem>(*this, query);
}

std::string_view CodexItem::dynamic_type_name() const noexcept {
    return Star::type_name<CodexItem>();
}

std::expected<std::shared_ptr<CodexItem>, StarException>
CodexItem::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::make_shared<CodexItem>(ConstructionKey{}, root);
    auto initialized = item->initialize(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = item->initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    item->set_windup_time(0.2f);
    item->set_cooldown_time(0.5f);
    item->requireEdgeTrigger = true;
    auto codexId = item->instance_value("codexId").and_then(
        [](Json const& value) { return value.to_string(); });
    if (!codexId)
        return std::unexpected(std::move(codexId.error()));
    item->codexId_ = std::move(*codexId);
    auto iconPath = item->instance_value("codexIcon").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!iconPath)
        return std::unexpected(std::move(iconPath.error()));
    auto metadata = root.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto icon = Drawable::make_image(**metadata, *iconPath, 1.0f, true, Vec2F());
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    item->icon_ = std::move(*icon);
    item->worldDrawable_ = item->icon_;
    item->worldDrawable_.scale(1.0f / TILE_PIXELS);
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> CodexItem::clone() const {
    return std::make_shared<CodexItem>(*this);
}

std::expected<void, StarException> CodexItem::fire_triggered() {
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto player = as_ref<Player>(itemOwner->get());
    if (!player)
        return {};

    auto codexes = player->get().codexes();
    bool const known = codexes->contains(codexId_);
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto message = (known ? (*assets)->json("/codex.config:messages.alreadyKnown")
                          : (*assets)->json("/codex.config:messages.learned"))
                       .and_then([](Json const& value) { return value.to_string(); });
    if (!message)
        return std::unexpected(std::move(message.error()));

    if (known) {
        codexes->set_read(codexId_, false);
    } else {
        auto learned = codexes->learn(codexId_);
        if (!learned)
            return std::unexpected(std::move(learned.error()));
        if (*learned == CodexLearnResult::NotFound)
            return {};
    }
    return player->get().queue_ui_message(*message);
}

std::expected<List<Drawable>, StarException> CodexItem::drawables() const {
    return List<Drawable>(1, worldDrawable_);
}

Item::IconView CodexItem::primary_icon() const {
    return {std::cref(icon_), {}};
}

std::expected<List<Drawable>, StarException>
CodexItem::drop_drawables(std::optional<std::reference_wrapper<TileDrawer>>) const {
    return drawables();
}

}  // namespace Star
