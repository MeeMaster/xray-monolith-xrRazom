# Wave 6 stage 5c — testing handoff

Branch `refactor/shared-id-space-refactor`. Proto **66**, unchanged (5c is a new
opcode plus length-guarded trailing fields). Full build record and the reasoning
behind every decision: `xrr_wave6_reparent_verb.md` §7.11; the stage's own spec
is `xrr_wave6_stage5c_prompt.md`.

**The gate is OPEN.** Four runs happened; each closed the previous run's
question and opened a smaller one. What follows is only what is left.

---

## 1. State: verified vs not

**Verified in-game, with log evidence:**

| Thing | Evidence |
| --- | --- |
| Creation seam delivers into containers | run 2: peer's reconcile read `cse_children=2 … kept=2 spawned=0` — facts beat the bulk by 20 ms and paired |
| Trader restock exclusion | run 3: `restock_excluded=866`, no fact burst, stock reconciled by `restock_resync` |
| `ITEM_STATE` on weapon unload | run 3/4: `ItemState … mask=0x104 … -> applied` on every observer; user-confirmed on screen |
| §3.4 swap ghost closed | run 4: `ItemRemove: id=14866 … destroyed inside 14904 — releasing the mirror copy` on the observer |
| Open-container UI refresh | run 4: unload + first detach visible without reopening |
| Equip-by-id | run 3 of the earlier series: two same-section weapons, correct instance activated on all machines |
| State-fact refusal class gone | run 3: `item-state census applied=21 (parked=1) refused=0` (was 5/6 live + 62/49 post-transition) |

**Built after the last run, so DESK-VERIFIED ONLY — this is what the next
session is for:**

- the peer's optimistic detach release is deleted (`xrr_send_container_detach_addon`);
- `s_pending_release` has no writer left, so both multiclick guards read false;
- the `ItemState` diagnostic prints `merged into a parked spawn`.

---

## 2. The next session

Three machines. Verify all three `bin\AnomalyDX11AVX.exe` timestamps match —
`build.ps1` does **not** deploy to `Anomaly xrRazom Peer - Copy`. Archive the
three logs first (the engine truncates on launch) and exit **main menu → Quit**,
or every census is lost.

**Do not use the debug item spawner on a peer** — peer-minted ids counterfeit
the exact failure classes these censuses measure.

### T1 — detach chain (the deleted optimistic release)

One weapon in a stash, observer's panel **open** the whole time, three detaches
in a row: a `menu_scope` (section swap), then two in-place (silencer, GL).

- Actor keeps a gun after **every** detach. The run-4 failure was the actor
  ending up with none after the second.
- Observer: swap → old weapon disappears, clone + addon appear; in-place →
  `ItemState … mask=0x009 -> applied`, weapon stays, addon appears.
- Nobody needs to reopen anything.

### T2 — take immediately after a detach

Both machines try to take the weapon within a second of a detach, from both
sides. This is precisely what the deleted optimistic release was guarding
against; the claim replacing it is that takes resolve **by id**, and the id
either survives (in-place) or is explicitly removed (swap). A duplicate weapon,
or a take that resolves to a dead entity, refutes that claim — capture the ids.

### T3 — container-heavy stretch (the 5d number)

Loot several boxes and corpses, both peers, mixed with host-side takes and puts,
long enough that the delta census is not a single event. `container acted` is
5d's merge condition; run 3's `acted=0 noop=1` is the right direction on a
meaningless sample.

### T4 — regression sweep

Unload in box and corpse (both directions), host repair → peer picks up the
repaired weapon, one level transition, one clean disconnect.

---

## 3. Reading the logs

```
[xrRazom][diag] delta-redundancy census (…): container acted=N noop=M, trader acted=N noop=M
[xrRazom][diag] item-creation census (…): emitted=… restock_excluded=… offline_parent=… live_npc_parent=… gone_before_emit=…
[xrRazom][diag] item-state census (…): applied=N (parked=M) refused=K
[xrRazom][diag] item-creation DROP id=… sec=… parent=… (now …) — <reason>
[xrRazom][diag] ItemState id=… mask=0x… sec=… parent=… -> applied | refused | merged into a parked spawn
[xrRazom] ItemRemove: id=… sec=… destroyed inside … — releasing the mirror copy
```

Mask decode: `0x001` condition · `0x002` count · `0x009` addon+condition (detach)
· `0x040` uses · `0x080` upgrades · `0x104` ammo+type (unload) · `0x200` parts
blob · `0x504` reload.

**Must be zero:** `never resolved`, `WORLD-BUILD DIVERGENT`, adopt fallback,
lease collisions, `id collision`, real FATALs, stack traces, and any
`ItemRemove … destroyed inside` naming an item still held.
(Two known false positives: the string `FATAL` matches the filename
`modxml_lua_fatal_window.script`, and `fingerprint_mismatch` appears as a census
field reading `=0`.)

**Expected non-zero — not defects:**

- `live_npc_parent` — items created into living NPCs are excluded by design
  (stage 6's class); run 3 saw 176, mostly bolts.
- `trader acted` — a trader is a live NPC, so trade adds still ride
  `TRADER_DELTA`. Only **container** `acted` gates 5d.
- `offline_parent`, `gone_before_emit` — genuinely offline holders, and items
  destroyed or re-homed before their fact went out.
- `ADOPT-OVER-RELEASED` with `was_online=0` — the known join-time
  ghost-reconcile pattern from the 5a gate.

---

## 4. Carried into 5d / stage 6

- **5d's merge condition is container `acted = 0`** over a session with real
  container traffic. Anything above zero names a seam 5c missed.
- Live-NPC parents (creation, destroy and remove arms all exclude them) belong
  to stage 6's `CONTAINER_SNAPSHOT(kind=NPC)`.
- `s_pending_release` + its multiclick guards are dead weight now; they die with
  stage 6's delete list, not piecemeal.
- `write_item_fields` / `XrrWorldItemWire` still die in stage 6.
- Side bug, unrelated to 5c and **not** ticketed yet: the host emptied a
  player-made stash while two peers had its UI open — the stash was removed for
  the host and stayed for both peers.
