#pragma once
#include "ai/stalker/ai_stalker.h"

struct SHit;
class CInventoryItem;

// CProxyStalker — client entity for peer player-proxy NPCs.
// Inherits all CAI_Stalker plumbing; overrides the hot-path virtual methods to
// implement proxy behaviour directly, removing the need for xrr_is_mirror_npc()
// guards inside CAI_Stalker for player proxies.  NPC mirror guards in CAI_Stalker
// remain and are now NPC-mirror-only.
class CProxyStalker : public CAI_Stalker
{
    typedef CAI_Stalker inherited;
public:
    BOOL net_Spawn(CSE_Abstract* DC) override;
    void Hit(SHit* pHDS) override;

    void shedule_Update(u32 DT) override;
    void OnItemTake(CInventoryItem* item) override;
    void OnItemDrop(CInventoryItem* item, bool just_before_destroy) override;
};
