-- Host + peer, -Test only, save "test_place" (Zaton) -> Jupiter: the world goes live once per
-- world, behind its first scheduler pass, on both sides, across a host save load and a host
-- level change. Each side's log after its own mark must lower (set_game_loaded(false), was=true)
-- before the next world raises, and raise exactly once; first-update Lua must read GameLoaded
-- true and IsGameLoaded() false. The VM dies with the old world, so the window between is judged
-- from the log. Every world of the launch is checked, the fixture's and the join's too.
local SAVE       = "xrr_t_wlw"
local DEST_LEVEL = "jupiter"
local DEST_SMART = "jup_b1"

local STAGE = "xrr_t_wlw_stage"   -- host -> peer: "<run>:load" / "<run>:change" / "<run>:done"
local ARMED = "xrr_t_wlw_armed"   -- peer -> host: "<run>:load" / "<run>:change" once it has logged its mark

local LOADING  = "[xrr_test][host] world_live_window: loading " .. SAVE
local CHANGING = "[xrr_test][host] world_live_window: changing level"
local PEER_MARK = "[xrr_test][peer] world_live_window: armed for "
local RAISED   = "[xrRazom] set_game_loaded(true)  was="
local LOWERED  = "[xrRazom] set_game_loaded(false)  was="

-- The runner loads this file from its actor_on_first_update listener: inside the first update.
local AT_FIRST_UPDATE = {
    game_loaded = rawget(_G, "GameLoaded"),
    live        = XrrNet():IsGameLoaded(),
    frame       = device().frame,
}

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist in a save's sidecar: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local function stamped(value) return RUN .. ":" .. value end
local function unstamp(value)
    local prefix = RUN .. ":"
    if value and value:sub(1, #prefix) == prefix then return value:sub(#prefix + 1) end
end

-- flush() only asks the logger thread; the wait lets it write before the read.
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

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- The lines after `from`, taken in a live world, up to now, inside the next world: nil when they
-- go down, then live exactly once, else what broke. A raise while live means no lowering came
-- between, or the same world went live twice.
local function judge_window(lines, from)
    local live, raises, lowers = true, 0, 0
    for i = from + 1, #lines do
        local line = lines[i]
        if line:find(LOWERED, 1, true) then
            if lowers == 0 and not line:find(LOWERED .. "true", 1, true) then
                return "the first lowering did not leave a live world: " .. line
            end
            lowers, live = lowers + 1, false
        elseif line:find(RAISED, 1, true) then
            if live then
                return string.format("raised at line %d with no lowering since the last raise", i)
            end
            raises, live = raises + 1, true
        end
    end
    if lowers == 0 then return "no lowering after the mark" end
    if raises ~= 1 then return raises .. " raises after the mark" end
end

local function window_checks(t, lines, from, label)
    local broke = judge_window(lines, from)
    t.check(broke == nil, label .. ": not live from the old world's end to the new world's first pass, then live once",
            tostring(broke))
    -- The judge on its own window, doctored: it must refuse a second raise and a missing lowering.
    local window, doubled, unlowered = {}, {}, {}
    for i = from, #lines do window[#window + 1] = lines[i] end
    for _, line in ipairs(window) do
        doubled[#doubled + 1] = line
        if line:find(RAISED, 1, true) then doubled[#doubled + 1] = line end
        if not line:find(LOWERED, 1, true) then unlowered[#unlowered + 1] = line end
    end
    t.check(judge_window(doubled, 1) ~= nil and judge_window(unlowered, 1) ~= nil,
            label .. ": the judge refuses a doubled raise and a missing lowering")
end

local function first_update_checks(t, label)
    t.check(AT_FIRST_UPDATE.game_loaded == true, label .. ": GameLoaded true inside actor_on_first_update",
            tostring(AT_FIRST_UPDATE.game_loaded))
    t.check(AT_FIRST_UPDATE.live == false, label .. ": IsGameLoaded() false inside actor_on_first_update",
            tostring(AT_FIRST_UPDATE.live))
    t.wait_until(function() return device().frame > AT_FIRST_UPDATE.frame + 1 end, 10, "a frame past the first pass")
    t.check(XrrNet():IsGameLoaded() == true and rawget(_G, "GameLoaded") == true, label .. ": both true after the first pass",
            string.format("IsGameLoaded=%s GameLoaded=%s", tostring(XrrNet():IsGameLoaded()), tostring(rawget(_G, "GameLoaded"))))
end

local function guest()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i)
        end
    end
end

-- The peer's next step, once it has logged its mark: the host's transition follows it.
local function hand_over(t, nick, step)
    local players = XrrPlayers()
    players:SetPeerVarOf(nick, STAGE, stamped(step))
    t.wait_until(function() return players:GetPeerVarOf(nick, ARMED) == stamped(step) end, 60,
                 "the peer armed for the " .. step)
end

return {
    save         = "test_place",
    timeout      = 400,
    join_timeout = 300,
    reloads      = true,
    judge_window = judge_window,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid = guest()
        if not nick or nick == "" then t.fail("no peer") end
        t.defer(function()
            players:SetPeerVarOf(nick, STAGE, "")
            players:SetPeerVarOf(nick, ARMED, "")
        end)

        local lines = log_lines(t)
        local loading, changing = last_index(lines, LOADING), last_index(lines, CHANGING)
        local label = changing and "level change" or loading and "save load" or "fixture"
        first_update_checks(t, "host, " .. label)
        if loading then window_checks(t, lines, changing or loading, "host, " .. label) end

        local raised = last_index(lines, RAISED)
        t.wait_until(function()
            local now = log_lines(t)
            for i = raised + 1, #now do
                if now[i]:find("HOST: peer " .. netid .. " is live", 1, true) then return true end
            end
        end, 180, "the peer live in this world")

        if not loading then
            t.cmd("save " .. SAVE)
            t.wait(2)
            t.check(valid_saved_game(SAVE), "the save exists", SAVE)
            hand_over(t, nick, "load")
            t.log("world_live_window: loading " .. SAVE)
            for _ = 1, 3 do
                t.cmd("load " .. SAVE)
                t.wait(5)   -- this VM dies with the load
            end
            t.fail("the load of " .. SAVE .. " never started")
        end

        if not changing then
            local target = SIMBOARD.smarts_by_names[DEST_SMART]
            local se = target and alife_object(target.id)
            if not se then t.fail("no " .. DEST_SMART .. " smart terrain") end
            hand_over(t, nick, "change")
            t.log("world_live_window: changing level")
            ChangeLevel(se.position, se.m_level_vertex_id, se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == DEST_LEVEL, "host on " .. DEST_LEVEL, level.name())
        players:SetPeerVarOf(nick, STAGE, stamped("done"))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local lines = log_lines(t)
        local load_mark, change_mark = last_index(lines, PEER_MARK .. "load"), last_index(lines, PEER_MARK .. "change")
        local label = change_mark and "level change" or load_mark and "save load" or "join"
        first_update_checks(t, "peer, " .. label)
        if load_mark then window_checks(t, lines, change_mark or load_mark, "peer, " .. label) end

        local step = not load_mark and "load" or not change_mark and "change" or "done"
        t.wait_until(function() return unstamp(players:GetPeerVar(STAGE)) == step end, 300, "the host's " .. step)
        if step == "done" then return end
        t.log("world_live_window: armed for " .. step)
        players:SetPeerVar(ARMED, stamped(step))
        t.wait(1e6)   -- this VM dies with the host's transition
    end,
}
