#include "stdafx.h"
#include "pch_script.h"

#include "xrRazom/core/xrr_engine_bridge.h"
#include "xrRazom/sync/xrr_wounded.h"

#include "HUDManager.h"
#include "Level.h"
#include "string_table.h"
#include "xr_level_controller.h"
#include "ui_base.h"

// Wounded / rescue HUD: the downed player's own hint, and the rescuer's prompt,
// which is the engine's hold prompt (CHoldProgress). Typography copies vanilla's
// maingame.xml `quick_info` line; the hint sits above it so quick_info never covers it.

namespace {

constexpr u32 HINT_COLOR = 0xffd05050;
constexpr u32 NEED_COLOR = 0xffd0a050;

constexpr float PROMPT_Y_UI = 670.f;       // maingame.xml quick_info y
constexpr float HINT_Y_UI   = 600.f;

pcstr use_key_name()
{
    const _binding& binding = g_key_bindings[kUSE];
    if (binding.m_keyboard[0] && !binding.m_keyboard[0]->key_local_name.empty())
        return binding.m_keyboard[0]->key_local_name.c_str();
    return "F";
}

void draw_line(float y_ui, u32 color, pcstr text)
{
    CGameFont* font = UI().Font().pFontGraffiti22Russian;
    if (!font) return;
    font->SetAligment(CGameFont::alCenter);
    font->SetColor(color);
    // CGameFont::Out is printf-style: text goes through "%s".
    font->Out(Device.dwWidth * 0.5f, Device.dwHeight * (y_ui / UI_BASE_HEIGHT), "%s", text);
}

} // namespace

// Runs just before the engine draws its hold prompt, so the rescue prompt replaces
// a script's prompt on the same frame, and the wounded and need-medkit lines hide it.
void xrr_render_wounded()
{
    PROF_EVENT("xrr::wounded");
    if (!g_pGameLevel) return;

    CHoldProgress& hold = HUD().HoldProgress();

    if (xrr_wounded_local())
    {
        hold.Hide();
        draw_line(HINT_Y_UI, HINT_COLOR,
                  CStringTable().translate("st_xrr_wounded_hint").c_str());
        return;
    }

    const XrrRescueHud hud = xrr_wounded_rescue_hud();
    if (!hud.valid_target) return;

    if (!hud.has_medkit)
    {
        hold.Hide();
        draw_line(PROMPT_Y_UI, NEED_COLOR,
                  CStringTable().translate("st_xrr_rescue_need_medkit").c_str());
        return;
    }

    string256 prompt;
    xr_sprintf(prompt, CStringTable().translate("st_xrr_rescue_hold").c_str(), use_key_name());
    hold.Show(prompt, hud.progress);
}
