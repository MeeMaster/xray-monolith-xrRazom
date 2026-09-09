#pragma once
#include "xrCore/_stl_extensions.h"  // xr_string

struct XrrPendingJoin
{
    // The destination (LOAD_LEVEL). Health is WORLD_CREATE's and arrives after.
    void set(pcstr lvl, u32 lvid, u32 gvid, float x, float y, float z)
    {
        level = lvl ? lvl : "";
        m_lvid = lvid;  m_gvid = gvid;
        m_x = x;  m_y = y;  m_z = z;
    }
    void set_health(float health) { m_health = health; }

    void   clear()         { level.clear(); m_lvid = 0; m_gvid = 0; m_x = m_y = m_z = 0.f; m_health = 1.f; }
    bool   has()     const { return !level.empty(); }
    u32    gvid()    const { return m_gvid; }
    u32    lvid()    const { return m_lvid; }
    float  x()      const { return m_x; }
    float  y()      const { return m_y; }
    float  z()      const { return m_z; }
    // Host-authoritative actor health for the join, seeded onto the actor's CSE
    // by xrr_override_actor_level so CEntity::net_Spawn applies it after
    // CEntityAlive::net_Spawn's conditions().reinit(). 1.0 = fresh character.
    float  health() const { return m_health; }

    xr_string level;

private:
    u32   m_lvid{ 0 };
    u32   m_gvid{ 0 };
    float m_x{ 0.f };
    float m_y{ 0.f };
    float m_z{ 0.f };
    float m_health{ 1.f };
};
