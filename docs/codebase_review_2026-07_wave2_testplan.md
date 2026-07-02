# Wave 2 (Stages 3+4) — in-game test plan — ALL GREEN 2026-07-02

Results: T1-T12 green (round 1); T13 green after the art_beep1 sound fix
(round 2); T14 no crash encountered with the guards + pack-flush in
(the corruption producer is fixed; guards stay as the permanent net).

All questions decided (see `codebase_review_2026-07_wave2_questions.md`);
protocol bumped to v30. The NET_Event::import guards + event-pack producer fix
landed in the fixup round (T14 below); `NET_Event::import DROP` /
`M_EVENT_PACK truncated` greps remain the standing canary for any future repro.

- Host install: `D:\Games\Anomaly xrRazom\`
  Host log: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer (Sandboxie, canonical log):
  `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- Log flushes fully only on clean exit; grep after quitting, or use the
  `log-errors`/`log-events` skills + `peer-session-triager` agent.
- **Prerequisite for every co-op scenario:** both installs built from the same
  post-bump tree (single build, deployed by `.\build.ps1` to both installs).

General regression greps (any scenario, both logs):

```
grep -E "^\!|stack trace|VERIFY|Assertion" xray_riabk.log
grep -c "entity not found" xray_riabk.log        # id-space corruption canary
```

---

## T1 — 3.2 stash deploy → removal at distance / cross-level

**Fix:** deployed stash boxes now removed via `xrr_release_entity` (offline-safe).

1. Host + peer in session. Peer deploys a backpack stash, puts 2-3 items in.
2. Host walks far away (>300 m, box goes offline in host alife) or transitions to
   another level. Peer (or host via PDA) removes the stash.
3. Host returns to the stash spot / level.

Expected: no box at the spot on either side; initiating peer gets the backpack item
back; marker gone from both PDAs. Crucially, NO ghost box appears when the host's
alife bubble reaches the old position later.

Greps (both logs):
```
grep "apply_stash_remove" xray_riabk.log         # peer: "removed+released" branch
grep "peer removed stash" xray_riabk.log         # host echo path
grep "stash backpack returned" xray_riabk.log    # initiator refund
grep "force_destroy_object: orphan" xray_riabk.log   # should NOT fire for stashes
```
Fail signature (old bug): a lone `inventory_box`/backpack box onlining minutes later
at the old spot, or `apply_stash_add: unresolved` spam on rejoin.

## T2 — 3.3 long session with destructions, then late join

**Fix:** `s_destroyed_ids` entries pruned when the engine recycles the id
(`xrr_destroyed_prune` in `xrr_on_object_net_spawn`).

1. Host solo-hosts, destroys a good spread: 3+ explosive barrels/fuel cans, 2+
   hanging lamps, 1+ breakable, on the current level.
2. Play on for a while so ids recycle (kill NPCs so corpses/loot spawn, throw
   grenades, drop/pick items — anything that spawns new entities).
3. Peer joins late.

Expected: peer's world matches host — destroyed barrels destroyed, lamps dark,
NO unrelated object (weapon on ground, corpse, box) vanishing on join.

Greps:
```
# peer log:
grep "JOIN_DESTROYED_OBJECTS" xray_riabk.log     # "N/M applied"
grep "DESTROYABLE_DESTROY: id .* is neither" xray_riabk.log   # should be absent
# host log: entry count should drop when ids recycle between destroy and join
grep "SyncJoinDestroyedObjects" xray_riabk.log
```
Fail signature: peer log shows an item/corpse released right after
`JOIN_DESTROYED_OBJECTS`, or "applied" count > host's live destroyed count.

## T3 — 3.1 mirror-map resolve order (piggybacks on T2/T5)

**Fix:** `xrr_resolve_host_id` map-first.

1. In a 2-player session, host throws grenades near the peer; host pushes physics
   props; use telekinesis monsters (Burer) if convenient (Agroprom underground /
   debug spawn).
2. Watch peer-side props/grenades track host motion.

Expected: PHYS_STATE_BULK / EXPLOSIVE_EXPLODE land on the correct peer objects;
no unrelated static object jumping/exploding on the peer.

Greps (peer):
```
grep "EXPLOSIVE_EXPLODE: id .* is not CExplosive" xray_riabk.log   # absent
grep "DESTROYABLE_DESTROY: id .* is neither" xray_riabk.log        # absent
```

## T4 — 3.5 mirror ability-state cleanup (Burer client-id recycle)

1. Session with a Burer (debug spawn on host). Let it shield (peer sees shield
   particles). Kill it.
2. Keep playing so the peer's client id pool churns (spawn more NPCs near peer);
   ideally get a second Burer mirror later in the same session.

Expected: fresh Burer's shield particles start cleanly (no missing/instantly-stopped
particles on the new mirror); no misfired StopParticles at spawn.

Grep (peer): only generic error grep — this one is visual. Optional: flip
`XRR_TRACE_MONSTER_APPLY = true` in `xrr_mirror_apply.cpp` for a debug build.

RESULT 2026-07-02: pass with a known-cosmetic note — the peer shows fewer shield
particles than the host. Expected: the host's ability machine emits continuously,
while the peer re-triggers StartParticles once per m_shield_keep_particle_period
off the streamed ability state (xrr_mirror_apply.cpp apply_monster_ability). Not
a Wave-2 regression (3.5 only moved the map cleanup); densifying would mean
re-triggering more often — cosmetic backlog, not tracked here.

## T5 — 3.7a grenade throw + save/load

**Fix:** PLAYER_GRENADE_LINK validates the local id is a live CMissile before
mirror_map record.

1. Peer throws several grenades in quick succession (including one at their feet so
   it explodes before the host echo can round-trip — high-RTT simulation: throw and
   immediately quicksave/quickload on host).
2. Host save → load mid-session with peer connected, then peer throws again.

Expected: grenades fly identically on both sides; after the save/load no grenade
"teleports" or an unrelated item starts receiving kinematic snapshots.

Greps (peer):
```
grep "PLAYER_GRENADE_LINK" xray_riabk.log
# expected occasionally (fast-explode race), must not be followed by errors:
grep "not a live grenade" xray_riabk.log
```

## T6 — 3.6 attacker fallback drop (heli / destroyable)

1. Peer shoots an explosive barrel and (if available — warfare or debug spawn) a
   helicopter while the peer's proxy is NOT yet online on host — easiest window:
   peer starts shooting immediately during a host level transition or right at join.
2. Also normal case: peer shoots barrel/heli mid-session.

Expected: normal case damages as before, attributed to the peer's proxy. Race case:
hit silently dropped, host actor does NOT get faction blame for the peer's shot.

Greps (host):
```
grep "PEER_DESTROYABLE_HIT: proxy .* not online" xray_riabk.log   # race window only
grep "PEER_HELI_HIT: proxy .* not online" xray_riabk.log
```

## T7 — 3.7d quickslots-only restore

1. Peer in session, sets quickslots (F1-F4 items). Host quicksaves, quickloads
   (peer's inventory survives the reload, so the restore bundle is quickslots-only).
2. Alternative window: peer level-transitions with unchanged inventory.

Expected: peer's quickslots restored (F1-F4 bound as before), no hang of the
pending-restore state (subsequent transitions still restore normally).

Greps (peer):
```
grep "Quickslots restored" xray_riabk.log
grep "Inventory reconcile" xray_riabk.log
```
Fail signature (old bug): no "Quickslots restored" line ever, quickslots empty.

## T8 — 3.7e sleep / cutscene: no false PLAYER_DIED

1. Peer sleeps (sleeping bag), triggers a camera cutscene (any scripted scene using
   SetViewEntity — e.g. new-game intro if reachable, or a psy-storm dream).
2. Host observes the peer's proxy throughout.

Expected: proxy never ragdolls during the peer's cutscene/sleep; no PLAYER_DIED in
either log unless the player actually died. Real death still ragdolls (verify once:
peer suicides with a grenade → proxy dies on host).

Greps (both):
```
grep "PLAYER_DIED" xray_riabk.log      # only at the real death
```

## T9 — 3.7b PLAYER_EQUIPPED non-proxy log (passive)

No dedicated scenario — just confirm during any session that
```
grep "PLAYER_EQUIPPED: id .* resolved to non-proxy" xray_riabk.log
```
stays silent (a hit = id-mapping bug worth a ticket, which is the point of the log).

## T10 — 4.1/4.2/4.3 fat join (late-game save)

**Fix:** chunked CONTAINER_CONTENTS + 8 join-bulk senders + JOIN_STASH_SPOTS.

1. Host loads the fattest late-game save available (target: a stash with 300-700
   items — stuff one via debug if none exists; hundreds of tasks/spots; several
   levels visited so entities/pstor are large).
2. Peer joins. Then peer opens the fat stash; peer kills an NPC and loots the corpse
   (corpse-contents path incl. money tail).
3. Peer disconnects, rejoins (chunk-reassembly state must not leak across sessions).

Also in this scenario (Q5 adoptees): peer opens trade with a fat static trader
(Sidorovich-class, ideally 200+ stock items — stuff via debug if needed): stock
list complete, trader money right, trade window opens exactly once (the
stock-pending flag must survive the intermediate chunks). Role/sterrain map
spots (JOIN_MAP_SPOTS) all present on the peer's PDA.

Expected: join completes, no 16KB-class CTD, stash shows the complete item list,
corpse loot + money correct, task markers/stash spots/anomaly layers all present.

Greps:
```
# host — chunk counts >1 prove chunking engaged:
grep "send_container_contents:" xray_riabk.log        # "... items=N chunks=M"
grep "send_trader_stock:" xray_riabk.log              # "... items=N chunks=M"
grep "SyncJoinStashSpots" xray_riabk.log              # "(k chunks)"
grep "SyncJoinRoleMarkers" xray_riabk.log             # "(k chunks)"
grep -E "SyncJoin(Tasks|Entities|InfoPortions|ActorPstor|Interactables|TorridZones|AnomalyZones)" xray_riabk.log
# peer — reassembly + reconcile:
grep "handle_container_contents" xray_riabk.log       # last=1 on final chunk
grep "reconcile_container" xray_riabk.log             # kept/spawned/released sane
grep "receive_trader_stock" xray_riabk.log            # single reconcile per stock
grep "JoinActorPstor: applied" xray_riabk.log
```
Fail signatures: `reconcile_container` firing per-chunk (kept+released churn per
chunk instead of once), truncated-buffer errors, missing money on corpse loot.

## T11 — 3.7f relation sync (regression only)

Peer provokes an NPC (shoot a neutral once); crosshair over that NPC turns hostile on
the peer; community goodwill unchanged for others. Grep (peer): `RELATION_SYNC`
apply lines, no errors. (The u8→size_t fix is latent — this is a no-regression check.)

## T12 — version-mismatch join reject (bump path)

1. Keep one pre-Wave-2 peer build (back up the peer install BEFORE deploying).
2. Old peer attempts to join the new host.

Expected: clean reject at HELLO with a readable version-mismatch reason surfaced in
the peer's connect UI — no mid-join mis-parse, no hang. Then restore the new peer
build and verify a normal join still works.

Greps:
```
# host:
grep -i "protocol" xray_riabk.log
# peer:
grep -i "reject\|version" xray_riabk.log
```

## T13 — 3.4 DETECTOR_BEEP attribution (netid payload + host fan-out)

Requires host + 2 peers (or minimum host + 1 peer for the attribution half).

1. Host + peer A + peer B in one area, each with an active detector, an unfound
   artifact nearby.
2. Peer A sweeps the detector (beeping). Host stands next to peer A's proxy;
   peer B stands within ~30 m of peer A's proxy.
3. Swap roles: host sweeps; both peers listen. Then peer B sweeps.

Expected: host and peer B hear peer A's beep localized at peer A's proxy (not at
the host's own proxy mirror or peer B's); host beeps audible on both peers;
sender never hears an echoed copy of its own beep; rate limit holds (no beep
machine-gunning — cap is ~10 Hz on the send side).

RETEST 1 RESULT (2026-07-02): silent both directions. Host log showed the full
receive pipeline WORKING (peer beep received, sender proxy resolved, distance
passed) and dying on `! Can't find sound 'detectors\da-2_beep'` — a CoP-only
asset absent from Anomaly's DBs; the wire/resolve fix was correct all along.
Fixed: handler now plays `detectors\art_beep1` (the af_sound_* beep Anomaly's
own detectors use, items_devices.ltx). Peer log was 0 bytes (unflushed) — peer
direction still needs one clean verification pass after rebuild.

Greps (fixup round added receive-side diagnostics — every bail point except the
30 m distance gate now logs):
```
grep "DETECTOR_BEEP" xray_riabk.log
# "no dummy mapping for netid"  → netid/registry mismatch
# "dummy N offline"             → proxy not online at beep time
# "sound ... failed to load"    → missing sound asset (fires once)
# no lines at all + no beep     → message never reached the handler (send/dispatch)
```

## T14 — NET_Event::import guard + event-pack overflow fix (fixup round)

Implemented after the first Wave-2 session reproduced the disconnect CTD
(`logs/Remediation/Wave 2/`). Three layers: import guard (drop corrupt event),
M_EVENT_PACK inner-loop truncation guard, and the producer fix (destroy-cascade
event pack flushes before overflowing 16 KB).

1. Disconnect/reconnect loop: peer joins, plays 2-3 min near NPC/loot density,
   disconnects via menu — repeat ×5. This is the exact crash window from the
   first session.
2. Mass-destroy producer test: host force-destroys a container with 300+ items
   (same fat stash as T10 — remove it via PDA) with the peer connected.

Expected: no CTD anywhere. Ideally ZERO guard lines (producer fixed = corruption
never created); a `DROP corrupt packet` / `M_EVENT_PACK truncated` line replacing
a former crash is acceptable and diagnostic gold — report it.

Greps (both logs):
```
grep "NET_Event::import" xray_riabk.log
grep "M_EVENT_PACK truncated" xray_riabk.log
grep "import UNKNOWN ID" xray_riabk.log
```

---

## Suggested session order

1. Solo smoke on host build (5 min: load save, shoot, save/load) — catches gross
   engine regressions before any co-op time.
2. T10 (fat join) — biggest crash risk first.
3. T1, T2, T3, T5, T6 in one long session.
4. T4, T7, T8, T9, T11 in a second session.
5. T13 whenever a second peer is available (attribution half works with one peer).
6. T12 last (needs the old-build peer backup).
