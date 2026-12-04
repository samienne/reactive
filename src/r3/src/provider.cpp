#include "r3/provider.h"

namespace r3
{

Provider::~Provider() = default;

DrawList collect(ProviderList const& providers, View const& view, Time time)
{
    DrawList list;
    for (auto const& provider : providers)
    {
        provider->emit(list, view, time);
    }
    return list;
}

} // namespace r3
