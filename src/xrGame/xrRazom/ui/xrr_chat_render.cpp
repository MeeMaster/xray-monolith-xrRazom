#include "stdafx.h"
#include "pch_script.h"

#include "xrRazom/core/xrr_engine_bridge.h"
#include "xrRazom/net/xrr_net_manager.h"
#include "xrRazom/sync/xrr_chat.h"

#include "ui_base.h"

namespace {

constexpr u32 NICK_COLOR = 0x00ffe060;   // soft yellow (alpha applied per-line)
constexpr u32 TEXT_COLOR = 0x00e6e6e6;   // off-white   (alpha applied per-line)

// Lines shown at once: a quiet HUD ticker when closed, a fuller scrollback
// while the input box is open and you want to read context.
constexpr u32 MAX_LINES_PASSIVE = 6;
constexpr u32 MAX_LINES_OPEN    = 12;

// Passive (input closed) line visibility: fully lit for LIFETIME-FADE, then a
// linear fade tail.  Ignored while the box is open (everything stays lit).
constexpr u32 LINE_LIFETIME_MS = 12000;
constexpr u32 LINE_FADE_MS     = 2000;

u8 fade_alpha(u32 age_ms)
{
    if (age_ms >= LINE_LIFETIME_MS) return 0;
    const u32 fade_start = LINE_LIFETIME_MS - LINE_FADE_MS;
    if (age_ms <= fade_start) return 255;
    const float t = float(LINE_LIFETIME_MS - age_ms) / float(LINE_FADE_MS);
    return u8(t * 255.f);
}

inline u32 with_alpha(u32 rgb, u8 a) { return (u32(a) << 24) | (rgb & 0x00ffffff); }

} // namespace

// Bottom-left chat overlay.  Nick in yellow, message in white; recent lines
// fade out when the input box is closed, full scrollback while it is open.
// Never touches GNS or Lua from the render slot.
void xrr_render_chat()
{
    xr_vector<XrrChatLine>& lines = xrr_chat_lines();
    if (lines.empty()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;

    // Same mixed-case font the nameplates/tags use (pFontArial14 is upper-only).
    CGameFont* pFont = UI().Font().pFontLetterica16Russian;
    if (!pFont) return;
    const float line_h = pFont->GetHeight() * 1.05f;

    const bool open = xrr_chat_input_open();
    const u32  now  = Device.dwTimeGlobal;

    // Left anchor, just below screen-centre so occasional PDA tips (top-right)
    // and bottom HUD elements don't overlap chat.  History draws upward from
    // `bottom`; the Lua input box (chatbox.xml) sits just below it — keep the
    // 0.60 here in step with the edit box `y` in chatbox.xml.
    const float x      = float(Device.dwWidth)  * 0.015f;
    const float bottom = float(Device.dwHeight) * 0.60f;

    // Most-recent window, then drop expired lines (passive mode only).
    const u32    max_shown = open ? MAX_LINES_OPEN : MAX_LINES_PASSIVE;
    const size_t total     = lines.size();
    const size_t start     = (total > max_shown) ? (total - max_shown) : 0;

    xr_vector<size_t> visible;
    for (size_t i = start; i < total; ++i)
    {
        if (!open && (now - lines[i].received_at) >= LINE_LIFETIME_MS)
            continue;
        visible.push_back(i);
    }
    if (visible.empty()) return;

    pFont->SetAligment(CGameFont::alLeft);

    float y = bottom - line_h * float(visible.size());
    for (const size_t idx : visible)
    {
        const XrrChatLine& ln = lines[idx];
        const u8 a = open ? 255 : fade_alpha(now - ln.received_at);

        // Nick first, then the message offset by the nick's rendered width.
        // CGameFont::Out is printf-style — user text always goes through "%s".
        pFont->SetColor(with_alpha(NICK_COLOR, a));
        pFont->Out(x, y, "%s: ", ln.nick.c_str());

        string256 nick_buf;
        xr_sprintf(nick_buf, "%s: ", ln.nick.c_str());
        const float text_x = x + pFont->SizeOf_(nick_buf);

        pFont->SetColor(with_alpha(TEXT_COLOR, a));
        pFont->Out(text_x, y, "%s", ln.text.c_str());

        y += line_h;
    }
}
