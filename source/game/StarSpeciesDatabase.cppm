module;
import std;
import star.format;
import star.lua;
import star.json;
import star.game_types;
import star.string;
import star.list;
import star.map;
import star.item_descriptor;
import star.humanoid;
import star.status_types;
import star.lua_root;

namespace Star {

class Root;
class ItemDatabase;
class SpeciesDatabase;

struct SpeciesCharCreationTooltip {
    String title;
    String sub_title;
    String description;
};

struct SpeciesGenderOption {
    // Invalid native option names are rejected only when selected for creation.
    std::optional<Gender> gender;
    String name;
    String image;
    String character_image;
    StringList hair_options;
    String hair_group;
    StringList shirt_options;
    StringList pants_options;
    String facial_hair_group;
    StringList facial_hair_options;
    String facial_mask_group;
    StringList facial_mask_options;
};

struct SpeciesOption {
    String species;
    bool head_option_as_hair_color = false;
    bool head_option_as_facialhair = false;
    bool alt_option_as_undy_color = false;
    bool alt_option_as_hair_color = false;
    bool alt_option_as_facial_mask = false;
    bool hair_color_as_body_sub_color = false;
    bool body_color_as_facial_mask_sub_color = false;
    bool alt_color_as_facial_mask_sub_color = false;
    List<SpeciesGenderOption> gender_options;
    StringList body_color_directives;
    StringList undy_color_directives;
    StringList hair_color_directives;
};

struct CharacterCreationResult {
    HumanoidIdentity identity;
    JsonObject humanoid_parameters;
    JsonObject armor;
};

class SpeciesDefinition {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SpeciesDefinition(ConstructionKey, Root& root) : m_root(root) {}
    [[nodiscard]] static std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
    create(Root& root, Json const& config);

    // Borrowed values remain valid while this definition is owned.
    Json const& config() const;
    String const& kind() const;
    SpeciesOption const& options() const;
    [[nodiscard]] std::expected<Json, StarException> humanoid_config() const;
    List<Personality> const& personalities() const;
    String const& name_gen(Gender gender) const;
    String const& ouch_noise(Gender gender) const;
    List<ItemDescriptor> const& default_items() const;
    List<ItemDescriptor> const& default_blueprints() const;
    StringList const& char_gen_text_labels() const;
    String const& skull() const;
    List<PersistentStatusEffect> const& status_effects() const;
    String const& effect_directives() const;

    SpeciesCharCreationTooltip const& tooltip() const;
private:
    [[nodiscard]] std::expected<void, StarException> init(Json const& config);
    Root& m_root;
    String m_kind;
    SpeciesCharCreationTooltip m_tooltip;
    Json m_config;
    String m_humanoid_config;
    Json m_humanoid_overrides;  // Null represents missing, null or empty object overrides.
    List<Personality> m_personalities;
    StringList m_name_gen;
    StringList m_ouch_noises;
    SpeciesOption m_options;
    List<ItemDescriptor> m_default_items;
    List<ItemDescriptor> m_default_blueprints;
    StringList m_char_gen_text_labels;
    String m_skull;
    List<PersistentStatusEffect> m_status_effects;
    String m_effect_directives;

    StringList m_build_scripts;
    StringList m_creation_scripts;

    friend class SpeciesDatabase;
};

class SpeciesDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SpeciesDatabase(ConstructionKey, Root& root, std::shared_ptr<LuaRoot> lua_root)
        : m_root(root),
          m_lua_root(std::move(lua_root)) {}
    [[nodiscard]] static std::expected<std::shared_ptr<SpeciesDatabase>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
    species(String const& kind) const;
    StringMap<std::shared_ptr<SpeciesDefinition const>> const& all_species() const& {
        return m_species;
    }
    StringMap<std::shared_ptr<SpeciesDefinition const>> const& all_species() const&& = delete;

    [[nodiscard]] std::expected<Json, StarException>
    humanoid_config(HumanoidIdentity const& identity, JsonObject parameters = {}, Json config = {},
                    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog =
                        std::nullopt) const;
    [[nodiscard]] std::expected<CharacterCreationResult, StarException>
    create_humanoid(String name, String const& species_choice, std::size_t gender_choice,
                    std::size_t body_color, std::size_t alty, std::size_t hair_choice,
                    std::size_t heady, std::size_t shirt_choice, std::size_t shirt_color,
                    std::size_t pants_choice, std::size_t pants_color, std::size_t personality,
                    LuaVariadic<LuaValue> const& ext = {},
                    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog =
                        std::nullopt) const;

    [[nodiscard]] std::expected<CharacterCreationResult, StarException>
    generate_humanoid(String const& species, std::int64_t seed, std::optional<Gender> gender = {},
                      std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog =
                          std::nullopt) const;
private:
    struct HumanoidChoices {
        std::size_t gender;
        std::size_t body_color;
        std::size_t alty;
        std::size_t hair;
        std::size_t heady;
        std::size_t shirt;
        std::size_t shirt_color;
        std::size_t pants;
        std::size_t pants_color;
        std::size_t personality;
    };

    struct ScriptContext {
        // The Lua environment must be destroyed before releasing the lock.
        std::unique_lock<std::recursive_mutex> lock;
        LuaContext context;
    };

    [[nodiscard]] std::expected<ScriptContext, StarException> create_script_context(
        StringList const& scripts,
        std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const;
    [[nodiscard]] std::expected<CharacterCreationResult, StarException> create_scripted_humanoid(
        String const& name, String const& species_choice, StringList const& scripts,
        HumanoidChoices const& choices, LuaVariadic<LuaValue> const& ext,
        std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const;
    [[nodiscard]] static std::expected<CharacterCreationResult, StarException>
    create_native_humanoid(String name, SpeciesDefinition const& definition,
                           SpeciesGenderOption const& gender, HumanoidChoices const& choices);

    Root& m_root;

    StringMap<std::shared_ptr<SpeciesDefinition const>> m_species;

    mutable std::recursive_mutex m_lua_mutex;
    std::shared_ptr<LuaRoot> m_lua_root;
};

}  // namespace Star

export module star.species_database;

export namespace Star {
using ::Star::SpeciesCharCreationTooltip;
using ::Star::SpeciesGenderOption;
using ::Star::SpeciesOption;
using ::Star::CharacterCreationResult;
using ::Star::SpeciesDefinition;
using ::Star::SpeciesDatabase;
}  // namespace Star
