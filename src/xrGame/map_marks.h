#pragma once

struct lua_State;

struct SMapMark
{
	u32 id = 0;
	shared_str level;
	Fvector pos{};
	u8 icon = 0;
	xr_string text;
	u64 owner = 0;
	u32 argb = 0;
};

// Player-placed map marks. The board belongs to the a-life world: cleared with it, kept in
// the save as m_data.map_marks, shown as point spots on every level's map. One mark can be
// selected, taking the player's arrow from the active task. Main thread only.
class CMapMarkManager
{
public:
	static const u32 max_marks = 256;
	static const u32 max_text = 64;
	static const u8 icon_count = 5;
	static const u32 palette_size = 6;
	static const u32 palette[palette_size];
	static LPCSTR spot_type(u8 icon);

	// 0 when refused: board full, icon out of range or no level.
	u32 add(const shared_str& level, const Fvector& pos, u8 icon, LPCSTR text, u32 argb);
	bool change(u32 id, u8 icon, LPCSTR text, u32 argb);
	bool remove(u32 id);
	void select(u32 id); // 0 clears
	u32 selected() const { return m_selected; }
	const SMapMark* get(u32 id) const;
	const xr_map<u32, SMapMark>& marks() const { return m_marks; }

	void clear();
	void save();
	void load();
	void on_frame();

	static void script_register(lua_State* L);

private:
	void add_spot(const SMapMark& m);
	void remove_spot(u32 id);
	void set_spot_selected(u32 id, bool selected);
	void rebuild_spots();
	void publish_selection();

	xr_map<u32, SMapMark> m_marks;
	u32 m_next_id = 1;
	u32 m_selected = 0;
	u32 m_seen_task_generation = 0;
	shared_str m_task_at_select;
	bool m_spots_dirty = true;
};

CMapMarkManager& MapMarks();
