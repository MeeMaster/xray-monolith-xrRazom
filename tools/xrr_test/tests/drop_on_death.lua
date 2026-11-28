-- Host + peer: a peer's death drops its active-slot weapon (CActor::Die → UpdateDropTasks) as a
-- routed drop; the weapon ends on the ground at its id on both machines, out of the dead avatar.
-- If the drain finds the dead actor no longer the current entity it drops the request and the
-- weapon stays held: the peer's report then says "held" with its unsent-line count.
-- The dead peer gets no actor_on_update, so its report and quit run from a level.add_call,
-- and this test ends the launch: run it alone or last.
local ARMED = "xrr_t_dod_armed"   -- peer -> host: "<slot>:<id>:<section>" once drawn
local DIE   = "xrr_t_dod_die"     -- host -> peer: "1" once the avatar holds it
local LOCAL = "xrr_t_dod_local"   -- peer -> host: its copy after the death
local SEEN  = "xrr_t_dod_seen"    -- host -> peer: "1" once judged; the peer quits on it
local REPORT_SEC, QUIT_SEC = 20, 90

local function peer_slot()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i) end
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

local function copy_state(id)
    local object = level.object_by_id(id)
    if not object then return "gone" end
    local parent = object:parent()
    if not parent then return "ground" end
    if parent:id() == db.actor:id() then return "held" end
    return "parent " .. parent:id()
end

-- No t.wait here: it runs from the add_call. Lines older than a few frames are on disk.
local function count_lines(needle)
    flush()
    local file = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not file then return -1 end
    local count = 0
    for line in file:lines() do
        if line:find(needle, 1, true) then count = count + 1 end
    end
    file:close()
    return count
end

local spec = {
    save    = "29",
    timeout = 240,
}

spec.host = function(t)
    local players = XrrPlayers()
    local nick, avatar
    t.wait_until(function()
        nick, avatar = peer_slot()
        return nick and nick ~= "" and avatar and level.object_by_id(avatar)
    end, 90, "the peer's avatar")
    local function say(key, value) players:SetPeerVarOf(nick, key, value) end
    local function hear(key) return players:GetPeerVarOf(nick, key) end
    t.defer(function()
        for _, key in ipairs({ ARMED, DIE, LOCAL, SEEN }) do say(key, "") end
    end)

    local slot, id, section
    t.wait_until(function()
        local slot_text, id_text, section_text = hear(ARMED):match("^(%d+):(%d+):(.+)$")
        slot, id, section = tonumber(slot_text), tonumber(id_text), section_text
        return id ~= nil
    end, 90, "the peer's drawn weapon")
    t.wait_until(function() return parent_of(id) == avatar end, 20, "the weapon in the avatar")
    local av = level.object_by_id(avatar)
    t.wait_until(function()
        local active = av:active_item()
        return active ~= nil and active:id() == id
    end, 20, "the weapon drawn on the avatar")

    say(DIE, "1")
    t.wait_until(function()
        local body = level.object_by_id(avatar)
        return body ~= nil and not body:alive()
    end, 60, "the peer's avatar to die")
    local limit = time_global() + REPORT_SEC * 1000
    t.wait_until(function() return parent_of(id) ~= avatar or time_global() > limit end, REPORT_SEC + 5,
                 "the weapon's fate on the host")
    t.wait(3)
    local host_parent = parent_of(id)
    local landed = alife_object(id)
    limit = time_global() + 30000
    t.wait_until(function() return hear(LOCAL) ~= "" or time_global() > limit end, 35, "the dead peer's report")
    local peer_copy = hear(LOCAL)
    t.log(string.format("drop_on_death: slot %d %s(%d): host parent %s, the peer's copy %s",
                        slot, section, id, tostring(host_parent), peer_copy ~= "" and peer_copy or "unreported"))
    local still_held = host_parent == avatar and peer_copy:find("^held") ~= nil
    t.check(host_parent == 65535 and landed and landed:section_name() == section,
            "the dead peer's active weapon leaves its avatar for the ground at its id on the host",
            still_held and ("still held on both: the death's drop never landed (" .. peer_copy .. ")")
                       or ("parent " .. tostring(host_parent)))
    t.check(peer_copy == "ground", "the dying peer's active weapon is on its ground",
            peer_copy ~= "" and peer_copy or "no report from the dead peer")

    say(SEEN, "1")
    t.wait_until(function() return players:GetPeerCount() == 0 end, QUIT_SEC, "the dead peer to quit")
end

spec.peer = function(t)
    local players = XrrPlayers()
    local slot, item
    for _, candidate in ipairs({ 2, 3, 1 }) do
        local found = db.actor:item_in_slot(candidate)
        if found and found:is_weapon() then slot, item = candidate, found break end
    end
    if not item then t.fail("no weapon in slots 1-3") end
    local id = item:id()
    db.actor:activate_slot(slot)
    t.wait_until(function()
        local active = db.actor:active_item()
        return db.actor:active_slot() == slot and active ~= nil and active:id() == id
    end, 15, "slot " .. slot .. " drawn")
    players:SetPeerVar(ARMED, slot .. ":" .. id .. ":" .. item:section())
    t.wait_until(function() return players:GetPeerVar(DIE) == "1" end, 90, "the host's go to die")

    -- Bound to the main Lua thread: the role's coroutine is gone by the time these run.
    local report_at = time_global() + REPORT_SEC * 1000
    local quit_at = time_global() + QUIT_SEC * 1000
    local reported = false
    t.main(function()
        level.add_call(function()
            if not reported and (not held_by_actor(id) or time_global() > report_at) then
                reported = true
                local copy = copy_state(id)
                if copy == "held" then
                    copy = copy .. ";unsent=" .. count_lines("[xrRazom][route] DROP of " .. id .. " dropped before sending")
                end
                log("[xrr_test][peer] drop_on_death: our copy after the death: " .. copy)
                players:SetPeerVar(LOCAL, copy)
            end
            return reported and (players:GetPeerVar(SEEN) == "1" or time_global() > quit_at)
        end, function()
            exec_console_cmd("quit")
        end)
    end)
    -- The runner's own quit at DONE would close the game before the death's drop goes out.
    spec.keep_open = true
    t.cmd("g_god off")
    -- Last, and no wait after it: a dead actor gets no actor_on_update, so the role ends here.
    db.actor:kill(db.actor)
end

return spec
