#pragma once
#include "ai_monster_space.h"

class IKinematicsAnimated;
class CWeapon;
class CMissile;
struct MotionID;

struct XrrDeviceTorso
{
    enum EType  { eNone, eDetector, ePDA, eBinoculars };
    enum EPhase { eDrawing, eActive, eHolstering };

    EType  type         = eNone;
    EPhase phase        = eActive;
    u32    phase_end_ms = 0;

    bool is_active() const { return type != eNone; }

    void     activate  (EType t, IKinematicsAnimated* KA);
    void     deactivate(IKinematicsAnimated* KA);
    void     reset     () { type = eNone; phase = eActive; phase_end_ms = 0; }

    MotionID select(
        IKinematicsAnimated*              KA,
        MonsterSpace::EBodyState          body,
        MonsterSpace::EMovementType       move,
        MonsterSpace::EMentalState        mental,
        const CWeapon*                    weapon,
        const CMissile*                   missile,
        bool                              zoomed,
        u32                               anim_slot);

private:
    MotionID resolve_detector   (IKinematicsAnimated* KA, pcstr action, int variant, u32 anim_slot, bool crouched = false, bool cr_strict = false) const;
    MotionID select_active      (IKinematicsAnimated* KA,
                                 MonsterSpace::EBodyState body, MonsterSpace::EMovementType move,
                                 MonsterSpace::EMentalState mental,
                                 const CWeapon* weapon, const CMissile* missile,
                                 bool zoomed, u32 anim_slot) const;
};
