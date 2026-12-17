import std;
import star.assets;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.falling_blocks_agent;
import star.format;
import star.json;
import star.list;
import star.material_types;
import star.math_common;
import star.random;
import star.rect;
import star.root;
import star.set;
import star.string;
import star.vector;

namespace Star {

namespace {
constexpr int COORD_MIN = std::numeric_limits<int>::min();
constexpr int COORD_MAX = std::numeric_limits<int>::max();
}  // namespace

FallingBlocksAgent::FallingBlocksAgent(ConstructionKey, std::shared_ptr<FallingBlocksFacade> facade,
                                       std::uint64_t seed, float probability)
    : facade_(std::move(facade)),
      propagateProbability_(probability),
      random_(seed) {}

std::expected<std::shared_ptr<FallingBlocksAgent>, StarException>
FallingBlocksAgent::create(Root& root, std::shared_ptr<FallingBlocksFacade> facade) {
    auto seed = root.random().next_u64();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config =
        (*assets)->json("/worldserver.config:fallingBlocksImmediateUpwardPropogateProbability");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto probability = config->to_double();
    if (!probability)
        return std::unexpected(std::move(probability.error()));
    return create(std::move(facade), seed, *probability);
}

std::expected<std::shared_ptr<FallingBlocksAgent>, StarException>
FallingBlocksAgent::create(std::shared_ptr<FallingBlocksFacade> facade, std::uint64_t seed,
                           double probability) {
    if (!is_finite(probability) || probability < 0 || probability > 1)
        return std::unexpected(StarException(
            "fallingBlocksImmediateUpwardPropogateProbability must be finite and within [0, 1]"));
    return std::make_shared<FallingBlocksAgent>(ConstructionKey{}, std::move(facade), seed,
                                                static_cast<float>(probability));
}

void FallingBlocksAgent::begin_wave_(HashSet<Vec2I>& candidates) {
    positions_.clear();
    positions_.reserve(candidates.size());
    for (auto const& pos : candidates)
        positions_.push_back(pos);
    // A retained bucket count would change iteration order before the next shuffle.
    candidates = HashSet<Vec2I>{};
    random_.shuffle(positions_);
    positions_.sort([](Vec2I const& a, Vec2I const& b) { return a[1] < b[1]; });
    cursor_ = 0;
}

std::expected<std::optional<Vec2I>, StarException>
FallingBlocksAgent::choose_target_(Vec2I const& pos) {
    auto behavior = facade_->source_behavior(pos);
    if (!behavior)
        return std::unexpected(std::move(behavior.error()));
    if (*behavior == FallingBehavior::Stationary || pos[1] == COORD_MIN)
        return {};

    Vec2I below{pos[0], pos[1] - 1};
    auto open = facade_->target_open(below);
    if (!open)
        return std::unexpected(std::move(open.error()));
    if (*open)
        return below;
    if (*behavior != FallingBehavior::Cascading)
        return {};

    bool left = false;
    if (pos[0] != COORD_MIN) {
        auto openLeft = facade_->target_open({pos[0] - 1, below[1]});
        if (!openLeft)
            return std::unexpected(std::move(openLeft.error()));
        left = *openLeft;
    }
    if (pos[0] != COORD_MAX) {
        auto openRight = facade_->target_open({pos[0] + 1, below[1]});
        if (!openRight)
            return std::unexpected(std::move(openRight.error()));
        if (*openRight) {
            if (!left)
                return Vec2I{pos[0] + 1, below[1]};
            // Re-probe the world on a pre-commit retry, but keep the already drawn
            // tie-breaker if both destinations are still open.
            if (!preferLeft_)
                preferLeft_ = random_.next_bool();
            if (!*preferLeft_)
                return Vec2I{pos[0] + 1, below[1]};
        }
    }
    if (left)
        return Vec2I{pos[0] - 1, below[1]};
    return {};
}

void FallingBlocksAgent::schedule_change_(Vec2I const& from, Vec2I const& to) {
    if (random_.uniform_float() < propagateProbability_ && from[1] != COORD_MAX) {
        int y = from[1] + 1;
        nextWave_.add({from[0], y});
        if (from[0] != COORD_MIN)
            nextWave_.add({from[0] - 1, y});
        if (from[0] != COORD_MAX)
            nextWave_.add({from[0] + 1, y});
    }
    visit_location(from);
    visit_location(to);
}

std::expected<void, StarException> FallingBlocksAgent::update() {
    if (positions_.empty()) {
        if (pending_.empty())
            return {};
        begin_wave_(pending_);
    }

    for (;;) {
        while (cursor_ < positions_.size()) {
            auto const& from = positions_[cursor_];
            auto to = choose_target_(from);
            if (!to)
                return std::unexpected(std::move(to.error()));
            if (*to) {
                auto moved = facade_->move_block(from, **to);
                if (!moved && moved.error().result == BlockMoveResult::Unchanged)
                    return std::unexpected(std::move(moved.error().cause));
                if (!moved || *moved == BlockMoveResult::Changed)
                    schedule_change_(from, **to);
                if (!moved) {
                    // Destruction committed before the error: never destroy or emit drops twice.
                    ++cursor_;
                    preferLeft_.reset();
                    return std::unexpected(std::move(moved.error().cause));
                }
            }
            ++cursor_;
            preferLeft_.reset();
        }
        if (nextWave_.empty())
            break;
        begin_wave_(nextWave_);
    }
    positions_.clear();
    return {};
}

void FallingBlocksAgent::visit_location(Vec2I const& location) {
    // The edited cell can support three cells across, on this row and the one above.
    visit_region(RectI(location, {location[0] + (location[0] != COORD_MAX),
                                  location[1] + (location[1] != COORD_MAX)}));
}

void FallingBlocksAgent::visit_region(RectI const& region) {
    // Inclusive upper bounds, matching the single-cell 3x2 footprint. Widen the
    // loop counters so even an upper bound of INT_MAX has a representable successor.
    for (std::int64_t x = region.x_min() - (region.x_min() != COORD_MIN); x <= region.x_max(); ++x)
        for (std::int64_t y = region.y_min(); y <= region.y_max(); ++y)
            pending_.add({static_cast<int>(x), static_cast<int>(y)});
}

std::expected<ByteArray, StarException> FallingBlocksAgent::capture_replay_state() const {
    DataStreamBuffer ds;
    auto writePositions = [&](List<Vec2I> const& positions,
                              auto const& writeElement) -> std::expected<void, StarException> {
        if (auto count = ds.write_vlq_u(positions.size()); !count)
            return std::unexpected(std::move(count.error()));
        for (auto const& position : positions) {
            if (auto written = writeElement(position); !written)
                return std::unexpected(std::move(written.error()));
        }
        return {};
    };
    auto state = random_.capture_state();
    for (auto word : state.data)
        if (auto written = ds.write(word); !written)
            return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(state.carry); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(state.index); !written)
        return std::unexpected(std::move(written.error()));
    auto writeSet = [&](HashSet<Vec2I> const& values) -> std::expected<void, StarException> {
        if (auto count = ds.write_vlq_u(values.size()); !count)
            return std::unexpected(std::move(count.error()));
        for (auto const& position : values) {
            if (auto written = ds.write(position); !written)
                return std::unexpected(std::move(written.error()));
        }
        return {};
    };
    if (auto written = writeSet(pending_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = writeSet(nextWave_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = writePositions(positions_, [&](Vec2I const& position) {
            return ds.write(position);
        });
        !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write_vlq_u(cursor_); !written)
        return std::unexpected(std::move(written.error()));
    if (auto written = ds.write(preferLeft_.has_value()); !written)
        return std::unexpected(std::move(written.error()));
    if (preferLeft_) {
        if (auto written = ds.write(*preferLeft_); !written)
            return std::unexpected(std::move(written.error()));
    }
    return ds.take_data();
}

std::expected<void, StarException>
FallingBlocksAgent::restore_replay_state(ByteArray const& state) {
    DataStreamBuffer ds(state);
    RandomSourceState randomState;
    for (auto& word : randomState.data)
        if (auto read = ds.read(word); !read)
            return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(randomState.carry); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = ds.read(randomState.index); !read)
        return std::unexpected(std::move(read.error()));
    auto readSet = [&](HashSet<Vec2I>& target) -> std::expected<void, StarException> {
        std::uint64_t count = 0;
        if (auto readCount = ds.read_vlq_u(count); !readCount)
            return std::unexpected(std::move(readCount.error()));
        auto position = ds.pos();
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto remaining = ds.size() - *position;
        if (count > remaining / (sizeof(int) * 2))
            return std::unexpected(StarException("Falling blocks checkpoint is malformed"));
        HashSet<Vec2I> parsed;
        parsed.reserve(static_cast<std::size_t>(count));
        for (std::uint64_t i = 0; i < count; ++i) {
            Vec2I position;
            if (auto read = ds.read(position); !read)
                return std::unexpected(std::move(read.error()));
            parsed.add(position);
        }
        target = std::move(parsed);
        return {};
    };
    HashSet<Vec2I> pending;
    HashSet<Vec2I> nextWave;
    if (auto read = readSet(pending); !read)
        return read;
    if (auto read = readSet(nextWave); !read)
        return read;
    std::uint64_t positionCount = 0;
    if (auto read = ds.read_vlq_u(positionCount); !read)
        return std::unexpected(std::move(read.error()));
    if (positionCount > ds.size() / (sizeof(int) * 2))
        return std::unexpected(StarException("Falling blocks checkpoint is malformed"));
    List<Vec2I> positions;
    positions.reserve(static_cast<std::size_t>(positionCount));
    for (std::uint64_t i = 0; i < positionCount; ++i) {
        Vec2I position;
        if (auto read = ds.read(position); !read)
            return std::unexpected(std::move(read.error()));
        positions.push_back(position);
    }
    std::uint64_t cursor = 0;
    if (auto read = ds.read_vlq_u(cursor); !read)
        return std::unexpected(std::move(read.error()));
    if (cursor > positions.size())
        return std::unexpected(StarException("Falling blocks checkpoint cursor is invalid"));
    bool hasPreference = false;
    if (auto read = ds.read(hasPreference); !read)
        return std::unexpected(std::move(read.error()));
    std::optional<bool> preferLeft;
    if (hasPreference) {
        bool value = false;
        if (auto read = ds.read(value); !read)
            return std::unexpected(std::move(read.error()));
        preferLeft = value;
    }
    auto ended = ds.at_end();
    if (!ended)
        return std::unexpected(std::move(ended.error()));
    if (!*ended)
        return std::unexpected(StarException("Falling blocks checkpoint has trailing bytes"));
    random_.restore_state(randomState);
    pending_ = std::move(pending);
    nextWave_ = std::move(nextWave);
    positions_ = std::move(positions);
    cursor_ = static_cast<std::size_t>(cursor);
    preferLeft_ = preferLeft;
    return {};
}

}  // namespace Star
