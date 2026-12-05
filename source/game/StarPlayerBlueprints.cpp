import star.format;
import std;
import star.json;
import star.set;
import star.item_descriptor;
import star.string;

import star.player_blueprints;

import star.algorithm;
namespace Star {

std::expected<PlayerBlueprints, StarException> PlayerBlueprints::create(Json const& json) {
    PlayerBlueprints blueprints;
    // Preserve the stored descriptors verbatim, including non-unit counts and orphan unread entries.
    for (auto const& [key, target] :
         {std::pair{std::string_view{"knownBlueprints"}, std::ref(blueprints.knownBlueprints_)},
          std::pair{std::string_view{"newBlueprints"}, std::ref(blueprints.newBlueprints_)}}) {
        auto entries = json.get(key).and_then(&Json::array_ptr);
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : **entries) {
            auto descriptor = ItemDescriptor::create(entry);
            if (!descriptor)
                return std::unexpected(std::move(descriptor.error()));
            target.get().add(std::move(*descriptor));
        }
    }
    return blueprints;
}

Json PlayerBlueprints::to_json() const {
    return JsonObject{{"knownBlueprints",
                       transform<JsonArray>(knownBlueprints_,
                                            std::mem_fn(&ItemDescriptor::to_json))},
                      {"newBlueprints",
                       transform<JsonArray>(newBlueprints_,
                                            std::mem_fn(&ItemDescriptor::to_json))}};
}

bool PlayerBlueprints::is_known(ItemDescriptor const& descriptor) const {
    return descriptor.count() == 1 ? knownBlueprints_.contains(descriptor)
                                   : knownBlueprints_.contains(descriptor.singular());
}

bool PlayerBlueprints::is_new(ItemDescriptor const& descriptor) const {
    return descriptor.count() == 1 ? newBlueprints_.contains(descriptor)
                                   : newBlueprints_.contains(descriptor.singular());
}

void PlayerBlueprints::add(ItemDescriptor const& descriptor) {
    auto const [known, inserted] = descriptor.count() == 1
                                       ? knownBlueprints_.insert(descriptor)
                                       : knownBlueprints_.insert(descriptor.singular());
    if (inserted)
        newBlueprints_.add(*known);
}

void PlayerBlueprints::mark_as_read(ItemDescriptor const& descriptor) {
    if (descriptor.count() == 1)
        newBlueprints_.remove(descriptor);
    else
        newBlueprints_.remove(descriptor.singular());
}

}  // namespace Star
