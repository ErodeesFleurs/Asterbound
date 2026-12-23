export module star.render_graph;

import std;

export namespace Star {

// A resource names a single version. Import the old version and write a
// different resource for an in-place backend operation. Handles are local to
// one graph; the graph must outlive their use. Names are copied on insertion.
class RenderGraph {
    template <class Tag>
    class Handle {
    public:
        Handle() = default;
        bool operator==(Handle const&) const = default;
    private:
        friend class RenderGraph;
        Handle(std::uintptr_t owner, unsigned index) : owner_(owner), index_(index) {}
        std::uintptr_t owner_{};
        unsigned index_{};
    };
    struct PassTag;
    struct ResourceTag;
    using Mask = std::uint64_t;
public:
    using Pass = Handle<PassTag>;
    using Resource = Handle<ResourceTag>;
    static constexpr unsigned MAX_PASSES = 64;
    static constexpr unsigned MAX_RESOURCES = 64;
    static constexpr unsigned MAX_NAME = 63;

    RenderGraph() = default;
    RenderGraph(RenderGraph const&) = delete;
    RenderGraph& operator=(RenderGraph const&) = delete;

    // Inclusive positions in order(); outputs stay live through position
    // order().size(). Imported resources never occupy a transient slot.
    struct Lifetime {
        unsigned first;
        unsigned last;
        std::optional<unsigned> slot;
    };

    class Plan {
    public:
        std::span<Pass const> order() const noexcept {
            return {order_.data(), count_};
        }
        unsigned slot_count() const noexcept {
            return slots_;
        }
        std::optional<Lifetime> lifetime(Resource r) const noexcept {
            if (r.owner_ != owner_ || !(active_ & bit_(r.index_)))
                return {};
            return lifetimes_[r.index_];
        }
    private:
        friend class RenderGraph;
        std::uintptr_t owner_{};
        std::array<Pass, MAX_PASSES> order_;
        std::array<Lifetime, MAX_RESOURCES> lifetimes_{};
        Mask active_{};
        unsigned count_{};
        unsigned slots_{};
    };

    Resource resource(std::string_view name, bool imported = false, unsigned descriptor = 0) {
        if (!insert_(resources_, resourceCount_, name))
            return {};
        auto const i = resourceCount_++;
        resources_[i].imported = imported;
        resources_[i].descriptor = descriptor;
        return {owner_(), i};
    }

    Pass pass(std::string_view name, bool sideEffect = false) {
        if (!insert_(passes_, passCount_, name))
            return {};
        auto const i = passCount_++;
        if (sideEffect)
            roots_ |= bit_(i);
        return {owner_(), i};
    }

    void read(Pass p, Resource r) {
        if (valid_(p) && valid_(r))
            add_(resources_[r.index_].readers, p.index_);
    }

    void write(Pass p, Resource r) {
        if (!valid_(p) || !valid_(r))
            return;
        auto& resource = resources_[r.index_];
        if (resource.imported)
            fail_("Cannot write an imported resource");
        else if (resource.writer)
            fail_("Multiple resource writes");
        else {
            resource.writer = bit_(p.index_);
            passes_[p.index_].writes |= bit_(r.index_);
        }
    }

    void after(Pass p, Pass earlier) {
        if (valid_(p) && valid_(earlier))
            add_(passes_[p.index_].dependencies, earlier.index_);
    }

    void output(Resource r) {
        if (valid_(r))
            add_(outputs_, r.index_);
    }

    // Validate even unreachable branches. Only errors and the explicit DOT
    // dump build strings; successful compilation uses fixed storage throughout.
    std::expected<Plan, std::string> compile() const {
        if (!error_.empty())
            return std::unexpected(std::string(error_));
        std::array<Mask, MAX_PASSES> dependencies;
        for (unsigned i = 0; i < passCount_; ++i)
            dependencies[i] = passes_[i].dependencies;
        auto live = roots_;
        for (unsigned i = 0; i < resourceCount_; ++i) {
            auto const& r = resources_[i];
            if (!r.imported && !r.writer)
                return std::unexpected("Missing writer: " + std::string(r.name()));
            if (outputs_ & bit_(i))
                live |= r.writer;
            for (auto readers = r.readers; readers; readers &= readers - 1)
                dependencies[first_(readers)] |= r.writer;
        }

        // Pick the earliest declared ready pass. Walk the resulting order
        // backwards once to retain the full dependency closure of the roots.
        std::array<unsigned, MAX_PASSES> sorted;
        Mask done = 0;
        for (unsigned n = 0; n < passCount_; ++n) {
            unsigned i = 0;
            while (i < passCount_ && ((done & bit_(i)) || (dependencies[i] & ~done)))
                ++i;
            if (i == passCount_)
                return std::unexpected("Render graph cycle blocks: " +
                                       std::string(passes_[first_(~done)].name()));
            sorted[n] = i;
            done |= bit_(i);
        }
        for (auto n = passCount_; n > 0; --n) {
            auto const i = sorted[n - 1];
            if (live & bit_(i))
                live |= dependencies[i];
        }

        std::expected<Plan, std::string> result(std::in_place);
        auto& plan = *result;
        plan.owner_ = owner_();
        std::array<unsigned, MAX_PASSES> position;
        for (unsigned n = 0; n < passCount_; ++n) {
            auto const i = sorted[n];
            if (live & bit_(i)) {
                position[i] = plan.count_;
                plan.order_[plan.count_++] = Pass(owner_(), i);
            }
        }
        for (unsigned i = 0; i < resourceCount_; ++i) {
            auto const& r = resources_[i];
            auto users = (r.writer | r.readers) & live;
            bool const output = outputs_ & bit_(i);
            if (!users && !output)
                continue;
            plan.active_ |= bit_(i);
            auto& life = plan.lifetimes_[i];
            life.first = r.imported ? 0 : position[first_(r.writer)];
            life.last = output ? plan.count_ : life.first;
            for (; users; users &= users - 1)
                life.last = std::max(life.last, position[first_(users)]);
        }

        // Linear scan in execution order, not resource declaration order.
        struct Slot {
            unsigned descriptor;
            unsigned last;
        };
        std::array<Slot, MAX_RESOURCES> slots;
        for (auto p : plan.order()) {
            for (auto writes = passes_[p.index_].writes; writes; writes &= writes - 1) {
                auto const i = first_(writes);
                auto& life = plan.lifetimes_[i];
                auto const descriptor = resources_[i].descriptor;
                unsigned s = 0;
                while (s < plan.slots_ &&
                       (slots[s].descriptor != descriptor || slots[s].last >= life.first))
                    ++s;
                if (s == plan.slots_)
                    ++plan.slots_;
                slots[s] = {descriptor, life.last};
                life.slot = s;
            }
        }
        if (std::getenv("ASTERBOUND_DUMP_RENDER_GRAPH"))
            std::cerr << dot();
        return result;
    }

    // Dump declarations, including dead or cyclic branches, without compiling.
    std::string dot() const {
        std::string text = "digraph RenderGraph {\n  rankdir=LR;\n";
        auto node = [&](std::string id, std::string_view name, std::string_view style, bool root) {
            text += "  " + id + " [label=\"";
            for (char c : name) {
                if (c == '\\' || c == '"')
                    text += '\\';
                text += c;
            }
            text += "\" ";
            text += style;
            if (root)
                text += " peripheries=2";
            text += "];\n";
        };
        auto passId = [](unsigned i) { return "p" + std::to_string(i); };
        for (unsigned i = 0; i < passCount_; ++i) {
            auto const& p = passes_[i];
            node(passId(i), p.name(), "shape=box", roots_ & bit_(i));
            for (auto d = p.dependencies; d; d &= d - 1)
                text += "  " + passId(first_(d)) + " -> " + passId(i) + " [style=dashed];\n";
        }
        for (unsigned i = 0; i < resourceCount_; ++i) {
            auto const& r = resources_[i];
            auto const id = "r" + std::to_string(i);
            node(id, r.name(), r.imported ? "shape=diamond" : "shape=ellipse", outputs_ & bit_(i));
            if (r.writer)
                text += "  " + passId(first_(r.writer)) + " -> " + id + ";\n";
            for (auto readers = r.readers; readers; readers &= readers - 1)
                text += "  " + id + " -> " + passId(first_(readers)) + ";\n";
        }
        return text + "}\n";
    }
private:
    struct Named {
        std::array<char, MAX_NAME> bytes;
        unsigned length;
        std::string_view name() const {
            return {bytes.data(), length};
        }
    };
    struct PassInfo : Named {
        Mask dependencies{};
        Mask writes{};
    };
    struct ResourceInfo : Named {
        Mask writer{};
        Mask readers{};
        unsigned descriptor;
        bool imported;
    };

    static Mask bit_(unsigned i) {
        return Mask{1} << i;
    }
    static unsigned first_(Mask mask) {
        return std::countr_zero(mask);
    }
    std::uintptr_t owner_() const {
        return reinterpret_cast<std::uintptr_t>(this);
    }

    void fail_(std::string_view error) {
        if (error_.empty())
            error_ = error;
    }
    bool valid_(auto handle) {
        if (handle.owner_ == owner_())
            return true;
        fail_("Invalid render graph handle");
        return false;
    }
    void add_(Mask& mask, unsigned i) {
        if (mask & bit_(i))
            fail_("Duplicate render graph declaration");
        mask |= bit_(i);
    }
    bool insert_(auto& entries, unsigned count, std::string_view name) {
        if (count == entries.size())
            fail_("Render graph capacity exceeded");
        else if (name.empty() || name.size() > MAX_NAME ||
                 std::ranges::any_of(name, [](unsigned char c) { return c < 32; }))
            fail_("Invalid render graph name");
        else {
            for (unsigned i = 0; i < count; ++i) {
                if (entries[i].name() == name) {
                    fail_("Duplicate render graph name");
                    return false;
                }
            }
            std::ranges::copy(name, entries[count].bytes.begin());
            entries[count].length = static_cast<unsigned>(name.size());
            return true;
        }
        return false;
    }

    std::array<PassInfo, MAX_PASSES> passes_;
    std::array<ResourceInfo, MAX_RESOURCES> resources_;
    unsigned passCount_{};
    unsigned resourceCount_{};
    Mask roots_{};
    Mask outputs_{};
    std::string_view error_;
};

}  // namespace Star
