#pragma once

#include "pass.h"
#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <bq/signal/arraysignal.h>
#include <bq/signal/merge.h>
#include <bq/signal/signal.h>

#include <btl/copywrapper.h>

#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace r3
{
    /**
     * @brief A provider list that changes as its signals do.
     *
     * A change of structure builds new providers; whatever did not change
     * keeps its object, so the renderer's caches keep it too.
     */
    using Content = bq::signal::AnySignal<ProviderList>;

    /**
     * @brief Content of one fixed provider.
     *
     * A null provider is no content.
     */
    R3_EXPORT Content content(std::shared_ptr<Provider const> provider);

    /**
     * @brief The providers of all @p children, in order.
     *
     * A braced list mixes single contents, nested lists and the results of
     * @c bq::signal::forEach.
     */
    R3_EXPORT Content group(bq::signal::ArraySignal<Content> children);

    /**
     * @brief @p content while @p on is true, nothing otherwise.
     *
     * The content stays alive while off, so turning it on again shows the
     * same providers.
     */
    R3_EXPORT Content when(bq::signal::AnySignal<bool> on, Content content);

    /**
     * @brief The setup a ForwardPass reads, from the camera, the content
     * and the environment.
     */
    R3_EXPORT bq::signal::AnySignal<Forward> forward(
            bq::signal::AnySignal<Source<Camera>> camera,
            Content content,
            bq::signal::AnySignal<Source<Environment>> environment);

    namespace detail
    {
        template <class F, class TStorage, class... Ts>
        class Lift
        {
        public:
            struct DataType
            {
                typename TStorage::DataType inner;
                std::tuple<Ts...> args;
                std::shared_ptr<Provider const> provider;
            };

            Lift(F build, TStorage signal) :
                build_(std::move(build)),
                signal_(std::move(signal))
            {
            }

            DataType initialize(
                    bq::signal::DataContext& context,
                    bq::signal::FrameInfo const& frame) const
            {
                auto inner = signal_.initialize(context, frame);
                std::tuple<Ts...> args = signal_.evaluate(context, inner)
                    .getTuple();
                auto provider = std::apply(*build_, args);
                return {
                    std::move(inner),
                    std::move(args),
                    std::move(provider),
                };
            }

            bq::signal::SignalResult<ProviderList> evaluate(
                    bq::signal::DataContext&,
                    DataType const& data) const
            {
                if (!data.provider)
                {
                    return bq::signal::SignalResult<ProviderList>(
                            ProviderList());
                }
                return bq::signal::SignalResult<ProviderList>(
                        ProviderList{ data.provider });
            }

            bq::signal::UpdateResult update(
                    bq::signal::DataContext& context,
                    DataType& data,
                    bq::signal::FrameInfo const& frame)
            {
                auto const result = signal_.update(
                        context,
                        data.inner,
                        frame);
                if (result.didChange)
                {
                    std::tuple<Ts...> args = signal_.evaluate(
                            context,
                            data.inner).getTuple();
                    if (!same(
                                args,
                                data.args,
                                std::index_sequence_for<Ts...>{}))
                    {
                        data.provider = std::apply(*build_, args);
                        data.args = std::move(args);
                    }
                }
                return result;
            }

        private:
            template <size_t... I>
            static bool same(
                    std::tuple<Ts...> const& a,
                    std::tuple<Ts...> const& b,
                    std::index_sequence<I...>)
            {
                return (identical(std::get<I>(a), std::get<I>(b)) && ...);
            }

            btl::CopyWrapper<F> build_;
            TStorage signal_;
        };

        template <class T, class TStorage>
        class Bridge
        {
        public:
            struct DataType
            {
                typename TStorage::DataType inner;
                MutableSource<T> input;
            };

            explicit Bridge(TStorage signal) :
                signal_(std::move(signal))
            {
            }

            DataType initialize(
                    bq::signal::DataContext& context,
                    bq::signal::FrameInfo const& frame) const
            {
                auto inner = signal_.initialize(context, frame);
                MutableSource<T> input(T(signal_.evaluate(context, inner)
                            .template get<0>()));
                return { std::move(inner), std::move(input) };
            }

            bq::signal::SignalResult<Source<T>> evaluate(
                    bq::signal::DataContext&,
                    DataType const& data) const
            {
                return bq::signal::SignalResult<Source<T>>(
                        data.input.source());
            }

            bq::signal::UpdateResult update(
                    bq::signal::DataContext& context,
                    DataType& data,
                    bq::signal::FrameInfo const& frame)
            {
                auto const result = signal_.update(
                        context,
                        data.inner,
                        frame);
                if (result.didChange)
                {
                    data.input.set(T(signal_.evaluate(context, data.inner)
                                .template get<0>()));
                }
                return result;
            }

        private:
            TStorage signal_;
        };

        template <class F, class TStorage, class... Ts>
        Content makeLift(F build, bq::signal::Signal<TStorage, Ts...> signal)
        {
            static_assert((HasIdentical<Ts>::value && ...),
                    "r3::lift needs identical() for every argument: give "
                    "the type an operator==, or pass it as a source() or "
                    "a capture");
            static_assert(std::is_convertible_v<
                    std::invoke_result_t<F const&, Ts const&...>,
                    std::shared_ptr<Provider const>>,
                    "r3::lift's build must return a provider pointer");

            using Storage = typename bq::signal::Signal<TStorage, Ts...>
                ::StorageType;
            return bq::signal::wrap(Lift<F, Storage, Ts...>(
                        std::move(build),
                        std::move(signal).unwrap()));
        }
    } // namespace detail

    /**
     * @brief Content of the provider @p build makes from the values of
     * @p signals.
     *
     * @p build is called again only when a value is not identical() to the
     * one the provider was last built from; otherwise the content keeps the
     * provider and still reports the change. A null provider is no content.
     */
    template <class F, class S, class... Ss>
    Content lift(F build, S signal, Ss... signals)
    {
        return detail::makeLift(
                std::move(build),
                bq::signal::merge(std::move(signal), std::move(signals)...));
    }

    /**
     * @brief A source that each new value of @p value sets.
     *
     * Each SignalContext gets one source, made from the first value, and
     * every change sets it and reports a change of a source that stays
     * identical(). A provider lifted over it is then never rebuilt, and the
     * change still reaches whoever publishes the content.
     */
    template <class TStorage, class T>
    bq::signal::AnySignal<Source<T>> source(
            bq::signal::Signal<TStorage, T> value)
    {
        using Storage = typename bq::signal::Signal<TStorage, T>::StorageType;
        return bq::signal::wrap(detail::Bridge<T, Storage>(
                    std::move(value).unwrap()));
    }
} // namespace r3

namespace bq::signal
{
    template <class F, class TStorage, class... Ts>
    struct IsSignal<r3::detail::Lift<F, TStorage, Ts...>> : std::true_type
    {
    };

    template <class T, class TStorage>
    struct IsSignal<r3::detail::Bridge<T, TStorage>> : std::true_type
    {
    };
} // namespace bq::signal
