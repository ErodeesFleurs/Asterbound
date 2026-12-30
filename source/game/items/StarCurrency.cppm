module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.json_schema;
import star.json_codec;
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
    String currency_;
    std::uint64_t value_;
};

}  // namespace Star

namespace Star {

std::expected<std::shared_ptr<CurrencyItem>, StarException>
CurrencyItem::create(Root& root, Json const& config, String const& directory) {
    auto item = std::make_shared<CurrencyItem>(ConstructionKey{}, root);
    if (auto initialized = item->initialize(config, directory); !initialized)
        return std::unexpected(std::move(initialized.error()));
    using namespace json_fields;
    constexpr auto SPEC = json_read_schema(read_required("currency", &CurrencyItem::currency_),
                                           read_required("value", &CurrencyItem::value_));
    if (auto read = SPEC.read_into(config, *item); !read)
        return std::unexpected(std::move(read.error()));
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> CurrencyItem::clone() const {
    return std::make_shared<CurrencyItem>(*this);
}

std::expected<String, StarException> CurrencyItem::pickup_sound() const {
    auto smallLimit = instance_value("smallStackLimit", 100).and_then(&Json::as<std::uint64_t>);
    if (!smallLimit)
        return std::unexpected(std::move(smallLimit.error()));
    String soundsKey;
    if (count() <= *smallLimit) {
        soundsKey = "pickupSoundsSmall";
    } else {
        auto mediumLimit =
            instance_value("mediumStackLimit", 10000).and_then(&Json::as<std::uint64_t>);
        if (!mediumLimit)
            return std::unexpected(std::move(mediumLimit.error()));
        soundsKey = count() <= *mediumLimit ? std::string_view("pickupSoundsMedium")
                                            : std::string_view("pickupSoundsLarge");
    }
    auto soundsValue = instance_value(soundsKey, {});
    if (!soundsValue)
        return std::unexpected(std::move(soundsValue.error()));
    if (!soundsValue->is_null()) {
        auto sounds = soundsValue->as<StringSet>();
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
    return currency_;
}

std::uint64_t CurrencyItem::currency_value() const {
    return value_;
}

std::uint64_t CurrencyItem::total_value() const {
    constexpr auto MAXIMUM = std::numeric_limits<std::uint64_t>::max();
    return value_ && count() > MAXIMUM / value_ ? MAXIMUM : value_ * count();
}

}  // namespace Star
