module;
import std;
import star.format;
import star.type_identity;
import star.string;
import star.list;
import star.json;
import star.id_map;
import star.game_types;
import star.casting;
import star.vector;
import star.data_stream;
import star.net_element_basic_fields;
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

import star.rect;
namespace Star {

using QuestOfferSnapshot = std::shared_ptr<List<QuestArcDescriptor> const>;

// Keep each published generation alive independently of replacement or interpolation.
class QuestOfferField final : public NetElementBasicField<QuestOfferSnapshot> {
public:
    void set(List<QuestArcDescriptor> offers);
private:
    [[nodiscard]] std::expected<void, StarException>
    read_data(DataStream& ds, QuestOfferSnapshot& offers) const override;
    [[nodiscard]] std::expected<void, StarException>
    write_data(DataStream& ds, QuestOfferSnapshot const& offers) const override;
};

class InteractiveEntity : public virtual Entity {
    friend class EntityMap;
    // Hosts without a replicated flag stay eligible for the virtual check.
    bool interactionEnabled_ = true;
    std::optional<std::reference_wrapper<bool>> interactionSlot_;
protected:
    // Publish on storage writes, including delayed net interpolation and load,
    // not when a future wire value is merely queued.
    struct InteractionFlag {
        InteractiveEntity& owner;
        explicit InteractionFlag(InteractiveEntity& entity) : owner(entity) {
            set(false);
        }
        bool const& get() const {
            return owner.interactionEnabled_;
        }
        void set(bool enabled) const {
            owner.interactionEnabled_ = enabled;
            if (owner.interactionSlot_)
                owner.interactionSlot_->get() = enabled;
        }
    };
    using InteractionField = NetElementStoredBool<InteractionFlag>;
public:
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<InteractiveEntity, Entity>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<InteractiveEntity>();
    }

    // Interaction always takes place on the *server*, whether the interactive
    // entity is master or slave there.
    [[nodiscard]] virtual std::expected<InteractAction, StarException>
    interact(InteractRequest const& request) = 0;

    // Defaults to meta_bound_box
    virtual RectF interactive_bound_box() const;

    // Defaults to true
    virtual bool is_interactive() const;

    // Null means no offers. The snapshot stays valid across script callbacks.
    [[nodiscard]] virtual QuestOfferSnapshot offered_quests() const noexcept;
    [[nodiscard]] virtual std::expected<StringSet, StarException> turn_in_quests() const;

    // Defaults to position()
    [[nodiscard]] virtual std::expected<Vec2F, StarException> quest_indicator_position() const;
};

}  // namespace Star

export module star.interactive_entity;

export namespace Star {
using ::Star::QuestOfferSnapshot;
using ::Star::QuestOfferField;
using ::Star::InteractiveEntity;
}  // namespace Star
