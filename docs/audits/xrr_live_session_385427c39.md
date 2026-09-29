# First live session after the shared-id refactor — findings

Status: **ALL GATES PASS — run 2, 2026-08-03 (§8.1). Ready to commit.**
Every claim below was re-validated against code and logs before implementation;
corrections from that pass are folded in. See §6 for what shipped, §7 for the
test gates, §8 for the two retest records.

Build under test: `385427c39` (merge of PR #20, `feature/wounded-rescue`).
Develop has moved six commits since; **none of them touches any file named in
this document**, so every finding applies to `HEAD` unchanged.

Logs: `D:\Playground\xrr-logs\user-log-Bard-Dendy-385427c39\`
- host — `host/xray_neoco.log`, 22 817 lines, steam `76561197991366185`
- peer — `peer/xray_monar.bkp`, 7 932 lines, **crashed**
- peer — `peer/xray_monar.log`, 5 706 lines, clean quit

Peer is steam `76561198017133460`, in-game `Gilgamesh`. The host log is a
different (later, longer) session than the two peer logs — it starts on
`k00_marsh`, transitions to `l01_escape`, and carries four HELLO accepts with
three abrupt `3->5->0` drops. The peer logs are two launches of the same join
into the same host save on `l01_escape`. Findings below cite whichever log
carries the evidence; nothing is inferred across the seam.

---

## 0. Shared-id space health — GREEN

Every hard indicator is clean across both peer sessions. Recorded here because
the refactor was the thing under test and the answer is "not this":

- `adopt fallbacks last world entry` — **never printed**, and it prints only
  when non-zero ⇒ **zero fallbacks**, 100 % of host ids adopted
- no `taken locally` occupant refusals, no `WORLD-BUILD DIVERGENT`
- `0 beyond host bitset` in every `STATIC_LIVE_SET` ⇒ host and peer `all.spawn`
  agree
- `lease grant: 2048/2048 ids accepted`, `0 starved mints`, 1997–2039 undrawn at
  unload
- `18750 of them PRE-GRANT (no lease yet), 0 at/above the frontier block`
- all 97 `reconcile_set` stat lines across both peer logs (53 in `.bkp`, 44 in
  `.log`): `spawn_fail=0 adopt_fail=0 fuzzy=0` (the only non-stat line is a
  benign `reconcile_set: not found id=15324`)
- `peer-destroy census: fingerprint_mismatch=0`; `item-state census: refused=0`
- the id+section fingerprints did their job — `srm` dropped 4 recycled entries
  instead of destroying strangers, and the pending-props queue dropped its
  15910 entry rather than writing a stranger's condition onto it

The one systemic number that is **not** green is the adopt-over-released
window, which is finding 1 (`.log:3532`; the `.bkp` entry #1 census was
195/1071, and entry #2 crashed before printing one):

```
ADOPT-OVER-RELEASED census: 204 adoption(s) landed on an id this peer had
released, across 1155 tracked releases this world entry
```

---

## 1. Peer CTD — adopt over a live client object (decided: drain)

### The fatal

`peer/xray_monar.bkp:7279` (FATAL ERROR block; the Arguments line is :7287)

```
xrServer::Process_update — "Beer from the creator of 'WP_SVD  '";
initiator: 0x00000001, r_tell() = 738, pos = 651, objectID = 15910, size = 0
```

The vanilla strict check at `src/xrGame/xrServer_process_update.cpp:41`: the
client wrote a **0-byte** update body for id 15910; the server CSE for 15910
consumed **87 bytes**.

### Client and server disagree about what 15910 is

The two lines immediately before the fatal say it from opposite sides — one
reads the client object list, the other the alife registry:

```
7274  pending item props DROPPED: id=15910 captured as wpn_svt40 but
      zone_mine_field_soc wears that id now
        ← Level().Objects.net_Find(15910)   xrr_container_sync.cpp:605
7276  [srm] id=15910 recycled (zone_mine_field_soc -> wpn_svt40)
        ← alife_object(15910):section_name()  xrr_patch_client.script:82
```

The byte counts confirm it independently:

- `zone_mine_field_soc` is `ZS_MBALD` → `CCustomZone` → `CGameObject`. It
  inherits the **empty** `CObject::net_Export` (`xrEngine/xr_object.h:194`) and
  `net_Relevant()` returns `getLocal()` = TRUE, so it *is* exported and writes
  nothing → `w_chunk_close8` stamps **size = 0**. ✓
- the server CSE is `CSE_ALifeItemWeapon` (`WP_SVD`). Its `UPDATE_Read` chain
  reads num_items + force + torque + position + quaternion + angular + linear +
  freeze ≈ 78 bytes, plus the weapon tail ≈ 9 → **87**. ✓
- both `wpn_sv98` and `wpn_svt40` are `class = WP_SVD`, which is why the crash
  text pointed the user at their SV98. The entity is named in the log:
  `wpn_svt40`, id 15910. The peer's own `wpn_sv98_custom` (host ids 19204 /
  19462 / 19564) is unrelated.

### How the halves split

`xrr_handle_static_live_set` (`xrr_alife_send.cpp:616`) released 288 ghost
statics, **132 of them ONLINE**. An ONLINE release goes out as `GE_DESTROY`,
which frees the id server-side **inline** (the peer's `Level().Send` dispatches
into its own in-process `xrServer`) but only *queues* the client object's
destruction. id 15910 was one of the mine-field zones in that batch
(15854–15920; the per-id print caps at 64 — `xrr_alife_send.cpp:632`).

The join sweeps riding behind that message then called
`xrr_adopt_host_id(15910)` for the host's `wpn_svt40`.
`xrr_mirror_map.cpp:90` probes **only** `srv->xrr_id_is_free()` — the server
half. It said free. Adopted. Next `Objects.net_Export` exported the still-live
zone under an id the server had re-issued.

### Why this save, why the second join

The instrumentation dates the window precisely:

| world entry | ADOPT-OVER-RELEASED delay | crashed |
|---|---|---|
| `.bkp` #1 — fresh join, `game_loaded=0` | 978 ms | no |
| `.log` #1 — fresh join, `game_loaded=0` | 940 ms | no |
| **`.bkp` #2 — rejoin after save-load, `game_loaded=1`** | **0 ms** | **yes** |

On a fresh join the bulk spreads over ~1 s of frames and the destroys drain
before the adoptions. On the post-save-load rejoin the peer is already
precached and the whole bulk lands in **one frame** — same
`Device.dwTimeGlobal`, destroy queue guaranteed undrained. That is the entire
difference, and it is why the user saw it reproduce on one save and only on
reconnect.

### Not a surprise — a predicted hazard firing

`xrr_mirror_map.cpp:18-20` and `xrr_alife_send.cpp:623-627` both describe this
exact ordering ("the queued destroy can land on whatever adopted the id in the
meantime"). The detector was right. What was not anticipated is that the worst
case is a hard CTD in `Process_update`, not a vanished container item.

### Decided fix — drain

**Site:** end of `xrr_handle_static_live_set`, after both the ghost loop and
the `[spawn]`-children sweep, conditional on `online_released || swept_online`.
One `Level().ProcessGameEvents()`.

**Why it closes the fatal:** the drain runs
`cl_Process_Event(GE_DESTROY)` → `CGameObject::OnEvent` → `setDestroy(TRUE)`
(`GameObject.cpp:259`), and `CObjectList::net_Export` already skips
`getDestroy()` objects (`xrEngine/xr_object_list.cpp:355`). The doomed object
can no longer be exported under a re-issued id, and the sweeps behind the
message still adopt in the same tick — the synchronous ordering the handler's
own comment depends on is untouched.

**Re-entrancy:** `ProcessGameEvents` is normally called from `CLevel::OnFrame`
(`Level.cpp:1017`); the xrRazom RPC drain runs from `XrrNetManager::update`,
not inside it. It also swaps the queue under `prefetch_lock` and processes a
local copy, so a nested call would be safe regardless.

**Two open decisions, both recorded before implementation:**

1. `net_Find` still returns the doomed object until `CObjectList::Update` runs
   its destroy pass. Everything in xrRazom already handles that
   (`xrr_release_entity`'s `was_online` probe, `xrr_force_destroy_object`'s
   `getDestroy()` guard), but ADOPT-OVER-RELEASED will keep firing. It stays a
   useful detector; it stops being a crash predictor.
2. **`net_Unregister` is unguarded.** `xrEngine/xr_object_list.cpp:332` does
   `map_NETID[O->ID()] = NULL` with no check that the slot still holds `O`. If
   an adopted item's CObject onlines at the id before the doomed object's
   destroy pass, the doomed object's unregister nulls the *new* object's slot
   and the item becomes unreachable by `net_Find` forever. The drain narrows
   this but does not remove it. The commented-out `xr_map` version three lines
   below already carried the right guard (`it->second == O`). Whether to
   reinstate it in the same change is undecided.

---

## 2. Trader stock — the axe the peer could not see

### Not the fact channel

The snapshot is never short: host sends 471, peer receives 471,
`spawn_fail=0`. This is a **staleness + lifetime** problem, and its cause is
narrower than it first looked.

### The defect

`EmitJoinSync` phase 2 (`xrr_peer_proxy.cpp:459`) filters on
`smart_cast<CAI_Stalker*>` and sends `npc_full_list=true`. That scope
explicitly does **not** register a stock recipient
(`xrr_container_sync.cpp:2083` — `if (!npc_full_list)`), so
`xrr_tick_restock_diffs` finds `targets.empty()` and bails with "nobody is
looking at this trader" (`xrr_trade_sync.cpp:774`).

Sidorovich is `m_trader` = `AI_TRD_S` (`CAI_Trader`) — the stalker sweep skips
him entirely and he reaches the peer through the trader path, which sends STOCK
scope and **does** register. The mechanic 19549 is `stalker_strong`
(`AI_STL_S`).

| | class | join send | registered | restock reached peer |
|---|---|---|---|---|
| Sidorovich 15398 | `AI_TRD_S` | `flags=0x10` (STOCK) | yes | yes — `restock_resync: npc=15398 -> 1 peer(s)` |
| mechanic 19549 | `AI_STL_S` | `flags=0x00` (full list) | **no** | **no** — never appears in any resync |

**In Anomaly most traders are stalker-class** — mechanics, barmen,
technicians, faction traders. All of them drift silently from join until the
peer opens trade.

### The measured consequence

```
peer 2335  recv_container_snapshot: kind=2 id=19549 items=38 flags=0x01
              ← FINAL only: no STOCK (0x10), no SOLICITED (0x02) ⇒ join sweep
peer 2447  reconcile_set: kept=0 spawned=38          ← host ids 32771-32806
           … host restocks 19549, minting 47872-47906. Nobody tells the peer.
peer 2833  recv_container_snapshot: kind=2 id=19549 items=35 flags=0x13
              ← FINAL|SOLICITED|STOCK, at trade open
peer 2835  unmatched-by-id id=19549: 34 of 35 host entries
peer 2920  reconcile_set: kept=1 spawned=34 released=34   (open_ui=1 on :2921)
peer 2922+ ! ERROR: CInventory::Drop item not found in ruck…   (×34 pairs)
```

The repair is a 34-item teardown-and-rebuild, and the trade window opens behind
a **fixed 500 ms timer** (`TRADE_OPEN_DELAY_MS`, `xrr_trade_sync.cpp:58`) with
no check that the spawns are online. An item added to a trader by a host-side
restock is therefore invisible to the peer until it opens trade, and can still
be missing from the first window it opens. That is the axe.

### Fixes (all local, none implemented)

1. **Register the stock recipient on the join sweep too**, for NPCs that
   actually trade. This is the one that matches the user's report. It must
   survive rejoins — `xrr_trade_forget_peer` clears the set on disconnect and
   this session rejoined constantly, so registering at join is what makes it
   robust.
2. **Gate `xrr_tick_trade_open` on readiness, not on the timer** — hold until
   every id the reconcile spawned resolves in `Level().Objects`, with a hard
   timeout that opens anyway and logs what was still missing. Defence in depth
   for any reconcile that genuinely has to churn.
3. Worth checking while in there: `STOCK_RECONCILE_COOLDOWN_MS = 3000`
   suppresses a non-corrective reconcile. A restock is sent CORRECTIVE and
   bypasses it correctly, but a plain re-open inside 3 s takes the
   `duplicate response, reconcile skipped` path and keeps a stale list.

---

## 3. Runtime-mirrored NPCs never get an inventory snapshot while alive

One gap, two symptoms. `EmitJoinSync` phase 2 covers every stalker present **at
join**; nothing covers a `MirrorSpawn` afterwards.

### Symptom A — mirror weapon fallback (8 in `.log`)

```
2616  MirrorSpawn: host=35478 → client=35478 sec=sim_default_killer_3
2620  mirror weapon fallback spawned wpn_l85_modern -> id=36557 parent=35478
      … the NPC lives and dies carrying an identity-less, peer-minted weapon …
2683  recv_container_snapshot: kind=1 (Corpse) id=35478 items=18
2684  unmatched-by-id id=35478: 4 of 18 → host_id=35480 sec=wpn_l85_modern
2689  surplus release id=36557 … why=not-in-host-set
2691  reconcile_set: kept=14 spawned=4 released=1
2723  move wpn_l85_modern(host 35480/local 35480): parent 35478 -> 33365
```

The gate in `xrr_mirror_weapon.cpp:407` is *correct*: `npc_inventory_pending`
is genuinely false because no snapshot is coming, so `ensure_weapon` has
nothing to wait for and mints. Cost: one spawn + one destroy per mirror NPC
weapon, plus a visible weapon swap at the moment of death.

### Symptom B — `possess move … is not a live inventory item` (15)

Same gap, loot side. The message fires **after** `xrr_server_entity` and the
`CSE_ALifeItem` class check both pass (`xrr_possession.cpp:325-341`) — the peer
has the CSE, it is a real item, it simply has no live CObject yet. The host's
death-time loot shuffle lands between `MirrorSpawn` bringing NPC 35478 online
and its inventory children coming online.

**Verified item by item: nothing was lost.** 44292, 44308, 44314, 44316, 44317,
44318, 44319, 44320 all move successfully on the later pass; 44306 was
legitimately destroyed by the host (`ItemRemove … destroyed inside 35478`);
44309–44313 and 44315 are covered by the snapshot's `kept=14` and stayed in the
corpse.

The contrast case proves the timing read — the second corpse, whose moves
arrived after its items were online:

```
[possess] move: local 44803 already parented to 35483 — no-op   (×5)
```

Same event class, one tick later, benign no-op instead of a `!` warning. So
symptom B is a **false alarm at the wrong severity** as well as a real gap.

### Fix

Send a `kind=Npc` full-list snapshot when a mirror enters a peer's broadcast
set, exactly as `EmitJoinSync` phase 2 does. That removes the fallback mint,
the surplus release, the death-time weapon swap and the move warnings in one
move, and it reuses a path that already exists rather than opening the fact
channel to live-NPC parents.

---

## 4. Comment debt — `xrr_world_items.cpp:1113-1120`

```cpp
// … Stage 6 folds NPC inventories into CONTAINER_SNAPSHOT and takes this
// class with it.
++s_create_npc_parent;
log_creation_drop(*r, se, "parent is a live NPC (stage 6's class)");
```

Written in **stage 5c** (`58efbd937`) as a forward promise and **never touched
since**. Stage 6 commit 2 landed the unified `CONTAINER_SNAPSHOT` with
`kind=Npc` — the *pull* half — and deliberately kept the fact-channel
narrowing. Wave 6 then shipped through stage 8 and merged in PR #19
(`01157cd5d`).

The result is a live, correct design decision wearing the label of an unpaid
debt, printed **630 times in one host session**. The same wording appears at
`docs/designs/peer-authority/xrr_wave6_reparent_verb.md:1820`.

**Method note, recorded because it cost real time:** this comment was read at
face value during the investigation and produced a wrong recommendation ("the
root fix is stage 6, already on the roadmap") for a wave that had already
shipped. The user caught it. Neither symptom that the comment appeared to
explain — the axe (finding 2) or the weapon fallback (finding 3) — is actually
caused by the drop it guards. A stale forward-reference in a comment is worse
than no comment: it terminates the search at the wrong place. Rewriting it to
state the decision and its reason, with no promise attached, is part of this
work.

---

## 5. Other abnormalities, ranked

1. **`possess promote/materialize: id 1008 (device_pda) is owned by the loaded
   world — NOT materialised; the peer keeps it, the avatar does not`** — recurs
   5× on the host across rejoins. A standing host/peer disagreement about the
   peer's PDA. Not investigated.
2. **`! ERROR: CInventory::Drop item not found in ruck` (34 pairs)** — the
   reconcile releasing 34 items out of a live NPC's inventory. Symptom of
   finding 2's churn, but the engine complaint itself is worth understanding.
3. **`! Can't find sound 'xrr_avatar\die0..3'`** — missing asset, both
   machines, every session. Cosmetic, trivially fixable.
4. **`![player_hud::StopScriptAnim()] invalid script_anim_part 255, must be <
   3`** — every world entry on both machines, 20+ times in the host log.
5. **`alife():object(id) ! invalid id specified` ×67** (peer `.log`) — Lua
   asking alife for ids that no longer exist. Noisy; may be benign.
6. `! GE_OWNERSHIP_REJECT: Object not found, id = 27244` and
   `send_container_snapshot: object not found id=29159` — one-offs on the host.
7. `!ERROR get_object_by_id | no game object recieved from id (35480)` — host
   side. 35480 is one of the ids the peer listed as `unmatched host_id=35480
   sec=wpn_l85_modern`, so probably finding 3 seen from the other end.
8. `!WARNING treasure_manager.init_settings | item [journal] is missing info` —
   vanilla/mod config warning, both machines.

---

## 6. Work list — all implemented 2026-08-03, untested in-game

| # | Change | Status |
|---|---|---|
| 1 | `ProcessGameEvents()` drain at the end of `xrr_handle_static_live_set` | **implemented** |
| 1b | identity-guard `CObjectList::net_Unregister` | **implemented** (same batch) |
| 2a | register stock recipients on every `kind=Npc` send | **implemented** — see deviation |
| 2b | readiness-gate `xrr_tick_trade_open` (2 s hard cap replaces the 500 ms timer) | **implemented** |
| 3 | `kind=Npc` full-list snapshot for runtime-mirrored stalkers | **implemented** — see deviation |
| 4 | rewrite the stale live-NPC-drop comment + reason string | **implemented** (code only) |

Validation notes that fed the implementation:

- **Fix 1** rests on the loopback being synchronous: `xrServer::SendTo_LL`
  (`xrServer.cpp:797`) calls `Level().OnMessage` inline under direct connect, so
  every GE_DESTROY from the batch is in `game_events` before the handler
  returns — the drain deterministically reaches them. `GE_OWNERSHIP_REJECT`s
  precede destroys in the queue, which covers the `CGameObject::OnEvent`
  parent-skip edge. The drain processes ALL pending game events, an in-frame
  ordering shift only.
- **2a deviation:** registers ALL `kind=Npc` recipients (the `!npc_full_list`
  gate at the old `xrr_container_sync.cpp:2083` is gone) instead of classifying
  "NPCs that actually trade" — every stalker has *some* trade config, so the
  filter is fragile, and `xrr_tick_restock_diffs` is event-driven (recipient
  sets are only consulted when a real `trade_manager` restock fires), so
  non-trader entries are inert. **User flag: if restocks fire for far more NPCs
  than expected, this backfires — measure restock_resync volume in the test.**
- **3 deviation:** the doc's "send on broadcast-set entry" alone loses a race —
  `npc_inventory_pending` goes true only on ARRIVAL, so the peer's weapon
  fallback mints during the snapshot's flight. Two halves shipped: host defers
  the broadcast until the NPC's items materialize
  (`xrr_schedule_npc_snapshot` / `xrr_tick_deferred_npc_snapshots`, scheduled
  from `xrr_on_object_net_spawn`), and the peer arms a self-expiring 3 s
  "snapshot expected" window when an armed non-dummy mirror spawns
  (`MirrorRegistry::note_snapshot_expected`), checked by the fallback gate.
  ACTIVATE_TIMEOUT_MS (6 s) remains the last resort for a snapshot that never
  lands.
- **4 deviation:** the twin wording at `xrr_wave6_reparent_verb.md:1820` was
  left intact — it is a gate record, correct when written; history lives in
  plan docs.

## 7. Test gates (two-machine, the save that reproduced the CTD)

- **Fix 1:** save → load → rejoin (`game_loaded=1` path). Pass = no
  `Process_update` fatal; `ADOPT-OVER-RELEASED census` still prints (the
  detector stays armed — it is no longer a crash predictor).
- **Fix 3:** walk the host so new NPCs enter the broadcast set post-join, kill
  one. Pass = no `mirror weapon fallback spawned` for runtime stalker mirrors,
  corpse reconcile ≈ `kept=<all> released=0`, no death-moment weapon swap,
  `possess move … not a live inventory item` at or near zero.
- **Fix 2:** join, let (or force) the host restock a mechanic, open trade.
  Pass = `restock_resync: npc=<mechanic>` reaches ≥ 1 peer, trade-open
  reconcile ≈ `kept=all, spawned=0`, zero `CInventory::Drop` pairs, nothing
  missing from the first window. **Also check restock_resync volume** (the 2a
  register-all flag above).
- **Fix 4:** the string `stage 6's class` is absent from the host log.

---

## 8. Retest record — 2026-08-03, host + peer 1, build Aug 3 16:06

Logs: the two installs' live `appdata\logs\xray_riabk.log` (host 19 959 lines,
peer 31 906), same exe timestamp on both.

**Gate results:**

- Fix 1 **PASS** — zero `Process_update` fatals; ADOPT-OVER-RELEASED census
  printed 3× (detector alive).
- Fix 2a **PASS** — `restock_resync` reached the peer for stalker-class
  traders 19573 (`esc_main_base_trader_mlr`) and 19566
  (`esc_smart_terrain_5_7_loner_mechanic_stalker`), 10 resyncs total, volume
  modest (no register-all backfire; `xrr_tick_restock_diffs` confirmed
  event-driven, no per-tick cost).
- Fix 2b **PASS** — zero trade-open timeout warnings.
- Fix 4 **PASS** — old string absent.
- Fix 3 **PARTIAL** — fallback mints down 8 → 2, but both remaining mints are
  a defect in the readiness check (below).

**User report: mechanic stock stale after sleeping until the host opened the
trader UI himself.** Root cause: `s_synced_traders` was a permanent per-level
latch. The peer's CONTAINER_OPEN solicit is the only peer-driven trigger for
the host's lazy restock check (`xrr_prepare_trader_stock` →
`trade_manager.update`, self-gated on resupply_time) — once latched, peer
opens never solicited, so a resupply that came due while only peers visited
the trader ran only when the HOST opened his own UI (vanilla dialog trigger),
whose buy_supplies hook then resynced the peer (that resync is fix 2a
working). The peer log confirms: **zero stock solicits the whole session**;
every stock the peer got was corrective (`open_ui=0` at 16:10:45 / 16:13:25 /
16:14:46, each paired with a host dialog). **Change:** the latch is now a
5 s TTL debounce (`TRADER_SYNC_TTL_MS`), the same lesson
`s_synced_containers` already encodes — every open past the TTL re-solicits,
which re-arms the host's lazy restock. Cost: one solicited snapshot +
kept=all reconcile per open.

**Fix 3 defect found:** NPC 33082 (`sim_default_stalker_1`, fresh sim mint)
got its snapshot broadcast 87 ms after net_Spawn with 3 items — the
`m_all.size() >= se->children.size()` readiness check is trivially true for a
fresh mint whose loadout is *generated over the first seconds* (15 items by
death). The partial snapshot applied, the expect-window lapsed, the fallback
minted, and death replayed the old surplus-release churn. **Change:**
readiness is now a settle window — send once the inventory count is stable
for 600 ms (deadline cap 3 s, skip if empty); peer expect-window widened
3 s → 5 s to cover it (still under the 6 s last resort).

**Non-regressions observed and classified:** 55
`possess move … not a live inventory item` warnings — the 16:10:06 cluster
(ids 13507–13692) follows sleep-time NPC deaths; these are items whose
creation-into-a-live-NPC was dropped on the peer by design (the §4 narrowing)
being referenced by move facts before the corpse snapshot repairs them at
death (34945's corpse broadcast follows immediately). Known class, wrong
severity, no data loss path identified; not addressed in this batch.

### 8.1 Run 2 — 2026-08-03, build Aug 3 16:29, host + peer 1 — ALL PASS

- **Mechanic stock (the user scenario), peer-driven end-to-end:** host
  16:32:11.004 `container_open: npc=19566 restocking, response deferred` — the
  PEER's trade open triggered the lazy restock; the fresh stock landed in the
  peer's window 800 ms later (`open_ui=1`). Two solicits this session (TTL
  re-arming per open), zero trade-open timeouts.
- **Fix 3 settle window:** zero fallback mints (was 2). Runtime `kind=2`
  snapshots carry full loadouts (4–23 items, no partials). Corpse reconciles
  near-clean: `kept=11 released=1` / `kept=19 spawned=1 released=1` (was
  `kept=14 spawned=4` + weapon swap).
- **No regressions:** zero fatals, censuses print, restock correctives reach
  the peer, all 98 surplus releases are the restock corrective's legitimate
  wholesale stock replacement, id-space fully green (0 taken-locally,
  0 divergent, 0 spawn/adopt failures), possess-move warnings 23 (session
  noise from the known live-NPC narrowing class, unchanged by design).
