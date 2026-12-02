module;

import std;
import star.string;
import star.list;
import star.json;
import star.format;

namespace Star {

class Codex {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit Codex(ConstructionKey) {}
    Codex(Codex const&) = delete;
    Codex& operator=(Codex const&) = delete;
    [[nodiscard]] static std::expected<std::shared_ptr<Codex const>, StarException>
    create(Json const& config, String const& path, String const& defaultIcon);

    String const& id() const& {
        return id_;
    }
    String const& species() const& {
        return species_;
    }
    String const& title() const& {
        return title_;
    }
    String const& description() const& {
        return description_;
    }
    String const& icon() const& {
        return icon_;
    }
    String const& page(std::size_t index) const&;
    List<String> const& pages() const& {
        return pages_;
    }
    Json const& item_config() const& {
        return itemConfig_;
    }
    String const& directory() const& {
        return directory_;
    }
    String const& filename() const& {
        return filename_;
    }

    String const& id() const&& = delete;
    String const& species() const&& = delete;
    String const& title() const&& = delete;
    String const& description() const&& = delete;
    String const& icon() const&& = delete;
    String const& page(std::size_t) const&& = delete;
    List<String> const& pages() const&& = delete;
    Json const& item_config() const&& = delete;
    String const& directory() const&& = delete;
    String const& filename() const&& = delete;
private:
    String id_;
    String species_;
    String title_;
    String description_;
    String icon_;
    List<String> pages_;
    Json itemConfig_;
    String directory_;
    String filename_;
};

}  // namespace Star

export module star.codex;

export namespace Star {
using ::Star::Codex;
}
