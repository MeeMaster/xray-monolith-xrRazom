# Locale-independent wire strings — expected differences & deferred improvements

Branch `feat/locale-independent-strings` made the peer resolve display text in its
own locale where the data allows it (NPC names, WARFARE_TIP, warfare map-marker
hints). This doc records what a mixed-locale peer still sees differently, and the
designs for closing each gap if it ever matters.

## Expected differences on the peer (by design)

### Warfare map-marker hints: no population / defense / timer lines

The peer rebuilds circle-spot hints locally (`OnWarfareSpotApplied` in
`xrr_net_client.script`, fired from `xrr_pda_sterrain.cpp::apply_add_local`) from
data it can resolve itself: smart name (`translate_smart_name`), owning faction
(encoded in the spot type — `circle_dolg` / `circle_empty`), and the
base/resource/territory/lair classification (`simulation_objects.get_props`,
static config). The host's four composers (`get_warfare_info` / `get_target_info`
/ `get_neutral_info` / `get_unknown_info` in `smart_terrain_warfare.script`) also
print live sim values — current/max population, resource count, capture and
defense timers — which only exist in the host's warfare sim. Those lines are
dropped on the peer.

This is a lean-vs-stale trade, not just a shortcut: the host hint is captured
once at `map_add_object_spot` time and never refreshed (see below), so those
numbers were wrong minutes later anyway.

**To restore them:** extend the STERRAIN entries (delta + join bulk) with a small
struct `{ owning_faction, resource_count, defense_count, max_population, composer
tag }`. The host can't derive the composer from the seam (it only sees final
text), so wrap the four `get_*_info` functions host-side to stash
`last_info[smart_id]` right before the spot call, and have
`sterrain_host_added` pull the stash via a Lua collector (same pattern as
`xrr_collect_warfare_squads`). Peer then duck-types a stub smart
(`{ name = function() return n end, props = ..., owning_faction = ...,
defense_count = ..., max_population = ..., resource_count = ..., id = ... }`)
and calls the *installed* composer for exact layout fidelity. Proto bump.

### Warfare marker hints refresh only on ownership change

`map_change_spot_hint` is not seamed (noted in `xrr_pda_sterrain.cpp`); only
add/remove travel. The peer's hint updates when a base changes owner (spot
remove+add) — not when population/timers tick. Same gap exists for the host-hint
fallback path. **To close:** seam `level.map_change_spot_hint` in
`level_script.cpp` like `map_add_object_spot`, throttle per-smart (hints tick
every warfare update), and re-fire the peer rebuild. Only worth doing together
with the count-struct extension above — without it there is nothing dynamic in
the peer hint to refresh.

## Deferred host-locale strings (Class D — composed with host-only data)

These still arrive in the host's language on a mixed-locale peer. Each needs a
per-domain semantic sync (ship raw args, recompose on peer); payoff is cosmetic.

- **Fully-composed dynamic news** (random NPC chatter, `dynamic_news_helper`
  beyond the plain-ID tip path): text is built from NPC names, factions,
  locations at compose time. Would need the full arg tuple per template.
- **PDA ranking blob** (`xrr_patch_pda.script` pack_ranking_response): `name`
  is the vanilla ranking list's display name (partly generated fiction — not
  recoverable from an ID); `rank_name` / `rep_name` could be sent as string IDs
  cheaply next time that blob format is touched.
- **PDA_INFO blob** (NPC PDA messages): contact name / topic titles composed
  host-side.
- **Generated stash hints** (STASH channel of MAP_SPOT_DELTA): hint text is
  composed by the treasure code host-side. Could ship the stash section +
  compose peer-side if anyone notices.
- **HOST_GAME_SAVED / chat / player names**: user content, correctly literal
  forever — not localization targets.

## Reference

Full staged plan and rationale: memory
`project_locale_independent_strings.md`; wire classification in the 2026-07-14
investigation (GAME_NEWS ID capture = stage 3 on this branch).
