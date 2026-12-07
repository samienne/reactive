#include "r3ui/view.h"

#include <bqui/modifier/ondraw.h>
#include <bqui/renderview.h>
#include <bqui/widget/renderview.h>

#include <optional>
#include <utility>

namespace r3ui
{

namespace detail
{
    struct ViewState
    {
        explicit ViewState(ViewOptions options) :
            options(std::move(options)),
            slot(r3::Forward{
                    r3::constant(r3::Camera()),
                    {},
                    r3::constant(r3::Environment()),
                    }),
            pass(slot.source())
        {
        }

        void publish(std::shared_ptr<r3::Forward const> const& forward)
        {
            if (forward == published)
            {
                return;
            }
            published = forward;
            slot.set(*forward);
            handle->requestFrame();
        }

        void render(bqui::RenderFrame& frame)
        {
            r3::Time const now = frame.getTime();
            bool const more = options.beforeFrame
                && options.beforeFrame(now);
            for (auto const& target : frame.getTargets())
            {
                pass.render(
                        frame.getRenderContext(),
                        target.framebuffer,
                        target.size,
                        now);
            }
            if (more)
            {
                frame.requestFrame();
            }
        }

        ViewOptions options;
        r3::MutableSource<r3::Forward> slot;
        r3::ForwardPass pass;
        std::shared_ptr<r3::Forward const> published;

        // Last, so that it stops its callbacks before the pass goes.
        std::optional<bqui::RenderHandle> handle;
    };
} // namespace detail

View::View(
        bq::signal::AnySignal<r3::Forward> forward,
        ViewOptions options) :
    forward_(std::move(forward)),
    state_(std::make_shared<detail::ViewState>(std::move(options)))
{
    detail::ViewState* state = state_.get();
    state_->handle.emplace(
            [state](bqui::RenderFrame& frame)
            {
                state->render(frame);
            },
            [state]()
            {
                state->pass.release();
            });
}

View::~View() = default;

bqui::widget::AnyWidget View::widget() const
{
    std::weak_ptr<detail::ViewState> const weak = state_;
    auto setup = forward_.map([](r3::Forward const& forward)
            {
                return std::make_shared<r3::Forward const>(forward);
            }).cache();

    return bqui::widget::renderView(state_->handle->makeView())
        | bqui::modifier::onDraw(
                [weak](
                    avg::DrawContext const& context,
                    avg::Vector2f,
                    std::shared_ptr<r3::Forward const> const& forward)
                {
                    if (auto const state = weak.lock())
                    {
                        state->publish(forward);
                    }
                    return context.drawing();
                },
                std::move(setup));
}

void View::requestFrame()
{
    state_->handle->requestFrame();
}

} // namespace r3ui
