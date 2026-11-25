-- Host + peer: a stash add the peer parked ends with the peer's world. The peer holds the
-- claim of BOX, so the host's new box cannot land there; the host saves with the box
-- unmarked, then marks it, and the peer parks the add. The host loads the save: the loaded
-- world has the box at the same id with no mark, and the peer's rebuilt world gets it from
-- the cut. The parked add must not land on it: no "placed" line after the "parked" one and
-- no spot on the peer, while the host's map has none.
local BOX   = "inv_backpack"      -- made only by a player's stash deploy
local SPOT  = "treasure"
local SAVE  = "xrr_test_stash_world"
local PHASE = "xrr_t_spw_phase"   -- host-only marker in the save: "<run>:<box id>"
local HOLD  = "xrr_t_spw_hold"    -- host -> peer: "1" = hold the claim of BOX
local MARK  = "xrr_t_spw_mark"    -- host -> peer: "<box id>", marked after the save
local CHECK = "xrr_t_spw_check"   -- host -> peer: "<box id>", the loaded world is up
local STEP  = "xrr_t_spw_step"    -- peer -> host: "held" / "parked"
local DONE  = "xrr_t_spw_done"    -- peer -> host: "ok" or what failed
local KEYS  = { PHASE, HOLD, MARK, CHECK, STEP, DONE }
local LAND_WAIT_MS = 5000

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- The phase rides the save's sidecar: the stamp keeps an older launch's value out.
local RUN = cli_arg("xrr_run") or "1"

local function obj(id) return id and level.object_by_id(id) end

local function holds_section(id, section)
    local se = id and alife_object(id)
    return se ~= nil and se:section_name() == section
end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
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

local function parked_needle(id) return "apply_stash_add: parked host=" .. id .. " spot=" .. SPOT .. " " end
local function placed_needle(id) return "apply_stash_add: placed host=" .. id .. " spot=" .. SPOT .. " " end

return {
    save         = "29",
    timeout      = 400,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, avatar, box
        t.defer(function()
            if holds_section(box, BOX) then alife_release_id(box) end
            if nick then
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(nick, key, "") end
            end
        end)
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            return nick and nick ~= "" and obj(avatar)
        end, 120, "the peer's avatar")

        local phase, prefix = players:GetPeerVarOf(nick, PHASE), RUN .. ":"
        local saved = phase:sub(1, #prefix) == prefix and tonumber(phase:sub(#prefix + 1)) or nil
        if not saved then
            players:SetPeerVarOf(nick, STEP, "")
            players:SetPeerVarOf(nick, HOLD, "1")
            t.wait_until(function() return players:GetPeerVarOf(nick, STEP) == "held" end, 60, "the peer's claim hold")
            -- Cleared before the save, so the loaded record cannot start the hold again.
            players:SetPeerVarOf(nick, HOLD, "")

            local actor = db.actor
            local pos = actor:position()
            local se = alife_create(BOX, vector():set(pos.x + 2, pos.y, pos.z), actor:level_vertex_id(), actor:game_vertex_id())
            if not se then t.fail(BOX .. " not created") end
            box = se.id
            t.wait(1)
            players:SetPeerVarOf(nick, PHASE, RUN .. ":" .. box)
            t.cmd("save " .. SAVE)

            level.map_add_object_spot_ser(box, SPOT, "")
            players:SetPeerVarOf(nick, MARK, tostring(box))
            t.wait_until(function() return players:GetPeerVarOf(nick, STEP) == "parked" end, 60, "the peer's parked add")
            t.log("loading " .. SAVE .. " with the add parked on the peer")
            t.cmd("load " .. SAVE)
            t.wait(1e6)   -- this VM dies with the load
        end

        box = saved
        -- Without these the peer's verdict proves nothing.
        if not holds_section(box, BOX) then t.fail("host: the loaded world lacks the box " .. box) end
        if level.map_has_object_spot(box, SPOT) ~= 0 then t.fail("host: the save holds the mark") end
        players:SetPeerVarOf(nick, CHECK, tostring(box))
        t.wait_until(function() return players:GetPeerVarOf(nick, DONE) ~= "" end, 120, "the peer's verdict")
        t.check(players:GetPeerVarOf(nick, DONE) == "ok", "peer: the parked add ended with its world",
            players:GetPeerVarOf(nick, DONE))
    end,

    peer = function(t)
        local players = XrrPlayers()
        t.defer(function() t.cmd("xrr_test_claim_hold off") end)
        t.wait_until(function()
            return players:GetPeerVar(HOLD) == "1" or players:GetPeerVar(CHECK) ~= ""
        end, 180, "the host's hold request or post-load check")

        if players:GetPeerVar(CHECK) == "" then
            local mark = #log_lines(t)
            t.cmd("xrr_test_claim_hold " .. BOX)
            t.wait_until(function()
                return (last_index(log_lines(t), "[xrRazom][test] claim hold on " .. BOX) or 0) > mark
            end, 10, "the claim hold (is the hook registered?)")
            players:SetPeerVar(STEP, "held")

            local box
            t.wait_until(function()
                box = tonumber(players:GetPeerVar(MARK))
                return box ~= nil
            end, 60, "the host's mark")
            t.wait_until(function()
                return (last_index(log_lines(t), parked_needle(box)) or 0) > mark
            end, 20, "the parked stash add")
            if holds_section(box, BOX) then t.fail("the box landed through the claim hold") end
            players:SetPeerVar(STEP, "parked")
            t.wait(1e6)   -- the host loads; this VM dies with the DETACH
        end

        t.cmd("xrr_test_claim_hold off")
        local box = tonumber(players:GetPeerVar(CHECK))
        local parked_at = last_index(log_lines(t), parked_needle(box))
        local verdict = "ok"
        if not parked_at then verdict = "no parked add for " .. tostring(box) end
        t.wait_until(function() return holds_section(box, BOX) end, 60, "the box from the loaded world's cut")

        local from = time_global()
        local spot_seen = false
        t.wait_until(function()
            if level.map_has_object_spot(box, SPOT) ~= 0 then spot_seen = true end
            return time_global() - from >= LAND_WAIT_MS
        end, 30, "the landing window")
        local lines = log_lines(t)
        local placed_at = last_index(lines, placed_needle(box))
        if verdict == "ok" and placed_at and placed_at > parked_at then
            verdict = "the parked add landed in the loaded world"
        elseif verdict == "ok" and spot_seen then
            verdict = "a " .. SPOT .. " spot on " .. box .. " in the loaded world"
        end
        t.check(verdict == "ok", "peer: no stash mark the host's loaded world lacks", verdict)
        players:SetPeerVar(DONE, verdict)
        t.wait(3)
    end,
}
