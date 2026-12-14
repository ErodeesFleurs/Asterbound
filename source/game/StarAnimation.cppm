module;
import star.format;
import std;
import star.string;
import star.json;

import star.asset_path;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;

import star.vector;
namespace Star {

struct Drawable;
class Root;
struct Particle;

class Animation {
public:
    // A clock snapshot contains no assets, tags, or other animation payload.
    struct PlaybackState {
        float timer;
        bool completed;
    };

    [[nodiscard]] PlaybackState playback_state() const;
    // Samples an owned display animation without advancing the source animation.
    void sample_playback(PlaybackState const& previous, float elapsed);

    // config can be either a path to a config or a literal config.
    [[nodiscard]] static std::expected<Animation, StarException>
    create(Root& root, Json config = {}, String const& directory = {});

    void set_angle(float angle);

    void set_processing(DirectivesGroup processing);

    void set_color(Color color);

    void set_tag(String name, String value);
    void clear_tags();

    // Rotation preserves the anchor distance. Query it without loading the frame image.
    [[nodiscard]] float offset_radius() const {
        return offset_.magnitude();
    }

    [[nodiscard]] std::expected<Drawable, StarException> drawable(float pixelSize) const;

    void update(float dt);

    [[nodiscard]] bool is_complete() const;
    void reset();
private:
    friend struct Particle;
    struct Preparation;
    [[nodiscard]] static std::expected<Preparation, StarException>
    prepare_(Root& root, Json config, String const& directory = {});

    explicit Animation(Root& root) : root_(root) {}
    enum class Mode { Stop, EndAndDisappear, LoopForever };
    inline static constexpr auto MODE_NAMES =
        sorted_enum_names(std::to_array<std::pair<Mode, std::string_view>>(
            {{Mode::Stop, "Stop"},
             {Mode::EndAndDisappear, "EndAndDisappear"},
             {Mode::LoopForever, "LoopForever"}}));
    int frame_at_(float timer) const;
    float advance_timer_(float timer, float elapsed) const;
    void set_frame_(int frame);
    void refresh_image_();
    std::reference_wrapper<Root> root_;

    Mode mode_;
    int frameCount_;
    int variantOffset_ = 0;
    float cycle_;
    float frameDuration_;
    float duration_;
    float angle_;
    Vec2F offset_;
    bool centered_;
    DirectivesGroup processing_;
    Color color_;

    // A plain numbered sheet needs only its base path and the current sub-path.
    // Other paths retain the original template for non-recursive tag expansion.
    String frameTemplate_;
    AssetPath image_;
    StringMap<String> tags_;
    bool appendFrame_ = false;
    bool automaticIndex_ = true;
    int frame_ = -1;
    float timer_ = 0;
    bool completed_ = false;
};

struct Animation::Preparation {
    explicit Preparation(Root& root) : animation(root) {}

    Animation animation;
    std::uint64_t maxVariant;

    void initialize_variant();
};

}  // namespace Star

export module star.animation;

export namespace Star {
using ::Star::Drawable;
using ::Star::Animation;
}  // namespace Star
