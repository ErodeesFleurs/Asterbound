module;
import std;
import star.format;
import star.type_identity;
import star.json;
import star.game_types;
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

import star.drawable;

namespace Star {

class PointableItem {
public:
    virtual void query_type(TypeQuery& query) const noexcept {
        query_type_of<PointableItem>(*this, query);
    }
    virtual std::string_view dynamic_type_name() const noexcept {
        return Star::type_name<PointableItem>();
    }

    virtual ~PointableItem() = default;

    [[nodiscard]]
    virtual std::expected<float, StarException> get_angle_dir(float aimAngle,
                                                              Direction facingDirection);
    [[nodiscard]]
    virtual std::expected<float, StarException> get_angle(float angle);
    [[nodiscard]]
    virtual std::expected<List<Drawable>, StarException> drawables() const = 0;
};

}  // namespace Star

export module star.pointable_item;

export namespace Star {
using ::Star::PointableItem;
}
