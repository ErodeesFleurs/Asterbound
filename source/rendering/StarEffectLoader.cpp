import std;
import star.format;
import star.json;
import star.string;
import star.list;
import star.byte_array;
import star.logging;
import star.asset_path;
import star.asset_source;
import star.assets;
import star.renderer;
import star.effect_loader;

namespace Star {
namespace {
using Status = std::expected<void, StarException>;

String effect_path(String const& name) {
    return Star::format("/rendering/effects/{}.config", name);
}

std::string describe(Assets const& assets, String const& path) {
    auto result = Star::format("'{}'", path);
    auto file = assets.asset_descriptor(path);
    if (file && *file) {
        auto describeSource = [&](auto const& source) {
            auto location = assets.asset_source_path(source);
            return Assets::source_diagnostic(*source, location);
        };
        result += " from " + describeSource((*file)->source);
        for (auto const& [patch, source] : (*file)->patchSources)
            result += Star::format(", patch '{}' from {}", patch, describeSource(source));
    }
    return result;
}

Status check_legacy(Assets const& assets, String const& path, Json const& config) {
    auto guards = config.get<JsonObject>("vulkanLegacySourceGuard", {});
    if (!guards)
        return std::unexpected(std::move(guards.error()));
    if (guards->empty())
        return {};
    auto legacy = config.get<JsonObject>("effectShaders", {});
    if (!legacy)
        return std::unexpected(std::move(legacy.error()));
    for (auto const& [stage, expectedValue] : *guards) {
        auto entry = legacy->find_ref(stage);
        if (!entry)
            return std::unexpected(
                ShaderIncompatible::format("Missing guarded legacy stage '{}'", stage));
        auto source = entry->get().string_ref();
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto const& text = source->get().utf8();
        String legacyPath;
        std::uint64_t fingerprint;
        if (text.contains('\n')) {
            fingerprint = legacy_shader_source_fingerprint(text);
        } else {
            legacyPath = AssetPath::relative_to(path, source->get());
            auto supplied = assets.asset_exists(legacyPath);
            if (!supplied)
                return std::unexpected(std::move(supplied.error()));
            if (!*supplied)
                continue;
            auto bytes = assets.bytes(legacyPath);
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            fingerprint = legacy_shader_source_fingerprint(std::string_view((*bytes)->span()));
        }
        auto expected = expectedValue.string_ref();
        if (!expected)
            return std::unexpected(std::move(expected.error()));
        if (expected->get() != Star::format("{:016x}", fingerprint))
            return std::unexpected(
                ShaderIncompatible::format("Override of legacy stage '{}' ({}); port it to "
                                           "effectShadersVulkan and update vulkanLegacySourceGuard",
                                           stage,
                                           legacyPath.empty() ? std::string("inline")
                                                              : describe(assets, legacyPath)));
    }
    return {};
}

Status bind_surface_input(Json& config, String const& name, String const& target) {
    auto textures = config.get<JsonObject>("effectTextures", {});
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    if (!textures->find_ref(name))
        return {};
    auto inputs = config.get<JsonArray>("frameBufferTextures", {});
    if (!inputs)
        return std::unexpected(std::move(inputs.error()));
    for (auto const& input : *inputs) {
        auto texture = input.opt<String>("texture");
        if (!texture)
            return std::unexpected(std::move(texture.error()));
        if (*texture && **texture == name)
            return {};
    }
    inputs->push_back(JsonObject{{"framebuffer", target}, {"texture", name}});
    auto updated = config.set("frameBufferTextures", std::move(*inputs));
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    config = std::move(*updated);
    return {};
}

std::expected<String, StarException> bundled_source(Assets const& assets, String const& path) {
    auto provider = assets.asset_source_path_for_name("asterbound_base");
    if (!provider)
        return std::unexpected(RendererException("Missing asterbound_base shader provider"));
    return assets.source_bytes(provider->get(), path);
}
}  // namespace

EffectLoader::EffectLoader(Assets const& assets, Renderer& renderer, Logger& logger,
                           Json const& targets, bool strict)
    : assets_(assets),
      renderer_(renderer),
      logger_(logger),
      targets_(targets),
      strict_(strict) {}

Status EffectLoader::load_(String const& name, String const& path, Json config,
                           String const& target, bool bindSpriteMask, bool bundled) {
    auto variants = config.get<JsonObject>("effectShadersVulkan");
    if (!variants)
        return std::unexpected(
            ShaderIncompatible::format("Effect '{}' requires effectShadersVulkan with explicit "
                                       "Vulkan vertex and fragment shaders",
                                       name));
    if (!bundled) {
        if (auto checked = check_legacy(assets_, path, config); !checked)
            return checked;
    }
    if (!target.empty()) {
        auto changed = config.set("frameBuffer", target);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
        config = std::move(*changed);
    }
    if (bindSpriteMask) {
        if (auto bound = bind_surface_input(config, "spriteOcclusionMap", "waterSpriteOcclusion");
            !bound)
            return bound;
    }
    if (name == "world" || name == "worldReflection" || name == "water") {
        for (auto const& [texture, buffer] :
             {std::pair<String, String>{"shadowMap", "terrainShadow"},
              std::pair<String, String>{"bounceMap", "terrainBounce"}}) {
            auto present = targets_.contains(buffer);
            if (!present)
                return std::unexpected(std::move(present.error()));
            if (*present)
                if (auto bound = bind_surface_input(config, texture, buffer); !bound)
                    return bound;
        }
    }

    StringList sources;
    auto readSource = [&](String const& file) -> std::expected<std::string, StarException> {
        if (bundled) {
            auto bytes = bundled_source(assets_, file);
            if (!bytes)
                return std::unexpected(std::move(bytes.error()));
            return std::move(*bytes).utf8();
        }
        auto exists = assets_.asset_exists(file);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (!*exists)
            return std::unexpected(
                ShaderIncompatible::format("Missing Vulkan shader source '{}'", file));
        sources.push_back(file);
        auto bytes = assets_.bytes(file);
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        return std::string(std::string_view((*bytes)->span()));
    };
    StringMap<String> shaders;
    for (auto const& [stage, value] : *variants) {
        if (!value.is_type(Json::Type::String))
            continue;
        auto shader = value.as<String>();
        if (!shader)
            return std::unexpected(std::move(shader.error()));
        if (shader->utf8().contains('\n')) {
            shaders[stage] = std::move(*shader);
            continue;
        }
        auto shaderPath = AssetPath::relative_to(path, *shader);
        auto source = readSource(shaderPath);
        if (!source)
            return std::unexpected(std::move(source.error()));
        // Only asset-backed stages splice libraries. Never rescan the included text.
        constexpr std::string_view INCLUDE = "\n#include \"";
        for (std::size_t cursor = 0;;) {
            auto include = source->find(INCLUDE, cursor);
            if (include == std::string::npos)
                break;
            auto start = include + INCLUDE.size();
            auto end = source->find_first_of("\"\n", start);
            if (end == std::string::npos || (*source)[end] != '"')
                break;
            auto library = std::string_view(*source).substr(start, end - start);
            auto code = readSource(AssetPath::relative_to(shaderPath, String(library)));
            if (!code)
                return std::unexpected(std::move(code.error()));
            source->replace(include + 1, end - include, *code);
            cursor = include + 1 + code->size();
        }
        shaders[stage] = String(std::move(*source));
    }
    auto loaded = renderer_.load_effect_config(name, config, shaders);
    if (!loaded && !sources.empty()) {
        std::string context = "Shader sources:";
        for (auto const& file : sources)
            context += " " + describe(assets_, file);
        return std::unexpected(std::move(loaded.error()).with_context(std::move(context)));
    }
    return loaded;
}

Status EffectLoader::load_core(String const& name, String const& sourceName, String const& target,
                               bool bindSpriteMask) {
    auto path = effect_path(sourceName.empty() ? name : sourceName);
    auto config = assets_.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto result = load_(name, path, std::move(*config), target, bindSpriteMask, false);
    if (result)
        return {};
    auto error = std::move(result.error()).with_context(describe(assets_, path));
    if (strict_ || !error.is<ShaderIncompatible>())
        return std::unexpected(std::move(error));
    // Resolve the complete ABI, both stages and all libraries from the same provider.
    // Never retry a failed bundled load through the modded VFS.
    auto original =
        bundled_source(assets_, path).and_then([](String text) { return Json::parse(text); });
    if (!original)
        return std::unexpected(std::move(original.error()).with_related(error, "Original effect"));
    auto restored = load_(name, path, std::move(*original), target, bindSpriteMask, true);
    if (!restored)
        return std::unexpected(std::move(restored.error()).with_related(error, "Original effect"));
    degraded_ = true;
    return logger_.warn("Shader compatibility: restored '{}' from asterbound_base: {}", name,
                        error.what());
}

Status EffectLoader::check_inputs_(Json const& config, std::set<String> const& outputs) const {
    auto check = [&](Json const& object, String const& key) -> Status {
        auto input = object.opt<String>(key);
        if (!input)
            return std::unexpected(std::move(input.error()));
        if (!*input)
            return {};
        auto present = targets_.contains(**input);
        if (!present)
            return std::unexpected(std::move(present.error()));
        if (!*present || (unavailable_.contains(**input) && !outputs.contains(**input)))
            return std::unexpected(
                ShaderIncompatible::format("Unavailable framebuffer '{}'", **input));
        return {};
    };
    if (auto blit = check(config, "blitFrameBuffer"); !blit)
        return blit;
    auto inputs = config.get<JsonArray>("frameBufferTextures", {});
    if (!inputs)
        return std::unexpected(std::move(inputs.error()));
    for (auto const& input : *inputs)
        if (auto available = check(input, "framebuffer"); !available)
            return available;
    return {};
}

std::expected<bool, StarException> EffectLoader::load_layer(StringList const& effects,
                                                            String const& label) {
    std::set<String> outputs;
    bool available = true;
    for (auto const& name : effects) {
        auto path = effect_path(name);
        auto config = assets_.json(path);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto output = config->opt<String>("frameBuffer");
        if (!output)
            return std::unexpected(std::move(output.error()));
        if (available) {
            auto result = check_inputs_(*config, outputs);
            if (result && *output) {
                auto present = targets_.contains(**output);
                if (!present)
                    return std::unexpected(std::move(present.error()));
                if (!*present)
                    result = std::unexpected(
                        ShaderIncompatible::format("Unknown output framebuffer '{}'", **output));
            }
            if (result && !loaded_.contains(name)) {
                result = load_(name, path, std::move(*config), {}, false, false);
                if (result)
                    loaded_.insert(name);
            }
            if (!result) {
                auto error = std::move(result.error()).with_context(describe(assets_, path));
                if (strict_ || !error.is<ShaderIncompatible>())
                    return std::unexpected(std::move(error));
                auto logged = logger_.warn("Shader compatibility: disabled post-process layer '{}' "
                                           "at effect '{}': {}",
                                           label, name, error.what());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                degraded_ = true;
                available = false;
            }
        }
        // Main always has a valid world image. Skipping a composite preserves it.
        if (*output && **output != "main")
            outputs.insert(std::move(**output));
    }
    if (!available)
        unavailable_.merge(outputs);
    else
        for (auto const& output : outputs)
            unavailable_.erase(output);
    return available;
}

}  // namespace Star
