#include "r3/driver.h"

#include <bq/signal/frameinfo.h>

#include <utility>

namespace r3
{

Driver::Driver(bq::signal::AnySignal<Forward> forward) :
    context_(std::move(forward)),
    slot_(context_.evaluate<0>().get<0>())
{
}

bool Driver::update(std::chrono::microseconds dt)
{
    context_.update(bq::signal::FrameInfo(++frame_, dt));
    if (!context_.didChange<0>())
    {
        return false;
    }
    slot_.set(context_.evaluate<0>().get<0>());
    return true;
}

Source<Forward> Driver::slot() const
{
    return slot_.source();
}

} // namespace r3
