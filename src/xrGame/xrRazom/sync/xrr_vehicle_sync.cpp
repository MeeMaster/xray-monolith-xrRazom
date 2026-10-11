#include "stdafx.h"
#include "xrr_vehicle_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "Actor.h"
#include "Car.h"

static constexpr u16 NO_CAR = u16(-1);

// Host → claimant only: it may not sit in that car, and nobody is named as holding it.
static constexpr u64 SEAT_REFUSED = u64(-1);

// Remote player netid → the car its avatar should sit in.
static xr_hash_map<u64, u16> s_wanted;

// The last tick left an avatar seated: with s_wanted empty too, a tick has nothing to do.
static bool s_any_seated = false;

// Peer: a refused car the local actor still holds; the tick retries the eject.
static u16 s_must_leave = NO_CAR;

static void forget_wanted(u64 netid, u16 car_id)
{
    auto it = s_wanted.find(netid);
    if (it != s_wanted.end() && it->second == car_id) s_wanted.erase(it);
}

static void forget_car(u16 car_id)
{
    for (auto it = s_wanted.begin(); it != s_wanted.end();)
    {
        if (it->second == car_id) it = s_wanted.erase(it);
        else                      ++it;
    }
}

static CCar* held_car(CActor* actor)
{
    CHolderCustom* holder = actor->Holder();
    return holder ? holder->cast_car() : nullptr;
}

static CActor* avatar_of(XrrNetManager* mgr, u64 netid)
{
    const u16 id = mgr->dummies().client_id(netid);
    return id != u16(-1) ? smart_cast<CActor*>(Level().Objects.net_Find(id)) : nullptr;
}

static u64 netid_of(XrrNetManager* mgr, CActor* actor)
{
    return actor == Actor() ? mgr->get_my_snetid() : mgr->dummies().peer_netid(actor->ID());
}

// CHolderCustom::OwnerActor() is protected: find the player whose Holder() it is.
static u64 occupant_of(XrrNetManager* mgr, CCar* car)
{
    CActor* actor = Actor();
    if (actor && held_car(actor) == car) return mgr->get_my_snetid();
    for (const auto& kv : mgr->dummies().netid_to_client())
    {
        CActor* avatar = smart_cast<CActor*>(Level().Objects.net_Find(kv.second));
        if (avatar && held_car(avatar) == car) return kv.first;
    }
    return 0;
}

// Either use_HolderEx can fail (exit blocked, car destroyed); the next tick retries.
static void reconcile(CActor* avatar, u64 netid)
{
    u16 want = NO_CAR;
    if (avatar->g_Alive())
    {
        auto it = s_wanted.find(netid);
        if (it != s_wanted.end()) want = it->second;
    }

    if (CCar* held = held_car(avatar))
    {
        if (held->ID() == want) return;
        avatar->use_HolderEx(nullptr, true);
    }
    if (avatar->Holder() || want == NO_CAR) return;

    CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(want));
    if (!car || car->Engaged() || !avatar->use_HolderEx(car, true)) return;
    // attach_Actor hides the owner for the driver's first-person camera, which no observer has.
    avatar->setVisible(TRUE);
}

void xrr_vehicle_seat_send(XrrNetManager* mgr, HSteamNetConnection conn, u16 car_id, u64 occupant)
{
    XrrWriter w;
    w.w_u16(car_id);
    w.w_u64(occupant);

    if (!mgr->is_host())
        mgr->send_to_host_reliable(XrrMsgType::VEHICLE_SEAT, w.buf);
    else if (conn == k_HSteamNetConnection_Invalid)
        mgr->send_rpc_all(XrrMsgType::VEHICLE_SEAT, w.buf);
    else
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::VEHICLE_SEAT, w.buf);
}

// Engine bridge

void xrr_on_vehicle_attached(CActor* actor, CHolderCustom* holder)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !g_pGameLevel || !holder) return;
    CCar* car = holder->cast_car();
    if (!car) return;

    // A peer seats remote avatars only on the host's word.
    if (!mgr->is_host() && actor != Actor()) return;
    if (const u64 netid = netid_of(mgr, actor))
        xrr_vehicle_seat_send(mgr, k_HSteamNetConnection_Invalid, car->ID(), netid);
}

void xrr_on_vehicle_detached(CActor* actor, CHolderCustom* holder)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_session_active() || !g_pGameLevel || !holder) return;
    CCar* car = holder->cast_car();
    if (!car) return;
    const u16 car_id = car->ID();

    // A death or the car's destroy must not reseat it.
    if (actor != Actor())
        forget_wanted(mgr->dummies().peer_netid(actor->ID()), car_id);

    if (mgr->is_host() || actor == Actor())
        xrr_vehicle_seat_send(mgr, k_HSteamNetConnection_Invalid, car_id, 0);
}

// Only a destroy forgets a car: a peer may still be waiting for one that has not spawned.
void xrr_vehicle_on_car_destroyed(u16 id)
{
    forget_car(id);
}

// Network

// The tick then unseats the claimant's avatar if it already sat there.
static void refuse_seat(XrrNetManager* mgr, HSteamNetConnection sender, u64 netid, u16 car_id)
{
    forget_wanted(netid, car_id);
    xrr_vehicle_seat_send(mgr, sender, car_id, SEAT_REFUSED);
}

static void host_on_seat(XrrNetManager* mgr, HSteamNetConnection sender, u16 car_id, u64 occupant)
{
    const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
    if (!netid || (occupant && occupant != netid)) return;
    CActor* avatar = avatar_of(mgr, netid);

    if (occupant)
    {
        // Absent here means offline or being destroyed: the host owns the switch.
        CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(car_id));
        if (!car || car->CPHDestroyable::Destroyed())
        {
            Msg("![xrRazom][vehicle] peer=%llu claims car %u, %s on the host", netid, car_id,
                car ? "destroyed" : "absent");
            refuse_seat(mgr, sender, netid, car_id);
            return;
        }
        if (car->Engaged() && !(avatar && held_car(avatar) == car))
        {
            const u64 owner_netid = occupant_of(mgr, car);
            Msg("[xrRazom][vehicle] peer=%llu lost car %u to %llu", netid, car_id, owner_netid);
            if (owner_netid) xrr_vehicle_seat_send(mgr, sender, car_id, owner_netid);
            else             refuse_seat(mgr, sender, netid, car_id);
            return;
        }
        s_wanted[netid] = car_id;
    }
    else
        forget_wanted(netid, car_id);

    if (avatar) reconcile(avatar, netid);
}

static void peer_on_seat(XrrNetManager* mgr, u16 car_id, u64 occupant)
{
    CActor* actor = Actor();
    CCar* mine = actor ? held_car(actor) : nullptr;
    const bool holding = mine && mine->ID() == car_id;

    // Names no holder, so the other players' seats in that car stand.
    if (occupant == SEAT_REFUSED)
    {
        if (!holding) return;
        s_must_leave = car_id;
        actor->use_HolderEx(nullptr, true);
        return;
    }

    forget_car(car_id);
    // A vacancy never ejects the local actor: a stale one can trail its own re-entry.
    if (!occupant || occupant == mgr->get_my_snetid()) return;

    // Lost an entry race: the host seated the other player first.
    if (holding)
        actor->use_HolderEx(nullptr, true);

    s_wanted[occupant] = car_id;
}

// Peer: the edge's own eject can fail (detach_Vehicle bails when the capsule does not fit).
static void leave_lost_car()
{
    CActor* actor = Actor();
    CCar* mine = actor ? held_car(actor) : nullptr;
    if (!mine || mine->ID() != s_must_leave) s_must_leave = NO_CAR;
    if (!mine) return;

    const u16 car_id = mine->ID();
    bool lost = car_id == s_must_leave;
    for (auto it = s_wanted.begin(); !lost && it != s_wanted.end(); ++it)
        lost = it->second == car_id;
    if (lost)
        actor->use_HolderEx(nullptr, true);
}

void xrr_handle_vehicle_seat(XrrReader& rd, HSteamNetConnection sender)
{
    const u16 car_id   = rd.r_u16();
    const u64 occupant = rd.r_u64();
    XrrNetManager* mgr = XrrNetManager::get();
    if (!rd.good() || !mgr || !g_pGameLevel) return;

    if (mgr->is_host()) host_on_seat(mgr, sender, car_id, occupant);
    else                peer_on_seat(mgr, car_id, occupant);
}

void xrr_vehicle_seat_tick(XrrNetManager* mgr)
{
    if (!mgr || !g_pGameLevel) return;
    if (s_wanted.empty() && !s_any_seated && s_must_leave == NO_CAR) return;

    // First, so the winner's avatar can take the seat on this same tick.
    if (!mgr->is_host())
        leave_lost_car();

    bool any_seated = false;
    for (const auto& kv : mgr->dummies().netid_to_client())
    {
        CActor* avatar = smart_cast<CActor*>(Level().Objects.net_Find(kv.second));
        if (!avatar) continue;
        reconcile(avatar, kv.first);
        if (avatar->Holder()) any_seated = true;
    }
    s_any_seated = any_seated;
}

static void send_join_seat(XrrNetManager* mgr, HSteamNetConnection conn, CActor* actor, u64 netid)
{
    CCar* car = actor ? held_car(actor) : nullptr;
    if (car && netid)
        xrr_vehicle_seat_send(mgr, conn, car->ID(), netid);
}

// The joiner's tick seats each avatar once it has spawned there.
void xrr_vehicle_send_join(HSteamNetConnection conn)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !g_pGameLevel) return;

    send_join_seat(mgr, conn, Actor(), mgr->get_my_snetid());
    for (const auto& kv : mgr->dummies().netid_to_client())
        send_join_seat(mgr, conn, smart_cast<CActor*>(Level().Objects.net_Find(kv.second)), kv.first);
}

void xrr_vehicle_on_peer_departed(XrrNetManager* mgr, u64 netid)
{
    s_wanted.erase(netid);
    if (!mgr || !g_pGameLevel) return;

    CActor* avatar = avatar_of(mgr, netid);
    CCar* held = avatar ? held_car(avatar) : nullptr;
    if (!held) return;

    const u16 car_id = held->ID();
    avatar->use_HolderEx(nullptr, true);
    // The detach hook announced a successful exit; the release about to follow
    // frees the car on its own, so only a failed exit needs the edge here.
    if (avatar->Holder())
        xrr_vehicle_seat_send(mgr, k_HSteamNetConnection_Invalid, car_id, 0);
}

void xrr_vehicle_sync_reset()
{
    s_wanted.clear();
    s_any_seated = false;
    s_must_leave = NO_CAR;
}
