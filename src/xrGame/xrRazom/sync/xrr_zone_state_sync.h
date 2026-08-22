#pragma once

struct XrrReader;
class  CGameObject;

// ── Host-authoritative zone state (ZONE_STATE) ───────────────────────────────
//
// Vanilla MP already replicates CCustomZone state: the server GENERATES
// GE_ZONE_STATE_CHANGE (SwitchZoneState, under OnServer()) and every machine
// ASSIGNS state only in OnStateSwitch, reached through OnEvent — so a client's
// own machine keeps running while changing nothing, and follows the server's
// stream. Anomaly runs a local server on both machines, so each zone cycled
// privately: co-located players saw the same anomaly fire at different times
// and a mod's toggle stayed on the machine that ran it.
//
// This module restores the client half on a peer and carries the stream the
// vanilla relay used to carry:
//   • suppression — xrr_zone_state_is_remote() gates event generation only
//   • broadcast   — xrr_on_zone_state_switch() fires where the state lands
//   • apply       — OnEvent(GE_ZONE_STATE_CHANGE), the vanilla client door
//
// Design: docs/plans/xrr_dyn_anomaly_seed_migration.md §12.
namespace XrrZoneStateSync
{
    // Wire fingerprint for a zone: ids recycle, and a state cached against a
    // bare id would land on whatever inherits it
    // (engine_deferred_id_keyed_queues). Constant-size on purpose — the delta
    // rate makes a string fingerprint wasteful.
    u32 section_crc(pcstr section);

    // Inbound ZONE_STATE. Join bulk and runtime delta share one shape
    // (u16 n, then n × { u16 id, u8 state, u32 section_crc }), so this parses
    // both. Peer-side; drops loudly on a host.
    void handle(XrrReader& rd);

    // A state that arrived before the peer had the zone: applied from the
    // xrr_on_object_net_spawn seam when the zone comes online.
    void apply_pending(CGameObject* obj);

    // The host released this id — drop anything cached against it before it is
    // re-minted for something else.
    void forget(u16 id);

    // Level change / session teardown.
    void reset();

    // Host-side join bulk lives in XrrJoinSync::zone_states (xrr_join_sync.cpp),
    // with the rest of the join walk.
}
