module;
import std;
import star.type_identity;
import star.format;
import star.json;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.random;
import star.periodic_function;
import star.ordered_map;

import star.animation;
import star.particle;
import star.animated_part_set;
import star.light_source;
import star.networked_animator;
import star.humanoid;

import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.pane;

namespace Star {

class Player;

struct CharCreationExceptionTag {
    static constexpr std::string_view name() {
        return "CharCreationException";
    }
};
using CharCreationException = StarError<CharCreationExceptionTag, StarException>;

class CharCreationPane : public Pane {
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CharCreationPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CharCreationPane>();
    }

    // The callback here is either called with null (when the user hits the
    // cancel button) or the newly created player (when the user hits the save
    // button).
    [[nodiscard]] static std::expected<std::shared_ptr<CharCreationPane>, StarException>
    create(GuiContext& guiContext,
           std::function<std::expected<void, StarException>(std::shared_ptr<Player>)>
               requestCloseFunc);

    [[nodiscard]] std::expected<void, StarException> randomize();
    [[nodiscard]] std::expected<void, StarException> randomize_name();

    [[nodiscard]] std::expected<void, StarException> tick(float dt) override;
    [[nodiscard]] std::expected<bool, StarException> send_event(InputEvent const& event) override;

    [[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException>
    create_tooltip(Vec2I const&) override;
private:
    explicit CharCreationPane(GuiContext& guiContext);
    [[nodiscard]] std::expected<void, StarException>
    init_(std::function<std::expected<void, StarException>(std::shared_ptr<Player>)>
              requestCloseFunc);
    [[nodiscard]] std::expected<void, StarException> name_box_callback_(Widget& object);

    [[nodiscard]] std::expected<void, StarException> changed_();

    [[nodiscard]] std::expected<void, StarException> create_player_();

    std::shared_ptr<Player> previewPlayer_;

    StringList speciesList_;
    std::vector<std::size_t> speciesOverlayIndices_;

    std::size_t speciesChoice_;
    std::size_t genderChoice_;
    bool syncingGenderButton_ = false;
    std::size_t modeChoice_;
    std::size_t bodyColor_;
    std::size_t alty_;
    std::size_t hairChoice_;
    std::size_t heady_;
    std::size_t shirtChoice_;
    std::size_t shirtColor_;
    std::size_t pantsChoice_;
    std::size_t pantsColor_;
    std::size_t personality_;
};

}  // namespace Star

export module star.char_creation;

export namespace Star {
using ::Star::Player;
using ::Star::CharCreationExceptionTag;
using ::Star::CharCreationException;
using ::Star::CharCreationPane;
}  // namespace Star
