import std;
import star.assets;
import star.format;
import star.json;
import star.json_extra;
import star.name_generator;
import star.random;
import star.root;
import star.string;

namespace Star {

namespace {

// The initial strings are validated during training; transitions append one whole code point.
std::size_t next_utf8_boundary(std::string_view bytes, std::size_t offset) {
    do {
        ++offset;
    } while (offset < bytes.size() && (static_cast<unsigned char>(bytes[offset]) & 0xc0u) == 0x80u);
    return offset;
}

}  // namespace

PatternedNameGenerator::PatternedNameGenerator(ConstructionKey, Root& root) : root_(root) {}

std::expected<std::shared_ptr<PatternedNameGenerator>, StarException>
PatternedNameGenerator::create(Root& root) {
    auto result = std::make_shared<PatternedNameGenerator>(ConstructionKey{}, root);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("namesource");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = (*assets)->queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& assetFile : files->get()) {
        auto const& file = assetFile.string();
        auto loaded = [&]() -> std::expected<void, StarException> {
            auto config = (*assets)->json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto name = config->get_string("name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (result->markovSources_.contains(*name))
                return std::unexpected(
                    NameGeneratorException::format("Duplicate name source '{}', config file '{}'",
                                                   *name, file));
            auto prefixSize = config->get_uint("prefixSize", 1);
            if (!prefixSize)
                return std::unexpected(std::move(prefixSize.error()));
            auto endSize = config->get_uint("endSize", 1);
            if (!endSize)
                return std::unexpected(std::move(endSize.error()));
            auto namesConfig = config->get("sourceNames");
            if (!namesConfig)
                return std::unexpected(std::move(namesConfig.error()));
            auto names = json_to_string_list(*namesConfig);
            if (!names)
                return std::unexpected(std::move(names.error()));
            auto source = make_markov_source_(*prefixSize, *endSize, std::move(*names));
            if (!source)
                return std::unexpected(std::move(source.error()));
            result->markovSources_.try_emplace(std::move(*name), std::move(*source));
            return {};
        }();
        if (!loaded)
            return std::unexpected(
                NameGeneratorException(Star::format("Error reading name source config {}", file),
                                       loaded.error()));
    }
    auto profanityConfig = (*assets)->json("/names/profanityfilter.config");
    if (!profanityConfig)
        return std::unexpected(std::move(profanityConfig.error()));
    auto profanity = profanityConfig->array_ptr();
    if (!profanity)
        return std::unexpected(std::move(profanity.error()));
    auto& filter = result->profanityFilter_;
    filter.reserve((*profanity)->size());
    for (auto const& entry : **profanity) {
        auto word = entry.string_ptr();
        if (!word)
            return std::unexpected(std::move(word.error()));
        // ROT13 is its own inverse and commutes with ASCII case folding.
        auto decoded = (*word)->rot13();
        if (!decoded)
            return std::unexpected(std::move(decoded.error()));
        auto bytes = std::move(*decoded).utf8();
        for (auto& byte : bytes)
            byte = static_cast<char>(String::to_lower(static_cast<unsigned char>(byte)));
        filter.push_back(std::move(bytes));
    }
    std::ranges::sort(filter);
    filter.erase(std::ranges::unique(filter).begin(), filter.end());
    return result;
}

std::expected<String, StarException>
PatternedNameGenerator::generate_name(String const& rulesAsset) const {
    RandomSource random(root_.random().next_u64());
    return generate_name(rulesAsset, random);
}

std::expected<String, StarException>
PatternedNameGenerator::generate_name(String const& rulesAsset, std::uint64_t seed) const {
    RandomSource random(seed);
    return generate_name(rulesAsset, random);
}

std::expected<String, StarException>
PatternedNameGenerator::generate_name(String const& rulesAsset, RandomSource& random) const {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json(rulesAsset);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto rules = config->array_ptr();
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    constexpr int MAX_ATTEMPTS = 100;
    for (int attempt = 0; attempt < MAX_ATTEMPTS; ++attempt) {
        auto candidate = process_rule_(**rules, random);
        if (!candidate)
            return std::unexpected(std::move(candidate.error()));
        if (candidate->empty())
            continue;
        auto profane = is_profane_(*candidate);
        if (!profane)
            return std::unexpected(std::move(profane.error()));
        if (!*profane)
            return candidate;
    }
    return std::unexpected(
        NameGeneratorException::format("No acceptable name after {} attempts from '{}'",
                                       MAX_ATTEMPTS, rulesAsset));
}

std::expected<String, StarException>
PatternedNameGenerator::process_rule_(JsonArray const& rule, RandomSource& random) const {
    if (rule.empty())
        return String();
    auto const& meta = rule.front();
    String result;
    std::string_view mode = "alts";
    std::size_t index = 0;
    bool titleCase = false;
    if (meta.is_type(Json::Type::Object)) {
        auto configuredMode = meta.find("mode");
        if (!configuredMode)
            return std::unexpected(std::move(configuredMode.error()));
        if (*configuredMode && !(**configuredMode).get().is_null()) {
            auto value = (**configuredMode).get().string_ptr();
            if (!value)
                return std::unexpected(std::move(value.error()));
            mode = (*value)->utf8();
        }
        auto configuredTitleCase = meta.get_bool("titleCase", false);
        if (!configuredTitleCase)
            return std::unexpected(std::move(configuredTitleCase.error()));
        titleCase = *configuredTitleCase;
        ++index;
    }
    if (mode == "serie" || mode == "alts") {
        auto endIndex = rule.size();
        if (mode == "alts") {
            if (index == endIndex)
                return std::unexpected(NameGeneratorException("Name rule has no alternatives"));
            auto selected = random.uniform_int(endIndex - 1 - index);
            if (!selected)
                return std::unexpected(std::move(selected.error()));
            index += *selected;
            endIndex = index + 1;
        }
        for (; index < endIndex; ++index) {
            auto const& entry = rule[index];
            if (entry.is_type(Json::Type::Array)) {
                auto nested = entry.array_ptr();
                if (!nested)
                    return std::unexpected(std::move(nested.error()));
                auto part = process_rule_(**nested, random);
                if (!part)
                    return std::unexpected(std::move(part.error()));
                if (result.empty())
                    result = std::move(*part);
                else
                    result += *part;
            } else {
                auto part = entry.string_ptr();
                if (!part)
                    return std::unexpected(std::move(part.error()));
                result += **part;
            }
        }
    } else if (mode == "markov") {
        auto sourceName = meta.get_string("source");
        if (!sourceName)
            return std::unexpected(std::move(sourceName.error()));
        auto foundSource = markovSources_.find_ref(*sourceName);
        if (!foundSource)
            return std::unexpected(
                NameGeneratorException::format("Unknown name source '{}'", *sourceName));
        auto const& source = foundSource->get();
        auto range =
            meta.get("targetLength").and_then([](Json const& value) { return value.array_ptr(); });
        if (!range)
            return std::unexpected(std::move(range.error()));
        if ((*range)->size() < 2)
            return std::unexpected(
                NameGeneratorException("Name targetLength must contain two bounds"));
        auto minimum = (**range)[0].to_uint();
        if (!minimum)
            return std::unexpected(std::move(minimum.error()));
        auto maximum = (**range)[1].to_uint();
        if (!maximum)
            return std::unexpected(std::move(maximum.error()));
        auto target = random.uniform_uint(*minimum, *maximum);
        if (!target)
            return std::unexpected(std::move(target.error()));
        constexpr std::size_t MAX_WALK_STEPS = 4096;
        std::string piece;
        for (std::size_t tries = 0; tries < 10; ++tries) {
            auto start = random.sample_ref(source.starts);
            if (!start)
                return std::unexpected(std::move(start.error()));
            piece = start->get().utf8();
            auto length = source.prefixSize;
            std::size_t prefixBegin = 0;
            std::size_t endingBegin = 0;
            for (auto remaining = length; remaining > source.endSize; --remaining)
                endingBegin = next_utf8_boundary(piece, endingBegin);
            for (std::size_t steps = 0;; ++steps) {
                std::string_view bytes(piece);
                if (length >= *target && length >= source.endSize &&
                    source.ends.contains(bytes.substr(endingBegin)))
                    break;
                auto chain = source.chains.find_ref(bytes.substr(prefixBegin));
                if (!chain)
                    break;
                if (steps == MAX_WALK_STEPS)
                    return std::unexpected(
                        NameGeneratorException::
                            format("Name source '{}' exceeded the Markov walk limit of {} steps",
                                   *sourceName, MAX_WALK_STEPS));
                auto next = random.sample_ref(chain->get());
                if (!next)
                    return std::unexpected(std::move(next.error()));
                piece += next->get().utf8();
                ++length;
                prefixBegin = next_utf8_boundary(piece, prefixBegin);
                if (length > source.endSize)
                    endingBegin = next_utf8_boundary(piece, endingBegin);
            }
            if (length <= *maximum)
                break;
        }
        result = String(std::move(piece));
    } else {
        return std::unexpected(StarException::format("Unknown mode: {}", mode));
    }
    if (titleCase)
        return result.title_case();
    return result;
}

std::expected<bool, StarException> PatternedNameGenerator::is_profane_(String const& name) const {
    // Validate the whole candidate first, even if a word matches early.
    auto validated = name.size();
    if (!validated)
        return std::unexpected(std::move(validated.error()));
    if (profanityFilter_.empty())
        return false;

    auto firstByte = [](std::string const& word) {
        return word.empty() ? -1 : static_cast<int>(static_cast<unsigned char>(word.front()));
    };
    auto matches = [&](std::string_view token, bool exact) {
        if (token.empty())
            return false;
        auto leading =
            static_cast<int>(String::to_lower(static_cast<unsigned char>(token.front())));
        auto word = std::ranges::lower_bound(profanityFilter_, leading, {}, firstByte);
        for (; word != profanityFilter_.end() && firstByte(*word) == leading; ++word) {
            if (word->size() > token.size() || (exact && word->size() != token.size()))
                continue;
            if (std::ranges::equal(*word, token.substr(0, word->size()),
                                   [](char expected, char actual) {
                                       return expected == static_cast<char>(String::to_lower(
                                                              static_cast<unsigned char>(actual)));
                                   }))
                return true;
        }
        return false;
    };

    constexpr std::string_view DELIMITERS = " -";
    std::string_view bytes = name.utf8();
    while (true) {
        auto first = bytes.find_first_not_of(DELIMITERS);
        if (first == std::string_view::npos)
            return false;
        bytes.remove_prefix(first);
        auto end = bytes.find_first_of(DELIMITERS);
        auto token = bytes.substr(0, end);
        // The legacy substring check only accepted prefixes and exact matches after the first code point.
        if (profanityFilter_.front().empty() || matches(token, false) ||
            matches(token.substr(next_utf8_boundary(token, 0)), true))
            return true;
        if (end == std::string_view::npos)
            return false;
        bytes.remove_prefix(end + 1);
    }
}

std::expected<PatternedNameGenerator::MarkovSource, StarException>
PatternedNameGenerator::make_markov_source_(std::size_t prefixSize, std::size_t endSize,
                                            StringList sourceNames) {
    MarkovSource source{prefixSize, endSize, {}, {}, {}};
    for (auto& original : sourceNames) {
        auto length = original.length();
        if (!length)
            return std::unexpected(std::move(length.error()));
        if (*length < prefixSize || *length < endSize)
            continue;
        auto name = std::move(original).utf8();
        for (auto& byte : name)
            byte = static_cast<char>(String::to_lower(static_cast<unsigned char>(byte)));
        std::string_view bytes(name);
        std::size_t prefixBegin = 0;
        std::size_t prefixEnd = 0;
        std::size_t endingBegin = 0;
        for (std::size_t index = 0;; ++index) {
            if (index == *length - endSize)
                endingBegin = prefixEnd;
            if (index == prefixSize)
                source.starts.emplace_back(std::string(bytes.substr(0, prefixEnd)));
            if (prefixEnd == bytes.size())
                break;
            auto nextEnd = next_utf8_boundary(bytes, prefixEnd);
            if (index >= prefixSize) {
                auto prefix = bytes.substr(prefixBegin, prefixEnd - prefixBegin);
                auto chain = source.chains.find(prefix);
                if (chain == source.chains.end())
                    chain = source.chains.try_emplace(String(std::string(prefix))).first;
                chain->second.emplace_back(
                    std::string(bytes.substr(prefixEnd, nextEnd - prefixEnd)));
                prefixBegin = next_utf8_boundary(bytes, prefixBegin);
            }
            prefixEnd = nextEnd;
        }
        auto ending = bytes.substr(endingBegin);
        if (!source.ends.contains(ending))
            source.ends.add(String(std::string(ending)));
    }
    return source;
}

}  // namespace Star
