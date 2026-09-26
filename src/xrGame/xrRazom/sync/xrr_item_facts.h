#pragma once
#include "xrr_item_snapshot.h"

// Item facts. The host states what happened to an item entity — ITEM_SPAWN,
// ITEM_MOVE, ITEM_REMOVE, ITEM_STATE — and every peer lands the fact on its own
// copy, which lives at the same id. This header is what both sides read; the
// host's emit side is xrr_item_facts_host.h, the peer's apply side
// xrr_item_facts_peer.h, the join bulk xrr_item_join.h.

struct XrrWriter;
struct XrrReader;
class  CSE_Abstract;
class  CSE_ALifeDynamicObject;
class  CObject;
class  CGameObject;
class  CPhysicsShell;
enum XrrIntentContKind : u8;

// ── Holder classification ───────────────────────────────────────────────────
// What a parent id names, decided the same way on both machines: the live
// object when there is one, the CSE otherwise. The host emits held-item facts
// only for Player / Box / Corpse (a live NPC's inventory is the snapshot
// channel's); the peer accepts any class it can resolve, since a move may
// still name a live NPC.
enum class XrrHolderClass : u8 { None, Player, Box, Corpse, LiveNpc };

struct XrrHolder
{
    XrrHolderClass          cls  { XrrHolderClass::None };
    CGameObject*            live { nullptr };   // online here and not dying
    CSE_ALifeDynamicObject* se   { nullptr };   // the offline holder's only presence

    bool is_container() const
    { return cls == XrrHolderClass::Box || cls == XrrHolderClass::Corpse; }
};
XrrHolder xrr_classify_holder(u16 id);

// The container ITEM_INTENT kind of a live object. Unlike xrr_classify_holder it
// answers Corpse for a dead peer avatar: a dead dummy is lootable like a corpse,
// while the holder classifier answers Player before it looks at liveness.
XrrIntentContKind xrr_container_kind(CObject* obj);

// ── Placement ───────────────────────────────────────────────────────────────
// The placement tail every ITEM_SPAWN / ITEM_MOVE / JOIN_WORLD_ITEMS entry
// carries; only the free-standing arms read it.
struct XrrItemPlacement
{
    Fvector pos   { 0.f, 0.f, 0.f };
    Fvector angle { 0.f, 0.f, 0.f };   // o_Angle — the euler net_Spawn orients from
    bool    fixed { false };           // every physics element Fix()-ed on the host
    u32     lvid  { 0 };
    u16     gvid  { 0 };

    void write(XrrWriter& w) const;
    void read(XrrReader& rd);          // the caller checks rd.good()
};

// ── Snapshot capture ────────────────────────────────────────────────────────
// Prefers the live object (richer: remaining_uses, canonical GL magazines); the
// CSE fallback serves the online hook, which fires before the object registers
// in Level().Objects. with_se_data as XrrItemSnapshot::from_item.
XrrItemSnapshot xrr_item_snapshot_of_se(CSE_Abstract* se, bool with_se_data = true);

// ── Physics shell ───────────────────────────────────────────────────────────
// Null while the item is held, and until CPhysicItem::net_Spawn has built it —
// which is after the net_Spawn seam fires. The peer's pin and the host's
// `fixed` read both go through here.
CPhysicsShell* xrr_item_shell(CGameObject* go);

// ── Deferred-fact queues ────────────────────────────────────────────────────
// One shape for every queue on either side: an entry waits at least one frame
// past the seam that queued it, is re-asked each tick, and is dropped loudly
// once its frame deadline passes. `apply(entry, last)` returns true when the
// entry is consumed; `last` is set on the deadline frame so an arm that must
// act before giving up can. A queue consumed from elsewhere (the pin set) uses
// an apply that never says yes, so the drain only expires it.
struct XrrDeferred
{
    u16 id;
    u32 queued;     // Device.dwFrame
    u32 deadline;   // Device.dwFrame
};

template <class T, class Apply>
void xrr_drain_deferred(xr_vector<T>& q, const char* what, Apply apply)
{
    const u32 now = Device.dwFrame;
    auto w = q.begin();
    for (auto r = q.begin(); r != q.end(); ++r)
    {
        const bool last = now >= r->deadline;
        if (now > r->queued)
        {
            if (apply(*r, last)) continue;
            if (last)
            {
                Msg("![xrRazom] %s: id=%u dropped after %u frames",
                    what, u32(r->id), now - r->queued);
                continue;
            }
        }
        if (w != r) *w = std::move(*r);
        ++w;
    }
    q.erase(w, q.end());
}

// Routine verdicts are capped, never silent.
inline bool xrr_log_budget(u32& lines, u32 cap = 20) { return lines++ < cap; }

// ── Lifecycle ───────────────────────────────────────────────────────────────
// The one clear site: session end and level transition alike drop every queue
// and ledger on both sides. Releases nothing — every path here ends in
// net_Stop/Unload destroying the entities, and a release by hand first would
// land on ids the player may still be holding.
void xrr_item_facts_clear(const char* reason);
