#include "stdafx.h"
#include "xrr_proxy_stalker.h"
#include "stalker_animation_manager.h"
#include "../Include/xrRender/KinematicsAnimated.h"

void CProxyStalker::play_peer_anim(pcstr motion, u8 flags, float duration_sec)
{
    IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(Visual());
    if (!K) return;

    if (flags & 0x08)
    {
        cancel_peer_anim();
        return;
    }

    MotionID m = K->ID_Cycle_Safe(motion);
    if (!m.valid())
    {
        Msg("![xrRazom] play_peer_anim: unknown motion '%s' on proxy id=%u", motion, ID());
        return;
    }

    m_anim_flags       = flags;
    m_anim_deadline_ms = Device.dwTimeGlobal + u32(duration_sec * 1000.f);

    if (flags & 0x04)
    {
        u32 len = std::min(xr_strlen(motion), u32(63));
        std::memcpy(m_anim_name, motion, len);
        m_anim_name[len] = '\0';
    }
    else
    {
        m_anim_name[0] = '\0';
    }

    bool hand_usage = (flags & 0x01) != 0;
    animation().add_script_animation(motion, hand_usage, false);
}

void CProxyStalker::cancel_peer_anim()
{
    if (m_anim_deadline_ms == 0) return;
    m_anim_deadline_ms = 0;
    m_anim_flags       = 0;
    m_anim_name[0]     = '\0';
    animation().clear_script_animations();
}
