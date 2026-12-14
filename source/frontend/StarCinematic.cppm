module;
import std;
import star.format;
import star.json;
import star.thread;
import star.time;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.input_event;
import star.bi_map;
import star.vector;
import star.text;
import star.audio;
import star.map;
import star.set;

import star.drawable;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.mixer;

namespace Star {

class Player;
class GuiContext;

class Cinematic {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Cinematic>, StarException>
    create(GuiContext& context);

    [[nodiscard]] std::expected<void, StarException> load(Json const& definition);
    [[nodiscard]] std::expected<void, StarException>
    load_optional(std::expected<Json, StarException> definition);

    void set_player(std::shared_ptr<Player> player);

    void update(float dt);
    [[nodiscard]] std::expected<void, StarException> render();

    bool completed() const;
    bool completable() const;

    // this won't synchronize audio, so it should only be used for testing
    void set_time(float timecode);

    void stop();

    [[nodiscard]] std::expected<bool, StarException> handle_input_event(InputEvent const& event);
    bool suppress_input() const;

    bool mute_sfx() const;
    bool mute_music() const;
private:
    explicit Cinematic(GuiContext& context);
    [[nodiscard]] std::expected<void, StarException> load_definition_(Json const& definition);
    std::expected<void, StarException> reject_content_(StarException const& error);

    struct TimeSkip {
        float availableTime;
        float skipToTime;
    };

    struct KeyFrame {
        float timecode;
        std::optional<bool> complete;
        std::optional<float> zoom;
        std::optional<float> alpha;
        std::optional<Vec2F> position;
        std::optional<float> frame;
        std::optional<float> textPercentage;
    };

    struct CameraKeyFrame {
        float timecode;
        float zoom;
        Vec2F pan;
    };

    struct Panel {
        bool useCamera;
        String avatar;
        JsonArray drawables;
        int animationFrames;
        String text;
        std::optional<std::size_t> revealLength;
        TextPositioning textPosition;
        TextStyle textStyle;
        List<KeyFrame> keyFrames;
        float startTime;
        float endTime;
        float loopTime;
    };

    struct PanelValues {
        float zoom;
        float alpha;
        Vec2F position;
        float frame;
        float textPercentage;
        bool completable;
    };

    struct AudioCue {
        AudioCue() {}
        String resource;
        int loops;
        float timecode = 0;
        float endTimecode = 0;
    };

    [[nodiscard]] std::expected<void, StarException>
    draw_drawable_(Drawable const& drawable, float drawableScale, Vec2F const& drawableTranslation);

    void update_camera_(float timecode);

    // since the clock time includes the background fade in/out time, this function gives the adjusted
    // timecode to use for events within the cinematic
    float current_timecode_() const;

    PanelValues determine_panel_values_(std::shared_ptr<Panel> panel, float timecode);

    std::reference_wrapper<GuiContext> guiContext_;

    List<TimeSkip> timeSkips_;
    std::optional<TimeSkip> currentTimeSkip_;

    List<CameraKeyFrame> cameraKeyFrames_;
    List<std::shared_ptr<Panel>> panels_;
    List<AudioCue> audioCues_;
    std::vector<std::shared_ptr<AudioInstance>> activeAudio_;

    // these include the time for background fades so they may not reflect the completion timecode
    Clock timer_;
    float completionTime_{};

    std::optional<Vec4B> backgroundColor_;
    float backgroundFadeTime_{};

    float cameraZoom_{1.0f};
    Vec2F cameraPan_{};

    float drawableScale_{1.0f};
    Vec2F drawableTranslation_{};
    Vec2F windowSize_{};
    RectI scissorRect_{};

    bool scissor_{true};
    bool letterbox_{true};

    std::shared_ptr<Player> player_;

    Vec2F offset_{};

    bool skippable_{true};
    bool suppressInput_{false};

    bool muteSfx_{false};
    bool muteMusic_{false};

    bool completable_{false};
};

}  // namespace Star

export module star.cinematic;

export namespace Star {
using ::Star::Cinematic;
using ::Star::Player;
}  // namespace Star
