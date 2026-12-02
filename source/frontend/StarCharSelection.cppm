module;
import std;
import star.format;
import star.type_identity;
import star.json;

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
import star.uuid;
import star.player_storage;

namespace Star {

class LargeCharPlateWidget;
class Player;

class CharSelectionPane : public Pane {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CharSelectionPane, Pane>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CharSelectionPane>();
    }

    using CreateCharCallback = std::function<std::expected<void, StarException>()>;
    using SelectCharacterCallback =
        std::function<std::expected<void, StarException>(std::shared_ptr<Player> const&)>;
    using DeleteCharacterCallback = std::function<std::expected<void, StarException>(Uuid)>;

    [[nodiscard]] static std::expected<std::shared_ptr<CharSelectionPane>, StarException>
    create(GuiContext& gui_context, std::shared_ptr<PlayerStorage> player_storage,
           CreateCharCallback create_callback, SelectCharacterCallback select_callback,
           DeleteCharacterCallback delete_callback);
    CharSelectionPane(ConstructionKey, GuiContext& gui_context,
                      std::shared_ptr<PlayerStorage> player_storage,
                      CreateCharCallback create_callback, SelectCharacterCallback select_callback,
                      DeleteCharacterCallback delete_callback);

    [[nodiscard]] std::expected<bool, StarException> sendEvent(InputEvent const& event) override;
    [[nodiscard]] std::expected<void, StarException> show() override;
    [[nodiscard]] std::expected<void, StarException> hide() override;
    [[nodiscard]] std::expected<void, StarException> update(float dt) override;
    [[nodiscard]] std::expected<void, StarException> update_character_plates();
    [[nodiscard]] std::expected<void, StarException> set_read_only(bool read_only);
private:
    using Snapshot = PlayerStorage::StoredPlayerSnapshot;

    struct Preview {
        Uuid uuid;
        Snapshot snapshot;
        std::shared_ptr<Player> player;
    };

    struct Plate {
        std::shared_ptr<LargeCharPlateWidget> widget;
        std::optional<Preview> preview;
        bool bound = false;
        bool delete_enabled = false;
    };

    [[nodiscard]] std::expected<void, StarException> init();
    [[nodiscard]] std::expected<void, StarException> shift_characters(int movement);
    [[nodiscard]] std::expected<void, StarException> select_character(std::size_t button_index);
    [[nodiscard]] std::expected<void, StarException> delete_character(std::size_t button_index,
                                                                      Widget const& button);
    [[nodiscard]] std::expected<void, StarException> refresh_plates();
    void clear_previews();
    void update_delete_button(std::size_t button_index);

    std::shared_ptr<PlayerStorage> m_player_storage;
    std::array<Plate, 4> m_plates;
    std::size_t m_down_scroll = 0;
    std::size_t m_last_scroll = 0;
    String m_search;
    bool m_read_only = false;

    CreateCharCallback m_create_callback;
    SelectCharacterCallback m_select_callback;
    DeleteCharacterCallback m_delete_callback;
    std::shared_ptr<TrackerListener> m_reload_tracker;
    ListenerSubscription m_reload_subscription;
};
}  // namespace Star

export module star.char_selection;

export namespace Star {
using ::Star::PlayerStorage;
using ::Star::Player;
using ::Star::CharSelectionPane;
}  // namespace Star
