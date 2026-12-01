-- Host only, run with -Test and -ExtraArgs "-keep_lua": the Lua VM outlives two save loads
-- (three worlds), and xrRazom's first-update body must run exactly once in each. The body
-- runs twice per world (chain guard and callback); only XrrNet():IsGameLoaded() keeps the
-- second call out. Counted in-process by wrapping xrr_patch_currency.apply_late, which the body
-- calls; this file loads after that call in each world, so a world reads the calls since the last.
local SAVE  = "xrr_t_keep_lua"
local LOADS = 2

local LOADING = "[xrr_test][host] keep_lua_first_update: loading "
local RAISED  = "[xrRazom] set_game_loaded(true)  was=false"

local state = rawget(_G, "xrr_t_keep_lua")
if not state then
    state = { worlds = 0, calls = 0 }
    rawset(_G, "xrr_t_keep_lua", state)
    local apply_late = xrr_patch_currency.apply_late
    xrr_patch_currency.apply_late = function(...)
        state.calls = state.calls + 1
        return apply_late(...)
    end
end
-- The runner also loads this file at the main menu, whose VM -keep_lua carries into the game.
local world = {}
if level.present() then
    state.worlds = state.worlds + 1
    world = { index = state.worlds, calls = state.calls, loaded = XrrNet():IsGameLoaded() }
    state.calls = 0
end

-- flush() only asks the logger thread; the wait lets it write before the read. The
-- file is named for the Windows user at startup; user_name() can change later.
local function log_lines(t)
    flush()
    t.wait(1)
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return {} end
    local out = {}
    for line in file:lines() do out[#out + 1] = line end
    file:close()
    return out
end

local function count_after(lines, from, needle)
    local count = 0
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then count = count + 1 end
    end
    return count
end

return {
    save    = "29",
    timeout = 240,

    host = function(t)
        if not command_line():find("-keep_lua", 1, true) then
            t.fail("run with -ExtraArgs \"-keep_lua\": without it every load rebuilds the VM")
        end
        local lines = log_lines(t)
        local loads, at = 0, nil
        for i, line in ipairs(lines) do
            if line:find(LOADING, 1, true) then loads, at = loads + 1, i end
        end

        if loads > 0 then
            local label = "load " .. loads
            if world.index == 1 then t.fail(label .. ": the VM was rebuilt; -keep_lua did not hold") end
            t.check(world.index == loads + 1, label .. ": the VM saw every world", world.index .. " worlds")
            t.check(world.loaded, label .. ": IsGameLoaded() is up when actor_on_first_update readers run")
            t.check(world.calls == 1, label .. ": the first-update body ran once in this world", world.calls .. " runs")
            t.check(count_after(lines, at, RAISED) == 1, label .. ": the flag was raised from down once",
                    count_after(lines, at, RAISED) .. " lines")
            t.check(level.name() == lines[at]:match(" from (%S+)"), label .. ": back on the same level", level.name())
        end

        if loads < LOADS then
            if loads == 0 then
                t.cmd("save " .. SAVE)
                t.wait(2)
            end
            t.check(valid_saved_game(SAVE), "the save exists", SAVE)
            t.log("keep_lua_first_update: loading " .. (loads + 1) .. " from " .. level.name())
            for _ = 1, 3 do
                t.cmd("load " .. SAVE)
                t.wait(5)   -- the world ends with the load; the VM does not
            end
            t.fail("the load of " .. SAVE .. " never started")
        end
    end,
}
