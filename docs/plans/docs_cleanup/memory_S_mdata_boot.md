# Ledger: memory notes for package S (m_data and the boot hold)

Sources (in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`):
`project-peer-mdata-copy-class-staleness.md` and line 46 of `memory-index-project-history.md`.
Treated as claims; each checked against the tree and, for mod claims, the GAMMA MO2 tree
(`D:\GAMMA\mods`, from `build.local.ps1`).

## 1. Verdict

Not deleted by this pass (memory). After the guide section "Actor pstor and m_data" holds the
sweep, the note shrinks to a pointer plus what only memory holds (the untested gate and the deferred
copy-class keys). The history-index line is repointed once the §7 residuals sit in the guide's Known
gaps.

## 2. Facts to fold (verified)

### From `project-peer-mdata-copy-class-staleness.md`
- `sleep` / `drink` were dropped from the manifest in f860ff4ce (2026-08-28, "fix(sync): drop
  sleep/drink from the peer m_data manifest", touches only `xrr_peer_mdata.script`; on develop-mt).
  Verified: neither key is in `manifest` (`xrRazom/gamedata/scripts/xrr_peer_mdata.script`).
  `PEER_CONDITION` is the channel for hunger/thirst/sleep (`net/xrr_msg_table.h` row comment:
  "peer-authored, host-persisted"; restore `xrr_send_peer_condition_restore`,
  `sync/xrr_peer_report.cpp`). → guide: the `tb_relations`-style example for "one value, one
  channel" (**missing**).
- The copy-class mechanism holds under the current sweep: the tick never fires `save_state`
  (`xrr_peer_mdata_tick` → `sweep`, `sync/xrr_peer_mdata.cpp`); only boundaries prime. → guide
  (folded via the design ledger, "The contract").
- `RF_freq` copy class: verified in `417- New Extensible RF Sources - Catspaw/…/item_radio.script`,
  local `save_state` copies the scalar `_freq` into `m_data.RF_freq` (the line the note cites, 1263,
  is right). `disguise_state` copy class: verified in `G.A.M.M.A. Disguise does not remove
  patches/…/gameplay_disguise.script` `save_state` (`m_data.disguise_state = is_disguised`, line
  1116, right). → guide known gaps (copy-class keys).
- `gameplay_disguise` writes `default_faction` straight into `alife_storage_manager.get_state()` in
  `update_default` (line 188, right), outside `save_state`, and the key is not in the manifest.
  Verified. But see MB17: another channel now covers it.
- "How to apply" rule (check for a competing live channel; check alias vs copy class before adding a
  manifest key). Still right. → guide, as the manifest rule's how-to (**missing**).

### From `memory-index-project-history.md:46`
- "review gates in `docs/designs/peer-authority/xrr_peer_item_fact_authority.md` §7 and
  `docs/designs/session/xrr_actor_state_before_first_update.md` §7." The second target is folded in
  this package; its §7 items get homes in `session_lifecycle.md` Known gaps (design ledger §4). The
  first target belongs to another package.

## 3. Decisions worth keeping

- **One value, one channel.** The losing channel in the sleep bug was the newer, more sophisticated
  one; a staleness rationalised in a code comment ("what a boundary-only harvest ships anyway") hid
  it. The rule is already in the guide; the example (sleep/drink) is not.

## 4. Open items

| Item | Code confirms open? | In-game status | Home |
|---|---|---|---|
| Sleep/drink revert on crash-rejoin, fixed by f860ff4ce | fix present | "Not verified in-game — needs sleep → crash → rejoin" | stays in memory (ask the user first) |
| `disguise_state`, `RF_freq` copy class: changes since the last boundary are lost on a crash; a stale `is_disguised` does not self-correct | yes (tick never primes) | — | guide known gaps; memory keeps "deferred with the user" |
| `default_faction` not in the manifest, "probably a bigger hole" | **probably closed** by the faction channel (MB17); not verified in-game | — | memory, reworded as "confirm in-game" |
| Disguise restored by two channels (`disguise_state` in the manifest + `xrr_patch_disguise` restore) | suspected, see design ledger §8(b) | — | code_issues_to_revalidate |

## 5. Contradictions

- **MB15.** Note: "mdata apply runs at `xrr_net_manager.cpp:1085`, after `dispatch_pending` at
  `:968`, so it lands after the PEER_CONDITION restore and overwrites it." Code: the apply moved to
  world-create (`XrrPendingRestore::apply_mdata` from `inject_at_world_create`, via
  `xrr_inject_peer_gear`), ahead of the actor and of the `PEER_CONDITION` restore (`jf=0`, sent from
  the avatar spawn, `player/xrr_peer_proxy.cpp`). The order the note describes no longer exists; the
  line numbers are stale. The sleep fix stands either way (one channel). Same finding as the design
  ledger's MB6 (guide and script say "the blob applies last").
- **MB16.** Note vocabulary: "the mdata rotation reads `m_data[key]` via `live_key()`", "A crash
  skips `collect()`", "the `live_key` comment". Code: the rotation, `xrr_peer_mdata_live_key`,
  `collect` and `stamp` are gone (18f59d3b1, 2026-09-12); a C++ sweep reads every key every 5 s.
  The copy-class conclusion survives; the mechanism text is stale.
- **MB17.** Note: `default_faction` "is not in the manifest at all, so a peer never persists it.
  Probably a bigger hole for disguise than `disguise_state`." Code: `xrr_callbacks.on_game_load`
  writes `alife_storage_manager.get_state().default_faction` from `XrrNet():PendingJoinFaction()`
  (the PeerDb faction) on every connected join, and `xrr_handle_peer_faction_change`
  (`sync/xrr_disguise_sync.cpp`) keeps `PeerPlayerData::faction` current from `PEER_FACTION_CHANGE`.
  So it is re-derived each join. Not checked: whether every `update_default` call reaches
  `PEER_FACTION_CHANGE` (e.g. a faction change while disguised). Probably closed; confirm in-game.
- **MB18.** Note: `disguise_state` has "No competing channel". Code: `xrr_patch_disguise.script`
  restores the disguise from the host's `disguise_faction` (`apply_pending_restore`), a second
  channel for the same state; when the host says "not disguised" it leaves `is_disguised` as the
  m_data blob set it. Suspected defect (design ledger §8b), medium-low confidence.
- **MB19.** History index line 46 points at `xrr_actor_state_before_first_update.md §7` as a home
  for open review gates; after this package that §7 is gone. Repoint (below).

## 6. Proposed new bodies (phase 3)

### `project-peer-mdata-copy-class-staleness.md`

Frontmatter description: "Peer sleep/thirst revert on crash-rejoin: one value on two channels;
fixed f860ff4ce (2026-08-28), untested in-game; two copy-class keys deferred"

Body:

> GAMMA report: a peer sleeps, crashes, rejoins at pre-sleep tiredness. Cause: `sleep` / `drink`
> rode both `PEER_CONDITION` and the peer m_data manifest, and the m_data copy was stale (the mods
> rebuild their table inside `save_state`, which the 5 s sweep never fires). Fixed by dropping both
> keys from the manifest (f860ff4ce). **Not verified in-game** — needs sleep → crash → rejoin.
>
> Mechanism, manifest rules, alias vs copy class: `docs/guides/session_lifecycle.md` "Actor pstor
> and m_data".
>
> **How to apply:** before adding a manifest key, check that no other channel replicates it, and
> whether the mod aliases its live table into m_data (exact to 5 s) or rebuilds it in `save_state`
> (copy class, fresh only at boundaries).
>
> Deferred with the user:
> - `disguise_state` and `RF_freq` are copy class (GAMMA's winning copies:
>   `G.A.M.M.A. Disguise does not remove patches` `gameplay_disguise.script` `save_state`;
>   `417- New Extensible RF Sources` `item_radio.script` `save_state`): changes since the last
>   boundary are lost on a crash. `disguise_state` is also restored by `xrr_patch_disguise`, a
>   second channel (suspected defect, in `code_issues_to_revalidate.md`).
> - `default_faction` (written by `gameplay_disguise.update_default`, not in the manifest) is
>   re-seeded each join from the PeerDb faction (`xrr_callbacks.on_game_load`); confirm in-game that a
>   faction change survives a rejoin.

(Drops: line numbers in `xrr_net_manager.cpp`, the rotation / `live_key` / `collect` text, the
"Why" paragraph's comment history, the "Related" line unless the guide does not link
`immersive_sleep.md`.)

### `memory-index-project-history.md` line 46

> Open items moved into the docs they cite: `docs/perf/83_complexity_audit.md`,
> `84_pr27_review_findings.md`, `86_optick_host_captures_2026-09-15.md`; review gates in
> `docs/designs/peer-authority/xrr_peer_item_fact_authority.md` §7 and the boot hold's in
> `docs/guides/session_lifecycle.md` Known gaps.

(The `xrr_peer_item_fact_authority.md` §7 pointer is another package's to repoint.)

## 7. Drop list (phase 3)

- The two stale line numbers and the "after `dispatch_pending`" ordering (MB15).
- `live_key` / `collect` / rotation wording (MB16).
- "probably a bigger hole" (MB17).

## 8. In-game status questions for the user

- Sleep → crash → rejoin after f860ff4ce: ever run?
- A faction change (e.g. joining a faction mid-session) surviving a peer rejoin: ever seen?
- A disguised peer that rejoins after the host saw the disguise end: does it come back disguised?
