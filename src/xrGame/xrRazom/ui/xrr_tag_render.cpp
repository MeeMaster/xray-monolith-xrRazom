#include "stdafx.h"
#include "pch_script.h"

#include "xrRazom/core/xrr_engine_bridge.h"
#include "xrRazom/net/xrr_net_manager.h"
#include "xrRazom/sync/xrr_tag_sync.h"

#include "xrRazom/mirror/xrr_mirror_registry.h"

#include "Level.h"
#include "entity_alive.h"
#include "ui_base.h"
#include "UIGameCustom.h"
#include "UIStaticItem.h"

#include "../Include/xrRender/Kinematics.h"
#include "../xrEngine/vis_common.h"     // vis_data (bbox anchor fallback)

#include <unordered_map>

namespace {

constexpr u32 NICK_COLOR = 0xffe6e6e6;
constexpr u32 DIST_COLOR = 0xff909090;

// Placeholder icons shipped under gamedata/textures/ui — colour is baked into
// the DDS (yellow eye / red marker), so the quad renders untinted and real art
// is a straight file swap.
constexpr pcstr TEX_NEUTRAL = "ui\\ui_xrr_tag_neutral";
constexpr pcstr TEX_HOSTILE = "ui\\ui_xrr_tag_hostile";
constexpr float TEX_DIM = 64.f;       // placeholder texture dimensions

constexpr float ICON_SIZE_UI = 26.f;  // icon quad size in UI units (1024×768 space)

// World-space anchor lifts.
constexpr float HEAD_OFFSET_Y = 0.45f;  // above the head bone
constexpr float BBOX_OFFSET_Y = 0.30f;  // above the visual bbox top (no head bone)
constexpr float SPOT_OFFSET_Y = 0.30f;  // above the tagged surface point

CUIStaticItem* s_icon_neutral = nullptr;
CUIStaticItem* s_icon_hostile = nullptr;

// Head-bone-id cache keyed by object local id. BI_NONE means resolved-and-missing
// (monsters without a bip01_head fall back to the bbox top).
std::unordered_map<u16, u16> s_head_bone_cache;

CUIStaticItem* get_icon(bool hostile)
{
    CUIStaticItem*& slot = hostile ? s_icon_hostile : s_icon_neutral;
    if (!slot)
    {
        slot = xr_new<CUIStaticItem>();
        slot->CreateShader(hostile ? TEX_HOSTILE : TEX_NEUTRAL);
        slot->SetTextureRect(Frect().set(0.f, 0.f, TEX_DIM, TEX_DIM));
        slot->SetSize(Fvector2().set(ICON_SIZE_UI, ICON_SIZE_UI));
        slot->SetColor(0xffffffff);
    }
    return slot;
}

u16 resolve_head_bone(CObject* obj)
{
    auto it = s_head_bone_cache.find(obj->ID());
    if (it != s_head_bone_cache.end())
        return it->second;

    IKinematics* K = smart_cast<IKinematics*>(obj->Visual());
    if (!K) return BI_NONE;

    const u16 head = K->LL_BoneID("bip01_head");
    s_head_bone_cache[obj->ID()] = head;
    return head;
}

// World-space point the tag floats over: head bone for humanoids, visual bbox
// top for everything else (mutants without bip01_head).  Caller guarantees
// obj->Visual() is non-null.
Fvector entity_anchor(CObject* obj)
{
    IKinematics* K = smart_cast<IKinematics*>(obj->Visual());
    const u16 head_bone = K ? resolve_head_bone(obj) : BI_NONE;
    if (K && head_bone != BI_NONE)
    {
        K->CalculateBones();
        Fmatrix M;
        M.mul(obj->XFORM(), K->LL_GetTransform(head_bone));
        Fvector anchor = M.c;
        anchor.y += HEAD_OFFSET_Y;
        return anchor;
    }
    Fvector anchor = obj->Position();
    anchor.y += obj->Visual()->getVisData().box.max.y + BBOX_OFFSET_Y;
    return anchor;
}

// Strict host_id → local CObject resolution.  Deliberately NOT
// xrr_resolve_aim_target: its identity fallback (net_Find(host_id) on the
// peer) can hit an unrelated local object whose id happens to collide — the
// same id-collision class the world-item removes had to drop.  A tag on an
// unresolvable entity just doesn't render this frame.
CObject* resolve_tag_entity(XrrNetManager* mgr, u16 host_id)
{
    if (mgr->is_host())
        return Level().Objects.net_Find(host_id);
    const u16 cid = mgr->mirrors().client_id(host_id);
    return (cid != u16(-1)) ? Level().Objects.net_Find(cid) : nullptr;
}

// World → screen pixels.  False when behind the camera or off-screen.
bool project_point(const Fvector& world, float& out_x, float& out_y)
{
    Fvector4 v_res;
    Device.mFullTransform.transform(v_res, world);
    if (v_res.z < 0 || v_res.w < 0) return false;
    if (v_res.x < -1.f || v_res.x > 1.f || v_res.y < -1.f || v_res.y > 1.f) return false;

    out_x = (1.f + v_res.x) / 2.f * Device.dwWidth;
    out_y = (1.f - v_res.y) / 2.f * Device.dwHeight;
    return true;
}

} // namespace

void xrr_render_tags()
{
    xr_vector<XrrTag>& tags = xrr_tags();
    if (tags.empty()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active()) return;
    if (!g_pGameLevel) return;

    // Same mixed-case font the nameplates use (pFontArial14 is uppercase-only).
    CGameFont* pFont = UI().Font().pFontLetterica16Russian;
    if (!pFont) return;
    const float line_h = pFont->GetHeight();

    const u32 now = Device.dwTimeGlobal;

    for (auto it = tags.begin(); it != tags.end();)
    {
        // Prune: expiry, and entity tags whose target died.  An entity that
        // merely doesn't resolve right now (mirror not yet spawned during the
        // join race, NPC switched offline) keeps its tag but skips rendering —
        // it reappears when the entity comes back.  Render and the registry
        // mutations all run on the main thread, so erasing here is safe.
        bool drop = it->expire_at && now >= it->expire_at;

        Fvector anchor{};
        bool have_anchor = false;
        if (!drop)
        {
            if (it->kind == 1)
            {
                CObject* obj = resolve_tag_entity(mgr, it->host_id);
                if (obj && !obj->getDestroy())
                {
                    CEntityAlive* alive = smart_cast<CEntityAlive*>(obj);
                    if (alive && !alive->g_Alive())
                        drop = true;            // died — the tag dies with it
                    else if (alive && obj->Visual())
                    {
                        anchor = entity_anchor(obj);
                        have_anchor = true;
                    }
                }
            }
            else
            {
                anchor = it->pos;
                anchor.y += SPOT_OFFSET_Y;
                have_anchor = true;
            }
        }
        if (drop)
        {
            it = tags.erase(it);
            continue;
        }

        float px = 0.f, py = 0.f;
        if (have_anchor && project_point(anchor, px, py))
        {
            // Icon sits with its bottom edge on the anchor (UI-space coords).
            const float ui_x = px * (UI_BASE_WIDTH / float(Device.dwWidth));
            const float ui_y = py * (UI_BASE_HEIGHT / float(Device.dwHeight));
            CUIStaticItem* icon = get_icon(it->hostile != 0);
            icon->SetPos(ui_x - ICON_SIZE_UI * 0.5f, ui_y - ICON_SIZE_UI);
            icon->Render();

            string32 dist_buf;
            const int dist = int(Device.vCameraPosition.distance_to(anchor));
            xr_sprintf(dist_buf, "%dm", dist);

            // CGameFont::Out is printf-style varargs — nicknames go through
            // an explicit "%s" (see the nameplate crash note).
            pFont->SetAligment(CGameFont::alCenter);
            pFont->SetColor(NICK_COLOR);
            pFont->Out(px, py + 2.f, "%s", it->nick.c_str());
            pFont->SetColor(DIST_COLOR);
            pFont->Out(px, py + 2.f + line_h, "%s", dist_buf);
        }
        ++it;
    }
}

void xrr_tag_render_destroy()
{
    xr_delete(s_icon_neutral);
    xr_delete(s_icon_hostile);
    s_head_bone_cache.clear();
}
