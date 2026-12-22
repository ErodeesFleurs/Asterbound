export module star.test_item;

import std;
import star.format;
import star.string;
import star.json;
import star.root;
import star.item;
import star.item_descriptor;
import star.item_database;

export namespace Star::item_test {

[[nodiscard]] std::expected<std::shared_ptr<Item>, StarException>
inventory_test_item(ItemDatabase const& database, String const& name, std::uint64_t count = 1,
                    Json parameters = Json()) {
    auto descriptor = ItemDescriptor::create(name, count, std::move(parameters));
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    return database.item(*descriptor);
}

class MutableItem final : public Item {
public:
    explicit MutableItem(Root& root) : Item(root) {}

    using Item::initialize;
    using Item::set_icon_drawables;
    using Item::set_instance_value;
    using Item::set_secondary_icon_drawables;

    std::expected<std::shared_ptr<Item>, StarException> clone() const override {
        return std::make_shared<MutableItem>(*this);
    }
};

}  // namespace Star::item_test
