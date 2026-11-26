-- Host + two peers (-Peer -Peer2 peer2), save "test_place": MAP_SPOT_DELTA stash removes with two peers.
--   P  all Ready: peer deploys a backpack stash and packs it up by unmarking it, the call the last take
--      from an inv_backpack box makes (actor_on_item_take_from_box). The host removes and releases it and
--      fans the remove out; the mark is gone everywhere, peer gets its backpack back once, peer2 none.
--   H  peer2 leaves and rejoins with its CLIENT_READY held; inside the hold the host unmarks a treasure
--      box both peers had marked. peer (Ready) loses the mark; peer2 receives the remove once in its
--      rejoined world. A rejoined world starts with no marks, so peer2's receipt is the judged fact.
local CTL  = "xrr_t_sr3_ctl"    -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK  = "xrr_t_sr3_ack"    -- peer -> host: "<run>:<seq>|<reply>"
local ROLE = "xrr_t_sr3_role"   -- peer -> host: "<run>:<its -xrr_role>"
local KEYS = { CTL, ACK, ROLE }

local SPOT      = "treasure"
local STASH     = "inv_backpack"
local BACKPACK  = "itm_backpack"
local HOLD_FRAMES = 20000

local LEAVING   = "stash_remove_two_peers_3p: leaving at step "
local HOLD_ON   = "[xrRazom][test] CLIENT_READY hold on"
local HELD      = "[xrRazom][test] CLIENT_READY from peer "
local HOLD_OFF  = "[xrRazom][test] CLIENT_READY hold off"
local PROCESSED = "[xrRazom][Server] Client ready: id="
local function recv_needle(id)     return "[xrRazom][PDA] MAP_SPOT_DELTA STASH_REMOVE srv=" .. id .. " spot=" .. SPOT .. " " end
local function placed_needle(id)   return "apply_stash_add: placed host=" .. id .. " spot=" .. SPOT .. " " end
local function removed_needle(id)  return "apply_stash_remove: marker removed host=" .. id .. " spot=" .. SPOT end
local function sent_up_needle(id)  return "[xrRazom][PDA] send PEER_STASH_REMOVE host_id=" .. id .. " spot=" .. SPOT end
local function host_sent_needle(id) return "[xrRazom][PDA] send STASH_REMOVE srv=" .. id .. " spot=" .. SPOT .. " " end
local RETURNED = "[xrRazom][PDA] stash backpack returned: section=" .. BACKPACK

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

-- Skips the test's own lines: they quote the lines they report.
local function first_after(lines, from, needle)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) and not lines[i]:find("[xrr_test]", 1, true) then return i end
    end
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function count_after(lines, from, needle)
    local count, at = 0, from or 0
    while true do
        at = first_after(lines, at, needle)
        if not at then return count end
        count = count + 1
    end
end

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
end

local function avatar_of(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return level.object_by_id(players:GetPeerLocalIdAt(i)) end
    end
end

local function listed(nick)
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if same_nick(players:GetPeerNicknameAt(i), nick) then return true end
    end
    return false
end

local function has_spot(id) return id ~= nil and level.map_has_object_spot(id, SPOT) ~= 0 end

local function backpacks()
    local count = 0
    db.actor:iterate_inventory(function(_, item)
        if item:section() == BACKPACK then count = count + 1 end
    end, db.actor)
    return count
end

local function parse(reply)
    local out = {}
    for key, value in (reply or ""):gmatch("([%w_]+)=([%w_]+)") do out[key] = tonumber(value) or value end
    return out
end

-- An unmarked treasure box on this level; non-creatures ride the join cut.
local function unmarked_box_here()
    local graph = game_graph()
    local here = graph:vertex(db.actor:game_vertex_id()):level_id()
    for id in pairs(treasure_manager.caches or {}) do
        local se = alife_object(id)
        if se and graph:vertex(se.m_game_vertex_id):level_id() == here and not has_spot(id) then return id end
    end
end

-- Peer steps
local handlers = {}

function handlers.deploy(t, ctx)
    local actor = db.actor
    local pos = vector():set(actor:position()):add(actor:direction():mul(2))
    XrrWorld():SendPeerStashDeploy(STASH, pos.x, pos.y, pos.z, level.vertex_id(pos), actor:game_vertex_id(),
                                   "xrr_test packed stash", SPOT, BACKPACK)
    return "ok"
end

function handlers.seen(t, ctx, payload)
    local id = tonumber(payload)
    local lines
    t.wait_until(function()
        lines = log_lines(t)
        return has_spot(id) and first_after(lines, 0, placed_needle(id)) ~= nil
    end, 60, "the stash mark on " .. tostring(id))
    return "ok"
end

function handlers.mark(t, ctx)
    ctx.mark = #log_lines(t)
    ctx.backpacks = backpacks()
    return "ok"
end

function handlers.packup(t, ctx, payload)
    level.map_remove_object_spot(tonumber(payload), SPOT)
    return "ok"
end

-- What of `id`'s removal reached this peer since its mark.
function handlers.judge(t, ctx, payload)
    local id = tonumber(payload)
    t.wait(3)
    local lines = log_lines(t)
    if count_after(lines, ctx.mark, RETURNED) > 0 then
        t.wait_until(function() return backpacks() > ctx.backpacks end, 10, "the returned backpack in the inventory")
    end
    return string.format("present=%s recv=%d removed=%d sent_up=%d returned=%d backpacks=%d",
        tostring(has_spot(id)), count_after(lines, ctx.mark, recv_needle(id)), count_after(lines, ctx.mark, removed_needle(id)),
        count_after(lines, ctx.mark, sent_up_needle(id)), count_after(lines, ctx.mark, RETURNED), backpacks() - ctx.backpacks)
end

function handlers.leave(t, ctx, payload, seq)
    t.log(LEAVING .. seq .. " box=" .. payload)
    XrrNet():EndSession()
    t.cmd("disconnect")
    t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
end

function handlers.rejoined(t, ctx)
    return ctx.rejoin_verdict or "not rejoined"
end

function handlers.finish(t, ctx)
    -- The returned backpack is this test's; the host's gift path is not.
    local extra = (ctx.backpacks_at_start and backpacks() - ctx.backpacks_at_start) or 0
    db.actor:iterate_inventory(function(_, item)
        if extra > 0 and item:section() == BACKPACK then
            alife_release_id(item:id())
            extra = extra - 1
        end
    end, db.actor)
    return "ok"
end

local function peer_loop(t, ctx, after_seq)
    local players = XrrPlayers()
    local last = after_seq
    while true do
        local seq, name, payload
        t.wait_until(function()
            local seen, step, text = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|(.*)$")
            if seen and tonumber(seen) > last then seq, name, payload = tonumber(seen), step, text end
            return seq ~= nil
        end, 400, "the host's next step")
        last = seq
        local handler = handlers[name]
        if not handler then t.fail("unknown step " .. tostring(name)) end
        players:SetPeerVar(ACK, stamped(seq .. "|" .. handler(t, ctx, payload, seq)))
        if name == "finish" then
            t.wait(6)
            return
        end
    end
end

local function judge_rejoin(t, from, id)
    local lines
    t.wait_until(function()
        lines = log_lines(t)
        return first_after(lines, from, "[xrRazom][PDA] JOIN_STASH_SPOTS recv: count=") ~= nil
    end, 180, "the rejoin's stash bulk")
    t.wait(3)   -- a parked add lands on the stash tick
    lines = log_lines(t)
    local load = first_after(lines, from, "[xrRazom] LOAD_LEVEL | target=")
    local recv = first_after(lines, from, recv_needle(id))
    local bulk = first_after(lines, from, "[xrRazom][PDA] JOIN_STASH_SPOTS recv: count=")
    t.log("stash_remove_two_peers_3p: rejoin order: " .. (load and lines[load] or "no LOAD_LEVEL") .. " || "
          .. (recv and lines[recv] or "no receipt") .. " || " .. lines[bulk])
    return string.format("recv=%d after_load=%s placed=%d present=%s", count_after(lines, from, recv_needle(id)),
        tostring(load ~= nil and recv ~= nil and load < recv), count_after(lines, from, placed_needle(id)),
        tostring(has_spot(id)))
end

return {
    save         = "test_place",
    timeout      = 900,
    join_timeout = 600,
    reloads      = true,

    host = function(t)
        local peers = tonumber(cli_arg("xrr_peers"))
        if peers ~= 2 then t.fail("needs two peers (-Peer -Peer2 peer2), launched with " .. tostring(peers)) end
        local players = XrrPlayers()
        local who, seq = {}, 0

        t.wait_until(function()
            for i = 1, players:GetPeerCount() do
                local nick = players:GetPeerNicknameAt(i)
                local role = unstamp(players:GetPeerVarOf(nick, ROLE))
                if role == "peer" or role == "peer2" then who[role] = { nick = nick, netid = players:GetPeerNetidAt(i) } end
            end
            return who.peer ~= nil and who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.wait_until(function() return avatar_of(who.peer.nick) and avatar_of(who.peer2.nick) end, 90, "both avatars")
        t.log(string.format("roles: peer=%s (%s) peer2=%s (%s)", who.peer.nick, who.peer.netid,
                            who.peer2.nick, who.peer2.netid))

        local m_data = alife_storage_manager.get_state()
        local stash, box
        t.defer(function()
            t.cmd("xrr_test_hold_client_ready 0")
            for _, id in ipairs({ stash, box }) do
                if id and has_spot(id) then level.map_remove_object_spot(id, SPOT) end
            end
            if stash then
                if m_data.player_created_stashes then m_data.player_created_stashes[stash] = nil end
                if alife_object(stash) then alife_release_id(stash) end
            end
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs(KEYS) do players:SetPeerVarOf(who[role].nick, key, "") end
            end
        end)

        local function send(role, step, payload)
            players:SetPeerVarOf(who[role].nick, CTL, stamped(seq .. "|" .. step .. "|" .. (payload or "")))
        end
        local function reply_of(role, at, what)
            local reply
            t.wait_until(function()
                local seen, text = (unstamp(players:GetPeerVarOf(who[role].nick, ACK)) or ""):match("^(%d+)|(.*)$")
                if seen and tonumber(seen) == at then reply = text end
                return reply ~= nil
            end, 240, role .. "'s " .. what)
            return reply
        end
        local function ask(roles, step, payload)
            seq = seq + 1
            for _, role in ipairs(roles) do send(role, step, payload) end
            local replies = {}
            for _, role in ipairs(roles) do replies[role] = reply_of(role, seq, step) end
            return replies
        end
        local BOTH = { "peer", "peer2" }

        -- P
        local before = {}
        for id in pairs(m_data.player_created_stashes or {}) do before[id] = true end
        ask({ "peer" }, "deploy")
        t.wait_until(function()
            for id, section in pairs(m_data.player_created_stashes or {}) do
                if not before[id] and section == BACKPACK then stash = id return true end
            end
            return false
        end, 30, "peer's stash deployed on the host")
        t.wait_until(function() return has_spot(stash) end, 10, "the stash mark on the host")
        t.log("stash_remove_two_peers_3p: P stash " .. stash)
        ask(BOTH, "seen", stash)
        ask(BOTH, "mark")
        local mark = #log_lines(t)
        ask({ "peer" }, "packup", stash)
        local lines
        t.wait_until(function()
            lines = log_lines(t)
            return first_after(lines, mark, "[xrRazom][PDA] host: peer removed stash host_id=" .. stash .. " spot=" .. SPOT) ~= nil
        end, 30, "the host's pack-up of peer's stash")
        t.wait_until(function() return alife_object(stash) == nil end, 10, "the stash released on the host")
        local handled = first_after(lines, mark, "[xrRazom][PDA] host: peer removed stash host_id=" .. stash .. " spot=" .. SPOT)
        t.check(lines[handled]:find("item=" .. BACKPACK, 1, true) ~= nil and not has_spot(stash),
                "P: the host unmarked and released peer's stash, naming its backpack", lines[handled])
        t.check(count_after(lines, mark, host_sent_needle(stash) .. "item=" .. BACKPACK) == 1,
                "P: the host fanned one remove out", tostring(count_after(lines, mark, host_sent_needle(stash))))
        local replies = ask(BOTH, "judge", stash)
        t.log("stash_remove_two_peers_3p: P peer " .. replies.peer .. " | peer2 " .. replies.peer2)
        local origin, other = parse(replies.peer), parse(replies.peer2)
        t.check(origin.sent_up == 1 and other.sent_up == 0, "P: only peer sent the pack-up up",
                string.format("peer=%s peer2=%s", tostring(origin.sent_up), tostring(other.sent_up)))
        t.check(origin.recv == 1 and other.recv == 1, "P: the remove reached both peers once, the originator included",
                string.format("peer=%s peer2=%s", tostring(origin.recv), tostring(other.recv)))
        t.check(origin.present == "false" and other.present == "false", "P: the mark is gone on both peers",
                string.format("peer=%s peer2=%s", tostring(origin.present), tostring(other.present)))
        t.check(other.removed == 1, "P: peer2 removed its tracked mark on the host's remove", tostring(other.removed))
        t.check(origin.returned == 1 and origin.backpacks == 1, "P: peer got its backpack back once",
                string.format("returned=%s backpacks=%s", tostring(origin.returned), tostring(origin.backpacks)))
        t.check(other.returned == 0 and other.backpacks == 0, "P: peer2 got no backpack",
                string.format("returned=%s backpacks=%s", tostring(other.returned), tostring(other.backpacks)))

        -- H
        box = unmarked_box_here()
        if not box then t.fail("no unmarked treasure box on this level in this save") end
        level.map_add_object_spot_ser(box, SPOT, "xrr_test held stash")
        ask(BOTH, "seen", box)
        ask({ "peer" }, "mark")
        mark = #log_lines(t)
        t.cmd("xrr_test_hold_client_ready " .. HOLD_FRAMES)
        t.wait_until(function() return first_after(log_lines(t), mark, HOLD_ON) ~= nil end, 10,
                     "the CLIENT_READY hold (is the hook registered?)")
        seq = seq + 1
        send("peer2", "leave", tostring(box))
        t.wait_until(function() return not listed(who.peer2.nick) end, 120, "peer2 to leave")
        -- Stored, not pushed: the rejoin must not run the leave again.
        players:SetPeerVarOf(who.peer2.nick, CTL, "")

        local held
        t.wait_until(function()
            lines = log_lines(t)
            held = first_after(lines, mark, HELD .. who.peer2.netid .. " held until frame ")
            return held ~= nil
        end, 300, "peer2's rejoin CLIENT_READY held")
        local peer_ready = avatar_of(who.peer.nick) ~= nil
        local peer2_avatar = avatar_of(who.peer2.nick) ~= nil
        local processed_before = first_after(lines, mark, PROCESSED .. who.peer2.netid .. " ") ~= nil
        level.map_remove_object_spot(box, SPOT)
        local sent
        t.wait_until(function()
            lines = log_lines(t)
            sent = first_after(lines, held, host_sent_needle(box))
            return sent ~= nil
        end, 10, "the host's remove of " .. box)
        t.check(peer_ready, "H: peer was Ready when the remove went out", tostring(peer_ready))
        t.check(not peer2_avatar and not processed_before, "H: peer2 was not Ready when the remove went out",
                string.format("avatar=%s processed=%s", tostring(peer2_avatar), tostring(processed_before)))
        local judged = ask({ "peer" }, "judge", box).peer
        t.log("stash_remove_two_peers_3p: H peer " .. judged)
        local ready = parse(judged)
        t.check(ready.recv == 1 and ready.removed == 1 and ready.present == "false",
                "H: the Ready peer received the remove once and lost the mark", judged)

        t.cmd("xrr_test_hold_client_ready 0")
        t.wait_until(function() return avatar_of(who.peer2.nick) ~= nil end, 180, "peer2's avatar after the release")
        lines = log_lines(t)
        local released = first_after(lines, sent, HOLD_OFF)
        local processed = first_after(lines, mark, PROCESSED .. who.peer2.netid .. " ")
        t.check(released and processed and sent < released and released < processed,
                "H: the remove went out inside the hold, peer2's CLIENT_READY was processed after it",
                string.format("held=%s sent=%s released=%s processed=%s", tostring(held), tostring(sent),
                              tostring(released), tostring(processed)))
        local rejoin = ask({ "peer2" }, "rejoined").peer2
        t.log("stash_remove_two_peers_3p: H peer2 " .. rejoin)
        local late = parse(rejoin)
        t.check(late.recv == 1 and late.after_load == "true", "H: peer2 received the remove once, after its rejoin's LOAD_LEVEL",
                rejoin)
        t.check(late.placed == 0 and late.present == "false", "H: peer2's rejoined world has no mark for the box", rejoin)

        ask(BOTH, "finish")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if me ~= "peer" and me ~= "peer2" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        local ctx = {}
        local lines = log_lines(t)
        local left = last_index(lines, LEAVING)
        if left then
            local seq, box = lines[left]:match("leaving at step (%d+) box=(%d+)")
            ctx.rejoin_verdict = judge_rejoin(t, left, tonumber(box))
            return peer_loop(t, ctx, tonumber(seq))
        end
        ctx.backpacks_at_start = backpacks()
        players:SetPeerVar(ROLE, stamped(me))
        peer_loop(t, ctx, 0)
    end,
}
