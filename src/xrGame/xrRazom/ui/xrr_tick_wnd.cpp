#include "stdafx.h"
#include "pch_script.h"

#include "ui/UIWindow.h"
#include "ai_space.h"
#include "script_engine.h"

// XrrTickWnd: a HUD-render-list parent whose children update in C++ every frame
// and which calls one Lua function at most every period. A CUIScriptWnd subclass
// would pay a Lua Update call each frame instead (CWrapperBase, ui/uiscriptwnd_script.h).

namespace {

class CXrrTickWnd : public CUIWindow
{
    using inherited = CUIWindow;

    shared_str m_tick_fn;   // "module.function", resolved on each tick
    u32 m_period_ms;
    u32 m_next_ms = 0;

public:
    CXrrTickWnd(u32 period_ms, pcstr tick_fn) : m_tick_fn(tick_fn), m_period_ms(period_ms) {}

    void Update() override
    {
        inherited::Update();
        if (Device.dwTimeGlobal < m_next_ms) return;
        m_next_ms = Device.dwTimeGlobal + m_period_ms;

        ::luabind::functor<void> fn;
        if (ai().script_engine().functor(m_tick_fn.c_str(), fn))
            fn();
    }
};

} // namespace

void xrr_tick_wnd_script_register(lua_State* L)
{
    using namespace luabind;
    module(L)
    [
        class_<CXrrTickWnd, CUIWindow>("XrrTickWnd")
            .def(constructor<u32, pcstr>())
    ];
}
