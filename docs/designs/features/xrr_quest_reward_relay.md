# Quest rewards: run the installed code, never re-derive an amount

Status: implemented (changes 1–4, 2026-10-26). Verified in-game on GAMMA, host + 1 peer: verification items 2 and 3, plus relayed `reward_random_item` / money; item 1 (artefact fetch) counted by the user as covered by the other fetch runs. Not run: 4 (three players) and 5 (solo). Gap fix in xrRazom proper — no per-mod patches, no new message slot, no QUEST_REWARD payload change (so no protocol bump).

## Problem

xrRazom computes several quest rewards itself, from hand-copied vanilla formulas. Any mod that rewrites a formula drifts silently, and the copies are already wrong against vanilla.

- **Fetch** (`fetch_reward_and_remove`, "frar"): `xrr_quest_reward.calc_fetch_money` pays `cost × count × eco_rewards × mult ±10%` to the host *and* every peer. The host's real frar payment is muted (`arm_fetch_pay_mute` / `consume_fetch_pay_mute` in `xrr_patch_quest_story_effects.script`), and `xrr_patch_quests.script` calls `calc_fetch_money` twice inside `task_callback` (once for the peers' share, once as the host's own `relocate_money`).
- **Condlist reward effects**: `REWARD_CAPTURE` in `xrr_patch_quest_story_effects.script` re-implements `reward_money`, `reward_random_money` and `reward_random_money_by_dist` from their arguments.
- **Multifetch** (vanilla `tasks_multifetch.script`, `multifetch_remove`): pays the host through `db.actor:give_money` directly. Peers get nothing, and peers skip `multifetch_remove` (`xrr_patch_task_guards.script` HOST_ONLY).

### What the real fetch formula does

Vanilla `tasks_fetch.script` frar prices the items actually found in `db.actor`'s inventory: `Σ cost/max_use × uses × condition² × mult`, a 50 floor, and for artefacts a factor of 0.6 / 0.5 / 0.4 by `game_difficulties.get_eco_factor("type")`. It then calls `reward_random_money(total − 10%, total + 10%)` from a 1 s `CreateTimeEvent`. Our copy drops condition², `max_use`, the floor and the artefact factor — on GAMMA's economy an artefact fetch overpays ≈2.5×, more for a low-condition artefact.

GAMMA on top of that:

| Mod (G.A.M.M.A. profile) | Change |
|---|---|
| `463- Tasks QoL Pack - Serious` → `tasks_fetch.script` (wins over `G.A.M.M.A. ZCP 1.4 Balanced Spawns`) | Skips belt artefacts; a weapon's condition is the average of its parts |
| `G.A.M.M.A. Quests Rebalance` → `xr_effects.reward_random_money` | Per-map multiplier `maps_reward_mult` — inert: both `local map` sit inside `if` blocks, so the lookup reads a stray global. Mirror it, don't fix it |

None of this needs to be known once the installed code does the pricing.

## Principle

A reward reaches a peer in one of two ways, both already in the tree:

1. **Relay the call** (default) — `relay_call(name)` puts `@<effect>:<args>` in the QUEST_REWARD items blob; the peer's `OnQuestReward` (`xrr_patch_quests.script`) runs `xr_effects[<effect>]` locally. The peer runs its installed effect, so it gets the mod's formula and its own random roll.
2. **The host's outcome** — only when the effect reads host-only state (the host's inventory, a task var the same `on_complete` clears). Measure it as a `db.actor:money()` delta; never recompute it.

## Changes, one commit each

### 1. `REWARD_CAPTURE` → relay (`xrr_patch_quest_story_effects.script`)

- `reward_money`, `reward_random_money`, `reward_exact_money`, `reward_item`, `reward_random_item` → `relay_call(...)`.
- `reward_random_money_by_dist` → the host's money delta. Its task var is `pstor_reset` by the same `on_complete`, and task vars reach peers only through `QUEST_LIST_RESPONSE` (`xrr_quest_serialize.collect_task_variables`), never for host-taken tasks, so a peer-side run would fall to `n = 1`. Suggested shape: capture functions take `(p, host_money_delta)`; the wrapper reads `db.actor:money()` before `pcall(orig)` only when a capture exists and the machine is hosted.
- Delete `eco_rewards()` once unused. `give_*` entries stay as they are.
- Check on the peer side: `OnQuestReward` calls the *wrapped* effect; with `XrrIsClient()` and `xrr_in_condlist_effects == false` it must reach `pcall(orig)`. `reward_item`'s `alife_create_item` into the peer's actor is the path `OnQuestReward` already uses for plain sections.
- Player-visible change: one money news line per relayed effect instead of one combined line. Today `reward_random_item` already rolls separately from the host, but one blob goes to all peers, so 2+ peers share one item; after this every player rolls their own.

### 2. Fetch: relay frar's price range (`xrr_patch_quest_story_effects.script`, `xrr_patch_quests.script`, `xrr_quest_reward.script`)

- Turn the mute into a relay: the frar wrapper records `_G.xrr_completing_task_id` when it arms (keep a small FIFO and the 3 s expiry — frar can return early without paying). When the matching `reward_random_money` fires outside a condlist on the host, let `orig` pay the host, then `XrrAlife():SendQuestReward(task_id, 0, "@reward_random_money:<min>:<max>")`. The args here are numbers — `tostring` them.
- Result: the price is the installed frar's (condition², artefact factor, belt and weapon-parts rules), and each player rolls their own ±10% through their own `reward_random_money`. The fetch pay arrives as a second QUEST_REWARD ≈1 s after the combined one; the C++ handler (`handle_quest_reward`, `xrr_rpc_pda.cpp`) and `OnQuestReward` are stateless, so that is safe.
- Delete `calc_fetch_money`, both calls and the host `relocate_money` in `task_callback`, the `fetch_money` parameter of `xrr_quest_reward.broadcast`, and the fetch mention in that file's header.
- Known gap (log only): if frar finds nothing (`no fetch item found`), nobody is paid.

### 3. Gather the party's delivery before completion (C++ `sync/xrr_possession.*`, binding `net/xrr_net_script.cpp`, Lua `xrr_patch_quests.script`)

frar, `multifetch_remove` and `remove_item` all walk `db.actor`'s inventory, so items a peer carries are invisible to them; today `ConsumePartyItems` destroys the peer's share *after* the replay, unpriced. Align with vanilla instead: before completion, move the peers' share into the host actor, then let the installed `on_complete` price and consume it.

- **C++:** a transfer sibling of `xrr_consume_party_section` — same candidate collection over `peer_db()` and the same smallest-first order, but `xrr_transfer_item(id, host_actor_id, nullptr, nullptr)` instead of `xrr_release_entity`. Share one collector (a `to_parent` parameter or a helper); expose it as an `XrrAlife()` facade method next to `ConsumePartyItems`. `xrr_transfer_item` drives vanilla `GE_TRADE_SELL/BUY` and updates PeerDb; the move reaches peers through the normal possession pipeline (the gift-to-host path in `xrr_net_rpc.cpp` uses the same call).
- **Lua gate:** wrap `task_manager.CRandomTask.task_complete` on the host. It is engine-polled and is where vanilla consumes `forced_status`, so both completion sources (a host dialog's `set_task_completed`, a peer's forced state) pass through it. Early-out to `orig` unless the task is about to complete (`forced_status == "complete"` or `last_check_task == "complete"`) — this runs every frame per task, so the common path allocates nothing. When completing: compute the needed sections (extract the `need_by_sec` block of `task_callback` into a function both use), start the gather once, and return `false` *without* calling `orig` (so `forced_status` is not consumed) until `get_personal_item_count(sec) >= need` for every section or ≈2 s pass; then call `orig`.
- The post-replay `ConsumePartyItems` stays as the backstop (its remainder becomes 0 normally).
- Trade-off for a comment: a multi-use item's leftover uses now land in the host's inventory, not the peer's.
- In-game, this is also the proof that a host-initiated transfer *out of* an avatar reaches the peer (the traced gift path is peer-initiated).

### 4. Multifetch (`xrr_patch_quests.script`)

- Party tracking: `task_watch_entry` / the TEAM PASS in `check_task` already make presence tasks party-aware, but multifetch isn't registered. When `status_functor == "multifetch_status_functor"`, add `required_item_<i>` with `required_item_<i>_num` to `pass`. Optional items stay host-only (note it).
- Payout: wrap `multifetch_remove` on the host and pass its money delta to `xrr_quest_reward.accum_add(delta, "")` while `_G.xrr_completing_task_id` is set, so it rides the combined QUEST_REWARD. Vanilla multifetch has no randomness, so everyone receiving the same figure matches vanilla. Install it after `apply_host_only_guards` (`install_host_after_hooks`).

## Not doing

- Extending `calc_fetch_money` with the missing factors — a bigger copy that drifts with the next mod.
- Patches for Tasks QoL, ZCP or Quests Rebalance.
- A new message slot.

## Open

- **`drx_sl_money_task_payment` is the host's to pay.** The DRX money tasks (10 in base
  Anomaly's task ltx) take a fee through this effect. It is in `SUPPRESS_ON_PEER` with no capture, so the host
  pays the fee even when a peer did the task. It is the mirror image of a reward and needs the
  task's owner, as `drx_sl_change_factions` has (`_G.xrr_cf_task_owner`).

## Verification (in-game, by the user)

1. Host-held artefact fetch on GAMMA: the host's pay matches solo GAMMA for the same artefact and condition; the peer's pay is in the same ±10% range.
2. Peer-held fetch: the item leaves the peer before completion lands, both players are paid, no `no fetch item found` in the host log.
3. Multifetch with a peer holding one required item: the task completes and both players are paid the same amount.
4. Three players: a `reward_random_item` task gives each peer its own roll.
5. Solo (no session): every wrapped path is byte-for-byte vanilla.
