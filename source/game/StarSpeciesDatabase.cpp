import star.json;
import star.json_codec;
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
import star.content_runtime;
import star.resource_graph;
import star.root;
import star.utility_lua_bindings;
import star.name_generator;

import star.species_database;
import star.root_lua_bindings;
import star.item_database;

namespace Star {

std::expected<std::shared_ptr<SpeciesDatabase>, StarException>
SpeciesDatabase::create(ResourceInputs<SpeciesDatabase> const& inputs, Root& root) {
    auto luaRoot = LuaRoot::create(root);
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    auto result = std::make_shared<SpeciesDatabase>(ConstructionKey{}, root, std::move(*luaRoot));
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan_extension("species");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    result->species_.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto const& path = file.string();
        auto definition = assets.json(path).and_then([&](Json const& config) {
            return SpeciesDefinition::create(root.content(), assets, config);
        });
        if (!definition)
            return std::unexpected(
                assets.with_asset_context(std::move(definition.error()), path, "Loading species"));
        auto const& spelling = (*definition)->kind();
        auto key = spelling.to_lower();
        if (!key)
            return std::unexpected(
                assets.with_asset_context(std::move(key.error()), path, "Loading species"));
        if (!result->species_.try_emplace(std::move(*key), std::move(*definition)).second)
            return std::unexpected(
                assets.with_asset_context(StarException::
                                              format("Duplicate species asset with kind '{}'",
                                                     spelling),
                                          path, "Loading species"));
    }
    return result;
}

std::expected<std::shared_ptr<SpeciesDefinition const>, StarException>
SpeciesDatabase::species(String const& kind) const {
    // Stored keys are already validated and folded; the common exact lookup needs no conversion.
    if (auto found = species_.find(kind); found != species_.end())
        return found->second;
    auto key = kind.to_lower();
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto found = species_.find(*key);
    if (found == species_.end())
        return std::unexpected(StarException::format("Unknown species kind '{}'.", kind));
    return found->second;
}

std::expected<SpeciesDatabase::ScriptContext, StarException>
SpeciesDatabase::create_script_context_(
    StringList const& scripts,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    std::unique_lock locker(luaMutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto context = luaRoot_->create_context(scripts);
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto removed = context->remove("root");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    auto rootCallbacks = lua_bindings::make_root_callbacks(root_, itemCatalog);
    if (!rootCallbacks)
        return std::unexpected(std::move(rootCallbacks.error()));
    auto installed = context->set_callbacks("root", *rootCallbacks);
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    auto utility =
        lua_bindings::make_utility_callbacks(root_.random(), root_.logger(), root_.log_map());
    if (!utility)
        return std::unexpected(std::move(utility.error()));
    installed = context->set_callbacks("sb", *utility);
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    return ScriptContext{std::move(locker), std::move(*context)};
}

std::expected<Json, StarException> SpeciesDatabase::humanoid_config(
    HumanoidIdentity const& identity, JsonObject parameters, Json config,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto definition = species(identity.species);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto const& scripts = (*definition)->buildScripts_;
    if (scripts.empty() && config.is_type(Json::Type::Object))
        return config;
    auto baseConfig = (*definition)->humanoid_config();
    if (!baseConfig)
        return std::unexpected(std::move(baseConfig.error()));
    if (!scripts.empty()) {
        auto scope = create_script_context_(scripts, itemCatalog);
        if (!scope)
            return std::unexpected(std::move(scope.error()));
        auto identityJson = identity.to_json();
        if (!identityJson)
            return std::unexpected(std::move(identityJson.error()));
        return scope->context.invoke_path<Json>("build", *identityJson, parameters, *baseConfig,
                                                config);
    }
    if (parameters.empty() && baseConfig->is_type(Json::Type::Object))
        return baseConfig;
    return json_merge(*baseConfig, Json(std::move(parameters)));
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::create_humanoid(
    String name, String const& speciesChoice, std::size_t genderChoice, std::size_t bodyColor,
    std::size_t alty, std::size_t hairChoice, std::size_t heady, std::size_t shirtChoice,
    std::size_t shirtColor, std::size_t pantsChoice, std::size_t pantsColor,
    std::size_t personality, LuaVariadic<LuaValue> const& ext,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto definition = species(speciesChoice);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    HumanoidChoices choices{genderChoice, bodyColor,  alty,        hairChoice, heady,
                            shirtChoice,  shirtColor, pantsChoice, pantsColor, personality};
    auto const& scripts = (*definition)->creationScripts_;
    if (!scripts.empty())
        return create_scripted_humanoid_(name, speciesChoice, scripts, choices, ext, itemCatalog);
    auto gender = (*definition)->options().genderOptions.wrap(genderChoice);
    if (!gender)
        return std::unexpected(std::move(gender.error()));
    return create_native_humanoid_(std::move(name), **definition, gender->get(), choices);
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::create_scripted_humanoid_(
    String const& name, String const& speciesChoice, StringList const& scripts,
    HumanoidChoices const& choices, LuaVariadic<LuaValue> const& ext,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto scope = create_script_context_(scripts, itemCatalog);
    if (!scope)
        return std::unexpected(std::move(scope.error()));
    auto created = scope->context.invoke_path<
        LuaTupleReturn<Json, JsonObject, JsonObject>>("create", name, speciesChoice, choices.gender,
                                                      choices.bodyColor, choices.alty, choices.hair,
                                                      choices.heady, choices.shirt,
                                                      choices.shirtColor, choices.pants,
                                                      choices.pantsColor, choices.personality, ext);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto identity = HumanoidIdentity::create(std::move(std::get<0>(*created)));
    if (!identity)
        return std::unexpected(std::move(identity.error()));
    return CharacterCreationResult{std::move(*identity), std::move(std::get<1>(*created)),
                                   std::move(std::get<2>(*created))};
}

std::expected<CharacterCreationResult, StarException>
SpeciesDatabase::create_native_humanoid_(String name, SpeciesDefinition const& definition,
                                         SpeciesGenderOption const& gender,
                                         HumanoidChoices const& choices) {
    auto const& species = definition.options();
    auto bodyResult = species.bodyColorDirectives.wrap(choices.bodyColor);
    if (!bodyResult)
        return std::unexpected(std::move(bodyResult.error()));
    auto bodyColor = bodyResult->get();

    String altColor;
    if (species.altOptionAsUndyColor) {
        auto selected = species.undyColorDirectives.wrap(choices.alty);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        altColor = selected->get();
    }

    auto hair = gender.hairOptions.wrap(choices.hair);
    if (!hair)
        return std::unexpected(std::move(hair.error()));
    String hairColor;
    if (species.headOptionAsHairColor) {
        auto selected = species.hairColorDirectives.wrap(choices.heady);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        hairColor = selected->get();
        if (species.altOptionAsHairColor) {
            auto alt = species.undyColorDirectives.wrap(choices.alty);
            if (!alt)
                return std::unexpected(std::move(alt.error()));
            hairColor += alt->get();
        }
    } else {
        hairColor = bodyColor;
    }

    if (species.hairColorAsBodySubColor)
        bodyColor += hairColor;

    CharacterCreationResult result;
    auto& identity = result.identity;
    if (species.headOptionAsFacialhair) {
        auto selected = gender.facialHairOptions.wrap(choices.heady);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        identity.facialHairType = selected->get();
        identity.facialHairGroup = gender.facialHairGroup;
        identity.facialHairDirectives = hairColor;
    }

    if (species.altOptionAsFacialMask) {
        auto selected = gender.facialMaskOptions.wrap(choices.alty);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        identity.facialMaskType = selected->get();
        identity.facialMaskGroup = gender.facialMaskGroup;
    }
    String facialMaskDirective;
    if (species.bodyColorAsFacialMaskSubColor)
        facialMaskDirective += bodyColor;
    if (species.altColorAsFacialMaskSubColor)
        facialMaskDirective += altColor;

    auto shirt = gender.shirtOptions.wrap(choices.shirt);
    if (!shirt)
        return std::unexpected(std::move(shirt.error()));
    auto pants = gender.pantsOptions.wrap(choices.pants);
    if (!pants)
        return std::unexpected(std::move(pants.error()));
    auto personality = definition.personalities().wrap(choices.personality);
    if (!personality)
        return std::unexpected(std::move(personality.error()));

    if (gender.gender) {
        identity.gender = *gender.gender;
    } else {
        // Invalid native names are rejected when selected, not when loading the catalog.
        auto parsed = enum_value<GENDER_NAMES>(gender.name);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        identity.gender = *parsed;
    }
    identity.name = std::move(name);
    identity.species = species.species;
    bodyColor += altColor;
    identity.bodyDirectives = bodyColor;
    identity.emoteDirectives = std::move(bodyColor);
    identity.hairGroup = gender.hairGroup;
    identity.hairType = hair->get();
    identity.hairDirectives = std::move(hairColor);
    identity.facialMaskDirectives = std::move(facialMaskDirective);
    identity.personality = personality->get();

    auto chestSlot = enum_name<EQUIPMENT_SLOT_NAMES>(EquipmentSlot::Chest);
    if (!chestSlot)
        return std::unexpected(std::move(chestSlot.error()));
    auto legSlot = enum_name<EQUIPMENT_SLOT_NAMES>(EquipmentSlot::Legs);
    if (!legSlot)
        return std::unexpected(std::move(legSlot.error()));
    auto chest =
        ItemDescriptor::create(shirt->get(), 1, JsonObject{{"colorIndex", choices.shirtColor}});
    if (!chest)
        return std::unexpected(std::move(chest.error()));
    auto legs =
        ItemDescriptor::create(pants->get(), 1, JsonObject{{"colorIndex", choices.pantsColor}});
    if (!legs)
        return std::unexpected(std::move(legs.error()));
    result.armor.set(*chestSlot, chest->to_json());
    result.armor.set(*legSlot, legs->to_json());

    result.humanoidParameters.set("choices",
                                  JsonArray{choices.gender, choices.bodyColor, choices.alty,
                                            choices.hair, choices.heady, choices.shirt,
                                            choices.shirtColor, choices.pants, choices.pantsColor,
                                            choices.personality});
    return result;
}

std::expected<CharacterCreationResult, StarException> SpeciesDatabase::generate_humanoid(
    String const& speciesChoice, std::int64_t seed, std::optional<Gender> gender,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto definition = species(speciesChoice);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    RandomSource randSource(seed);
    // The local gender draw precedes name generation even with an explicit gender.
    auto sampledGender = randSource.next_bool() ? Gender::Male : Gender::Female;
    auto chosenGender = gender.value_or(sampledGender);
    auto genderChoice = static_cast<std::size_t>(chosenGender);
    auto const& scripts = (*definition)->creationScripts_;
    std::optional<std::reference_wrapper<SpeciesGenderOption const>> nativeOption;
    if (scripts.empty()) {
        auto const& options = (*definition)->options().genderOptions;
        auto found =
            std::ranges::find(options, std::optional{chosenGender}, &SpeciesGenderOption::gender);
        if (found != options.end())
            genderChoice = static_cast<std::size_t>(found - options.begin());
        else if (!options.empty())
            genderChoice %= options.size();
        auto option = options.wrap(genderChoice);
        if (!option)
            return std::unexpected(std::move(option.error()));
        nativeOption = *option;
        chosenGender = option->get().gender.value_or(chosenGender);
    }

    auto generator = root_.content().get<PatternedNameGenerator>();
    if (!generator)
        return std::unexpected(std::move(generator.error()));
    auto name = (*generator)->generate_name((*definition)->name_gen(chosenGender), randSource);
    if (!name)
        return std::unexpected(std::move(name.error()));

    // List initialization fixes the legacy draw order independently of argument evaluation order.
    HumanoidChoices choices{
        .gender = genderChoice,
        .bodyColor = randSource.next_u32(),
        .alty = randSource.next_u32(),
        .hair = randSource.next_u32(),
        .heady = randSource.next_u32(),
        .shirt = randSource.next_u32(),
        .shirtColor = randSource.next_u32(),
        .pants = randSource.next_u32(),
        .pantsColor = randSource.next_u32(),
        .personality = randSource.next_u32(),
    };
    if (nativeOption)
        return create_native_humanoid_(std::move(*name), **definition, nativeOption->get(),
                                       choices);
    // A create script receives the caller's spelling and the original positional gender index.
    return create_scripted_humanoid_(*name, speciesChoice, scripts, choices, {}, itemCatalog);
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
SpeciesDefinition::create(ContentRuntime& content, Assets const& assets, Json const& config) {
    auto result = std::make_shared<SpeciesDefinition>(ConstructionKey{}, content);
    auto initialized = result->init_(assets, config);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return std::shared_ptr<SpeciesDefinition const>(std::move(result));
}

std::expected<void, StarException> SpeciesDefinition::init_(Assets const& assets,
                                                            Json const& config) {
    config_ = config;
    auto kind = config.get<String>("kind");
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    kind_ = std::move(*kind);
    auto humanoidPath = config.get<String>("humanoidConfig", "/humanoid.config");
    if (!humanoidPath)
        return std::unexpected(std::move(humanoidPath.error()));
    humanoidConfig_ = std::move(*humanoidPath);
    auto overrides = config.find("humanoidOverrides");
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    if (*overrides && !(**overrides).get().is_null()) {
        auto const& value = (**overrides).get();
        auto object = value.object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (!(**object).empty())
            humanoidOverrides_ = value;
    }

    auto readStrings = [&](String const& key,
                           StringList& destination) -> std::expected<void, StarException> {
        auto value = config.find(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            return {};
        auto strings = json_decode<StringList>((**value).get());
        if (!strings)
            return std::unexpected(std::move(strings.error()));
        destination = std::move(*strings);
        return {};
    };
    if (auto build = readStrings("buildScripts", buildScripts_); !build)
        return std::unexpected(std::move(build.error()));
    if (auto creation = readStrings("createScripts", creationScripts_); !creation)
        return std::unexpected(std::move(creation.error()));

    auto tooltip = config.get("charCreationTooltip");
    if (!tooltip)
        return std::unexpected(std::move(tooltip.error()));
    auto title = tooltip->get<String>("title", "");
    if (!title)
        return std::unexpected(std::move(title.error()));
    tooltip_.title = std::move(*title);
    auto subtitle = tooltip->get<String>("subTitle", "");
    if (!subtitle)
        return std::unexpected(std::move(subtitle.error()));
    tooltip_.subTitle = std::move(*subtitle);
    auto description = tooltip->get<String>("description", "");
    if (!description)
        return std::unexpected(std::move(description.error()));
    tooltip_.description = std::move(*description);
    auto nameList = config.get<StringList>("nameGen");
    if (!nameList)
        return std::unexpected(std::move(nameList.error()));
    nameGen_ = std::move(*nameList);
    if (auto labels = readStrings("charGenTextLabels", charGenTextLabels_); !labels)
        return std::unexpected(std::move(labels.error()));
    auto skull = config.get<String>("skull", "/humanoid/any/dead.png");
    if (!skull)
        return std::unexpected(std::move(skull.error()));
    skull_ = std::move(*skull);
    auto noises = config.get<StringList>("ouchNoises");
    if (!noises)
        return std::unexpected(std::move(noises.error()));
    ouchNoises_ = std::move(*noises);
    if (nameGen_.size() < GENDER_NAMES.size() || ouchNoises_.size() < GENDER_NAMES.size())
        return std::unexpected(StarException::format("Species '{}' must have at least {} nameGen "
                                                     "and {} ouchNoises entries, has {} and {}",
                                                     kind_, GENDER_NAMES.size(),
                                                     GENDER_NAMES.size(), nameGen_.size(),
                                                     ouchNoises_.size()));

    auto readItem = [](Json const& value) { return ItemDescriptor::create(value); };
    auto items = read_defaulted_list<ItemDescriptor>(config, "defaultItems", readItem);
    if (!items)
        return std::unexpected(std::move(items.error()));
    defaultItems_ = std::move(*items);
    auto blueprints = config.find("defaultBlueprints");
    if (!blueprints)
        return std::unexpected(std::move(blueprints.error()));
    if (*blueprints) {
        auto tier = read_defaulted_list<ItemDescriptor>((**blueprints).get(), "tier1", readItem);
        if (!tier)
            return std::unexpected(std::move(tier.error()));
        defaultBlueprints_ = std::move(*tier);
    }

    auto personalities = read_humanoid_config_(assets).and_then([](Json const& humanoid) {
        return humanoid.get("personalities").and_then([](Json const& entries) {
            return json_to_list<Personality>(entries, parse_personality_array);
        });
    });
    if (!personalities)
        return std::unexpected(assets.with_asset_context(std::move(personalities.error()),
                                                         humanoidConfig_,
                                                         "Loading species humanoid personalities"));
    personalities_ = std::move(*personalities);

    auto effects = read_defaulted_list<PersistentStatusEffect>(config, "statusEffects",
                                                               json_to_persistent_status_effect);
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    statusEffects_ = std::move(*effects);
    auto directives = config.get<String>("effectDirectives", "");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    effectDirectives_ = std::move(*directives);

    options_.species = kind_;
    auto readBool = [&](String const& key,
                        bool& destination) -> std::expected<void, StarException> {
        auto value = config.get<bool>(key, false);
        if (!value)
            return std::unexpected(std::move(value.error()));
        destination = *value;
        return {};
    };
    if (auto value = readBool("headOptionAsHairColor", options_.headOptionAsHairColor); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = readBool("headOptionAsFacialhair", options_.headOptionAsFacialhair); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = readBool("altOptionAsUndyColor", options_.altOptionAsUndyColor); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = readBool("altOptionAsHairColor", options_.altOptionAsHairColor); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = readBool("altOptionAsFacialMask", options_.altOptionAsFacialMask); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value = readBool("hairColorAsBodySubColor", options_.hairColorAsBodySubColor); !value)
        return std::unexpected(std::move(value.error()));
    if (auto value =
            readBool("bodyColorAsFacialMaskSubColor", options_.bodyColorAsFacialMaskSubColor);
        !value)
        return std::unexpected(std::move(value.error()));
    if (auto value =
            readBool("altColorAsFacialMaskSubColor", options_.altColorAsFacialMaskSubColor);
        !value)
        return std::unexpected(std::move(value.error()));

    auto readColors = [&](String const& key) -> std::expected<StringList, StarException> {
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
    auto body = readColors("bodyColor");
    if (!body)
        return std::unexpected(std::move(body.error()));
    options_.bodyColorDirectives = std::move(*body);
    auto undy = readColors("undyColor");
    if (!undy)
        return std::unexpected(std::move(undy.error()));
    options_.undyColorDirectives = std::move(*undy);
    auto hair = readColors("hairColor");
    if (!hair)
        return std::unexpected(std::move(hair.error()));
    options_.hairColorDirectives = std::move(*hair);

    bool firstOption = true;
    auto genders = read_defaulted_list<
        SpeciesGenderOption>(config, "genders",
                             [&](Json const& data)
                                 -> std::expected<SpeciesGenderOption, StarException> {
                                 SpeciesGenderOption gender;
                                 auto readString = [&](String const& key, String fallback,
                                                       String& destination)
                                     -> std::expected<void, StarException> {
                                     auto value = data.get<String>(key, std::move(fallback));
                                     if (!value)
                                         return std::unexpected(std::move(value.error()));
                                     destination = std::move(*value);
                                     return {};
                                 };
                                 auto readGroup = [&](String const& key, String const& inheritedKey,
                                                      String fallback, String& destination)
                                     -> std::expected<void, StarException> {
                                     auto inherited =
                                         config.get<String>(inheritedKey, std::move(fallback));
                                     if (!inherited)
                                         return std::unexpected(std::move(inherited.error()));
                                     return readString(key, std::move(*inherited), destination);
                                 };
                                 auto readOptions = [&](String const& key, StringList& destination)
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
                                         auto strings = json_decode<StringList>((**value).get());
                                         if (!strings)
                                             return std::unexpected(std::move(strings.error()));
                                         destination = std::move(*strings);
                                     } else {
                                         destination.emplace_back();
                                     }
                                     return {};
                                 };

                                 if (auto value = readString("name", "", gender.name); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto parsed = maybe_enum_value<GENDER_NAMES>(gender.name);
                                     parsed && *parsed)
                                     gender.gender = **parsed;
                                 else if (!creationScripts_.empty())
                                     gender.gender = firstOption ? Gender::Male : Gender::Female;
                                 firstOption = false;
                                 if (auto value = readString("image", "", gender.image); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         readString("characterImage", "", gender.characterImage);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readOptions("hair", gender.hairOptions); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readGroup("hairGroup", "HairGroup", "hair",
                                                            gender.hairGroup);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readOptions("shirt", gender.shirtOptions); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readOptions("pants", gender.pantsOptions); !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readGroup("facialHairGroup", "facialHairGroup",
                                                            "", gender.facialHairGroup);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         readOptions("facialHair", gender.facialHairOptions);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value = readGroup("facialMaskGroup", "facialMaskGroup",
                                                            "", gender.facialMaskGroup);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 if (auto value =
                                         readOptions("facialMask", gender.facialMaskOptions);
                                     !value)
                                     return std::unexpected(std::move(value.error()));
                                 return gender;
                             });
    if (!genders)
        return std::unexpected(std::move(genders.error()));
    options_.genderOptions = std::move(*genders);
    return {};
}

Json const& SpeciesDefinition::config() const {
    return config_;
}

String const& SpeciesDefinition::kind() const {
    return kind_;
}

String const& SpeciesDefinition::name_gen(Gender gender) const {
    return nameGen_[static_cast<std::size_t>(gender)];
}

String const& SpeciesDefinition::ouch_noise(Gender gender) const {
    return ouchNoises_[static_cast<std::size_t>(gender)];
}

SpeciesOption const& SpeciesDefinition::options() const {
    return options_;
}

std::expected<Json, StarException> SpeciesDefinition::humanoid_config() const {
    // Personalities are fixed at construction; the base config follows the caller's generation.
    auto assets = content_.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return read_humanoid_config_(**assets);
}

std::expected<Json, StarException>
SpeciesDefinition::read_humanoid_config_(Assets const& assets) const {
    auto config = assets.json(humanoidConfig_);
    if (!config)
        return std::unexpected(assets.with_asset_context(std::move(config.error()), humanoidConfig_,
                                                         "Loading species humanoid configuration"));
    if (!humanoidOverrides_.is_null())
        return json_merge(*config, humanoidOverrides_);
    if (config->is_type(Json::Type::Object))
        return config;
    // An empty object override replaces a non-object base, just as json_merge does.
    return Json(JsonObject{});
}

List<Personality> const& SpeciesDefinition::personalities() const {
    return personalities_;
}

List<ItemDescriptor> const& SpeciesDefinition::default_items() const {
    return defaultItems_;
}

List<ItemDescriptor> const& SpeciesDefinition::default_blueprints() const {
    return defaultBlueprints_;
}

StringList const& SpeciesDefinition::char_gen_text_labels() const {
    return charGenTextLabels_;
}

SpeciesCharCreationTooltip const& SpeciesDefinition::tooltip() const {
    return tooltip_;
}

String const& SpeciesDefinition::skull() const {
    return skull_;
}

List<PersistentStatusEffect> const& SpeciesDefinition::status_effects() const {
    return statusEffects_;
}

String const& SpeciesDefinition::effect_directives() const {
    return effectDirectives_;
}

}  // namespace Star
