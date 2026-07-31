#include "stdafx.h"
#include "pch_script.h"

#include "xrRazom/core/xrr_engine_bridge.h"
#include "xrRazom/sync/xrr_wounded.h"

#include "Level.h"
#include "string_table.h"
#include "xr_level_controller.h"
#include "ui_base.h"
#include "UIStaticItem.h"

// Wounded / rescue HUD overlay (docs/plans/xrr_wounded_rescue.md §4, §6).
// Two layers, both font/quad draws in CHUDManager::RenderUI next to
// xrr_render_tags:
//   • the wounded player's own-screen hint;
//   • the rescuer's "Hold [F] to rescue" prompt + bottom-to-top progress ring
//     around the crosshair.

namespace {

constexpr u32 HINT_COLOR   = 0xffd05050;
constexpr u32 PROMPT_COLOR = 0xffe6e6e6;
constexpr u32 NEED_COLOR   = 0xffd0a050;

// Placeholder ring art under gamedata/textures/ui — an outline ring plus a
// filled variant; the fill is cropped bottom-to-top by hold progress.
constexpr pcstr TEX_RING      = "ui\\ui_xrr_rescue_ring";
constexpr pcstr TEX_RING_FILL = "ui\\ui_xrr_rescue_ring_fill";
constexpr float TEX_DIM       = 64.f;   // texture dimensions
constexpr float RING_SIZE_UI  = 36.f;   // on-screen quad size (1024×768 UI space)

CUIStaticItem* s_ring      = nullptr;
CUIStaticItem* s_ring_fill = nullptr;

CUIStaticItem* get_quad(CUIStaticItem*& slot, pcstr tex)
{
    if (!slot)
    {
        slot = xr_new<CUIStaticItem>();
        slot->CreateShader(tex);
        slot->SetTextureRect(Frect().set(0.f, 0.f, TEX_DIM, TEX_DIM));
        slot->SetSize(Fvector2().set(RING_SIZE_UI, RING_SIZE_UI));
        slot->SetColor(0xffffffff);
    }
    return slot;
}

pcstr use_key_name()
{
    const _binding& b = g_key_bindings[kUSE];
    if (b.m_keyboard[0] && !b.m_keyboard[0]->key_local_name.empty())
        return b.m_keyboard[0]->key_local_name.c_str();
    return "F";
}

void draw_centered(CGameFont* f, float px, float py, u32 color, pcstr text)
{
    f->SetAligment(CGameFont::alCenter);
    f->SetColor(color);
    // CGameFont::Out is printf-style varargs — user-visible strings go
    // through an explicit "%s".
    f->Out(px, py, "%s", text);
}

} // namespace

void xrr_render_wounded()
{
    if (!g_pGameLevel) return;

    CGameFont* pFont = UI().Font().pFontLetterica16Russian;
    if (!pFont) return;

    // Own-screen hint (also live solo under the xrr_wounded_debug gate).
    if (xrr_wounded_local())
    {
        draw_centered(pFont, Device.dwWidth * 0.5f, Device.dwHeight * 0.78f, HINT_COLOR,
                      CStringTable().translate("st_xrr_wounded_hint").c_str());
        return;   // a downed player never sees the rescuer prompt
    }

    const XrrRescueHud hud = xrr_wounded_rescue_hud();
    if (!hud.valid_target) return;

    const float cx = Device.dwWidth * 0.5f;
    const float cy = Device.dwHeight * 0.5f;

    if (!hud.has_medkit)
    {
        draw_centered(pFont, cx, cy + 48.f, NEED_COLOR,
                      CStringTable().translate("st_xrr_rescue_need_medkit").c_str());
        return;
    }

    string256 prompt;
    xr_sprintf(prompt, CStringTable().translate("st_xrr_rescue_hold").c_str(), use_key_name());
    draw_centered(pFont, cx, cy + 48.f, PROMPT_COLOR, prompt);

    // Progress ring around the crosshair: outline always, fill cropped
    // bottom-to-top by hold progress (SetTextureRect crop — no clipper API
    // on CUIStaticItem; same trick as the tag icons).
    const float ui_scale_x = UI_BASE_WIDTH / float(Device.dwWidth);
    const float ui_scale_y = UI_BASE_HEIGHT / float(Device.dwHeight);
    const float ui_cx = cx * ui_scale_x;
    const float ui_cy = cy * ui_scale_y;

    CUIStaticItem* ring = get_quad(s_ring, TEX_RING);
    ring->SetTextureRect(Frect().set(0.f, 0.f, TEX_DIM, TEX_DIM));
    ring->SetSize(Fvector2().set(RING_SIZE_UI, RING_SIZE_UI));
    ring->SetPos(ui_cx - RING_SIZE_UI * 0.5f, ui_cy - RING_SIZE_UI * 0.5f);
    ring->Render();

    const float p = hud.progress;
    if (p > 0.f)
    {
        // Texel crop keeps the fill anchored to the ring's bottom edge and
        // growing upward.
        const float crop_top = (1.f - p) * TEX_DIM;
        CUIStaticItem* fill = get_quad(s_ring_fill, TEX_RING_FILL);
        fill->SetTextureRect(Frect().set(0.f, crop_top, TEX_DIM, TEX_DIM));
        fill->SetSize(Fvector2().set(RING_SIZE_UI, RING_SIZE_UI * p));
        fill->SetPos(ui_cx - RING_SIZE_UI * 0.5f,
                     ui_cy - RING_SIZE_UI * 0.5f + (1.f - p) * RING_SIZE_UI);
        fill->Render();
    }
}

void xrr_wounded_render_destroy()
{
    xr_delete(s_ring);
    xr_delete(s_ring_fill);
}
