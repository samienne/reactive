#include "dummyplatform.h"

#include "dummywindow.h"
#include "dummyrendercontext.h"
#include "offscreenwindow.h"

#include "rendercontext.h"
#include "window.h"
#include "platform.h"

namespace ase
{

Platform makeDummyPlatform(btl::RunLoop& loop)
{
    return Platform(std::make_shared<DummyPlatform>(loop));
}

DummyPlatform::DummyPlatform(btl::RunLoop& loop) :
    PlatformBase(loop)
{
}

Window DummyPlatform::makeWindow(RenderContext& context, Vector2i size,
        bool headless)
{
    if (headless)
    {
        auto window = std::make_shared<OffscreenWindow>(*this, context, size);
        renderWindows_.push_back(window);
        return Window(std::move(window));
    }

    auto window = std::make_shared<DummyWindow>(*this, context, size);
    renderWindows_.push_back(window);
    return Window(std::move(window));
}

void DummyPlatform::handleEvents()
{
}

RenderContext DummyPlatform::makeRenderContext()
{
    return RenderContext(std::make_shared<DummyRenderContext>(
                shared_from_this()));
}

void DummyPlatform::setRefreshPeriod(std::chrono::microseconds period)
{
    period_ = period;
}

void DummyPlatform::setVblank(std::optional<Clock::time_point> vblank)
{
    vblank_ = vblank;
}

PlatformBase::DisplayTiming DummyPlatform::displayTiming()
{
    DisplayTiming timing;
    timing.period = period_;
    timing.vblank = vblank_;

    return timing;
}

void DummyPlatform::setVblankWakesEnabled(bool enabled)
{
    wakesEnabled_ = enabled;
}

bool DummyPlatform::areVblankWakesOn() const
{
    return wakesOn_;
}

void DummyPlatform::vblank(Clock::time_point time)
{
    deliverVblank(time);
}

bool DummyPlatform::hasVblankWakes()
{
    return wakesEnabled_;
}

void DummyPlatform::setVblankWakes(bool on)
{
    wakesOn_ = on;
}

std::vector<std::weak_ptr<WindowBase>>& DummyPlatform::getRenderWindows()
{
    return renderWindows_;
}

} // namespace ase

