#include "stdafx.h"
#include "xrr_wounded_view.h"

#include "../core/xrr_engine_bridge.h"

#include "Actor.h"
#include "ActorEffector.h"
#include "CustomDevice.h"
#include "Inventory.h"
#include "player_hud.h"
#include "../../xrSound/Sound.h"

namespace
{
constexpr ECamEffectorType XRR_RESCUE_SHAKE_EFF = ECamEffectorType(7788);
constexpr ECamEffectorType XRR_RESCUE_ZOOM_EFF  = ECamEffectorType(7789);

constexpr pcstr XRR_RESCUE_HANDS_ANM = "anm_rescue";
constexpr pcstr XRR_RESCUE_SHAKE_ANM = "camera_effects\\xrr_leer_rescue_cam.anm";
constexpr pcstr XRR_RESCUE_SOUND     = "xrr_rescue\\xrr_rescue";

constexpr float XRR_ZOOM_MAX_DIST = 3.f;
constexpr float XRR_ZOOM_GAP      = 0.6f;   // kept between the camera and the crosshair hit
const float     XRR_ZOOM_PITCH    = deg2rad(25.f);
constexpr float XRR_ZOOM_IN_S     = 1.f;
constexpr float XRR_ZOOM_OUT_S    = 0.5f;

bool  s_active       = false;
bool  s_hid_detector = false;

// The zoom effector is owned and deleted by the camera manager; it shares its state
// through these instead of being looked up, since GetCamEffector misses one still
// in the deferred list.
bool  s_zoom_alive   = false;
float s_zoom_dist    = 0.f;
float s_phase        = 0.f;   // 0..1, linear in time
float s_hud_fov      = 0.f;   // 0 = the section sets none

ref_sound s_snd;
bool      s_snd_loaded = false;

float smooth(float t) { return t * t * (3.f - 2.f * t); }

CCustomDevice* detector(CActor* actor)
{
    return smart_cast<CCustomDevice*>(actor->inventory().ItemFromSlot(DETECTOR_SLOT));
}

// Relative to whatever the camera already is, so bobbing, hit shakes and the
// rescue .anm compose with it.
class CXrrRescueZoom : public CEffectorCam
{
public:
    CXrrRescueZoom() : CEffectorCam(XRR_RESCUE_ZOOM_EFF, flt_max) { s_zoom_alive = true; }
    ~CXrrRescueZoom() override
    {
        s_zoom_alive = false;
        s_phase      = 0.f;
    }

    BOOL ProcessCam(SCamEffectorInfo& info) override
    {
        const float dt = Device.fTimeDelta;
        s_phase = s_active ? _min(s_phase + dt / XRR_ZOOM_IN_S, 1.f)
                           : _max(s_phase - dt / XRR_ZOOM_OUT_S, 0.f);
        if (!s_active && s_phase <= 0.f) return FALSE;

        const float k = smooth(s_phase);
        info.p.mad(info.d, s_zoom_dist * k);

        // Pitch up about the camera's right axis.
        const float c = _cos(XRR_ZOOM_PITCH * k);
        const float s = _sin(XRR_ZOOM_PITCH * k);
        const Fvector d = info.d;
        const Fvector n = info.n;
        info.d.mul(d, c).mad(n, s);
        info.n.mul(n, c).mad(d, -s);
        return TRUE;
    }
};

void stop_hands_and_sound()
{
    if (g_player_hud && g_player_hud->script_anim_part != u8(-1))
        g_player_hud->StopScriptAnim();
    if (s_snd._feedback())
        s_snd.stop();
}

} // namespace

bool xrr_wounded_view_can_start()
{
    return g_player_hud && g_player_hud->allow_script_anim();
}

void xrr_wounded_view_start(pcstr hud_section, float pick_range)
{
    CActor* actor = g_actor;
    if (!actor || !g_player_hud || s_active) return;
    s_active = true;

    // The detector shares the left hand with the clip.
    if (CCustomDevice* dev = detector(actor))
        if (dev->GetState() != CHUDState::eHidden)
        {
            dev->ForceHide();
            s_hid_detector = true;
        }

    g_player_hud->script_anim_play(1, hud_section, XRR_RESCUE_HANDS_ANM, false, 1.f);
    s_hud_fov = READ_IF_EXISTS(pSettings, r_float, hud_section, "hud_fov", 0.f);

    if (!s_snd_loaded)
    {
        s_snd.create(XRR_RESCUE_SOUND, st_Effect, sg_SourceType);
        s_snd_loaded = true;
    }
    if (s_snd._handle())
        s_snd.play(nullptr, sm_2D);

    CAnimatorCamEffector* shake = xr_new<CAnimatorCamEffector>();
    shake->SetType(XRR_RESCUE_SHAKE_EFF);
    shake->SetCyclic(false);
    shake->Start(XRR_RESCUE_SHAKE_ANM);
    actor->Cameras().AddCamEffector(shake);

    // Added after the shake: relative effectors are push-fronted, so the zoom runs
    // first and the shake lands on the zoomed camera. A re-arm during the ease-out
    // keeps the live one, so the camera climbs back from where it is.
    s_zoom_dist = clampr(pick_range - XRR_ZOOM_GAP, 0.f, XRR_ZOOM_MAX_DIST);
    if (!s_zoom_alive)
        actor->Cameras().AddCamEffector(xr_new<CXrrRescueZoom>());
}

void xrr_wounded_view_stop()
{
    if (!s_active) return;
    s_active = false;
    stop_hands_and_sound();

    CActor* actor = g_actor;
    if (actor)
        actor->Cameras().RemoveCamEffector(XRR_RESCUE_SHAKE_EFF);
    // After the clip stops: allow_activation refuses the device while it runs.
    if (s_hid_detector && actor && actor->g_Alive())
        if (CCustomDevice* dev = detector(actor))
            if (dev->GetState() == CHUDState::eHidden)
                dev->ShowDevice(true);
    s_hid_detector = false;
}

void xrr_wounded_view_forget()
{
    stop_hands_and_sound();   // g_player_hud outlives the actor
    s_active       = false;
    s_hid_detector = false;
    s_zoom_alive   = false;
    s_phase        = 0.f;
}

float xrr_wounded_rescue_hud_fov(CActor* actor, float fov)
{
    if (s_phase <= 0.f || s_hud_fov <= 0.f || actor != g_actor) return fov;
    return fov + (s_hud_fov - fov) * smooth(s_phase);
}
