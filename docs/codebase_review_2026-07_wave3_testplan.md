# Wave 3 (Stage 5) — test plan

Wave is **behaviour-neutral by construction**: every touched engine file must
behave byte-identically to pre-wave when xrRazom is inactive, and logically
identically in an active session. So the matrix is a SOLO smoke (the whole
point), a co-op smoke over the touched paths, and the static include proof.

Logs:
- Host: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer (canonical, Sandboxie): `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
  (the `D:\Games\...Peer` copy is stale — never read it)
- Log fully flushes only on clean exit; recent lines stay buffered while running.

---

## Part 1 — SOLO smoke (expect: byte-identical vanilla behaviour)

General pass/fail for every scenario: no new log lines containing `xrRazom`
that didn't appear pre-wave in solo, no CTD, no visible behaviour change.

**S1. New game boot + main menu in/out.**
Steps: launch, new game (any faction), ESC to menu and back, quit to menu,
load the save.
Expect: normal pause behaviour in menu (game pauses — `CanBePaused` /
`Activate` paths were migrated to `xrr_has_active_peers()`/`xrr_session_active()`);
save-thumbnail screenshot on save works (MainMenu screenshot seqFrame paths).
Greps: no `[xrRazom]` session lines; no `Actor start level overridden`.

**S2. Save / load / level transition.**
Steps: save, quick-load, walk a level changer, save on the new level, load it.
Expect: vanilla transitions (change_level intercept is now
`xrr_intercept_level_change` — solo host branch must behave as before);
PeerDb sidecar not written (no peers) — `xrr_on_alife_save` no-ops.
Greps: no `LOAD_LEVEL`/`PEER_LEVEL_REQUEST` lines; no `.xrr_peers` file next
to the new saves.

**S3. Detectors + artifacts (Artefact.cpp + 3 detector files).**
Steps: equip bear/veles/svarog detector near an anomaly field; approach an
artifact until it reveals; walk away; wait 5 s+ for auto-hide; pick one up.
Expect: reveal/hide/beep exactly vanilla (all sites now bridge-declared,
same functions).
Greps: no `ARTIFACT_REVEAL` / `DETECTOR_BEEP` traffic lines.

**S4. Destroyables (5.2 self-gating hit-forward).**
Steps: shoot a hanging lamp until it dies; break a wooden crate; shoot an
explosive barrel until it explodes; damage a fuel can with a knife.
Expect: lamp turns off, crate breaks, barrel explodes with vanilla timing —
`xrr_send_peer_destroyable_hit` returns false in solo so all four Hit()
paths run their vanilla tails.
Greps: no `PEER_DESTROYABLE_HIT` / `DESTROYABLE_DESTROY`.

**S5. Scripted NPC anims + campfire props (5.4 solo gates — uid-map growth).**
Steps: visit a base campfire; wait for guitar/harmonica players (prop attach)
and sitting/eating anims; talk to an NPC mid-anim.
Expect: identical anims/props. This is the uid-map scenario: with the new
session gates, SOLO must mint ZERO uid entries.
Log hook (cheap, optional): none exists for uid inserts; instead grep proof —
`[xrRazom][prop] HOST send` must NOT appear in solo (that trace previously
fired whenever g_xrr_trace_prop_sync was on; the sender is now session-gated
before it).

**S6. Monster fights (5.3c files).**
Steps (console-spawn or find naturally): burer (shield + gravi + telekinesis),
controller (psy-hit tube on the actor), poltergeist (flame + telekinesis +
kill it for death particles), bloodsucker (vampire grab), pseudogiant (stomp),
psy dog (phantoms — kill a phantom, kill the parent).
Expect: all abilities land on the actor exactly as vanilla; phantom one-hit
kill works; no misfires at fight start/end.
Greps: no `MONSTER_ABILITY_EFFECT` / `MONSTER_CONTROL_EDGE` sends (session
gates); no `[xrRazom]` phantom release lines.

**S7. Trade UI + dead-body search + box loot (5.3d files).**
Steps: open trade with a trader, buy 2 items, sell 2 items, close; loot a
corpse (take all + item-by-item); open a stash box, move items both ways.
Expect: vanilla; `xrr_trade_sync_active()` false → no capture; money math
unchanged.
Greps: no `request_container_contents ENTER`, no `StartCarBody(corpse)`,
no `TRADER_STOCK` lines.

**S8. Talk dialog (UITalkWnd).**
Steps: talk to an NPC, exit dialog, re-enter, exit.
Expect: vanilla; `xrr_on_talk_dialog_closed` no-ops (no session).
Greps: no `NPC_LOCK`/`NPC_UNLOCK`.

**S9. PDA map spots (level_script Lua seams).**
Steps: take a task (adds a spot), finish/abandon it (removes spot); check
personal stash marker add/remove via placing/clearing a stash.
Expect: vanilla map spots; the Lua-seam shims short-circuit off-session.

**S10. Game news (GAME_NEWS move).**
Steps: trigger any tip/news (e.g. sleep deprivation tip, task update news,
treasure found).
Expect: news + sound exactly vanilla — `_give_news` local path unchanged;
`xrr_queue_game_news` no-ops in solo.
Greps: no `GAME_NEWS` sends.

**S11. Grenades (5.4 grenade-throw gate).**
Steps: provoke an NPC into throwing a grenade at you; throw one yourself.
Expect: vanilla arcs/damage; no send work in solo.

**S12. Extended play sanity.**
Steps: 15-20 min free roam with combat, then save + clean exit.
Expect: clean log tail, no VERIFY/assert, no `!` error lines mentioning xrr.

## Part 2 — Co-op smoke (expect: logically identical to pre-wave)

**C1. Host + join.** Host loads save, peer joins (fingerprint match), peer
spawns at host. Expect: normal Phase A/B join; proxy visible both sides.
Greps (host): `HELLO`, `JOIN_PRE_COMPLETE`; (peer): world sync, mirrors spawn.

**C2. First-trade stock request (UIGameSP one-bridge-call flow).**
Steps: peer opens trade with a trader FIRST time (UI must defer + reopen on
stock arrival), buys and sells items; reopens trade (no re-request).
Greps (peer): `TRADER_STOCK` request once per NPC; (host): stock response;
trade deltas flow (`TRADER_BUY`/`TRADER_SELL`).

**C3. Destroyables from peer (5.2).**
Steps: peer shoots a lamp dead, breaks a crate, detonates a barrel; host
observes; then host does the same and peer observes.
Expect: peer-side local jiggle only + host-authoritative kill echoed back
(DESTROYABLE_DESTROY), both directions consistent.
Greps: `PEER_DESTROYABLE_HIT` (host log, from peer), `DESTROYABLE_DESTROY`.

**C4. Detector beep + artifact reveal (5.1).**
Steps: peer uses a detector near an artifact — host hears beep at proxy and
sees the reveal; and vice versa.
Greps: `DETECTOR_BEEP` / `ARTIFACT_REVEAL` both directions.

**C5. Monster abilities on peer (5.3c).**
Steps: burer gravi at the peer's proxy, controller tube on the peer (host-side
monster), poltergeist flame near both players, pseudogiant stomp near the peer.
Expect: peer receives the effect (screen shake/tint/damage) via
MONSTER_ABILITY_EFFECT; host-side selection may target either player.
Greps: `MONSTER_ABILITY_EFFECT` sends host→peer; `MONSTER_CONTROL_EDGE` edges.

**C6. Corpse loot + box loot from peer (5.3d).**
Steps: peer loots an NPC corpse (contents arrive from host) and a stash box.
Greps (peer): `StartCarBody(corpse): other_id=…` (the moved diagnostic — MUST
still appear on peer), `request_container_contents ENTER`.

**C7. Talk lock (UITalkWnd).**
Steps: peer talks to an NPC; host tries to talk to the same NPC (blocked);
peer exits dialog; host can now talk.
Greps: `NPC_LOCK` / `NPC_UNLOCK` pairs, `request_npc_lock`.

**C8. NPC scripted anims + props stream to peer (5.4 gates must NOT
over-suppress).** Steps: both players at a campfire — peer must see guitar/
harmonica props + anims on mirrors.
Greps (host, with prop trace on): `[xrRazom][prop] HOST send`.

**C9. Level transition co-op.** Steps: host walks a level changer with peer
connected; both transition; peer lands at host.
Greps: `LOAD_LEVEL` fan-out, peer `PEER_LEVEL_REQUEST` forwarding when the
PEER initiates a changer.

**C10. Save with peer + disconnect.**
Steps: host saves (PeerDb sidecar must be written — `xrr_on_alife_save` path),
peer disconnects cleanly, host keeps playing 2 min.
Greps: `.xrr_peers` sidecar exists next to the save; disconnect drains clean;
no stale-conn errors.

**C11. Game news broadcast.** Steps: host triggers a news tip with the MCM
news-broadcast toggle ON — peer sees the news + hears the sound.
Greps: GAME_NEWS send (host) / receive apply (peer).

## Part 3 — Static include-hygiene proof

Run (repo root):

```
rg '#\s*include\s+"[^"]*xrRazom/' src --glob '!src/xrGame/xrRazom/**'
```

Expected: every hit is `xrRazom/core/xrr_engine_bridge.h` EXCEPT the 5 marked
deliberate-exception lines in 4 files (see wave3 questions doc Q1-Q3):
- `xrServerEntities/object_factory_register.cpp` → `xrRazom/player/xrr_proxy_stalker.h`
- `xrEngine/x_ray.cpp` → `xrRazom/net/xrr_net_init.h` + `xrRazom/net/xrr_steam.h`
- `xrEngine/device.cpp` → `xrRazom/net/xrr_steam.h`
- `xrGame/stalker_animation_manager.h` → `xrRazom/mirror/xrr_device_torso.h`

Verified clean 2026-07-02 post-sweep (110 include lines across 103 files, 105
of them bridge-only engine files or xrRazom-internal).
