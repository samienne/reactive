#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace r3
{
    /**
     * @brief A point on the frame clock, as a render view frame gives it.
     */
    using Time = std::chrono::microseconds;

    /**
     * @brief A value read from a source with the version it was read at.
     */
    template <class T>
    struct Versioned
    {
        T value;
        uint64_t version = 0;
    };

    namespace detail
    {
        template <class T>
        class SourceState
        {
        public:
            virtual ~SourceState() = default;
            virtual T read(Time time) const = 0;
            virtual uint64_t version() const = 0;
            virtual Versioned<T> readVersioned(Time time) const = 0;
        };

        template <class T>
        class ConstantState : public SourceState<T>
        {
        public:
            explicit ConstantState(T value) :
                value_(std::move(value))
            {
            }

            T read(Time /*time*/) const override
            {
                return value_;
            }

            uint64_t version() const override
            {
                return 0;
            }

            Versioned<T> readVersioned(Time /*time*/) const override
            {
                return { value_, 0 };
            }

        private:
            T value_;
        };

        template <class T>
        class MutableState : public SourceState<T>
        {
        public:
            explicit MutableState(T value) :
                value_(std::make_shared<T const>(std::move(value)))
            {
            }

            T read(Time /*time*/) const override
            {
                std::shared_ptr<T const> value;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    value = value_;
                }
                return *value;
            }

            uint64_t version() const override
            {
                return version_.load();
            }

            Versioned<T> readVersioned(Time /*time*/) const override
            {
                std::shared_ptr<T const> value;
                uint64_t version = 0;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    value = value_;
                    version = version_.load();
                }
                return { *value, version };
            }

            void set(T value)
            {
                auto next = std::make_shared<T const>(std::move(value));
                std::lock_guard<std::mutex> lock(mutex_);
                value_ = std::move(next);
                ++version_;
            }

        private:
            mutable std::mutex mutex_;
            std::shared_ptr<T const> value_;
            std::atomic<uint64_t> version_ = 0;
        };
    } // namespace detail

    /**
     * @brief A shared value written outside the renderer and read by it at
     * the time a frame shows.
     *
     * Copies read the same value. The version changes whenever the value
     * at a given time may have; a reader that sees the same version twice
     * may keep what it read the first time at that time.
     */
    template <class T>
    class Source
    {
    public:
        explicit Source(std::shared_ptr<detail::SourceState<T> const> state) :
            state_(std::move(state))
        {
        }

        /**
         * @brief The value at @p time.
         */
        T read(Time time) const
        {
            return state_->read(time);
        }

        /**
         * @brief The version of the value read() returns now.
         *
         * When calling both, call version() first: the value read after it
         * is then at least as new. readVersioned() gives a matching pair.
         */
        uint64_t version() const
        {
            return state_->version();
        }

        /**
         * @brief The value at @p time and the version it belongs to.
         */
        Versioned<T> readVersioned(Time time) const
        {
            return state_->readVersioned(time);
        }

        /**
         * @brief Whether @p a and @p b read one shared state.
         */
        friend bool identical(Source const& a, Source const& b)
        {
            return a.state_ == b.state_;
        }

    private:
        std::shared_ptr<detail::SourceState<T> const> state_;
    };

    /**
     * @brief A source that always reads @p value, at version 0.
     */
    template <class T>
    Source<std::decay_t<T>> constant(T&& value)
    {
        using Value = std::decay_t<T>;
        return Source<Value>(std::make_shared<detail::ConstantState<Value>>(
                    std::forward<T>(value)));
    }

    namespace detail
    {
        template <class F, class... T>
        using MapResult = std::decay_t<
            std::invoke_result_t<F const&, Time, T const&...>>;

        template <class R, class F, class... T>
        class MapState : public SourceState<R>
        {
        public:
            explicit MapState(F f, Source<T>... sources) :
                f_(std::move(f)),
                sources_(std::move(sources)...)
            {
            }

            R read(Time time) const override
            {
                return std::apply(
                        [this, time](Source<T> const&... sources)
                        {
                            return R(f_(time, sources.read(time)...));
                        },
                        sources_);
            }

            uint64_t version() const override
            {
                return std::apply(
                        [](Source<T> const&... sources)
                        {
                            return (uint64_t{ 0 } + ... + sources.version());
                        },
                        sources_);
            }

            Versioned<R> readVersioned(Time time) const override
            {
                return std::apply(
                        [this, time](Source<T> const&... sources)
                        {
                            return combine(
                                    time,
                                    sources.readVersioned(time)...);
                        },
                        sources_);
            }

        private:
            Versioned<R> combine(
                    Time time,
                    Versioned<T> const&... inputs) const
            {
                return {
                    R(f_(time, inputs.value...)),
                    (uint64_t{ 0 } + ... + inputs.version),
                };
            }

            F f_;
            std::tuple<Source<T>...> sources_;
        };
    } // namespace detail

    /**
     * @brief A source reading @p f(time, value of each of @p sources).
     *
     * The version is the sum of the inputs' versions, so it changes when
     * any input's does. It does not track time: when @p f uses the time,
     * the value changes with it at the same version. @p f is called on
     * every read, from the reader's thread.
     */
    template <class F, class... T>
    Source<detail::MapResult<F, T...>> map(F f, Source<T>... sources)
    {
        using R = detail::MapResult<F, T...>;
        return Source<R>(std::make_shared<detail::MapState<R, F, T...>>(
                    std::move(f),
                    std::move(sources)...));
    }

    /**
     * @brief A source the owner sets, from any thread.
     *
     * Copies set the same value.
     */
    template <class T>
    class MutableSource
    {
    public:
        explicit MutableSource(T value) :
            state_(std::make_shared<detail::MutableState<T>>(
                        std::move(value)))
        {
        }

        /**
         * @brief Replaces the value and bumps the version. Thread-safe.
         */
        void set(T value)
        {
            state_->set(std::move(value));
        }

        /**
         * @brief A source reading this value.
         */
        Source<T> source() const
        {
            return Source<T>(state_);
        }

    private:
        std::shared_ptr<detail::MutableState<T>> state_;
    };

    namespace detail
    {
        template <class T>
        struct IsVector : std::false_type
        {
        };

        template <class T, class A>
        struct IsVector<std::vector<T, A>> : std::true_type
        {
        };
    } // namespace detail

    /**
     * @brief Whether @p a and @p b are the same value for building content.
     *
     * Sources compare by shared state, pointers by address, vectors element
     * by element and anything else with @c ==. A type without @c ==, or a
     * vector of one, has no overload.
     */
    template <
        class T,
        std::enable_if_t<!detail::IsVector<T>::value, int> = 0>
    auto identical(T const& a, T const& b) -> decltype(bool(a == b))
    {
        return a == b;
    }

    /**
     * @overload
     */
    template <class T>
    bool identical(std::shared_ptr<T> const& a, std::shared_ptr<T> const& b)
    {
        return a == b;
    }

    /**
     * @overload
     */
    template <class T, class A>
    auto identical(std::vector<T, A> const& a, std::vector<T, A> const& b)
        -> decltype(bool(identical(
                        std::declval<T const&>(),
                        std::declval<T const&>())))
    {
        if (a.size() != b.size())
        {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (!identical(a[i], b[i]))
            {
                return false;
            }
        }
        return true;
    }

    namespace detail
    {
        template <class T, class = void>
        struct HasIdentical : std::false_type
        {
        };

        template <class T>
        struct HasIdentical<T, std::void_t<decltype(identical(
                        std::declval<T const&>(),
                        std::declval<T const&>()))>> : std::true_type
        {
        };
    } // namespace detail
} // namespace r3
