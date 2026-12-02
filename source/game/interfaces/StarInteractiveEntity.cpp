import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.id_map;
import star.game_types;
import star.casting;
import star.vector;
import star.data_stream;
import star.strong_typedef;
import star.bi_map;
import star.interaction_types;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;

import star.rect;
namespace Star {

namespace {
QuestOfferSnapshot freeze_offers(List<QuestArcDescriptor>&& offers) {
    if (offers.empty())
        return {};
    return std::make_shared<List<QuestArcDescriptor> const>(std::move(offers));
}
}  // namespace

void QuestOfferField::set(List<QuestArcDescriptor> offers) {
    auto const& current = get();
    if (current ? *current == offers : offers.empty())
        return;
    push(freeze_offers(std::move(offers)));
}

std::expected<void, StarException> QuestOfferField::read_data(DataStream& ds,
                                                              QuestOfferSnapshot& offers) const {
    List<QuestArcDescriptor> decoded;
    if (auto loaded = ds.read_container(decoded); !loaded)
        return std::unexpected(std::move(loaded.error()));
    offers = freeze_offers(std::move(decoded));
    return {};
}

std::expected<void, StarException>
QuestOfferField::write_data(DataStream& ds, QuestOfferSnapshot const& offers) const {
    // The field still encodes the list directly, with no presence flag.
    return offers ? ds.write_container(*offers) : ds.write_container(List<QuestArcDescriptor>{});
}

RectF InteractiveEntity::interactive_bound_box() const {
    return meta_bound_box();
}

bool InteractiveEntity::is_interactive() const {
    return true;
}

QuestOfferSnapshot InteractiveEntity::offered_quests() const noexcept {
    return {};
}

std::expected<StringSet, StarException> InteractiveEntity::turn_in_quests() const {
    return StringSet{};
}

std::expected<Vec2F, StarException> InteractiveEntity::quest_indicator_position() const {
    return position();
}

}  // namespace Star
