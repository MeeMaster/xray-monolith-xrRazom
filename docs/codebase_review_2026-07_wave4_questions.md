# Wave 4 (Stage 6) — open questions & decision log

Status legend: **BLOCKING** = implementation waiting on your answer.
**REVIEW** = implemented on my own judgment; veto/adjust if wrong.

---

## Q1 6.2 — quest_story_effects: wrap BOTH orig() sites (reward wrapper + crate-family wrapper)

**Context.** The finding cited the SUPPRESS_ON_PEER reward wrapper (`orig(actor,npc,p)`
at :233). The CRATE_FAMILY wrapper in the same `apply()` (:261) had the identical
unwrapped `orig()` call — same failure class, same condlist-abort consequence.

**Implemented:** both wrapped in pcall sharing one throttled (5s) `[xrRazom]`-prefixed
error logger. On a reward-effect throw the host also skips the reward broadcast
(effect didn't run → nothing was paid). Additionally both wrappers got an explicit
solo passthrough (`return orig(...)` when neither client nor hosted) so solo keeps
vanilla throw semantics byte-for-byte — the pcall exists only in co-op sessions.

**DECISION (user, 2026-07-02): wrap both.**

---

## Q2 6.5 — xrr_mcm_player_name dedupe: THREE copies existed, not two

**Context.** Besides the two cited locals (ui_main_menu:25, xrr_ui_peer_faction:20)
there is a canonical `_G.xrr_mcm_player_name` in xrr_core.script:30 (applied to
SetNickName at DLL boot). xrr_core's own comment documents the ui_main_menu copy as
deliberate: xrr_core isn't guaranteed loaded at the cold-start menu.

**Implemented (REVERTED):** first attempt had xrr_ui_peer_faction resolve the global
on the assumption that "mid-join ⇒ xrr_core loaded". **That assumption was WRONG and
broke peer join** (2026-07-02 in-game test): the faction dialog is constructed at the
main menu during join, xrr_core was not loaded, the nil-global call aborted dialog
construction — Connecting box closed, peer stranded at menu while the host had already
accepted the connection. Reverted to the original local, now commented as a second
DELIBERATE cold-start duplicate (same rationale as ui_main_menu). ui_main_menu keeps
its marked local as decided.

**OUTCOME: all three copies stay; both menu-side locals are marked deliberate
duplicates of the xrr_core global. Do not re-attempt this dedupe.**

---

## Q3 6.5 — anomalies pending-retry TTL policy

**Context.** Three peer-side pending queues (zone-layer, dyn-anomaly, artifact-path)
retried every 2s forever if their target object never appears (e.g. released on host
before the peer applied it).

**Implemented:** entries stamped with `time_global()` at queue time; appliers drop
entries older than **120s wall-clock** with one `![xrRazom]` log line. The 4th
retry-arm site (HOST dyn update wrapper) got the shared `arm_retry` helper but NO TTL —
its indefinite retry is by design (zones within 15m of a camping actor stay skipped
until the actor moves; a TTL would permanently strand their table state).

**DECISION (user, 2026-07-02): 120s wall-clock.**

---

## Q4 [REVIEW] 6.5 — meet squad nil-guard also guards the get_vertex(commander) call

The cited fix was `squad` used unguarded at :427-428. Guarding `squad` alone makes
`commander` nil-able, and the next line called `get_vertex(commander)` which derefs
`npc:direction()` — a nil commander would just move the crash one line down. The
implemented guard covers the chain: `squad and squad:commander_id() and ...` and
`(commander and get_vertex(commander)) or npc:level_vertex_id()`. Behaviour when the
squad/commander exists is unchanged; when it dissolved mid-tick the NPC falls back to
its own vertex (same fallback the line already had).

**DECISION:** _pending_ (accept = nothing to do)

---

## Q5 [REVIEW] 6.5 — ui_main_menu Connect pcall surfaces the RAW error text

`gm:Connect(input)` is now pcall-wrapped; on throw the message box is dismissed,
the error is logged, and `gm:SetPendingError(tostring(err))` hands it to the existing
PendingError watchdog in `main_menu:Update` (the :261 "not connecting" consumer shows
it via `game.translate_string`, which passes unknown strings through unchanged). So the
user sees the actual Lua error rather than a generic "invalid address". If you prefer
the generic `ui_xrr_invalid_address` string instead, it's a one-line change.

**DECISION:** _pending_

---

## Q6 [REVIEW] 6.4 — drx owner-table reset: apply() reset + session-cleanup hook

`_G.xrr_cf_task_owner = {}` at the top of `apply()` (once per Lua VM / new game or
reconnect) plus `xrr_register_cleanup(function() _G.xrr_cf_task_owner = {} end)`
(fires in `xrr_session_cleanup` on session end/disconnect). Within-session leaks from
abandon/fail still park a stale entry until session end — clearing those would need a
task_callback hook on the fail path, which is more machinery than the LOW finding
warrants (a stale entry only matters if the same task id completes later owned by
nobody, and the :242 lookup then simply misses → vanilla host behaviour).

**DECISION:** _pending_ (accept = nothing to do)

---

## Q7 [DIAGNOSED, FIX HELD] Autosave sidecar missing — PeerDb lifetime is session-scoped but the sidecar policy is world-scoped

**Symptom (2026-07-02 in-game):** host loaded "riabk - autosave", no `.xrr_peers`
sidecar next to it → PeerDb empty → kulya routed to the faction screen despite the
world containing his progress. Sidecar exists next to another (manual) save.

**Write path is NOT the bug.** Autosaves reach the sidecar writer with a real name:
`autosave_manager.cpp:72` → `M_SAVE_GAME "riabk - autosave"` →
`CALifeStorageManager::save` (`alife_storage_manager.cpp:112`) →
`xrr_on_alife_save(save_name)`.

**Root cause — lifetime mismatch.** `end_session()` (`xrr_net_manager.cpp:1359`)
does `m_peer_db.clear()`, treating PeerDb as *session* state. Sequence:
co-op with kulya → manual save X (sidecar ✓) → session ends → PeerDb wiped →
host keeps playing the same world solo → autosave fires →
`XrrPeerDb::save` hits `has_any_character() == false` (`xrr_peer_db.cpp:264`)
→ sidecar skipped — and that branch would even DELETE a pre-existing autosave
sidecar. Later host-from-autosave: `start_host` fallback
(`xrr_net_manager.cpp:1123`) finds no `riabk - autosave.xrr_peers` → faction screen.

**DECISION (user, 2026-07-02, superseding earlier hold): IMPLEMENTED** under the
sharpened invariant — *the sidecar is the SINGLE SOURCE OF TRUTH; it is
created/rewritten/deleted only at save creation, and PeerDb lifetime == world
lifetime (never session)*:

- `xrr_on_alife_load(game_name, loaded_from_save)` bridge seam added at the end
  of `CALifeUpdateManager::load` — the single funnel every world creation passes
  through (save load AND `new_game`). Delegates to new
  `XrrNetManager::on_alife_load` (`xrr_net_level_change.cpp`): clear PeerDb →
  re-read sidecar (save loads only) → re-bind live peer connections
  (nickname→netid/connected; pending/RESET peers have no sidecar entry so they
  don't match — behaviour-identical to the old `peers_to_keep` rebind, which was
  folded into this helper and deleted).
- `end_session()` no longer clears PeerDb (root cause removed).
- Both `start_host*` fallback reloads removed — redundant under the seam.
- `on_host_save_load` (both peerless and peered step-7 paths) now calls
  `on_alife_load` — the pre-load run makes routing decisions; the seam re-runs
  it post-load, idempotently.
- Disk mutation remains exclusively `xrr_on_alife_save` at save creation
  (including the delete-when-no-characters overwrite semantics — per policy).

C++ change → needs the full rebuild already owed for the Wave-3 fixups.
Test: co-op with kulya → manual save → end session → play solo → autosave →
verify `riabk - autosave.xrr_peers` exists → host from autosave → kulya joins
straight in (no faction screen). Plus New Game after co-op → first save writes
NO sidecar.

---

## Notes (no decision needed)

- **6.1 pump station:** `f_stage[0]` now early-returns off-host (belt-and-suspenders
  per decision 0.3). Returning nil is safe: the caller (`gd_task_status_functor`,
  :466) does `f_stage[stage] and f_stage[stage](...) or stage` → task stays at its
  current stage. The stage machine itself untouched.
- **6.2 disguise:** whole `disguise_update` body moved to `disguise_update_impl`,
  the registered entry is now a pcall shield with a 5s-throttled error log. Fail
  open = skip the tick; both peer and host paths covered (both deref chains).
- **6.3 activatables:** standard `_applied` one-shot guard (pattern copied from
  xrr_patch_currency). Re-apply would have double-registered the two
  actor_on_update pollers + the cleanup hook.
- **6.4 net_server:** `OnEntityDespawnRequest` / `OnPeerStashDeploy` now gate on
  `XrrIsHosted()` with an explanatory comment (XrrIsHost() is true in solo; these
  are host-side peer-request handlers, unreachable without a session, so this is
  alignment not a behaviour change).
- **6.4 weather PSI guard:** join-bulk collector now packs
  `PSI_CLASS and psi_storm_manager.get_psi_storm_manager()` — aligned with the
  :47-53 resolver.
- **6.5 dream_callback dedupe:** shared `local_nap_dream()` at file scope; host
  override keeps its `_xrr_host_local_nap` gate + vanilla fallthrough, peer
  assigns the shared function directly. Bodies were semantically identical
  (only a cosmetic `if db.actor` line-break differed).
- **6.5 phantom cache:** `xrr_register_cleanup` hook clears `_phantom_sec_cache`
  on session end (object ids are per-session).
- **Tooling note:** the sandbox's mounted repo view served stale/truncated content
  for freshly edited files (luaparse over the mount produced phantom EOF errors;
  native reads confirm the files are intact). Syntax was verified by structural
  review of every hunk; solo boot is the definitive load check.
