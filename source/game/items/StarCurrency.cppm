module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_extra;
import star.set;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.game_types;
import star.strong_typedef;
import star.random;

import star.drawable;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.root;

export module star.currency_item;

export namespace Star {

class CurrencyItem : public Item {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    CurrencyItem(ConstructionKey, Root& root) : Item(root) {}
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<CurrencyItem, Item>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<CurrencyItem>();
    }

    [[nodiscard]]
    static std::expected<std::shared_ptr<CurrencyItem>, StarException>
    create(Root& root, Json const& config, String const& directory);

    [[nodiscard]]
    std::expected<std::shared_ptr<Item>, StarException> clone() const override;

    [[nodiscard]]
    std::expected<String, StarException> pickup_sound() const override;

    String const& currency_type() const;

    // Value of a single instance of this currency
    std::uint64_t currency_value() const;

    // Saturated value of the whole stack, before applying a wallet's limit.
    std::uint64_t total_value() const;
private:
    String m_currency;
    std::uint64_t m_value;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<CurrencyItem>, StarException>
CurrencyItem::create(Root& root, Json const& config, String const& directory) {
    auto item = std::make_shared<CurrencyItem>(ConstructionKey{}, root);
    auto initialized = item->initialize(config, directory);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto currency = config.get_string("currency");
    if (!currency)
        return std::unexpected(std::move(currency.error()));
    item->m_currency = std::move(*currency);
    auto value = config.get_uint("value");
    if (!value)
        return std::unexpected(std::move(value.error()));
    item->m_value = *value;
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> CurrencyItem::clone() const {
    return std::make_shared<CurrencyItem>(*this);
}

std::expected<String, StarException> CurrencyItem::pickup_sound() const {
    auto small_limit_value = instance_value("smallStackLimit", 100);
    if (!small_limit_value)
        return std::unexpected(std::move(small_limit_value.error()));
    auto small_limit = small_limit_value->to_uint();
    if (!small_limit)
        return std::unexpected(std::move(small_limit.error()));
    String sounds_key;
    if (count() <= *small_limit) {
        sounds_key = "pickupSoundsSmall";
    } else {
        auto medium_limit_value = instance_value("mediumStackLimit", 10000);
        if (!medium_limit_value)
            return std::unexpected(std::move(medium_limit_value.error()));
        auto medium_limit = medium_limit_value->to_uint();
        if (!medium_limit)
            return std::unexpected(std::move(medium_limit.error()));
        sounds_key = count() <= *medium_limit ? std::string_view("pickupSoundsMedium")
                                              : std::string_view("pickupSoundsLarge");
    }
    auto sounds_value = instance_value(sounds_key, {});
    if (!sounds_value)
        return std::unexpected(std::move(sounds_value.error()));
    if (!sounds_value->is_null()) {
        auto sounds = json_to_string_set(*sounds_value);
        if (!sounds)
            return std::unexpected(std::move(sounds.error()));
        auto sound = root().random().sample_ref(*sounds);
        if (!sound)
            return std::unexpected(std::move(sound.error()));
        return sound->get();
    }
    return Item::pickup_sound();
}

String const& CurrencyItem::currency_type() const {
    return m_currency;
}

std::uint64_t CurrencyItem::currency_value() const {
    return m_value;
}

std::uint64_t CurrencyItem::total_value() const {
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    return m_value && count() > maximum / m_value ? maximum : m_value * count();
}

}  // namespace Star
