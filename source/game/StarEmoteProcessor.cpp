import star.format;
import star.json;
import star.string;
import star.list;
import star.bi_map;
import std;

import star.humanoid;
import star.assets;
import star.root;

import star.emote_processor;

namespace Star {

std::expected<std::shared_ptr<EmoteProcessor>, StarException>
EmoteProcessor::create(Assets const& assets) {
    auto cfg = assets.json("/emotes.config");
    if (!cfg)
        return std::unexpected(std::move(cfg.error()));
    auto groups = cfg->get("emoteBindings");
    if (!groups)
        return std::unexpected(std::move(groups.error()));
    auto bindings = groups->object_ref();
    if (!bindings)
        return std::unexpected(std::move(bindings.error()));
    if (!HUMANOID_EMOTE_NAMES)
        return std::unexpected(HUMANOID_EMOTE_NAMES.error());
    EmoteProcessor result;
    for (auto const& [name, entries] : bindings->get()) {
        auto array = entries.array_ref();
        if (!array)
            return std::unexpected(std::move(array.error()));
        if (array->get().empty())
            continue;
        auto emote = HUMANOID_EMOTE_NAMES->get_left(name);
        if (!emote)
            return std::unexpected(std::move(emote.error()));
        for (auto const& text : array->get()) {
            auto string = text.string_ref();
            if (!string)
                return std::unexpected(std::move(string.error()));
            auto const& needle = string->get();
            auto length = needle.length();
            // A malformed needle is an error only when a search inspects its bad code unit.
            auto encoding = !length                           ? BindingEncoding::Invalid
                            : *length == needle.utf8().size() ? BindingEncoding::Ascii
                                                              : BindingEncoding::Utf8;
            result.bindings_.emplace_back(length ? static_cast<float>(*length) * 0.01f : 0.f,
                                          encoding, needle, emote->get());
        }
    }
    return std::make_shared<EmoteProcessor>(std::move(result));
}

std::expected<HumanoidEmote, StarException>
EmoteProcessor::detect_chat_emote(Root& root, String const& chatter) {
    auto processor = root.content().get<EmoteProcessor>();
    if (!processor)
        return std::unexpected(std::move(processor.error()));
    return (*processor)->detect_emotes(chatter);
}

std::expected<HumanoidEmote, StarException>
EmoteProcessor::detect_emotes(String const& chatter) const {
    auto const& bytes = chatter.utf8();
    bool ascii = true;
    std::size_t caps = 0, lowercase = 0;
    for (unsigned char byte : bytes) {
        ascii &= byte < 0x80;
        caps += byte >= 'A' && byte <= 'Z';
        lowercase += byte >= 'a' && byte <= 'z';
    }
    if (!ascii) {
        // Reject a malformed message even when every binding misses or matches before the error.
        auto length = chatter.length();
        if (!length)
            return std::unexpected(std::move(length.error()));
    }
    auto result = bytes.empty()      ? HumanoidEmote::Idle
                  : caps > lowercase ? HumanoidEmote::Shouting
                                     : HumanoidEmote::Blabbering;
    float bestMatch = -1;
    for (auto const& option : bindings_) {
        std::size_t position;
        if (option.encoding == BindingEncoding::Invalid) [[unlikely]] {
            auto found = chatter.find(option.text);
            if (!found)
                return std::unexpected(std::move(found.error()));
            position = *found;
            if (position == std::string::npos)
                continue;
        } else {
            if (ascii && option.encoding == BindingEncoding::Utf8)
                continue;
            position = bytes.find(option.text.utf8());
            if (position == std::string::npos)
                continue;
            if (!ascii) {
                // In validated UTF-8 every non-continuation byte starts exactly one codepoint.
                auto prefix = std::string_view(bytes).substr(0, position);
                position =
                    static_cast<std::size_t>(std::ranges::count_if(prefix, [](unsigned char byte) {
                        return (byte & 0xc0) != 0x80;
                    }));
            }
        }
        float score = position + option.lengthBonus;
        if (score > bestMatch) {
            bestMatch = score;
            result = option.emote;
        }
    }
    return result;
}

}  // namespace Star
