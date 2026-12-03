#include "windowadapter.h"

#include "windowbridge.h"

#include <utility>

namespace bqui::remote
{

WindowAdapter::WindowAdapter(WindowBridge& bridge) :
    bridge_(&bridge)
{
}

btl::UniqueId WindowAdapter::id() const
{
    return bridge_->getId();
}

void WindowAdapter::injectPointerButton(unsigned int pointerIndex,
        unsigned int buttonIndex, ase::Vector2f pos, ase::ButtonState state)
{
    bridge_->injectPointerButton(pointerIndex, buttonIndex, pos, state);
}

void WindowAdapter::injectPointerMove(unsigned int pointerIndex,
        ase::Vector2f pos)
{
    bridge_->injectPointerMove(pointerIndex, pos);
}

void WindowAdapter::injectHover(unsigned int pointerIndex, ase::Vector2f pos,
        bool state)
{
    bridge_->injectHover(pointerIndex, pos, state);
}

void WindowAdapter::injectKey(ase::KeyState state, ase::KeyCode code,
        uint32_t modifiers, std::string text)
{
    bridge_->injectKey(state, code, modifiers, std::move(text));
}

void WindowAdapter::injectText(std::string text)
{
    bridge_->injectText(std::move(text));
}

widget::Introspection WindowAdapter::introspect() const
{
    return bridge_->getResolvedIntrospection();
}

avg::Snapshot WindowAdapter::snapshot() const
{
    return bridge_->snapshot();
}

} // namespace bqui::remote
