module;
import std;
import star.format;
import star.json;
import star.string;
import star.renderer;
import star.assets;
import star.logging;

namespace Star {

// One instance per render reload. Layer order is also framebuffer production order.
class EffectLoader {
public:
    EffectLoader(Assets const& assets, Renderer& renderer, Logger& logger, Json const& targets,
                 bool strict);

    [[nodiscard]] std::expected<void, StarException> load_core(String const& name,
                                                               String const& sourceName = {},
                                                               String const& target = {},
                                                               bool bindSpriteMask = false);
    // False keeps the layer addressable by scripts but excludes it from rendering.
    [[nodiscard]] std::expected<bool, StarException> load_layer(StringList const& effects,
                                                                String const& label);
    bool degraded() const noexcept {
        return degraded_;
    }
private:
    [[nodiscard]] std::expected<void, StarException> load_(String const& name, String const& path,
                                                           Json config, String const& target,
                                                           bool bindSpriteMask, bool bundled);
    [[nodiscard]] std::expected<void, StarException>
    check_inputs_(Json const& config, std::set<String> const& outputs) const;

    Assets const& assets_;
    Renderer& renderer_;
    Logger& logger_;
    Json targets_;
    bool strict_;
    bool degraded_ = false;
    std::set<String> unavailable_;
    std::set<String> loaded_;
};

}  // namespace Star

export module star.effect_loader;

export namespace Star {
using ::Star::EffectLoader;
}
