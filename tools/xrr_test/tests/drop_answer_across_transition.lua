-- Host + peer, save "test_place" (Zaton) -> Jupiter: the host's answer to a peer's DROP arrives
-- after a cross-level LOAD_LEVEL. The peer holds its non-join-flow dispatch, drops a bandage
-- (the DROP is sent), and the host grounds it on Zaton and changes level; the answer, an
-- ITEM_MOVE to Zaton's ground, is WORLD-scoped and applies on Jupiter, where it must retire the
-- peer's copy instead of grounding it. Judged: the retire line, no copy on the peer, the host's
-- one entity still on Zaton's ground, and no copy back in the avatar after an inventory report.
local GIFT  = "xrr_t_dat_gift"    -- host -> peer: "<run>:<bandage id>"
local STATE = "xrr_t_dat_state"   -- peer -> host: "<run>:sent" on Zaton, "<run>:reported" on Jupiter
local DONE  = "xrr_t_dat_done"    -- host -> peer: "<run>:1" once judged
local KEYS = { GIFT, STATE, DONE }
local HOLD_FRAMES = 20000

local function cli_arg(name)
    local args = command_line()
    return args:match("%-" .. name .. "%s+\"([^\"]+)\"") or args:match("%-" .. name .. "%s+(%S+)")
end

-- Peer vars persist across the move in PeerDb: every value carries this launch's stamp.
local RUN = cli_arg("xrr_run") or "1"
local function stamped(value) return RUN .. ":" .. value end
local function unstamp(value)
    local prefix = RUN .. ":"
    if value and value:sub(1, #prefix) == prefix then return value:sub(#prefix + 1) end
end

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerNetidAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function held_by_actor(id)
    local object = level.object_by_id(id)
    local parent = object and object:parent()
    return parent ~= nil and parent:id() == db.actor:id()
end

local function level_id_of(gvid) return game_graph():vertex(gvid):level_id() end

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

local function count_after(lines, from, needle)
    local count = 0
    for i = from + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then count = count + 1 end
    end
    return count
end

return {
    save         = "test_place",
    timeout      = 600,
    join_timeout = 400,
    reloads      = true,

    host = function(t)
        local players = XrrPlayers()
        local nick, netid, avatar
        t.wait_until(function()
            nick, netid, avatar = peer_slot()
            return nick and nick ~= "" and avatar and level.object_by_id(avatar)
        end, 120, "the peer's avatar")
        local function say(key, value) players:SetPeerVarOf(nick, key, value) end
        local function hear(key) return unstamp(players:GetPeerVarOf(nick, key)) end

        if level.name() == "zaton" then
            local se = alife_create_item("bandage", db.actor)
            if not se then t.fail("bandage not created") end
            local gift = se.id
            t.wait_until(function() return held_by_actor(gift) end, 10, "the bandage in the host's inventory")
            players:SendGiveItem(tostring(netid), gift)
            t.wait_until(function() return parent_of(gift) == avatar end, 10, "the gift in the avatar")
            local mark = #log_lines(t)
            say(GIFT, stamped(tostring(gift)))
            t.wait_until(function() return hear(STATE) == "sent" end, 90, "the peer's DROP sent under its hold")
            local answered = "[xrRazom][possess] drop: id " .. gift .. " grounded — answered to the sender"
            t.wait_until(function()
                return parent_of(gift) == 65535 and count_after(log_lines(t), mark, answered) > 0
            end, 30, "the host's grounding and its answer to the peer")

            local target = SIMBOARD.smarts_by_names["jup_b1"]
            local target_se = target and alife_object(target.id)
            if not target_se then t.fail("no jup_b1 smart terrain") end
            t.log("changing level to Jupiter with the drop's answer held on the peer")
            ChangeLevel(target_se.position, target_se.m_level_vertex_id, target_se.m_game_vertex_id, vector():set(0, 0, 0))
            t.wait(1e6)   -- this VM dies with the load
        end

        t.check(level.name() == "jupiter", "host on Jupiter", level.name())
        t.defer(function() for _, key in ipairs(KEYS) do say(key, "") end end)
        local gift = tonumber(hear(GIFT) or "")
        if not gift then t.fail("the gift id did not survive the move in PeerDb") end
        t.wait_until(function() return hear(STATE) == "reported" end, 180, "the peer's inventory report on Jupiter")
        t.wait(5)
        local se = alife_object(gift)
        t.check(se ~= nil and se.parent_id == 65535 and se:section_name() == "bandage",
                "the host keeps the dropped bandage on the ground at its id", tostring(se and se.parent_id))
        local here = level_id_of(db.actor:game_vertex_id())
        t.check(se ~= nil and level_id_of(se.m_game_vertex_id) ~= here, "that ground is Zaton's, not Jupiter's",
                se and ("level " .. level_id_of(se.m_game_vertex_id)) or "no entity")
        local _, _, avatar_now = peer_slot()
        t.check(parent_of(gift) ~= avatar_now, "the peer's inventory report did not put it back in the avatar",
                tostring(parent_of(gift)))
        say(DONE, stamped("1"))
        t.peers_done()
    end,

    peer = function(t)
        local players = XrrPlayers()
        local function hear(key) return unstamp(players:GetPeerVar(key)) end
        local gift
        t.wait_until(function() gift = tonumber(hear(GIFT) or ""); return gift ~= nil end, 120, "the host's gift")

        if level.name() == "zaton" then
            t.wait_until(function() return held_by_actor(gift) end, 20, "the gift in our inventory")
            local mark = #log_lines(t)
            t.cmd("xrr_test_hold_dispatch " .. HOLD_FRAMES)
            db.actor:drop_item(level.object_by_id(gift))
            local sent = "[xrRazom][route] DROP sent: bandage(" .. gift .. ")"
            t.wait_until(function() return count_after(log_lines(t), mark, sent) > 0 end, 15, "our DROP sent")
            t.check(held_by_actor(gift), "the bandage is held while its answer waits", tostring(held_by_actor(gift)))
            players:SetPeerVar(STATE, stamped("sent"))
            t.wait(1e6)   -- the host changes level; this VM dies with the load
        end

        t.check(level.name() == "jupiter", "peer on Jupiter", level.name())
        local lines = log_lines(t)
        local hold_on = last_index(lines, "[xrRazom][test] dispatch hold on") or 0
        local retired = "[xrRazom][possess] ItemMove " .. gift .. " -> ground of a level this peer left — own copy retired"
        local limit = time_global() + 20000
        t.wait_until(function()
            return count_after(log_lines(t), hold_on, retired) > 0 or time_global() > limit
        end, 30)
        lines = log_lines(t)
        local carried = count_after(lines, hold_on, "dispatch hold released: LOAD_LEVEL moved the drop watermark") > 0
        t.check(carried, "the hold ended at LOAD_LEVEL, so the answer was queued behind it")
        t.check(count_after(lines, hold_on, retired) == 1, "the late answer retired our copy",
                "no retire line: if the bandage never reached Jupiter here, the answer had nothing to retire")
        t.check(not held_by_actor(gift), "we no longer hold the bandage on Jupiter")
        -- A client object is the only copy this level could show; an offline row elsewhere is not one.
        t.check(level.object_by_id(gift) == nil, "no copy of it on this level", tostring(parent_of(gift)))

        players:ForceSendInventorySnapshot()
        players:SetPeerVar(STATE, stamped("reported"))
        t.wait_until(function() return hear(DONE) == "1" end, 120, "the host's verdict")
        t.wait(3)
    end,
}
