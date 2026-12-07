#pragma once

#include "r3uivisibility.h"

#include <r3/pass.h>
#include <r3/source.h>

#include <bqui/widget/widget.h>

#include <bq/signal/signal.h>

#include <functional>
#include <memory>

namespace r3ui
{
    namespace detail
    {
        struct ViewState;
    } // namespace detail

    /**
     * @brief What a View does around each frame it renders.
     */
    struct ViewOptions
    {
        /**
         * @brief Runs at the frame time before the pass renders and returns
         * whether to render another frame after this one.
         *
         * Apply per-frame changes here, such as a playback's. Without it a
         * View renders only when asked to.
         */
        std::function<bool(r3::Time)> beforeFrame;
    };

    /**
     * @brief Shows a ForwardPass in a bqui render view, drawing the setup
     * a signal describes.
     *
     * The signal is evaluated in the context of the window that shows
     * widget(); each new setup is published to the pass, when the window
     * draws the widget, and a frame is requested. Until the first draw the
     * pass renders a default environment alone. Show widget() in one
     * window only: the setup's signal state belongs to the context that
     * evaluates it.
     */
    class R3UI_EXPORT View
    {
    public:
        explicit View(
                bq::signal::AnySignal<r3::Forward> forward,
                ViewOptions options = {});

        View(View const&) = delete;
        View& operator=(View const&) = delete;

        ~View();

        /**
         * @brief The widget showing the view.
         */
        bqui::widget::AnyWidget widget() const;

        /**
         * @brief Asks for one more frame, for a change made through a
         * source. Thread-safe.
         */
        void requestFrame();

    private:
        bq::signal::AnySignal<r3::Forward> forward_;
        std::shared_ptr<detail::ViewState> state_;
    };
} // namespace r3ui
