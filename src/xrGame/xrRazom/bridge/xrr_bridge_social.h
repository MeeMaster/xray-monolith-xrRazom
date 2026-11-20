#pragma once

// Social: info portions, goodwill and relations, NPC use and talk / trade locks,
// map marks and spots, news and translations.

class CGameObject;
class CPhysicsShellHolder;
struct SMapMark;

// Call from TransferInfo's synchronous apply, not from the GE_INFO_TRANSFER replay,
// only when the owner's state really changed. A non-actor owner's change is host-only,
// npcx_ names only.
void xrr_on_info_changed(u16 owner_id, bool is_actor, const char* info_id, bool add);

// Peer: a mirror's npcx_ infos are the host's, so a local write is dropped.
bool xrr_npc_info_write_blocked(u16 id, const char* info_id);

// Only for GetGoodwill's missing from→to entry. Fills `goodwill` rebased so the
// proxy's attitude total equals the actor's. False outside a session.
bool xrr_proxy_goodwill_fallback(u16 from, u16 to, int& goodwill);

// Log-only; pass the value about to be stored.
void xrr_debug_goodwill_write(u16 from, u16 to, int goodwill, const char* src);

// Call AFTER the write: `value` is the stored value from Set, the requested delta
// from Change.
void xrr_on_community_goodwill_written(int community, u16 to, int value, bool is_delta);

// Held across ChangeCommunityGoodwill's inner Set, so that Set does not report
// itself as an absolute write.
struct XrrCommunityGoodwillChangeScope
{
    XrrCommunityGoodwillChangeScope();
    ~XrrCommunityGoodwillChangeScope();
    XrrCommunityGoodwillChangeScope(const XrrCommunityGoodwillChangeScope&) = delete;
    XrrCommunityGoodwillChangeScope& operator=(const XrrCommunityGoodwillChangeScope&) = delete;
};

// Community-goodwill writes toward the actor inside this scope are the acting
// player's own and are not shared with the other players. Nests.
struct XrrOwnGoodwillScope
{
    XrrOwnGoodwillScope();
    ~XrrOwnGoodwillScope();
    XrrOwnGoodwillScope(const XrrOwnGoodwillScope&) = delete;
    XrrOwnGoodwillScope& operator=(const XrrOwnGoodwillScope&) = delete;
};

// Pass the value about to be stored.
void xrr_on_community_relation_set(int from, int to, int goodwill);

// Call after the swap is applied.
void xrr_on_npc_community_change(u16 npc_id, pcstr bare_community);

// True = the grab was relayed to the host; the caller must skip its local capture.
bool xrr_corpse_drag_capture(CPhysicsShellHolder* obj, u16 element);

// Call on any release/use-press; true = a relayed drag was released.
bool xrr_corpse_drag_release();

bool xrr_relay_mirror_npc_use(CGameObject* target);

// Another player is talking/trading with this NPC.
bool xrr_npc_is_busy(u16 npc_id);

// For the interaction HINT only, never the F-press: the host's NPC_LOCK decides that.
bool xrr_npc_talk_allowed(u16 npc_id);

// CUsableScriptObject::use, before the use callback: the F-press and Lua obj:use(actor)
// both pass there, and ui_inventory opens a box or corpse from that callback.
void xrr_on_object_use(CGameObject* target, CGameObject* who_use);

// After the talk window's "Dialog" GUI registers. A peer holding an NPC lock asks
// the host for that NPC's quest list.
void xrr_on_talk_dialog_opened();
void xrr_on_talk_dialog_closed(u16 npc_id);

// NPC talk/trade lock

enum XrrTalkResult { XRR_TALK_PROCEED, XRR_TALK_BLOCKED, XRR_TALK_REQUEST_SENT };

// REQUEST_SENT = defer the dialog; BLOCKED = a request is already pending.
XrrTalkResult xrr_talk_peer_request(u16 npc_id);

// True = block the dialog.
bool xrr_talk_host_is_locked(u16 npc_id);

void xrr_talk_host_lock(u16 npc_id);

void xrr_talk_release_pending();

// While armed, IsTalking() reports true: the host is running a peer's dialog.
void xrr_set_peer_dialog_active(bool on);
bool xrr_peer_dialog_active();

// Map marks (CMapMarkManager). A session peer forwards its edits to the host and
// changes nothing locally (true = forwarded); a session host broadcasts what it applied.
bool xrr_map_mark_forward(const SMapMark& mark, bool remove);
void xrr_on_map_mark_applied(const SMapMark& mark, bool removed);

// Call before/after the wrapper touches CMapManager.
void xrr_on_lua_spot_added(u16 id, pcstr spot_type, pcstr hint, bool serializable);
void xrr_on_lua_spot_removed(u16 id, pcstr spot_type);
// After the hint is set, and only on a spot that exists.
void xrr_on_lua_spot_hint_changed(u16 id, pcstr spot_type, pcstr hint);

void xrr_queue_game_news(const char* caption, const char* text,
                         const char* texture_name,
                         int delay, int show_time, int type);

// Call on every successful lookup.
void xrr_note_translation(const shared_str& str_id, const shared_str& value);

// raw_key is a string id or a "first:lname" pair.
void xrr_note_name_translation(const char* raw_key, const char* translated);
