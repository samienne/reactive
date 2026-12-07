#include <r3/content.h>
#include <r3/driver.h>

#include <bq/signal/arraysignal.h>
#include <bq/signal/input.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace r3;

namespace
{
    class Probe : public Provider
    {
    public:
        explicit Probe(int value, Source<int> bridged = constant(0)) :
            value(value),
            bridged(std::move(bridged))
        {
        }

        void emit(DrawList&, View const&, Time) const override
        {
        }

        int const value;
        Source<int> const bridged;
    };

    struct Counter
    {
        int builds = 0;

        auto factory()
        {
            return [this](int value)
            {
                ++builds;
                return std::make_shared<Probe const>(value);
            };
        }
    };

    std::shared_ptr<Probe const> probe(int value)
    {
        return std::make_shared<Probe const>(value);
    }

    bq::signal::AnySignal<Forward> setup(Content content)
    {
        return forward(
                bq::signal::constant(constant(Camera())),
                std::move(content),
                bq::signal::constant(constant(Environment())));
    }

    class Harness
    {
    public:
        explicit Harness(Content content) :
            driver_(setup(std::move(content)))
        {
        }

        bool step()
        {
            return driver_.update();
        }

        ProviderList providers() const
        {
            return driver_.slot().read(Time(0)).providers;
        }

        std::vector<int> values() const
        {
            std::vector<int> result;
            for (auto const& provider : providers())
            {
                result.push_back(
                        static_cast<Probe const&>(*provider).value);
            }
            return result;
        }

        Driver& driver()
        {
            return driver_;
        }

    private:
        Driver driver_;
    };
} // anonymous namespace

TEST(R3Content, groupFlattensInOrder)
{
    Harness run(group({
                content(probe(1)),
                { content(probe(2)), content(probe(3)) },
                group({ content(probe(4)) }),
                }));

    EXPECT_EQ((std::vector<int>{ 1, 2, 3, 4 }), run.values());
    EXPECT_FALSE(run.step());
}

TEST(R3Content, liftRebuildsOnlyOnANewValue)
{
    Counter counter;
    auto value = bq::signal::makeInput(1);
    Harness run(lift(counter.factory(), value.signal));
    ProviderList const first = run.providers();
    EXPECT_EQ(1, counter.builds);

    value.handle.set(1);
    EXPECT_TRUE(run.step());
    EXPECT_EQ(1, counter.builds);
    EXPECT_EQ(first, run.providers());

    value.handle.set(2);
    EXPECT_TRUE(run.step());
    EXPECT_EQ(2, counter.builds);
    EXPECT_EQ((std::vector<int>{ 2 }), run.values());

    EXPECT_FALSE(run.step());
    EXPECT_EQ(2, counter.builds);
}

TEST(R3Content, firstUpdateAppliesAChange)
{
    auto value = bq::signal::makeInput(1);
    Harness run(lift([](int v) { return probe(v); }, value.signal));

    value.handle.set(2);
    EXPECT_TRUE(run.step());
    EXPECT_EQ((std::vector<int>{ 2 }), run.values());
}

TEST(R3Content, nullProviderIsNoContent)
{
    Harness run(group({
                content(nullptr),
                lift([](int) { return std::shared_ptr<Probe const>(); },
                    bq::signal::constant(1)),
                content(probe(1)),
                }));

    EXPECT_EQ((std::vector<int>{ 1 }), run.values());
}

TEST(R3Content, valueOnlyChangeKeepsEveryProvider)
{
    int builds = 0;
    auto other = bq::signal::makeInput(7);
    auto colour = bq::signal::makeInput(1);
    Harness run(group({
                content(probe(0)),
                lift([](int v) { return probe(v); }, other.signal),
                lift([&builds](Source<int> bridged)
                    {
                        ++builds;
                        return std::make_shared<Probe const>(3, bridged);
                    },
                    source(colour.signal)),
                }));
    ProviderList const before = run.providers();
    auto const& bridged = static_cast<Probe const&>(*before[2]).bridged;
    uint64_t const slotVersion = run.driver().slot().version();
    uint64_t const bridgedVersion = bridged.version();
    EXPECT_EQ(1, bridged.read(Time(0)));

    colour.handle.set(5);
    EXPECT_TRUE(run.step());

    EXPECT_EQ(before, run.providers());
    EXPECT_EQ(1, builds);
    EXPECT_EQ(5, bridged.read(Time(0)));
    EXPECT_LT(bridgedVersion, bridged.version());
    EXPECT_LT(slotVersion, run.driver().slot().version());
}

TEST(R3Content, sourceKeepsItsIdentity)
{
    auto environment = bq::signal::makeInput(Environment());
    Driver driver(forward(
                bq::signal::constant(constant(Camera())),
                content(probe(0)),
                source(environment.signal)));
    Source<Environment> const first =
        driver.slot().read(Time(0)).environment;

    Environment dark;
    dark.background = ase::Vector3f(0.0f, 0.0f, 0.0f);
    environment.handle.set(dark);
    EXPECT_TRUE(driver.update());

    Source<Environment> const second =
        driver.slot().read(Time(0)).environment;
    EXPECT_TRUE(identical(first, second));
    EXPECT_EQ(1u, first.version());
    EXPECT_EQ(0.0f, first.read(Time(0)).background.x());
}

TEST(R3Content, whenOffAndOnShowsTheSameProvider)
{
    Counter counter;
    auto on = bq::signal::makeInput(true);
    Harness run(group({
                content(probe(0)),
                when(on.signal, lift(counter.factory(),
                        bq::signal::constant(1))),
                }));
    ProviderList const shown = run.providers();
    ASSERT_EQ(2u, shown.size());

    on.handle.set(false);
    EXPECT_TRUE(run.step());
    EXPECT_EQ((std::vector<int>{ 0 }), run.values());

    on.handle.set(true);
    EXPECT_TRUE(run.step());
    EXPECT_EQ(shown, run.providers());
    EXPECT_EQ(1, counter.builds);
}

TEST(R3Content, forEachBuildsAndDropsOneItem)
{
    Counter counter;
    auto keys = bq::signal::makeInput(std::vector<int>{ 1, 2 });
    Harness run(group({
                content(probe(0)),
                bq::signal::forEach(keys.signal,
                    [](int key) { return key; },
                    [&counter](bq::signal::AnySignal<int> key)
                    {
                        return lift(counter.factory(), key);
                    }),
                }));
    ProviderList const before = run.providers();
    EXPECT_EQ((std::vector<int>{ 0, 1, 2 }), run.values());
    EXPECT_EQ(2, counter.builds);

    keys.handle.set(std::vector<int>{ 1, 2, 3 });
    EXPECT_TRUE(run.step());
    EXPECT_EQ((std::vector<int>{ 0, 1, 2, 3 }), run.values());
    EXPECT_EQ(3, counter.builds);
    ProviderList const added = run.providers();
    EXPECT_EQ(before[1], added[1]);
    EXPECT_EQ(before[2], added[2]);

    keys.handle.set(std::vector<int>{ 1, 3 });
    EXPECT_TRUE(run.step());
    EXPECT_EQ((std::vector<int>{ 0, 1, 3 }), run.values());
    EXPECT_EQ(3, counter.builds);
    EXPECT_EQ(added[1], run.providers()[1]);
    EXPECT_EQ(added[3], run.providers()[2]);
}

TEST(R3Content, forEachDropsTheLastReference)
{
    Counter counter;
    auto keys = bq::signal::makeInput(std::vector<int>{ 1, 2 });
    Harness run(group(bq::signal::forEach(keys.signal,
                    [](int key) { return key; },
                    [&counter](bq::signal::AnySignal<int> key)
                    {
                        return lift(counter.factory(), key);
                    })));
    std::weak_ptr<Provider const> const second = run.providers()[1];

    keys.handle.set(std::vector<int>{ 1 });
    run.step();

    EXPECT_TRUE(second.expired());
}

TEST(R3Content, forEachReorderBuildsNothing)
{
    Counter counter;
    auto keys = bq::signal::makeInput(std::vector<int>{ 1, 2, 3 });
    Harness run(group(bq::signal::forEach(keys.signal,
                    [](int key) { return key; },
                    [&counter](bq::signal::AnySignal<int> key)
                    {
                        return lift(counter.factory(), key);
                    })));
    ProviderList const before = run.providers();

    keys.handle.set(std::vector<int>{ 3, 1, 2 });
    EXPECT_TRUE(run.step());

    EXPECT_EQ((std::vector<int>{ 3, 1, 2 }), run.values());
    EXPECT_EQ(3, counter.builds);
    EXPECT_EQ(
            (ProviderList{ before[2], before[0], before[1] }),
            run.providers());
}
