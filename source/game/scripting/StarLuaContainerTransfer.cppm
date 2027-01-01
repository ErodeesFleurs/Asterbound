module;
import std;
import star.format;
import star.json;
import star.item;
import star.item_database;
import star.container_object;
import star.content_runtime;
import star.rpc_promise;

export module star.lua_container_transfer;

export namespace Star::lua_bindings {
enum class ContainerTransfer { Add, Put, Swap, SwapNoCombine, ApplyAugment };

[[nodiscard]] inline std::expected<Json, StarException>
transfer_items(ContentRuntime& content, ContainerObject& container, Json const& items,
               ContainerTransfer operation, std::size_t offset = 0) {
    auto database = content.get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    auto item = (*database)->from_json(items);
    if (!item)
        return std::unexpected(std::move(item.error()));
    if (operation != ContainerTransfer::Add && offset >= container.container_size())
        return items;

    auto promise = [&] {
        switch (operation) {
            case ContainerTransfer::Add:
                return container.add_items(*item);
            case ContainerTransfer::Put:
                return container.put_items(offset, *item);
            case ContainerTransfer::Swap:
            case ContainerTransfer::SwapNoCombine:
                return container.swap_items(offset, *item, operation == ContainerTransfer::Swap);
            case ContainerTransfer::ApplyAugment:
                return container.apply_augment(offset, *item);
        }
        std::unreachable();
    }();
    if (!promise)
        return std::unexpected(std::move(promise.error()));
    auto result = promise->result();
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (*result)
        return (*database)->to_json(**result);
    return items;
}
}  // namespace Star::lua_bindings
