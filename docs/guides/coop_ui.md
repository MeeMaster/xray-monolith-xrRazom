# Co-op UI: what players see of each other

This guide describes the co-op layer of the HUD, the PDA map and the menus: the party panel, the
other players' map arrows and colours, ping tags, the connection-health warning, xrRazom's message
boxes, and how text the host composes reaches a peer in the peer's own language. How another player's
body is fed is in [player_sync.md](player_sync.md).

Where files live:
- `core/`, `net/`, `sync/`, `player/` and `ui/` are under `src/xrGame/xrRazom/`.
- A bare engine file (`map_location.cpp`, `string_table.cpp`) is in `src/xrGame/`.
- A `*.script` is in `xrRazom/gamedata/scripts/`; UI XML is in `xrRazom/gamedata/configs/ui/`.

## Contents

- [The party panel](#the-party-panel)
- [Players on the map](#players-on-the-map)
- [Ping tags](#ping-tags)
- [Squad and stash marks](#squad-and-stash-marks)
- [Connection health](#connection-health)
- [Message boxes](#message-boxes)
- [Locked option panels](#locked-option-panels)
- [Text in the reader's language](#text-in-the-readers-language)
- [Decisions that stand](#decisions-that-stand)
- [Known gaps](#known-gaps)

## The party panel

**The party panel clones vanilla's companion slots.** `xrr_peer_hud.script` builds its slots from the
`companion_list:slot` template of the live HUD XML (`utils_xml.get_hud_xml()`). So the panel follows
any HUD mod that restyles the companion column. Our own `ui_xrrazom_hud.xml` holds only the
nameplate. While a session runs, the real companion
column is moved left to make room (`PlaceCompanionList`); `axr_companions` itself is never edited.
- The health bar is vanilla's own: its gradient (`m_bUseGradient`) is on by default.
- The portrait is the outfit's `character_portrait`, then the faction's icon, then
  `ui_inGame2_neutral_0`. The outfit comes from `XrrPlayers():GetPeerOutfitAt`.
- The host's slot carries a leader star. `XrrPlayers():IsPeerHostAt` compares the slot's avatar with
  the host actor's avatar id (`xrr_proxy_host_avatar_host_id`), which is the minted wire id, not 0.
- The nameplate uses a device-independent font (`GetFontSmall()`). The letterica fonts are
  atlas-scaled and drift across resolutions. A long name is cut with an ellipsis.
- The nickname is the cvar `xrr_player_name`, edited as a text input on the Options → xrRazom page
  (`modxml_xrr_options.script`). The input has no length option, so the name is capped where it is
  read.
- A wounded player's portrait and name are tinted red
  ([wounded and rescue](player_sync.md#wounded-and-rescue)).

A new texture descriptor such as `ui_xrr_solid` needs a full game restart: descriptors are parsed once
at launch.

## Players on the map

**Every other player is a heading-rotated chevron.** The spot type is `xrr_player_location`
(`map_spots_xrr.xml`), 20 px on the PDA map and 12 px on the minimap. The C++ that adds it is in
`net/xrr_net_manager.cpp`. The texture is white and the XML tint is orange; at runtime each player's
spot is recoloured to that player's palette colour.

**Each player has a palette colour.** The host assigns every player a palette index and sends the
whole table to everyone on each join (`PLAYER_ROSTER`, `player/xrr_player_roster.cpp`). Index 0 is the
host's. An index stays with its player across a rejoin unless nothing else is free.
`xrr_player_color(netid)` returns the colour, which the map spot, the ping arrow and Lua
(`XrrPlayers():MyColor`) all use.

**A minimap texture given by file path must name its full region.** `CMiniMapSpot::Load` defaults the
region to the spot size, so `<texture>` carries `x`, `y`, `width` and `height` explicitly.

## Ping tags

**A player marks an entity or a spot for everyone.** The key is the `xrr_tag` bind (`kXRR_TAG`,
unbound by default, in the "xrRazom Co-op" group of Options → Controls). It also works on the PDA map:
`CUIPdaWnd::TryMapPing` pings at the cursor. All logic is in `sync/xrr_tag_sync.cpp`; the 3D icons are
drawn by `ui/xrr_tag_render.cpp` from `CHUDManager::RenderUI`, because its quads need the UI render
phase.

1. **Tagger:** `xrr_tag_keypress` takes the crosshair pick (`HUD().GetPick()`), 0.5 to 400 m. A live
   creature that the host can address becomes an entity tag: on the host any creature, on a peer only a
   mirror (its id is the host's). Anything else becomes a spot tag, at a level and a position.
2. **Tagger:** applies the tag locally, then sends `PLAYER_TAG` (`PLACE` or `REMOVE`). The host relays
   a peer's tag to the others.
3. **Every machine:** `apply_place` drops the owner's previous tag and any tag on the same target, then
   adds a map spot, and an arrow in the owner's colour for 8 s so an off-screen ping can be found.

Rules:
- One tag per player, and one per target: the last tagger wins. Tagging your own tag's target again
  takes it down. A spot within 2 m counts as the same target.
- An entity tag is red when it is not a stalker, or a stalker hostile to the tagger; otherwise it is
  yellow.
- The tagger's `tag_duration` setting rides the wire (0 = permanent). Each machine counts it from its
  own receive time, because host and peer clocks are not comparable.
- An entity that does not resolve right now (its mirror not spawned yet, the NPC offline) keeps its
  tag. A resolved entity that is dead drops it.
- A level change drops entity tags, since entity ids do not survive it. A spot tag carries its level
  and stays; on another level it is a map spot only.
- Entity resolution is strict: `net_Find(host_id)` on every machine (ids are shared), with no
  fallback. A fallback by identity would re-anchor a tag on the wrong object.

The icons `ui_xrr_tag_neutral.dds` and `ui_xrr_tag_hostile.dds` are placeholders; real art is a straight
file swap.

## Squad and stash marks

Both are map marks the host owns. Their sync is described in the world guides; two traps matter here.

**Squad marks** come from `SQUAD_REGISTRY`, drawn by the peer itself
([squads](world_sync_creatures.md#squads)). The host remembers, per peer, the scan tick that peer has
seen. At a re-join, `emit_join_bulk` (`sync/xrr_squad_sync.cpp`) catches the peer up:
1. It reads the peer's remembered tick first. The re-joining peer is already ready again, so the scan
   in the next step would advance its tick, and the catch-up would come out empty.
2. It runs `host_scan()`.
3. It sends every upsert, move and remove newer than the remembered tick.

So a level transition keeps the peer's registry and sends only newer changes. A true disconnect erases
the remembered tick and forces a full bulk. Warfare squads are drawn with the viewer's own warfare
display options, which are not synced. Relation checks use the (squad, actor) argument order, because
`community_relation` is directional.

**Stash marks** come from `sync/xrr_pda_stash.cpp` ([beds and stashes](world_sync_objects.md#classes-with-their-own-rules)).
"Already applied" means the spot is on the map: `apply_add` checks
`Level().MapManager().HasMapLocation(spot, anchor)`, not only its own tracking set. The reason:
1. A host save/load on the same level keeps the peer's session, so the tracking set survives.
2. The peer still boots a fresh world, without the old spots.
3. A static box keeps its id in that world, so a tracking-only check would find it "applied" and skip
   the new world's spot.

## Connection health

**Each machine watches its own links and warns its own player.** `net/xrr_net_health.*` polls
`GetConnectionRealTimeStatus` for every connection it owns, about once a second. It is drawn with font
text from `CLevel::OnRender`. Vanilla's `max_ping_warn_*` was not used: Anomaly ships no
`ui\ui_cm_connection_error` texture, so it draws a bare dark quad.
- **Four tiers,** the worse of the ping tier and the connection-quality tier.
- **A stall forces the top tier and "NO RESPONSE".** Outbound, a reliable backlog over 2 KB that does
  not shrink (a shrinking backlog is a bulk being acked). Inbound, under 0.5 packets/s for 5 s, which
  rides out a host's level-transition lull. The inbound trigger matters because a stalled peer's own
  send metrics look healthy.
- **A peer shows tier 3 and up only,** to hide ping wobble the player cannot act on.
- **`show_net_health`** hides the warning only. Detection and the one-shot stall dumps
  (`[xrRazom][nethealth] STALL(…)`) always run.

**Reading a stall dump.** Heavy loss in both directions at a healthy ping, with `unacked_rel=0`, is not
MTU or head-of-line blocking. It points at GNS's congestion window collapsing, for example under router
UDP-flood protection or a CGNAT dropping state. To reproduce a stall, set
GNS `FakePacketLoss_*` to 0.90 (standalone GNS only; the Steam backend ignores it).

## Message boxes

**xrRazom's message boxes live in their own file.** `CUIMessageBox::InitMessageBox` hardcodes one
file name, and the widescreen redirect (`_16` / `_21`) works on whole files. A loose `message_box.xml`
therefore replaces every other mod's copy. So:
- A new xrRazom box is named `msg_box_xrr_*` and goes into `ui_xrrazom_message_box.xml`.
- `xrr_message_box_xml_file` (`ui/xrr_message_box_bridge.cpp`, called from `UIMessageBox.cpp`) sends
  that prefix to our file; every other box loads vanilla `message_box.xml` untouched.
- Generic error boxes keep vanilla `message_box_ok` + `SetText()`, so they wear the player's mod-pack
  style.
- `msg_box_xrr_direct_ip` hides its password row, but its nodes must stay: the C++ init creates all four
  widgets unconditionally.

Deploy prunes scripts but only overlays configs, so an install that still has an old vendored
`message_box*.xml` keeps shadowing other mods until it is removed by hand.

## Locked option panels

**A peer sees host-owned settings locked, through the panel's own control registries.**
`xrr_ui_option_lock.script` disables every control in a locked panel's registries. Vanilla and GAMMA
never fill the checkbox registry `_Check`, so the lock fills `_Check["<path>/<option id>"]` itself, by
shadowing `self.Register` on the dialog during `Register_Check`. Without that, a locked panel's
checkboxes stay clickable. Reuse the same registry for any dependency between option rows, such as
`xrr_rescue_medkit` under `xrr_rescue` ([wounded and rescue](player_sync.md#wounded-and-rescue)).

## Text in the reader's language

**The host sends keys, and each peer translates them.** Players may run different languages: the
config fingerprint skips the `[string_table]` section. Players run the same mod set (the fingerprint
checks the merged configs and script rewrites), so a string id names the same entry on both machines;
only its language differs. So wherever the data allows it, text crosses the wire as ids and is
resolved by the receiver.

**At rest, most text is already a key.**
- An NPC's name is `CSE_ALifeTraderAbstract::m_character_name_str`: a string id, or `first_id:lname_id`
  for a generated name. The senders ship that field, and the peer's mirror spawn runs `TranslateName`
  on it. A player avatar's `_str` is the nickname, which passes through unchanged.
- A map-spot hint that is a plain id translates at display time (`CMapLocation::GetHint`). Captures read
  `CMapLocation::GetHintRaw()`, so an id hint stays an id on the wire.

**Composed text is decompiled into parts** (`sync/xrr_news_i18n.*`). News is translated and composed in
Lua before it reaches the engine, so it cannot be un-translated afterwards. Instead:
1. **Host:** `CStringTable::translate` journals each translation (id → raw template) in a 512-entry
   ring (`xrr_note_translation`), while hosting a session. `TranslateName` fills a second, persistent
   map from translated name to its key (`xrr_note_name_translation`, capped at 8192). It fills at NPC
   load, before any session, so it has no session gate.
2. **Host:** at the send, `XrrNewsI18n::decompile` splits the composed string into parts: a literal; a
   string-table ref with its arguments (`%s` positional, `$key` named) and the host's rendered span; or
   a name key. It runs in the same call stack as the composition, so the journal is fresh.
3. **Host:** a part the journal misses is looked up verbatim in a reverse index of the whole string
   table (`CStringTable::getPData()`), split on glue (colour codes, `\n`, edge spaces). Exact equality
   only. This catches text composed before the journal ran, such as hints loaded from a save.
4. **Peer:** `XrrNewsI18n::rebuild` resolves each ref in its own string table and each name key through
   its own `TranslateName`. Any failure falls back to the host's rendered span, which is exactly the
   old behaviour.

Where it is used: `GAME_NEWS` caption and text; stash and smart-terrain hints in their deltas and join
bulks. Two warfare texts are rebuilt by the peer from raw data instead: the capture tip, which carries
the smart's raw name on the `xrr:warfare_capture_tip` script event (`xrr_patch_warfare.script`), and the
circle hints (`OnWarfareSpotApplied`, fired from `sync/xrr_pda_sterrain.cpp`).

**For a Lua channel that carries composed text,** use `XrrNet():PackI18nText(s)` on the host and
`XrrNet():UnpackI18nText(s)` on the peer (`net/xrr_net_script.cpp`). Pack decompiles and hex-encodes
behind an `XRRI18N1:` prefix; unpack rebuilds in the local language, and passes anything without the
prefix through unchanged. The task-offer preview in `xrr_patch_quests.script` uses it.

**Text that stays in the sender's language,** correctly: chat, nicknames and renames, save names, and
labels a peer typed on a stash it deployed. What a mixed-language peer still sees differently, and how
each gap could close, is in [locale_sync_deferred.md](../designs/session/locale_sync_deferred.md).

## Decisions that stand

These are the project owner's decisions. Do not reverse them unprompted.

- **Tags:** no join-time replay of tags placed before a peer joined; two players tagging one entity at
  the same moment may briefly disagree; a recycled host id can re-anchor a stale tag until it expires.
- **Map arrow:** a GAMMA-specific size (GAMMA's minimap draws the local player as a 64 px chevron, so
  12 px may look small) and a per-faction tint (one spot entry per faction, as Milspec PDA's
  `map_spots_squadmates.xml` does) are both deferred until testers comment on the arrow.

## Known gaps

- **Party panel:** a peer joining mid-session sees faction-fallback portraits for the other peers until
  their next `PLAYER_EQUIPPED`, because armour is not in the join bundle. A too-long name typed in the
  menu is capped where used, but the options field shows it raw until the next edit. The ellipsis cut uses
  a device-independent font on a `correct_ratio`'d element, so it may need tuning at some resolutions.
  A visible player-versus-NPC distinction is proposed, not built
  ([party_hud_player_distinction_options.md](../designs/features/party_hud_player_distinction_options.md)).
- **Squad marks:** the hint is the plain faction name; the rich `get_warfare_info` hint is deferred.
- **Stash marks:** when the host loads an older save on another level where a stash was never given,
  the peer's autosave can still carry its spot. The join bulk reconciles additions, not removals, so the
  mark stays until a rejoin. Untested.
- **Connection health:** no host broadcast of "player X is lagging" to the others.
- **Locale:** news templates translated once into locals at script load, and text transformed after
  translation (upper-casing, substrings), fall back to the host's language.
