-- Host only, run with -Test: a save load with no co-op session at all, twice. The host
-- ends the session the fixture auto-hosts and turns xrr_host_session off, saves, and
-- loads that save; then loads it again. Both are on the current level, so both take the
-- same-level path (Game:QuickLoad). Each loaded world must come up live with no session
-- and no error line from xrRazom.
-- Each entry tells which load it follows by its own marker lines: the log is per launch.
local SAVE  = "xrr_t_solo_no_session"
local LOADS = 2

local LOADING = "[xrr_test][host] solo_load_no_session: loading "
local LISTENS = { "[xrRazom] LAN listen socket on port", "[xrRazom] Listen socket on virtual port" }
local RAISED  = "[xrRazom] set_game_loaded(true)  was="
local LOWERED = "[xrRazom] set_game_loaded(false)  was=true"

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

-- An xrRazom error line with its timestamp cut, or nil. The mark comes first:
-- "! [12:00:00.000] [xrRazom]...". The "! ... [LUA]" stack lines are not xrRazom's.
local function xrr_error(line)
    if line:sub(1, 1) ~= "!" or not (line:find("[xrRazom]", 1, true) or line:find("XRR:", 1, true)) then return nil end
    return (line:gsub("^!%s*%[[%d:%.]+%]%s*", ""))
end

-- The fixture's own load logs errors from its sidecar's records (a gear id already taken
-- at ALIFE LOAD); a load of a save carrying the same records logs them again.
local function fixture_errors(lines)
    local known = {}
    for _, line in ipairs(lines) do
        if line:find(LOADING, 1, true) then break end
        local text = xrr_error(line)
        if text then known[text] = true end
    end
    return known
end

local function no_session(t, label)
    t.check(XrrHosting == false and XrrSessionActive == false and not XrrNet():IsListening(), label .. ": no session",
            string.format("XrrHosting=%s XrrSessionActive=%s listening=%s",
                          tostring(XrrHosting), tostring(XrrSessionActive), tostring(XrrNet():IsListening())))
end

local function world_checks(t, lines, at, label)
    local from_level = lines[at]:match(" from (%S+)")
    t.check(level.name() == from_level, label .. ": the load came back to the same level",
            level.name() .. " vs " .. tostring(from_level))
    t.check(db.actor ~= nil and db.actor:alive(), label .. ": a live actor")
    no_session(t, label)
    t.wait(5)   -- the load's late lines land in the log
    lines = log_lines(t)
    local known = fixture_errors(lines)
    local listens, errors = 0, {}
    for i = at + 1, #lines do
        for _, needle in ipairs(LISTENS) do
            if lines[i]:find(needle, 1, true) then listens = listens + 1 end
        end
        local text = xrr_error(lines[i])
        if text and not known[text] then errors[#errors + 1] = lines[i] end
    end
    t.check(listens == 0, label .. ": no listen socket opened", listens .. " lines")
    t.check(XrrNet():IsGameLoaded() == true and rawget(_G, "GameLoaded") == true, label .. ": the world is live",
            string.format("IsGameLoaded=%s GameLoaded=%s", tostring(XrrNet():IsGameLoaded()), tostring(rawget(_G, "GameLoaded"))))
    -- The old world may have gone down before the mark: the first load follows the session's end.
    local last_raise = 0
    for i = 1, at do
        if lines[i]:find(RAISED, 1, true) then last_raise = i end
    end
    local raises, lowered = 0, false
    for i = last_raise + 1, #lines do
        if lines[i]:find(RAISED, 1, true) then
            if raises == 0 and i > at then t.check(lowered, label .. ": the old world went down before the loaded one went live") end
            raises = raises + 1
        elseif lines[i]:find(LOWERED, 1, true) then
            lowered = true
        end
    end
    t.check(raises == 1, label .. ": one set_game_loaded(true) for the loaded world", raises .. " lines")
    t.check(#errors == 0, label .. ": no xrRazom error line the fixture's load did not log",
            #errors .. " lines, first: " .. tostring(errors[1]))
end

return {
    save    = "29",
    timeout = 240,

    host = function(t)
        t.defer(function() t.cmd("xrr_host_session on") end)
        local lines = log_lines(t)
        local loads, at = 0, nil
        for i, line in ipairs(lines) do
            if line:find(LOADING, 1, true) then loads, at = loads + 1, i end
        end

        if loads == 0 then
            t.wait_until(function() return XrrNet():IsListening() end, 60, "the fixture's auto-hosted session")
            t.cmd("xrr_host_session off")
            XrrNet():EndSession()
            no_session(t, "after the end")
            t.cmd("save " .. SAVE)
            t.wait(2)
        else
            world_checks(t, lines, at, "load " .. loads)
        end

        if loads < LOADS then
            t.check(valid_saved_game(SAVE) and CSavedGameWrapper(SAVE):level_name() == level.name(),
                    "the save is on this level", valid_saved_game(SAVE) and CSavedGameWrapper(SAVE):level_name())
            t.log("solo_load_no_session: loading " .. (loads + 1) .. " from " .. level.name())
            for _ = 1, 3 do
                t.cmd("load " .. SAVE)
                t.wait(5)   -- this VM dies with the load
            end
            t.fail("the load of " .. SAVE .. " never started")
        end
    end,
}
