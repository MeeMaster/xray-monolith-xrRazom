-- Host + two peers (-Peer -Peer2 peer2): a peer's routed drop as the other players see it.
--   relay     peer drops a bandage; it is on the ground at its id on the host and on peer2
--   together  both peers drop a bandage in the same step; each ends on the ground at its id
--             on all three machines
local CTL  = "xrr_t_dr3_ctl"    -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK  = "xrr_t_dr3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_dr3_role"   -- peer -> host: "<run>:<its -xrr_role>"
local KEYS = { CTL, ACK, ROLE }
local SECTION = "bandage"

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

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
end

local function parent_of(id)
    local se = id and alife_object(id)
    return se and se.parent_id
end

local function held_by_actor(id)
    local object = id and level.object_by_id(id)
    local parent = object and object:parent()
    return parent ~= nil and parent:id() == db.actor:id()
end

local function copy_state(id)
    local object = level.object_by_id(id)
    if not object then return "gone" end
    local parent = object:parent()
    if not parent then return object:section() == SECTION and "ground" or ("ground " .. object:section()) end
    if parent:id() == db.actor:id() then return "held" end
    return "parent " .. parent:id()
end

-- A wait that never fails the test, so one case failing leaves the rest to run.
local function poll(t, pred, sec)
    local limit = time_global() + sec * 1000
    t.wait_until(function() return pred() or time_global() > limit end, sec + 5)
    return pred()
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

-- Peer steps; each returns its reply.
local handlers = {}

function handlers.hold(t, payload)
    local all = true
    for digits in payload:gmatch("%d+") do
        if not poll(t, function() return held_by_actor(tonumber(digits)) end, 30) then all = false end
    end
    return all and "ok" or "missing"
end

function handlers.drop(t, payload)
    local id = tonumber(payload)
    if not held_by_actor(id) then return "not held: " .. copy_state(id) end
    db.actor:drop_item(level.object_by_id(id))
    poll(t, function() return not held_by_actor(id) end, 20)
    return copy_state(id)
end

-- "<id>=<state>" for each id, once each is on the ground or 20 s passed.
function handlers.see(t, payload)
    local parts = {}
    for digits in payload:gmatch("%d+") do
        local id = tonumber(digits)
        poll(t, function() return copy_state(id) == "ground" end, 20)
        parts[#parts + 1] = id .. "=" .. copy_state(id)
    end
    return table.concat(parts, ",")
end

return {
    save         = "test_place",
    timeout      = 420,
    join_timeout = 600,

    host = function(t)
        local peers = tonumber(cli_arg("xrr_peers"))
        if peers ~= 2 then t.fail("needs two peers (-Peer -Peer2 peer2), launched with " .. tostring(peers)) end
        local players = XrrPlayers()
        local who, seq = {}, 0
        local items = {}

        t.wait_until(function()
            for i = 1, players:GetPeerCount() do
                local nick = players:GetPeerNicknameAt(i)
                local role = unstamp(players:GetPeerVarOf(nick, ROLE))
                if role == "peer" or role == "peer2" then
                    who[role] = { nick = nick, netid = tostring(players:GetPeerNetidAt(i)) }
                end
            end
            return who.peer ~= nil and who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.defer(function()
            for _, id in ipairs(items) do
                if parent_of(id) == 65535 then alife_release_id(id) end
            end
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)
        -- An avatar spawns a moment after its peer is named.
        t.wait_until(function()
            for _, role in ipairs({ "peer", "peer2" }) do
                for i = 1, players:GetPeerCount() do
                    if same_nick(players:GetPeerNicknameAt(i), who[role].nick) then who[role].avatar = players:GetPeerLocalIdAt(i) end
                end
                local avatar = who[role].avatar and level.object_by_id(who[role].avatar)
                if not (avatar and t.flat_distance(avatar:position(), db.actor:position()) < 15) then return false end
            end
            return true
        end, 120, "both avatars next to the host")

        local function send(role, step, payload)
            players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step .. "|" .. (payload or "")))
        end
        local function reply_of(role, at, what)
            local reply
            t.wait_until(function()
                local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == at then reply = text end
                return reply ~= nil
            end, 120, role .. "'s " .. what)
            return reply
        end
        -- payloads[role] per role; every send goes out before the first reply is awaited.
        local function ask(payloads, step)
            seq = seq + 1
            for role, payload in pairs(payloads) do send(role, step, payload) end
            local replies = {}
            for role in pairs(payloads) do replies[role] = reply_of(role, seq, step) end
            return replies
        end
        local function gift(role)
            local se = alife_create_item(SECTION, db.actor)
            if not se then t.fail(SECTION .. " not created") end
            items[#items + 1] = se.id
            t.wait_until(function()
                local object = level.object_by_id(se.id)
                return object and object:parent() and object:parent():id() == db.actor:id()
            end, 10, "a bandage in the host's inventory")
            players:SendGiveItem(who[role].netid, se.id)
            t.wait_until(function() return parent_of(se.id) == who[role].avatar end, 10, "a gift in " .. role .. "'s avatar")
            return se.id
        end
        local function on_host_ground(id)
            local object = level.object_by_id(id)
            return parent_of(id) == 65535 and object ~= nil and object:parent() == nil
        end

        local relay, first, second = gift("peer"), gift("peer"), gift("peer2")
        local held = ask({ peer = relay .. "," .. first, peer2 = tostring(second) }, "hold")
        if held.peer ~= "ok" or held.peer2 ~= "ok" then
            t.fail("the gifts never reached both peers: peer " .. held.peer .. ", peer2 " .. held.peer2)
        end

        -- relay
        local dropped = ask({ peer = tostring(relay) }, "drop").peer
        poll(t, function() return on_host_ground(relay) end, 10)
        t.check(dropped == "ground", "relay: on peer's ground at its id", dropped)
        t.check(on_host_ground(relay), "relay: on the host's ground at its id", tostring(parent_of(relay)))
        local seen = ask({ peer2 = tostring(relay) }, "see").peer2
        t.check(seen == relay .. "=ground", "relay: peer2 shows peer's drop on the ground at its id", seen)

        -- together
        dropped = ask({ peer = tostring(first), peer2 = tostring(second) }, "drop")
        poll(t, function() return on_host_ground(first) and on_host_ground(second) end, 15)
        t.check(dropped.peer == "ground" and dropped.peer2 == "ground", "together: each dropper's own copy on its ground",
                "peer " .. dropped.peer .. ", peer2 " .. dropped.peer2)
        t.check(on_host_ground(first) and on_host_ground(second), "together: both on the host's ground at their ids",
                string.format("%d parent %s, %d parent %s", first, tostring(parent_of(first)), second, tostring(parent_of(second))))
        local both = first .. "," .. second
        seen = ask({ peer = both, peer2 = both }, "see")
        local want = first .. "=ground," .. second .. "=ground"
        t.check(seen.peer == want and seen.peer2 == want, "together: both drops on the ground at their ids on both peers",
                "peer " .. seen.peer .. ", peer2 " .. seen.peer2)

        ask({ peer = "", peer2 = "" }, "finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local host_avatar_id = host_avatar()
        if host_avatar_id then t.cmd("xrr_goto " .. host_avatar_id) end
        players:SetPeerVar(ROLE, stamped(me))

        local last = 0
        while true do
            local seq, name, payload
            t.wait_until(function()
                local seen, step, text = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|(.*)$")
                if seen and tonumber(seen) > last then seq, name, payload = tonumber(seen), step, text end
                return seq ~= nil
            end, 300, "the host's next step")
            last = seq
            if name == "finish" then
                players:SetPeerVar(ACK, stamped(seq .. "|ok"))
                t.wait(3)
                return
            end
            local handler = handlers[name]
            if not handler then t.fail("unknown step " .. tostring(name)) end
            players:SetPeerVar(ACK, stamped(seq .. "|" .. handler(t, payload)))
        end
    end,
}
