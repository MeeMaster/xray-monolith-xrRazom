# Stable peer item ids

**Status:** rev 3 implemented on `fix/stable-peer-item-ids` (2026-09-11), not merged. GAMMA
gates G1, G2, G3b, G4, G5, G6 and G7 passed; G3, G8 and G9 not run (§7). Three deviations
from rev 3 and one fix round: §10. Design history: §9.
**Trigger:** NTA stash tasks (Monolith Plans et al.) keep the quest item's alife id in the
host's m_data; a peer carrying the item across a rejoin leaves that id pointing at nothing,
or at something else.
**Classification:** general gap — identity of peer-held items across world entries. Fixed in
xrRazom proper. No new message, no wire-shape change, no script change.

## 1. Problem

Vanilla never changes an object's id while the object exists; a save load restores the same
ids. Scripts store ids on that assumption.

xrRazom renumbers a peer's whole inventory on every gear bundle:

- `xrr_mint_peer_gear_ids` (`src/xrGame/xrRazom/sync/xrr_possession.cpp:969`) re-keys every
  PeerDb entry onto a fresh `host_mint_possession_id`. The recorded id is discarded.
- It runs from `xrr_level_send_world_create` (`src/xrGame/xrRazom/net/xrr_net_send_level.cpp:136`),
  which every bundle path calls: a fresh join via the LOAD_LEVEL sender, a host save-load
  rejoin via the save-load notify (`src/xrGame/xrRazom/net/xrr_net_level_change.cpp:920`), and
  a same-level host transition (`:572-576`).
- A cross-level transition carries no bundle and keeps ids: `xrr_reserve_recorded_gear_ids`
  at CLIENT_READY (`xrr_rpc_join.cpp:1240`), and materialise requests the recorded id
  (`xrr_possession.cpp:1094-1114`). A recorded id the reloaded world owns is not
  materialised; the next bundle renumbers it.
- Nothing announces old → new.

The renumbering is forced by a second fact: **while a peer is away, the host frees its
ids.** The avatar's GE_DESTROY at disconnect frees every child id (`xrr_peer_proxy.cpp:756` →
`xrServer_process_event_destroy.cpp:64-66,132` → `xrServer.cpp:873`), and a world reload
rebuilds the generator with no marks at all. Solo play then mints those numbers for new
entities, and a recorded id can no longer be trusted at the next bundle.

Two consequences for any host-side state holding such an id:

- **Stale reference** — the task can no longer find its item.
- **Wrong object** — the old id can name an entity minted since. `has_item_by_id` can then
  pass on it, and `nta_stash_task_completed` would `safe_release_manager.release` it
  (`tasks_nta_stash.script:27,52`).

Existing defences are partial: the party consume adds section-keyed backstops for the by-id
quest families (`xrr_patch_quests.script:339-345`); deferred id-keyed queues fingerprint with
the section.

## 2. Why the re-mint exists, and why it is no longer needed

`xrr_possession.h:119-125`: the gear mint is bounded above the peer's bootstrap frontier "so
its adopt probe succeeds even before the dead-statics reconcile runs". The peer boots a fresh
new game whose world still holds statics the host released long ago (ghosts); a low host id
could be squatted by one. `xrr_track_b_possession.md` §1.3 calls the bounded mint insurance
for that ordering window.

The window is closed. `xrr_inject_peer_gear` (`xrr_net_level_change.cpp:396-427`) runs, in
order: frontier capture → ghost sweep (`xrr_peer_apply_static_live_set`, `:413`) → lease
apply → seed apply → `inject_at_world_create` (`:427`), which adopts each entry's served id
(`player/xrr_pending_restore.cpp:186`). After the sweep the peer holds no static the host has
released, so **an id free on the host is free on the peer**.

Evidence, `develop` GAMMA peer log 2026-09-11, four boots, each:
`bootstrap frontier captured … block 74 (id 18944)` → `released 1210 ghost statics` →
`Gear injected at world-create: 106 of 106 … (0 id fallback(s))`.

The public `v1.3-fixed` release (33ab863ac) predates the staged join (77ba0c019) and shows the
old ordering: one world entry swept only at catch-up, after the gear (`released 634 … 2
ONLINE`). That is release behaviour, not `develop`.

Residual: the sweep filters non-creature spawn-registry statics. The boot census reports one
spawn-registry creature; a creature ghost squatting a served id would surface in the existing
`id fallback(s)` count.

## 3. Design

One invariant, then the bundle follows from it:

> **A peer's recorded gear ids stay reserved in the host generator for as long as the host's
> world lives, whether or not the peer is connected, whether or not a session is active.**

This is the engine's own model, not a substitute for one: vanilla's `remove_online`
destroys the server entity and immediately `PerformIDgen`s its id back
(`alife_switch_manager.cpp:94-98`) — a bare generator mark is how the engine says "exists,
not online". A departed peer's gear is exactly that. With the mark in place the bundle has
nothing to invent: it serves the recorded id, and a re-key happens only when something
genuinely owns the number.

### 3.1 One id record

Today there are two: PeerDb (`pd.inventory`, keyed by id, persisted in the sidecar, kept
current by `on_item_add/remove` at every transfer) and `PeerPossession::inventory` in
`s_possession` (`xrr_possession.cpp`). The bundle mint writes both; CLIENT_READY re-reserve
reads the record (`:1020`); materialise overwrites PeerDb from the record (`:1069`) and so
silently drops any entry PeerDb held that the record did not — the "unaddressable" entries
it itself parks in PeerDb only (`:1113,1150-1152`) are then freed as "reserved but not in
record" on the next transition (`:1141-1143`). Two sources of truth for one concept.

Rev 3 keeps **PeerDb as the only id record**. `reserved` (the generator marks, in-memory
only, one generator instance) moves onto `PeerPlayerData`; `PeerPossession::inventory` and
its `reserved` are deleted. Every seam below — serve, CLIENT_READY re-reserve, materialise,
disconnect, alife load — reads and writes PeerDb. `reserved` is a set, not a vector: the
materialise cleanup frees each id it holds (`:1141-1143`), and a duplicate entry would free
one id twice, which `vfFreeID` does not check in release (`id_generator.h:187-206`).

### 3.2 Reserve while away

Three seams. The first two exist in some form; the third is the fix the second review found.

- **Disconnect.** `xrr_proxy_release` (`xrr_peer_proxy.cpp:725`) destroys the avatar; on the
  host `Level().Send` dispatches inline (`Level_network.cpp:307,314`), the destroy recurses
  children first (`xrServer_process_event_destroy.cpp:64-66`), and the offline arm
  `release(se, true)` does the same (`alife_simulator_base.cpp:305-332`). By the time
  `xrr_release_entity` returns every child id is back in the generator, and the cascade does
  not erase PeerDb (`xrr_world_items.cpp:1344-1346`; death settlement `xrr_possession.cpp:1879-1882`).
  Right there: for each PeerDb key ≤ 0xFFFF, probe `xrr_id_is_free`, `PerformIDgen`, insert
  into `pd.reserved`. Runs before `remove_peer` (`xrr_net_manager.cpp:355`) while the nick is
  still resolvable. The handler's `xrr_drop_gear_reservations(netid)` (`:353`) is the opposite
  of this and goes.
- **Alife load.** `xrr_reserve_gear_ids_at_alife_load` (`xrr_possession.cpp:1216`) re-takes
  ids the instant the rebuilt generator exists — but from the record (see §3.1), and it skips
  a peer with a pending save-load notify (`:1232`). It becomes: forget every mark (a mark
  belongs to one generator instance), re-read the sidecar, then for every PeerDb character,
  connected or not, probe-and-take newest-first (§3.8). No notify skip. Order inside
  `xrr_on_alife_load` (`xrr_mirror_registry.cpp:446`): today it is lease re-take (`:456`) →
  forget (`:462`) → gear re-take (`:473`) → PeerDb reload (`:480`) → save-load flush (`:488`).
  It becomes: **forget → PeerDb reload (with its netid rebind, `xrr_net_level_change.cpp:877-885`)
  → gear re-take → lease re-take → flush.** Gear before lease, because a sidecar gear id can
  sit inside a connected peer's current lease when the host loads an older save, and a lease
  id lost to the loaded world is cheap by design (`xrr_id_space.cpp:557-560`) while a gear id
  lost there re-keys an item. Nothing mints between these steps.
- **The gate.** Today both forget and re-take run only under
  `mgr->is_host() && mgr->is_session_active()` (`xrr_mirror_registry.cpp:454`), and on the
  host `is_session_active()` is `m_is_host` (`xrr_net_manager.h:36`), which `enter_session`
  sets from `maybe_host_auto_start` only once `g_pGameLevel->bReady && Actor()`
  (`xrr_net_manager.cpp:674-685`) — long after `CALifeUpdateManager::load` fired the seam
  (`alife_update_manager.cpp:318`). So the load that starts every hosting session — quit,
  relaunch, load, peers rejoin — reserves nothing, and the boot's own mints (the host's bolt
  is re-minted every load; first-update script spawns) plus any solo play before hosting can
  take a sidecar id. The seam is re-gated on **world history, not session state**:
  `peer_db().has_any_character() && !xrr_is_peer_session()`. A single-player world has no
  sidecar and never reaches it, so vanilla is unchanged. The same gate makes §3.4 safe.

An id already taken at a seam is logged with its occupant (`describe_id_occupant`) and left
alone; §3.5 says what it can be.

### 3.3 Serve at world-create

`xrr_mint_peer_gear_ids`, per PeerDb entry, in this order:

1. key ≤ 0xFFFF and in `pd.reserved` → serve it (the normal case after §3.2).
2. key ≤ 0xFFFF and `xrr_id_is_free` → `PerformIDgen(key)`, insert, serve it (a world that
   never ran a seam for this peer, e.g. a legacy sidecar whose ids happen to be free).
3. otherwise → `host_mint_possession_id(frontier)` as today, insert, loud, counted. The bundle
   entry carries the new id, so the peer learns it; only host-side script state that held the
   old id goes stale. The entry is re-keyed in PeerDb.

`reserved` is rebuilt from the served set, never appended per entry (`:996` today). If the
mint bails before serving (`:976-977`), the bundle must not be written with raw keys.

Serving before the lease mint (`xrr_net_send_level.cpp:147`) keeps the lease out of these ids,
as today. Materialise keeps its shape: `is_reserved(want)` → `FreeID` + requested spawn
(`xrr_possession.cpp:1094-1098`), now against `pd.reserved`; `FreeID` on a mark is safe only
because §3.2's forget runs at every alife load, so a mark can never outlive its generator.
The CLIENT_READY re-reserve (`:1005`) becomes a no-op on every path §3.2 covers — a host
level change is an alife load with `keep_live` PeerDb (`xrr_net_level_change.cpp:856-866`) —
and stays as the second chance it already is.

Two peers recording the same key can only come from a stale sidecar: the first reserves, the
second takes branch 3.

Stale text to retire with it: the function name (`serve`, not `mint`); `xrr_possession.h:119-141`;
"its keys carry no meaning" at `xrr_possession.cpp:1067-1068`; the comment at `:1225-1237`;
"an arbitrary index the next join overwrites unread" at `xrr_peer_db.cpp:279-285`.

### 3.4 What "drop" and "forget" mean now

- **Forget** (`xrr_possession.cpp:1199`) runs at every alife load of a world with co-op
  history (§3.2 gate), unconditionally: marks belong to one generator instance, and the seam
  re-takes them.
- **Drop** (`:1173`) no longer frees recorded ids. It frees only marks that are *not* PeerDb
  keys — branch-3 mints from a bundle that never materialised.
- **Session end** (`xrr_drop_all_gear_reservations`, `:1192`, and the `s_possession.clear()`
  at `:1196`) keeps the marks. The generator is the same instance until a reload, and solo
  play between two hosting sessions of one world would otherwise mint them (§1). This is safe
  *only* together with the unconditional forget above: a mark carried across a reload is a
  `FreeID` on an id the new generator never allocated — the unchecked-`vfFreeID` heap write
  (`xrr_possession.h:155-158`).

Marks are released only by a world reload. A peer whose data is reset (`SESSION_RESET`, no
data) simply stops being re-taken at the next load.

**How the generator orders reuse, and what that means for a freed range.** A fresh mint
takes from the non-empty block with the oldest free timestamp, lowest block index on ties
(`id_generator.h:104-110`, `operator<` at `:35`); every `vfFreeID` overwrites its block's
timestamp with the time of that free (`:206`), and a rebuilt generator starts every block at
time 0 (`:87-95`), untouched by the requested-id takes a save load performs. So:

- *In a session*, an engine release (`entity_Destroy`, `Device.TimerAsync()`) puts the block
  at the back of the queue: the freed ids are the last to be recycled. Cold by default.
- *xrRazom's `FreeID(id, 0)`* (nine sites) resets the block to time 0, which sorts it with
  the pristine blocks and by index — a low block so freed becomes the **first** fresh-mint
  source. Harmless for a branch-3 mark nobody references; the wrong order for anything a
  script may still name. Any future release of an evicted peer's range (§3.8) must free
  with `Device.TimerAsync()`, never 0, so the range stays cold.
- *After a reload*, every block is time 0 and the lowest holes in the world are filled
  first. A freed low range is recycled by the very first mints of the next boot (the host's
  own bolt among them) — which is why the alife-load re-take has to run before anything
  spawns, and it does: `xrr_on_alife_load` fires from `CALifeUpdateManager::load`
  (`alife_update_manager.cpp:318`) and nothing mints between it and the re-take.
- The engine has no frontier. `used_block_top` is 256 on the GAMMA host (§3.8): every block
  has been touched, and the only order left is timestamp-then-index. Our "frontier" bounds
  only xrRazom's own window mints. Exhaustion is `R_ASSERT("Not enough IDs")` on total free,
  not on layout — holes anywhere are full headroom.

### 3.5 Where a re-key can still happen

- A sidecar written before this change, loaded into a world that minted the peer's ids during
  solo play. Branch 3, once; the next sidecar records the new ids and §3.2 holds from then
  on. Script state holding the old id is stale for that one rejoin — accepted, and loud.
- An "unaddressable" leftover from today's materialise (`:1084-1086`) in a pre-change sidecar.
  Same handling.
- A peer's final `PLAYER_INVENTORY` can be budget-deferred past its disconnect
  (`xrr_net_rpc.cpp:1022`; polls at `:602` run after dispatch at `:558`) and is then dropped by
  the nick lookup (`xrr_rpc_player_sync.cpp:715`). The seam reserves the pre-flush set. Same
  as today's loss; not widened.
- The residual creature ghost of §2, on the peer: `id fallback(s)` counts it.

Consumers need no section check and no rewrite hook. A design that rewrote them (rev 1)
would have had to be repeated for every mod that stores an id — and would have missed the
ones nobody has read yet.

### 3.6 First-ever character select

`PEER_CHARACTER_SELECT` (`xrr_rpc_join.cpp:955`) keys the synthetic starting bundle 1..N.
Under §3.3 those are recorded ids: after the ghost sweep a host-free low number is free on the
peer too, so the failure is a gear item wearing a static's id, not merely an adopt fallback.
The synthetic counter starts at 0x10000 instead, so every such key takes the existing
`> 0xFFFF` path in all readers (serve, CLIENT_READY re-reserve `:1022`, materialise `:1090`,
alife-load seam `:1243`; wire readers look up by u16 `xrr_rpc_player_sync.cpp:845,905`; the
sidecar is u32 both ways). The bundle writes `item.peer_item_id`
(`xrr_net_send_level.cpp:189`), which the serve rewrites, so 0x10000 never reaches the wire.
This is the only producer of keys above 0xFFFF; every sidecar on disk holds u16 keys (§3.8).

### 3.7 Peer

No change. A failed adopt of a served id is a desync by construction; it stays loud and
counted (`id fallback(s)`). Peer-side ids restored from the peer's m_data blob
(`lastHelmetId`, weapon-id-keyed tables) become valid for every served item.

### 3.8 Id budget

The reservation's marginal cost is exactly the inventories of peers who are **offline**: a
connected peer's items exist on the host as avatar children and occupy their ids either way.
Measured on the GAMMA host (`xray_riabk.log` 2026-09-11, `host session start (lan)`):

| | ids |
| --- | --- |
| generator used at session start | 42836 of 65536 (max_id 65310, no free block, 84 of 256 full) |
| free | 22700 |
| lease per connected peer, per world entry | 2048 |
| gear per peer, this session | 106–117 |

What the sidecars on disk actually hold (every `.xrr_peers` of version ≥ 9 on the vanilla
host, GAMMA host and GAMMA peer installs, parsed 2026-09-11; 182 files, up to 5 peers each;
every key a valid u16):

| install | heaviest sidecar | peers | entries total | heaviest peer |
| --- | --- | --- | --- | --- |
| vanilla host (`Anomaly xrRazom`) | `patches` | 3 | 975 | 669 (165 of them `monolith_patch`) |
| GAMMA host (`D:\Anomaly`) | `server - quicksave_20` | 4 | 767 | 289 |
| GAMMA peer | `sutasu - sleep` | 4 | 494 | 159 |

The whole offline-reservation load of the heaviest save on disk is under half of one peer's
lease. The 1933-entry figure in track B was a deliberate stash-loot stress gate, not play.
The worst case still exists — six hoarders at that size would hold ~11600, and with four of
them connected (4 × 2048 lease) a GAMMA world sits within ~2000 of exhaustion, an
`R_ASSERT("Not enough IDs")` CTD — but nothing measured is within an order of magnitude of
it.

Hoarding is normal Anomaly play and a measured typical is not a bound, so the budget is a
rule, not a tuned number. It is kept to what the seams already do:

- **Floor.** `free_ids ≥ max_players × LEASE_INITIAL + LEASE_INITIAL`: everyone who can be
  connected at once can still take a lease at its next world entry, plus one lease of world
  growth. Only `max_players` peers hold a lease at a time and a leaver's lease is freed at
  disconnect, so the requirement does not grow with the characters the sidecar has seen —
  the first version counted those, and skipped the oldest rotating players first in exactly
  the worlds where many people join and leave. Written against the lease constant, so §8
  moves it. Expiring a character's marks by age (`last_seen`) stays deferred with eviction.
- **Order.** PeerDb gains `last_seen` (host game time, stamped at disconnect and in
  `xrr_on_alife_save` beside the relation snapshot, `xrr_mirror_registry.cpp:442` — `save()`
  is const). The after-load seam walks connected peers first, then offline ones newest-first
  (`last_seen` is never stamped at join, so a live peer can carry 0), and **stops at the floor**: the rest
  are skipped, logged, and rejoin through branches 2/3 — today's behaviour, today's collision
  log. A skipped peer's items are intact; only host-side references to them can go stale.
  Game-time order survives loading an older save because the sidecar loads with it.
- **Census.** The session-start census line gains the offline reservation count, the floor,
  and per-peer inventory sizes. It is the trigger for anything beyond this — but it samples
  once per process launch, before that session's growth. The floor skip
  (`xrr_possession.cpp:1274`) is the only mid-play sample, and it is a trip-wire rather than a
  gauge: silent until it trips, so the first news is that the budget is already tight.

Runtime eviction under pressure during solo play is **deferred**, not designed: the numbers
above put it an order of magnitude away, and it would need a sidecar field, a console var, a
per-mint host branch and a new gate. If a census ever shows the floor bind between two
seams, the design for it is: free marks only, never PeerDb keys; skip any connected peer or
one with a bundle in flight (a materialised id is an entity — freeing it duplicates a live
object); an O(1) reserved counter; and it cannot hang off `xrr_note_fresh_id_mint` alone —
xrRazom's own lease and possession mints go through `xrr_idgen_bounded` / direct
`PerformIDgen` (`xrr_id_space.cpp:333,525,540`) and never touch that bridge, and the lease is
the burst that moves the free count by one `LEASE_INITIAL` at once.

**If exhaustion happens anyway.** There is no soft limit and no degradation phase: the guard
is `R_ASSERT2(m_available_count, "Not enough IDs")` (`id_generator.h:109`), and
`m_available_count` counts non-empty *blocks*, so it fires only when every id is taken. The
mint before it succeeds normally.

The player sees a `Fatal Error` message box — the game force-minimises itself first — built by
`gather_info` in `xrDebugNew.cpp` (`xrDebug.cpp` is excluded from every Release config, so its
dialog is not the one that ships). It carries `Description   : Not enough IDs` with the file
and line, so a photo of that box is the whole diagnosis. Its twin one line-range up,
`Requesting ID has already been used!` (`:80`), is the opposite finding — an id collision,
i.e. a reservation bug rather than a full world. The Description line and the line number are
the only discriminator, and a report that says only "id_generator.h" is ambiguous between them.

Without a screenshot the signature is: crashes within seconds of any load, every load,
independent of location or activity; the pre-crash `fatal_ctd_save_<N>.scop` (`Level.cpp:164`)
reloads straight back into the wall; older saves last in proportion to how much smaller they
are. Only a long-lived world reaches it.

Recovery, ranked — including the two levers that look obvious and pay nothing:

| Lever | Recovers at the wall |
| --- | --- |
| peers disconnect / host plays solo | up to `LEASE_INITIAL` per connected peer — the lease re-take has no floor, so this is the only lever here that returns a real number |
| fewer entities in the save | the only thing that moves `used` at all; Anomaly's release timers and save cleaners, not ours |
| delete characters from the sidecar | their gear ids (100–300 each) at the next load — small, and only for characters the floor had not already skipped |
| renumber or compact ids | 0 — `clear_ids()` (`game_sv_single.cpp:353`) rebuilds the generator at every load and the save re-takes one id per entity, so `used` ≡ saved entities and no id is ever stale |

### 3.9 Dependents this keeps correct without touching them

Host-side state holding the id of an item a peer can carry — the verification list for G3,
not a change list:

| Dependent | Stored in | Field |
| --- | --- | --- |
| NTA stash tasks | `tasks_nta_stash` m_data state | `state[task_id].target_id` (`:96`; read `:27`, `:38`, `:52`; our uncommitted `xrr_patch_nta.script:514`) |
| NTA Baba Yaga | `tasks_baba_yaga` m_data state | `art_id` (`xrr_patch_nta.script:345-352`) |
| delivery | task var (actor pstor) | `item_1_id` (`tasks_delivery.script:204`) |
| measure | task var | `item_1_id` (`tasks_measure.script:368`) |
| fate | task var | `item_2_id` (`tasks_fate.script:368`) |
| recover_mutant_data | `tasks_recover_mutant_data` module state | `M[task_id].item_id` (`:16`; read `:83-116`). Our (9b) counts by section on top, so it completes either way |
| recover_item_on_corpse | GAMMA-side source, not enumerated | (9c) counts by section on top; unaffected either way |

Not dependents: per-item m_data rides each bundle entry's se blob and is applied to whatever
id the entry spawns at; the RF-packages target closes on pickup
(`xrr_patch_rf_packages.script:153-165`).

## 4. Non-goals and rejected alternatives

- **Keeping peer gear as saveable offline entities** so the engine's own load re-takes the
  ids for free (`alife_storage_manager.cpp:157`). The true vanilla shape, but it reverses the
  `flCanSave=FALSE` sidecar model — avatar children would dangle in a save whose avatar is
  not saved — and drags every peer item through the host's alife save. Rejected for that
  reason; the generator mark is what vanilla itself uses for "exists, not online" (§3).
- Re-keying at the transition fallback: the peer has no bundle to learn a new id from; it
  stays "not materialised until the next rejoin" (`xrr_track_b_possession.md`, Stage 3
  structural limitation). §3.2 makes the case rarer, not different.
- A persistent id-translation map, or any consumer-side rewrite hook.
- Migrating pre-change sidecars. They self-heal after one re-keyed rejoin (§3.5).
- Runtime eviction (§3.8): deferred until a census shows the floor binding.

## 5. Changes

All in C++, one commit:

1. `xrr_peer_db.h/.cpp` — `reserved` (set, in-memory) and `last_seen` on `PeerPlayerData`;
   `last_seen` in the sidecar as v13, appended last so v9–v12 read as a prefix
   (`xrr_peer_db.cpp:640-705`); the version comment at `:279-285`.
2. `xrr_possession.cpp` / `.h` — delete `PeerPossession::inventory`/`reserved` and every reader
   of them; disconnect re-take (§3.2); alife-load seam reads PeerDb, newest-first to the floor,
   no notify skip; serve-or-take-or-mint (§3.3) with `reserved` rebuilt from the served set;
   materialise against PeerDb; drop/forget semantics (§3.4); rename and comments.
3. `xrr_mirror_registry.cpp` — `xrr_on_alife_load` re-gated on world history; order forget →
   PeerDb reload → gear re-take → lease re-take → flush. `last_seen` stamp in
   `xrr_on_alife_save`.
4. `xrr_net_manager.cpp:353` — the disconnect drop becomes the re-take (before `remove_peer`);
   session end keeps marks.
5. `xrr_rpc_join.cpp:955` — synthetic keys from 0x10000.
6. Census line.

No wire change: WORLD_CREATE entries already carry one id each; only its value changes. No
script change; the uncommitted `xrr_patch_nta.script` stash-task post-correct reads
`target_id` and is what G3 exercises.

## 6. Gates

- **G1 fresh join, no solo play:** host serve log shows N served, 0 minted; peer
  `Gear injected … 0 id fallback(s)`; ids match the previous session's PeerDb.
- **G2 host save load with the peer connected:** same ids before and after; peer log shows
  `static live set (world-create)` before `Gear injected`; the alife-load line reports every
  recorded id re-taken, 0 owned by the save.
- **G3 leave, mint, rejoin:** peer leaves holding Monolith Plans' documents; host logs the
  re-take at disconnect; host plays solo long enough to mint heavily, saves, reloads (re-take
  at alife load, 0 owned by the save); peer rejoins → 0 minted, the task target is still the
  documents, turn-in completes, no other entity released. Repeat without the save-reload.
- **G3b quit, relaunch, load, rejoin:** the host quits to desktop with the peer's data in the
  sidecar, relaunches, loads the save (no session yet), plays a few minutes, hosts; the
  alife-load line shows the re-take ran at load time; peer rejoins → G1 result. This is the
  gate for the §3.2 re-gate.
- **G4 transition:** unchanged (`re-reserved N … (0 already taken)` or the CLIENT_READY
  re-reserve reports nothing to do).
- **G5 two peers:** no id served twice.
- **G6 first-ever character select:** every entry minted (branch 3), none served, `0 id
  fallback(s)` on the peer.
- **G7 legacy sidecar:** a pre-change sidecar with a collided id loads without a crash, logs
  the occupant once, re-keys that entry, and the next sidecar records the new id.
- **G8 host stops hosting, plays solo, hosts again, same world:** G1 result; no `FreeID` on
  an id the generator does not hold (the stop-host/reload/host sequence goes through G3b
  instead and must also pass).
- **G9 floor:** floor console-free — lower `LEASE_INITIAL` in a test build or use a save
  with many characters; the alife-load line shows the oldest peer skipped, the newest
  reserved; the skipped peer rejoins through branch 2/3 with every item present.

## 7. Open

- Gates not run: G3 (leave with the documents, solo mint, rejoin), G8 (stop hosting, play solo,
  host again in one world), G9 (floor). G5 passed at two peers (§10.3.2); three and four
  remain untried.
- L1 at stress scale passed against a 512 lease (§10.3.1): 542 ids drawn in one world entry,
  refilled twice, never dry.
- Deferred: runtime eviction (§3.8), until a census shows the floor binding. **Declined by the
  user on measured numbers; do not reopen on a hunch.** The census at a GAMMA host session start
  read `used=43857 free=21679`, 566 offline gear reservations, floor 5120, the four largest
  offline holders at 108/171/198/289 ids; steady state about 766 marks, about 3.5 % of free.
  Re-read the census in the freshest host log first; while free is an order of magnitude above
  the floor, the answer is still no. Eviction may free only marks, so its upside is bounded by
  them; the real driver is monotonic world growth, which fails in the engine's
  `R_ASSERT("Not enough IDs")` either way. Eviction would also bring back the mid-session
  renumber this design removed. If it is ever built, it is small: `last_seen` and the
  `LEASE_INITIAL` floor exist, so the trigger is one O(1) floor check in `host_mint_into_lease`;
  stamp with `Device.TimerAsync()`, never 0 (a 0 stamp sorts the block to the front of reuse);
  evict marks only, never the PeerDb records. A per-peer reservation cap was rejected with it:
  there is no defensible rule for which items keep their ids.
- Proposed, awaiting the user: the census (`log_high_water`) runs only at host session start,
  before the session's growth, so "until a census shows the floor binding" cannot be observed.
  One budget line (free / floor / offline reservations) at `xrr_on_alife_save`, flagged when
  free < floor, would make it observable. `uUsedCount()` is cheap at that cadence.
- Declined by the user, deferred: the host runs vanilla `safe_release_manager` (the id + section
  check is installed on peers only, `xrr_patch_client.apply()`), so a host-side release by a
  stored id can destroy whatever now holds that id — the "Wrong object" case of §1. Live caller:
  NTA's `xr_effects.nta_stash_task_completed` releases `{ id = state[…].target_id }`;
  `xrr_patch_nta.script` wraps the task's status functor but not this effect. Two constraints on
  a fix: (1) the wrapper fingerprints with `se_obj:section_name()`, and NTA passes a bare
  `{ id = … }` table, so a naive host install would fingerprint `"?"` and drop every such release —
  resolve the section from `alife_object(id)` for non-server-object arguments (our own
  `tasks_pump_station_defense.script` uses the same bare shape, host-gated today);
  (2) the refusal branch is gated on `XrrIsConnected()`, false on the host, so only the
  fingerprint would apply there. The effect's config is `nta_stash_task_completed(<task>:<section>)`:
  `p[2]` is the section, so the release site already has what a cheap check needs.
- Direction, not designed: the peer never mints at all (the vanilla MP shape). That retires the
  lease, and needs host-minted ids, by request and echo, for bolts, workshop crafts and
  `itms_manager` spawns. Until then the one caller still allowed to mint without the host's id is
  the gear restore (`gear restore: … taken locally — minting identity-less`,
  `player/xrr_pending_restore.cpp`); treat any nonzero count of it in a gate as a finding. A new
  receive channel refuses, the way `xrr_promote_peer_item_into_avatar` does.

## 8. Follow-up: lease reduction

**Status:** implemented. `LEASE_INITIAL` is 512 and exported from `xrr_id_space.h`; the two
host-side literals and the §3.8 floor read it, and `REFILL_AT` stays at half. 1024 passed L1
and L2 at GAMMA scale (§10.3); 512 passed both, including a deliberate starve attempt
(§10.3.1). L3 was measured with one peer, not four.

Separate change, own commit, after this design lands. Not a prerequisite for anything above:
the floor in §3.8 is written against the lease constant and moves with it.

**Why.** The lease is the largest per-peer consumer of the host's id space and is
over-provisioned for what the peer actually mints:

| | ids |
| --- | --- |
| lease per connected peer, per world entry | 2048 (`LEASE_INITIAL`, `core/xrr_id_space.cpp:258`) |
| drawn per world entry, GAMMA session 2026-09-11 | 17, 34, 40 |
| drawn in the busiest vanilla entry on record | 251 (`xrr_track_b_possession.md:1617`, the 1293-item stash stress run) |
| drawn before `9cae96f98` | ~650 — the temp-CSE leak cost one pool id per adopted item; that entry restored a 650-item inventory |
| heaviest sidecar on disk, all peers together (§3.8) | 975 |

The 2048 was sized when the peer's own mints were the main id consumer. The comment at
`xrr_id_space.cpp:252-257` still says why: a refill requested during the join drain rides
the same reliable FIFO as the drain bulk and cannot land until the drain ends, so the initial
grant alone had to cover a drain of "1.2–1.7k ids (container mirrors can't adopt host IDs
yet, so they burn pool)". Container mirrors have adopted host ids since track B Stage 3; the
GAMMA entries above, each including a join drain, drew 17–40. The comment is stale, and the
drain is the one thing a smaller lease must be shown not to starve.

**What already exists.** The refill path: the peer requests `LEASE_INITIAL − pool` when the
pool drops under `REFILL_AT = LEASE_INITIAL / 2` (`:765-775`, `ID_LEASE_REFILL`), the host
caps the request at `LEASE_INITIAL` (`:412-416`) and answers with `ID_LEASE_GRANT`. The lease
is freed and re-minted on every world entry, so a smaller initial size is a smaller head
start, not a ceiling — once the drain is over.

**Change.**

1. `LEASE_INITIAL` 2048 → 1024 → 512, `REFILL_AT` stays at half. Recovers 1536 ids per
   connected peer and still covers the busiest drain on record (251) without a refill; a
   burst of up to 256 mints inside one refill round-trip never starves afterwards. The
   second step was taken once L1 showed 1024 drawing 6–29 per entry.
2. The two host-side literal `2048`s (`xrr_net_send_level.cpp:148`, `xrr_rpc_join.cpp:1251`)
   become the constant, exported from `xrr_id_space.h` — today it sits in an anonymous
   namespace in the `.cpp` and the host sites repeat the number by hand.
3. Retire the drain comment at `:252-257` with the measured figure.
4. §3.8's floor picks the new value up unchanged.

**Risk, and the gate for it.** The refill path has never fired in a measured session
("no refill was requested at all", same table), and the old era logged 677 lease-refill
drops after a QuickLoad. Shrinking the lease is what finally exercises that path in play:

- **L1 busiest vanilla save** (the 1293-item stash gate from track B): the peer's world-entry
  lines show `lease pool cleared … 0 starved mints` on every unload and report the drawn
  count; `lease pool DRY` must not appear. If a refill fires, it is followed by a grant.
- **L2 QuickLoad on the host with the peer connected:** a refill after the load lands in the
  new world's pool (the generation stamp), no `undrawn ids belong to a PREVIOUS world`.
- **L3 GAMMA host, four connected peers** (the `server - quicksave_20` sidecar): session-start
  census shows 4 × 1024 outstanding; free ids up by ~4000 against the same save on `develop`.

If L1 shows a drain starving a 512 pool, the lease goes back to 1024 and the drain is what
gets fixed.

## 9. Review log

Rev 1 (2026-09-11) served recorded ids when free and, on a collision, announced
`old → new` pairs to script through a new callback, with every known consumer rewriting its
stored id and adding a section check. Review found the collision avoidable at the source
(the host frees a departed peer's ids at disconnect and at every reload). Rev 2 kept the ids
reserved, deleted the callback and the consumer edits, and caught the synthetic first-select
keys (1..N) being servable.

Rev 3 (second review, same day): the alife-load seam rev 2 relied on is gated on a session
flag that is set only after the level is live, so the load that starts every hosting session
reserved nothing — re-gated on world history; marks kept across session end were a
cross-generator `FreeID` unless forget is unconditional — made so; the two id records
(PeerDb and `s_possession`) are unified on PeerDb; the reserve vector could double-free —
now a set; lease re-take moved after gear re-take; runtime eviction cut back to a seam-time
floor until a census shows pressure; lease step is 1024 first, 512 only after the drain is
measured; the vanilla `remove_online` mark and the rejected saveable-gear alternative are
recorded.

## 10. Implementation notes

### 10.1 Deviations from rev 3

- **The serve keeps an id the peer's own avatar holds.** A same-level host transition sends its
  bundle while the avatar still holds every item, so branches 1–3 alone would re-key the whole
  inventory. A recorded id held by this peer's live avatar, same section, is served unmarked.
- **Session end still clears the frontier map.** §3.4 dropped `s_possession.clear()` because the
  marks lived there; they now live on `PeerPlayerData`, so the clear only ends the
  session-scoped frontier.
- **No floor at the disconnect seam.** Those ids were avatar children an instant earlier; the
  re-take adds nothing the connected peer did not already occupy. The floor applies after load.

### 10.2 Fix round

The first GAMMA run left 22 bolts unmaterialised after a cross-level transition. Bolts are never
saved, so the peer re-created them from its lease pool; its inventory snapshot re-keyed PeerDb
onto those ids just before the materialise, which then read the peer's own lease mark as owned
by the loaded world. Two changes:

- The materialise converts an id held by this peer's lease as `xrr_promote_leased_id` does:
  lease consume, `FreeID`, requested spawn.
- The disconnect re-take runs after `host_free_lease`, so a pool-drawn PeerDb key is kept, not
  freed.

### 10.3 Verified (GAMMA, host + 1 peer)

| Gate | Evidence |
| --- | --- |
| G1, G3b | load at launch re-took all 4 sidecar characters before the session; rejoin `108 served, 0 taken-free, 0 minted`, peer `108 of 108 … 0 id fallback(s)`. Hosted 22 s after the load, not minutes. |
| G2 | save load with the peer connected: `0 already owned by the loaded save`, `107 served … 0 minted`, 0 fallbacks |
| G4 | Hospital and Pripyat transitions after the fix round: `(22 from its lease), 0 not materialised` |
| G6 | first-ever character select: `0 served, 0 taken-free, 31 minted`, peer 31 of 31, 0 fallbacks; save and reload then `31 served, 0 minted` |
| G7 | v12 sidecars load and migrate; ids shared with another peer re-key once, loudly; the next sidecar is v13 |
| §3.9 | Monolith Plans' documents kept id 39708 through pickup, transition and reload; the turn-in consumed exactly that id |
| L1, L2 | three world entries drew 6, 29 and 7 of a 1024 lease; every unload `0 starved mints`, no `lease pool DRY`, no refill requested; a save load with the peer connected re-granted `1024/1024`; census `floor=5120` |
| §10.2 disconnect | PeerDb held 22 pool-drawn ids at the disconnect: `108 reserved, 0 already taken` |

### 10.3.1 Verified after the fix round (lease 512, constant floor)

| Gate | Evidence |
| --- | --- |
| census, floor | `offline gear reservations=101 floor=2048 free=21586 \| entries: Peer:101` — offline only, keyed on `reserved` |
| disconnect / rejoin | `2255 reserved, 0 already taken` → `2255 served (0 newly marked), 0 minted`; peer `2255 of 2255 … 0 id fallback(s), 2255 se blobs restored` |
| after-load re-take | two host loads with the peer connected: `2254 reserved, 0 already owned by the loaded save`, no re-key lines |
| CLIENT_READY | `re-reserved 0 … (already reserved, 0 already taken)` at every join; session end `taken_at_load=0 taken_at_ready=0 not_materialised=0`, promote `id_taken=0 failed=0` |
| L1 at 512 | ordinary entries drew 24, 7, 8. A 528-item spawn spree drew 542 in one entry: pool bottomed at 255 twice, each refill accepted `257/257` in ~40 ms with no draw in flight, `0 starved mints`, never `lease pool DRY` |
| store_inventory | `items=N stored=N` at 101 and 2254 ×3 — nothing lost to the removed `peer_item_id == 0` guards |

The §10.4 bolt residual recurred once, unchanged and self-healing: one load logged
`re-reserved 511 leased id(s) … (1 lost to the loaded world)`, the id was never drawn, and no
renumber echo followed.

### 10.3.2 Two peers (G5), and the arm that could not fire

Host + two peers, one of them on a second machine. Both held a 512 lease at once
(`re-reserved 1024 leased id(s) after alife load`) and neither touched the other's record: the
returning character served `106 served (0 newly marked), 0 minted` at every world entry, the
new one minted 32 on its first join and served 95 thereafter. Across four gear injections
`0 id fallback(s)`, across eight world unloads `0 starved mints` and no refill requested
(deepest draw 39 of 512). Session end `taken_at_ready=0 not_materialised=0`, promote
`id_taken=0 failed=0`, `0 contended intents`, zero adopt fallbacks on either peer.
`xrr_max_players 3` on all three installs, census `floor=2048` = (3+1) × `LEASE_INITIAL`.

**Connected-first order confirmed.** The load before hosting listed the four sidecar characters
in `last_seen` order; the two loads with both peers connected listed those two first, ahead of
every offline character, despite their `last_seen` being 0.

**The live arm of the re-take was removed, not tested.** It could not fire at any of its three
seams: after a load every client object is already gone (`remove_objects` runs on every load
path — Anomaly's quickload is an ordinary load), at CLIENT_READY the avatar has not spawned yet,
and at disconnect `mark_disconnected` has zeroed `proxy_host_id`. The two-peer run proves it:
both peers were connected with live avatars an instant before a load, and both re-take lines
still read 0. `xrr_avatar_holds_item` stays in the **serve**, which is the one seam that does
run against a live avatar (§10.1).

`taken_at_load` is 593 here against 0 in the single-peer run: this save's sidecar carries three
legacy characters whose recorded ids the loaded save occupies, ~149 per load over four loads —
the pre-v13 residual below, not a regression. The bolt residual appeared as 23 lost lease ids on
one load, again with no fallback, no renumber and no `id_taken`.

### 10.4 Residuals seen, not addressed

- A pre-v13 sidecar has no `last_seen`, so the re-take order is arbitrary: a returning peer can
  lose ids it shares with an offline peer taken first, and re-keys them once (§3.5).
- Until an offline legacy peer rejoins, every load logs up to 8 "already owned by the loaded
  save" lines for it.
- An inventory snapshot landing after the materialise leaves the avatar's bolts at their
  pre-transition ids until the next rejoin, as before this change. Seen once: the next load's
  gear re-take claimed those ids, the lease re-take logged them lost, and the serve kept them.
- A peer whose lease pool runs dry mints locally; if that id is an offline peer's mark, its ADD is
  refused as neither leased nor free.
- `GEAR_FLOOR_LEASE` repeats `LEASE_INITIAL` until §8 exports it.
