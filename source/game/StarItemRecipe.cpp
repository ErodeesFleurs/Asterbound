import std;
import star.format;
import star.hash;
import star.item_descriptor;
import star.item_recipe;
import star.json;
import star.json_extra;
import star.list;
import star.map;
import star.set;
import star.string;
import star.text_formatter;

namespace Star {

std::expected<Json, StarException> ItemRecipe::to_json() const {
    JsonArray inputList;
    inputList.reserve(inputs.size());
    for (auto const& input : inputs)
        inputList.push_back(input.to_json());
    auto currencies = json_from_map(currencyInputs);
    if (!currencies)
        return std::unexpected(std::move(currencies.error()));
    auto collectableJson = json_from_map(collectables);
    if (!collectableJson)
        return std::unexpected(std::move(collectableJson.error()));
    return Json(JsonObject{{"currencyInputs", std::move(*currencies)},
                           {"input", std::move(inputList)},
                           {"output", output.to_json()},
                           {"duration", duration},
                           {"groups", json_from_string_set(groups)},
                           {"collectables", std::move(*collectableJson)},
                           {"matchInputParameters", matchInputParameters}});
}

void RecipeStock::add(ItemDescriptor const& item) {
    if (!item.count())
        return;
    auto addCount = [&](std::uint64_t& total) {
        total += std::min(item.count(), std::numeric_limits<std::uint64_t>::max() - total);
    };
    addCount(byName[item.name()]);
    addCount(byParameters[item.singular()]);
}

bool ItemRecipe::is_null() const {
    return currencyInputs.empty() && inputs.empty() && output.is_null();
}

bool ItemRecipe::operator==(ItemRecipe const& rhs) const {
    return matchInputParameters == rhs.matchInputParameters &&
           currencyInputs == rhs.currencyInputs && inputs == rhs.inputs && output == rhs.output;
}

std::expected<void, StarException> write_text(TextBuffer& output, ItemRecipe const& recipe) {
    output.append("CurrencyInputs: ");
    append_text(output, recipe.currencyInputs);
    output.append("Inputs: [");
    bool first = true;
    for (auto const& input : recipe.inputs) {
        if (!first)
            output.append(", ");
        first = false;
        auto written = write_text(output, input);
        if (!written)
            return std::unexpected(std::move(written.error()));
    }
    output.append("]\nOutput: ");
    auto written = write_text(output, recipe.output);
    if (!written)
        return std::unexpected(std::move(written.error()));
    output.append("\nDuration: ");
    append_text(output, recipe.duration);
    output.append("\nGroups: ");
    append_text(output, recipe.groups);
    return {};
}

std::size_t ValueHash<ItemRecipe>::operator()(ItemRecipe const& recipe) const {
    // Currency order is immaterial; ingredient order is part of recipe identity.
    std::size_t currencies = 0;
    for (auto const& [name, amount] : recipe.currencyInputs)
        currencies += hash_of(name, amount);
    return hash_of(currencies, recipe.matchInputParameters, recipe.inputs, recipe.output);
}

}  // namespace Star
