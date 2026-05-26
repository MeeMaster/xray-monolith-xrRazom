#pragma once

struct XrrReader;
class  XrrNetManager;

// Host-side: periodic position broadcast for wild artifacts (2 Hz).
// Peer-side: receive handler applies correction.
void xrr_artifact_pos_host_tick(u32 dt_ms, XrrNetManager* mgr);
void xrr_handle_artifact_pos(XrrReader& rd);

// Lifecycle registry hooks — called from CArtefact::net_Spawn / net_Destroy.
// Keeps a host-side set of live artifact IDs so xrr_artifact_pos_host_tick can
// iterate just artifacts instead of the full Level().Objects list every tick.
// Both hooks are no-ops outside a session; safe to call on peer (the registry
// is host-only consumed but lookup cost is trivial).
void xrr_artifact_register(u16 local_id);
void xrr_artifact_unregister(u16 local_id);

// Reveal sync: called when a local detector reveals an artifact.
// Broadcasts ARTIFACT_REVEAL so other player sees the effect.
void xrr_on_artifact_revealed(u16 local_id);
void xrr_handle_artifact_reveal(XrrReader& rd);
void xrr_reveal_keepalive(u16 local_id);

// Detector beep sync: called when the local detector plays a beep.
// Broadcasts DETECTOR_BEEP so nearby player hears a 3D sound.
void xrr_on_detector_beep();
void xrr_handle_detector_beep(XrrReader& rd);

// Session lifecycle.
void xrr_artifact_sync_clear();

// Query: is this artifact ID currently being remotely revealed?
// Used to suppress echo re-broadcast.
bool xrr_is_remote_reveal(u16 local_id);
