import std;
import star.render_graph;

#include "gtest/gtest.h"

using namespace Star;

TEST(RenderGraphTest, RootsRetainDependenciesInStableOrder) {
    RenderGraph graph;
    auto present = graph.pass("present", true);
    auto draw = graph.pass("draw");
    auto capture = graph.pass("capture", true);
    auto setup = graph.pass("setup");
    auto background = graph.pass("background");
    auto unused = graph.pass("unused");
    auto color = graph.resource("color");
    auto sky = graph.resource("sky");
    auto dead = graph.resource("dead");
    graph.read(present, color);
    graph.read(unused, color);
    graph.write(unused, dead);
    graph.write(draw, color);
    graph.after(draw, setup);
    graph.write(background, sky);
    graph.output(sky);

    auto const plan = graph.compile();
    ASSERT_TRUE(plan) << plan.error();
    EXPECT_TRUE(
        std::ranges::equal(plan->order(), std::array{capture, setup, draw, present, background}));
    EXPECT_FALSE(plan->lifetime(dead));
    ASSERT_TRUE(plan->lifetime(color));
    EXPECT_EQ(plan->lifetime(color)->last, 3u);
    EXPECT_EQ(plan->slot_count(), 1u);
}

TEST(RenderGraphTest, SlotsRespectDescriptorOverlapAndExport) {
    RenderGraph graph;
    auto source = graph.resource("source", true);
    auto result = graph.resource("result", false, 7);
    auto a = graph.resource("a", false, 7);
    auto b = graph.resource("b", false, 7);
    auto c = graph.resource("c", false, 8);
    auto d = graph.resource("d", false, 7);
    auto first = graph.pass("first");
    auto second = graph.pass("second");
    auto third = graph.pass("third");
    auto last = graph.pass("last", true);
    graph.read(first, source);
    graph.write(first, a);
    graph.read(second, a);
    graph.write(second, b);
    graph.read(third, b);
    graph.write(third, result);
    graph.output(result);
    graph.write(last, c);
    graph.write(last, d);

    auto plan = graph.compile();
    ASSERT_TRUE(plan) << plan.error();
    for (auto resource : {source, result, a, b, c, d})
        ASSERT_TRUE(plan->lifetime(resource));
    EXPECT_FALSE(plan->lifetime(source)->slot);
    EXPECT_EQ(plan->lifetime(a)->first, 0u);
    EXPECT_EQ(plan->lifetime(a)->last, 1u);
    EXPECT_NE(plan->lifetime(a)->slot, plan->lifetime(b)->slot);
    EXPECT_EQ(plan->lifetime(result)->slot, plan->lifetime(a)->slot);
    EXPECT_EQ(plan->lifetime(result)->last, plan->order().size());
    EXPECT_EQ(plan->lifetime(d)->slot, plan->lifetime(b)->slot);
    EXPECT_NE(plan->lifetime(c)->slot, plan->lifetime(d)->slot);
    EXPECT_EQ(plan->slot_count(), 3u);
}

TEST(RenderGraphTest, EmptyAndImportedOutputNeedNoPasses) {
    RenderGraph graph;
    auto source = graph.resource("image", true);
    auto unused = graph.pass("unused");
    graph.read(unused, source);
    auto before = graph.compile();
    ASSERT_TRUE(before);
    EXPECT_TRUE(before->order().empty());
    EXPECT_FALSE(before->lifetime(source));
    graph.output(source);
    auto after = graph.compile();
    ASSERT_TRUE(after);
    EXPECT_TRUE(after->order().empty());
    ASSERT_TRUE(after->lifetime(source));
    EXPECT_FALSE(after->lifetime(source)->slot);
    EXPECT_FALSE(before->lifetime(source));
}

TEST(RenderGraphTest, ValidatesDeadBranchesAndMixedCycles) {
    RenderGraph graph;
    auto a = graph.pass("a");
    auto b = graph.pass("b");
    auto r = graph.resource("scene");
    graph.read(b, r);
    auto missing = graph.compile();
    ASSERT_FALSE(missing);
    EXPECT_TRUE(missing.error().contains("scene"));
    graph.write(a, r);
    ASSERT_TRUE(graph.compile());
    graph.after(a, b);
    auto cycle = graph.compile();
    ASSERT_FALSE(cycle);
    EXPECT_TRUE(cycle.error().contains("cycle"));
    EXPECT_TRUE(graph.dot().contains("p1 -> p0 [style=dashed]"));
}

TEST(RenderGraphTest, RejectsInvalidDeclarations) {
    auto rejects = [](auto declare) {
        RenderGraph graph;
        auto p = graph.pass("pass");
        auto r = graph.resource("resource", true);
        declare(graph, p, r);
        return !graph.compile();
    };
    RenderGraph other;
    auto foreignPass = other.pass("pass");
    auto foreignResource = other.resource("resource", true);
    EXPECT_TRUE(rejects([&](auto& g, auto, auto r) { g.read(foreignPass, r); }));
    EXPECT_TRUE(rejects([&](auto& g, auto p, auto) { g.read(p, foreignResource); }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto) { g.after(p, {}); }));
    EXPECT_TRUE(rejects([](auto& g, auto, auto) { g.output({}); }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto r) { g.write(p, r); }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto) { g.after(p, p); }));
    EXPECT_TRUE(rejects([](auto& g, auto, auto) { g.pass("pass"); }));
    EXPECT_TRUE(rejects([](auto& g, auto, auto) { g.resource("resource", true); }));
    EXPECT_TRUE(rejects([](auto& g, auto, auto) { g.pass(""); }));
    EXPECT_TRUE(
        rejects([](auto& g, auto, auto) { g.pass(std::string(RenderGraph::MAX_NAME + 1, 'x')); }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto r) {
        g.read(p, r);
        g.read(p, r);
    }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto) {
        auto r = g.resource("transient");
        g.write(p, r);
        g.write(g.pass("second"), r);
    }));
    EXPECT_TRUE(rejects([](auto& g, auto p, auto) {
        auto r = g.resource("transient");
        g.write(p, r);
        g.read(p, r);
    }));
}

TEST(RenderGraphTest, FullMasksAndOverflow) {
    RenderGraph graph;
    std::array<RenderGraph::Pass, RenderGraph::MAX_PASSES> passes;
    std::array<RenderGraph::Resource, RenderGraph::MAX_RESOURCES> resources;
    for (unsigned i = 0; i < passes.size(); ++i) {
        passes[i] = graph.pass(std::to_string(i));
        resources[i] = graph.resource(std::to_string(i));
        graph.write(passes[i], resources[i]);
        graph.output(resources[i]);
        if (i)
            graph.read(passes[i - 1], resources[i]);
    }
    auto plan = graph.compile();
    ASSERT_TRUE(plan) << plan.error();
    EXPECT_TRUE(std::ranges::equal(plan->order(), passes | std::views::reverse));
    EXPECT_EQ(plan->slot_count(), resources.size());
    graph.resource("overflow", true);
    EXPECT_FALSE(graph.compile());

    RenderGraph sideEffects;
    for (unsigned i = 0; i < passes.size(); ++i)
        sideEffects.pass(std::to_string(i), true);
    sideEffects.pass("overflow", true);
    EXPECT_FALSE(sideEffects.compile());
}

TEST(RenderGraphTest, DotOwnsAndEscapesNames) {
    RenderGraph graph;
    auto p = graph.pass(std::string(RenderGraph::MAX_NAME, 'x'));
    auto r = graph.resource("image \"A\"\\B");
    graph.write(p, r);
    graph.output(r);
    ASSERT_TRUE(graph.compile());
    auto dot = graph.dot();
    EXPECT_TRUE(dot.contains(std::string(RenderGraph::MAX_NAME, 'x')));
    EXPECT_TRUE(dot.contains(R"(image \"A\"\\B)"));
    EXPECT_TRUE(dot.contains("p0 -> r0"));
}
