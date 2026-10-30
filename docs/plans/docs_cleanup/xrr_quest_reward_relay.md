# Ledger: docs/designs/features/xrr_quest_reward_relay.md

Package Q, target `docs/guides/quest_task_sync.md` (sections "Rewards", "Team progress on the host" →
Turn-in). `QSE` = `xrRazom/gamedata/scripts/xrr_patch_quest_story_effects.script`, `QR` =
`xrr_quest_reward.script`, `QP` = `xrr_patch_quests.script`, `TG` = `xrr_patch_task_guards.script`,
`POS` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`.

## 1. Verdict

**TRIM → `guides/quest_task_sync.md`, with no design remainder (effectively FOLD).** Changes 1–4 are
all built (ef50eff57 + de65ded55 per memory). What is left is (a) the test gates — 3 players, solo
regression — which go to memory, and (b) the "Open" `drx_sl_money_task_payment` fee, which is a
known gap with an obvious fix direction (route by `_G.xrr_cf_task_owner`, which already exists for
the same tasks), not a design. Nothing stays in `designs/`.

**†:** none on the Rewards / Turn-in mechanism (host + 1 peer verified per design status and memory);
3-player and solo stay in memory as gates.

## 2. Facts to fold

### Relay the call (change 1)
- ALREADY IN GUIDE (Rewards, source 2): `REWARD_CAPTURE` entries relay as `@<effect>:<args>` in the
  items blob; the peer runs its own installed effect (mod formula, own roll);
  `reward_random_money_by_dist` sends the host's money delta.
- ADD: `relay_call(name)` (`QSE:50-56`) builds `@name:arg1:arg2…` with every arg `tostring`'d, money 0.
  Relayed: `reward_money`, `reward_random_money`, `reward_exact_money`, `reward_item`,
  `reward_random_item`, `drx_sl_reward_random_rifle`, `drx_sl_reward_random_artefact`,
  `increase_rank`, `decrease_rep`, `devushka_quest_one_reward` (`QSE:60-78`). The `give_actor` /
  `give_item` / `give_items` / `give_letter` captures send plain sections instead
  (`QSE:69-72`), which the peer creates with `alife_create_item` (`QP:2007-2010`).
- ADD: the money delta is measured only when a capture will run: `money_before = db.actor:money()`
  taken only for an outermost, hosted, in-condlist captured call (`QSE:211-213`), delta passed as the
  capture's second argument (`QSE:227`).
- ADD: peer side: `OnQuestReward` (`QP:1986-2013`) splits the blob on `,`; an `@`-entry calls the
  peer's *wrapped* `xr_effects[eff]` with string args parsed by `:`; the wrapper reaches `pcall(orig)`
  because a client outside a condlist is not suppressed (`QSE:200-205`).
- ALREADY IN GUIDE: only the outermost wrapped effect captures (`_G.xrr_in_reward_effect`, `QSE:211-216`);
  goodwill is not captured (`QSE:58-59`).
- FIX (guide Rewards ¶ "Other senders"): "a reward effect fired by a restrictor (id `restrictor`)" — code
  sends id `restrictor` for any captured effect fired from *any* condlist on the host outside a task
  completion (`QSE:233-235`): restrictors, NPC logic, smart terrains. Wording only.
- ADD (Decisions): `eco_rewards` / `calc_fetch_money` are gone — grep finds neither anywhere in
  `xrRazom/gamedata/scripts`, repo-root `gamedata/` or `src/xrGame/xrRazom`. No reward amount is
  re-derived from a copied formula.

### Fetch pay (change 2)
- ALREADY IN GUIDE (Rewards ¶ "frar pays from a 1 s timer"): frar wrap arms a relay; the matching
  outside-condlist `reward_random_money` pays the host via vanilla and goes to peers as a second
  `QUEST_REWARD` (`fetch pay relayed`).
- ADD: the arm is a task-id FIFO with a 3 s expiry (`_frar_pending`, `arm_fetch_pay_relay` /
  `take_fetch_pay_relay`, `QSE:121-133`) because frar can return early without paying; the frar wrap
  arms only when hosted and inside a completion (`QSE:244-255`, once-guarded so a re-apply cannot arm
  twice). Only a `reward_random_money` fired outside a condlist on the host takes an entry
  (`QSE:207-208`); a condlist-fired one is a real reward.
- ADD: vanilla frar calls `xr_effects.reward_random_money(actor, npc, {min, max})` from a 1 s
  `CreateTimeEvent("delay_reward")` (vanilla `tasks_fetch.script:206`, `:234`), so each peer rolls
  its own ±10 % over the installed frar's price (condition², artefact factor, GAMMA's belt/weapon-parts
  rules come free).
- ADD (known gap): if frar finds no item (`no fetch item found`), nobody is paid.

### Party gather before completion (change 3)
- ALREADY IN GUIDE (Turn-in steps 1–3): `task_complete` wrap holds a completing task until the party's
  share is in the host actor (`GatherPartyItems`) or 2 s; vanilla `on_complete` then prices and
  removes; `ConsumePartyItems` takes the remainder after the replay; `ArmQuestConsume`.
- ADD: `xrr_gather_party_section` (`POS:1595-1623`, decl `xrr_possession.h:150-152`, binding
  `XrrAlife():GatherPartyItems`, `net/xrr_net_script.cpp:940`, `:1320`) moves each candidate with
  `xrr_transfer_item(id, host_actor_id, …)` (vanilla trade events, PeerDb updated); it shares
  `collect_party_candidates` (`POS:1562-1593`) with `xrr_consume_party_section` (`POS:1625-…`):
  connected peers only, items with a host entity under the avatar, **belt copies last** (GAMMA's frar
  never takes a worn artefact), then smallest first. Units are uses for a multi-use section.
- ADD: Lua side (`QP:462-487`, `:1052-1071`): `start_gather` asks only for the shortfall over the host's
  own count (`get_personal_item_count`, `QP:82-92`) and returns false when nothing moved, so a task
  with nothing to gather never waits; the wait record is dropped if left 1 s past its deadline (a
  completion that failed while held). The needed sections come from `completion_need_by_sec`
  (`QP:435-460`), the same function `task_callback` uses for the backstop.
- ADD (trade-off): an unsplittable multi-use item moves whole; its leftover uses stay in the host's
  inventory (`POS:1610`).

### Multifetch (change 4)
- ALREADY IN GUIDE (team pass lists "multifetch's required items"): `task_watch_entry` adds
  `required_item_<i>` × `required_item_<i>_num` to `pass` for `multifetch_status_functor`
  (`QP:385-397`). ADD: optional items stay host-held (code comment `QP:385-386`).
- ALREADY IN GUIDE: `multifetch_remove` money delta joins the accumulator, same figure for everyone.
  Anchor: `install_host_after_hooks` in `TG:146-158` (wrapped after the `HOST_ONLY` guard, so the onion
  is peer-guard(host-hook(orig)), `TG:129`).

## 3. Decisions worth keeping

- **Run the installed code, never re-derive an amount.** A reward reaches a peer either as a relayed
  call (default: the mod's formula, the peer's own roll) or as the host's measured outcome (only when
  the effect reads host-only state). Rejected: extending `calc_fetch_money` with the missing factors
  (a bigger copy that drifts with the next mod); per-mod patches for Tasks QoL / ZCP / Quests
  Rebalance; a new message slot.
- **Align turn-in with vanilla**: move the party's share into the host actor before completion and
  let the installed `on_complete` price and consume it, instead of destroying peer items unpriced.
- **Why the old copy was wrong** (one line): it dropped condition², `max_use`, the 50 floor and the
  artefact factor — an artefact fetch overpaid ≈2.5× on GAMMA.
- Player-visible: one money news line per relayed effect; with 2+ peers each rolls its own random
  item.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| `drx_sl_money_task_payment`: the change-factions fee (the 10 `drx_sl_*_cf_task_1` tasks) is in `SUPPRESS_ON_PEER` with no capture, so the host pays even for a peer's cf task. Fix direction: route by `_G.xrr_cf_task_owner[tid]`, which `drx_sl_change_factions` already uses and which is still set when the payment runs (it precedes the change in `on_complete`) | yes (`QSE:13`; no routing in `xrr_patch_quest_drx.script:124-142`) | — | guide known gaps (Rewards/DRX) |
| frar finds nothing → nobody paid | yes (by design) | — | guide known gaps |
| 3-player per-peer rolls (verification 4) | — | not run | memory |
| Solo byte-for-byte vanilla (verification 5) | statically: every wrap early-outs on `not (XrrIsClient() or XrrIsHosted())` (`QSE:200-202`) or `XrrIsHosted()` gates | not run | memory |
| Weapon-matched ammo of the barrier hand-in not shared | already in guide | — | ALREADY IN GUIDE |

## 5. Contradictions (also in `contradictions_Q.md`)

- **R1 the "DRX money tasks".** Design §Open: "The DRX money tasks (10 in base Anomaly's task ltx) take
  a fee". Vanilla: the 10 are the change-factions tasks (`drx_sl_*_cf_task_1`, e.g.
  `tm_escape.ltx:208`), whose `on_complete` runs `drx_sl_money_task_payment(<tid>_fetch)` then
  `drx_sl_change_factions(...)`. The guide must name them as the change-factions fee.
- **R2 candidate order.** Design §3: "same smallest-first order". Code: belt copies last, then smallest
  first (`POS:1558-1561`, `:1591-1592`). Built with an addition.
- **R3 relay set.** Design §1 lists five relayed effects; code relays ten (adds the DRX rifle/artefact,
  `increase_rank`, `decrease_rep`, `devushka_quest_one_reward`). Built beyond the design.
- **R4 guide "Other senders".** Guide: "a reward effect fired by a restrictor (id `restrictor`)". Code:
  any condlist outside a completion (`QSE:233-235`). Wording.
- **R5 guide link.** Guide Rewards ends "The full design, the formula history and the open items are
  in xrr_quest_reward_relay.md"; the doc is deleted — move the DRX fee gap into the guide.

## Code comments

- `QSE:5-6` file header: "Condlist-fired reward/economy effects run on the host only and are broadcast
  to every peer" — most are now relayed as calls the peer runs itself, and several suppressed effects
  (`reward_stash`, `give_treasure`, `drx_sl_money_task_payment`, the goodwill/relations set) are not
  broadcast at all. Stale.
- `xrr_rpc_pda.cpp:343` (`xrr_pda_send_quest_accept`): "Pseudo-ids (__barrier_*, __companion_*)" —
  `__companion_add` / `__companion_remove` exist and go through `SendQuestAccept` to
  `_G.xrr_story_quest_handlers` (`xrr_patch_companions.script:584-585`, `:609-620`), so the comment is not wrong, only partial
  (also `__drx_*`, `__dlg:*`, `__yan_*`, `__arena_give_reward`). Conversely the guide's Local tasks
  ¶ lists `__drx_sl`, `__barrier_*`, `__dlg:*` and omits `__companion_*` — guide ADD, not a comment fix.

## Suspected defects

1. **`_G.xrr_in_reward_effect` is never seeded** (`QSE:211-216`): read nil and reset to nil around
   every wrapped effect in a session. The same file says a nil global read is an auto_load file probe
   (`QSE:156`) and seeds its other flags false; this one isn't, so each outermost reward effect costs
   a probe. Impact: perf only. Sure about the code shape; the probe cost relies on that comment.
2. **The frar FIFO can be taken by an unrelated pay** (`QSE:207-208`): any host `reward_random_money`
   fired outside a condlist (a dialog action, another mod's direct call) within 3 s of a completion
   takes the entry and relays under that task id, and frar's own pay is then not relayed. Low
   probability.
3. **`OnQuestReward` arg parsing** (`QP:2001`): `:([^:]+)` drops an empty argument and shifts the
   rest; an arg containing `,` would split the blob. Condlist args cannot contain `:`, so low.
4. **DRX cf fee charged to the host** (§4 row 1). Sure (code-confirmed); behavioural, not a crash.

## In-game questions for the user

1. Has a 3-player `reward_random_item` task been run (each peer its own roll)?
2. Has a solo (no session) quest completion been checked since the relay — fetch pay arrives once, no
   double news?
3. Has a peer done a change-factions (cf) task since — who paid the fee?

## 6. Drop list

- Status line, the "one commit each" framing, "no protocol bump".
- "What the real fetch formula does" and the GAMMA mods table (Tasks QoL, Quests Rebalance's inert
  `maps_reward_mult`) — no longer needed once the installed code prices; keep at most the ≈2.5×
  line in Decisions.
- The pre-fix description (`arm_fetch_pay_mute` / `consume_fetch_pay_mute`, the two
  `calc_fetch_money` calls, the host `relocate_money`) — history.
- "Suggested shape" and "Check on the peer side" notes (answered by the code).
- "In-game, this is also the proof that a host-initiated transfer out of an avatar reaches the peer" —
  verified by the memory's peer-held fetch run; drop.
- Verification list (run items → nothing; unrun → memory).
