# Wave 5 (Stages 7+8) — open questions & decision log

Status legend: **BLOCKING** = implementation waited on your answer.
**REVIEW** = implemented on my own judgment; veto/adjust if wrong.
**REFUTED** = finding disproven during validation; no change made.

---

## Q1 (0.5) — pda_sync `on_lua_spot_removed_all` stub: delete both ends

**Context.** `map_remove_object_spot_all` was never replicated; the C++ seam was a
no-op stub (guard guarding nothing).

**DECISION (user, 2026-07-02): delete both ends.** Removed: the stub + facade
wrapper in `xrr_pda_sync.cpp`, the decl in `xrr_pda_sync.h`, the bridge decl in
`xrr_engine_bridge.h`, and the call in `level_script.cpp:map_remove_all_object_spots`.
A NOTE at the bridge decl records the deliberate non-replication.

---

## Q2 — `_G.GameManager` doc drift: fix docs

**Context.** CLAUDE.md claimed `xrr_core.script` caches `_G.GameManager = XrrNet()`;
grep shows zero consumers anywhere in the script tree (only docs/legacy references).

**DECISION (user, 2026-07-02): fix docs.** All three CLAUDE.md mentions corrected;
no global re-added.

---

## Q3 — trade condition tolerances 0.01 vs 0.02: named constants, keep both values

**Context.** `find_tradable_item` (live-object match) rejects at >0.01;
the cached-stock bookkeeping (TRADER_DELTA remove) accepts at <0.02. Unifying the
value changes matching at the boundary.

**DECISION (user, 2026-07-02): keep both, named.** Added
`XRR_TRADE_COND_TOL_MATCH = 0.01f` / `XRR_TRADE_COND_TOL_STOCK = 0.02f` with a
comment recording the deliberate divergence. Byte-identical behaviour.

---

## R1 (REVIEW) — string-list fan-out truncation limits kept per-site (63/127/255)

The achievement/route/encyclopedia host fan-out copies use buffers of 256/64/128
bytes respectively. Unifying the sizes would change re-broadcast truncation for
long names (>63 chars for routes). Kept the EXACT per-site buffer sizes and only
replaced the copy idiom with `xrr_copy_strview` — behaviour-preserving. Unify
later if desired (one-line change per site).

## R2 (REVIEW) — send_full divergences beyond velocity left intact

The plan sanctioned exactly ONE behaviour alignment: send_full's velocity source
(now `GetMovementSpeed()`, matching the tick's Path-C convention — receiver treats
the field as commanded acceleration). Two further divergences were observed and
deliberately NOT touched (out of wave scope; flag for a later stage if wanted):

1. send_full does NOT apply the tick's "PDA in hand → slot = NO_ACTIVE_SLOT"
   filter (join-time snapshot with PDA open ships the raw active slot).
2. send_full resolves the actor via `Level().CurrentViewEntity()` while the tick
   uses `Actor()` (the Wave-2 death-edge fix applied only to the tick).

## R3 (REVIEW) — PLAYER_INVENTORY addon_state source now `from_item`

`send_inventory_snapshot` now captures per-item state via
`XrrItemSnapshot::from_item`. One semantic superset: the old inline code set
`addon_state` only for `CWeaponMagazined`; `from_item` sets it for any `CWeapon`.
No non-magazined CWeapon in Anomaly carries a nonzero addon bitfield, so the wire
bytes are identical in practice. `count` semantics preserved exactly (ammo boxes
can still ship count 0 for an empty box: `is_ammo ? snap.ammo_count : 1`).

## R4 (REVIEW) — begin_inv_mutate covers the 9 MUTATE writers only

INV_ITEM_OP ADD (op 0) and REMOVE (op 1) have a different fixed header (no mask),
so they keep their two-line prologues; forcing them under the mutate helper would
have required a flag param for no gain.

## R5 (REVIEW) — comment-pass retentions

Deliberately KEPT (judged live documentation, not memorial noise):
- `xrr_net_handshake.cpp` protocol-version changelog (interop history — each
  entry documents a wire-format delta).
- `xrr_net_rpc.h` PEER_PROGRESS/PEER_STATS ownership-contract comments.
- `xrr_world_items.cpp` deferred-reject mechanism comment (B13 is a Stage 9 item).
- `xrr_container_sync.cpp` pending-release guard comment (documents a crash class
  the guard still prevents).
- `xrr_proxy_anim.h:49` invalidate_cache comment (current-behaviour contract).

## REFUTED — Lua `RETURN_TRUE` is NOT dead

`xrr_patch_client.script:10` `RETURN_TRUE` is referenced at :322-323
(`sim_squad_bounty.spawn_timer` / `state_timer`). The findings item (F-LOW
"dead RETURN_TRUE helper") is wrong; not deleted.

## NOTE — `xrr_lua_string_list.h` is a new header

The shared achievement/encyclopedia emit/apply pair lives in
`sync/xrr_lua_string_list.h` (registered in the vcxproj + filters). Route sync
ships PAIRS of strings plus an `opened` flag, so it keeps its own emit/apply and
was de-duplicated only via `xrr_copy_strview`.
