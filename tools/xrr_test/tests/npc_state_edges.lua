-- Host + peer: NPC invulnerability is a reliable edge. Run with -Peer.
-- Mutant "early" made invulnerable the moment it comes online on the host, before its
-- mirror exists, spawns invulnerable on the peer. Mutant "lossy", toggled while the host
-- drops every packet (xrr_net_sim 0 100), converges once the loss ends. Mutants, because a
-- stalker's motivator rewrites the flag from its logic every update. Both are released.
local VAR   = "xrr_t_nse_ids"     -- host -> peer: "early,lossy"
local PHASE = "xrr_t_nse_phase"   -- host -> peer: "<n>:<early 0/1>,<lossy 0/1>" or "done"
local ACK   = "xrr_t_nse_ack"     -- peer -> host: the phase number it has judged

local LOSS_SEC = 1.5

local function obj(id) return id and level.object_by_id(id) end

local function bit(object) return object:invulnerable() and "1" or "0" end

local function peer_nick_and_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if not players:IsPeerHostAt(i) then
            return players:GetPeerNicknameAt(i), players:GetPeerLocalIdAt(i)
        end
    end
end

local function host_avatar()
    local players = XrrPlayers()
    for i = 1, players:GetPeerCount() do
        if players:IsPeerHostAt(i) then return players:GetPeerLocalIdAt(i) end
    end
end

local function spawn_ahead(section, dist, angle)
    local actor = db.actor
    local dir = vector_rotate_y(actor:direction(), angle)
    local lvid = level.vertex_in_direction(actor:level_vertex_id(), dir, dist)
    local se = alife():create(section, level.vertex_position(lvid), lvid, actor:game_vertex_id())
    return se and se.id
end

return {
    save    = "test_place",
    timeout = 300,

    host = function(t)
        local nick, avatar
        t.wait_until(function()
            nick, avatar = peer_nick_and_avatar()
            local object = obj(avatar)
            return object and t.flat_distance(object:position(), db.actor:position()) < 15
        end, 90, "the peer's avatar next to the host")

        local early = spawn_ahead("flesh_weak", 9, -30)
        local lossy = spawn_ahead("flesh_weak", 9, 30)
        if not (early and lossy) then
            t.fail("spawn failed: " .. tostring(early) .. "," .. tostring(lossy))
        end
        t.defer(function()
            t.cmd("xrr_net_sim off")
            for _, id in ipairs({ early, lossy }) do
                if alife_object(id) then xrr_release_entity(id) end
            end
            XrrPlayers():SetPeerVarOf(nick, VAR, "")
            XrrPlayers():SetPeerVarOf(nick, PHASE, "")
        end)

        -- In the same tick as the online: the peer has at most the queued record.
        t.wait_until(function() return obj(early) ~= nil end, 30, "the early mutant online")
        obj(early):invulnerable(true)
        t.wait_until(function() return obj(lossy) ~= nil end, 30, "the lossy mutant online")
        XrrPlayers():SetPeerVarOf(nick, VAR, early .. "," .. lossy)

        local function judge(n)
            XrrPlayers():SetPeerVarOf(nick, PHASE, n .. ":" .. bit(obj(early)) .. "," .. bit(obj(lossy)))
            t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, ACK) == tostring(n) end,
                60, "the peer's verdict on phase " .. n)
        end

        local function toggle_under_loss(value)
            t.cmd("xrr_net_sim 0 100")
            obj(lossy):invulnerable(value)
            t.wait(LOSS_SEC)
            t.cmd("xrr_net_sim off")
            t.check(obj(lossy):invulnerable() == value,
                "host keeps invulnerable=" .. tostring(value) .. " through the loss")
        end

        -- Long enough for both mirrors and their setups.
        t.wait(8)
        t.check(obj(early):invulnerable(), "host early mutant still invulnerable")
        judge(1)
        toggle_under_loss(true)
        judge(2)
        toggle_under_loss(false)
        judge(3)
        XrrPlayers():SetPeerVarOf(nick, PHASE, "done")
        -- The defer clears PHASE; a peer that has not yet read "done" would wait forever.
        t.wait_until(function() return XrrPlayers():GetPeerVarOf(nick, ACK) == "" end, 30, "the peer reading done")
    end,

    peer = function(t)
        local host_avatar_id = host_avatar()
        t.check(host_avatar_id ~= nil, "host avatar found", tostring(host_avatar_id))
        t.cmd("xrr_goto " .. host_avatar_id)

        local ids
        t.wait_until(function()
            local text = XrrPlayers():GetPeerVar(VAR)
            if text == "" then return false end
            ids = {}
            for id_text in text:gmatch("%d+") do ids[#ids + 1] = tonumber(id_text) end
            return #ids == 2
        end, 120, "the host's mutant ids")
        local early, lossy = ids[1], ids[2]
        t.wait_until(function() return obj(early) and obj(lossy) end, 60, "both mirrors online")

        local function seen()
            local early_obj, lossy_obj = obj(early), obj(lossy)
            if not (early_obj and lossy_obj) then return "gone" end
            return bit(early_obj) .. "," .. bit(lossy_obj)
        end

        local judged = 0
        while true do
            local phase = XrrPlayers():GetPeerVar(PHASE)
            if phase == "done" then break end
            local n, want = phase:match("^(%d+):([01],[01])$")
            n = tonumber(n)
            if n and n > judged then
                -- Reliable sends retransmit once the loss ends; give them a few seconds.
                local deadline = time_global() + 10000
                while seen() ~= want and time_global() < deadline do t.wait(0.2) end
                t.check(seen() == want, "phase " .. n .. ": mirrors match the host's invulnerability",
                    "want " .. want .. " got " .. seen())
                judged = n
                XrrPlayers():SetPeerVar(ACK, tostring(n))
            else
                t.wait(0.2)
            end
        end
        XrrPlayers():SetPeerVar(ACK, "")
    end,
}
