#pragma once

#include "bqui/remote/remotedriver.h"

namespace bqui
{
    class WindowBridge;
} // namespace bqui

namespace bqui::remote
{
    /** @brief Presents a `WindowBridge` to the driver as a `RemoteWindow`. */
    class WindowAdapter : public RemoteWindow
    {
    public:
        explicit WindowAdapter(WindowBridge& bridge);

        btl::UniqueId id() const override;
        void injectPointerButton(unsigned int pointerIndex,
                unsigned int buttonIndex, ase::Vector2f pos,
                ase::ButtonState state) override;
        void injectPointerMove(unsigned int pointerIndex,
                ase::Vector2f pos) override;
        void injectHover(unsigned int pointerIndex, ase::Vector2f pos,
                bool state) override;
        void injectKey(ase::KeyState state, ase::KeyCode code,
                uint32_t modifiers, std::string text) override;
        void injectText(std::string text) override;
        widget::Introspection introspect() const override;
        avg::Snapshot snapshot() const override;

    private:
        WindowBridge* bridge_;
    };
} // namespace bqui::remote
