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
import star.resource_graph;

namespace Star {

class Assets;
class ContentRuntime;
class Root;
class ItemDatabase;
class SpeciesDatabase;

struct SpeciesCharCreationTooltip {
    String title;
    String subTitle;
    String description;
};

struct SpeciesGenderOption {
    // Invalid native option names are rejected only when selected for creation.
    std::optional<Gender> gender;
    String name;
    String image;
    String characterImage;
    StringList hairOptions;
    String hairGroup;
    StringList shirtOptions;
    StringList pantsOptions;
    String facialHairGroup;
    StringList facialHairOptions;
    String facialMaskGroup;
    StringList facialMaskOptions;
};

struct SpeciesOption {
    String species;
    bool headOptionAsHairColor = false;
    bool headOptionAsFacialhair = false;
    bool altOptionAsUndyColor = false;
    bool altOptionAsHairColor = false;
    bool altOptionAsFacialMask = false;
    bool hairColorAsBodySubColor = false;
    bool bodyColorAsFacialMaskSubColor = false;
    bool altColorAsFacialMaskSubColor = false;
    List<SpeciesGenderOption> genderOptions;
    StringList bodyColorDirectives;
    StringList undyColorDirectives;
    StringList hairColorDirectives;
};

struct CharacterCreationResult {
    HumanoidIdentity identity;
    JsonObject humanoidParameters;
    JsonObject armor;
};

class SpeciesDefinition {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SpeciesDefinition(ConstructionKey, ContentRuntime& content) : content_(content) {}
    [[nodiscard]] static std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
    create(ContentRuntime& content, Assets const& assets, Json const& config);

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
    [[nodiscard]] std::expected<void, StarException> init_(Assets const& assets,
                                                           Json const& config);
    [[nodiscard]] std::expected<Json, StarException>
    read_humanoid_config_(Assets const& assets) const;
    ContentRuntime& content_;
    String kind_;
    SpeciesCharCreationTooltip tooltip_;
    Json config_;
    String humanoidConfig_;
    Json humanoidOverrides_;  // Null represents missing, null or empty object overrides.
    List<Personality> personalities_;
    StringList nameGen_;
    StringList ouchNoises_;
    SpeciesOption options_;
    List<ItemDescriptor> defaultItems_;
    List<ItemDescriptor> defaultBlueprints_;
    StringList charGenTextLabels_;
    String skull_;
    List<PersistentStatusEffect> statusEffects_;
    String effectDirectives_;

    StringList buildScripts_;
    StringList creationScripts_;

    friend class SpeciesDatabase;
};

class SpeciesDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    SpeciesDatabase(ConstructionKey, Root& root, std::shared_ptr<LuaRoot> luaRoot)
        : root_(root),
          luaRoot_(std::move(luaRoot)) {}
    [[nodiscard]] static std::expected<std::shared_ptr<SpeciesDatabase>, StarException>
    create(ResourceInputs<SpeciesDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
    species(String const& kind) const;
    StringMap<std::shared_ptr<SpeciesDefinition const>> const& all_species() const& {
        return species_;
    }
    StringMap<std::shared_ptr<SpeciesDefinition const>> const& all_species() const&& = delete;

    [[nodiscard]] std::expected<Json, StarException> humanoid_config(
        HumanoidIdentity const& identity, JsonObject parameters = {}, Json config = {},
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;
    [[nodiscard]] std::expected<CharacterCreationResult, StarException> create_humanoid(
        String name, String const& speciesChoice, std::size_t genderChoice, std::size_t bodyColor,
        std::size_t alty, std::size_t hairChoice, std::size_t heady, std::size_t shirtChoice,
        std::size_t shirtColor, std::size_t pantsChoice, std::size_t pantsColor,
        std::size_t personality, LuaVariadic<LuaValue> const& ext = {},
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;

    [[nodiscard]] std::expected<CharacterCreationResult, StarException> generate_humanoid(
        String const& species, std::int64_t seed, std::optional<Gender> gender = {},
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt) const;
private:
    struct HumanoidChoices {
        std::size_t gender;
        std::size_t bodyColor;
        std::size_t alty;
        std::size_t hair;
        std::size_t heady;
        std::size_t shirt;
        std::size_t shirtColor;
        std::size_t pants;
        std::size_t pantsColor;
        std::size_t personality;
    };

    struct ScriptContext {
        // The Lua environment must be destroyed before releasing the lock.
        std::unique_lock<std::recursive_mutex> lock;
        LuaContext context;
    };

    [[nodiscard]] std::expected<ScriptContext, StarException> create_script_context_(
        StringList const& scripts,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;
    [[nodiscard]] std::expected<CharacterCreationResult, StarException> create_scripted_humanoid_(
        String const& name, String const& speciesChoice, StringList const& scripts,
        HumanoidChoices const& choices, LuaVariadic<LuaValue> const& ext,
        std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const;
    [[nodiscard]] static std::expected<CharacterCreationResult, StarException>
    create_native_humanoid_(String name, SpeciesDefinition const& definition,
                            SpeciesGenderOption const& gender, HumanoidChoices const& choices);

    Root& root_;

    StringMap<std::shared_ptr<SpeciesDefinition const>> species_;

    mutable std::recursive_mutex luaMutex_;
    std::shared_ptr<LuaRoot> luaRoot_;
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
