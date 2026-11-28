#pragma once

// Creatures: mirror monster and stalker bodies, monster abilities and their wire codes,
// targeting, telekinesis, and NPC death, sound, items and script animations.

class CObject;
class CGameObject;
class CEntityAlive;
class CCustomMonster;
class CControlAnimationBase;
class CBaseMonster;
class CAI_Stalker;
class CMonsterEnemyMemory;
struct SHit;

// An avatar during a Bar-arena monster fight's walk-in.
bool xrr_arena_walkin_ignores(u16 id);

// grenade_id is the host's m_fake_missile id (the flying CGrenade), which peers adopt.
void xrr_send_grenade_throw(u32 thrower_id, u32 grenade_id, pcstr section);

// For a mirror NPC or mirror corpse; the caller then returns without its own hit body.
void xrr_on_mirror_hit(CGameObject* victim, const SHit& hit);

// CControlAnimationBase::SetTurnAnimation for a monster mirror: plays the host's turn.
void xrr_mirror_turn_animation(CControlAnimationBase* control, CBaseMonster* monster);

// CBaseMonster::UpdateCL, live mirror: XFORM back onto NET_Last's heading, then the capsule.
void xrr_mirror_monster_resnap(CBaseMonster* monster);

// Live stalker mirror, from CAI_Stalker::UpdateCL: once before inherited::UpdateCL (gait
// stop, rotation flag) and once after it (wire angles, aim target, XFORM onto NET_Last).
void xrr_mirror_stalker_update_cl(CAI_Stalker* stalker, bool after_inherited);

// nullptr when no proxy is in range or no session.
CEntityAlive* xrr_find_nearest_proxy(const Fvector& pos, float max_dist);

// The local actor or, on the host, any avatar sees obj now. In solo: the actor's own sight.
bool xrr_any_player_sees(const CGameObject* obj);

// CMonsterEnemyMemory::update: each live avatar under the actor's feel/sight rule.
void xrr_add_avatar_enemies(CMonsterEnemyMemory* memory, CBaseMonster* monster, float feel_enemy_max_distance);

// For an ability that targets "the player": current_enemy if it is a standing player that
// qualifies, else the nearest qualifying standing player, else a downed one, else null.
// The candidates are the local actor and, on the host, the live avatars.
const CEntityAlive* xrr_pick_player_target(const CEntityAlive* current_enemy, const Fvector& from,
                                           bool (*qualifies)(const CEntityAlive*, void*), void* ctx);

// Peer: for a mirror destroyed locally without a host round-trip (psy-dog phantoms).
void xrr_mirror_forget(u16 id);

// Host: for a GE_DESTROY outside the alife-release seam (objects with no CSE).
void xrr_send_entity_released(u16 host_id);

// Call after a successful GE_OWNERSHIP_TAKE / GE_TRADE_BUY.
void xrr_on_npc_item_added(u16 npc_id, u16 item_id);

// killer may be null.
void xrr_on_entity_die(CGameObject* victim, CGameObject* killer);

// Host only, after the CCustomMonster setter changed the flag.
void xrr_on_npc_invulnerable_set(CCustomMonster* mon);

// Crows are CEntity, not CEntityAlive, so they need their own seam.
void xrr_on_crow_die(CGameObject* crow);

// Call after the sound name is resolved and the bone position computed.
void xrr_on_npc_sound_play(pcstr sound_name, float x, float y, float z, u16 object_id,
                           u32 synchro_mask, pcstr bone_name);

// Carried in the AI_FLAGS `slot` byte, which monsters do not use. One at a time.
// Values are wire codes: never renumber.
enum MonsterAbility : u8
{
    MA_NONE               = 0x00,
    MA_BURER_SHIELD       = 0x01,
    MA_BURER_GRAVI_PREP   = 0x02,
    MA_BURER_GRAVI_FIRE   = 0x03,
    // PSY_0..3 are consecutive: controller_psy_hit.cpp writes PSY_0 + stage.
    MA_CONTROLLER_PSY_0   = 0x04,  // prepare
    MA_CONTROLLER_PSY_1   = 0x05,  // start (death_glide_start)
    MA_CONTROLLER_PSY_2   = 0x06,  // pull (hit)
    MA_CONTROLLER_PSY_3   = 0x07,  // end (death_glide_end)
    // Direct SetCurAnim(eAnimThreaten) growl/howl, not the CControlThreaten com.
    MA_THREATEN_ANIM      = 0x08,
    MA_BLOODSUCKER_VAMPIRE = 0x09,
    MA_BURER_ANTIAIM      = 0x0A,
    MA_BURER_TELE         = 0x10,  // burer telekinesis active (hold phase)
    MA_POLTER_TELE        = 0x11,  // poltergeist telekinesis active
    MA_ATTACK_ON_RUN_L    = 0x12,  // attack-on-run swing leftward
    MA_ATTACK_ON_RUN_R    = 0x13,  // attack-on-run swing rightward
};

// MONSTER_ABILITY_EFFECT wire codes: one-shot FX, unlike the sticky MonsterAbility.
// Never renumber.
enum MonsterEffectType : u8
{
    ME_GRAVI_HIT        = 0x01,   // param1=impulse, dir
    ME_PSY_START        = 0x02,
    ME_PSY_END          = 0x03,
    ME_VAMPIRE_START    = 0x04,
    ME_VAMPIRE_END      = 0x05,
    ME_GRAVI_PREPARE     = 0x08,
    ME_GRAVI_PREPARE_END = 0x09,
    ME_STOMP_HIT         = 0x0A,  // param1=hit value
    ME_POLTER_FLAME      = 0x0B,
    ME_POLTER_DEATH      = 0x0C,
    ME_POLTER_DETECT     = 0x0D,  // param1=0..1
    ME_CONTROL_HIT       = 0x0E,  // controller melee psy-shock
    ME_CONTROL_POWER_HIT = 0x0F,  // param1=stamina_hit
    ME_GRAVI_WAVE        = 0x10,  // broadcast to every peer, whoever the target is
    ME_STOMP_FX          = 0x11,  // broadcast; sound, grass and dust only
    ME_ANTI_AIM_HIT      = 0x12,  // the mirror's anti-aim effector + callback on the local actor
};

// To the peer owning proxy_host_id; source_host_id is the monster.
void xrr_send_monster_ability_effect(u32 proxy_host_id,
                                     u32 source_host_id,
                                     u8  effect_type,
                                     float param1,
                                     float dir_x, float dir_y, float dir_z);

// Visual only, to every peer.
void xrr_broadcast_monster_ability_effect(u32 source_host_id,
                                          u8  effect_type,
                                          float param1,
                                          float dir_x, float dir_y, float dir_z);

// target_id is u16(-1) when the monster has no enemy.
void xrr_on_pseudogiant_stomp(u16 gigant_id, const Fvector& pos,
                              float kick_damage, float dist_max, u16 target_id);

// Host only. Each BEGIN comes from its com's activate(), before anything there can end it,
// so the END the same com raises later always follows it in NPC_EDGE_BATCH.
// entry_cur / entry_prev: the EStateAnimJump pair start_jump begins from.
void xrr_send_monster_jump_begin(u16 host_id, u8 entry_cur, u8 entry_prev);
// Host only; from CControlJump::grounding.
void xrr_send_monster_jump_ground(u16 host_id);

// Host only; from CControlJump::stop, which every termination path passes,
// including those that never ground.
void xrr_send_monster_jump_end(u16 host_id);

// flags: bit0 right side, bit1 eStopAtOnce, bit2 eRotateOnce.
void xrr_send_monster_rotation_jump_begin(u16 host_id, u8 flags);
void xrr_send_monster_rotation_jump_end(u16 host_id);

void xrr_send_monster_psy_hit_begin(u16 host_id);
// Call from CControllerPsyHit::deactivate: natural end and every early exit.
void xrr_send_monster_psy_hit_end(u16 host_id);

void xrr_send_monster_threaten_begin(u16 host_id);
void xrr_send_monster_threaten_end(u16 host_id);

// Host only. BEGIN after a confirmed ta_activate, with the chosen
// anim_triple_death variant; END from both ta_pointbreak sites.
void xrr_send_zombie_fake_death_begin(u16 host_id, u8 triple_idx);
void xrr_send_zombie_fake_death_end(u16 host_id);

void xrr_tele_on_activate  (u16 monster_id, u16 object_id, u8 monster_type, float target_height);
void xrr_tele_on_fire_t    (u16 monster_id, u16 object_id,
                             float tx, float ty, float tz, float fire_time);
void xrr_tele_on_deactivate(u16 monster_id);

// Bypasses the mirror-anim guard in clear_override_animation, which ability
// overrides rely on: call only when no ability override is active.
void xrr_force_clear_override_animation(CBaseMonster* bm);

// After a CAttachableItem::enable that flipped enabled(): the attach state as it now stands.
void xrr_on_npc_item_attach(u16 owner_id, u16 item_id);

// flags: 0x01 = add-to-queue (vs play_cycle), 0x02 = hand_usage/mix_in,
// 0x04 = use_movement_controller; 0xFF is the clear-all sentinel.
void xrr_send_npc_script_anim(u16 npc_id, pcstr anim, u8 flags);
void xrr_send_npc_script_anim_clear(u16 npc_id);

// XRR_AIM_TARGET_SELF maps to Actor(), XRR_PARENT_HOST_ACTOR to the host's avatar;
// nullptr when nothing wears the id.
CObject* xrr_resolve_aim_target(u16 host_id);
