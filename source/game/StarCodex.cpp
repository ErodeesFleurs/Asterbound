import std;
import star.asset_path;
import star.codex;
import star.format;
import star.string;
import star.json;
import star.json_codec;
import star.json_extra;
import star.list;

namespace Star {

std::expected<std::shared_ptr<Codex const>, StarException>
Codex::create(Json const& config, String const& path, String const& defaultIcon) {
    auto result = std::make_shared<Codex>(ConstructionKey{});
    auto id = config.get<String>("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    result->id_ = std::move(*id);
    auto species = config.get<String>("species", "other");
    if (!species)
        return std::unexpected(std::move(species.error()));
    result->species_ = std::move(*species);
    auto title = config.get<String>("title");
    if (!title)
        return std::unexpected(std::move(title.error()));
    result->title_ = std::move(*title);
    auto description = config.get<String>("description", "");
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
    auto pages = config.get<StringList>("contentPages");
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
