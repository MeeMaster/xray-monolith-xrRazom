# C — host authority over peer MCM configuration

Status: **designed 2026-08-11, rev 1 — nothing implemented.**
Frame, taxonomy and invariants: [xrr_host_authored_settings.md](xrr_host_authored_settings.md).
This is the workstream the DAO doc's MCM deferral
([xrr_dao_coop_support.md](../world/xrr_dao_coop_support.md) §10a) was waiting for.

## 1. Goal

In session, a peer's MCM reads return the **host's** values for every setting the host
authors; those values are never written to the peer's own store; and the peer's MCM UI
shows them locked with a reason instead of letting the player edit them. Everything outside
the authored set stays the peer's own, editable and persisted.

The authored set is *declared, not inferred*: xrRazom ships a curated seed list
(starting with DAO), a Lua hook lets any mod or patch declare a subtree host-authored or
peer-local, and everything undeclared defaults to peer-local (§3). The substitution happens
at MCM's storage boundary — one instance-scoped wrap over `axr_main.config` — so every
consumer, polite (`ui_mcm.get`) or not (direct `r_value` readers, `On_Accept`'s direct
write, `dph_mcm_save_storage`), sees the same overlay and hits the same write gate (§4).

This is not a settings-sharing convenience feature, and not a replacement for the HELLO
config fingerprint, which stays the gate for installed-content mismatch.

## 2. What MCM actually is — storage model

Verified 2026-08-11 against MCM **1.7.1**; the copy in
`D:\GAMMA\mods\109- MCM Mod Configuration Menu - RavenAscendant\gamedata\scripts\ui_mcm.script`
and the one in the test install are byte-identical, so these line anchors serve both.

| Concern | Where | Notes |
| --- | --- | --- |
| Backing store | `axr_main.config` = `gamedata\configs\axr_options.ltx`, section `"mcm"` | section literal at `:122`; key = slash path `mod/group/option` |
| Read | `ui_mcm.get(id)` `:704` | asserts if called during load/`on_mcm_load` (`:705`); **writes the default back to disk** when the key is missing (`:742-747`) |
| Write | `ui_mcm.set(id, value)` `:758` | `w_value` + immediate `save()` |
| Apply | `UI_MCM:On_Accept` `:2393` | writes `opt_temp` → store, runs `functor`s, fires `on_option_change` (only when `level.present()`) and `mcm_option_change` (always, with the changed-key set) |
| Callbacks | `:196-199` | `mcm_option_change`, `mcm_option_reset`, `mcm_option_restore_default`, `mcm_option_discard` |
| Tree build | `init_opt_base()` `:202`, `gather_options()` `:340` | scans `$game_scripts$` root for `*mcm.script` exporting `on_mcm_load`; triggered lazily by the first `get()` (`:707-709`) |
| Enumerate all keys | `axr_main.config:collect_section("mcm")` | the only listing primitive; used by `dph_mcm_save_storage` |
| Per-option gating already present | `precondition` (hides control), `postcondition` (gates functor), `ui_hook_functor` / `on_selection_functor` (1.7 UI hooks) | candidate lock mechanisms, §6 |

**Consequences to design around** — how the design answers each:

- `get` is the single read choke point **only for well-behaved mods.** Anything that reads
  `axr_main.config:r_value("mcm", …)` directly bypasses it. **Defeated**: the overlay wraps
  the store, not `ui_mcm.get`, so direct readers are covered too (§4).
- `get`'s write-back-on-missing means a *read* can dirty the store. **Defeated**: the
  overlay answers inside `r_value` for authored keys, so `get` returns before reaching its
  write-back branch; the key never reads as missing.
- `On_Accept` writes straight to `axr_main.config`, not through `set`. **Defeated**: the
  same instance wrap gates `w_value`, which both `set` and `On_Accept` (`:2402`) call.
- **New fact rev 0 missed, and it matters**: `ini_file_ex` keeps a **per-instance read
  cache** (`self.cache[s.."&"..k]`, `_g.script:1613-1628`) consulted *before* the ini.
  Any overlay below that cache would be defeated by a pre-session read; any overlay that
  wrote *through* it would leave host values in the cache after disconnect. The instance
  wrap sits **above** the cache and never calls the original for authored keys, so host
  values never enter cache or ini — teardown is "stop answering", with nothing to undo.

### 2.1 Save-embedded MCM state

`dph_mcm_save_storage.script` ships with MCM: `save_state` snapshots registered subtrees
into the savegame, `load_state` writes them back **via `ui_mcm.set`, i.e. into
`axr_options.ltx`**, on every load. No GAMMA mod registers a module today (checked), so it
is inert — but it is a live path that writes the real store during load. **Decided**: on a
session peer, `load_state`'s writes to authored keys die at the `w_value` gate like every
other writer; its writes to non-authored keys are the peer's own save state and pass. No
dph-specific code.

## 3. The authored set — what the host owns

Consumes the umbrella's §3 taxonomy and its evaluation-site refinement. The four
alternatives from rev 0, decided:

**Chosen: curated list + declaration hook, default peer-local** (the hybrid, with the
default flipped to the safe side).

- **Default for undeclared keys: peer-local** — today's behaviour, untouched. Locking a
  peer's cosmetic settings to the host's taste (HUD scale, icon packs, notification
  sounds) is an *active wrong* per the taxonomy — those are local preferences, authority
  over them belongs to the peer. An unknown world-affecting key left divergent is the
  status quo, surfaces through normal GAMMA triage, and fixing it costs **one line of
  data**, not code. Opt-out-by-default over the whole `mcm` section is rejected on
  exactly the blast radius rev 0 predicted.
- **Curated seed list**, shipped as data in `xrr_mcm_authority.script`: prefixes of
  known world-affecting mods, classified by the umbrella's evaluation-site rule (only
  *independently-evaluated-per-machine* keys strictly need the overlay; host-evaluated
  and event-carried keys want at most the lock). Seed: DAO — tree id `drx_da`
  (`drx_da_main_mcm.script:66`), whose density/cleanup/spawn-chance tracks are the
  recorded divergence case, with its cosmetic/debug sub-keys excluded via the same hook.
  The exact DAO exclusion list is implementation-time work; the classification rule is
  not.
- **Declaration hook** — the user's named requirement, and the general mod-settings seam
  DAO §10a deferred to:

  ```lua
  xrr_mcm_authority.declare(prefix, authority)  -- authority = "host" | "local"
  ```

  - *Who calls it*: xrRazom's seed table (internally), a mod's own `*mcm.script`, or an
    `xrr_patch_*` file. `"local"` is the exclusion hook; `"host"` the inclusion.
  - *Semantics*: longest-prefix-wins, so `declare("drx_da","host")` +
    `declare("drx_da/debug","local")` compose. Two hard rules override any declaration:
    `key_bind`-typed options are never authored (per-machine by nature), and `cmd`-backed
    options are never authored (their value lives in the console/`user.ltx`, which the
    overlay must never touch — umbrella invariant, A §4.0 Q4; a store-level overlay would
    split them from the cvar the engine actually reads).
  - *When*: any time. The registry is consulted on the **host only**, at collection time
    (§4 host side). Declarations landing before `on_game_start` — the universal case,
    since they run at script load — are picked up by the first collection. A *late*
    declaration marks the registry dirty; the host re-collects and re-pushes on the next
    debounced flush (same `actor_on_update` + delay shape as `xrr_patch_difficulty`'s
    `ResyncDifficulty`). A late `"local"` produces a `REMOVE` (§5) and the peer reverts
    those keys to its own values.
  - *The peer needs no list at all*: the wire defines the peer's authored set — the keys
    in the received snapshot **are** the set, which is what makes mod-set asymmetry (Q4)
    a non-problem (§8).

This is not the per-mod treadmill: the treadmill is per-mod *code* and per-mod *wire
cases*. Here the mechanism is one message, one wrap, one hook; adding the next mod is one
declaration line — the exact shape the triage rules sanction (B4's structural guard, not
B4's per-mod patches).

### 3.1 Measured against the live modlist (survey 2026-08-11)

A sweep of `D:\GAMMA\mods\*\gamedata\scripts\*mcm.script` against the enabled set in
`profiles\G.A.M.M.A.\modlist.txt`: 579 enabled mods, **105 with at least one MCM page**
(156 page files — some mods register several), **~1,868 real settings** after dropping
decorative rows, of which ~70 are `key_bind` (auto-excluded). Classified by option
vocabulary: **29 world-affecting** (host-author candidates), **11 mixed**, **65 local**.
Consequences:

- **The list sizes confirm the default.** A whitelist is ~30–40 prefix declarations
  (many of the 29 are one line); a sync-all blacklist would mean policing the local keys
  of the other 76 mods *plus* per-key exclusions inside every mixed page — the majority
  of the ~1,800 keys, each miss a new peer-facing bug.
- **Key on MCM tree id, never on mod folder** — which the prefix design already does.
  The survey found the same script (same tree id) shipped by up to three mods
  (`glowsticks` × 3; `outfitdrop`, `body_health_system`, `haru_quick_action_wheel` each
  shared by a base mod + a GAMMA patch), and three *unrelated* mods all using a
  `scope_fov` page. Declarations compose across them; folder-keyed policy would not.
- **The exemplar set beyond DAO**: `smr_*` (G.A.M.M.A. ZCP Balanced Spawns — 8 pages of
  spawn/population/anomaly chances, the single biggest authored candidate), `wpo`
  (jam/degradation chances), `stealth` (AI perception), `body_health_system`,
  `outfitdrop`, `soulslike`. Note the evaluation-site refinement (umbrella §3) will
  shrink the *wire-needing* subset further — spawn/population logic runs host-side, so
  several of the 29 need only the honesty lock, not the overlay.
- **Two traps the heuristic surfaced**: a single-checkbox page can gate a whole
  subsystem (`grok_artefacts_bip/enabled` — option count is not a safety signal), and
  `haru_quick_action_wheel/slowmo` is a LOCAL-looking key that plausibly dilates global
  time — classify it explicitly when the seed list is written.
- **Player-avatar "feel" mods** (movement speed, weapon inertia, ADS timing) stay LOCAL:
  each peer is authoritative for its own actor's simulation, so these govern only their
  owner. Revisit only if that authority model ever changes.

## 4. Overlay — how received values substitute for stored ones

**Chosen: wrap the store — an *instance-scoped* wrap of `axr_main.config.r_value` /
`w_value`, filtered to section `"mcm"`.** The three candidates from rev 0:

- **Wrap `ui_mcm.get`/`set`** — rejected: covers only the polite API. `On_Accept`'s
  direct `w_value` (`:2402`), `dph_mcm_save_storage`, and every third-party direct
  `r_value` reader each need their own patch, and the `ini_file_ex` read cache (§2)
  sits under all of them. Three extra patches and a cache hazard versus one choke point.
- **Wrap the store** — chosen. Every MCM read and write, from any consumer, funnels
  through the single `axr_main.config` object. rev 0's blast-radius concern is answered
  by scope: the wrap is set on **the one instance** (`axr_main.config.r_value = …`
  shadows the class method for that object only — instance-field lookup precedes the
  metatable), it filters on `s == "mcm"` as its first test, and `axr_main.config` is the
  options file only, not `pSettings` — post-load read rates are trivial. A further win:
  the wrap touches nothing of MCM itself, so it is **MCM-version-independent and works
  when MCM is absent** (`axr_main` is base Anomaly); only the UI lock (§6) touches MCM
  internals.
- **Swap the store** — rejected: most invasive, fights every `save()`, and still leaves
  the read cache.

### 4.1 The two sides

**Peer (runtime path).** `modxml_xrr_mcm_authority.script`, module body — dxml_core loads
every `modxml_*` at script-engine init, *before* any other module can run (A's D1
established the timing, and A's migration already **read and wrote `axr_main.config` at
gather** on a live install, which proves the only dependency this wrap needs is safe that
early). The body installs:

```lua
local orig_r = axr_main.config.r_value
axr_main.config.r_value = function(self, s, k, typ, def)
    if s == "mcm" and <session-peer> then
        local found, v = <overlay lookup>(k)     -- C++ map, §4.2
        if found then return <coerce v per typ> end   -- typ: nil/0 str, 1 bool, 2 num
    end
    return orig_r(self, s, k, typ, def)
end
-- w_value: same shape; an authored-key write during a session is DROPPED + logged.
```

Coercion follows `ini_file_ex:r_value`'s own codes (`_g.script:1622-1626`). The `w_value`
gate is what makes umbrella invariant 4 hold **by construction**: there is no enumeration
of writers to keep complete (On_Accept, `set`, dph, `Callback_BtnAll`'s cross-panel
`CacheValue` — all end at `w_value`), and since the read path never calls the original for
authored keys, neither the ini object nor its cache ever contains a host value. Teardown
is: clear the C++ map; the wrap becomes a pass-through. Nothing to restore.

**Host (collection path).** `xrr_mcm_authority.script`, at `on_game_start`:

1. Force the MCM tree build (first `ui_mcm.get` does it; `get` is in-game-legal — the
   `:705` assert only bites during gather). All `*mcm.script` declarations have registered
   by the time the walk starts, because the build itself loads them.
2. Walk `ui_mcm.options` (module-public, `:174`) for every option id under a
   `"host"`-resolved prefix, skipping `key_bind` and `cmd` types. Walking the **tree**
   rather than `collect_section` closes the never-yet-stored gap: a declared key the host
   has never read has no store line, but `ui_mcm.get` on it returns (and persists) the
   host's default, which is exactly the value the peer must see.
3. Push each as `XrrNet():McmAuthoritySet{Bool,Number,String}(path, value)` into the C++
   map. Three typed setters, no luabind overload games, no `u64` anywhere.
4. Re-push on change: a `mcm_option_change` listener intersects the changed-key set with
   the authored set and re-pushes those keys; the C++ side sends one `DELTA` per batch.
   One callback fires per Apply, so no debounce is needed on this path (the debounced
   flush exists only for late declarations, §3).

The map lives in C++ (`XrrNetManager`-owned, §4.2) rather than being read out of Lua at
send time (the `JOIN_DIFFICULTY` shape, `xrr_join_sync.cpp:260`) deliberately: the
snapshot must be sendable at HELLO-accept and applicable on a peer **that has no game VM
yet**, and a C++-owned map is indifferent to every VM teardown on both sides.

### 4.2 Ordering — why load-time caching mods are covered

rev 0 called this the hardest constraint. It dissolves because the peer's join **is a
fresh new game with a fresh Lua VM** (established fact, A §3.1), and the overlay's home is
C++:

1. Peer connects from the main menu. HELLO accepted → host C++ sends `MCM_AUTHORITY
   SNAPSHOT` from its map, *before* the `OnPlayerConnected` Lua call
   (`xrr_net_handshake.cpp:478-488`) that leads to `SHOW_START` — so on the single
   ordered reliable stream the snapshot precedes everything else the join does.
2. The peer's menu-time pump (`CMainMenu::OnFrame`, B) dispatches it; the map is
   populated in C++ while the peer is still at the menu. No Lua involved.
3. `SHOW_START` → new game → **fresh VM**. Script-engine init runs the dxml gather; our
   `modxml_*` body installs the wrap before any other module exists.
4. Mods load during level load and take their module-load-time `ui_mcm.get` /
   `r_value` reads → wrap → overlay → **host values land in every load-time cache**.
   No forced re-read, no invalidation pass, no race.

Mid-session `DELTA`: C++ updates the map, then fires the peer's Lua callbacks —
`mcm_option_change` with the changed-key set and `on_option_change` (`level.present()` is
true mid-session) — via a `xrr_net_client.script` handler, so mods that cache re-read
through exactly the callbacks they already listen to. (Firing third-party callbacks is
real work; this is not the forbidden DLL→Lua→DLL round trip.) Functors are **not** run:
they are UI-Apply machinery, and host-authored arrival is not an Apply. A mod whose
correctness depends on a functor side effect rather than on reading the value is a
documented residual class (§8), decided per class, not per mod.

Session end on the peer: C++ clears the map; if a VM is live, fire `mcm_option_change`
over the formerly-authored set so in-game caches revert too. Cross-level transition:
connection and map survive; the new VM re-wraps at its own gather. Same-level rejoin:
disconnect clears the map, the rejoin HELLO re-delivers it.

### 4.3 Out of scope, stated

- A mod holding its **own private `ini_file_ex("axr_options.ltx")`** instance bypasses
  the instance wrap. No known case; pathological; add the mod's prefix + a dedicated
  patch if one ever surfaces.
- `collect_section("mcm")` enumerates keys without values — harmless (its one consumer
  reads via `get` and writes via `set`, both covered).
- `cmd`-backed and `key_bind` MCM options — excluded by rule (§3).

## 5. Wire

Read at source 2026-08-11: next free `XrrMsgType` slot is **0xB4** (after `ZONE_STATE`
0xB3); `XRR_PROTOCOL_VERSION` is **76**, still unpublished on this branch — so per the
standing rule this change **does not bump it** (HELLO is untouched; 76 already gates both
ends onto builds that know the new type). Re-read both at implementation time.

```
MCM_AUTHORITY = 0xB4   // host → peer, reliable. Sub-action u8:
    0x00 SNAPSHOT  u16 count, count × entry   — full replace of the peer overlay
    0x01 DELTA     u16 count, count × entry   — upsert
    0x02 REMOVE    u16 count, count × sz-path — un-declare; peer reverts those keys

entry = sz-string path ("drx_da/anomaly_amount_modifier"), u8 tag, value
tag   = 0 bool (u8) | 1 number (f64) | 2 string (sz)
```

- **One slot, sub-action byte** — the protocol rules' preferred shape; three wire cases,
  one message class for the whole domain.
- **Send sites**: `SNAPSHOT` from the HELLO accept path (one call after
  `players.add_peer`, `xrr_net_handshake.cpp:478`, so it precedes `SHOW_START` — §4.2);
  `DELTA` from the host's `mcm_option_change` intersection and the late-declaration
  flush; `REMOVE` from a late `"local"` declaration. Nothing is ever peer → host.
- **Key encoding: full string paths.** Self-describing, survives mod-set drift, and the
  realistic size kills the interning argument: DAO's full page is ~25 keys ≈ 1 KB
  one-time; even ten DAO-sized mods stay under 16 KB of *join-time* reliable traffic.
- **Value typing**: `f64` because MCM numbers are Lua doubles (DAO tracks step by 0.1);
  the three-tag scheme is deliberately smaller than the pstor serializer, which allows
  tables — MCM values never are.
- **`PEER_VAR` (0xAF) rejected**: peer→host and host-persisted — the opposite direction
  and the opposite persistence rule (received config is *never* persisted here).
- **`JOIN_*` Phase-A placement rejected**: Phase A lands after the peer's world exists —
  too late for module-load reads (§4.2), and the mid-session `DELTA` needs a standalone
  message anyway. One message serves both moments.

C++: `sync/xrr_mcm_sync.h/cpp` — the tagged map (host: authored values to send; peer:
received overlay; one struct, two roles), snapshot/delta/remove writers, the
`dispatch_one` readers, the three `McmAuthoritySet*` luabind setters (host push), and the
overlay accessors the wrap and lock consume: `McmOverlayGet(path)` (typed return via the
raw-C-API push pattern of `xrr_lua_call.h`), `McmOverlayHas(path)`, cleared on session
end. Four symmetric changes per the protocol checklist; `netproto-reviewer` on the result.

## 6. Peer-side UI lock

**One implementation, second binding** — umbrella invariant 5's module, shipped by A:

```lua
xrr_ui_option_lock.install(ui_mcm, "UI_MCM", should_lock, "ui_xrr_mcm_host_owned")
```

> ⚠ **KNOWN GAP, measured 2026-08-12, shipped deliberately.** The lock installs and
> `should_lock` fires correctly, but **only trackbars actually grey**. A §7's premise is
> wrong: MCM declares and empties all six control registries yet only ever *writes* `_Cap`,
> `_Hint` and `_Track` (`ui_mcm.script:1121, 1124, 1702`) — `Register_Check` creates
> `local ctrl = xml:InitCheck(...)`, wires a callback closure and stores it nowhere, and
> lists/inputs/radios do the same. So on an MCM panel the checkboxes stay clickable: the
> player can toggle one, and the value silently reverts at the `w_value` gate with no
> explanation beyond the note row. **Correctness is unaffected** — the store gate, not the
> lock, is the mechanism (§4.1), and the run proved it catching a real `On_Accept` write.
> `ui_options.UIOptions` is unaffected; it populates all six.
>
> The fix, if this is ever worth doing: stop reading registries and capture instead —
> temporarily shadow `self.Register` with a collecting wrapper across the `orig_reset` call,
> since every control must be `Register`ed for its callback to work at all. Version- and
> tree-independent. Two prerequisites verified: instance fields shadow luabind class methods
> (MCM relies on this for `self._Cap`), and a parent with `IsEnabled() == false` is skipped
> in child mouse/keyboard dispatch (`UIWindow.cpp:381, 493`). The container-disable route is
> NOT available — `CUIScrollView` exposes no child enumeration to Lua
> (`UIWindow_script.cpp:250-261`).

installed lazily (`main_menu_on_init` or `on_game_start`, guarded `if ui_mcm and
ui_mcm.UI_MCM`) so MCM stays optional. `UI_MCM:Reset_opt(curr_tree, path, flags)`
(`:946`) matches the wrap's signature exactly, and A already verified the control
registries are the same shape (A §7). This binding is the **untested half** of the
one-implementation claim — gate G9 exists to close it. Method-wrap reaches it because
`Reset_opt` is called by name at render time, not captured into the callback registry
(B §4.3a's trap does not apply; verify once in G9 anyway).

- **`should_lock(curr_tree, path)`**: true iff session peer **and** any option id under
  the rendered panel (`path` + ids in `curr_tree.gr`) is in the overlay
  (`McmOverlayHas`, ≤ ~30 lookups per render). Lock granularity is the **panel** — the
  render unit. A mixed panel (host prefix with `"local"` exclusions inside it) over-locks
  the excluded keys' *controls*; their values stay peer-owned (the overlay, not the lock,
  is the correctness mechanism). Accepted for rev 1; if a real mod makes this ugly, the
  refinement is per-control `Enable` keyed on the registry-id → path mapping, in the lock
  module, benefiting both trees.
- **What the player sees: the host's value, greyed, plus the note.** No display plumbing
  needed — `Reset_opt` renders values through `GetValue` → `get` → the store wrap, so a
  locked control shows the host's value automatically. (Module-internal `get(` calls
  resolve through the module env at call time and `ui_mcm` never captures `get` into a
  local — checked — so even a future `ui_mcm.get` wrap would hold; the store wrap is
  below all of it anyway.)
- **The other `opt_temp` entry points, enumerated** — and why none threatens invariant 4:
  disabled controls never populate `opt_temp` (Apply/Default no-ops, A §7); presets are
  stripped by the lock for locked renders; `Callback_BtnAll` (`:1880`) *can* leak a value
  from an unlocked panel into a locked panel's `opt_temp` via `set_in_group`, and
  `OnButton_Default` (`:2373`) re-renders with `{def = true}` — both end at
  `On_Accept` → `w_value`, where the store gate drops authored keys. Worst case is a
  cosmetic "pending changes" count on the peer; polish, not correctness. The MCM
  key-bind editor is outside the authored set by rule (§3).
- **String**: `ui_xrr_mcm_host_owned`, eng + rus + **ukr** in the additive
  `ui_xrrazom.xml` tables (cp1251 files — never via the Edit tool).
- The host-only-page treatment A gave `xrr_hosting` does not recur here: every authored
  MCM key has a host value worth showing, so it is grey-and-show everywhere.

## 7. Invariants this workstream must prove, not assume

1. The peer's `axr_options.ltx` is unchanged by a session — including after save+load
   inside the session, including the `get`-writes-defaults path, and including
   Apply/Default/BtnAll pressed against locked panels. Mechanism: `w_value` gate + the
   overlay answering above the read cache (§4). → G3, G9.
2. Disconnect restores the peer's own values everywhere with no relaunch. Mechanism:
   clear-map teardown; nothing was ever written, cached, or exec'd. → G5.
3. MCM absent degrades cleanly: the store wrap does not reference `ui_mcm` at all; the
   lock binding and host collection are `if ui_mcm` guarded; an MCM-less host sends an
   empty snapshot. → G6.
4. A mod that reads its MCM value once at module load sees the host's value. Mechanism:
   pre-VM delivery + gather-time wrap (§4.2). → G1.
5. Solo play byte-for-byte unchanged: wrap and gate are inert without a peer session;
   host's own MCM behaviour is untouched (collection only reads). → G2/G3 side
   conditions.

## 8. Known hazards

- **Functor-dependent mods**: host values arrive without running Apply functors (§4.2).
  Mods that only *read* their values (the norm) are correct; a mod whose behaviour is
  applied solely by its functor keeps its peer-local behaviour until its next natural
  re-read. Residual class, documented; revisit only if a curated mod actually exhibits it.
- **`on_option_change` fires only when `level.present()`** — true mid-session on a peer,
  so the delta path may fire both callbacks; the menu-time snapshot path fires neither
  (nothing in a menu VM consumes MCM values into game state).
- **Keybinds** (`key_bind` type) are per-machine by nature — hard-excluded from authority
  (§3), so the MCM key-bind editor and conflict scanner never meet the overlay.
- **`cmd`-backed MCM options** — hard-excluded (§3): authoring them store-side would split
  them from the cvar the engine reads, and pushing them cvar-side is forbidden
  (`exec_console_cmd` persists via `cfg_save`; A §4.0 Q4).
- **Unknown keys, both directions (umbrella Q4)**: host key unknown to the peer → sits
  inert in the overlay (nothing reads it; `ui_mcm.get` on an un-treed path returns before
  the store). Peer key unknown to the host → not in the snapshot → peer-local, status
  quo. The HELLO fingerprint already rejects *installed-content* mismatch, so in practice
  both sides run the same mods and this is belt-and-braces.
- **Umbrella Q5 (saves)**: a peer's own solo save holds only its own values (invariant 1
  guarantees nothing host-authored was ever persisted); host-side saves are the host's
  own. No third case — the peer never loads a save in-session (save/load is a host
  request).
- **A mod with its own `ini_file_ex` over `axr_options.ltx`** bypasses the instance wrap
  (§4.3). No known instance; per-mod patch if ever found.
- **MCM version drift**: the overlay's only MCM-facing assumptions are the section name
  and the store object — both stable since long before 1.7. The lock's registry-shape
  assumption is the same one A already carries for `ui_options`.

## 9. Gates

Two-machine GAMMA runs. The wrap logs each key's **first** substitution per VM
(`[xrRazom] mcm overlay: <key> → host`) and every dropped write
(`[xrRazom] mcm overlay: write to host-owned <key> dropped`) — the proving lines below.

- **G1 — load-time substitution (invariant 4 of §7).** Host DAO
  `anomaly_amount_modifier` = 2.0, peer's stored value 0.5. Peer joins. Peer log shows
  the substitution lines during *level load* (before `actor_on_first_update`); peer's
  in-game DAO behaviour matches host density. This is the gate that proves §4.2's
  ordering claim end to end.
- **G2 — negative control.** A cosmetic mod's MCM key set differently on the two
  machines: stays divergent in session, editable on the peer, absent from the snapshot
  (host log prints the collected count + skipped `key_bind`/`cmd` count).
- **G3 — invariant 1.** Hash the peer's `axr_options.ltx` before/after a full session
  that includes: opening MCM, pressing Apply and Default on a locked panel, a BtnAll
  click from an unlocked panel in the same group family, a host save+load (peer
  rejoin), clean exit. Identical hash, and every blocked attempt has its dropped-write
  log line.
- **G4 — mid-session delta.** Host changes a DAO key and Applies: host log shows the
  intersect+push, peer log shows `DELTA` apply + `mcm_option_change` fired; peer's MCM
  page re-opened shows the new value greyed.
- **G5 — teardown.** Peer disconnects to menu: overlay-clear log line; peer's MCM shows
  its own values, editable; relaunch not required. Rejoin re-locks (snapshot again).
- **G6 — MCM absent.** A no-MCM install pair: session boots, snapshot count 0, no
  `ui_mcm` reference hit on either side (the store wrap still installs against base
  `axr_main` — its log confirms).
- **G7 — exclusion hook.** `declare("drx_da/<cosmetic-sub>", "local")` in the seed:
  those keys stay peer-editable inside an otherwise-locked page, and their values are
  the peer's own (over-locked *controls* acceptable per §6; values must be peer's).
- **G8 — late declaration.** Host-side `declare` of a new prefix while a peer is in
  session → debounced `DELTA` reaches the peer without a rejoin; late `"local"` →
  `REMOVE` and the peer's own value returns.
- **G9 — the untested lock binding. RUN 2026-08-12: PARTIAL FAIL, shipped as a known
  gap.** The binding installs and `should_lock` fires; trackbars grey, checkboxes and the
  other three control types do not, because MCM never populates those registries (§6).
  Values remain correct throughout — the store gate caught a real `On_Accept` write. The
  gate is *not* closed: the "one implementation, two trees" claim holds for the wrap and
  the note, and fails for the per-control disable.

## 10. Status log

- **2026-08-11** — skeleton created; §2 storage model and §6 lock precedent verified
  against MCM 1.7.1 and the shipped difficulty patch.
- **2026-08-11 — designed, rev 1.** §3: curated list + `declare(prefix, "host"|"local")`
  hook, default peer-local; `key_bind` + `cmd` hard-excluded; the peer needs no list —
  the wire defines its set. §4: overlay = instance-scoped wrap of
  `axr_main.config.r_value`/`w_value` filtered to `[mcm]` — chosen over the `ui_mcm.get`
  wrap after finding that `On_Accept`, dph, direct readers **and the `ini_file_ex`
  per-instance read cache** (`_g.script:1613`) all live below `get`; the store wrap
  covers every consumer with one choke point, needs nothing from `ui_mcm` (works with MCM
  absent, any MCM version), and makes invariant 4 hold by construction (`w_value` gate —
  no writer enumeration to keep complete). The load-time-cache constraint dissolved via
  pre-VM delivery: C++-owned map, snapshot sent at HELLO accept *before*
  `OnPlayerConnected`/`SHOW_START`, applied by the menu pump (B), wrap installed at dxml
  gather in the fresh join VM (timing proven by A's D1 + A's gather-time migration).
  §5: `MCM_AUTHORITY = 0xB4` (read at source), sub-actions SNAPSHOT/DELTA/REMOVE,
  sz-path + 3-tag values (bool u8 / number f64 / string sz); **no proto bump** (76
  unpublished); `PEER_VAR` and Phase-A placement rejected with reasons. §6: second
  binding of `xrr_ui_option_lock` to `ui_mcm.UI_MCM` (signature `:946` matches);
  panel-granularity lock, host values display for free through the store wrap;
  `BtnAll`/Default leaks into `opt_temp` are cosmetic because the store gate is the
  correctness mechanism. Functors deliberately not run on delta apply — change
  callbacks only. Gates G1–G9 defined, keyed to first-substitution and dropped-write
  log lines. Nothing implemented.
- **2026-08-12 — implemented and first GAMMA run. Mechanism passes end to end.** Ordering
  proven to the millisecond: snapshot applied at the menu 00:40:01.697, *before*
  `LOAD_LEVEL` (00:40:04.149); join-VM wrap loaded 00:40:11.689; 22 substitutions
  00:40:27.405; `actor_on_first_update` 00:40:28.487 — §4.2's claim, end to end. Host
  collected 22 keys / 0 skipped, the three `"local"` DAO keys correctly absent. The
  `w_value` gate caught a real write (`On_Accept` carried
  `drx_da/enable_anomalies_behaviour := true` on the peer and it was dropped). Delta round
  trip 13 ms, and DAO on the peer re-ran its behaviour registration inside the callback
  window — G4 is behavioural, not merely "message arrived". Teardown clean. Six deviations
  from this design, all recorded in the memory topic file; the load-bearing one is that
  **`MCM_AUTHORITY` had to be added to `is_join_flow_msg`** — `dispatch_pending` is gated on
  a live level, so without it the snapshot would have sat queued past the world build and
  §4.2 would have been false. G9 partial-fails (§6 gap, shipped by decision). G1's
  behavioural half and G3 remain **unproven and unprovable on this rig**: the GAMMA peer is
  a hardlink flatten of the host, so both stores held identical DAO values — set a DAO value
  differently on the peer before the next run, and gate G3 on "no `drx_da/` line changed"
  rather than a whole-file hash, since the peer legitimately rewrites that file for its own
  non-DAO edits. G6 and G8 untested.
