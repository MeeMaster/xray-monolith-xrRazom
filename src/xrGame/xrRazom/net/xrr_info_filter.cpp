#include "stdafx.h"
#include "xrr_info_filter.h"

namespace xrr::infofilter
{
namespace
{
    // ── xrRazom's own policy ─────────────────────────────────────────────────
    // Every entry is per-machine state. Two failure modes recur and are worth
    // stating once for the whole table rather than per name:
    //
    //   - churn: a name each machine re-derives from its OWN actor (distance,
    //     sleep, a UI window) echoes host<->peer, and every arrival rebuilds
    //     the other player's open talk window (dialog refresh hangs off
    //     OnReceiveInfo/OnDisableInfo), eating in-flight option clicks;
    //   - phantom state: a latch that gates host-only bookkeeping, copied onto
    //     a machine that never ran the bookkeeping, steers vanilla scripts into
    //     nil-state derefs or mis-gates their re-fire guard.
    //
    // Names are matched exactly; the ui_ prefix rule below is separate.
    const char* const kLocalInfoPortions[] =
    {
        // ── Actor-menu window flags ──────────────────────────────────────────
        // actor_menu.script fires this family on every actor-menu mode change.
        // Same semantics as the engine's ui_ namespace but without the prefix,
        // so they need explicit names. Replicated, they force-close the other
        // player's trade/mechanic/container window and leak phantom state into
        // actor_menu.inventory_opened().
        //
        // One name per window, not two: the close edge is disable_info of the
        // SAME name (*_wnd_opened gives it, *_wnd_closed disables it), and
        // is_local() gates the disable path too. There is no *_wnd_closed info
        // portion to list. The engine's ui_ family does split the edges
        // (ui_pda / ui_pda_hide, ui_talk_show / ui_talk_hide) — the prefix rule
        // below covers both without naming either.
        "inventory_wnd_open",
        "trade_wnd_open",
        "upgrade_wnd_open",
        "body_search_wnd_open",
        "dialog_wnd_open",

        // ── Sleep / physical state ───────────────────────────────────────────
        // actor_is_sleeping echoed at ~30 events/s during coordinated sleep,
        // each side's wake-clear stomping the other's sleep-set. sim_squad_scripted
        // and _g_patches gate on these, so phantom copies corrupt the other machine.
        "actor_is_sleeping",
        "sleep_active",
        "tutorial_sleep",
        // Forced-sleep bookkeeping: actor_status_thirst/sleep pulse give+disable
        // every update tick while the player sits at critical depletion.
        "force_slp",
        "force_slp2",
        // Per-actor anabiotic immunity — replicated it makes the OTHER player
        // immune too (see xrr_patch_weather).
        "anabiotic_in_process",

        // ── Re-derived from each machine's own actor position ────────────────
        // tasks_anomaly_scanner recomputes this ~1x/s from its own actor
        // distance; synced, the two machines fight over it.
        "jup_b32_scanner_can_place",
        // Noah's forget-the-actor reset — oscillated on the wire and churned
        // open dialogs. Armed by an own-actor distance condlist
        // (zat_b18_noah.ltx on_actor_dist_ge_nvis) and cleared inline by the
        // condlist that reads it (zat_b18_noah_door.ltx), so each machine
        // pulses give+disable off its own actor: never durable state.
        "zat_b18_reset_memory",

        // ── Per-machine one-shot latches ─────────────────────────────────────
        // Achievement pacing, new-game fade, ironman save state, local
        // difficulty-slider markers, autosave guard.
        "tourist_achievement_delay",
        "new_game_into_the_world",
        "ironman_flag_off",
        "ironman_flag_died",
        "diff_gameplay_flag_change",
        "diff_economy_flag_change",
        "jup_a10_avtosave",
        // Per-character new-game bookkeeping. The peer's inventory is
        // host-restored, so xrr_patch_client suppresses new_game_equippment and
        // sets this itself; off the wire so neither machine mis-gates the
        // other's new-game damage.
        "start_equippment_handled",

        // ── Barrier defense (tasks_defense) ──────────────────────────────────
        // Both are genuinely per-machine: the assault latch is armed by the
        // host's own proximity evaluation, and the announce roll is host-owned
        // with the peer's actor_on_first_update NOP'd. They are also coupled to
        // host-only mdata state, so leaking them through the join bulk walks
        // vanilla into a nil-state deref on the peer (tasks_defense MDATA fatal).
        //
        // barrier_defense_*_finished is deliberately NOT here: it is the "fight
        // is over, go see Lukash" signal and gating Lukash's outro dialog
        // (<has_info> in dialogs_military.xml) is its whole job. Blocked, the
        // peer could never hand the task in — see install_barrier_completion_share
        // in xrr_patch_task_guards.
        "barrier_defense_zombie_first_spawn",
        "barrier_defense_zombie_announced",
        "barrier_defense_monolith_first_spawn",
        "barrier_defense_monolith_announced",

        // ── Cordon intro ─────────────────────────────────────────────────────
        // Transient scene flag the trader intro scheme gives and clears rapidly;
        // synced it echoed ~10x/s and broke clicks and scrolling mid-dialog.
        "esc_skip_angry",

        // ── Door-state toggles ───────────────────────────────────────────────
        // Each is derived from its ph_door's LOCAL logic state: on_use gives it,
        // an on_game_timer auto-close removes it (xr_logic re-executes elapsed
        // condlist actions every tick). Door states diverge across machines, so
        // synced copies fight at logic rate — jup_b41_inner_door_open ran at
        // ~75 events/s with the talk window open. Read only by their own scheme
        // files; each machine re-derives its copy from its own door.
        "jup_b41_inner_door_open",
        "jup_b41_outer_door_open",
        "yan_smart_terrain_6_4_inner_door_open",
        "yan_smart_terrain_6_4_outer_door_open",
        "pri_a16_base_main_door_open",
        "pri_a16_base_second_door_open",
        "pri_a16_down_door_open",
        "pri_a16_upper_door_open",

        // ── Sidorovich greet/farewell VO latches ─────────────────────────────
        // esc_2_12_stalker_trader.ltx arms and clears these from own-actor
        // distance (on_actor_dist_le/ge_nvis, re-evaluated every tick) — same
        // class as zat_b18_reset_memory. Two actors at different distances hold
        // opposite values permanently, and Sidorovich is a dialog hub.
        "esc_trader_hello_played",
        "esc_trader_bye_played",
        "esc_trader_hello_search_played",
        "esc_trader_bye_search_played",
        "esc_player_sleeps",

        // ── GAMMA mod flags ──────────────────────────────────────────────────
        // Cypret's SafeSpawn: given in on_level_changing, cleared in the next
        // actor_on_first_update — "my actor just transitioned", never the other
        // player's. Synced, the join snapshot re-gives it under the peer's clear.
        "safespawn_active_on_transition",
    };

    // Extension entries registered through block(). Separate from the table
    // above so the built-in policy stays a compile-time constant.
    xr_vector<xr_string>& extras()
    {
        static xr_vector<xr_string> s_extras;
        return s_extras;
    }
}

bool is_local(pcstr name)
{
    if (!name || !*name) return false;

    // The engine's whole ui_ namespace is transient window state (ui_pda,
    // ui_talk*, ui_inventory*, ui_trade*, ui_car_body*, ... fired via
    // InventoryUtilities::SendInfoToActor). Vanilla reserves the prefix —
    // see configs/gameplay/info_portions.xml — so match it wholesale.
    if (name[0] == 'u' && name[1] == 'i' && name[2] == '_') return true;

    for (const char* n : kLocalInfoPortions)
        if (0 == xr_strcmp(n, name)) return true;

    for (const auto& n : extras())
        if (n == name) return true;

    return false;
}

void block(pcstr name)
{
    if (!name || !*name) return;
    // Callers register from on_game_start, which re-fires on every load in the
    // same process — dedup so the list doesn't grow unboundedly.
    if (is_local(name)) return;
    extras().emplace_back(name);
}
}
