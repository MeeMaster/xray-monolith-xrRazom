#pragma once
#include "xrr_net_rpc.h"            // XrrRawMessage (the deferred LOAD_LEVEL backlog)
#include "xrCore/_stl_extensions.h" // xr_string

// One peer's entry into a world, the STATE only: from the frame something asks the
// engine for a new one to the frame it is live with its join bulk landed. A file
// static in xrr_rpc_join.cpp, reached through xrr_world_entry(). Session-scoped
// except where a comment says otherwise; end_session clears it via xrr_world_entry_reset().
struct XrrWorldEntry
{
    // ── Pending join ─────────────────────────────────────────────────────────

    // Host-authoritative actor health for this world entry, delivered on
    // WORLD_CREATE (SHOW_START's brand-new character seeds 1.0). It lives here
    // and not in XrrPendingJoin because the two arrive on different messages and
    // are consumed at different seams: the destination is consumed inside the
    // connect (xrr_relocate_join_actor, which clears the pending join), while
    // WORLD_CREATE only lands in the boot hold that follows it. Seeded onto the
    // actor's CSE at the world step by xrr_seed_join_health.
    void  set_join_health(float v) { m_join_health = v; }
    float join_health() const      { return m_join_health; }

    // Armed by xrr_relocate_join_actor when it actually relocated an actor, and
    // consumed once by the health seed at the world step — the two halves of one
    // operation, which the boot hold sits between. It keeps the health seed on
    // exactly the builds the relocation ran for: a level load that relocated
    // nothing (solo, host, a peer's plain cross-level transition) owns its
    // actor's health already and must not have it overwritten.
    void arm_join_relocated()  { m_join_relocated = true; }
    bool take_join_relocated() { const bool v = m_join_relocated; m_join_relocated = false; return v; }

    // Peer joined into a death: host's stored health was 0 (handle_player_died's
    // mark). Actor is NOT spawned dead (xrr_seed_join_health spawns at the
    // floor, killed once the world is live) — latched because the pending join
    // is cleared before the kill seam.
    void set_join_died(bool v) { m_join_died = v; }
    bool join_died() const     { return m_join_died; }

    pcstr pending_faction() const        { return m_pending_faction.c_str(); }
    void  set_pending_faction(pcstr f)   { m_pending_faction = f ? f : ""; }
    void  clear_pending_faction()        { m_pending_faction.clear(); }

    // Host's Progression-difficulty (economy) tier, delivered on SHOW_START so the
    // peer faction/loadout dialog shows the host session's point budget and item
    // availability. 1 = easiest (also the pre-SHOW_START default).
    u8   host_eco_tier() const   { return m_host_eco_tier; }
    void set_host_eco_tier(u8 t) { m_host_eco_tier = t ? t : u8(1); }

    // The host's game clock from WORLD_CREATE, for the world it builds:
    // xrr_inject_peer_gear applies it at the world step, ahead of the gear and
    // of every script that stamps a game-time baseline as the world comes up.
    // The Phase B TIME_SYNC lands after the first update — too late for those
    // (issue #56). recv_ms is Device.TimerAsync() at dispatch.
    void set_pending_clock(u64 game_time_ms, float tf, u32 recv_ms) noexcept
         { m_pending_clock_ms = game_time_ms; m_pending_clock_tf = tf; m_pending_clock_recv_ms = recv_ms; }
    void clear_pending_clock() noexcept { m_pending_clock_ms = 0; }
    bool take_pending_clock(u64& game_time_ms, float& tf, u32& recv_ms) noexcept
         {
             if (!m_pending_clock_ms) return false;
             game_time_ms = m_pending_clock_ms; tf = m_pending_clock_tf; recv_ms = m_pending_clock_recv_ms;
             m_pending_clock_ms = 0;
             return true;
         }

    // ── The three boot shapes ────────────────────────────────────────────────

    // Peer-side: set when same-level reload requires disconnect + fresh start.
    // Checked by main_menu:Update after engine restart; triggers StartGame.
    void set_pending_auto_rejoin(bool v) { m_pending_auto_rejoin = v; }
    bool consume_pending_auto_rejoin()
         {
             bool v = m_pending_auto_rejoin;
             m_pending_auto_rejoin = false;
             // The menu calls StartGame the moment this returns true.
             if (v) { arm_boot_in_flight(); arm_coop_boot_latch(); }
             return v;
         }

    // Peer: every LOAD_LEVEL starts a world build, and its WORLD_CREATE and
    // actor-state group follow on the wire — behind the seed on a fresh join,
    // behind the host's own load on a save-load DETACH. A world built ahead of
    // them spawns the actor with no gear and no m_data, and everything a mod
    // bakes at net_spawn is baked from defaults — so xrr_boot_hold keeps the
    // engine's load ahead of its world step until both have landed. One
    // ceiling for the pair, on the real-time clock: dwTimeGlobal is frozen
    // inside the pump.
    void arm_await_bundle();
    void clear_await_bundle() noexcept { m_await_bundle = false; settle_await(); }
    void clear_await_group()  noexcept { m_await_group  = false; settle_await(); }
    bool awaiting_bundle() const noexcept { return m_await_bundle || m_await_group; }
    bool await_bundle_expired() const;
    // Non-consuming peek: handle_load_level checks this before issuing its own
    // pre-game StartGame, so a fresh LOAD_LEVEL arriving at the menu while an
    // auto-rejoin is still queued doesn't queue a second "start server".
    bool auto_rejoin_pending() const { return m_pending_auto_rejoin; }

    // Peer: a world build from the join flow, between "asked the engine for it"
    // and "new world live" — spans all 3 boot shapes (auto-rejoin, pre-game
    // StartGame, host-directed ChangeLevel), which pending_world_sync (reset
    // per LOAD_LEVEL) does not cover.
    void arm_boot_in_flight() noexcept { m_boot_in_flight = true; }
    bool boot_in_flight() const noexcept { return m_boot_in_flight; }

    // set_game_loaded's world-entry job: the boot it was tracking is over.
    void clear_boot_latches() noexcept { m_boot_in_flight = false; }

    // One-shot: a co-op REJOIN boot was issued. Consumed at the first live
    // frame; if the session is gone by then and the actor is in fake_start, the
    // level override never ran. Deliberately NOT cleared by reset() — a session
    // dying mid-boot is the case this exists to catch.
    void arm_coop_boot_latch() noexcept { m_coop_boot_latch = true; }
    bool consume_coop_boot_latch()
         { const bool v = m_coop_boot_latch; m_coop_boot_latch = false; return v; }

    // Once-per-world-entry decision latch: consumed the first ready frame in update()
    // regardless of hosting, so a failed auto-start doesn't retry every tick. Re-armed
    // only on a fresh net_Spawn, NOT reset() — a mid-game disconnect must not re-host
    // (it would grab port 27015, blocking its own reconnect).
    bool host_auto_attempted() const { return m_host_auto_attempted; }
    void mark_host_auto_attempted()  { m_host_auto_attempted = true; }
    void rearm_host_auto()           { m_host_auto_attempted = false; }

    // Peer-side: set in connect() when a new client connection handle is
    // established. Polled by main_menu:Update to raise the "Connecting..."
    // dialog uniformly for manual-IP and Steam-overlay joins.
    void arm_show_connecting()  { m_pending_show_connecting = true; }
    bool consume_show_connecting()
         { const bool v = m_pending_show_connecting; m_pending_show_connecting = false; return v; }

    // ── LOAD_LEVEL held across a peer world build ────────────────────────────
    // With the WORLD_CREATE and the actor-state group behind it, which belong to
    // its world. Replayed from update() once the world is live, where
    // handle_load_level's in-game branches are reachable; arrival order preserved.
    // Cleared in reset() but explicitly NOT in reset_for_level(), which runs as
    // part of the very boot this queue outlives.
    // seq travels with it so the replayed LOAD_LEVEL can still drop the
    // backlog that preceded it on the wire (xrr_msg_queue_drop_preceding).
    void defer_load_level(HSteamNetConnection conn, const xr_vector<u8>& raw, u32 seq)
         { m_deferred_load_level.push_back(XrrRawMessage{ conn, raw, 0, seq }); }
    bool has_deferred_load_level() const { return !m_deferred_load_level.empty(); }
    // Takes the whole queue, so a failure part-way leaves none half-drained.
    void take_deferred_load_level(xr_vector<XrrRawMessage>& out)
         { out.swap(m_deferred_load_level); }

    // ── Actor-state snapshot held until the actor exists ─────────────────────
    // The host's actor-scoped group (infos, essentials, the peer's own bucket,
    // SNAPSHOT_END) rides behind WORLD_CREATE, so it lands while the peer is
    // still building its world — before the boot on every path, since the boot
    // hold waits for its terminator after a DETACH. dispatch_typed holds it
    // here in arrival order and set_game_loaded(true) replays it at the gate
    // flip — the seam that precedes every actor_on_first_update reader. Same
    // lifetime as the LOAD_LEVEL backlog above: cleared in reset(), NOT in
    // reset_for_level(); dropped on a save-load DETACH, whose gives describe
    // the timeline the host is discarding.
    void hold_actor_state(HSteamNetConnection conn, const xr_vector<u8>& raw)
         { m_held_actor_state.push_back(XrrRawMessage{ conn, raw }); }
    void take_held_actor_state(xr_vector<XrrRawMessage>& out)
         { out.swap(m_held_actor_state); }
    void drop_held_actor_state(pcstr reason);

    // ── The load-screen hold ─────────────────────────────────────────────────

    // Arms on a host-directed cross-level transition (handle_load_level) and
    // gates xrr_should_hold_load until the host's full join bulk + mirror spawns
    // land. XrrNetManager::world_sync_ready(), which also asks the mirror
    // registry, is the composite question.
    void set_pending_world_sync(bool v) noexcept { m_pending_world_sync = v; }
    bool pending_world_sync() const noexcept     { return m_pending_world_sync; }

    void mark_join_bulk_received() noexcept { m_join_bulk_received = true; }
    bool join_bulk_received() const noexcept { return m_join_bulk_received; }

    // Applied state of the hold shroud, not the request: the manager's
    // shroud_reconcile/shroud_release own the engine input/sound/god flags and
    // only need to know whether they are currently asserted.
    bool shroud_on() const   { return m_shroud_on; }
    void set_shroud_on(bool v) { m_shroud_on = v; }

    // Peer-side: flips true when JOIN_PRE_COMPLETE arrives. Read through
    // XrrNetManager::is_join_complete(), which short-circuits to true for
    // solo / host.
    void mark_join_complete() noexcept { m_join_complete = true; }
    bool join_complete() const noexcept { return m_join_complete; }

    // ── Resets ───────────────────────────────────────────────────────────────

    // reset_level_state. The peer must wait for the NEW level's
    // JOIN_PRE_COMPLETE, so the gate starts closed. Deliberately does NOT touch
    // m_deferred_load_level or the actor-state hold/flag: it runs as part of the
    // very boot both of those outlive.
    void reset_for_level() noexcept
         { m_pending_world_sync = false; m_join_bulk_received = false; m_join_complete = false; }

    // end_session.
    void reset();

private:
    float     m_join_health{ 1.f };
    bool      m_join_relocated{ false };
    bool      m_join_died{ false };
    xr_string m_pending_faction;
    u8        m_host_eco_tier{ 1 };
    u64       m_pending_clock_ms{ 0 };      // 0 = none stashed
    float     m_pending_clock_tf{ 1.f };
    u32       m_pending_clock_recv_ms{ 0 };

    bool m_pending_auto_rejoin{ false };
    void settle_await() noexcept { if (!m_await_bundle && !m_await_group) m_await_bundle_since = 0; }
    u32  m_await_bundle_since{ 0 };   // Device.TimerAsync() at the arm; 0 = not waiting
    bool m_await_bundle{ false };     // cleared by WORLD_CREATE
    bool m_await_group{ false };      // cleared when SNAPSHOT_END is held
    bool m_pending_show_connecting{ false };
    bool m_boot_in_flight{ false };
    bool m_coop_boot_latch{ false };
    bool m_host_auto_attempted{ false };

    bool m_pending_world_sync{ false };
    bool m_join_bulk_received{ false };
    bool m_shroud_on{ false };
    bool m_join_complete{ false };

    xr_vector<XrrRawMessage> m_deferred_load_level;
    xr_vector<XrrRawMessage> m_held_actor_state;
};

XrrWorldEntry& xrr_world_entry();

// Session-end entry point. Called from reset_session_flags rather than beside
// the other module resets, so it keeps its original position relative to the
// shroud release that runs just before it.
void xrr_world_entry_reset();
