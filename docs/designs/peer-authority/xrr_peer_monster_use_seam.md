# Peer use on a mirrored monster (the rat kick) — design

Status: **design only**, nothing implemented. 2026-09-13.
Exemplar: base Anomaly's tushkano/rat kick. Class: *any* use-object callback a
binder installs on a **live** monster, which a peer today can never trigger.

## 1. What the feature actually is

There is no engine "kick". It is three lines of vanilla Lua:

- [`bind_monster.script:96-99`](D:/Playground/anomaly_unpacked/scripts/bind_monster.script) —
  `generic_object_binder:update` re-registers, **every tick**, for `tushkano_s` /
  `rat_s`: `set_callback(callback.use_object, self.use_kick, self)`.
- `use_kick(obj, who)` (`:37-47`) builds a `hit()` — `power = 1`,
  `type = hit.wound`, `bone = bip01_spine`, `impulse = 1000`,
  `direction = obj:position() - (who:position() + 0.3y)`, `draftsman = who` —
  and calls `obj:hit(h)`.
- The prompt is missing because of a vanilla bug on `:98`:
  `set_tip_text(self.object:set_tip_text(...))` — the inner call sets the text
  and returns nil, the outer call then clears it. Hence "no prompt for this
  action". Nothing to replicate; **do not add a prompt** (that would be a
  behaviour change, not a sync).

Engine path to that callback: `kUSE` → [`CActor::ActorUse`](src/xrGame/ActorInput.cpp:524)
→ `m_pUsableObject->use(this)` → [`CUsableScriptObject::use`](src/xrGame/UsableScriptObject.cpp:22)
→ `eUseObject` callback. `m_pUsableObject` is whatever the HUD raycast hit
within 2 m ([Actor.cpp:2035-2041](src/xrGame/Actor.cpp:2035)) — a monster
qualifies like any other `CGameObject`.

The flight is ordinary hit physics: a live, non-killing hit reaches
[`CCharacterPhysicsSupport::in_Hit`](src/xrGame/CharacterPhysicsSupport.cpp:557)
→ `m_PhysicMovementControl->ApplyHit(dir, impulse, type)`.

## 2. Why a peer can't kick

The registration site is the binder's `update`, and a mirror's binder never
ticks: [`CGameObject::shedule_Update`](src/xrGame/GameObject.cpp:1119) skips
`CScriptBinder::shedule_Update` for `xrr_is_mirror_npc(ID())`. `net_spawn`
registrations do run (that is why a mirror *stalker* still has
`motivator_binder.use_callback`, [`xr_motivator.script:89`](D:/Playground/anomaly_unpacked/scripts/xr_motivator.script)),
but `bind_monster` registers nothing at spawn.

So on a peer the whole chain runs and lands on an empty callback: F on a mirror
tushkano is a silent no-op. Nothing is broken — the seam is simply absent.

## 3. Seams that already exist

| Seam | Relevance |
| --- | --- |
| `PEER_NPC_HIT` / `_ECHO` ([`xrr_rpc_npc_hit.cpp`](src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp)), `XrrHitWire` (carries `impulse`, `bone`) | A peer-authored hit on a mirror already reaches the host authoritatively. This is the *effect* path — see §5 for why it is the wrong layer here. |
| `WORLD_USE_INTENT` + [`xrr_use_intent.script`](xrRazom/gamedata/scripts/xrr_use_intent.script) | The generic peer→host use-verb envelope — but its contract is "verb string → **Lua** registry". See §5. |
| `MUTANT_LOOT` | Owns the **dead**-monster use (the other `use_object` branch in `bind_monster:59-84`). The new seam must not touch dead mirrors. |
| `ALIFE_NPC_STATE_BULK` | The return path: the kicked monster's host-side flight streams back as ordinary mirror motion. No new return message. |
| `xrr_npc_talk_allowed` / `xrr_npc_is_busy` | Interaction *hints* only; unaffected. |

## 4. Design — relay the use, not the hit

**Peer**: a use of a live mirrored monster is not executed locally; it is
reported to the host and the local callback is skipped.

Hook in [`CActor::ActorUse`](src/xrGame/ActorInput.cpp:540), inside the
`m_pUsableObject` branch, in place of the bare `use(this)` call — the site
that dispatches the F key, two lines below the existing `xrr_corpse_drag_release()`:

```cpp
if (!xrr_relay_mirror_npc_use(m_pObjectWeLookingAt))   // bridge; false on host / outside a session
    m_pUsableObject->use(this);
```

The actor site is chosen over the generic `CUsableScriptObject::use`: the
"who_use is the local actor" guard becomes implicit, the base class stays
vanilla, and the hook sits beside an xrRazom call that is already there. What
that gives up is relaying a mod's *scripted* `obj:use(actor)` on a peer's
mirror; no known mod does that on a monster, and such a call today lands on
the same empty callback as the key press, so nothing regresses.

`xrr_relay_mirror_npc_use` (new `sync/xrr_npc_use.cpp`, declared in
`xrr_engine_bridge.h`) relays only when **all** hold:

- peer, session active;
- `mirrors().is_mirror(target->ID())` and the target is `g_Alive()`;
- `target->cast_base_monster() != nullptr` — monsters only. Stalkers are
  excluded deliberately: their `use_object` *is* registered on a peer (§2) and
  running it host-side would open the **host's** talk/loot UI
  ([`xr_motivator.script:409`](D:/Playground/anomaly_unpacked/scripts/xr_motivator.script)).

Dead mirrors fall out through `g_Alive()` — `MUTANT_LOOT` keeps them.

**Wire**: one new row in [`xrr_msg_table.h`](src/xrGame/xrRazom/net/xrr_msg_table.h),
in the NPC section beside the hit family:

```
XRR_MSG( PEER_NPC_USE, 0, "PEER_NPC_U" )  // peer → host: run a mirrored monster's use-object callback, peer's proxy as who_use
```

Payload = the head of `PEER_NPC_HIT`, nothing more:

```
u64 sender_netid   — resolves to the peer's proxy (dummies().host_id)
u16 target_id      — shared id space
```

No protocol bump: the message *set* is covered by `xrr_msg_table_fingerprint()`.

**Host** (`xrr_handle_peer_npc_use`, same module): resolve proxy and target the
way [`xrr_handle_peer_npc_hit`](src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp:41)
does, re-check alive + monster, then

```cpp
target->use(proxy);   // CGameObject::use — the engine method, not CScriptGameObject::Use
```

and nothing else. Whatever callback the host's binder has installed runs with
the peer's avatar as `who_use`: vanilla's `use_kick`, or a mod's replacement,
unchanged and in one place. The kick's hit is then an ordinary host-side hit —
damage, `draftsman` = proxy, goodwill cascade, `ApplyHit` impulse — and the
monster's flight reaches the peer through the existing state stream.

`CGameObject::use` is the deliberate choice over the Lua-bound
`CScriptGameObject::Use`: the latter has an actor-only tail
([script_game_object.cpp:1268-1287](src/xrGame/script_game_object.cpp:1268))
that calls `StartCarBody` for `CInventoryOwner` targets — and the proxy *is*
`CActor`-derived, so that tail would open the host's own loot window the day
this seam is widened past monsters.

**Known gap, accepted: the kicker's mirror raises no `eHit`.** The kick's hit
is applied on the host and nowhere else. The only host→peer hit echo is
`PEER_NPC_HIT_ECHO`, and it is sent solely from the `PEER_NPC_HIT` handler; a
host-applied hit whose draftsman is a proxy is not fanned out
([`xrr_msg_table.h:166-168`](src/xrGame/xrRazom/net/xrr_msg_table.h:166) —
`NPC_HIT_PEER` covers hits *on* a dummy only). So on the kicking peer the
mirror's hit callback never fires, and peer-side scripts keyed on "the actor
hit a monster" (`monster_on_hit_callback` with `s_hit.draftsman:id() ==
AC_ID` — Perk-Based Artefacts has three such sites) stay silent for that
peer's own kick. Everything vanilla-visible — flight, damage, goodwill,
aggro — is host-authoritative and streams back, so this is a script-callback
gap, not a gameplay one. Closing it would mean the host handler observing a
hit that vanilla Lua raises from inside the callback and echoing it — a second
seam for a callback nobody has asked for. Revisit only when a mod needs it.

**Host player**: unchanged, entirely. **Peer HUD**: unchanged (no prompt in
vanilla either).

### Mods in the class — GAMMA evidence

> ⚠ The paragraphs below describe mod 52's copy. In the `G.A.M.M.A` profile the
> `G.A.M.M.A. Artefacts Reinvention` copy wins, and there these two wrappers are
> commented out — `af_ball` is an `on_key_press` handler instead. See
> `docs/gamma/mods/perk_based_artefacts.md` §1 and §6.

`perk_based_artefacts.script` (mod `52- Perk-Based Artefacts - Demonized`) wraps
**both** halves of the vanilla feature: `generic_object_binder.update` to
register the kick on every monster kind the `af_ball` artefact covers, and
`generic_object_binder.use_kick` to replace the hit with a stronger one plus a
flight time-event and gibs. Both wrappers sit inside the gated `update` /
inside the callback — so the relay design picks them up with no per-mod work,
which is the point of relaying the *use* rather than the hit.

One known degradation, not a blocker, in **both** halves: the mod reads the
artefact off `db.actor` — i.e. the **host's** actor — on both sides of the
feature. The `update` wrapper registers the kick on the extra monster kinds
only while the host carries `af_ball`
(`perk_based_artefacts.script:4038-4046`), so which monsters a peer can kick at
all is decided by the host's artefact, and a peer with `af_ball` on a host
without it gets nothing beyond rats and tushkanos. And the `use_kick` wrapper
gates its buffed kick on `who:id() ~= AC_ID` (`:3959-3961`), so even where the
callback is registered a peer's proxy falls through to the vanilla kick. Both
are the mod keying on the local actor instead of `who`; the fix is a mod patch
(read the artefact off `who`, register per kick-capable player), not a hole in
the seam — file it only if a tester asks.

## 5. Alternatives rejected

- **Register the callback on the peer's mirror and relay the resulting hit
  through `PEER_NPC_HIT`.** Zero protocol change, and the hit wire already
  carries the impulse — but it requires xrRazom to re-implement the binder's
  registration decision (which clsids are kickable, which handler) as a second
  source of truth, and it silently diverges from any mod that changes
  `use_kick` or extends it to other clsids. The engine concept here is "run the
  object's use callback"; hand-rolling its *effect* is exactly the mismatch
  CLAUDE.md's architecture rule names.
- **Reuse `WORLD_USE_INTENT` with a verb like `npc:use`.** Tempting — the
  envelope fits — but its host half routes to the Lua verb registry, and a Lua
  handler whose only body is `obj:use(who)` is a DLL→Lua→DLL round-trip, which
  the repo forbids. Special-casing a C++-handled verb inside a mechanism whose
  whole point is one Lua registry is worse than one table row.
- **Un-gate the mirror binder's `shedule_Update`.** That gate exists to stop
  schemes and the state manager fighting the stream; reopening it for a
  registration side effect is not a trade.

## 6. Test gates (host + 1 peer)

1. Peer kicks a tushkano: it flies on **both** machines, no damage desync, no
   log warning. Repeat for a rat.
2. Host kicks a tushkano while the peer watches: unchanged vanilla behaviour on
   the host, flight visible on the peer (this already works — it is the
   regression baseline for the state stream).
3. Peer presses F on a **dead** mutant mirror: the mutant-loot UI opens exactly
   as today (no `PEER_NPC_USE` sent — check the log).
4. Peer presses F on a live mirror **stalker**: talk behaves exactly as today.
5. Peer spams F on a tushkano: one kick per press, no queue growth, no
   host-side spam in the log.
6. Solo / host-only: byte-for-byte vanilla — the bridge predicate is false.
