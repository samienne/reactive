#pragma once

#include <bq/signal/input.h>
#include <bq/signal/signal.h>

#include <btl/uniqueid.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace bqui
{
    class AppDeferred;

    /**
     * @brief A window's persistent state, shared by every copy of a Window.
     *
     * Holds the window's identity, title, suspended state and close
     * callbacks — but none of its contents: the widget is supplied to
     * App::addWindow at mount and lives in the app-owned impl, so a widget
     * may capture the Window that owns it without a retain cycle. The link
     * back to the app is weak, so close() is a no-op for a window that was
     * never added or whose app is gone.
     *
     * The app reference and the close callbacks are guarded by a mutex, and
     * the suspended state is an input whose handle may be set from any
     * thread, so a Window is safe to read and to close from any thread.
     */
    class WindowData
    {
    public:
        explicit WindowData(bq::signal::AnySignal<std::string> const& title) :
            WindowData(title, bq::signal::makeInput(false))
        {
        }

        WindowData(WindowData const&) = delete;
        WindowData& operator=(WindowData const&) = delete;

        btl::UniqueId getId() const
        {
            return id_;
        }

        bq::signal::AnySignal<std::string> const& getTitle() const
        {
            return title_;
        }

        bq::signal::AnySignal<bool> const& isSuspended() const
        {
            return suspended_;
        }

        /**
         * @brief Sets the suspended state the window reports.
         *
         * Any thread.
         */
        void setSuspended(bool value) const
        {
            suspendedHandle_.set(value);
        }

        void addCloseCallback(std::function<void()> const& cb)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closeCallbacks_.push_back(cb);
        }

        void invokeOnClose() const
        {
            std::vector<std::function<void()>> cbs;

            {
                std::lock_guard<std::mutex> lock(mutex_);
                cbs = closeCallbacks_;
            }

            for (auto const& cb : cbs)
                cb();
        }

        /** @brief Removes the window from the app that owns it.
         *
         * A no-op if the window is in no app, or if that app is gone.
         */
        void close() const;

        bool hasApp() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return !app_.expired();
        }

        void setApp(std::weak_ptr<AppDeferred> app) const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            app_ = std::move(app);
        }

        void clearApp() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            app_.reset();
        }

    private:
        using SuspendedInput = bq::signal::Input<
            bq::signal::SignalResult<bool>,
            bq::signal::SignalResult<bool>>;

        WindowData(bq::signal::AnySignal<std::string> const& title,
                SuspendedInput suspended) :
            title_(title.share()),
            suspended_(std::move(suspended.signal)),
            suspendedHandle_(std::move(suspended.handle))
        {
        }

        btl::UniqueId const id_ = btl::makeUniqueId();
        bq::signal::AnySignal<std::string> title_;
        bq::signal::AnySignal<bool> suspended_;
        mutable bq::signal::InputHandle<bool> suspendedHandle_;

        mutable std::mutex mutex_;
        mutable std::weak_ptr<AppDeferred> app_;
        std::vector<std::function<void()>> closeCallbacks_;
    };
} // namespace bqui
