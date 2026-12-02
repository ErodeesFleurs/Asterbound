import std;
import star.asset_path;
import star.codex;
import star.format;
import star.string;
import star.json;
import star.json_extra;
import star.list;

namespace Star {

std::expected<std::shared_ptr<Codex const>, StarException>
Codex::create(Json const& config, String const& path, String const& defaultIcon) {
    auto result = std::make_shared<Codex>(ConstructionKey{});
    auto id = config.get_string("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    result->id_ = std::move(*id);
    auto species = config.get_string("species", "other");
    if (!species)
        return std::unexpected(std::move(species.error()));
    result->species_ = std::move(*species);
    auto title = config.get_string("title");
    if (!title)
        return std::unexpected(std::move(title.error()));
    result->title_ = std::move(*title);
    auto description = config.get_string("description", "");
    if (!description)
        return std::unexpected(std::move(description.error()));
    result->description_ = std::move(*description);
    auto icon = config.find("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    result->directory_ = AssetPath::directory(path);
    result->filename_ = AssetPath::filename(path);
    if (*icon && !(*icon)->get().is_null()) {
        auto text = (*icon)->get().string_ptr();
        if (!text)
            return std::unexpected(std::move(text.error()));
        result->icon_ = AssetPath::relative_to(result->directory_, **text);
    } else {
        result->icon_ = AssetPath::relative_to(result->directory_, defaultIcon);
    }
    auto pages = config.get("contentPages").and_then(json_to_string_list);
    if (!pages)
        return std::unexpected(std::move(pages.error()));
    result->pages_ = std::move(*pages);
    auto itemConfig = config.get("itemConfig", Json());
    if (!itemConfig)
        return std::unexpected(std::move(itemConfig.error()));
    result->itemConfig_ = std::move(*itemConfig);
    return result;
}

String const& Codex::page(std::size_t index) const& {
    if (index < pages_.size())
        return pages_[index];
    static String const empty;
    return empty;
}

}  // namespace Star
