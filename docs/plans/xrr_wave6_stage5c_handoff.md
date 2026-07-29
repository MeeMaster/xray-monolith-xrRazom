# Wave 6 stage 5c — testing handoff

Branch `refactor/shared-id-space-refactor`. Proto **66**, unchanged (5c is a new
opcode plus length-guarded trailing fields; neither 2026-07-29 follow-up adds a
wire field). Build record and the reasoning behind every decision:
`xrr_wave6_reparent_verb.md` §7.11–§7.14; the stage's own spec is
`xrr_wave6_stage5c_prompt.md`.

**The gate is still OPEN**, but the list is short now. The 15:32 build closed the
equip bug and the in-place detach gap in-game; reading its logs then found the
gift seam, which is fixed but unplayed.

---

## 1. State: verified vs not

**Verified in-game, with log evidence:**

| Thing | Evidence |
| --- | --- |
| **Peer-local creation promotes** | 15:46–15:47: `avatar-promote: wpn_sil_tgp-a(43424)`, then `ps01(43423)` + `wpn_aek(43422)` in one tick — the addon and the weapon clone of a `menu_scope` detach. `made=14 … failed=0`. User-confirmed on screen |
| **The equip bug is gone** | the arm no longer misses after a section swap; the avatar shows the de-scoped weapon |
| **In-place detach replicates** | `ItemState … mask=0x008 … -> applied` on observers for `wpn_aek_ps01`, `wpn_aek`, `wpn_mk14`, `wpn_scar_new_acog`, before and after a transition. User-confirmed both equipped and stashed, host and peer |
| **The ghost question is ANSWERED** | `InvRemove no-op: 'Kulya' id=43361 reason=2 — avatar 1637 does not hold it (entity wpn_mk14, parent 65535)`. The REMOVE **is** sent and does arrive; it no-ops because a drop transfer already re-homed the entity — the documented healthy leg |
| Level transition + host save-load | first time exercised; `not_materialised=0` on both peers through it |
| §3.4 swap ghost closed | host detach in box 9375 → `ItemRemove: id=14866 … destroyed inside 9375` then `ItemState id=14973 mask=0x009 -> applied`, identically on both peers |
| Creation seam into containers | peer reconcile read `cse_children=2 … kept=2 spawned=0` |
| Trader restock exclusion | `restock_excluded=866`, stock reconciled by `restock_resync` |
| `ITEM_STATE` on weapon unload | `ItemState … mask=0x104 … -> applied` on every observer |
| Take shortly after a detach | `transfer wpn_scar_new(14973): parent 9375 -> 1637` 7 s after the swap — by id everywhere, no duplicate |
| Equip-by-id | two same-section weapons, correct instance activated everywhere |

**Built after that run — DESK-VERIFIED ONLY, this is what the next session is
for:**

- **the gift seam stops predicting locally** (§7.14) — **peer→peer PASSED on the
  17:50 build**, peer→host did not and its cause (id aliasing in the `ITEM_MOVE`
  handler) is fixed but unplayed. The peer-giver no longer destroys its copy on
  send; the host transfers the entity and states `ITEM_MOVE`, and the giver
  applies it like everyone else. `xrr_move_item` gains `host_stated`, which
  relaxes duty 7's source check for host-stated moves only. A gift the host
  cannot perform is now **refused outright** instead of half-relayed;
- **no raw host-id vs local-id comparison outside the verb** — the shortcut in
  `xrr_handle_item_move` that swallowed every gift-to-host on the giver is gone;
- `xrr_verb_is_moving_own_item` — the drop bridge must not read that detach as a
  ground drop;
- `avatar-promote` census gains **`join_bundle=N`**: the join dump's own reserved
  ids were raising a false `id_taken` (13 last run, every one materialised
  correctly 30 ms later). `id_taken` means only identity loss again.

---

## 2. The next session

Three machines. Verify all three `bin\AnomalyDX11AVX.exe` timestamps match —
`build.ps1` does **not** deploy to `Anomaly xrRazom Peer - Copy`. Archive the
three logs first (the engine truncates on launch) and exit **main menu → Quit**,
or every census is lost.

**Do not use the debug item spawner on a peer** — peer-minted ids counterfeit
the exact failure classes these censuses measure.

### T1 — gift from a peer's own inventory (the new seam, highest value)

Peer→peer **passed** on the 17:50 build. Peer→**host** did not: the giver kept
the item and could gift it a second time. Cause was id aliasing in the
`ITEM_MOVE` handler (dest 0 = the host's actor there, the giver's own actor
here) — fixed by deleting a pre-resolution shortcut, §7.14. **Re-test the
host-recipient direction first.**

Send an item **peer → host** and **peer → peer**, and one of a peer's own
*creations* (detach a scope, then gift the de-scoped weapon).

- The giver must show the recipient actually holding it. The failure signature
  was on the giver alone: `weapon arm for avatar N (…) found no inventory item`
  plus `ItemState … sec=<none> -> refused`.
- **Nobody ends up with two.** Check the giver's inventory *and* the
  recipient's.
- The giver must **not** emit `PLAYER_ITEM_DROP` — a gifted item appearing at
  the giver's feet means the drop-bridge guard missed.
- The giver must log `[possess] move <sec>(host N/local N): parent 0 -> <mirror>`
  for a gift to the host. No line at all is the bug that was just fixed.
- Host logs `[send-to] … moved=1`. **`gift … REFUSED … the giver keeps it` is
  the new failure mode** — the gift doesn't happen rather than half-happening.
  If it fires, capture the id: the avatar didn't hold the entity, which is the
  promotion's job.

### T2 — promotion regression + the census

Repeat one section-swap detach to confirm nothing regressed, and do one
**non-weapon** local creation (disassemble or craft) to confirm the seam isn't
weapon-shaped. Then read `avatar-promote census`: `id_taken` must be **0** now,
`join_bundle` non-zero and unremarkable.

### T3 — take immediately after a detach

Both machines try to take the weapon within a second of a detach, from both
sides. Takes must resolve **by id**; the id either survives (in-place) or is
explicitly removed (swap). A duplicate weapon, or a take resolving to a dead
entity, refutes that — capture the ids.

### T4 — container-heavy stretch (the 5d number)

Last run: `container acted=9` on one peer, **1288** on the other, alongside
`verb_exempt=1300` and 1288 external peer-destroys on the first. That is one
bulk event — a take-all of the ~1290-item stash — not a residue. Before 5d
treats `acted` as a defect count, establish which machine was the taker and
whether the taker's own relay arm can ever read zero. See plan §7.13.

### T5 — regression sweep

Unload in box and corpse (both directions), host repair → peer picks up the
repaired weapon, a level transition, one clean disconnect.

---

## 3. Reading the logs

```
[xrRazom][possess] avatar-promote census (…): made=N already_owned=N join_bundle=N id_taken=N failed=N
[xrRazom][possess] avatar-promote: <sec>(<id>) … -> real entity inside avatar N
[xrRazom][send-to] sent target=… item=… moved=1        |  gift … REFUSED …
[xrRazom][diag] InvRemove sent: id=… / InvRemove no-op: … does not hold it
[xrRazom][diag] delta-redundancy census (…): container acted=N noop=M, trader acted=N noop=M
[xrRazom][diag] item-creation census (…): emitted=… restock_excluded=… offline_parent=… live_npc_parent=… gone_before_emit=…
[xrRazom][diag] item-state census (…): applied=N (parked=M) refused=K
[xrRazom][diag] item-creation DROP id=… sec=… parent=… (now …) — <reason>
[xrRazom][diag] ItemState id=… mask=0x… sec=… parent=… -> applied | refused | merged into a parked spawn
[xrRazom] ItemRemove: id=… sec=… destroyed inside … — releasing the mirror copy
```

Mask decode: `0x001` condition · `0x002` count · `0x008` addon alone (the
in-place detach seam) · `0x009` addon+condition (container detach) · `0x040`
uses · `0x080` upgrades · `0x104` ammo+type (unload) · `0x200` parts blob ·
`0x504` reload.

**Must be zero:** `never resolved`, `WORLD-BUILD DIVERGENT`, adopt fallback,
lease collisions, real FATALs, stack traces, **`avatar-promote … id_taken`**,
and any `ItemRemove … destroyed inside` naming an item still held. `id
collision` is must-be-zero too, with one known exception: the stale-corpse
id-recycle class already on the 5b watch list (`id=19456`) fired once after a
save-load. (Two known false positives: the string `FATAL` matches the filename
`modxml_lua_fatal_window.script`, and `fingerprint_mismatch` appears as a census
field reading `=0`.)

**Expected non-zero — not defects:**

- `avatar-promote already_owned` — the healthy majority: an ADD whose entity
  another channel already parked in the avatar.
- `avatar-promote join_bundle` — the join dump's own reservations, seen because
  the peer's restore sweep races the materialise by ~30 ms.
- `live_npc_parent` — items created into living NPCs are excluded by design
  (stage 6's class).
- `trader acted` — a trader is a live NPC, so trade adds still ride
  `TRADER_DELTA`. Only **container** `acted` gates 5d.
- `offline_parent`, `gone_before_emit` — genuinely offline holders, and items
  destroyed or re-homed before their fact went out.
- `ADOPT-OVER-RELEASED` with `was_online=0` — the known join-time
  ghost-reconcile pattern from the 5a gate.
- `InvRemove no-op` — the expected leg when a preceding intent already re-homed
  the entity. Only a *missing* line, or one naming an item still held, is news.

---

## 4. Carried into 5d / stage 6

- **5d's merge condition is container `acted = 0`** and it is not met. Answer
  the ordering/taker question in §7.13 first.
- **`XRR_PARENT_HOST_ACTOR` sentinel in stage 6** — plan §2.2b. `0` is a
  RELATIVE id ("this machine's actor"), the only one in the protocol, and it has
  now caused two bugs. A sentinel makes the ambiguity inexpressible instead of
  merely avoided. Rejected alternative: reserving a real id for the host actor
  (fights `AC_ID = 0`, needs reservation lifetime care and 0↔alias translation).
- **Rename `INV_ITEM_OP` → `ITEM_INTENT` in stage 6** — plan §2.2a. Its three
  ops are the fact family one direction earlier, and after the ADD promotion
  only the name still hides the intent/fact split. Naming only: the two channels
  must both survive (different authority domains).
- Live-NPC parents (creation, destroy and remove arms all exclude them) belong
  to stage 6's `CONTAINER_SNAPSHOT(kind=NPC)`.
- The `InvRemove sent` / `InvRemove no-op` instrumentation has served its
  purpose and can go whenever convenient.
- `s_pending_release` + its multiclick guards are dead weight now; they die with
  stage 6's delete list, not piecemeal.
- `write_item_fields` / `XrrWorldItemWire` still die in stage 6.
**Open findings from the 2026-07-29 review — none fixed, all real:**

1. **(major, regression)** The sender-side `xrr_mark_send_to_peer_transfer` is
   still set at send time with a 2000 ms TTL. It was safe only while the giver
   destroyed its copy immediately. Now a **refused** gift leaves the item AND a
   live mark: a real ground drop inside that window takes the send-to branch,
   skips `PLAYER_ITEM_DROP`, and the host's `xrr_destroy_avatar_item` then
   destroys the shared entity — giver keeps an orphan nobody else has. Fix is
   subtractive: the sender-side mark is vestigial now that
   `xrr_verb_is_moving_own_item` covers the same case scoped to the actual
   dispatch. Keep the mark in `xrr_spawn_gift_into_actor` (recipient spawn path).
2. **(major, design)** `host_stated` removes the peer's last structural
   protection for its own inventory, and `ITEM_MOVE` carries **no section**, so
   unlike pickup and gift it cannot cross-check identity. Narrow it (require the
   destination to resolve to a player mirror) or add the section field.
3. **(minor)** The gift refusal is silent to the giver — no news, no local log.
   That is also why finding 1 cannot self-heal.
4. **(minor)** Proto was NOT bumped, and the claim "no wire field added"
   understates it: `ITEM_MOVE`'s recipient set changed and `PEER_GIVE_ITEM` is
   no longer relayed on failure. Both are wire semantics.
5. **(minor)** `s_verb_moving_own` is a bare static around a synchronous
   dispatch — correct today (no re-entry traced), fragile tomorrow. RAII guard.

- Side bug, unrelated and **not** ticketed yet: the host emptied a player-made
  stash while two peers had its UI open — the stash was removed for the host and
  stayed for both peers.
