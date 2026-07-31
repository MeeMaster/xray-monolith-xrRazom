# Prompt — three-player (host + 2 peers) session log analysis

Paste everything below the line into a fresh session once the logs exist.
Written 2026-07-27, after the shared-id-space refactor wave (proto 65).

---

## Task

Analyse the logs of a **three-player co-op session (host + TWO peers)** on branch
`refactor/shared-id-space-refactor`. This is the first multi-peer run ever made:
every stage of the shared-id-space refactor was gated with two players only, and
several mechanisms are *known to be untested* with a third machine present. Your
job is to find out whether they hold, using the logs.

Read the logs FIRST and reason from them. Do not infer what happened in-game from
the code — ask me about anything the logs cannot show (what I saw on screen, what
I did in what order). If the logs contradict a claim in this prompt, trust the
logs and say so.

## Logs

- Host: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer 1: `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- Peer 2: **ask me for the path** — a third install did not exist when this prompt
  was written.
- `xray_riabk.bkp` next to each = the *previous* run. The `.log` tail is buffered
  and only fully flushed on a clean exit, so if I force-quit, the `.bkp` of the
  next run is the better source. Check file mtimes before trusting either.

## What this refactor changed, so you can read the lines

Every peer id now comes from one of four places: a static that both machines
build identically from `all.spawn`, a host id the peer *adopts*, an id from a
host-granted *lease*, or a mirror keyed by the host. **No channel may mint a
persistent world entity from a peer's own generator** — that invariant is what
the whole wave established, and multi-peer is where it is most likely to break.

Log families you will see (all `[xrRazom]`-prefixed):

**Handshake (proto 65)** — `spawn fingerprint: XXXXXXXX (version V, N spawn
points, L levels)`. Every machine computes it independently from its own
`all.spawn`; all three must be identical. Mismatch → `HELLO rejected: world
(all.spawn) mismatch`.

**Lease** — host: `lease: minted inline N ids [lo..hi] (blocks >= B) to peer
NETID`, `lease: re-reserved N leased id(s) after alife load (M lost)`. Peer:
`lease: N ids stashed from LOAD_LEVEL`, `lease grant: N/M ids accepted, pool=P`,
`lease pool cleared (reason): U undrawn, G granted total, S starved mints`.
Each peer gets its own 2048-id lease from the one host generator.

**Adoption** — `adopt fallbacks last world entry: N` (per entry, printed at the
next entry). Individual failures: `host_id=N taken locally (WHAT) — occupant SEC
spawn_id=D parent=P` or `— reserved, NO entity (IN LEASE POOL | not pool —
mid-destroy?)`. The parenthesised `(WHAT)` is **the incoming host item**, not the
occupant.

**Static reconcile** — `STATIC_LIVE_SET: released N ghost statics (… W beyond
host bitset, host set B bits)` and `STATIC_LIVE_SET: swept N [spawn]-children of
live statics`.

**Possession** — `transfer SEC(id): parent A -> B flCanSave=F`, `avatar N ('nick')
given a real inventory: M item(s), K not materialised`, and at session end
`contention telemetry (session end): N contended intents` + `gear-id census`.

**Reconciles** — `reconcile_container: … kept= spawned= released= fuzzy=
adopt_fail=` and `reconcile_trader: … kept= destroyed= spawned= fuzzy=
adopt_fail= slotted=`.

**Anomalies (proto 64)** — `[AnomalySync] PEER dyn SPAWN` now logs only the
failure (`ADOPT FALLBACK`, alarm 12); a successful adoption is silent, so the
pass condition is the absence of the line, not `local_id == host_id` on it.

## Alarms that must NEVER be ignored

Treat any of these as a finding, even one occurrence. Do not explain them away
without evidence.

1. **`WORLD-BUILD DIVERGENT: N shared-identity refusals this world entry`** —
   fires at ≥32 adopt fallbacks in one entry. It means that machine's world does
   not line up with the host's and every identity in the session is degraded.
   There is one known cause that produces exactly this shape and is deliberately
   unfixed: a 1-in-32768 per-item skip in the engine's `[spawn]` roll (`randF()`
   is inclusive of 1.0), ~0.29 % per world build. If this fires, check whether
   the fallback count is in the hundreds (that cause) or ~32-100 (something new).
2. **`lease pool DRY — falling back to local fresh mint (starved N)`** — the peer
   is minting ids the host does not know about. Was 0 on every two-player gate;
   a non-zero here likely means the lease window is too small for THREE machines.
3. **`lease refill from an unregistered connection — ignored`** or **`lease refill
   claims netid X but the sender is Y`** — the sender-identity check firing. It
   has never been exercised, because it needs a second peer to be confusable.
4. **`lease pool: N undrawn ids belong to a PREVIOUS world (gen X != Y) —
   forgotten, not freed`** — the world was swapped under a live pool. The guard
   is doing its job, but the situation that triggered it is a bug worth tracing
   (it previously came from a peer transitioning on its own).
5. **`transfer SEC(id): flCanSave pre-state X, expected Y — missed toggle
   upstream`** — some path moved an item without going through the transfer
   helper. Zero on every gate so far.
6. **`container-take: SEC(id) -> avatar A FAILED — legacy destroy, identity
   lost`** — an id-addressed take that could not be honoured as a transfer.
7. **`ADOPT-OVER-RELEASED id=N … was_online=1`** — an adoption landed on an id
   whose client object was still alive. `was_online=0` is common and benign;
   `was_online=1` is the crash class behind an earlier stash CTD.
8. **Any `fuzzy=` greater than 0** in a `reconcile_container` / `reconcile_trader`
   line — the policy is adoption-only; a fuzzy match means identity was thrown
   away wholesale.
9. **`not materialised` > 0**, or a `gear-id census` with a non-zero
   `taken_at_ready` / `taken_at_load` / `not_materialised`.
10. **`transition fade timeout — released (no reload arrived)`** on any machine —
    a transition was accepted but never completed; previously meant one player
    travelled alone while the others faded and timed out.
11. **`beyond host bitset` > 0** in `STATIC_LIVE_SET` — that peer's `all.spawn`
    has more spawn points than the host's. Should be impossible now the
    fingerprint gates the handshake; if it appears, the fingerprint has a hole.
12. **`PEER dyn SPAWN … (ADOPT FALLBACK — identity not shared)`** — an anomaly
    zone could not take the host's id.
13. Any crash: a `stack trace` block, `xrDebug`, or a `.mdmp` file newer than the
    session start.

## What multi-peer specifically has never been tested

Focus here — these are the reasons this session exists:

- **Three-player remove/spawn exclusion.** Possession broadcasts deliberately
  exclude the originator (`send_rpc_all_except`). With two players "everyone
  else" and "the other player" are the same set, so the exclusion logic has never
  been exercised. Check that peer B sees the results of peer A's pickups, drops,
  container takes and trades — and that neither peer ends up with a phantom copy.
- **Peer-to-peer transfers (gift, A → B).** Expected to be the *worst* case for
  the known inherited-id limitation: an acquired item keeps its original low host
  id, which on the receiving peer lands inside its bootstrap static range, where a
  live static may already sit. Two-player runs measured ~0.7 % identity loss on
  acquired items; expect worse. Count `adopt fallbacks` around gifts specifically.
- **Peer relay of another player's take.** When peer B learns that peer A took an
  item, B *releases* its local mirror rather than transferring it into its mirror
  of A's avatar. This is **by design** (that inventory is snapshot-driven; a second
  writer would fight the mirror-weapon stream) and is not a bug — but it means B
  frees an id the host still holds. Verify it stays bounded and does not lead to
  B adopting that id for something else.
- **Trade-window refresh — do NOT try to force this one.** An earlier note claimed
  it needed a third player to become reachable. That is **wrong**, verified in
  code 2026-07-27: the NPC lock is symmetric and universal — the host blocks on
  `xrr_talk_host_is_locked` and takes the lock itself via `xrr_talk_host_lock`
  (`actor_communication.cpp:149-155`), peers go through the same exclusive
  `xrr_npc_lock_try`, and the header states the contract outright ("Prevents two
  players from talking to the same NPC simultaneously. Covers both trade and quest
  dialog."). So **no two players, in any combination and at any player count, can
  have one trader's window open at the same time.** What
  `on_container_ui_refresh` actually guards is a *race*, not a steady state: A
  closes the window (lock released), B opens it, and A's in-flight `TRADER_DELTA`
  lands while B's window is up, leaving Tronex cells holding freed `PIItem`
  pointers. You cannot set that up deliberately; it ships as defence-in-depth.
  If a crash-on-click near a trader ever appears in the logs, this is the first
  suspect — otherwise spend the session's time elsewhere.
- **`CONTAINER_DELTA` relay id.** The relay re-broadcasts the *sender's* id rather
  than the host's resolved one. If a promotion had to renumber, a third peer
  adopts an id the host does not use. Expected frequency zero; a third machine is
  the only way to see it.
- **Lease capacity and frontier with two peers.** The host bounds mints above the
  *max* frontier across outstanding leases. Confirm both peers get full
  `2048/2048` grants and that the window does not collapse.

## Known-accepted residuals — do NOT chase these

- A couple of `lease grant: id N already taken locally — dropped` per world entry
  (the peer's own autosave holding ids in the granted range). Harmless while
  `starved mints` is 0. Hundreds of them is a different story.
- `ADOPT-OVER-RELEASED … was_online=0`.
- Peer relay releasing instead of transferring (see above) — by design.
- Trader money not debited by peer trades.
- `XRR_DIAG` lines (`census`, `skip id=`, `unmatched host_id=`, `spawn #N`) are
  deliberately still in the build; they are instrumentation, not errors.

## Log-reading traps that have cost time before

- **Many handlers log only on FAILURE.** Silence means success, not "untested".
- **PowerShell string matching is case-insensitive by default.** Searching for
  `FUZZY` matches every `fuzzy=0` line and manufactures a false alarm — this
  happened. Use `-CaseSensitive`, or match the exact form including `=`.
- **The `(%s)` in a diagnostic is whatever the caller passed.** In
  `ADOPT-OVER-RELEASED id=332 (bolt)` the section names the *incoming* item, not
  the occupant of that id. It is also a different diagnostic from the adopt
  fallback (`taken locally`). Read the `Msg` call before interpreting the line.
- **Parse, do not grep, when three machines are involved.** Counts spanning
  multiple peers are easy to conflate; attribute every line to a machine first.
- Two plausible-but-wrong theories were published during this refactor before the
  right one landed. State what the logs prove, separately from what you suspect,
  and say which is which.

## Output I want

1. Whether each **untested multi-peer mechanism** above held, with the log
   evidence — or "no evidence either way", if I did not exercise it.
2. Every **alarm** that fired, with a first-principles root cause. If you cannot
   root-cause it from the logs, say what instrumentation would settle it rather
   than guessing.
3. The headline counters per machine: adopt fallbacks per world entry, starved
   mints, contended intents, `not materialised`, fuzzy, crashes.
4. A recommendation on what to fix first — and explicitly, whether anything found
   blocks the deletion of `mirror_map` (Wave 3/4), whose entry criterion is
   sustained zero adopt fallbacks.

Do not change any code until I have read your analysis and asked for a fix.
