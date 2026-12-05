import star.format;
import star.poly;
import star.list;
import star.collision_block;
import std;

import star.collision_generator;

import star.vector;
import star.rect;
namespace Star {
namespace {
void append_block(List<CollisionBlock>& output, Vec2I const& space, CollisionKind kind,
                  PolyF&& poly) {
    auto bounds = poly.bounding_box();
    output.emplace_back(kind, space, std::move(poly), bounds);
}
}  // namespace

void CollisionGenerator::init(CollisionKindAccessor accessor) {
    accessor_ = std::move(accessor);
}

std::expected<List<CollisionBlock>, StarException>
CollisionGenerator::get_blocks(RectI const& region) const {
    if (region.is_null())
        return List<CollisionBlock>{};

    List<CollisionBlock> list;

    if (auto result = populate_collision_buffer_(region); !result)
        return std::unexpected(std::move(result.error()));

    append_marching_squares_(list, region);
    append_platforms_(list, region);

    return list;
}

void CollisionGenerator::append_platforms_(List<CollisionBlock>& list, RectI const& region) const {
    auto platform = [&](int x, int y) { return collision_kind_(x, y) == CollisionKind::Platform; };
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            if (!platform(x, y))
                continue;

            auto addSegment = [&](Vec2F start, Vec2F end) {
                append_block(list, Vec2I(x, y), CollisionKind::Platform, {start, end});
            };
            auto rising = [&] { addSegment(Vec2F(x, y), Vec2F(x + 1, y + 1)); };
            auto falling = [&] { addSegment(Vec2F(x + 1, y), Vec2F(x, y + 1)); };
            auto flat = [&] { addSegment(Vec2F(x, y + 1), Vec2F(x + 1, y + 1)); };

            bool right = platform(x + 1, y);
            bool left = platform(x - 1, y);
            bool downRight = !right && platform(x + 1, y - 1);
            bool downLeft = !left && platform(x - 1, y - 1);
            bool upRight = !left && !right && platform(x + 1, y + 1);
            bool upLeft = !left && !right && platform(x - 1, y + 1);
            bool above = platform(x, y + 1);
            bool below = platform(x, y - 1);

            if (downRight && downLeft && upRight && upLeft) {
                rising();
                falling();
            } else if (above && below) {
                flat();
            } else if (upRight && downLeft) {
                rising();
                if (above)
                    addSegment(Vec2F(x + 1, y + 1), Vec2F(x + 2, y + 2));
            } else if (upLeft && downRight) {
                falling();
                if (above)
                    addSegment(Vec2F(x, y + 1), Vec2F(x - 1, y + 2));
            } else if (above && !downRight && !downLeft) {
                flat();
            } else if (upLeft && !upRight) {
                falling();
            } else if (upRight && !upLeft) {
                rising();
            } else if (downRight && (left || !below)) {
                falling();
            } else if (downLeft && (right || !below)) {
                rising();
            } else {
                flat();
            }
        }
    }
}

void CollisionGenerator::append_marching_squares_(List<CollisionBlock>& list,
                                                  RectI const& region) const {
    // Half-tile offsets clockwise around the square, plus its center (index 8).
    static Vec2F const offsets[] = {Vec2F(0.5, 0.5), Vec2F(0.5, 1.0), Vec2F(0.5, 1.5),
                                    Vec2F(1.0, 1.5), Vec2F(1.5, 1.5), Vec2F(1.5, 1.0),
                                    Vec2F(1.5, 0.5), Vec2F(1.0, 0.5), Vec2F(1.0, 1.0)};

    static constexpr std::initializer_list<std::uint8_t> SHAPES[] = {
        {},           {1, 2, 3},          {3, 4, 5},          {1, 2, 4, 5},
        {7, 5, 6},    {1, 2, 3, 5, 6, 7}, {7, 3, 4, 6},       {1, 2, 4, 6, 7},
        {0, 1, 7},    {0, 2, 3, 7},       {0, 1, 3, 4, 5, 7}, {0, 2, 4, 5, 7},
        {0, 1, 5, 6}, {0, 2, 3, 5, 6},    {0, 1, 3, 4, 6},    {0, 2, 4, 6},
        {5, 6, 7, 8}, {0, 1, 8, 7},  // Squared top left/right.
        {0, 2, 3, 8}, {0, 8, 5, 6},  // Hollow bottom left (two polygons).
        {0, 1, 8, 6}, {6, 8, 3, 4}   // Hollow bottom right (two polygons).
    };

    constexpr auto SOLID = CollisionKind::Dynamic;
    for (int x = region.x_min(); x < region.x_max(); ++x) {
        for (int y = region.y_min(); y < region.y_max(); ++y) {
            auto ll = collision_kind_(x, y);
            auto lr = collision_kind_(x + 1, y);
            auto ul = collision_kind_(x, y + 1);
            auto ur = collision_kind_(x + 1, y + 1);
            unsigned mask =
                (ul >= SOLID) | ((ur >= SOLID) << 1) | ((lr >= SOLID) << 2) | ((ll >= SOLID) << 3);
            if (!mask)
                continue;

            auto kind = std::max({ll, lr, ul, ur});
            Vec2F origin(x, y);
            auto addShape = [&](unsigned index) {
                auto const& shape = SHAPES[index];
                PolyF poly;
                poly.vertices().reserve(shape.size());
                for (auto offset : shape)
                    poly.add(origin + offsets[offset]);
                append_block(list, Vec2I(x, y), kind, std::move(poly));
            };

            if (mask == 4 && collision_kind_(x + 2, y) >= SOLID &&
                collision_kind_(x + 2, y + 1) < SOLID && collision_kind_(x, y - 1) < SOLID) {
                addShape(16);
            } else if (mask == 8 && collision_kind_(x - 1, y) >= SOLID &&
                       collision_kind_(x - 1, y + 1) < SOLID &&
                       collision_kind_(x + 1, y - 1) < SOLID) {
                addShape(17);
            } else if (mask == 13 && collision_kind_(x, y + 2) >= SOLID &&
                       collision_kind_(x + 1, y + 2) < SOLID &&
                       collision_kind_(x + 2, y) >= SOLID) {
                addShape(18);
                addShape(19);
            } else if (mask == 14 && collision_kind_(x, y + 2) < SOLID &&
                       collision_kind_(x + 1, y + 2) >= SOLID &&
                       collision_kind_(x - 1, y) >= SOLID) {
                addShape(20);
                addShape(21);
            } else {
                addShape(mask);
            }
        }
    }
}

std::expected<void, StarException>
CollisionGenerator::populate_collision_buffer_(RectI const& region) const {
    auto haloFits = [](int low, int high) {
        constexpr int MINIMUM = std::numeric_limits<int>::min();
        constexpr int MAXIMUM = std::numeric_limits<int>::max();
        return low >= MINIMUM + BLOCK_INFLUENCE_RADIUS &&
               high <= MAXIMUM - BLOCK_INFLUENCE_RADIUS && low <= high &&
               std::int64_t(high) - low <= MAXIMUM - 2 * BLOCK_INFLUENCE_RADIUS;
    };
    if (!haloFits(region.x_min(), region.x_max()) || !haloFits(region.y_min(), region.y_max()))
        return std::unexpected(
            StarException("CollisionGenerator region exceeds collision buffer coordinate range"));

    int xmin = region.x_min() - BLOCK_INFLUENCE_RADIUS;
    int ymin = region.y_min() - BLOCK_INFLUENCE_RADIUS;
    int xmax = region.x_max() + BLOCK_INFLUENCE_RADIUS;
    int ymax = region.y_max() + BLOCK_INFLUENCE_RADIUS;

    if (!accessor_)
        return std::unexpected(StarException("CollisionGenerator not initialized"));
    auto resized = collisionBuffer_.set_size(xmax - xmin, ymax - ymin);
    if (!resized)
        return std::unexpected(std::move(resized.error()));
    bufferCorner_ = {xmin, ymin};
    for (int x = xmin; x < xmax; ++x)
        for (int y = ymin; y < ymax; ++y) {
            auto kind = accessor_(x, y);
            if (!kind)
                return std::unexpected(std::move(kind.error()));
            collisionBuffer_(x - xmin, y - ymin) = *kind;
        }
    return {};
}

CollisionKind CollisionGenerator::collision_kind_(int x, int y) const {
    return collisionBuffer_(x - bufferCorner_[0], y - bufferCorner_[1]);
}

}  // namespace Star
