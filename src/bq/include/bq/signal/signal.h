#pragma once

#include "check.h"
#include "cache.h"
#include "input.h"
#include "join.h"
#include "shared.h"
#include "typed.h"
#include "wrap.h"
#include "map.h"
#include "conditional.h"
#include "weak.h"
#include "withchanged.h"
#include "withprevious.h"
#include "constant.h"

#include "detail/boundinvoker.h"

#include <btl/future/future.h>
#include <btl/async.h>
#include <btl/bindarguments.h>

#include <functional>
#include <string>
#include <tuple>

namespace bq::signal
{
    template <typename TStorage, typename... Ts>
    class Signal;

    template <typename... Ts>
    class AnySignal;

    /**
     * @brief Cast target for @ref Signal::cast: a bare function type
     * @c R(Args...) maps to @c std::function<R(Args...)>, any other type to
     * itself.
     */
    template <typename U>
    using CastTargetT = std::conditional_t<
        std::is_function_v<U>, std::function<U>, U>;

    template <typename TStorage, typename... Ts>
    class SignalWithStorage
    {
    public:
        SignalWithStorage(TStorage sig) :
            sig_(std::move(sig))
        {
        }

    protected:
        TStorage sig_;
    };

    template <typename... Ts>
    class SignalWithStorage<void, Ts...>
    {
    public:
        SignalWithStorage(SignalTypeless<Ts...> sig) :
            sig_(std::move(sig))
        {
        }

    protected:
        SignalTypeless<Ts...> sig_;
    };


    template <typename TStorage, typename... Ts>
    class SignalWithWeak : public SignalWithStorage<TStorage, Ts...>
    {
    public:
        using Super = SignalWithStorage<TStorage, Ts...>;
        using Super::Super;
    };

    template <typename T, typename... Ts>
    class SignalWithWeak<Shared<T, Ts...>, Ts...> : public SignalWithStorage<Shared<T, Ts...>, Ts...>
    {
    public:
        using Super = SignalWithStorage<Shared<T, Ts...>, Ts...>;
        using Super::Super;

        Signal<Weak<Ts...>, std::optional<SignalResult<Ts const&...>>> weak() const
        {
            return Super::sig_.weak();
        }
    };

    template <typename T, typename... Ts>
    class SignalWithConditional : public SignalWithWeak<T, Ts...>
    {
    public:
        using Super = SignalWithWeak<T, Ts...>;
        using Super::Super;
    };

    template <typename T>
    class SignalWithConditional<T, bool> : public SignalWithWeak<T, bool>
    {
    public:
        using Super = SignalWithWeak<T, bool>;
        using Super::Super;

        template <typename U, typename V, typename... Us>
        Signal<Conditional<T, Us...>, Us...> conditional(
                Signal<U, Us...> trueSignal,
                Signal<V, Us...> falseSignal) const
        {
            return wrap(Conditional<T, Us...>(
                        Super::sig_,
                        std::move(trueSignal),
                        std::move(falseSignal)
                        ));
        }

    };

    template <bool withCheck, typename TStorage, typename... Ts>
    class SignalWithCheckImpl : public SignalWithConditional<TStorage, Ts...>
    {
    public:
        using Super = SignalWithConditional<TStorage, Ts...>;
        using Super::Super;

        auto tryCheck() const
        {
            return Signal<TStorage, Ts...>(Super::sig_);
        }
    };

    template <typename TStorage, typename... Ts>
    class SignalWithCheckImpl<true, TStorage, Ts...> : public SignalWithConditional<
    TStorage, Ts...>
    {
    public:
        using Super = SignalWithConditional<TStorage, Ts...>;
        using Super::Super;

        auto check() const
        {
            return wrap(Check<TStorage>(Super::sig_));
        }

        auto tryCheck() const
        {
            return check();
        }
    };

    template <typename TStorage, typename... Ts>
    class SignalWithCheck : public SignalWithCheckImpl<
                            btl::IsEqualityComparable<SignalTypeT<TStorage>>::value,
                            TStorage, Ts...>
    {
    public:
        using Super = SignalWithCheckImpl<
            btl::IsEqualityComparable<SignalTypeT<TStorage>>::value,
            TStorage, Ts...>;
        using Super::Super;
    };


    template <typename TStorage, typename... Ts>
    using SignalStorageType = std::conditional_t<
            std::is_same_v<void, TStorage>,
            SignalTypeless<Ts...>,
            TStorage
            >;

    template <typename TStorage, typename... Ts>
    class Signal : public SignalWithCheck<SignalStorageType<TStorage, Ts...>, Ts...>
    {
    public:
        using StorageType = std::conditional_t<
            std::is_same_v<void, TStorage>,
            SignalTypeless<Ts...>,
            TStorage
            >;

        using Super = SignalWithCheck<SignalStorageType<TStorage, Ts...>, Ts...>;
        using DataType = typename StorageType::DataType;

        Signal(Signal const&) = default;
        Signal(Signal&&) /*noexcept*/ = default;

        Signal& operator=(Signal const&) = default;
        Signal& operator=(Signal&&) /*noexcept*/ = default;

        Signal(StorageType sig) :
            Super(std::move(sig))
        {
        }

        StorageType& unwrap() &
        {
            return Super::sig_;
        }

        StorageType unwrap() &&
        {
            return std::move(Super::sig_);
        }

        StorageType const& unwrap() const&
        {
            return Super::sig_;
        }

        AnySignal<Ts...> eraseType() const
        {
            if constexpr (std::is_same_v<void, TStorage>)
            {
                return *this;
            }
            else
            {
                return wrap(makeTypelessSignal<Ts...>(*this));
            }
        }

        Signal<Shared<StorageType, Ts...>, Ts...> share() const
        {
            return wrap(Shared<StorageType, Ts...>(Super::sig_));
        }

        auto join() const
        {
            return wrap(Join<StorageType>(Super::sig_));
        }

        Signal clone() const
        {
            return *this;
        }

        template <typename TFunc>
        auto map(TFunc&& func) const&
        {
            return clone().map(std::forward<TFunc>(func));
        }

        template <typename TFunc>
        auto map(TFunc&& func) &&
        {
            return wrap(Map<std::decay_t<TFunc>, StorageType>(
                        std::forward<TFunc>(func),
                        std::move(Super::sig_)));
        }

        auto tee(InputHandle<Ts...> handle) const
        {
            auto shared = Super::tryCheck().share();
            handle.set(shared.weak());
            return shared;
        }

        template <typename TFunc, typename... Us, typename = std::enable_if_t<
            std::is_assignable_v<
                SignalResult<Us...>,
                ToSignalResultT<std::invoke_result_t<TFunc, Ts...>>
            >
            >>
        auto tee(InputHandle<Us...> handle, TFunc&& func) const
        {
            auto shared = share();
            auto mapped = shared.map(std::forward<TFunc>(func)).tryCheck().share();
            handle.set(mapped.weak());

            // Store a reference to mapped in the lambda capture
            return shared.map([mapped](auto&&... ts)
                {
                    return makeSignalResult(std::forward<decltype(ts)>(ts)...);
                });
        }

        auto makeOptional() const
        {
            if constexpr(sizeof...(Ts) == 1)
            {
                return this->map([](auto&& t)
                    {
                        return std::make_optional(std::forward<decltype(t)>(t));
                    });
            }
            else
            {
                return this->map([](auto&&... ts)
                    {
                        return std::make_optional(
                                std::make_tuple(
                                std::forward<decltype(ts)>(ts)...
                                ));;
                    });
            }
        }

        auto cache() const
        {
            return wrap(Cache<StorageType>(Super::sig_));
        }

        /**
         * @brief Converts each value to the requested type.
         *
         * A function type @c U names @c std::function<U>, so a callable signal
         * casts to a signature without spelling out the wrapper:
         *
         * @code
         * signal.cast<float>();       // Signal<int> -> Signal<float>
         * callback.cast<void()>();    // -> Signal<std::function<void()>>
         * @endcode
         */
        template <typename... Us, typename = std::enable_if_t<
            btl::all(std::is_convertible_v<Ts, CastTargetT<Us>>...)
            >>
        auto cast() const
        {
            return map([](auto&&... ts)
                {
                    return makeSignalResult<CastTargetT<Us>...>(
                            static_cast<CastTargetT<Us>>(
                                std::forward<decltype(ts)>(ts))...
                            );
                });
        }

        template <typename... Us, typename = std::enable_if_t<
            btl::all(IsSignal<std::decay_t<Us>>::value...)
            >>
        auto merge(Us&&... signals) const
        {
            return signal::merge(*this, std::forward<Us>(signals)...);
        }

        /**
         * @brief Binds the signal's values to @p func's leading parameters.
         *
         * Yields a signal of callables: each holds the current values as
         * @p func's first arguments and takes the remaining arguments when
         * called, so call-time arguments are trailing.
         *
         * @code
         * // count is Signal<int>; the result takes the extra bool when called.
         * count.bindFirst([](int n, bool flag) { ... });
         * @endcode
         */
        template <typename TFunc>
        auto bindFirst(TFunc&& func) const
        {
            return map([func=std::forward<TFunc>(func)](auto&&... ts) mutable
                {
                    return detail::makeBoundInvoker(func,
                            std::make_tuple(std::forward<decltype(ts)>(ts)...));
                });
        }

        auto withChanged(bool ignoreChangedStatusChange = false) const
        {
            return wrap(WithChanged<StorageType>(Super::sig_,
                        ignoreChangedStatusChange));
        }

        auto changed() const
        {
            return withChanged().map([](bool changed, auto&&...)
                {
                    return changed;
                });
        }

        /** @brief Folds over successive values, threading the accumulator
         * through @p func each update.
         *
         * The accumulator is moved into @p func, so a large movable fold-state
         * flows through without being copied. Because it is moved, a @p func
         * that throws mid-update leaves the stored accumulator in a valid but
         * moved-from state; the previous value is not preserved.
         */
        template <typename... Us, typename TFunc, typename = std::enable_if_t<
            std::is_convertible_v<
                ToSignalResultT<std::invoke_result_t<TFunc, Us..., Ts...>>,
                SignalResult<Us...>
            >>>
        auto withPrevious(TFunc&& func, Us&&... initial) const
        {
            return wrap(WithPrevious<StorageType, std::decay_t<TFunc>,
                    std::decay_t<Us>...>(
                        std::forward<TFunc>(func),
                        makeSignalResult(std::forward<Us>(initial)...),
                        Super::sig_
                        ));
        }

        auto toString() const
        {
            return map([](auto&&... ts)
                {
                    return makeSignalResult(
                            std::to_string(std::forward<decltype(ts)>(ts))...
                            );
                });
        }
    };

    template <typename... Ts>
    class AnySignal : public Signal<void, Ts...>
    {
    public:
        template <typename TStorage, typename... Us, typename = std::enable_if_t<
            btl::all(std::is_convertible_v<Us, Ts>...)
            >>
        AnySignal(Signal<TStorage, Us...> const& rhs) :
            Signal<void, Ts...>(makeTypelessSignal<Ts...>(rhs))
        {
        }

        template <typename TStorage, typename... Us, typename = std::enable_if_t<
            btl::all(std::is_convertible_v<Us, Ts>...)
            >>
        AnySignal(Signal<TStorage, Us...>&& rhs) noexcept:
            Signal<void, Ts...>(makeTypelessSignal<Ts...>(std::move(rhs)))
        {
        }

        /**
         * @brief Constructs a constant signal holding @p value.
         *
         * Enables `AnySignal<T> s = value;`. Single-value signals only.
         */
        template <typename U,
            typename V = std::tuple_element_t<0, std::tuple<Ts..., void>>,
            typename = std::enable_if_t<
                sizeof...(Ts) == 1
                && !IsSignal<std::decay_t<U>>::value
                && std::is_convertible_v<U&&, V>
            >>
        AnySignal(U&& value) :
            Signal<void, Ts...>(makeTypelessSignal<Ts...>(
                        signal::constant(static_cast<V>(
                                std::forward<U>(value)))))
        {
        }

        template <typename TStorage, typename... Us, typename = std::enable_if_t<
            btl::all(std::is_convertible_v<Us, Ts>...)
            >>
        AnySignal operator=(Signal<TStorage, Us...> const& rhs)
        {
            Signal<void, Ts...>::sig_ = makeTypelessSignal<Ts...>(rhs);
            return *this;
        }

        template <typename TStorage, typename... Us, typename = std::enable_if_t<
            btl::all(std::is_convertible_v<Us, Ts>...)
            >>
        AnySignal operator=(Signal<TStorage, Us...>&& rhs) noexcept
        {
            Signal<void, Ts...>::sig_ = makeTypelessSignal<Ts...>(rhs);
            return *this;
        }

        AnySignal clone() const
        {
            return *this;
        }
    };

    /**
     * @brief A callback signal: shorthand for
     * AnySignal<std::function<R(Args...)>>.
     *
     * Constructs from a matching callable (lambda, function, std::function) via
     * the value constructor, or from a signal of that std::function.
     */
    template <typename R, typename... Args>
    class AnySignal<R(Args...)> : public AnySignal<std::function<R(Args...)>>
    {
    public:
        using AnySignal<std::function<R(Args...)>>::AnySignal;
    };

    template <typename... Ts>
    struct IsSignal<Signal<Ts...>> : std::true_type {};

    template <typename... Ts>
    struct IsSignal<AnySignal<Ts...>> : std::true_type {};
} // namespace bq::signal

namespace bq
{
    /**
     * @brief A constant signal of @p value; shorthand for signal::constant.
     */
    template <typename T>
    auto sig(T&& value)
    {
        return signal::constant(std::forward<T>(value));
    }
} // namespace bq
