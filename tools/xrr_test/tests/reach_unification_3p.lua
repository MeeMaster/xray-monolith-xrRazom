-- Host + two peers (-Peer -Peer2 peer2): a copy the host relays for a peer reaches the
-- same players as the host's own copy of that type.
--   steady  all ready: each player's chat, INTERACT, PEER_ANIM, tag, weapon switch, shot and
--           downed edges reach the other two and never come back; PLAYER_STATE places each avatar
--   join    peer2 rejoins; the host and peer send inside its connected-not-ready window,
--           tags and gear changes included, and peer2 judges from its own log what reached it
-- Arrivals are counted from inbound [RPC-stats] windows opened and closed by fresh lines.
local CTL     = "xrr_t_r3_ctl"      -- host -> peer: "<run>:<seq>|<step>|<payload>"
local ACK     = "xrr_t_r3_ack"      -- peer -> host: "<run>:<seq>|<reply>"
local ROLE    = "xrr_t_r3_role"     -- peer -> host: "<run>:<its -xrr_role>"
local JGO     = "xrr_t_r3_jgo"      -- host -> peer: "<run>:go" once peer2's HELLO is accepted
local JDONE   = "xrr_t_r3_jdone"    -- peer -> host: "<run>|<chats>|<interacts>|<anims>|<weapon>|<tags>|<gear>"
local EXPECT  = "xrr_t_r3_expect"   -- host -> peer2: what went out in its join window
local VERDICT = "xrr_t_r3_verdict"  -- peer2 -> host: "<run>" once it has judged

local MOTION  = "sleep_idle_0"
local NOWHERE = 65534   -- no object has this id, so an INTERACT naming it changes nothing
local LEAVING = "reach_unification_3p: leaving at step "
local BEGIN   = "] BEGIN reach_unification_3p"
local STATS   = "[xrRazom][RPC-stats]"
-- Not a bare "refused": the item-state census logs "refused=0" routinely.
local ERROR_NEEDLES = { "RELAY FAILED", "has no case on the", "declares no reach", "[PeerVar] SetPeerVar",
                        "stack trace", "FATAL", "Malformed message" }

-- Roles are the runner's -xrr_role names; peer2 is the one that rejoins.
local OTHERS = { host = { "peer", "peer2" }, peer = { "host", "peer2" }, peer2 = { "host", "peer" } }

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

local function split(text, sep)
    local out = {}
    for piece in ((text or "") .. sep):gmatch("(.-)" .. (sep:gsub("%p", "%%%0"))) do out[#out + 1] = piece end
    return out
end

local function same_nick(first, second)
    return first ~= nil and second ~= nil and first:lower() == second:lower()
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

local function first_index(lines, needle, from)
    for i = (from or 0) + 1, #lines do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

local function last_index(lines, needle)
    for i = #lines, 1, -1 do
        if lines[i]:find(needle, 1, true) then return i end
    end
end

-- Arrivals per stats name in the stats lines of (from, to]. A message the dispatch budget
-- deferred is recounted every frame it waits; its ",dN" figure takes the repeats back out.
local function inbound(lines, from, to)
    local sums = {}
    for i = (from or 0) + 1, to or #lines do
        local body = lines[i]:find(STATS, 1, true) and lines[i]:match("| (.*)$")
        if body then
            for name, count, inner in body:gmatch("([%w_]+):(%d+)%(([^%)]*)%)") do
                sums[name] = (sums[name] or 0) + tonumber(count) - tonumber(inner:match(",d(%d+)") or 0)
            end
        end
    end
    return function(name) return sums[name] or 0 end
end

-- The receiver's side of PEER_ANIM: an apply, skip or dropped-recv line naming the motion.
local function anim_receipts(lines, from, to)
    local found = {}
    for i = (from or 0) + 1, to or #lines do
        local line = lines[i]
        if line:find("[xrRazom][peer-anim]", 1, true) and line:find("'" .. MOTION .. "'", 1, true)
           and not line:find("[peer-anim] send '", 1, true) then
            found[#found + 1] = line
        end
    end
    return found
end

-- The first stats line after `after`: everything counted in later lines arrived after it.
local function fresh_stats_line(t, after, what)
    local lines, at
    t.wait_until(function()
        lines = log_lines(t)
        at = first_index(lines, STATS, after)
        return at ~= nil
    end, 30, what)
    return at, lines
end

local function eventually(t, pred, sec)
    for _ = 1, sec * 2 do
        if pred() then return true end
        t.wait(0.5)
    end
    return pred()
end

local function roster()
    local players, out = XrrPlayers(), {}
    for i = 1, players:GetPeerCount() do
        out[#out + 1] = { nick = players:GetPeerNicknameAt(i), id = players:GetPeerLocalIdAt(i) }
    end
    return out
end

local function entry_of(nick)
    for _, entry in ipairs(roster()) do
        if same_nick(entry.nick, nick) then return entry end
    end
end

local function roster_check(t, label, me, who)
    local entries, own, listed = roster(), 0, {}
    for _, entry in ipairs(entries) do
        if same_nick(entry.nick, who[me].nick) then own = own + 1 end
        for _, role in ipairs(OTHERS[me]) do
            if same_nick(entry.nick, who[role].nick) then listed[role] = true end
        end
    end
    local others = OTHERS[me]
    t.check(#entries == 2 and own == 0 and listed[others[1]] == true and listed[others[2]] == true,
            label .. ": " .. me .. " lists the other two players and no avatar of itself",
            string.format("%d entries, %d of itself, %s=%s %s=%s", #entries, own, others[1],
                          tostring(listed[others[1]]), others[2], tostring(listed[others[2]])))
end

local function rpc_stats_now()
    local ok, value = pcall(function() return get_console():get_integer("xrr_rpc_stats") end)
    return ok and tonumber(value) or 0
end

local function stats_on(t, restore)
    t.cmd("xrr_rpc_stats 1")
    t.defer(function() t.cmd("xrr_rpc_stats " .. restore) end)
end

-- Host: every campfire flip is broadcast as an INTERACT (xrr_on_campfire_toggle), which
-- lands in the same stats name as the test's own. Returns a flip counter and its stop.
local function campfire_watch()
    local seen, flips = {}, 0
    local function poll()
        for id, binder in pairs(bind_campfire.campfires_all) do
            local on = binder.campfire ~= nil and binder.campfire:is_on()
            if seen[id] ~= nil and seen[id] ~= on then flips = flips + 1 end
            seen[id] = on
        end
    end
    poll()
    RegisterScriptCallback("actor_on_update", poll)
    return function() return flips end, function() UnregisterScriptCallback("actor_on_update", poll) end
end

local function weapon_slot(firearm)
    for _, slot in ipairs({ 2, 3, 1 }) do
        local item = db.actor:item_in_slot(slot)
        if item and IsWeapon(item) and not (firearm and IsMelee(item)) then return slot end
    end
end

local function holster(t)
    db.actor:activate_slot(0)
    t.wait_until(function() return db.actor:active_item() == nil end, 10, "the weapon to go away")
    t.wait(0.5)
end

local function draw(t, slot)
    local item = db.actor:item_in_slot(slot)
    db.actor:activate_slot(slot)
    t.wait_until(function()
        local active = db.actor:active_item()
        return active ~= nil and active:id() == item:id()
    end, 10, "the weapon in slot " .. slot .. " in hand")
    t.wait(1)
end

local function tap(t, action, hold, after)
    local dik = bind_to_dik(action)
    level.press_action(dik)
    t.wait(hold)
    level.release_action(dik)
    t.wait(after)
end

-- WPN_STATE_EDGE goes out only for a reload, a bore or a knife swing
-- (xrr_on_weapon_state_switch); a draw, a holster or a firearm shot sends none.
local function swing_knife(t)
    for _, slot in ipairs({ 1, 2, 3 }) do
        local item = db.actor:item_in_slot(slot)
        if item and IsMelee(item) then
            draw(t, slot)
            tap(t, key_bindings.kWPN_FIRE, 0.15, 1.5)
            return true
        end
    end
    return false
end

local BOLT_SLOT = 6

-- kXRR_TAG is not exported to key_bindings; EGameActions puts it two past kCAM_AUTOAIM.
local function tag_action() return key_bindings.kCAM_AUTOAIM + 2 end

-- xrr_tag_keypress tags only what the crosshair hits within 0.5-400 m.
local function aim_at_ground(t)
    local yaw = -db.actor:direction():getH()
    for _, pitch in ipairs({ 0.8, -0.8 }) do
        db.actor:set_actor_direction(yaw, pitch)
        t.wait(0.3)
        local range = level.get_target_dist()
        if range >= 0.5 and range <= 20 then return range end
    end
end

-- Every press sends one PLAYER_TAG: a PLACE, or a REMOVE when its own tag is already there.
-- The press is debounced for 300 ms.
local function place_tag(t)
    if bind_to_dik(tag_action()) == 0 then
        t.log("no key bound to xrr_tag: no tag placed")
        return false
    end
    if not aim_at_ground(t) then
        t.log("nothing within 0.5-20 m under the crosshair: no tag placed")
        return false
    end
    tap(t, tag_action(), 0.1, 0.35)
    return true
end

-- Two PLAYER_EQUIPPED: the bolt's section, then none, since a bolt is never shown strapped.
-- Each state is held past one 250 ms poll_equipped tick.
local function bolt_round_trip(t)
    local bolt = db.actor:item_in_slot(BOLT_SLOT)
    if not bolt then
        t.log("the bolt slot is empty: no gear change")
        return 0
    end
    db.actor:activate_slot(BOLT_SLOT)
    t.wait_until(function()
        local active = db.actor:active_item()
        return active ~= nil and active:id() == bolt:id()
    end, 10, "the bolt in hand")
    t.wait(0.4)
    db.actor:activate_slot(0)
    t.wait_until(function() return db.actor:active_item() == nil end, 10, "the bolt to go away")
    t.wait(0.4)
    return 2
end

local function encode_spots(spots) return spots.host .. "," .. spots.peer .. "," .. spots.peer2 end

local function decode_spots(text)
    local parts = split(text, ",")
    return { host = tonumber(parts[1]), peer = tonumber(parts[2]), peer2 = tonumber(parts[3]) }
end

-- So a shot flies away from the other two players.
local function face_away(me, spots)
    local here, mid_x, mid_z = level.vertex_position(spots[me]), 0, 0
    for _, role in ipairs(OTHERS[me]) do
        local there = level.vertex_position(spots[role])
        mid_x, mid_z = mid_x + there.x / 2, mid_z + there.z / 2
    end
    db.actor:set_actor_direction(-vector():set(here.x - mid_x, 0, here.z - mid_z):normalize():getH())
end

-- One sender's batch: 3 chats, 2 INTERACTs, a PEER_ANIM, a tag, a firearm shot and reload, a
-- knife swing, and a downed enter + exit. Returns "<switched>|<edges>|<shots>|<downed>|<tagged>":
-- switched = two different slots drawn, which poll_equipped always reports.
local function act(t, me, ctx, round)
    local players = XrrPlayers()
    for i = 1, 3 do
        players:SendChat(string.format("reach test: %s round %s chat %d", me, round, i))
        t.wait(0.15)
    end
    for _ = 1, 2 do
        XrrWorld():SendInteract(NOWHERE, 0, false)
        t.wait(0.15)
    end
    players:SendPeerAnim(MOTION, 0.4, "")
    local tagged = place_tag(t) and 1 or 0

    face_away(me, ctx.spots)
    local firearm, shots, edges = false, 0, 0
    local slot = weapon_slot(true)
    if slot then
        draw(t, slot)
        firearm = true
        local item = db.actor:item_in_slot(slot)
        local before = item:get_ammo_in_magazine()
        if before > 0 then
            tap(t, key_bindings.kWPN_FIRE, 0.15, 1)
            shots = math.max(0, before - item:get_ammo_in_magazine())
        end
        -- Needs the part-empty magazine and spare ammo; the knife swing below does not.
        if shots > 0 then tap(t, key_bindings.kWPN_RELOAD, 0.1, 3) end
    end
    if swing_knife(t) then edges = 1 end
    local switched = (firearm and edges == 1) and 1 or 0
    holster(t)

    t.cmd("xrr_wounded_debug enter")
    t.wait(1.5)
    local downed = players:IsLocalWounded() and 1 or 0
    t.cmd("xrr_wounded_debug exit")
    t.cmd("xrr_wounded_debug off")
    t.wait(1)
    t.log(string.format("round %s: %s sent switched=%d edges=%d shots=%d downed=%d tagged=%d", round, me, switched,
                        edges, shots, downed, tagged))
    return string.format("%d|%d|%d|%d|%d", switched, edges, shots, downed, tagged)
end

-- Every step runs as handler(t, me, ctx, payload, seq) on its role and returns the reply.
local handlers = {}

function handlers.setup(t, me, ctx, payload)
    local parts = split(payload, "|")
    ctx.who = {
        host  = { nick = parts[1], netid = parts[4] },
        peer  = { nick = parts[2], netid = parts[5] },
        peer2 = { nick = parts[3], netid = parts[6] },
    }
    return "ok"
end

function handlers.holster(t)
    holster(t)
    return "ok"
end

function handlers.move(t, me, ctx, payload)
    ctx.spots = decode_spots(payload)
    db.actor:set_actor_position(level.vertex_position(ctx.spots[me]))
    t.wait(0.5)
    return "ok"
end

function handlers.check(t, me, ctx, payload)
    local label, text = payload:match("^([^|]*)|(.*)$")
    local spots = decode_spots(text)
    for _, role in ipairs(OTHERS[me]) do
        local want, off = level.vertex_position(spots[role]), nil
        local ok = eventually(t, function()
            local entry = entry_of(ctx.who[role].nick)
            local avatar = entry and level.object_by_id(entry.id)
            off = avatar and t.flat_distance(avatar:position(), want)
            return off ~= nil and off < 2.5
        end, 15)
        t.check(ok, string.format("%s: %s's avatar stands at its spot on %s", label, role, me),
                off and string.format("%.1f m off", off) or "no avatar")
    end
    roster_check(t, label, me, ctx.who)
    return "ok"
end

function handlers.begin(t, me, ctx)
    ctx.round_from = fresh_stats_line(t, #log_lines(t), "a stats line to open the round")
    return "ok"
end

function handlers.act(t, me, ctx, payload)
    local actor, round = payload:match("^(%w+)|(%d+)$")
    if actor ~= me then return "idle" end
    return act(t, me, ctx, round)
end

function handlers.close(t, me, ctx, payload)
    local actor, switched, edges, shots, downed, tagged, flips =
        payload:match("^(%w+)|(%d+)|(%d+)|(%d+)|(%d+)|(%d+)|(%d+)$")
    switched, edges, shots = tonumber(switched), tonumber(edges), tonumber(shots)
    downed, tagged, flips = tonumber(downed), tonumber(tagged), tonumber(flips)
    local to, lines = fresh_stats_line(t, #log_lines(t), "a stats line to close the round")
    local arrived = inbound(lines, ctx.round_from, to)
    local anims = #anim_receipts(lines, ctx.round_from, to)
    t.log(string.format("round of %s, inbound on %s: PLAYER_CHAT=%d INTERACT=%d PEER_ANIM lines=%d PLAYER_TAG=%d "
                        .. "WPN_EDGE=%d PLAYER_EQ=%d ACTOR_SHOTS=%d WOUNDED=%d", actor, me, arrived("PLAYER_CHAT"),
                        arrived("INTERACT"), anims, arrived("PLAYER_TAG"), arrived("WPN_EDGE"), arrived("PLAYER_EQ"),
                        arrived("ACTOR_SHOTS"), arrived("WOUNDED")))
    if flips > 0 then t.log(flips .. " campfire flip(s) on the host this round: INTERACT counted as at least") end
    if actor == me then
        local label = "steady " .. me .. " sends"
        t.check(arrived("PLAYER_CHAT") == 0, label .. ": none of its chats comes back", arrived("PLAYER_CHAT"))
        if flips == 0 then
            t.check(arrived("INTERACT") == 0, label .. ": none of its INTERACTs comes back", arrived("INTERACT"))
        end
        t.check(anims == 0, label .. ": its PEER_ANIM does not come back", anims .. " line(s)")
        t.check(arrived("PLAYER_TAG") == 0, label .. ": its tag does not come back", arrived("PLAYER_TAG"))
        t.check(arrived("ACTOR_SHOTS") == 0, label .. ": its shots do not come back", arrived("ACTOR_SHOTS"))
        return "ok"
    end
    local label = "steady " .. actor .. " -> " .. me
    local interacts = arrived("INTERACT")
    t.check(arrived("PLAYER_CHAT") == 3, label .. ": its 3 chats arrive", arrived("PLAYER_CHAT"))
    t.check((flips == 0 and interacts == 2) or (flips > 0 and interacts >= 2), label .. ": its 2 INTERACTs arrive",
            interacts)
    t.check(anims >= 1, label .. ": its PEER_ANIM arrives", anims .. " line(s)")
    if tagged > 0 then
        t.check(arrived("PLAYER_TAG") == 1, label .. ": its tag arrives", arrived("PLAYER_TAG"))
    end
    if edges > 0 then
        t.check(arrived("WPN_EDGE") >= 1, label .. ": its weapon-state edges arrive", arrived("WPN_EDGE"))
    end
    if switched > 0 then
        t.check(arrived("PLAYER_EQ") >= 1, label .. ": its equipment change arrives", arrived("PLAYER_EQ"))
    end
    if shots > 0 then
        t.check(arrived("ACTOR_SHOTS") >= 1, label .. ": its shots arrive", arrived("ACTOR_SHOTS"))
    end
    if downed > 0 then
        t.check(arrived("WOUNDED") >= 1, label .. ": its downed edges arrive", arrived("WOUNDED"))
    end
    return "ok"
end

-- Peer, while peer2 joins: 3 chats, 2 INTERACTs, a PEER_ANIM, a knife swing put away again,
-- 2 tags and the bolt drawn and put away, all before JDONE, which the host reads on the same
-- ordered link.
function handlers.join_arm(t)
    local players = XrrPlayers()
    t.wait_until(function() return players:GetPeerVar(JGO) == stamped("go") end, 300, "the host's cue")
    local chats, interacts = 3, 2
    for i = 1, chats do
        players:SendChat("reach test: peer join chat " .. i)
        t.wait(0.1)
    end
    for _ = 1, interacts do
        XrrWorld():SendInteract(NOWHERE, 0, false)
        t.wait(0.1)
    end
    players:SendPeerAnim(MOTION, 0.5, "")
    local weapon = swing_knife(t) and 1 or 0
    holster(t)
    local tags = 0
    for _ = 1, 2 do
        if place_tag(t) then tags = tags + 1 end
    end
    local gear = bolt_round_trip(t)
    players:SetPeerVar(JDONE, table.concat({ RUN, chats, interacts, 1, weapon, tags, gear }, "|"))
    t.log("reach_unification_3p: join burst sent")
    return "ok"
end

-- Peer2: the lag widens its join window; the rejoined VM turns it off.
function handlers.leave(t, me, ctx, payload, seq)
    t.cmd("xrr_net_sim 600")
    t.log(LEAVING .. seq .. " rpc_stats=" .. ctx.stats_restore)
    XrrNet():EndSession()
    t.cmd("disconnect")
    t.wait(1e6)   -- this VM dies; the runner reconnects from the menu
end

function handlers.scan(t, me)
    local lines = log_lines(t)
    local hits = {}
    for i = (first_index(lines, BEGIN) or 0) + 1, #lines do
        local line = lines[i]
        if not line:find("[xrr_test]", 1, true) then
            for _, needle in ipairs(ERROR_NEEDLES) do
                if line:find(needle, 1, true) then
                    hits[#hits + 1] = line
                    break
                end
            end
        end
    end
    t.check(#hits == 0, "no error lines on " .. me .. " since the test began",
            #hits .. " line(s): " .. table.concat(hits, " || ", 1, math.min(#hits, 4)))
    return "ok"
end

function handlers.finish() return "ok" end

local function sent_by(line, netid, entry)
    return line:find("from " .. netid .. " ", 1, true) ~= nil
        or (entry ~= nil and line:find("on avatar " .. entry.id .. " ", 1, true) ~= nil)
end

-- Peer2 after its rejoin: what of the join window reached it, from its own log.
local function judge_join(t)
    local players = XrrPlayers()
    local parts
    t.wait_until(function()
        parts = split(players:GetPeerVar(EXPECT), "|")
        return parts[1] == RUN
    end, 300, "the host's account of the join window")
    local valid = parts[2] == "1"
    local who = { host = { nick = parts[3] }, peer = { nick = parts[4] }, peer2 = { nick = XrrNet():GetNickName() } }
    local host_netid, peer_netid = parts[5], parts[6]
    local sent = {}
    for i = 7, 20 do sent[i] = tonumber(parts[i]) or 0 end
    local peer_chat, peer_int, peer_anim, peer_wpn = sent[7], sent[8], sent[9], sent[10]
    local host_pre_chat, host_chat, host_int, host_anim, flips = sent[11], sent[13], sent[14], sent[15], sent[16]
    local peer_tag, peer_gear, host_tag, host_gear = sent[17], sent[18], sent[19], sent[20]

    -- The join window's backlog is counted at the first dispatch after the world went live,
    -- so the second stats window after it closes the count.
    local lines, from, live, to
    t.wait_until(function()
        lines = log_lines(t)
        from = last_index(lines, LEAVING)
        live = first_index(lines, "set_game_loaded(true)", from)
        local first_window = live and first_index(lines, STATS, live)
        to = first_window and first_index(lines, STATS, first_window)
        return to ~= nil
    end, 60, "two stats windows after the rejoined world went live")

    local arrived = inbound(lines, from, to)
    local host_entry, peer_entry = entry_of(who.host.nick), entry_of(who.peer.nick)
    local from_peer, from_host, other = 0, 0, 0
    for _, line in ipairs(anim_receipts(lines, from, to)) do
        if sent_by(line, peer_netid, peer_entry) then from_peer = from_peer + 1
        elseif sent_by(line, host_netid, host_entry) then from_host = from_host + 1
        else other = other + 1 end
    end
    for i = from + 1, to do
        if #lines[i] >= 4000 and lines[i]:find(STATS, 1, true) then
            t.log("a stats line since the rejoin reached the 4096-character cap: its rare names may be missing")
        end
    end
    t.log(string.format("join window, sent: host chat %d before the world subscription + %d after, INTERACT 1 + %d, "
                        .. "PEER_ANIM %d, tag %d, gear %d; peer chat %d, INTERACT %d, PEER_ANIM %d, weapon %d, tag %d, "
                        .. "gear %d; campfire flips %d", host_pre_chat, host_chat, host_int, host_anim, host_tag,
                        host_gear, peer_chat, peer_int, peer_anim, peer_wpn, peer_tag, peer_gear, flips))
    t.log(string.format("join window, inbound since the rejoin: PLAYER_CHAT=%d INTERACT=%d PLAYER_TAG=%d WPN_EDGE=%d "
                        .. "PLAYER_EQ=%d PLAYER_ST=%d; PEER_ANIM lines from peer=%d host=%d other=%d; %s",
                        arrived("PLAYER_CHAT"), arrived("INTERACT"), arrived("PLAYER_TAG"), arrived("WPN_EDGE"),
                        arrived("PLAYER_EQ"), arrived("PLAYER_ST"), from_peer, from_host, other, lines[live]))

    roster_check(t, "join", "peer2", who)
    if not t.check(valid, "join: the host and peer sent inside this peer's connected-not-ready window",
                   "the host's account: " .. table.concat(parts, "|")) then
        return
    end
    local chat, interact = arrived("PLAYER_CHAT"), arrived("INTERACT")
    t.check(chat >= peer_chat, "join: the peer's relayed chats reached the joining peer",
            chat .. " arrived, the peer sent " .. peer_chat)
    t.check(chat >= peer_chat + host_chat, "join: the host's chats from its subscribed window reached it",
            chat .. " arrived, the peer sent " .. peer_chat .. " and the host " .. host_chat)
    t.check(chat == peer_chat + host_chat + host_pre_chat,
            "join: the host's chat from before its world subscription reached it",
            chat .. " arrived of " .. (peer_chat + host_chat + host_pre_chat))
    local tag, gear = arrived("PLAYER_TAG"), arrived("PLAYER_EQ")
    t.check(peer_tag > 0 and host_tag > 0, "join: the host and peer each placed a tag in the window",
            "the peer " .. peer_tag .. ", the host " .. host_tag)
    t.check(tag >= peer_tag, "join: the peer's relayed tags reached the joining peer",
            tag .. " arrived, the peer sent " .. peer_tag)
    t.check(tag >= peer_tag + host_tag, "join: the host's tag from its subscribed window reached it",
            tag .. " arrived, the peer sent " .. peer_tag .. " and the host " .. host_tag)
    t.check(tag == peer_tag + host_tag, "join: no other tag reached it", tag .. " arrived of " .. (peer_tag + host_tag))
    -- At most one more arrives: the host's send_full seed when it spawns this peer's avatar.
    t.check(peer_gear > 0 and host_gear > 0, "join: the host and peer each changed gear in the window",
            "the peer " .. peer_gear .. ", the host " .. host_gear)
    t.check(gear >= peer_gear, "join: the peer's relayed gear changes reached the joining peer",
            gear .. " arrived, the peer sent " .. peer_gear)
    t.check(gear >= peer_gear + host_gear, "join: the host's gear changes from its subscribed window reached it",
            gear .. " arrived, the peer sent " .. peer_gear .. " and the host " .. host_gear)
    if flips > 0 then
        t.log("join: INTERACT not judged, " .. flips .. " campfire flip(s) on the host shared its stats name")
    else
        t.check(interact >= peer_int, "join: the peer's relayed INTERACTs reached the world-subscribed peer",
                interact .. " arrived, the peer sent " .. peer_int)
        t.check(interact >= peer_int + host_int, "join: the host's INTERACT from its subscribed window reached it",
                interact .. " arrived, the peer sent " .. peer_int .. " and the host " .. host_int)
        t.check(interact <= peer_int + host_int, "join: no INTERACT reached it before its world subscription",
                interact .. " arrived, at most " .. (peer_int + host_int) .. " were sent after it")
    end
    t.check(from_peer == 0, "join: the peer's PEER_ANIM from the window did not reach it", from_peer .. " line(s)")
    t.check(from_host == 0, "join: the host's PEER_ANIM from the window did not reach it", from_host .. " line(s)")
    if peer_wpn > 0 then
        t.check(arrived("WPN_EDGE") == 0, "join: the peer's weapon edges from the window did not reach it",
                arrived("WPN_EDGE"))
    end
end

local function send_step(ctx, role, name, payload)
    XrrPlayers():SetPeerVarOf(ctx.who[role].nick, CTL, stamped(ctx.seq .. "|" .. name .. "|" .. payload))
end

local function wait_ack(t, ctx, role, seq, what)
    local nick, reply = ctx.who[role].nick, nil
    t.wait_until(function()
        local seen, text = (unstamp(XrrPlayers():GetPeerVarOf(nick, ACK)) or ""):match("^(%d+)|(.*)$")
        if seen and tonumber(seen) == seq then reply = text end
        return reply ~= nil
    end, 240, role .. "'s " .. what)
    return reply
end

-- Host: runs `name` on all three roles, the host's part first, and returns the replies.
local function step_all(t, ctx, name, payload)
    ctx.seq = ctx.seq + 1
    send_step(ctx, "peer", name, payload)
    send_step(ctx, "peer2", name, payload)
    local replies = { host = handlers[name](t, "host", ctx, payload, ctx.seq) }
    replies.peer = wait_ack(t, ctx, "peer", ctx.seq, name)
    replies.peer2 = wait_ack(t, ctx, "peer2", ctx.seq, name)
    return replies
end

local function place_sets(t)
    local home = db.actor:level_vertex_id()
    local function toward(x, z, dist)
        return level.vertex_in_direction(home, vector():set(x, 0, z):normalize(), dist)
    end
    local sets = {
        { host = home,             peer = toward(1, 0, 7), peer2 = toward(-1, 0, 7) },
        { host = toward(0, -1, 6), peer = toward(1, 1, 9), peer2 = toward(-1, 1, 9) },
    }
    for number, set in ipairs(sets) do
        for _, pair in ipairs({ { "host", "peer" }, { "host", "peer2" }, { "peer", "peer2" } }) do
            local apart = t.flat_distance(level.vertex_position(set[pair[1]]), level.vertex_position(set[pair[2]]))
            if apart < 4 then
                t.fail(string.format("placement %d: %s and %s only %.1f m apart", number, pair[1], pair[2], apart))
            end
        end
    end
    return sets
end

-- Host: peer2 leaves and rejoins. The two hooks bound its window: OnPlayerConnected runs
-- after the HELLO registered it and before LOAD_LEVEL subscribed it to the world;
-- OnClientReady runs in the CLIENT_READY handler that makes it ready.
local function host_join(t, ctx)
    local players = XrrPlayers()
    local peer, peer2 = ctx.who.peer, ctx.who.peer2
    for _, key in ipairs({ EXPECT, VERDICT, JGO, JDONE }) do
        players:SetPeerVarOf(peer.nick, key, "")
        players:SetPeerVarOf(peer2.nick, key, "")
    end

    local window = {}
    local connected, ready = _G.OnPlayerConnected, _G.OnClientReady
    local function unhook() _G.OnPlayerConnected, _G.OnClientReady = connected, ready end
    t.defer(unhook)
    _G.OnPlayerConnected = function(netid, nick, ...)
        if window.open or not same_nick(nick, peer2.nick) then return connected(netid, nick, ...) end
        players:SendChat("reach test: host join chat 0")
        XrrWorld():SendInteract(NOWHERE, 0, false)
        local ok, err = pcall(connected, netid, nick, ...)
        if not ok then t.log("the wrapped OnPlayerConnected raised: " .. tostring(err)) end
        players:SetPeerVarOf(peer.nick, JGO, stamped("go"))
        window.open = true
    end
    _G.OnClientReady = function(netid, nick, ...)
        if window.open and not window.ready and same_nick(nick, peer2.nick) then
            window.ready = true
            window.peer_done = split(players:GetPeerVarOf(peer.nick, JDONE), "|")[1] == RUN
            window.host_done = window.burst_done == true
        end
        return ready(netid, nick, ...)
    end

    local flips, stop_watch = campfire_watch()
    t.defer(stop_watch)
    ctx.seq = ctx.seq + 1
    local arm_seq = ctx.seq
    send_step(ctx, "peer", "join_arm", "")
    ctx.seq = ctx.seq + 1
    send_step(ctx, "peer2", "leave", "")
    t.wait_until(function() return entry_of(peer2.nick) == nil end, 120, "peer2 to leave")
    -- Stored, not pushed: the rejoin must not run the leave again.
    players:SetPeerVarOf(peer2.nick, CTL, "")

    t.wait_until(function() return window.open end, 300, "peer2's HELLO to be accepted")
    local chats, interacts, anims = 0, 0, 0
    for i = 1, 2 do
        if not window.ready then
            players:SendChat("reach test: host join chat " .. i)
            chats = chats + 1
        end
        t.wait(0.1)
    end
    if not window.ready then
        XrrWorld():SendInteract(NOWHERE, 0, false)
        interacts = 1
    end
    if not window.ready then
        players:SendPeerAnim(MOTION, 0.5, "")
        anims = 1
    end
    local tags, gear = 0, 0
    if not window.ready and place_tag(t) then tags = 1 end
    if not window.ready then gear = bolt_round_trip(t) end
    window.burst_done = true
    t.log(string.format("reach_unification_3p: host join burst sent, chat %d INTERACT %d PEER_ANIM %d tag %d gear %d",
                        chats, interacts, anims, tags, gear))

    t.wait_until(function() return window.ready end, 300, "peer2's CLIENT_READY")
    wait_ack(t, ctx, "peer", arm_seq, "join burst")
    local done = split(players:GetPeerVarOf(peer.nick, JDONE), "|")
    t.wait_until(function()
        local entry = entry_of(peer2.nick)
        return entry ~= nil and level.object_by_id(entry.id) ~= nil
    end, 120, "peer2's avatar")
    local valid = window.peer_done and window.host_done
    t.check(valid, "join: the host and peer sent inside peer2's connected-not-ready window",
            string.format("peer done before ready=%s, host done before ready=%s",
                          tostring(window.peer_done), tostring(window.host_done)))
    players:SetPeerVarOf(peer2.nick, EXPECT, table.concat({ RUN, valid and 1 or 0, ctx.who.host.nick, peer.nick,
        ctx.who.host.netid, peer.netid, done[2] or 0, done[3] or 0, done[4] or 0, done[5] or 0,
        1, 1, chats, interacts, anims, flips(), done[6] or 0, done[7] or 0, tags, gear }, "|"))
    local told = flips()
    t.wait_until(function() return players:GetPeerVarOf(peer2.nick, VERDICT) == RUN end, 300, "peer2's verdict")
    unhook()
    stop_watch()
    if flips() > told then
        t.log((flips() - told) .. " campfire flip(s) while peer2 counted: its INTERACT verdict may be off by that many")
    end
end

local function peer_loop(t, me, ctx, after_seq)
    local players = XrrPlayers()
    local last = after_seq
    while true do
        local seq, name, payload
        t.wait_until(function()
            local seen, step, text = (unstamp(players:GetPeerVar(CTL)) or ""):match("^(%d+)|([^|]*)|(.*)$")
            if seen and tonumber(seen) > last then seq, name, payload = tonumber(seen), step, text end
            return seq ~= nil
        end, 600, "the host's next step")
        last = seq
        local handler = handlers[name]
        if not handler then t.fail("unknown step " .. tostring(name)) end
        players:SetPeerVar(ACK, stamped(seq .. "|" .. handler(t, me, ctx, payload, seq)))
        if name == "finish" then return end
    end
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
        stats_on(t, rpc_stats_now())
        t.defer(function() t.cmd("xrr_wounded_debug off") end)

        local ctx = { seq = 0, who = { host = { nick = XrrNet():GetNickName(), netid = XrrNet():GetMySNETID() } } }
        t.wait_until(function()
            for i = 1, players:GetPeerCount() do
                local nick = players:GetPeerNicknameAt(i)
                local role = unstamp(players:GetPeerVarOf(nick, ROLE))
                if role == "peer" or role == "peer2" then
                    ctx.who[role] = { nick = nick, netid = players:GetPeerNetidAt(i) }
                end
            end
            return ctx.who.peer ~= nil and ctx.who.peer2 ~= nil
        end, 120, "both peers to name their role")
        t.defer(function()
            for _, role in ipairs({ "peer", "peer2" }) do
                for _, key in ipairs({ CTL, ACK, ROLE, JGO, JDONE, EXPECT, VERDICT }) do
                    players:SetPeerVarOf(ctx.who[role].nick, key, "")
                end
            end
        end)
        local who = ctx.who
        t.log(string.format("roles: host=%s peer=%s peer2=%s", who.host.nick, who.peer.nick, who.peer2.nick))
        step_all(t, ctx, "setup", table.concat({ who.host.nick, who.peer.nick, who.peer2.nick,
                                                 who.host.netid, who.peer.netid, who.peer2.netid }, "|"))
        t.clear_hostiles(30)
        step_all(t, ctx, "holster", "")

        for number, set in ipairs(place_sets(t)) do
            local spots = encode_spots(set)
            step_all(t, ctx, "move", spots)
            t.wait(2)
            step_all(t, ctx, "check", "placement " .. number .. "|" .. spots)
        end

        for round, actor in ipairs({ "host", "peer", "peer2" }) do
            step_all(t, ctx, "begin", actor)
            local flips, stop = campfire_watch()
            t.defer(stop)
            local replies = step_all(t, ctx, "act", actor .. "|" .. round)
            t.wait(2)
            step_all(t, ctx, "close", actor .. "|" .. replies[actor] .. "|" .. flips())
            stop()
        end

        host_join(t, ctx)
        step_all(t, ctx, "scan", "")
        step_all(t, ctx, "finish", "")
    end,

    peer = function(t)
        local players = XrrPlayers()
        local me = cli_arg("xrr_role")
        if not OTHERS[me or ""] or me == "host" then t.fail("run as peer or peer2, not " .. tostring(me)) end
        t.defer(function() t.cmd("xrr_wounded_debug off") end)
        local ctx = {}
        local lines = log_lines(t)
        local left = last_index(lines, LEAVING)
        if left then
            local seq, restore = lines[left]:match("leaving at step (%d+) rpc_stats=(%d+)")
            t.cmd("xrr_net_sim off")
            stats_on(t, restore)
            judge_join(t)
            players:SetPeerVar(VERDICT, RUN)
            return peer_loop(t, me, ctx, tonumber(seq))
        end
        ctx.stats_restore = rpc_stats_now()
        stats_on(t, ctx.stats_restore)
        players:SetPeerVar(ROLE, stamped(me))
        peer_loop(t, me, ctx, 0)
    end,
}
