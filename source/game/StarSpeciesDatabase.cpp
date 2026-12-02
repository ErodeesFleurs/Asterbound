import star.json;
import star.json_extra;
import star.string;
import star.list;
import star.image_processing;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.game_types;
import star.random;
import star.map;
import std;
import star.lua;
import star.format;

import star.item_descriptor;
import star.inventory_types;
import star.humanoid;
import star.status_types;
import star.lua_root;
import star.assets;
import star.root;
import star.utility_lua_bindings;
import star.name_generator;

import star.species_database;
import star.root_lua_bindings;
import star.item_database;

namespace Star {

std::expected<std::shared_ptr<SpeciesDatabase>, StarException> SpeciesDatabase::create(Root& root) {
    auto lua_root = LuaRoot::create(root);
    if (!lua_root)
        return std::unexpected(std::move(lua_root.error()));
    auto result = std::make_shared<SpeciesDatabase>(ConstructionKey{}, root, std::move(*lua_root));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("species");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = (*assets)->queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    result->m_species.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto const& path = file.string();
        auto definition = (*assets)->json(path).and_then(
            [&root](Json const& config) { return SpeciesDefinition::create(root, config); });
        if (!definition)
            return std::unexpected((*assets)->with_asset_context(std::move(definition.error()),
                                                                 path, "Loading species"));
        auto const& spelling = (*definition)->kind();
        auto key = spelling.to_lower();
        if (!key)
            return std::unexpected(
                (*assets)->with_asset_context(std::move(key.error()), path, "Loading species"));
        if (!result->m_species.try_emplace(std::move(*key), std::move(*definition)).second)
            return std::unexpected(
                (*assets)->with_asset_context(StarException::
                                                  format("Duplicate species asset with kind '{}'",
                                                         spelling),
                                              path, "Loading species"));
    }
    return result;
}

std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
SpeciesDatabase::species(String const& kind) const {
    // Stored keys are already validated and folded; the common exact lookup needs no conversion.
    if (auto found = m_species.find(kind); found != m_species.end())
        return found->second;
    auto key = kind.to_lower();
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = m_species.find(*key);
    if (found == m_species.end())
        return std::unexpected(StarException::format("Unknown species kind '{}'.", kind));
    return found->second;
}

std::expected<SpeciesDatabase::ScriptContext, StarException> SpeciesDatabase::create_script_context(
    StringList const& scripts,
    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const {
    std::unique_lock locker(m_lua_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto context = m_lua_root->create_context(scripts);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto removed = context->remove("root");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    auto root_callbacks = lua_bindings::makeRootCallbacks(m_root, item_catalog);
    if (!root_callbacks)
        return std::unexpected(std::move(root_callbacks.error()));
    auto installed = context->set_callbacks("root", *root_callbacks);
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    auto utility =
        lua_bindings::make_utility_callbacks(m_root.random(), m_root.logger(), m_root.logMap());
    if (!utility)
        return std::unexpected(std::move(utility.error()));
    installed = context->set_callbacks("sb", *utility);
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    return ScriptContext{std::move(locker), std::move(*context)};
}

std::expected<Json, StarException> SpeciesDatabase::humanoid_config(
    HumanoidIdentity const& identity, JsonObject parameters, Json config,
    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const {
    auto definition = species(identity.species);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto const& scripts = (*definition)->m_build_scripts;
    if (scripts.empty() && config.is_type(Json::Type::Object))
        return config;
    auto base_config = (*definition)->humanoid_config();
    if (!base_config)
        return std::unexpected(std::move(base_config.error()));
    if (!scripts.empty()) {
        auto scope = create_script_context(scripts, item_catalog);
        if (!scope)
            return std::unexpected(std::move(scope.error()));
        auto identity_json = identity.to_json();
        if (!identity_json)
            return std::unexpected(std::move(identity_json.error()));
        return scope->context.invoke_path<Json>("build", *identity_json, parameters, *base_config,
                                                config);
    }
    if (parameters.empty() && base_config->is_type(Json::Type::Object))
        return base_config;
    return json_merge(*base_config, Json(std::move(parameters)));
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::create_humanoid(
    String name, String const& species_choice, std::size_t gender_choice, std::size_t body_color,
    std::size_t alty, std::size_t hair_choice, std::size_t heady, std::size_t shirt_choice,
    std::size_t shirt_color, std::size_t pants_choice, std::size_t pants_color,
    std::size_t personality, LuaVariadic<LuaValue> const& ext,
    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const {
    auto definition = species(species_choice);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    HumanoidChoices choices{gender_choice, body_color,  alty,         hair_choice, heady,
                            shirt_choice,  shirt_color, pants_choice, pants_color, personality};
    auto const& scripts = (*definition)->m_creation_scripts;
    if (!scripts.empty())
        return create_scripted_humanoid(name, species_choice, scripts, choices, ext, item_catalog);
    auto gender = (*definition)->options().gender_options.wrap(gender_choice);
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    return create_native_humanoid(std::move(name), **definition, gender->get(), choices);
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::create_scripted_humanoid(
    String const& name, String const& species_choice, StringList const& scripts,
    HumanoidChoices const& choices, LuaVariadic<LuaValue> const& ext,
    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const {
    auto scope = create_script_context(scripts, item_catalog);
    if (!scope)
        return std::unexpected(std::move(scope.error()));
    auto created = scope->context.invoke_path<
        LuaTupleReturn<Json, JsonObject, JsonObject>>("create", name, species_choice,
                                                      choices.gender, choices.body_color,
                                                      choices.alty, choices.hair, choices.heady,
                                                      choices.shirt, choices.shirt_color,
                                                      choices.pants, choices.pants_color,
                                                      choices.personality, ext);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto identity = HumanoidIdentity::create(std::move(std::get<0>(*created)));
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    return CharacterCreationResult{std::move(*identity), std::move(std::get<1>(*created)),
                                   std::move(std::get<2>(*created))};
}

std::expected<CharacterCreationResult, StarException>
SpeciesDatabase::create_native_humanoid(String name, SpeciesDefinition const& definition,
                                        SpeciesGenderOption const& gender,
                                        HumanoidChoices const& choices) {
    auto const& species = definition.options();
    auto body_result = species.body_color_directives.wrap(choices.body_color);
    if (!body_result)
        return std::unexpected(std::move(body_result.error()));
    auto body_color = body_result->get();

    String alt_color;
    if (species.alt_option_as_undy_color) {
        auto selected = species.undy_color_directives.wrap(choices.alty);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        alt_color = selected->get();
    }

    auto hair = gender.hair_options.wrap(choices.hair);
    if (!hair)
        return std::unexpected(std::move(hair.error()));
    String hair_color;
    if (species.head_option_as_hair_color) {
        auto selected = species.hair_color_directives.wrap(choices.heady);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        hair_color = selected->get();
        if (species.alt_option_as_hair_color) {
            auto alt = species.undy_color_directives.wrap(choices.alty);
            if (!alt)
                return std::unexpected(std::move(alt.error()));
            hair_color += alt->get();
        }
    } else {
        hair_color = body_color;
    }

    if (species.hair_color_as_body_sub_color)
        body_color += hair_color;

    CharacterCreationResult result;
    auto& identity = result.identity;
    if (species.head_option_as_facialhair) {
        auto selected = gender.facial_hair_options.wrap(choices.heady);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        identity.facial_hair_type = selected->get();
        identity.facial_hair_group = gender.facial_hair_group;
        identity.facial_hair_directives = hair_color;
    }

    if (species.alt_option_as_facial_mask) {
        auto selected = gender.facial_mask_options.wrap(choices.alty);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        identity.facial_mask_type = selected->get();
        identity.facial_mask_group = gender.facial_mask_group;
    }
    String facial_mask_directive;
    if (species.body_color_as_facial_mask_sub_color)
        facial_mask_directive += body_color;
    if (species.alt_color_as_facial_mask_sub_color)
        facial_mask_directive += alt_color;

    auto shirt = gender.shirt_options.wrap(choices.shirt);
    if (!shirt)
        return std::unexpected(std::move(shirt.error()));
    auto pants = gender.pants_options.wrap(choices.pants);
    if (!pants)
        return std::unexpected(std::move(pants.error()));
    auto personality = definition.personalities().wrap(choices.personality);
    if (!personality)
        return std::unexpected(std::move(personality.error()));

    if (gender.gender) {
        identity.gender = *gender.gender;
    } else {
        // Invalid native names are rejected when selected, not when loading the catalog.
        auto parsed = enum_value<gender_names>(gender.name);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        identity.gender = *parsed;
    }
    identity.name = std::move(name);
    identity.species = species.species;
    body_color += alt_color;
    identity.body_directives = body_color;
    identity.emote_directives = std::move(body_color);
    identity.hair_group = gender.hair_group;
    identity.hair_type = hair->get();
    identity.hair_directives = std::move(hair_color);
    identity.facial_mask_directives = std::move(facial_mask_directive);
    identity.personality = personality->get();

    auto chest_slot = enum_name<equipment_slot_names>(EquipmentSlot::Chest);
    if (!chest_slot)
        return std::unexpected(std::move(chest_slot.error()));
    auto leg_slot = enum_name<equipment_slot_names>(EquipmentSlot::Legs);
    if (!leg_slot)
        return std::unexpected(std::move(leg_slot.error()));
    auto chest =
        ItemDescriptor::create(shirt->get(), 1, JsonObject{{"colorIndex", choices.shirt_color}});
    if (!chest)
        return std::unexpected(std::move(chest.error()));
    auto legs =
        ItemDescriptor::create(pants->get(), 1, JsonObject{{"colorIndex", choices.pants_color}});
    if (!legs)
        return std::unexpected(std::move(legs.error()));
    result.armor.set(*chest_slot, chest->to_json());
    result.armor.set(*leg_slot, legs->to_json());

    result.humanoid_parameters.set("choices",
                                   JsonArray{choices.gender, choices.body_color, choices.alty,
                                             choices.hair, choices.heady, choices.shirt,
                                             choices.shirt_color, choices.pants,
                                             choices.pants_color, choices.personality});
    return result;
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::generate_humanoid(
    String const& species_choice, std::int64_t seed, std::optional<Gender> gender,
    std::optional<std::reference_wrapper<ItemDatabase const>> item_catalog) const {
    auto definition = species(species_choice);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    RandomSource rand_source(seed);
    // The local gender draw precedes name generation even with an explicit gender.
    auto sampled_gender = rand_source.next_bool() ? Gender::Male : Gender::Female;
    auto chosen_gender = gender.value_or(sampled_gender);
    auto gender_choice = static_cast<std::size_t>(chosen_gender);
    auto const& scripts = (*definition)->m_creation_scripts;
    std::optional<std::reference_wrapper<SpeciesGenderOption const>> native_option;
    if (scripts.empty()) {
        auto const& options = (*definition)->options().gender_options;
        auto found =
            std::ranges::find(options, std::optional{chosen_gender}, &SpeciesGenderOption::gender);
        if (found != options.end())
            gender_choice = static_cast<std::size_t>(found - options.begin());
        else if (!options.empty())
            gender_choice %= options.size();
        auto option = options.wrap(gender_choice);
        if (!option)
            return std::unexpected(std::move(option.error()));
        native_option = *option;
        chosen_gender = option->get().gender.value_or(chosen_gender);
    }

    auto generator = m_root.name_generator();
    if (!generator)
        return std::unexpected(std::move(generator.error()));
    auto name = (*generator)->generate_name((*definition)->name_gen(chosen_gender), rand_source);
    if (!name)
        return std::unexpected(std::move(name.error()));

    // List initialization fixes the legacy draw order independently of argument evaluation order.
    HumanoidChoices choices{
        .gender = gender_choice,
        .body_color = rand_source.next_u32(),
        .alty = rand_source.next_u32(),
        .hair = rand_source.next_u32(),
        .heady = rand_source.next_u32(),
        .shirt = rand_source.next_u32(),
        .shirt_color = rand_source.next_u32(),
        .pants = rand_source.next_u32(),
        .pants_color = rand_source.next_u32(),
        .personality = rand_source.next_u32(),
    };
    if (native_option)
        return create_native_humanoid(std::move(*name), **definition, native_option->get(),
                                      choices);
    // A create script receives the caller's spelling and the original positional gender index.
    return create_scripted_humanoid(*name, species_choice, scripts, choices, {}, item_catalog);
}

namespace {

// Missing and explicit null both select the default for typed array fields.
template <typename Value, typename Converter>
std::expected<List<Value>, StarException> read_defaulted_list(Json const& config, String const& key,
                                                              Converter&& convert) {
    auto value = config.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (**value).get().is_null())
        return List<Value>{};
    return json_to_list<Value>((**value).get(), std::forward<Converter>(convert));
}

}  // namespace

std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
SpeciesDefinition::create(Root& root, Json const& config) {
    auto result = std::make_shared<SpeciesDefinition>(ConstructionKey{}, root);
    auto initialized = result->init(config);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return std::shared_ptr<SpeciesDefinition const>(std::move(result));
}

std::expected<void, StarException> SpeciesDefinition::init(Json const& config) {
    m_config = config;
    auto kind = config.get_string("kind");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    m_kind = std::move(*kind);
    auto humanoid_path = config.get_string("humanoidConfig", "/humanoid.config");
    if (!humanoid_path)
        return std::unexpected(std::move(humanoid_path.error()));
    m_humanoid_config = std::move(*humanoid_path);
    auto overrides = config.find("humanoidOverrides");
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    if (*overrides && !(**overrides).get().is_null()) {
        auto const& value = (**overrides).get();
        auto object = value.object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (!(**object).empty())
            m_humanoid_overrides = value;
    }

    auto read_strings = [&](String const& key,
                            StringList& destination) -> std::expected<void, StarException> {
        auto value = config.find(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            return {};
        auto strings = json_to_string_list((**value).get());
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        destination = std::move(*strings);
        return {};
    };
    if (auto build = read_strings("buildScripts", m_build_scripts); !build)
        return std::unexpected(std::move(build.error()));
    if (auto creation = read_strings("createScripts", m_creation_scripts); !creation)
        return std::unexpected(std::move(creation.error()));

    auto tooltip = config.get("charCreationTooltip");
    if (!tooltip)
        return std::unexpected(std::move(tooltip.error()));
    auto title = tooltip->get_string("title", "");
    if (!title)
        return std::unexpected(std::move(title.error()));
    m_tooltip.title = std::move(*title);
    auto subtitle = tooltip->get_string("subTitle", "");
    if (!subtitle)
        return std::unexpected(std::move(subtitle.error()));
    m_tooltip.sub_title = std::move(*subtitle);
    auto description = tooltip->get_string("description", "");
    if (!description)
        return std::unexpected(std::move(description.error()));
    m_tooltip.description = std::move(*description);
    auto name_list = config.get("nameGen").and_then(json_to_string_list);
    if (!name_list)
        return std::unexpected(std::move(name_list.error()));
    m_name_gen = std::move(*name_list);
    if (auto labels = read_strings("charGenTextLabels", m_char_gen_text_labels); !labels)
        return std::unexpected(std::move(labels.error()));
    auto skull = config.get_string("skull", "/humanoid/any/dead.png");
    if (!skull)
        return std::unexpected(std::move(skull.error()));
    m_skull = std::move(*skull);
    auto noises = config.get("ouchNoises").and_then(json_to_string_list);
    if (!noises)
        return std::unexpected(std::move(noises.error()));
    m_ouch_noises = std::move(*noises);
    if (m_name_gen.size() < gender_names.size() || m_ouch_noises.size() < gender_names.size())
        return std::unexpected(StarException::format("Species '{}' must have at least {} nameGen "
                                                     "and {} ouchNoises entries, has {} and {}",
                                                     m_kind, gender_names.size(),
                                                     gender_names.size(), m_name_gen.size(),
                                                     m_ouch_noises.size()));

    auto read_item = [](Json const& value) { return ItemDescriptor::create(value); };
    auto items = read_defaulted_list<ItemDescriptor>(config, "defaultItems", read_item);
    if (!items)
        return std::unexpected(std::move(items.error()));
    m_default_items = std::move(*items);
    auto blueprints = config.find("defaultBlueprints");
    if (!blueprints)
        return std::unexpected(std::move(blueprints.error()));
    if (*blueprints) {
        auto tier = read_defaulted_list<ItemDescriptor>((**blueprints).get(), "tier1", read_item);
        if (!tier)
            return std::unexpected(std::move(tier.error()));
        m_default_blueprints = std::move(*tier);
    }

    auto personalities = humanoid_config().and_then([](Json const& humanoid) {
        return humanoid.get("personalities").and_then([](Json const& entries) {
            return json_to_list<Personality>(entries, parse_personality_array);
        });
    });
    if (!personalities) {
        auto assets = m_root.assets();
        if (!assets)
            return std::unexpected(std::move(personalities.error()));
        return std::unexpected(
            (*assets)->with_asset_context(std::move(personalities.error()), m_humanoid_config,
                                          "Loading species humanoid personalities"));
    }
    m_personalities = std::move(*personalities);

    auto effects = read_defaulted_list<PersistentStatusEffect>(config, "statusEffects",
                                                               json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    m_status_effects = std::move(*effects);
    auto directives = config.get_string("effectDirectives", "");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    m_effect_directives = std::move(*directives);

    m_options.species = m_kind;
    auto read_bool = [&](String const& key,
                         bool& destination) -> std::expected<void, StarException> {
        auto value = config.get_bool(key, false);
        if (!value)
            return std::unexpected(std::move(value.error()));
        destination = *value;
        return {};
    };
    if (auto value = read_bool("headOptionAsHairColor", m_options.head_option_as_hair_color);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("headOptionAsFacialhair", m_options.head_option_as_facialhair);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("altOptionAsUndyColor", m_options.alt_option_as_undy_color); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("altOptionAsHairColor", m_options.alt_option_as_hair_color); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("altOptionAsFacialMask", m_options.alt_option_as_facial_mask);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("hairColorAsBodySubColor", m_options.hair_color_as_body_sub_color);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = read_bool("bodyColorAsFacialMaskSubColor",
                               m_options.body_color_as_facial_mask_sub_color);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value =
            read_bool("altColorAsFacialMaskSubColor", m_options.alt_color_as_facial_mask_sub_color);
        !value)
        return std::unexpected(std::move(value.error()));

    auto read_colors = [&](String const& key) -> std::expected<StringList, StarException> {
        auto value = config.find(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value || (**value).get().is_null())
            return StringList{String()};
        auto entries = (**value).get().array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        return color_directives_from_config(entries->get());
    };
    auto body = read_colors("bodyColor");
    if (!body)
        return std::unexpected(std::move(body.error()));
    m_options.body_color_directives = std::move(*body);
    auto undy = read_colors("undyColor");
    if (!undy)
        return std::unexpected(std::move(undy.error()));
    m_options.undy_color_directives = std::move(*undy);
    auto hair = read_colors("hairColor");
    if (!hair)
        return std::unexpected(std::move(hair.error()));
    m_options.hair_color_directives = std::move(*hair);

    bool first_option = true;
    auto genders = read_defaulted_list<
        SpeciesGenderOption>(config, "genders",
                             [&](Json const& data)
                                 -> std::expected<SpeciesGenderOption, StarException> {
                                 SpeciesGenderOption gender;
                                 auto read_string = [&](String const& key, String fallback,
                                                        String& destination)
                                     -> std::expected<void, StarException> {
                                     auto value = data.get_string(key, std::move(fallback));
                                     if (!value)
                                         return std::unexpected(std::move(value.error()));
                                     destination = std::move(*value);
                                     return {};
                                 };
                                 auto read_group = [&](String const& key,
                                                       String const& inherited_key, String fallback,
                                                       String& destination)
                                     -> std::expected<void, StarException> {
                                     auto inherited =
                                         config.get_string(inherited_key, std::move(fallback));
                                     if (!inherited)
                                         return std::unexpected(std::move(inherited.error()));
                                     return read_string(key, std::move(*inherited), destination);
                                 };
                                 auto read_options = [&](String const& key, StringList& destination)
                                     -> std::expected<void, StarException> {
                                     auto value = data.find(key);
                                     if (!value)
                                         return std::unexpected(std::move(value.error()));
                                     if (!*value) {
                                         value = config.find(key);
                                         if (!value)
                                             return std::unexpected(std::move(value.error()));
                                     }
                                     if (*value) {
                                         auto strings = json_to_string_list((**value).get());
                                         if (!strings)
                                             return std::unexpected(std::move(strings.error()));
                                         destination = std::move(*strings);
                                     } else {
                                         destination.emplace_back();
                                     }
                                     return {};
                                 };

                                 if (auto value = read_string("name", "", gender.name); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto parsed = maybe_enum_value<gender_names>(gender.name);
                                     parsed && *parsed)
                                     gender.gender = **parsed;
                                 else if (!m_creation_scripts.empty())
                                     gender.gender = first_option ? Gender::Male : Gender::Female;
                                 first_option = false;
                                 if (auto value = read_string("image", "", gender.image); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         read_string("characterImage", "", gender.character_image);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_options("hair", gender.hair_options); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_group("hairGroup", "HairGroup", "hair",
                                                             gender.hair_group);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_options("shirt", gender.shirt_options);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_options("pants", gender.pants_options);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_group("facialHairGroup", "facialHairGroup",
                                                             "", gender.facial_hair_group);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         read_options("facialHair", gender.facial_hair_options);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = read_group("facialMaskGroup", "facialMaskGroup",
                                                             "", gender.facial_mask_group);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         read_options("facialMask", gender.facial_mask_options);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 return gender;
                             });
    if (!genders)
        return std::unexpected(std::move(genders.error()));
    m_options.gender_options = std::move(*genders);
    return {};
}

Json const& SpeciesDefinition::config() const {
    return m_config;
}

String const& SpeciesDefinition::kind() const {
    return m_kind;
}

String const& SpeciesDefinition::name_gen(Gender gender) const {
    return m_name_gen[static_cast<std::size_t>(gender)];
}

String const& SpeciesDefinition::ouch_noise(Gender gender) const {
    return m_ouch_noises[static_cast<std::size_t>(gender)];
}

SpeciesOption const& SpeciesDefinition::options() const {
    return m_options;
}

std::expected<Json, StarException> SpeciesDefinition::humanoid_config() const {
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json(m_humanoid_config);
    if (!config)
        return std::unexpected(
            (*assets)->with_asset_context(std::move(config.error()), m_humanoid_config,
                                          "Loading species humanoid configuration"));
    if (!m_humanoid_overrides.is_null())
        return json_merge(*config, m_humanoid_overrides);
    if (config->is_type(Json::Type::Object))
        return config;
    // An empty object override replaces a non-object base, just as json_merge does.
    return Json(JsonObject{});
}

List<Personality> const& SpeciesDefinition::personalities() const {
    return m_personalities;
}

List<ItemDescriptor> const& SpeciesDefinition::default_items() const {
    return m_default_items;
}

List<ItemDescriptor> const& SpeciesDefinition::default_blueprints() const {
    return m_default_blueprints;
}

StringList const& SpeciesDefinition::char_gen_text_labels() const {
    return m_char_gen_text_labels;
}

SpeciesCharCreationTooltip const& SpeciesDefinition::tooltip() const {
    return m_tooltip;
}

String const& SpeciesDefinition::skull() const {
    return m_skull;
}

List<PersistentStatusEffect> const& SpeciesDefinition::status_effects() const {
    return m_status_effects;
}

String const& SpeciesDefinition::effect_directives() const {
    return m_effect_directives;
}

}  // namespace Star
