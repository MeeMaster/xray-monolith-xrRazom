#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_handshake.h"
#include "xrr_net_manager.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_buf.h"
#include "xrr_transport.h"  // forwards SteamNetworkingSockets() to active transport
#include <cstring>   // memcpy — raw spawn-header decode (world fingerprint)

// Protocol version. Bump on any wire-format change so a stale peer install
// refuses the handshake cleanly instead of mis-parsing.
//   1: pre-snapshot baseline
//   2: XrrItemSnapshot unifies CONTAINER_*, TRADER_*, ALIFE_NPC_INVENTORY
//   3: JOIN_INTERACTABLES carries xr_logic section name for doors (was bool)
//   4: HELLO carries u32 config fingerprint (mod-mismatch hard reject)
//   5: ALIFE_ONLINE_BULK/ENTITY_ONLINE carry sync-uid; ENTITY_RELEASED host_id+uid
//   6: ALIFE_NPC_STATE_BULK/NPC_SHOTS keyed by sync-uid; STALKER_PLANNER_EDGE u16→u32 uid
//   7: SCRIPT_ANIM/MONSTER_ABILITY keyed by sync-uid; MONSTER_CONTROL_EDGE u16→u32 uid
//   8: WEAPON_CHANGE/NPC_INVENTORY/GRENADE(thrower) keyed by sync-uid; TELE_GRAB monster u16→u32
//   9: NPC_DIED carries host_id+uid (uid drives the recycle-safe client lookup)
//  10: PEER_NPC_KILLED/PEER_NPC_HIT/NPC_HIT_PEER keyed by sync-uid (PEER_NPC_HIT u16→u32)
//  11: peer-autonomous mirror offline — host sends nothing on a-life offline (peer's
//      engine manages mirror online/offline by distance; NPC mirrors spawn unpinned);
//      ENTITY_RELEASED now fires only on a TRUE release() (new CALifeSimulatorBase
//      ::release seam) — corpse cleanup / scripted despawn no longer leak a mirror
//  12: loaded ammo type synced — XrrItemSnapshot/PLAYER_INVENTORY/LOAD_LEVEL gain a
//      per-item ammo_type byte; INV_ITEM_OP adds INV_F_AMMO_TYPE (reload mutate combines
//      AMMO_ELAPSED|AMMO_TYPE)
//  13: WORLD_ITEM_REMOVE / WORLD_OBJECT_REMOVE carry the section fingerprint —
//      peer releases only a section-matched local SE (id-pool collision can no
//      longer destroy an unrelated entity; stale mappings detected and dropped)
//  14: shared PDA encyclopedia — new ENCYCLOPEDIA_UNLOCKED delta +
//      JOIN_ENCYCLOPEDIA bulk (craft recipe/manual notes + articles)
//  15: QUEST_ACCEPT now carries the peer-chosen fetch item (sec + count) so the
//      host adopts it (on_init=setup_fetch_task tasks: lttz_ll_medical_supplies)
//  16: per-item underbarrel-GL byte (gl_grenades) added to PLAYER_INVENTORY /
//      INV_ITEM_OP / LOAD_LEVEL; new PEER_CONDITION (0x89) survival-condition blob
//  17: new ENTITY_OFFLINE (0x8A) — host-authoritative mirror drop on a-life offline
//  18: new PEER_DISGUISE (0x8B) — peer disguise community → host applies to proxy
//  19: RELATION_SYNC gains a trailing per-NPC personal-goodwill section (npc→proxy,
//      applied peer-side as mirror→actor) so mirror crosshair colour matches the host
//  20: new PEER_DISGUISE_INPUT (0x8C) + DISGUISE_EXPOSE (0x8D) — host-authoritative
//      disguise suspicion/exposure against the peer's proxy (disguise co-op v2)
//  21: new DISGUISE_SUSPICION (0x8E) — host → peer suspicion meter feed for the
//      peer's vanilla disguise bar
//  22: new DISGUISE_MIRROR (0x8F) — host → peers, apply a player's disguise community
//      onto other clients' local copies (multi-peer / host-own-disguise cosmetics)
//  23: EMISSION / EMISSION_SYNC_WITH gained trailing inited_time anchor
//      {Y:u16, M,D,h,mi,s:u8} so a mid-surge joiner resumes at the host's exact
//      surge phase (set surge on a specific time) instead of a fresh full surge
//  24: LOAD_LEVEL gained a trailing authoritative-replace byte (after faction).
//      Set only by on_host_save_load — the peer then drops live items the loaded
//      save's bundle doesn't contain, fixing cross-game gear contamination.
//  25: new PEER_FACTION_CHANGE (0x90) — peer → host permanent true-faction change
//      (vanilla set_actor_true_community) → persisted PeerPlayerData::faction + live
//      proxy/other-peer apply; distinct from the runtime-only PEER_DISGUISE swap.
//  26: new HOST_FACTION_SET (0x91) — host → peer command for the DRX faction-change
//      task (drx_sl_change_factions): the host-delegated cf-task's on_complete ran on
//      the host actor; host now suppresses its own change and commands the owning peer.
//  27: new RF_BIND (0x92) — host → peers RF-receiver (item_radio) frequency tables, so
//      the same stash/quest target reads the same frequency on host and peer instead of
//      each machine rolling its own RNG.
//  28: QUEST_FETCH_UPDATE (0x2B) retired — the peer no longer pushes a fetch-item
//      histogram; the host reads party fetch counts directly from peer_db (which
//      already mirrors every peer's full inventory) via XrrAlife():PartyItemCount().
//      Slot 0x2B left reserved.
//  29: new PARTY_ITEM_CONSUME (0x95) — host → peer host-authoritative fetch turn-in
//      removal: when the host completes a <tid>_fetch task, it consumes its own
//      share (vanilla) then instructs each peer to remove exactly its slice of the
//      remainder (computed from peer_db), fixing peer-held fetch items surviving a
//      host turn-in without over-removing a peer's spare copy of a non-unique item.
//  30: Wave-2 chunking + beep identity — CONTAINER_CONTENTS chunked (wire_kind bit
//      0x08 = final chunk; corpse money rides the final chunk only);
//      TRADER_STOCK_RESP chunked (new flags byte after money, bit0 = final chunk);
//      join bulks (TASK/ENTITIES/INTERACTABLES/INFO_PORTIONS/ACTOR_PSTOR/
//      ARTIFACT_PATHS/TORRID_ZONES/STASH_SPOTS/MAP_SPOTS/ANOMALY_ZONES_SYNC)
//      emitted as multiple self-contained [count][entries] chunks;
//      DETECTOR_BEEP payload gains u64 sender_netid (correct proxy with 2+ peers)
//      + host fan-out so peers hear each other's detectors.
//  31: new CORPSE_POSE (0x96) — host-authoritative awake-only ragdoll pose stream
//      so NPC corpses rest in the same place on every machine and react to
//      pushes/shots/grenades; PEER_NPC_HIT gains a dead-target branch (shove the
//      host corpse ragdoll instead of applying damage) for peer bullet reactions.
//  32: new CORPSE_DRAG (0x97) — peer → host corpse-drag relay: the peer's PHCapture
//      grab/release of a mirror corpse makes the host proxy PHCapture/PHRelease the
//      authoritative ragdoll, which drags as the proxy follows and streams back.
//  33: [string_table] skipped in config fingerprint — the section holds the
//      per-install display language + font_prefix (localization.ltx), not addon
//      content, so an English host and a Russian peer no longer hash differently
//      and hard-reject each other as a spurious mod mismatch.
//  34: new SQUAD_REGISTRY (0x98) / JOIN_SQUAD_REGISTRY (0x99) — host-authoritative
//      squad registry sync (UPSERT/MOVE/REMOVE deltas + chunked join snapshot) so
//      peers see every same-level squad's PDA mark with fresh off-bubble positions;
//      replaces the retired faction-spot pipeline (JOIN_FACTION_SPOTS + MAP_SPOT_DELTA
//      FACTION_* handlers dropped, codes reserved).
//  35: SQUAD_REGISTRY / JOIN_SQUAD_REGISTRY UPSERT entry gains a trailing u8 flags
//      byte (bit0 = registered_with_warfare) so peers render warfare-registered
//      squads with the campaign-map rules (whole-map / fog-of-war, no PDA gate,
//      per-peer warfare options) instead of the normal same-level PDA display.
//  36: NPC_LOCK_RESULT grant gains a trailing NPC pstor snapshot (u16 count +
//      key/value entries) so peer-side dialog preconditions (wounded_state,
//      victim_surrender, mod save_var flags) match the host before the talk
//      window builds its phrase list.
//  37: new WPN_STATE_EDGE (0x9A) — one reliable, ordered CWeapon::SwitchState edge
//      for the player's held weapon (reload / GL-toggle / bore) replaces the
//      per-tick AI_WEAPON_STATE reload delta on PLAYER_STATE and the per-equip
//      gl_mode absolute on PLAYER_EQUIPPED; both retire into join-seed absolutes
//      (send_full now sets AI_WEAPON_STATE, gl_mode stays in the equip snapshot).
//  38: WPN_STATE_EDGE additionally carries the held grenade/bolt's eThrowStart /
//      eThrow edges (sub_state = XRR_WSE_SUB_MISSILE sentinel, CMissile::SwitchState
//      relay) so the avatar's throw wind-up + swing start when the sender's do;
//      the FLAG_RELOAD missile-eReady repurpose retires from PLAYER_STATE. Also
//      fixes the GL toggle: eSwitch now relays from the SwitchMode() success
//      branch (not SwitchState's raced idle sample) with the ammo_type byte
//      repurposed as the post-flip gl_mode absolute. Wire shape unchanged, but a
//      37 install would misread a missile edge as a weapon reload (the two state
//      enums collide numerically) and misapply eSwitch toggles — hard-reject.
//  39: ALIFE_NPC_STATE_BULK header gains u32 host_ms (host timeServer() at sample
//      time) between the tick and the entry count. The peer stamps mirror NET
//      deque samples on this sender timeline (windowed-min offset mapping) instead
//      of receive time, removing network jitter / frame quantization from the
//      interpolation timeline; the wire tick doubles as a reorder guard.
//  40: MONSTER_CONTROL_EDGE gains MCE_FAKE_DEATH_BEGIN/END (zombie knockdown
//      fall + stand-up relay). Payload shape unchanged — a 39 install would
//      just log unknown-action, but bump per any-wire-change rule.
//  41: new TRANSITION_PENDING (0x9B) — any↔any accept-time notice that a level
//      transition is pending; every other player fades + input-locks until its
//      own LOAD_LEVEL reload (15s timeout backstop). Empty payload.
//  42: new PLAYER_NAME_CHANGE (0x9C) — mid-session host-validated rename
//      (sub-action u8: REQUEST peer→host / NOTIFY host→all / REJECT host→one).
//  43: WARFARE_TIP semantic change — payload carries the smart's raw name
//      (peer composes/translates the capture message in its own locale)
//      instead of host-resolved display text.
//  44: GAME_NEWS payload change — caption/text travel as string-table parts
//      lists (translation-journal decompile, sync/xrr_news_i18n.h) so each
//      peer rebuilds the notification in its own locale; literal fallback
//      spans keep the old behavior for unmatched content.
//  45: map-spot hints travel as xrr_news_i18n parts instead of flat text:
//      MAP_SPOT_DELTA STASH_ADD + STERRAIN_ADD, JOIN_STASH_SPOTS and
//      JOIN_MAP_SPOTS entries (role entries write an empty parts list). The
//      stash capture also reads the RAW map-location hint (GetHintRaw), so
//      plain string-ID hints keep localizing via the peer's display-time
//      GetHint.
//  46: ALIFE_ENTITY_ONLINE + ALIFE_ONLINE_BULK entries gain f32 body yaw
//      (rotateY convention, after the position triple) so mirrors spawn
//      already facing the host's heading instead of the world default.
//  47: PEER_ANIM flags gain bit 0x10 (play a full-body-authored clip as a
//      torso-only overlay) — consumable smoke now mirrors as the stock
//      stoya_kurit_in2 drag instead of xrr_use_smoke.
//  48: WPN_STATE_EDGE additionally carries the knife's eFire/eFire2 melee
//      swing edges (knife-only sender allowlist in CWeapon::SwitchState);
//      the avatar replays them through its knife's native machine so peer
//      stabs animate in third person (light vs heavy attack clips).
//  49: new DISGUISE_RESTORE (0x92) — host → one peer at proxy (re)spawn:
//      re-apply a persisted disguise onto the recreated actor and ARM the
//      peer's disguise reporter (always sent; empty = not disguised).
//      Inserted at the end of the disguise section, shifting RF_BIND..
//      PLAYER_NAME_CHANGE up by one (0x93..0x9D).
//  50: TRADER_STOCK_RESP chunk header gains the trader's trade cfg path
//      (str, after money) — the peer applies it to its mirror via
//      trade_manager.trade_init before opening the trade UI, so buy-category
//      gates and prices match the host's real trader profile instead of the
//      mirror's trade_generic fallback (no logic on mirrors).
//  51: SHOW_START gains a trailing u8 eco_tier (host's Progression-difficulty
//      economy tier, 1 = easiest) so the peer faction/loadout dialog shows the
//      host session's point budget and item availability instead of tier 1.
//  52: TASK_UPDATE gains a trailing pstor value (same typed encoding as
//      JOIN_ACTOR_PSTOR) — the host's actor-pstor entry keyed by task_id,
//      i.e. the parameters a dynamic task's on_init effect generated (radio
//      frequency, target map, item sections). The peer never runs on_init, so
//      without it the task's title/descr functors render an empty name.
//  53: PLAYER_ITEM_DROP carries the full XrrItemSnapshot (addons/upgrades/
//      ammo/uses; the se blob moves inside the snapshot) instead of bare
//      section+condition, and the host spawns it CSE-baked — a peer-dropped
//      modified weapon no longer reverts to naked on the host (save-load).
//  54: new TASK_ENEMY_SPOT (0x9E) — assault-task "Unknown enemy" red squad
//      spot relayed host → peers (edge + 5 s keepalive, peer-side 15 s TTL).
//  55: CONTAINER_DELTA action 2 (DETACH_ADDON) — peer asks host to detach a
//      weapon addon inside a box/corpse (payload: typ byte + weapon snapshot).
//  56: PDA_STASH_REVEAL (0x59, repurposed from the never-sent PDA_ACTION) —
//      peer read a stash message in a looted NPC PDA; payload is now
//      u32 box id + spot-type + hint strings so the host can assign the
//      authoritative stash content and broadcast the marker.
//  57: new MUTANT_LOOT (0x9F) — host-authoritative mutant-corpse loot
//      (sub-actions REQUEST/STATE/CLOSE/LOOTED; pstor-blob loot tables).
//  58: PEER_ACTOR_HIT gains a u64 target_netid after sender_netid, so the host
//      routes friendly fire to the victim (its own actor or another peer)
//      instead of always absorbing it itself.
//  59: CONTAINER_DELTA gains action 3 (UNLOAD_WEAPON) — peer → host request to
//      unload a weapon inside a box/corpse (was a peer-local ammo dupe).
//  60: shared ID space Wave 1 — CLIENT_READY gains trailing u16 virgin
//      frontier block; new ID_LEASE_GRANT (0xA0) / ID_LEASE_REFILL (0xA1) /
//      STATIC_RELEASED (0xA2).
//  61: Wave 2 (Track B) — single bump for the whole wave, extended across
//      stages (both installs always run the same build mid-wave). Stage 0.5:
//      new STATIC_LIVE_SET (0xA3) join-time dead-statics reconciliation
//      (host live spawn-id bitset; peer releases ghost statics).
//  62: LOAD_LEVEL's authoritative-replace bool becomes XrrLoadKind (u8 enum,
//      same byte, same position): 0 transition / 1 save-load-with-bundle /
//      2 save-load detach. A save load now sends TWO LOAD_LEVELs — detach at
//      once so the peer stops playing a discarded world, bundle when the
//      host's target world exists (its gear ids are minted from that
//      generator). An old reader would take kind=2 for the old `true` and boot
//      twice, so the bump has to reject rather than misparse.
//  63: LOAD_LEVEL carries the peer's ID lease inline — u16 count + count × u16,
//      written right after the XrrLoadKind byte and before the optional gear
//      bundle (count 0 when none, e.g. on a detach). CLIENT_READY no longer
//      grants when that lease exists. The lease HAD to move: measured
//      2026-07-27, an ID_LEASE_GRANT sent 28 ms before the peer's world went
//      live still arrived 463 ms after it, and the peer minted 17 IDs with an
//      empty pool in the gap — into the same block window the host mints its
//      gear bundle and lease from, so 5 of them squatted IDs the host had just
//      handed out. LOAD_LEVEL is the last message that lands before net_start2,
//      where the peer reserves both batches. An old reader would take the lease
//      count for the bundle's money field, so this must reject, not misparse.
//  64: ANOMALY_ZONES_SYNC dyn entries gained a leading u16 host id (before the
//      section string), in both writers — the broadcast and the chunked join
//      bulk. Dynamic anomalies were the last channel matching on position
//      rather than identity, and the only place a peer minted a PERSISTENT
//      world entity from its own generator: that id came out of the lease pool,
//      the host never learned it was consumed, and the next world entry freed
//      the whole lease and re-used the number — so the host's fresh mints
//      landed on ids the peer still had live zones at (5 adopt fallbacks + 179
//      refused lease ids in one measured session). An old reader would take the
//      id's low byte for the section string length, so this must reject.
//  65: HELLO carries a second u32 — the spawn-file (world) fingerprint, right
//      after the config fingerprint. CRC32 over the all.spawn header's version,
//      GUID, graph GUID, spawn-point count and level count, read straight from
//      chunk 0 of the file (the peer sends HELLO from the main menu and has no
//      loaded alife). Closes the last unverified input to the shared id space:
//      pSettings was already fingerprinted, but all.spawn — which BOTH machines
//      build their ~18.7k static world from, and whose per-object ids are never
//      exchanged — was not. Rejects with its own reason token, since a divergent
//      world needs a different remedy than a mod mismatch. An old reader stops
//      before this field and would accept a peer it cannot verify.
//  66: Wave 6 stage 5a — WORLD_ITEM_SPAWN (0x5E) / WORLD_ITEM_REMOVE (0x5F)
//      retired in place, replaced by ITEM_SPAWN / ITEM_MOVE / ITEM_REMOVE
//      (0xA4-0xA6): a pickup is now a parent-change fact (the peer re-parents
//      its live entity through xrr_move_item instead of destroy + re-mint,
//      plan §7.2.1), removal carries its cause (destroy / offline / retire —
//      offline no longer frees the id), and the spawn payload moves to
//      XrrItemSnapshot (the old world encoding dropped remaining_uses and GL
//      state). An old install would drop the new opcodes and keep emitting the
//      retired ones — silent one-way desync, so hard-reject.
//      Stages 5b and 5c ride the SAME 66 — both are additive only (new tail
//      fields on CONTAINER_DELTA / TRADER_DELTA / PLAYER_EQUIPPED, all read
//      length-guarded, plus new opcodes: ITEM_STATE 0xA7). 66 has never left
//      the dev installs, which always run one build, so re-bumping would only
//      cost a rejected handshake between two builds of the same wave.
//  67: Wave 6 stage 5d — the container/trade fact relays are retired.
//      CONTAINER_DELTA loses its host→peer direction (peer → host intent only
//      now; the trailing taker u16 died with the relayed copies) and
//      TRADER_DELTA stops being sent at all. The 5c investigation showed
//      these relays were never redundant: xrr_transfer_item suppressed the
//      ownership seam universally and delegated the fact role to them, so a
//      peer-initiated container/trade move reached observers ONLY through
//      the relay. 5d inverts that: the suppression is sender-scoped, the
//      seam states ITEM_MOVE to all except the intent's sender, and the
//      creation/destroy seams cover the spawn/degrade arms. A pre-67 host
//      would leave a 67 peer deaf to every container move (and vice versa) —
//      silent one-way desync, so hard-reject.
static constexpr u8 XRR_PROTOCOL_VERSION = 67;

// Mod release version (semver-ish display string). Independent of
// XRR_PROTOCOL_VERSION above — this is the human-facing "xrRazom v1.1" tag
// shown in the main-menu/loading-screen brand (string_table.cpp) and sent
// over HELLO as mod_ver (currently informational only; the peer doesn't
// reject on it — proto_ver + config fingerprint already gate compatibility).
static constexpr pcstr XRR_MOD_VERSION = "1.1";

pcstr xrr_mod_version()
{
    return XRR_MOD_VERSION;
}

// CRC32 over the entire merged config (pSettings). Host and peer each compute
// their own; a difference means the two installs run different addon configs,
// which silently desyncs spawns. Computed once — pSettings is immutable after
// engine init. sections() is already sorted deterministically (by section name,
// then by key within a section), so iteration order matches across machines.
// Provenance metadata (filename/depth/insertionIndex) is intentionally excluded.
//
// [string_table] is skipped: it holds the display language + font_prefix (from
// localization.ltx), which the player picks per-install and has nothing to do
// with addon/spawn determinism. The translated text itself lives in
// configs/text/<lang>/*.xml (loaded by CStringTable, not pSettings), so this is
// the only language-varying section in the merged config. Without the skip, an
// English host and a Russian peer would hash differently and hard-reject each
// other as a mod mismatch.
static u32 xrr_local_config_fingerprint()
{
    static bool s_done = false;
    static u32  s_fp   = 0;
    if (s_done)
        return s_fp;

    u32 crc = 0;
    if (pSettings)
    {
        for (const CInifile::Sect& sect : pSettings->sections())
        {
            pcstr sn = sect.Name.c_str();
            if (sn && xr_strcmp(sn, "string_table") == 0)
                continue;
            if (sn)
                crc = crc32(sn, (u32)xr_strlen(sn), crc);
            for (const CInifile::Item& item : sect.Data)
            {
                pcstr k = item.first.c_str();
                pcstr v = item.second.c_str();
                if (k)
                    crc = crc32(k, (u32)xr_strlen(k), crc);
                if (v)
                    crc = crc32(v, (u32)xr_strlen(v), crc);
            }
        }
    }

    s_fp   = crc;
    s_done = true;
    return s_fp;
}

// ── Spawn-file (world) fingerprint ───────────────────────────────────────────
// The config fingerprint above covers merged pSettings; all.spawn is NOT in it,
// and all.spawn is what BOTH machines build their ~18.7k static world from. That
// build is never exchanged — id N means the same object on both only because the
// two files are identical — so a divergent all.spawn is a silent, total identity
// failure: every adopt falls back, the session plays on, and nothing says why
// (measured shape: 1757 fallbacks in one session while everything "worked").
//
// The engine already mints the exact token we need. The spawn header carries a
// GUID generated when all.spawn was compiled, and the engine itself uses it for
// this class of check — CALifeSpawnRegistry::load asserts a save's GUID against
// it ("Saved game doesn't correspond to the spawn"). Hash it together with the
// graph GUID and the counts.
//
// Read from the FILE, never from a loaded registry, so host and peer compute it
// the same way: the peer is at the main menu when it sends HELLO and has no
// alife at all. Only chunk 0 is read (a handful of bytes), then cached.
//
// Fails OPEN: an unreadable spawn file yields 0 and the host skips the check
// with a loud log. This is a detector for a silent failure, not an entitlement
// gate — a path quirk must not make the mod unplayable.
static u32 xrr_local_spawn_fingerprint()
{
    static bool s_done = false;
    static u32  s_fp   = 0;
    if (s_done)
        return s_fp;
    s_done = true;

    // "all" is the spawn name Anomaly always boots with — the menu issues
    // `start server(all/single/alife/new)` — and it is what a save reload
    // resolves to as well.
    string_path file_name;
    if (!FS.exist(file_name, "$game_spawn$", "all", ".spawn"))
    {
        Msg("![xrRazom] spawn fingerprint: all.spawn not found — world check DISABLED");
        return 0;
    }

    IReader* file = FS.r_open(file_name);
    if (!file)
    {
        Msg("![xrRazom] spawn fingerprint: cannot open %s — world check DISABLED", file_name);
        return 0;
    }

    if (IReader* chunk = file->open_chunk(0))
    {
        // Read the header bytes DIRECTLY — deliberately not CALifeSpawnHeader
        // ::load, whose first act is
        //   R_ASSERT2(XRAI_CURRENT_VERSION == m_version, "'game.spawn' version mismatch!")
        // and R_ASSERT is live in release. Borrowing that loader would CTD a
        // peer whose all.spawn came from a different engine version — the exact
        // case this check exists to handle gracefully. Read raw, let the version
        // fall into the hash, and let the mismatch be an ordinary clean reject.
        //
        // Layout (alife_spawn_registry_header.cpp): u32 version, xrGUID guid,
        // xrGUID graph_guid, u32 count, u32 level_count = 44 bytes.
        constexpr u32 HEADER_BYTES = 4 + 16 + 16 + 4 + 4;
        if (chunk->length() >= (int)HEADER_BYTES)
        {
            const u8* p = static_cast<const u8*>(chunk->pointer());
            s_fp = crc32(p, HEADER_BYTES, 0);

            u32 version = 0, count = 0, levels = 0;
            std::memcpy(&version, p,      sizeof(version));
            std::memcpy(&count,   p + 36, sizeof(count));
            std::memcpy(&levels,  p + 40, sizeof(levels));
            Msg("[xrRazom] spawn fingerprint: %08x (version %u, %u spawn points, %u levels)",
                s_fp, version, count, levels);
        }
        else
            Msg("![xrRazom] spawn fingerprint: header chunk is %d bytes, expected >= %u "
                "— world check DISABLED", chunk->length(), HEADER_BYTES);
        chunk->close();
    }
    else
        Msg("![xrRazom] spawn fingerprint: %s has no header chunk — world check DISABLED",
            file_name);

    FS.r_close(file);
    return s_fp;
}

void xrr_send_hello(HSteamNetConnection conn, u64 snetid, pcstr nickname)
{
    XrrWriter w;
    w.w_u8(XRR_PROTOCOL_VERSION);
    w.w_str(XRR_MOD_VERSION);  // mod_version
    w.w_u32(0);             // capabilities (reserved)
    w.w_u64(snetid);
    w.w_str(nickname);
    w.w_u32(xrr_local_config_fingerprint());
    w.w_u32(xrr_local_spawn_fingerprint());
    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::HELLO, w.buf);
}

void xrr_on_hello_received(lua_State* L, HSteamNetConnection conn,
                            const xr_vector<u8>& raw,
                            XrrNetManager& mgr)
{
    if (raw.size() <= 1)
    {
        Msg("[xrRazom] Empty HELLO from peer — closing");
        SteamNetworkingSockets()->CloseConnection(conn, 0, "bad hello", false);
        return;
    }
    XrrReader rd(raw.data() + 1, raw.size() - 1);

    u8         proto_ver = rd.r_u8();
    XrrStrView mod_ver   = rd.r_str();
    u32        caps      = rd.r_u32();
    u64        peer_id   = rd.r_u64();
    XrrStrView nickname  = rd.r_str();
    u32        cfg_hash  = rd.r_u32();
    u32        spawn_hash = rd.r_u32();
    (void)mod_ver; (void)caps;

    if (!rd.good())
    {
        Msg("[xrRazom] Malformed HELLO from peer");
        SteamNetworkingSockets()->CloseConnection(conn, 0, "bad hello", false);
        return;
    }
    // Close reasons are string-table TOKENS, not prose — the reason crosses the
    // wire raw, so the PEER translates it (game.translate_string in the menu
    // display paths). Free-text reasons pass through translate_string unchanged.
    if (proto_ver != XRR_PROTOCOL_VERSION)
    {
        Msg("[xrRazom] HELLO rejected: protocol version mismatch (got %u, want %u)",
            proto_ver, XRR_PROTOCOL_VERSION);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_version_mismatch", false);
        return;
    }
    if (cfg_hash != xrr_local_config_fingerprint())
    {
        Msg("[xrRazom] HELLO rejected: config mismatch (peer=%08x host=%08x)",
            cfg_hash, xrr_local_config_fingerprint());
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_mods_mismatch", false);
        return;
    }
    // Separate reason from the config mismatch on purpose: the remedy differs.
    // A config mismatch means "your mods differ"; this means the two all.spawn
    // files differ, which no addon toggle fixes — it needs the same game build /
    // spawn recompile. Zero on either side = the check is disabled (unreadable
    // spawn file); say so rather than silently letting it pass unmentioned.
    const u32 host_spawn = xrr_local_spawn_fingerprint();
    if (!spawn_hash || !host_spawn)
        Msg("![xrRazom] HELLO: world check SKIPPED (peer=%08x host=%08x — one side could not read all.spawn)",
            spawn_hash, host_spawn);
    else if (spawn_hash != host_spawn)
    {
        Msg("[xrRazom] HELLO rejected: world (all.spawn) mismatch (peer=%08x host=%08x)",
            spawn_hash, host_spawn);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "ui_xrr_world_mismatch", false);
        return;
    }

    XrrPlayerManager& players = *mgr.get_player_manager();
    xr_string nick_str(nickname.ptr, nickname.len);

    // Ignore duplicate HELLO from already-registered peer.
    for (const auto& p : players.peers())
    {
        if (p.netid == peer_id)
        {
            Msg("[xrRazom] HELLO from already-known peer %llu (%s) — ignored", peer_id, nick_str.c_str());
            return;
        }
    }

    // max_players is the peer slot count (the host is not counted), so peers cap at max.
    const int cap = mgr.max_players();
    if (cap > 0 && static_cast<int>(players.peers().size()) >= cap)
    {
        Msg("[xrRazom] HELLO rejected: session full (%d peers, max_players=%d)",
            (int)players.peers().size(), cap);
        SteamNetworkingSockets()->CloseConnection(conn, 0, "session full", false);
        return;
    }

    // Reject if nickname is in use by an active peer.
    for (const auto& p : players.peers())
    {
        if (_stricmp(p.nickname.c_str(), nick_str.c_str()) == 0)
        {
            Msg("[xrRazom] HELLO rejected: nickname '%s' already taken", nick_str.c_str());
            SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
            return;
        }
    }
    if (_stricmp(mgr.get_nickname(), nick_str.c_str()) == 0)
    {
        Msg("[xrRazom] HELLO rejected: nickname '%s' matches host", nick_str.c_str());
        SteamNetworkingSockets()->CloseConnection(conn, 0, "nickname taken", false);
        return;
    }

    players.add_peer(peer_id, conn, nick_str.c_str());
    mgr.peer_db().ensure(nick_str.c_str(), peer_id);
    Msg("[xrRazom] HELLO accepted: peer_id=%llu nick=%s", peer_id, nick_str.c_str());

    if (L)
    {
        xrr_lua_push_u64_str(L, peer_id);   // see xrr_lua_call.h — preserves all 64 bits
        lua_pushlstring(L, nickname.ptr, nickname.len);
        xrr_lua_call_safe(L, "OnPlayerConnected", 2);
    }
}
