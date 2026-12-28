////////////////////////////////////////////////////////////////////////////
//	Module 		: instance_record_script.h
//	Description : Script access to an item's instance record, the first slice of the
//	              W13 script API (WEAPON_ENGINE_PLAN.md 14, change 2h)
//	              Include after pch_script.h (needs luabind).
////////////////////////////////////////////////////////////////////////////

#pragma once

class CScriptGameObject;
class CSE_ALifeInventoryItem;
class CSE_ALifeDynamicObject;
class CSE_InstanceRecord;
class CInventoryItem;

namespace instance_record_script
{
	// Methods of game_object (an online item). Edits go through the game-side copy, which
	// sends the record to the server (4.3).
	LPCSTR go_instance_section(CScriptGameObject* self);
	LPCSTR go_get_override(CScriptGameObject* self, LPCSTR key);
	bool go_set_override(CScriptGameObject* self, LPCSTR key, const ::luabind::object& value);
	// 3c: set_override(key, value, reload); reload = false stores a state value
	bool go_set_override_reload(CScriptGameObject* self, LPCSTR key, const ::luabind::object& value, bool reload);
	bool go_clear_override(CScriptGameObject* self, LPCSTR key);
	bool go_is_state_override(CScriptGameObject* self, LPCSTR key);
	::luabind::object go_get_overrides(lua_State* L, CScriptGameObject* self);
	::luabind::object go_get_overrides_filter(lua_State* L, CScriptGameObject* self, LPCSTR filter);
	::luabind::object go_record_counters(lua_State* L, CScriptGameObject* self);
	::luabind::object go_get_parts(lua_State* L, CScriptGameObject* self);
	u16 go_add_part(CScriptGameObject* self, u16 parent, LPCSTR mount, LPCSTR section);
	u16 go_add_part_pos(CScriptGameObject* self, u16 parent, LPCSTR mount, LPCSTR section, float pos);
	u32 go_remove_part(CScriptGameObject* self, u16 id);
	u32 go_record_size(CScriptGameObject* self);
	// 3d: stacked modifiers. mode is "flat" (default) or "pct".
	bool go_add_modifier(CScriptGameObject* self, LPCSTR source, LPCSTR key, float value);
	bool go_add_modifier_mode(CScriptGameObject* self, LPCSTR source, LPCSTR key, float value, LPCSTR mode);
	u32 go_remove_modifier(CScriptGameObject* self, LPCSTR source);
	u32 go_remove_modifier_key(CScriptGameObject* self, LPCSTR source, LPCSTR key);
	::luabind::object go_get_modifiers(lua_State* L, CScriptGameObject* self);
	::luabind::object go_get_modifiers_key(lua_State* L, CScriptGameObject* self, LPCSTR key);
	::luabind::object go_explain_stat(lua_State* L, CScriptGameObject* self, LPCSTR key);
	// 4a: part props; bone, offset and hides are checked and normalised (weapon_parts.h)
	LPCSTR go_get_part_prop(CScriptGameObject* self, u16 id, LPCSTR key);
	bool go_set_part_prop(CScriptGameObject* self, u16 id, LPCSTR key, const ::luabind::object& value);
	// 4b: the weapon's drawn part tree: {{id, parent, section, model, bone, drawn, reason}, ...}
	::luabind::object go_get_part_tree(lua_State* L, CScriptGameObject* self);
	// 4c script hooks (WEAPON_ENGINE_PLAN.md 8.2)
	bool go_set_part_bone_visible(CScriptGameObject* self, u16 id, LPCSTR bone, bool visible);
	bool go_set_part_bone_visible_view(CScriptGameObject* self, u16 id, LPCSTR bone, bool visible, LPCSTR view);
	bool go_attach_part_light(CScriptGameObject* self, u16 id, const ::luabind::object& light);
	bool go_attach_part_light_bone(CScriptGameObject* self, u16 id, const ::luabind::object& light, LPCSTR bone);
	bool go_detach_part_light(CScriptGameObject* self, u16 id);
	::luabind::object go_get_part_tree_stats(lua_State* L, CScriptGameObject* self);
	// 5b roles: {sight = {ids}, muzzle = {ids}, launcher = {ids}, active_sight = id}; any item's part roles
	::luabind::object go_get_roles(lua_State* L, CScriptGameObject* self);
	bool go_has_part_role(CScriptGameObject* self, LPCSTR role);
	::luabind::object go_get_part_roles(lua_State* L, CScriptGameObject* self, u16 id);

	// 5a fit and remove (WEAPON_ENGINE_PLAN.md 10.1), on any item with a record: a gun or a loose part item.
	// fit_part(item | section, parent_id, mount [, props]): the item's state and contents move into a new part,
	// the item goes; returns the part id, 0 on failure (nothing changed).
	u16 go_fit_part_item(CScriptGameObject* self, CScriptGameObject* item, u16 parent, LPCSTR mount);
	u16 go_fit_part_item_props(CScriptGameObject* self, CScriptGameObject* item, u16 parent, LPCSTR mount, const ::luabind::object& props);
	u16 go_fit_part_section(CScriptGameObject* self, LPCSTR section, u16 parent, LPCSTR mount);
	u16 go_fit_part_section_props(CScriptGameObject* self, LPCSTR section, u16 parent, LPCSTR mount, const ::luabind::object& props);
	// remove_part(id [, {loose = true}]): the part comes off as an item that keeps its contents (or, loose, every
	// part as its own item); returns a table of the spawned item ids, nil on failure (nothing changed).
	::luabind::object go_take_off_part(lua_State* L, CScriptGameObject* self, u16 id);
	::luabind::object go_take_off_part_opts(lua_State* L, CScriptGameObject* self, u16 id, const ::luabind::object& opts);

	// 4d: the place_parts hooks (WEAPON_ENGINE_PLAN.md 8.1), registered with the global register_place_parts(func).
	// run_place_parts calls each in registration order with (weapon, parts) and writes the bone, offset and hides
	// they return into record. true when record changed. owner_name: for log lines.
	bool has_place_parts();

	// 5d (WEAPON_ENGINE_PLAN.md 9.1a). set_part_light_toggle_callback(func|nil): func(gun) runs when the
	// wpn_light_toggle key is pressed; true means it handled the press (else the gun's lights switch).
	// set_part_laser_toggle_callback(func|nil): the same for wpn_laser_toggle and lasers. set_part_npc_light_rule(func|nil):
	// func(npc, gun) is asked once a second for an NPC's gun and returns light, laser (one value switches both).
	// The engine has no rule of its own: with no callback an NPC's lights and lasers stay off. mw_parts_rules.script
	// sets the shipped rule (lights at night in combat, lasers never).
	bool run_device_toggle(CScriptGameObject* gun, bool laser); // the light or laser key's callback took the press
	bool run_npc_light_rule(CScriptGameObject* npc, CScriptGameObject* gun, bool& light, bool& laser); // false: no callback
	// kind: "light", "laser", or "all" / nil (both roles of a part with both)
	bool go_set_part_on(CScriptGameObject* self, u16 id, bool on);
	bool go_set_part_on_kind(CScriptGameObject* self, u16 id, bool on, LPCSTR kind);
	// 8.4: mount data. Rows {name, bone, length, accepts, hides, blocks, label, set [, used_by]}. Data only: the
	// engine enforces none of it; what fits where is the scripts' call (mw_parts_rules.script, WEAPON_BOUNDARY.md).
	::luabind::object go_get_part_mounts(lua_State* L, CScriptGameObject* self, u16 id);
	::luabind::object lua_part_mounts(lua_State* L, LPCSTR owner_section); // global part_mounts(section)
	// 8.4 placement callbacks: set_part_default_placement_callback(func(info)) returns {rail_pos, mount_adjust} for a
	// freshly fitted part with no placement of its own; set_part_placed_callback(func(info)) hears info.event
	// "moved" (rail_pos or mount_adjust changed) and "removed" (the part came off). mw_parts_memory.script keeps the
	// player's placements with them.
	int lua_set_part_default_placement_callback(lua_State* L);
	int lua_set_part_placed_callback(lua_State* L);
	// 10.1 drag and drop. set_part_drop_callback(func|nil): func(target, item) says where a dropped item goes,
	// {parent = id, mount = name}; anything else, or no callback, and it isn't fitted. drop_mount_for(item) is the
	// answer ({found, parent, mount}), fit_dropped(item) fits it there (the part id, 0 when it doesn't fit).
	// mw_parts_rules.script sets the shipped callback (the first free mount that takes it).
	int lua_set_part_drop_callback(lua_State* L);
	::luabind::object go_drop_mount_for(lua_State* L, CScriptGameObject* self, CScriptGameObject* item);
	u16 go_fit_dropped(CScriptGameObject* self, CScriptGameObject* item);
	// The engine inventory window: true when item was fitted to target (no luabind needed by the caller)
	bool ui_fit_dropped(CInventoryItem* target, CInventoryItem* item);
	// W11: set_part_loadout_callback(func(item, parent)), run for an item with parts_loadout created inside another
	// object with an empty record (server objects). mw_parts_loadout.script sets the shipped one. has_part_loadout:
	// a callback is set, so the spawn path can skip the work without one.
	int lua_set_part_loadout_callback(lua_State* L);
	bool has_part_loadout();
	void run_part_loadout(CSE_ALifeDynamicObject* item, CSE_ALifeDynamicObject* parent);
	// W14: part condition, the parts' value, paintjobs
	bool go_set_paintjob(CScriptGameObject* self, const ::luabind::object& v);
	LPCSTR go_get_paintjob(CScriptGameObject* self);
	bool go_set_part_paintjob(CScriptGameObject* self, u16 id, const ::luabind::object& v);
	LPCSTR go_get_part_paintjob(CScriptGameObject* self, u16 id);
	::luabind::object go_get_mesh_textures(lua_State* L, CScriptGameObject* self, u16 id);
	bool go_set_part_condition(CScriptGameObject* self, u16 id, float c);
	float go_get_part_condition(CScriptGameObject* self, u16 id);
	::luabind::object go_get_parts_value(lua_State* L, CScriptGameObject* self);
	bool go_is_part_on(CScriptGameObject* self, u16 id);
	bool go_is_part_on_kind(CScriptGameObject* self, u16 id, LPCSTR kind);
	bool go_is_part_powered(CScriptGameObject* self, u16 id);
	bool go_toggle_part_lights(CScriptGameObject* self);
	bool go_toggle_part_lights_kind(CScriptGameObject* self, LPCSTR kind);
	// 5c: {pos = vector, rot = vector}, the aim offset the HUD moves to (part_aim_* applied); nil without a HUD
	::luabind::object go_get_hud_aim_offset(lua_State* L, CScriptGameObject* self, bool alt);
	// W8: the sights the aim is worked out from: {line, base_pos, base_rot, main = {id, bone, secondary, point, lean,
	// adjust_pos, adjust_rot, aim_pos, aim_rot}, alt}; aim_* from base_* (the HUD measures, else the HUD section). nil: no aim
	::luabind::object go_get_mount_aim(lua_State* L, CScriptGameObject* self);
	bool run_place_parts(CScriptGameObject* owner, CSE_InstanceRecord& record, LPCSTR owner_name);
	::luabind::object go_get_part_transform(lua_State* L, CScriptGameObject* self, u16 id, LPCSTR bone, bool hud);
	::luabind::object go_get_part_transform_origin(lua_State* L, CScriptGameObject* self, u16 id, bool hud);

	// Methods of cse_alife_inventory_item. While the item has a game object, edits are
	// forwarded to it; otherwise they change the server copy, which the next spawn reads.
	LPCSTR se_get_override(CSE_ALifeInventoryItem* self, LPCSTR key);
	bool se_set_override(CSE_ALifeInventoryItem* self, LPCSTR key, const ::luabind::object& value);
	bool se_set_override_reload(CSE_ALifeInventoryItem* self, LPCSTR key, const ::luabind::object& value, bool reload);
	bool se_clear_override(CSE_ALifeInventoryItem* self, LPCSTR key);
	bool se_is_state_override(CSE_ALifeInventoryItem* self, LPCSTR key);
	::luabind::object se_get_overrides(lua_State* L, CSE_ALifeInventoryItem* self);
	::luabind::object se_get_overrides_filter(lua_State* L, CSE_ALifeInventoryItem* self, LPCSTR filter);
	::luabind::object se_get_parts(lua_State* L, CSE_ALifeInventoryItem* self);
	u16 se_add_part(CSE_ALifeInventoryItem* self, u16 parent, LPCSTR mount, LPCSTR section);
	u16 se_add_part_pos(CSE_ALifeInventoryItem* self, u16 parent, LPCSTR mount, LPCSTR section, float pos);
	u32 se_remove_part(CSE_ALifeInventoryItem* self, u16 id);
	u32 se_record_size(CSE_ALifeInventoryItem* self);
	bool se_add_modifier(CSE_ALifeInventoryItem* self, LPCSTR source, LPCSTR key, float value);
	bool se_add_modifier_mode(CSE_ALifeInventoryItem* self, LPCSTR source, LPCSTR key, float value, LPCSTR mode);
	u32 se_remove_modifier(CSE_ALifeInventoryItem* self, LPCSTR source);
	u32 se_remove_modifier_key(CSE_ALifeInventoryItem* self, LPCSTR source, LPCSTR key);
	::luabind::object se_get_modifiers(lua_State* L, CSE_ALifeInventoryItem* self);
	::luabind::object se_get_modifiers_key(lua_State* L, CSE_ALifeInventoryItem* self, LPCSTR key);
	::luabind::object se_explain_stat(lua_State* L, CSE_ALifeInventoryItem* self, LPCSTR key);
	LPCSTR se_get_part_prop(CSE_ALifeInventoryItem* self, u16 id, LPCSTR key);
	bool se_set_part_prop(CSE_ALifeInventoryItem* self, u16 id, LPCSTR key, const ::luabind::object& value);
	bool se_set_paintjob(CSE_ALifeInventoryItem* self, const ::luabind::object& v);
	LPCSTR se_get_paintjob(CSE_ALifeInventoryItem* self);
	bool se_set_part_paintjob(CSE_ALifeInventoryItem* self, u16 id, const ::luabind::object& v);
	bool se_set_part_condition(CSE_ALifeInventoryItem* self, u16 id, float c);
	float se_get_part_condition(CSE_ALifeInventoryItem* self, u16 id);
	// 5a fit and remove on server entities: offline items; an online one goes through its object
	u16 se_fit_part_item(CSE_ALifeInventoryItem* self, CSE_ALifeInventoryItem* item, u16 parent, LPCSTR mount);
	u16 se_fit_part_item_props(CSE_ALifeInventoryItem* self, CSE_ALifeInventoryItem* item, u16 parent, LPCSTR mount, const ::luabind::object& props);
	u16 se_fit_part_section(CSE_ALifeInventoryItem* self, LPCSTR section, u16 parent, LPCSTR mount);
	u16 se_fit_part_section_props(CSE_ALifeInventoryItem* self, LPCSTR section, u16 parent, LPCSTR mount, const ::luabind::object& props);
	::luabind::object se_take_off_part(lua_State* L, CSE_ALifeInventoryItem* self, u16 id);
	::luabind::object se_take_off_part_opts(lua_State* L, CSE_ALifeInventoryItem* self, u16 id, const ::luabind::object& opts);

	// Global table stat_mods (level_script.cpp): register_source_key(key), source_keys()
	bool register_source_key(LPCSTR key);
	::luabind::object source_keys(lua_State* L);
}

// 4a: global functions for the script resolver (WEAPON_ENGINE_PLAN.md 8.1): model_bones, bone_bind_transform
struct weapon_parts_registrator
{
	static void script_register(lua_State* L);
};
