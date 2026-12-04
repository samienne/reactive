#include "r3/content.h"

#include <utility>
#include <vector>

namespace r3
{

Content content(std::shared_ptr<Provider const> provider)
{
    if (!provider)
    {
        return bq::signal::constant(ProviderList());
    }
    return bq::signal::constant(ProviderList{ std::move(provider) });
}

Content group(bq::signal::ArraySignal<Content> children)
{
    return bq::signal::join(std::move(children)).map(
            [](std::vector<ProviderList> const& lists)
            {
                ProviderList result;
                for (auto const& list : lists)
                {
                    result.insert(result.end(), list.begin(), list.end());
                }
                return result;
            });
}

Content when(bq::signal::AnySignal<bool> on, Content content)
{
    return bq::signal::merge(std::move(on), std::move(content)).map(
            [](bool on, ProviderList const& providers)
            {
                return on ? providers : ProviderList();
            });
}

bq::signal::AnySignal<Forward> forward(
        bq::signal::AnySignal<Source<Camera>> camera,
        Content content,
        bq::signal::AnySignal<Source<Environment>> environment)
{
    return bq::signal::merge(
            std::move(camera),
            std::move(content),
            std::move(environment)).map(
            [](Source<Camera> const& camera,
                ProviderList const& providers,
                Source<Environment> const& environment)
            {
                return Forward{ camera, providers, environment };
            });
}

} // namespace r3
