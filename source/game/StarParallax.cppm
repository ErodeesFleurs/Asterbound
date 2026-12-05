module;
import star.format;
import std;
import star.string;
import star.json;

import star.color;
import star.list;
import star.data_stream;
import star.directives;
import star.vector;
import star.plant_database;

namespace Star {

class Root;
class ImageMetadataDatabase;

struct ParallaxLayer {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& stream, ParallaxLayer& layer);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& stream, ParallaxLayer const& layer);

    [[nodiscard]] static std::expected<ParallaxLayer, StarException> create(Json const& store);

    Json store() const;

    [[nodiscard]] std::expected<void, StarException> fade_to_sky_color(Color const& skyColor);
    unsigned animation_frame(double epochTime) const;

    List<String> textures;
    Directives directives;
    unsigned frameNumber = 1;
    int frameOffset = 0;
    float animationCycle = 1.0f;
    float alpha = 1.0f;
    Vec2F parallaxValue{1.0f, 1.0f};
    Vec2B repeat{};
    std::optional<float> tileLimitTop;
    std::optional<float> tileLimitBottom;
    float verticalOrigin = 0.0f;
    float zLevel = 0.0f;
    Vec2F parallaxOffset{};
    String timeOfDayCorrelation;
    Vec2F speed{};
    bool followsWind = false;
    std::optional<float> windSpeedMultiplier;
    bool unlit = false;
    bool lightMapped = false;
    float fadePercent = 0.0f;
};
using ParallaxLayers = List<ParallaxLayer>;

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& stream, ParallaxLayer& layer);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& stream, ParallaxLayer const& layer);

// Object managing and rendering the parallax for a World
class Parallax {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    Parallax(ConstructionKey, Root& root) : root_(root) {}

    [[nodiscard]] static std::expected<std::shared_ptr<Parallax>, StarException>
    create(Root& root, String const& assetFile, std::uint64_t seed, float verticalOrigin,
           float hueShift, std::optional<TreeVariant> parallaxTreeVariant = {});
    [[nodiscard]] static std::expected<std::shared_ptr<Parallax>, StarException>
    create(Root& root, Json const& store);

    [[nodiscard]] std::expected<Json, StarException> store() const;

    [[nodiscard]] std::expected<void, StarException> fade_to_sky_color(Color const& skyColor);
    [[nodiscard]] std::expected<std::shared_ptr<Parallax>, StarException>
    create_overlay(String const& assetFile) const;

    ParallaxLayers const& layers() const;
private:
    [[nodiscard]] std::expected<void, StarException>
    build_layer_(Json const& settings, String const& kind,
                 std::shared_ptr<ImageMetadataDatabase const>& imageMetadata);

    Root& root_;
    std::uint64_t seed_ = 0;
    float verticalOrigin_ = 0.0f;
    std::optional<TreeVariant> parallaxTreeVariant_;
    float hueShift_ = 0.0f;
    String imageDirectory_;

    ParallaxLayers layers_;
};

}  // namespace Star

export module star.parallax;

export namespace Star {
using ::Star::Parallax;
using ::Star::ParallaxLayer;
using ::Star::ParallaxLayers;
using ::Star::operator<<;
using ::Star::operator>>;
}  // namespace Star
