#include <gtest/gtest.h>
#include <synthanim/dynamics.h>
#include <synthanim/rollout.h>
#include <synthanim/sampler.h>
#include <synthanim/valuenet.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>

using namespace synthanim;

namespace
{
    std::atomic<long> g_allocations{ 0 };

    void* countedAlloc(std::size_t size)
    {
        ++g_allocations;
        if (void* p = std::malloc(size ? size : 1))
            return p;
        throw std::bad_alloc();
    }

    void* countedAlignedAlloc(std::size_t size, std::align_val_t align)
    {
        ++g_allocations;
        std::size_t const alignment = std::size_t(align);
        void* raw = std::malloc(size + alignment + sizeof(void*));
        if (!raw)
            throw std::bad_alloc();
        std::uintptr_t const first =
            reinterpret_cast<std::uintptr_t>(raw) + sizeof(void*);
        std::uintptr_t const aligned =
            (first + alignment - 1) & ~std::uintptr_t(alignment - 1);
        reinterpret_cast<void**>(aligned)[-1] = raw;
        return reinterpret_cast<void*>(aligned);
    }

    void alignedFree(void* p)
    {
        if (p)
            std::free(static_cast<void**>(p)[-1]);
    }
} // namespace

void* operator new(std::size_t size)
{
    return countedAlloc(size);
}

void* operator new[](std::size_t size)
{
    return countedAlloc(size);
}

void* operator new(std::size_t size, std::align_val_t align)
{
    return countedAlignedAlloc(size, align);
}

void* operator new[](std::size_t size, std::align_val_t align)
{
    return countedAlignedAlloc(size, align);
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::align_val_t) noexcept
{
    alignedFree(p);
}

void operator delete[](void* p, std::align_val_t) noexcept
{
    alignedFree(p);
}

void operator delete(void* p, std::size_t, std::align_val_t) noexcept
{
    alignedFree(p);
}

void operator delete[](void* p, std::size_t, std::align_val_t) noexcept
{
    alignedFree(p);
}

void* operator new(std::size_t size, std::nothrow_t const&) noexcept
{
    try
    {
        return countedAlloc(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

void* operator new[](std::size_t size, std::nothrow_t const&) noexcept
{
    try
    {
        return countedAlloc(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

void* operator new(
    std::size_t size, std::align_val_t align, std::nothrow_t const&) noexcept
{
    try
    {
        return countedAlignedAlloc(size, align);
    }
    catch (...)
    {
        return nullptr;
    }
}

void* operator new[](
    std::size_t size, std::align_val_t align, std::nothrow_t const&) noexcept
{
    try
    {
        return countedAlignedAlloc(size, align);
    }
    catch (...)
    {
        return nullptr;
    }
}

void operator delete(void* p, std::nothrow_t const&) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::nothrow_t const&) noexcept
{
    std::free(p);
}

void operator delete(
    void* p, std::align_val_t, std::nothrow_t const&) noexcept
{
    alignedFree(p);
}

void operator delete[](
    void* p, std::align_val_t, std::nothrow_t const&) noexcept
{
    alignedFree(p);
}

TEST(SynthanimAllocation, alignedNewIsCounted)
{
    struct alignas(64) Wide
    {
        double value;
    };

    long const before = g_allocations.load();
    Wide* volatile wide = new Wide{ 1.0 };
    EXPECT_EQ(0u, reinterpret_cast<std::uintptr_t>(wide) % 64);
    delete wide;
    EXPECT_EQ(1, g_allocations.load() - before);
}

TEST(SynthanimAllocation, stepDoesNotAllocate)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    Controls const controls = restControls(model);
    State state = restState(model, terrain);
    StepInfo info;

    long const before = g_allocations.load();
    for (int i = 0; i < 1000; ++i)
        state = step(model, terrain, state, controls, 0.001, &info);
    EXPECT_EQ(0, g_allocations.load() - before);
}

TEST(SynthanimAllocation, saturatingStepOnBoxesDoesNotAllocate)
{
    Model model = makeHumanBiped();
    for (int j = 0; j < model.jointCount; ++j)
        model.joints[j].strength *= 0.1;
    Terrain terrain = flatTerrain();
    terrain.boxCount = 2;
    terrain.boxes[0] = { { 0.1, -1.0 }, { 1.0, 0.02 } };
    terrain.boxes[1] = { { -1.0, -1.0 }, { -0.05, 0.01 } };
    State state = restState(model, terrain);
    StepInfo info;

    int saturatedSteps = 0;
    long const before = g_allocations.load();
    for (int i = 0; i < 2000; ++i)
    {
        Controls controls = restControls(model);
        double const swing = (i / 200) % 2 == 0 ? 1.0 : -1.0;
        for (int j = 0; j < model.jointCount; ++j)
            controls.target[j] += swing;
        state = step(model, terrain, state, controls, 0.001, &info);
        saturatedSteps += info.saturated[0] ? 1 : 0;
    }
    EXPECT_EQ(0, g_allocations.load() - before);
    EXPECT_GT(saturatedSteps, 0);
}

TEST(SynthanimAllocation, rolloutDoesNotAllocateAfterSetup)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State const start = restState(model, terrain);
    Goal const goal = { centerOfMass(model, start).y, 1, 0.3, 0.0 };
    CostWeights weights;
    weights.footGoal = 200.0;
    SamplerConfig const config;
    ProposalContext const context = { &model,
        &start,
        &goal,
        &config,
        0.0,
        nullptr };
    ControlSpline const spline = restProposal(context);
    Workspace workspace;
    workspace.states.resize(801);

    long const before = g_allocations.load();
    rollout({ &model,
                &terrain,
                start,
                &spline,
                800,
                0.001,
                &goal,
                &weights,
                nullptr },
        workspace);
    EXPECT_EQ(0, g_allocations.load() - before);
}

TEST(SynthanimAllocation, valueNetDoesNotAllocateAfterLoad)
{
    ValueNet net;
    ASSERT_TRUE(net.load("src/synthanim/test/data/valuenet_parity.net"));
    std::vector<float> row(
        1 + 2 * net.dofs() + 2 * net.contacts() + 1, 0.0f);

    long const before = g_allocations.load();
    double const value = net.evaluateRow(row.data(), 0.5f);
    EXPECT_EQ(0, g_allocations.load() - before);
    EXPECT_TRUE(value >= 0.0 && value <= 1.0);
}
