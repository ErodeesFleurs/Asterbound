#include <benchmark/benchmark.h>

import std;
import star.format;
import star.rect;
import star.spatial_hash_2d;

namespace {

using Index = Star::SpatialHash2D<int, float, int>;
using Rect = Index::Rect;
constexpr int COUNT = 256;
constexpr int PROBES = 64;

Rect bounds(int id, float offset) {
    float x = static_cast<float>((id % 32 - 16) * 32) + offset;
    float y = static_cast<float>((id / 32 - 4) * 32) + 3.5f;
    return {x, y, x + 3.0f, y + 4.0f};
}

bool populate(benchmark::State& state, Index& index) {
    for (int id = 0; id != COUNT; ++id) {
        std::array rects{bounds(id, 2.5f)};
        auto inserted = index.set(id, rects, id);
        if (!inserted) {
            state.SkipWithError(inserted.error().what());
            return false;
        }
    }
    return true;
}

void movement(benchmark::State& state, float displacement) {
    Index index(std::integral_constant<int, 16>{});
    if (!populate(state, index))
        return;
    std::array<std::array<Rect, 1>, COUNT> original, moved;
    for (int id = 0; id != COUNT; ++id) {
        original[id] = {bounds(id, 2.5f)};
        moved[id] = {bounds(id, 2.5f + displacement)};
    }
    bool forward = false;
    for (auto _ : state) {
        (void)_;
        forward = !forward;
        auto const& positions = forward ? moved : original;
        for (int id = 0; id != COUNT; ++id) {
            auto changed = index.set(id, positions[id]);
            if (!changed) {
                state.SkipWithError(changed.error().what());
                return;
            }
        }
        benchmark::ClobberMemory();
    }
    auto const& positions = forward ? moved : original;
    for (int id = 0; id != COUNT; ++id) {
        auto found = index.query_values(positions[id]);
        if (!found || found->size() != 1 || found->front() != id) {
            state.SkipWithError("movement did not preserve query membership");
            return;
        }
    }
    state.SetItemsProcessed(state.iterations() * COUNT);
}

enum class Shape { Point, Boundary, Local, Sparse, Broad, Split };

void query(benchmark::State& state, Shape shape) {
    Index index(std::integral_constant<int, 16>{});
    if (!populate(state, index))
        return;
    std::array<std::array<Rect, 2>, PROBES> regions;
    for (int i = 0; i != PROBES; ++i) {
        int id = (i * 73) % COUNT;
        auto r = bounds(id, 2.5f);
        float x = r.x_min(), y = r.y_min();
        if (shape == Shape::Boundary) {
            // Store boxes ending exactly on a sector boundary; query their closed right edge.
            r = {x, y, x + 13.5f, y + 4.0f};
            auto updated = index.set(id, std::array{r});
            if (!updated) {
                state.SkipWithError(updated.error().what());
                return;
            }
        }
        switch (shape) {
            case Shape::Point:
                regions[i][0] = {x + 1, y + 1, x + 1, y + 1};
                break;
            case Shape::Boundary:
                regions[i][0] = {r.x_max(), y + 1, r.x_max(), y + 1};
                break;
            case Shape::Local:
                regions[i][0] = {x - 2, y - 2, x + 4, y + 5};
                break;
            case Shape::Sparse:
                regions[i][0] = {x + 2048, y, x + 3072, y + 512};
                break;
            case Shape::Broad:
                regions[i][0] = {x - 512, y - 128, x + 512, y + 128};
                break;
            case Shape::Split:
                regions[i][0] = r;
                break;
        }
        regions[i][1] = bounds((id + 17) % COUNT, 2.5f);
    }
    auto width = shape == Shape::Split ? 2u : 1u;
    std::uint64_t expectedHits = 0, expectedSum = 0;
    for (auto const& region : regions) {
        for (auto const& [key, entry] : index.entries()) {
            for (auto const& area : std::span(region).first(width)) {
                if (entry.rects.front().intersects(area)) {
                    ++expectedHits;
                    expectedSum += key;
                    break;
                }
            }
        }
    }
    std::uint64_t hits = 0, sum = 0;
    for (auto _ : state) {
        (void)_;
        hits = sum = 0;
        for (auto const& region : regions) {
            auto found = index.for_each(std::span(region).first(width),
                                        [&](int value) -> std::expected<void, Star::StarException> {
                                            ++hits;
                                            sum += value;
                                            return {};
                                        });
            if (!found) {
                state.SkipWithError(found.error().what());
                return;
            }
        }
        benchmark::DoNotOptimize(hits);
        benchmark::DoNotOptimize(sum);
    }
    state.counters["hits_per_batch"] = static_cast<double>(hits);
    if (expectedHits != hits || expectedSum != sum)
        state.SkipWithError("query differs from inclusive brute-force membership");
    state.SetItemsProcessed(state.iterations() * PROBES);
}

// Stable leaf indices. A move within the padded proxy changes only the exact
// box. On escape, detach and recycle the old parent during reinsertion.
struct BoxTree {
    struct Node {
        Rect box;
        int left = -1, right = -1, id = -1;
        int parent = -1;
    };
    std::vector<Node> nodes;
    int root = -1;

    std::vector<int> leaves;
    std::vector<Rect> exact;

    int insert(int parent, int leaf, int reuse = -1) {
        if (parent < 0)
            return leaf;
        auto box = nodes[parent].box;
        box.combine(nodes[leaf].box);
        if (nodes[parent].id >= 0) {
            if (reuse < 0) {
                reuse = static_cast<int>(nodes.size());
                nodes.emplace_back();
            }
            nodes[reuse] = {box, parent, leaf, -1, nodes[parent].parent};
            nodes[parent].parent = nodes[leaf].parent = reuse;
            return reuse;
        }
        auto growth = [&](int child) {
            auto expanded = nodes[child].box;
            expanded.combine(nodes[leaf].box);
            return expanded.width() + expanded.height() - nodes[child].box.width() -
                   nodes[child].box.height();
        };
        int left = nodes[parent].left, right = nodes[parent].right;
        nodes[parent].box = box;
        if (growth(left) < growth(right))
            nodes[parent].left = insert(left, leaf, reuse);
        else
            nodes[parent].right = insert(right, leaf, reuse);
        return parent;
    }

    void add(int id, Rect box, float margin) {
        if (std::size_t(id) >= leaves.size()) {
            leaves.resize(id + 1);
            exact.resize(id + 1);
        }
        int leaf = static_cast<int>(nodes.size());
        leaves[id] = leaf;
        exact[id] = box;
        nodes.push_back({box.padded(margin), -1, -1, id});
        root = insert(root, leaf);
    }

    bool move(int id, Rect box) {
        exact[id] = box;
        int leaf = leaves[id];
        if (nodes[leaf].box.contains(box))
            return false;
        nodes[leaf].box = box.padded(2.0f);
        int parent = nodes[leaf].parent;
        if (parent < 0)
            return true;
        int sibling = nodes[parent].left == leaf ? nodes[parent].right : nodes[parent].left;
        int grand = nodes[parent].parent;
        nodes[sibling].parent = grand;
        if (grand < 0)
            root = sibling;
        else {
            auto& g = nodes[grand];
            (g.left == parent ? g.left : g.right) = sibling;
        }
        for (int n = grand; n >= 0; n = nodes[n].parent) {
            auto& node = nodes[n];
            auto updated = nodes[node.left].box;
            updated.combine(nodes[node.right].box);
            if (node.box == updated)
                break;
            node.box = updated;
        }
        root = insert(root, leaf, parent);
        return true;
    }

    void visit(int n, Rect const& area, auto& hit) const {
        auto const& node = nodes[n];
        if (!node.box.intersects(area))
            return;
        if (node.id >= 0) {
            if (exact[node.id].intersects(area))
                hit(node.id);
            return;
        }
        visit(node.left, area, hit);
        visit(node.right, area, hit);
    }
};

enum class Strategy { Hash, Grid, Tree };

template <Strategy strategy>
void neighborhood(benchmark::State& state) {
    Index fine(std::integral_constant<int, 16>{});
    Index coarse(std::integral_constant<int, 128>{});
    BoxTree tree;
    std::array<Rect, COUNT> boxes;
    for (int i = 0; i < COUNT; ++i) {
        int id = i * 73 % COUNT;
        bool large = id % 11 == 0;
        auto box = bounds(id, 2.5f).padded(large ? 36.0f : 0.0f);
        boxes[id] = box;
        if constexpr (strategy == Strategy::Tree) {
            tree.add(id, box, 0);
        } else {
            auto& index = strategy == Strategy::Grid && large ? coarse : fine;
            if (auto result = index.set(id, std::array{box}, id); !result)
                return state.SkipWithError(result.error().what());
        }
    }
    std::array<Rect, PROBES> probes;
    for (int i = 0; i < PROBES; ++i)
        probes[i] = bounds(i * 73 % COUNT, 2.5f).padded(static_cast<float>(state.range(0)));
    auto scan = [&](Rect const& area, auto& hit) {
        if constexpr (strategy == Strategy::Tree) {
            tree.visit(tree.root, area, hit);
            return true;
        } else {
            auto scanLevel = [&](Index const& index) {
                return bool(index.for_each(std::array{area}, hit));
            };
            return scanLevel(fine) && (strategy != Strategy::Grid || scanLevel(coarse));
        }
    };
    for (auto const& probe : probes) {
        std::array<int, COUNT> seen{};
        auto record = [&](int id) { ++seen[id]; };
        if (!scan(probe, record))
            return state.SkipWithError("spatial query failed");
        for (int id = 0; id < COUNT; ++id)
            if (seen[id] != int(boxes[id].intersects(probe)))
                return state.SkipWithError("incorrect neighborhood membership");
    }
    for (auto _ : state) {
        (void)_;
        unsigned sum = 0;
        auto add = [&](int id) { sum += id + 1; };
        for (auto const& probe : probes)
            if (!scan(probe, add))
                return state.SkipWithError("spatial query failed");
        benchmark::DoNotOptimize(sum);
    }
    state.SetItemsProcessed(state.iterations() * PROBES);
}

}  // namespace

void benchmark_spatial_trace(benchmark::State& state, std::span<Rect const> trace, int count,
                             bool hybrid) {
    Index hash(std::integral_constant<int, 16>{});
    BoxTree tree;
    std::vector<std::reference_wrapper<Index::Entry const>> entries;
    entries.reserve(count);
    for (int id = 0; id < count; ++id) {
        if (auto added = hash.set(id, std::array{trace[id]}, id); !added)
            return state.SkipWithError(added.error().what());
        entries.emplace_back(hash.entries().find(id)->second);
        if (hybrid)
            tree.add(id, trace[id], 2);
    }
    auto before = [&](int a, int b) {
        return std::less<>{}(std::addressof(entries[a].get()), std::addressof(entries[b].get()));
    };
    std::vector<int> hits, expected;
    hits.reserve(count);
    expected.reserve(count);
    auto collect = [&](int id) { hits.push_back(id); };
    int frames = static_cast<int>(trace.size() / count) - 1;
    auto queries = state.range(0) * PROBES;
    std::int64_t reinserts = 0, wide = 0;
    auto replay = [&](bool validate) {
        // Return along the recorded path; no artificial teleport between samples.
        for (int step = 1; step <= frames * 2; ++step) {
            int frame = step <= frames ? step : frames * 2 - step;
            auto boxes = trace.subspan(frame * count, count);
            for (int id = 0; id < count; ++id) {
                if (!hash.set(id, std::array{boxes[id]}))
                    return false;
                if (hybrid)
                    reinserts += tree.move(id, boxes[id]);
            }
            for (int q = 0; q < queries; ++q) {
                auto area = boxes[(q * 73 + step) % count].padded(q % 8 ? 2.0f : 48.0f);
                // Include partial intersections, not just whole-population scans.
                if (q % 16 == 0)
                    area = area.translated({48.0f, 0.0f});
                hits.clear();
                // Keep local probes on the hash; broad probes avoid duplicated
                // bucket hits, but must restore the hash's observable order.
                if (hybrid && (area.width() >= 64 || area.height() >= 64)) {
                    ++wide;
                    tree.visit(tree.root, area, collect);
                    std::sort(hits.begin(), hits.end(), before);
                } else if (!hash.for_each(std::array{area}, collect))
                    return false;
                if (validate) {
                    expected.clear();
                    for (int id = 0; id < count; ++id)
                        if (boxes[id].intersects(area))
                            expected.push_back(id);
                    std::sort(expected.begin(), expected.end(), before);
                    if (hits != expected)
                        return false;
                }
                benchmark::DoNotOptimize(hits.data());
                benchmark::ClobberMemory();
            }
        }
        return true;
    };
    if (!replay(true) ||
        (hybrid && (!reinserts || (queries && (!wide || wide == queries * frames * 2)))))
        return state.SkipWithError("Invalid motion, dispatch or ordered spatial membership");
    reinserts = wide = 0;
    for (auto _ : state) {
        (void)_;
        if (!replay(false))
            return state.SkipWithError("Spatial replay failed");
    }
    double ticks = static_cast<double>(state.iterations() * frames * 2);
    state.counters["reinserts/tick"] = reinserts / ticks;
    state.counters["treeQueries/tick"] = wide / ticks;
    state.SetItemsProcessed(state.iterations() * frames * 2);
}

void register_spatial_hash_benchmarks() {
    benchmark::RegisterBenchmark("Neighborhood/Hash", neighborhood<Strategy::Hash>)
        ->Arg(8)
        ->Arg(96);
    benchmark::RegisterBenchmark("Neighborhood/Grid", neighborhood<Strategy::Grid>)
        ->Arg(8)
        ->Arg(96);
    benchmark::RegisterBenchmark("Neighborhood/Tree", neighborhood<Strategy::Tree>)
        ->Arg(8)
        ->Arg(96);
    benchmark::RegisterBenchmark("SpatialHash/Move/SameSector",
                                 [](benchmark::State& s) { movement(s, 1); });
    benchmark::RegisterBenchmark("SpatialHash/Move/CrossSector",
                                 [](benchmark::State& s) { movement(s, 16); });
    for (auto [shape, name] : {std::pair{Shape::Point, "SpatialHash/Query/Point"},
                               std::pair{Shape::Boundary, "SpatialHash/Query/ExactEdge"},
                               std::pair{Shape::Local, "SpatialHash/Query/Local"},
                               std::pair{Shape::Sparse, "SpatialHash/Query/Sparse"},
                               std::pair{Shape::Broad, "SpatialHash/Query/Broad"},
                               std::pair{Shape::Split, "SpatialHash/Query/Split"}})
        benchmark::RegisterBenchmark(name, [shape](benchmark::State& s) { query(s, shape); });
}
