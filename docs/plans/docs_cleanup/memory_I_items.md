# Ledger: memory notes for package I (items)

Notes in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`. Each checked
against the tree; phase 3 cuts each to a pointer plus what only memory holds. Mod facts for Mags Redux live in
`docs/gamma/mods/mags_redux.md` (package G); item mechanisms in `docs/guides/item_sync.md` (package I).

## 1. project-mags-redux-support.md

### Facts checked against code

| Note says | Code | Tag |
|---|---|---|
| Patch is `xrr_patch_mags_redux.script`; "committed … never built, never run, never tested in-game"; §6 of `mags_redux.md` is the test list | The patch has since been rewritten: the contents mirror is gone (one `xrr_item_mdata.declare("mags_storage", { apply = magazine_binder.set_data })`), plus `carried_mags` rider, Interaction Dot Marks ground eject (`mags:eject_ground`), starter mags for a fresh peer (`xrr_on_peer_new_character` → `mags_patches.default_mags` under `XrrPlayerIdentityCall`), and the `print_err` shim for Mags Reloaded's tooltip. Still untested in-game per the carried-rider note (Mags Redux disabled in the GAMMA profile). | state stale; "untested" still true |
| The mod fabricates contents on whichever machine looks first; mirror must be ownership-gated, like `item_parts` (peer gate + host `xrr_mint_parts_on_look` "at snapshot-serve time") | The ownership gate is the m_data rider's per-entry rule (holder voices, `xrr_item_mdata.script` poll bounded to `db.actor`'s inventory). `xrr_mint_parts_on_look` now runs from `xrr_send_container_ready` (no snapshot serve exists). | **[guide-wrong-in-memory]**: "snapshot-serve" → `CONTAINER_READY` |
| `axr_main`'s `intercepts` registry is file-local and never reset; an `_applied`-guarded Unregister/Register swap doubles from the second load — re-assert every `on_game_start` | The patch does exactly that for `ActorMenu_on_item_drag_drop` (`on_game_start`, outside `_applied`). `docs/engine/lua-script-env.md` documents `intercepts[name][func]` (callback registry section). | in engine doc; the "never reset across loads" half — check it is stated there (phase 2) |
| A peer's save reload is a fresh new game (`fresh_rejoin`, `xrr_rpc_join.cpp`), so its `m_data` starts empty | `fresh_rejoin = was_in_game && (same_level \|\| is_save_load)` in the join handler. | confirmed; belongs to `session_lifecycle.md` (already done package S — check it is there) |
| `xrr_peer_mdata.apply` fires `save_state` **before** `load_state`, so non-manifest keys round-trip | **Wrong now.** `xrr_peer_mdata_apply` (`xrr_peer_mdata.script`) has "No save_state fire here: at world-create those bodies would read a db.actor that does not exist yet"; it writes the surrogate keys, calls `xrr_item_mdata_ensure_tables`, then fires `load_state` only. The `save_state` fire is `xrr_peer_mdata_prime`, run separately with a live world. | **contradiction ID19** |
| `setfenv(1, this)` in `script_storage.cpp`; ltx `useN_action_functor` resolves `module.fn` by name at call time; `custom_functor_autoinject.add_functor` and `RegisterScriptCallback` hold the value | `setfenv` is in `docs/engine/lua-script-env.md` (module loading). The patch's comment "The RMB functor and mags_patches hold eject_magazine by VALUE, so each is replaced" matches. Functor-by-name vs by-value is not in the engine doc. | `setfenv` in-doc; functor half **[missing]** → `engine/lua-script-env.md` (package E) |
| `Mags Redux`, `207- Mags Redux …`, `207- Anomaly Magazines …` are byte-identical folders, all disabled in the `G.A.M.M.A` profile | Not code; environment fact. | memory-only |

### What moves out
- To `guides/item_sync.md` (§Lua item data): nothing beyond the built-in/patch key table already in the
  `xrr_item_mdata.md` ledger (`mags_storage` + `carried_mags` from the Mags Redux patch).
- To `engine/lua-script-env.md` (package E): ltx functors resolve by name at call time; `add_functor` and
  `RegisterScriptCallback` hold the function value, so a wrap must re-register.
- To `gamma/mods/mags_redux.md` (package G): the patch's current shape (verbs, ground eject, starter mags, rider
  declarations) if the mod note does not already say it.

### Proposed new memory text
> Mags Redux co-op support: patch `xrRazom/gamedata/scripts/xrr_patch_mags_redux.script`, mod note
> `docs/gamma/mods/mags_redux.md`, item-state mechanism `docs/guides/item_sync.md` (Lua item data). **Mags Redux has
> never been run in-game** — its three folders (`Mags Redux`, `207- Mags Redux …`, `207- Anomaly Magazines …`,
> byte-identical) are disabled in the `G.A.M.M.A` MO2 profile; enable on both machines before testing. Open cases:
> [[project-mags-redux-carried-rider-open-cases]].

## 2. project-mags-redux-carried-rider-open-cases.md

### Facts checked against code (`xrr_patch_mags_redux.script`, `xrr_item_mdata.script`)

| Case | Still true in code? |
|---|---|
| `carried_mags` is an `xrr_item_mdata` rider; reconcile every 500 ms (`RECONCILE_MS`), retry until the wanted state holds, target kept 10 s (`CARRIED_RETRY_MS`) after a match | yes (`reconcile_carried_targets`, `peer_on_update`) |
| 1. Host contamination: host applies peer riders (ITEM_INTENT ADD → `apply_se_data_to_cse`; `store` writes into the mod's aliased `carried_mags`); reconcile gate `not (XrrIsConnected() and JoinSettling())` is true on the host, so the host toggles peer ids into its own vest | yes: `peer_on_update` is registered on every machine (`on_game_start`), the gate is as quoted, and the ADD arm in `net/xrr_rpc_player_sync.cpp` calls `snap.apply_se_data_to_cse` for an item the avatar holds. Listed as suspected defect (b) in `xrr_item_mdata.md` §8 — same finding. |
| 2. Peer vests a foreign mag (reconcile never checks the item is in `db.actor`) | yes: `reconcile_carried_targets` has no inventory check |
| 3. An unroomed target retries every 500 ms forever (expiry only after a match) | yes: `carried_target[id] = nil` only inside `if matches and tg > expires`; a never-matching target logs `carried target stuck` once and stays |
| 4. A manual un-vest within 10 s of an inbound rider is reverted ("regressed after landing — reasserting") | yes |
| 5. Peer's carried entry is a decoded copy, not aliased to `mags_storage[id]`; `find_magazine` reads `.loaded` from it | plausible: the `carried_mags` hook only sets `carried_target`; `store` writes the decoded value; no re-alias. Not traced into the mod. |
| Proposed fix: an xrRazom-owned rider key the mod never aliases; peer-only reconcile for its own inventory; host stores, never acts | not implemented |
| Untested: Mags Redux disabled in the GAMMA profile; the 2026-10-13 run had 0 `[mags]` lines | environment; consistent with the code being unexercised |

### What moves out
- To `guides/item_sync.md` known gaps: nothing (mod-specific; the general rule "a rider's apply hook must not act
  on the host for an item the host does not hold" is a candidate decision line, only if the user wants it).
- To `gamma/mods/mags_redux.md` §7/§9 (package G): the five cases and the proposed own-key fix, replacing the stale
  "`carried_mags` is lost on a peer reload" row (§9 of this ledger).
- To `code_issues_to_revalidate.md`: case 1 (host contamination), cases 2–3 as lower-severity companions.

### Proposed new memory text
> Mags Redux `carried_mags` rider (f91b12996, user-contributed, untested): five suspected cases and the proposed
> own-key fix are in `docs/gamma/mods/mags_redux.md` (open findings) and `docs/plans/code_issues_to_revalidate.md`.
> **How to apply:** in a host+peer GAMMA run with Mags Redux enabled on both machines, have the host reload while the
> peer holds vested mags, toggle a host vest mag, rejoin the peer, check its vest; grep `[xrRazom][mags] carried
> target`.

## 3. project-peer-item-fact-authority.md (only the stable-ids citation and the id-perfect-peer gates)

### Facts checked
- "Related: `docs/designs/ids/xrr_stable_peer_item_ids.md` §7" — §7 is that design's Open list (G3, G8, G9 never
  run; eviction declined; budget line proposed; host `safe_release_manager`; "the peer never mints at all"
  direction). After package I the design is deleted: §7's items go to `item_sync.md` known gaps / Decisions and
  to memory (see `xrr_stable_peer_item_ids.md` ledger §4).
- "the §7 gates (G1–G13)" and "G1/G6/G8/G10/G11/G13 pass on the log; G12 never triggered" refer to the plan
  `docs/plans/xrr_peer_item_fact_authority.md` §7, a different doc from the stable-ids design (the note's "next
  step is a build + the §7 gates" is stale: the work shipped in v1.4). Not re-verified here (another package owns
  the item-fact-authority design: `xrr_peer_item_fact_authority.md` → W1's `world_sync_objects.md`).
- The id-perfect-peer rule this package relies on is in code: the peer adopts host ids at world create
  (`inject_at_world_create`) and logs `minting identity-less` only for a failed adopt; the stable-ids gate
  wording "treat any nonzero count of it in a gate as a finding" matches the note's "Gate: zero `minting
  identity-less`".

### What moves out
- The stable-ids §7 pointer becomes `docs/guides/item_sync.md` §Identity (and its known gaps).

### Proposed edit (only the parts in package I's scope)
> Replace "Related: `docs/designs/ids/xrr_stable_peer_item_ids.md` §7" with "Related:
> `docs/guides/item_sync.md` §Identity (peer-held ids, reservations, known gaps)". Leave the rest to the W1 package.

## 4. Contradictions (shared ID series)

- **ID19 `xrr_peer_mdata.apply` and `save_state`.** Memory (`project-mags-redux-support.md`): apply fires
  `save_state` before `load_state`, so non-manifest keys round-trip. Code: apply fires only `load_state` (comment:
  no `save_state` at world-create, no `db.actor` yet); `save_state` is `xrr_peer_mdata_prime`. Settled by code; the
  memory line must go (it would mislead a future fix).
- **ID20 `xrr_mint_parts_on_look` timing.** Memory: "at snapshot-serve time". Code: at `xrr_send_container_ready`.
  Settled by code.

## 5. Stale claims in other docs

- `docs/gamma/mods/mags_redux.md` §7 "**`carried_mags` (vest loadout) is lost on a peer reload** … the remedy is now
  one more declaration" — built since (the patch declares `carried_mags`); the open cases replace it (package G).
- `docs/gamma/mods/mags_redux.md` §7 "Containers the host has offline" cites `xrr_send_container_snapshot`, which no
  longer exists (package G re-checks against `CONTAINER_OPEN` / `CONTAINER_READY`).
