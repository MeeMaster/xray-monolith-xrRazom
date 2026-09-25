#include "stdafx.h"
#include "xrr_peer_db.h"
#include "../net/xrr_net_rpc.h"  // AiStateMask
#include "../sync/xrr_peer_pstor.h"  // XRR_PEER_PSTOR_* caps
#include "../sync/xrr_peer_mdata.h"  // the m_data cap + the pre-v14 blob split
#include "../sync/xrr_possession.h"  // xrr_section_is_anim_prop
#include <cctype>

// The single case fold for m_db keys: every read and every write goes through
// it, so a key can never be built by one rule and looked up by another. That
// failure mode is silent — a lookup misses an entry ensure() then duplicates.
xr_string XrrPeerDb::to_lower(pcstr s)
{
    xr_string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

PeerPlayerData* XrrPeerDb::find(pcstr nickname)
{
    if (!nickname || !nickname[0]) return nullptr;
    auto it = m_db.find(to_lower(nickname));
    return it != m_db.end() ? &it->second : nullptr;
}

const PeerPlayerData* XrrPeerDb::find(pcstr nickname) const
{
    if (!nickname || !nickname[0]) return nullptr;
    auto it = m_db.find(to_lower(nickname));
    return it != m_db.end() ? &it->second : nullptr;
}

bool XrrPeerDb::has(pcstr nickname) const
{
    if (!nickname || !nickname[0]) return false;
    return m_db.count(to_lower(nickname)) > 0;
}

PeerPlayerData& XrrPeerDb::ensure(pcstr nickname, u64 netid)
{
    xr_string key = to_lower(nickname);
    auto it = m_db.find(key);
    if (it != m_db.end())
    {
        it->second.netid     = netid;
        it->second.connected = true;
        return it->second;
    }
    PeerPlayerData pd;
    pd.nickname  = nickname;
    pd.netid     = netid;
    pd.connected = true;
    auto res = m_db.emplace(key, std::move(pd));
    return res.first->second;
}

void XrrPeerDb::mark_disconnected(pcstr nickname, u64 game_time_ms)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    pd->connected     = false;
    pd->proxy_host_id = 0;
    // 0 means the clock was unavailable (no alife simulator yet), not "never
    // seen" — keep the previous stamp rather than sorting this peer oldest.
    if (game_time_ms)
        pd->last_seen = game_time_ms;
}

bool XrrPeerDb::rename(pcstr old_nickname, pcstr new_nickname)
{
    if (!old_nickname || !old_nickname[0] || !new_nickname || !new_nickname[0])
        return false;

    const xr_string old_key = to_lower(old_nickname);
    const xr_string new_key = to_lower(new_nickname);

    auto it = m_db.find(old_key);
    if (it == m_db.end()) return false;

    if (old_key == new_key)  // case-only: key unchanged, refresh display casing
    {
        it->second.nickname = new_nickname;
        return true;
    }

    if (m_db.count(new_key) > 0) return false;  // caller validates; never clobber

    auto node  = m_db.extract(it);  // moves the payload, no copy
    node.key() = new_key;
    auto res   = m_db.insert(std::move(node));
    res.position->second.nickname = new_nickname;
    return true;
}

// ── Write-through ────────────────────────────────────────────────────────────

void XrrPeerDb::capture_player_state(pcstr nickname, u16 mask,
                                     const Fvector& pos, float yaw, float aim_yaw,
                                     float health, float radiation)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;

    if (mask & AI_POS)    pd->last_pos   = pos;
    if (mask & AI_YAW)    pd->last_yaw   = yaw;
    if (mask & AI_AIM)    pd->last_aim_yaw = aim_yaw;
    if (mask & AI_HEALTH) pd->health     = health;
    if (mask & PLAYER_RADIATION) pd->radiation = radiation;
}

// A worn slot's placement, by item id: whatever else is marked into that slot
// goes to the ruck and the named item takes it. By id rather than section so
// two alike suits are told apart — by section, a swap between them marked both
// worn. An empty slot (0xFFFF) changes nothing, as an empty section never did:
// the join seed is sent before the peer's inventory is restored, when its slots
// are bare, and the ITEM_INTENT slot/place mutates already record unequips. An
// item the sidecar does not hold yet is left to the ITEM_INTENT that adds it.
static void patch_worn_slot(std::unordered_map<u32, PeerInventoryItem>& inv,
                            u16 item_id, u8 target_slot)
{
    if (item_id == u16(-1)) return;
    auto found = inv.find(item_id);
    if (found == inv.end()) return;
    for (auto& kv : inv)
    {
        auto& it = kv.second;
        if (it.place == 1 && it.slot == target_slot && kv.first != item_id)
        { it.place = 3; it.slot = 0xFF; }
    }
    found->second.place = 1;
    found->second.slot  = target_slot;
}

void XrrPeerDb::capture_player_equipped(pcstr nickname,
                                        pcstr visual, pcstr armor, pcstr helmet,
                                        pcstr detector, pcstr torch, pcstr weapon,
                                        u8 slot, u8 addon, s8 fire_mode, u8 gl_mode,
                                        u32 money, u16 outfit_item_id, u16 helmet_item_id)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;

    // [0]-guards throughout: an empty string on the wire means "sender couldn't
    // resolve the field", never "unequipped" — applying it marked the worn item
    // rucked and blanked the section, corrupting the sidecar (the torch-toggle
    // outfit-wipe bug). Unequips are tracked by ITEM_INTENT slot/place mutates.
    if (visual && visual[0])  pd->visual         = visual;

    if (armor && armor[0])   pd->armor_section  = armor;
    if (helmet && helmet[0]) pd->helmet_section = helmet;
    patch_worn_slot(pd->inventory, outfit_item_id, 7  /*OUTFIT_SLOT*/);
    patch_worn_slot(pd->inventory, helmet_item_id, 12 /*HELMET_SLOT*/);
    // detector/torch carry POSE state, not placement: the detector field is
    // whichever of detector/binoculars/PDA is in hand (empty when holstered),
    // torch is a constant proxy section. Patching placement from them marked
    // still-slotted items rucked (and PDAs/binocs as slot 9) in the sidecar,
    // so a host save load returned them to the peer's ruck. Placement is owned
    // solely by the ITEM_INTENT slot/place mutates.
    if (detector && detector[0]) pd->detector_section = detector;
    if (torch && torch[0])       pd->torch_section    = torch;
    if (weapon && weapon[0])  pd->weapon_section  = weapon;

    pd->active_slot = slot;
    pd->addon_state = addon;
    pd->fire_mode   = fire_mode;
    pd->gl_mode     = gl_mode;
    pd->money       = money;
    Msg("[xrRazom][PeerDb] capture_equipped nick=%s armor=%s(%u) helmet=%s(%u) weapon=%s slot=%u money=%u",
        nickname, armor ? armor : "", outfit_item_id, helmet ? helmet : "", helmet_item_id,
        weapon ? weapon : "", slot, money);
}

// ── Quickslots ───────────────────────────────────────────────────────────────

void XrrPeerDb::capture_quickslots(pcstr nickname, const xr_string slots[4])
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    for (int i = 0; i < 4; ++i)
        pd->quick_slots[i] = slots[i];
}

// ── Inventory ────────────────────────────────────────────────────────────────

void XrrPeerDb::store_inventory(pcstr nickname, u32 money,
                                const xr_vector<PeerInventoryItem>& items)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    pd->inventory.clear();
    pd->inventory.reserve(items.size());
    for (const auto& it : items)
    {
        // A use-animation prop is only real for the length of the animation that
        // spawned it. Persisting one restores a phantom on every later join.
        if (xrr_section_is_anim_prop(it.section.c_str())) continue;
        pd->inventory[it.peer_item_id] = it;
    }
    pd->money = money;
    Msg("[xrRazom][PeerDb] store_inventory nick=%s items=%u stored=%u money=%u",
        nickname, (u32)items.size(), (u32)pd->inventory.size(), money);
}

// ── Delta API (used by the ITEM_INTENT handler) ─────────────────────────────

void XrrPeerDb::on_item_add(pcstr nickname, u32 peer_item_id,
                            const PeerInventoryItem& item)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    if (xrr_section_is_anim_prop(item.section.c_str())) return;
    PeerInventoryItem stored = item;
    stored.peer_item_id = peer_item_id;
    pd->inventory[peer_item_id] = std::move(stored);
}

void XrrPeerDb::on_item_remove(pcstr nickname, u32 peer_item_id)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    pd->inventory.erase(peer_item_id);
}

void XrrPeerDb::on_item_mutate(pcstr nickname, u32 peer_item_id,
                               u16 field_mask, const PeerInventoryItem& diff)
{
    PeerPlayerData* pd = find(nickname);
    if (!pd) return;
    auto it = pd->inventory.find(peer_item_id);
    if (it == pd->inventory.end()) return;  // caller (handler) decides drift recovery
    auto& dst = it->second;
    if (field_mask & INV_F_CONDITION)      dst.condition      = diff.condition;
    if (field_mask & INV_F_COUNT)          dst.count          = diff.count;
    if (field_mask & INV_F_AMMO_ELAPSED)   dst.ammo_elapsed   = diff.ammo_elapsed;
    if (field_mask & INV_F_AMMO_TYPE)      dst.ammo_type      = diff.ammo_type;
    if (field_mask & INV_F_GL_GRENADES)    dst.gl_grenades    = diff.gl_grenades;
    if (field_mask & INV_F_ADDON_STATE)    dst.addon_state    = diff.addon_state;
    if (field_mask & INV_F_SLOT)           dst.slot           = diff.slot;
    if (field_mask & INV_F_PLACE)          dst.place          = diff.place;
    if (field_mask & INV_F_REMAINING_USES) dst.remaining_uses = diff.remaining_uses;
    if (field_mask & INV_F_UPGRADES)       dst.upgrades       = diff.upgrades;
    if (field_mask & INV_F_SE_DATA)        dst.se_data_blob   = diff.se_data_blob;
}

// ── Lifecycle ────────────────────────────────────────────────────────────────

void XrrPeerDb::clear()
{
    m_db.clear();
}

// ── Persistence (Phase 2) ────────────────────────────────────────────────────

static const u32 XRR_PEERS_MAGIC   = 0x52525058;
// Every field added since v9 is appended to the end of the per-peer record (marked
// vN at save/load), so an older record reads as a strict prefix and keeps defaults
// for the missing tail. Anything older than v9 is refused.
// v14 is the one exception: it REPLACES v12's mdata tail field (`u32 len + blob`)
// with a per-key map plus the u64 game time of its newest store, so the load
// branches on the version there instead of reading a prefix — a v12/v13 blob splits
// into the map, its assembly-time stamp dropped and the time left unknown.
static const u32 XRR_PEERS_VERSION        = 14;
static const u32 XRR_PEERS_VERSION_MIN    = 9;   // oldest load()-migratable sidecar
static const char XRR_PEERS_EXT[]  = ".xrr_peers";

bool XrrPeerDb::has_any_character() const
{
    for (const auto& kv : m_db)
        if (kv.second.has_character) return true;
    return false;
}

void XrrPeerDb::save(pcstr save_name) const
{
    if (!save_name || !save_name[0]) return;

    string_path sidecar;
    strconcat(sizeof(sidecar), sidecar, save_name, XRR_PEERS_EXT);

    string_path full_path;
    FS.update_path(full_path, "$game_saves$", sidecar);

    if (!has_any_character())
    {
        // No peers with characters — remove stale sidecar so a future
        // start_host() won't resurrect peer data from a previous session.
        if (FS.exist(full_path))
            FS.file_delete(full_path);
        return;
    }

    IWriter* w = FS.w_open(full_path);
    if (!w)
    {
        Msg("! [xrRazom][PeerDb] Failed to open '%s' for writing", full_path);
        return;
    }

    u32 count = 0;
    for (const auto& kv : m_db)
        if (kv.second.has_character) ++count;

    w->w_u32(XRR_PEERS_MAGIC);
    w->w_u32(XRR_PEERS_VERSION);
    w->w_u32(count);

    for (const auto& kv : m_db)
    {
        const PeerPlayerData& pd = kv.second;
        if (!pd.has_character) continue;

        w->w_stringZ(pd.nickname.c_str());
        w->w_u64(pd.netid);
        w->w_stringZ(pd.faction.c_str());
        w->w_stringZ(pd.visual.c_str());
        w->w_stringZ(pd.armor_section.c_str());
        w->w_stringZ(pd.helmet_section.c_str());
        w->w_stringZ(pd.detector_section.c_str());
        w->w_stringZ(pd.torch_section.c_str());
        w->w_stringZ(pd.weapon_section.c_str());
        w->w_u8(pd.active_slot);
        w->w_u8(pd.addon_state);
        w->w_s8(pd.fire_mode);
        w->w_u8(pd.gl_mode);
        w->w_stringZ(pd.last_level.c_str());
        w->w_fvector3(pd.last_pos);
        w->w_float(pd.last_yaw);
        w->w_float(pd.last_aim_yaw);
        // Floored above zero HERE and nowhere else. The live value is 0 for a
        // peer that died and stays 0 on purpose — that is what makes a rejoin
        // come back dead instead of resurrecting. But a save must remain
        // loadable: bake 0 into the sidecar and load_last_save restores a dead
        // peer, who dies, who loads the same save. The escape from death cannot
        // itself be the trap.
        w->w_float(_max(pd.health, 0.01f));
        w->w_float(pd.radiation);
        w->w_u32(pd.money);
        for (int i = 0; i < 4; ++i)
            w->w_stringZ(pd.quick_slots[i].c_str());
        w->w_u8(1);

        w->w_u16(static_cast<u16>(pd.inventory.size()));
        for (const auto& kv : pd.inventory)
        {
            const PeerInventoryItem& item = kv.second;
            w->w_u32(item.peer_item_id);     // v4: stable key
            w->w_stringZ(item.section.c_str());
            w->w_u16(item.count);
            w->w_float(item.condition);
            w->w_u16(item.ammo_elapsed);
            w->w_u8(item.ammo_type);         // v6: loaded ammo index
            w->w_u8(item.addon_state);
            w->w_u8(item.slot);
            w->w_u8(item.place);
            w->w_u8(item.remaining_uses);    // v4: CEatableItem uses
            w->w_u8(item.upgrades.size() < 255 ? static_cast<u8>(item.upgrades.size()) : u8(255));
            for (const auto& upg : item.upgrades)
                w->w_stringZ(upg.c_str());
            // v5: opaque per-item se_object blob (parts/PDA-info/…)
            w->w_u8(item.se_data_blob.empty() ? u8(0) : u8(1));
            if (!item.se_data_blob.empty())
            {
                w->w_u16(static_cast<u16>(item.se_data_blob.size()));
                w->w(item.se_data_blob.data(), static_cast<u32>(item.se_data_blob.size()));
            }
            // v8: underbarrel GL packed byte (type<<6 | count) — appended last so a
            // v7 reader stops cleanly before it.
            w->w_u8(item.gl_grenades);
        }

        // v3: reputation, rank, relation snapshot
        w->w_s32(pd.reputation);
        w->w_s32(pd.rank);
        // Persist POSITIVE (quest-earned) community goodwill only — the proxy's
        // per-actor overlay is never negative (enemy hostility comes from
        // community_to_community, not this overlay). This is the universal write
        // guard: it also covers peers not connected at save time, whose
        // relation_community came straight from load() and was never re-snapshotted.
        u16 comm_count = 0;
        for (const auto& cg : pd.relation_community)
            if (cg.goodwill > 0) ++comm_count;
        w->w_u16(comm_count);
        for (const auto& cg : pd.relation_community)
        {
            if (cg.goodwill <= 0) continue;
            w->w_u8(cg.community_index);
            w->w_s32(cg.goodwill);
        }
        u16 pers_count = static_cast<u16>(pd.relation_personal.size());
        w->w_u16(pers_count);
        for (const auto& pe : pd.relation_personal)
        {
            w->w_u16(pe.npc_id);
            w->w_s32(pe.goodwill);
        }

        // v7: PDA game_statistics counts blob (opaque, peer-authored).
        w->w_stringZ(pd.stats_blob.c_str());

        // v8: survival-condition blob (satiety/thirst/sleep, opaque, peer-authored).
        w->w_stringZ(pd.condition_blob.c_str());

        // v10: active disguise (bare community, empty = none). NEVER folded into
        // `faction` above — that stays the true one.
        w->w_stringZ(pd.disguise_faction.c_str());

        // v11: peer vars (opaque key→value, PEER_VAR).
        w->w_u16(static_cast<u16>(pd.vars.size()));
        for (const auto& var : pd.vars)
        {
            w->w_stringZ(var.first.c_str());
            w->w_stringZ(var.second.c_str());
        }

        // v12: actor-pstor bucket (opaque PSTOR bytes).
        w->w_u16(static_cast<u16>(pd.pstor.size()));
        for (const auto& kv : pd.pstor)
        {
            w->w_stringZ(kv.first.c_str());
            w->w_u16(static_cast<u16>(kv.second.size()));
            if (!kv.second.empty())
                w->w(kv.second.data(), static_cast<u32>(kv.second.size()));
        }
        // v14: the m_data bucket, keyed exactly like the pstor one above, then
        // the game time of its newest store.
        w->w_u16(static_cast<u16>(pd.mdata.size()));
        for (const auto& kv : pd.mdata)
        {
            w->w_stringZ(kv.first.c_str());
            w->w_u16(static_cast<u16>(kv.second.size()));
            if (!kv.second.empty())
                w->w(kv.second.data(), static_cast<u32>(kv.second.size()));
        }
        w->w_u64(pd.mdata_at);

        // v13: host game time the peer was last connected.
        w->w_u64(pd.last_seen);
    }

    FS.w_close(w);
    Msg("[xrRazom][PeerDb] Saved %u peers to '%s'", count, full_path);
}

// The pre-v14 blob was written under no per-key cap, so a record split out of
// one can hold an entry the v14 loader refuses — and that refusal abandons the
// rest of the file. Drop it here instead, once, at the migration.
static void trim_migrated_mdata(XrrPstorByteMap& map, pcstr nickname)
{
    u32 kept = 0, surplus = 0;
    for (auto it = map.begin(); it != map.end(); )
    {
        if (it->second.size() > XRR_PEER_MDATA_VALUE_MAX || it->first.size() > XRR_PEER_PSTOR_KEY_MAX)
        {
            Msg("! [xrRazom][PeerDb] peer '%s' migration dropped key '%s' (%u B value, %u B key — over cap)",
                nickname, it->first.c_str(), static_cast<u32>(it->second.size()),
                static_cast<u32>(it->first.size()));
            it = map.erase(it);
            continue;
        }
        if (kept == XRR_PEER_PSTOR_COUNT_MAX)
        {
            it = map.erase(it);
            ++surplus;
            continue;
        }
        ++kept;
        ++it;
    }
    if (surplus)
        Msg("! [xrRazom][PeerDb] peer '%s' migration dropped %u key(s) over the %u-entry cap",
            nickname, surplus, XRR_PEER_PSTOR_COUNT_MAX);
}

void XrrPeerDb::load(pcstr save_name)
{
    if (!save_name || !save_name[0]) return;

    string_path sidecar;
    strconcat(sizeof(sidecar), sidecar, save_name, XRR_PEERS_EXT);

    string_path full_path;
    FS.update_path(full_path, "$game_saves$", sidecar);

    if (!FS.exist(full_path))
        return;

    IReader* r = FS.r_open(full_path);
    if (!r) return;

    if (r->elapsed() < 12)
    {
        Msg("! [xrRazom][PeerDb] '%s' too small (%d bytes), skipping", full_path, r->length());
        FS.r_close(r);
        return;
    }

    u32 magic = r->r_u32();
    if (magic != XRR_PEERS_MAGIC)
    {
        Msg("! [xrRazom][PeerDb] '%s' bad magic 0x%08X, skipping", full_path, magic);
        FS.r_close(r);
        return;
    }

    u32 version = r->r_u32();
    if (version < XRR_PEERS_VERSION_MIN || version > XRR_PEERS_VERSION)
    {
        Msg("! [xrRazom][PeerDb] '%s' version %u outside [%u..%u], skipping",
            full_path, version, XRR_PEERS_VERSION_MIN, XRR_PEERS_VERSION);
        FS.r_close(r);
        return;
    }
    if (version != XRR_PEERS_VERSION)
        Msg("[xrRazom][PeerDb] '%s' version %u — migrating to %u on next save",
            full_path, version, XRR_PEERS_VERSION);

    u32 count = r->r_u32();
    if (count > 256)
    {
        Msg("! [xrRazom][PeerDb] '%s' peer_count=%u exceeds limit, skipping", full_path, count);
        FS.r_close(r);
        return;
    }

    u32 dropped_anim_props = 0;

    for (u32 i = 0; i < count; ++i)
    {
        if (r->eof())
        {
            Msg("! [xrRazom][PeerDb] '%s' truncated at peer %u/%u", full_path, i, count);
            break;
        }

        PeerPlayerData pd;

        r->r_stringZ(pd.nickname);
        pd.netid = r->r_u64();
        r->r_stringZ(pd.faction);
        r->r_stringZ(pd.visual);
        r->r_stringZ(pd.armor_section);
        r->r_stringZ(pd.helmet_section);
        r->r_stringZ(pd.detector_section);
        r->r_stringZ(pd.torch_section);
        r->r_stringZ(pd.weapon_section);
        pd.active_slot = r->r_u8();
        pd.addon_state = r->r_u8();
        pd.fire_mode   = r->r_s8();
        pd.gl_mode     = r->r_u8();
        r->r_stringZ(pd.last_level);
        r->r_fvector3(pd.last_pos);
        pd.last_yaw     = r->r_float();
        pd.last_aim_yaw = r->r_float();
        pd.health       = r->r_float();
        pd.radiation    = r->r_float();
        pd.money        = r->r_u32();
        for (int q = 0; q < 4; ++q)
            r->r_stringZ(pd.quick_slots[q]);
        pd.has_character = r->r_u8() != 0;
        pd.connected     = false;
        pd.proxy_host_id = 0;

        u16 inv_count = r->r_u16();
        pd.inventory.reserve(inv_count);
        for (u16 j = 0; j < inv_count; ++j)
        {
            PeerInventoryItem item;
            item.peer_item_id = r->r_u32();  // v4
            r->r_stringZ(item.section);
            item.count          = r->r_u16();
            item.condition      = r->r_float();
            item.ammo_elapsed   = r->r_u16();
            item.ammo_type      = r->r_u8();  // v6: loaded ammo index
            item.addon_state    = r->r_u8();
            item.slot           = r->r_u8();
            item.place          = r->r_u8();
            item.remaining_uses = r->r_u8();  // v4
            u8 upg_count = r->r_u8();
            for (u8 ui = 0; ui < upg_count; ++ui)
            {
                xr_string upg;
                r->r_stringZ(upg);
                item.upgrades.push_back(std::move(upg));
            }
            // v5: opaque per-item se_object blob
            if (r->r_u8())
            {
                u16 se_len = r->r_u16();
                item.se_data_blob.resize(se_len);
                if (se_len)
                    r->r(item.se_data_blob.data(), se_len);
            }
            item.gl_grenades = r->r_u8();
            // Read in full, THEN decide: the stream has no per-item length, so a
            // skipped record would desync every field after it.
            //
            // Sidecars written before the anim-prop rule carry one record per prop
            // that was still in an avatar when the session ended mid-animation,
            // and every later join re-materialised it into the new avatar. Drop
            // them here; the next save writes the file without them.
            if (xrr_section_is_anim_prop(item.section.c_str()))
            {
                ++dropped_anim_props;
                continue;
            }
            u32 key = item.peer_item_id;
            pd.inventory[key] = std::move(item);
        }

        // v3: reputation, rank, relation snapshot
        pd.reputation = r->r_s32();
        pd.rank       = r->r_s32();
        u16 comm_count = r->r_u16();
        pd.relation_community.reserve(comm_count);
        for (u16 ci = 0; ci < comm_count; ++ci)
        {
            PeerCommunityGoodwill cg;
            cg.community_index = r->r_u8();
            cg.goodwill        = r->r_s32();
            pd.relation_community.push_back(cg);
        }

        // Negatives in a legacy sidecar are inert: xrr_restore_proxy_relations skips them
        // (never applied to the live proxy) and save() persists only >0, so a corrupted
        // save heals on its next write. The proxy's per-actor overlay is never negative
        // (enemy hostility is community_to_community's job); see save()/restore.
        u16 pers_count = r->r_u16();
        pd.relation_personal.reserve(pers_count);
        for (u16 pi = 0; pi < pers_count; ++pi)
        {
            PeerRelationEntry pe;
            pe.npc_id   = r->r_u16();
            pe.goodwill = r->r_s32();
            pd.relation_personal.push_back(pe);
        }

        // v7: PDA game_statistics counts blob (opaque, peer-authored).
        r->r_stringZ(pd.stats_blob);

        r->r_stringZ(pd.condition_blob);  // survival-condition blob

        // v10: active disguise (bare community, empty = none). A v9 record ends
        // here — disguise_faction stays default-empty (not disguised).
        if (version >= 10)
            r->r_stringZ(pd.disguise_faction);

        // v11: peer vars. A v9/v10 record ends here — the map stays empty.
        if (version >= 11)
        {
            u16 var_count = r->r_u16();
            for (u16 vi = 0; vi < var_count; ++vi)
            {
                xr_string k, v;
                r->r_stringZ(k);
                r->r_stringZ(v);
                pd.vars[k] = std::move(v);
            }
        }

        // v12: actor-pstor bucket + the m_data bucket (a single blob until v14).
        // Older records end here. save() only ever writes capped data, so an
        // over-cap length here means the file is corrupt/hand-edited — same caps
        // as the wire path (xrr_pstor_store_delta_entries), stop parsing rather
        // than trust it.
        if (version >= 12)
        {
            u16 pstor_count = r->r_u16();
            if (pstor_count > XRR_PEER_PSTOR_COUNT_MAX)
            {
                Msg("! [xrRazom][PeerDb] '%s' pstor_count=%u exceeds cap, skipping rest",
                    full_path, pstor_count);
                FS.r_close(r);
                return;
            }
            for (u16 pi = 0; pi < pstor_count; ++pi)
            {
                xr_string k;
                r->r_stringZ(k);
                if (k.size() > XRR_PEER_PSTOR_KEY_MAX)
                {
                    Msg("! [xrRazom][PeerDb] '%s' pstor key %u B exceeds cap, skipping rest",
                        full_path, static_cast<u32>(k.size()));
                    FS.r_close(r);
                    return;
                }
                u16 len = r->r_u16();
                if (len > XRR_PEER_PSTOR_VALUE_MAX)
                {
                    Msg("! [xrRazom][PeerDb] '%s' pstor value %u B exceeds cap, skipping rest",
                        full_path, len);
                    FS.r_close(r);
                    return;
                }
                xr_vector<u8> bytes(len);
                if (len)
                    r->r(bytes.data(), len);
                pd.pstor[std::move(k)] = std::move(bytes);
            }
            if (version >= 14)
            {
                u16 mdata_count = r->r_u16();
                if (mdata_count > XRR_PEER_PSTOR_COUNT_MAX)
                {
                    Msg("! [xrRazom][PeerDb] '%s' mdata_count=%u exceeds cap, skipping rest",
                        full_path, mdata_count);
                    FS.r_close(r);
                    return;
                }
                for (u16 mi = 0; mi < mdata_count; ++mi)
                {
                    xr_string k;
                    r->r_stringZ(k);
                    u16 len = r->r_u16();
                    if (k.size() > XRR_PEER_PSTOR_KEY_MAX || len > XRR_PEER_MDATA_VALUE_MAX)
                    {
                        Msg("! [xrRazom][PeerDb] '%s' mdata entry over cap (key %u B, value %u B), "
                            "skipping rest", full_path, static_cast<u32>(k.size()), len);
                        FS.r_close(r);
                        return;
                    }
                    xr_vector<u8> bytes(len);
                    if (len)
                        r->r(bytes.data(), len);
                    pd.mdata[std::move(k)] = std::move(bytes);
                }
                pd.mdata_at = r->r_u64();
            }
            else
            {
                // The v12/v13 single blob: the same concatenation WORLD_CREATE
                // still ships, so the split that feeds the peer's cache reads it
                // too. Its stamp is assembly-time and dies with the blob.
                u32 mdata_len = r->r_u32();
                if (mdata_len > XRR_PEER_PSTOR_TOTAL_MAX)
                {
                    Msg("! [xrRazom][PeerDb] '%s' mdata_len=%u exceeds cap, skipping rest",
                        full_path, mdata_len);
                    FS.r_close(r);
                    return;
                }
                xr_vector<u8> blob(mdata_len);
                if (mdata_len)
                {
                    r->r(blob.data(), mdata_len);
                    if (xrr_peer_mdata_split_blob(blob, pd.mdata))
                        trim_migrated_mdata(pd.mdata, pd.nickname.c_str());
                    else
                    {
                        pd.mdata.clear();
                        Msg("! [xrRazom][PeerDb] '%s' pre-v14 mdata blob did not split — peer '%s' "
                            "starts with none", full_path, pd.nickname.c_str());
                    }
                }
            }
        }

        // v13: last_seen. Older records end here — 0 sorts them oldest.
        if (version >= 13)
            pd.last_seen = r->r_u64();

        xr_string key = to_lower(pd.nickname.c_str());
        m_db[key] = std::move(pd);
    }

    FS.r_close(r);
    Msg("[xrRazom][PeerDb] Loaded %u peers from '%s'", static_cast<u32>(m_db.size()), full_path);
    if (dropped_anim_props)
        Msg("[xrRazom][PeerDb] dropped %u use-animation prop record(s) on load — "
            "stale phantoms, gone from the next save", dropped_anim_props);
}
