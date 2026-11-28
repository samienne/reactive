#include <btl/cloneoncopy.h>

#include <gtest/gtest.h>

#include <memory>

class Clonable
{
public:
    Clonable(int data) :
        data(data)
    {
    }

    Clonable(Clonable&&) = default;

    Clonable& operator=(Clonable&&) = default;

    Clonable clone() const
    {
        return *this;
    };

    int getData() const
    {
        return data;
    }

private:
    Clonable(Clonable const&) = default;
    Clonable& operator=(Clonable const&) = default;

private:

    int data;
};


class NotClonable
{
public:
    NotClonable()
    {
    }

    NotClonable(NotClonable&&) = default;

    NotClonable& operator=(NotClonable&&) = default;

private:
    NotClonable(NotClonable const&) = default;
    NotClonable& operator=(NotClonable const&) = default;
};

static_assert(btl::IsClonable<Clonable>::value, "");
static_assert(!btl::IsClonable<NotClonable>::value, "");
static_assert(!std::is_copy_constructible<NotClonable>::value, "");

TEST(CloneOnCopy, copy)
{
    std::optional<std::string> ss = std::make_optional("test");

    auto v = btl::cloneOnCopy(Clonable(10));

    auto v2 = v;

    EXPECT_EQ(10, v->getData());
    EXPECT_EQ(10, v2->getData());
}

namespace
{
    struct Counted
    {
        explicit Counted(int* destroyed) :
            destroyed(destroyed)
        {
        }

        Counted(Counted const&) = default;

        Counted(Counted&& rhs) noexcept :
            destroyed(rhs.destroyed)
        {
            rhs.destroyed = nullptr;
        }

        ~Counted()
        {
            if (destroyed)
                ++*destroyed;
        }

        int* destroyed;
    };
} // namespace

TEST(CloneOnCopy, copyAssignDestroysOldValue)
{
    int destroyedA = 0;
    int destroyedB = 0;

    {
        btl::CloneOnCopy<Counted> a{Counted(&destroyedA)};
        btl::CloneOnCopy<Counted> b{Counted(&destroyedB)};

        a = b;

        EXPECT_EQ(1, destroyedA);
        EXPECT_EQ(0, destroyedB);
        EXPECT_EQ(&destroyedB, a->destroyed);
    }

    EXPECT_EQ(1, destroyedA);
    EXPECT_EQ(2, destroyedB);
}

TEST(CloneOnCopy, moveAssignDestroysOldValue)
{
    int destroyedA = 0;
    int destroyedB = 0;

    {
        btl::CloneOnCopy<Counted> a{Counted(&destroyedA)};
        btl::CloneOnCopy<Counted> b{Counted(&destroyedB)};

        a = std::move(b);

        EXPECT_EQ(1, destroyedA);
        EXPECT_EQ(0, destroyedB);
        EXPECT_EQ(&destroyedB, a->destroyed);
    }

    EXPECT_EQ(1, destroyedA);
    EXPECT_EQ(1, destroyedB);
}

TEST(CloneOnCopy, selfAssignIsNoOp)
{
    int destroyed = 0;

    {
        btl::CloneOnCopy<Counted> a{Counted(&destroyed)};
        auto& self = a;

        a = self;
        EXPECT_EQ(0, destroyed);

        a = std::move(self);
        EXPECT_EQ(0, destroyed);
        EXPECT_EQ(&destroyed, a->destroyed);
    }

    EXPECT_EQ(1, destroyed);
}

TEST(CloneOnCopy, assignNonAssignable)
{
    auto p1 = std::make_shared<int>(1);
    auto p2 = std::make_shared<int>(2);

    auto make = [](std::shared_ptr<int> p)
    {
        return btl::cloneOnCopy([p]() { return *p; });
    };

    auto a = make(p1);
    auto b = make(p2);
    using Lambda = std::decay_t<decltype(*a)>;
    static_assert(!std::is_copy_assignable<Lambda>::value, "");

    EXPECT_EQ(2, p1.use_count());
    EXPECT_EQ(2, p2.use_count());

    a = b;
    EXPECT_EQ(1, p1.use_count());
    EXPECT_EQ(3, p2.use_count());
    EXPECT_EQ(2, (*a)());

    auto c = make(p1);
    EXPECT_EQ(2, p1.use_count());

    a = std::move(c);
    EXPECT_EQ(2, p1.use_count());
    EXPECT_EQ(2, p2.use_count());
    EXPECT_EQ(1, (*a)());
}
