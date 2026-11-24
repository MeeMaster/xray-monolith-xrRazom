#include "stdafx.h"
#include "xrr_mounted_gun_sync.h"
#include "xrr_vehicle_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_send.h"
#include "../net/xrr_dispatch_ctx.h"
#include "../net/xrr_host_clock.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "../core/xrr_lifetime.h"
#include "Level.h"
#include "Actor.h"
#include "Car.h"
#include "CarWeapon.h"
#include <algorithm>

static constexpr u32 EMIT_PERIOD_MS  = 100;
static constexpr u32 FIRE_TIMEOUT_MS = 1000;
static constexpr u8  FLAG_FIRING     = 0x1;
static constexpr size_t STAMP_OFFSET = 1;  // type byte

// Follows the car guns' spawn and destroy, not declared: a solo world after a session keeps them.
static xr_vector<u16> s_guns;

struct MountedGunLevelState
{
    // id → time of the last snapshot that had the replayed gun firing.
    xr_hash_map<u16, u32> firing;
    // Peer: per gun, on the host's clock alone, as the host restamps what it relays.
    xr_hash_map<u16, XrrStampGate> heard;
    u32 emit_accum = 0;
};
static XrrPerLevel<MountedGunLevelState> s_level;

struct DriverStream
{
    u64          driver = 0;
    XrrStampGate gate;  // on this driver's clock
};

struct HostMountedGunLevelState
{
    // Guns a peer driver's stream has activated here.
    xr_vector<u16> replayed;
    xr_hash_map<u16, DriverStream> heard;
    u32  sent_ms  = 0;
    bool sent_any = false;
};
static XrrPerLevel<HostMountedGunLevelState> s_host_level;

static XrrWriter     s_writer;
static xr_vector<u8> s_relay;

static CCar* car_of(u16 id)
{
    return g_pGameLevel ? smart_cast<CCar*>(Level().Objects.net_Find(id)) : nullptr;
}

static void cease_fire(u16 id)
{
    if (CCar* car = car_of(id))
        car->Action(CCarWeapon::eWpnFire, 0);
}

static void erase_id(xr_vector<u16>& ids, u16 id)
{
    ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
}

static void write_gun(XrrWriter& writer, u16 id, bool firing, float heading, float pitch)
{
    writer.w_u16(id);
    writer.w_u8(firing ? FLAG_FIRING : 0);
    writer.w_f32(heading);
    writer.w_f32(pitch);
}

// Engine bridge

void xrr_on_car_weapon_spawn(u16 id)
{
    s_guns.push_back(id);
}

void xrr_on_car_weapon_destroy(u16 id)
{
    erase_id(s_guns, id);
    erase_id(s_host_level->replayed, id);
    s_host_level->heard.erase(id);
    s_level->firing.erase(id);
    s_level->heard.erase(id);
}

bool xrr_local_actor_mans(CHolderCustom* holder)
{
    if (!g_pGameLevel || !holder) return false;
    CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
    if (!actor || actor->Holder() != holder) return false;
    CCar* car = holder->cast_car();
    return !car || car->SeatOf(actor) == 0;
}

// Only actors sit in a car, so on the host any other holder is a remote player's avatar.
bool xrr_car_gun_authority(CHolderCustom* holder)
{
    XrrHost* host = xrr_host();
    if (!host && !xrr_peer()) return true;
    if (xrr_local_actor_mans(holder)) return true;
    return host && holder && !holder->Engaged();
}

u16 xrr_car_gun_shooter(CGameObject* car)
{
    CCar* vehicle = smart_cast<CCar*>(car);
    return vehicle ? vehicle->Initiator() : car->ID();
}

// Network

// Host: every snapshot it sends or relays. Strictly ascending, so two relays in one frame both pass
// a peer's gate.
static u32 next_send_stamp()
{
    HostMountedGunLevelState& state = *s_host_level;
    const u32 now = Device.dwTimeGlobal;
    state.sent_ms  = state.sent_any && xrr_ms_diff(now, state.sent_ms) <= 0 ? state.sent_ms + 1 : now;
    state.sent_any = true;
    return state.sent_ms;
}

void xrr_mounted_gun_host_tick(XrrHost& host, u32 dt_ms)
{
    if (!host.net.has_active_peers()) return;

    s_level->emit_accum += dt_ms;
    if (s_level->emit_accum < EMIT_PERIOD_MS) return;
    s_level->emit_accum %= EMIT_PERIOD_MS;

    if (!g_pGameLevel || s_guns.empty()) return;

    XrrWriter writer;
    writer.w_u32(next_send_stamp());
    const size_t count_off = writer.buf.size();
    writer.w_u8(0);
    u8 count = 0;

    for (u16 id : s_guns)
    {
        CCar* car = car_of(id);
        bool  firing;
        float heading, pitch;
        // A peer driver's gun is relayed from that driver's stream.
        if (!car || !xrr_car_gun_authority(car) || !car->xrr_weapon_state(firing, heading, pitch)) continue;

        write_gun(writer, id, firing, heading, pitch);
        if (++count == 0xFF) break;
    }

    if (count == 0) return;
    writer.buf[count_off] = count;
    xrr_send_unreliable(host, XrrMsgType::MOUNTED_GUN_STATE, writer.buf);
}

void xrr_mounted_gun_peer_tick(XrrPeer& peer, u32 dt_ms)
{
    s_level->emit_accum += dt_ms;
    if (s_level->emit_accum < EMIT_PERIOD_MS) return;
    s_level->emit_accum %= EMIT_PERIOD_MS;

    CActor* actor = Actor();
    CHolderCustom* holder = actor ? actor->Holder() : nullptr;
    CCar* car = holder ? holder->cast_car() : nullptr;
    bool  firing;
    float heading, pitch;
    if (!car || car->SeatOf(actor) != 0 || !car->xrr_weapon_state(firing, heading, pitch)) return;

    s_writer.buf.clear();
    s_writer.w_u32(Device.dwTimeGlobal);
    s_writer.w_u8(1);
    write_gun(s_writer, car->ID(), firing, heading, pitch);
    xrr_send_unreliable(peer, XrrMsgType::MOUNTED_GUN_STATE, s_writer.buf);
}

// False drops the snapshot.
static bool read_gun_head(XrrReader& rd, u32& stamp, u8& count)
{
    stamp = rd.r_u32();
    count = rd.r_u8();
    if (!rd.good() || !g_pGameLevel) return false;

    // A snapshot that sat in the queue through a level load would start a burst
    // the shooter finished seconds ago.
    return xrr_msg_queue_wait_ms() <= FIRE_TIMEOUT_MS;
}

struct GunEntry
{
    u16   id;
    bool  firing;
    float heading;
    float pitch;
};

static bool read_gun(XrrReader& rd, GunEntry& gun)
{
    gun.id      = rd.r_u16();
    gun.firing  = (rd.r_u8() & FLAG_FIRING) != 0;
    gun.heading = rd.r_f32();
    gun.pitch   = rd.r_f32();
    return rd.good();
}

// False for a gun this machine owns: the replay tick hands it back.
static bool replay_gun(CCar* car, const GunEntry& gun, u32 now)
{
    if (!car || xrr_car_gun_authority(car)) return false;

    car->Action(CCarWeapon::eWpnActivate, 1);
    car->SetParam(CCarWeapon::eWpnDesiredDir, Fvector2().set(gun.heading, gun.pitch));
    car->Action(CCarWeapon::eWpnFire, gun.firing ? 1 : 0);

    if (gun.firing) s_level->firing[gun.id] = now;
    else            s_level->firing.erase(gun.id);
    return true;
}

void xrr_handle_mounted_gun_state(XrrUp& up)
{
    u32 stamp;
    u8  count;
    if (!read_gun_head(up.rd, stamp, count)) return;
    const u32 now = Device.dwTimeGlobal;
    xr_vector<u16>& replayed = s_host_level->replayed;
    for (u8 i = 0; i < count; ++i)
    {
        GunEntry gun;
        if (!read_gun(up.rd, gun)) return;

        CCar* car = car_of(gun.id);
        // Only the player driving that car aims its gun; a lost seat race and a former
        // driver's late snapshot end here.
        if (!car || !xrr_vehicle_sender_drives(up.host, up.sender, car)) return;
        DriverStream& stream = s_host_level->heard[gun.id];
        // A seat swap can land inside one frame, before the replay tick drops the gun.
        if (stream.driver != up.sender) stream = DriverStream{ up.sender };
        if (!stream.gate.accept(stamp)) return;
        if (!replay_gun(car, gun, now)) continue;

        if (std::find(replayed.begin(), replayed.end(), gun.id) == replayed.end())
            replayed.push_back(gun.id);
    }

    s_relay.assign(up.raw.begin(), up.raw.end());
    const u32 relay_stamp = next_send_stamp();
    for (u32 i = 0; i < 4; ++i)
        s_relay[STAMP_OFFSET + i] = u8(relay_stamp >> (8 * i));
    xrr_relay_unreliable(up.host, up.conn, s_relay, xrr_msg_reach(XrrMsgType::MOUNTED_GUN_STATE));
}

void xrr_handle_mounted_gun_state(XrrDown& down)
{
    u32 stamp;
    u8  count;
    if (!read_gun_head(down.rd, stamp, count)) return;
    const u32 now = Device.dwTimeGlobal;
    for (u8 i = 0; i < count; ++i)
    {
        GunEntry gun;
        if (!read_gun(down.rd, gun)) return;
        if (!s_level->heard[gun.id].accept(stamp)) continue;
        replay_gun(car_of(gun.id), gun, now);
    }
}

// Both sides, every live frame. A replayed gun the stream went quiet on stops firing and
// stays active, so its barrel finishes turning to the last direction given.
void xrr_mounted_gun_replay_tick()
{
    // Host: the driver left or the host actor took the seat. Off, or the host's stream
    // would carry the driver's last word over whatever the driver's own copy now shows.
    xr_vector<u16>& replayed = s_host_level->replayed;
    xr_hash_map<u16, u32>& firing = s_level->firing;
    for (size_t i = 0; i < replayed.size();)
    {
        const u16 id = replayed[i];
        CCar* car = car_of(id);
        if (car && !xrr_car_gun_authority(car)) { ++i; continue; }
        if (car) car->Action(CCarWeapon::eWpnActivate, 0);
        firing.erase(id);
        // The next driver may be the same player on a relaunched clock.
        s_host_level->heard.erase(id);
        replayed.erase(replayed.begin() + i);
    }

    const u32 now = Device.dwTimeGlobal;
    for (auto it = firing.begin(); it != firing.end();)
    {
        CCar* car = car_of(it->first);
        // Peer: the local actor took the seat; one stop, then the trigger is the player's.
        if (car && now - it->second <= FIRE_TIMEOUT_MS && !xrr_car_gun_authority(car)) { ++it; continue; }
        if (car) car->Action(CCarWeapon::eWpnFire, 0);
        it = firing.erase(it);
    }
}

// No clear: the containers are level state and reset after this step.
void xrr_mounted_gun_end_level()
{
    for (u16 id : s_host_level->replayed)
        if (CCar* car = car_of(id)) car->Action(CCarWeapon::eWpnActivate, 0);
    for (auto& kv : s_level->firing)
        cease_fire(kv.first);
}
