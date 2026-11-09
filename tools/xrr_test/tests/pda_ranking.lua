-- PDA rankings in co-op: the peer renders the host's top list and its own place.
-- The host logs its list and the place a full a-life sweep gives the peer's rank;
-- the peer logs what it received. Compare the ROW / PLACE lines by eye: the runner's
-- PASS says nothing about whether the two sides agree.
local ROWS = 10

local function avatar()
    local players = XrrPlayers()
    if not (players and players:GetPeerCount() > 0) then return nil end
    local id = players:GetPeerLocalIdAt(1)
    return id and id > 0 and id ~= 65535 and level.object_by_id(id) or nil
end

-- Ground truth the slow way: every id in the simulator.
local function sweep_place(rank)
    local sim = alife()
    local place = 1
    if db.actor:character_rank() > rank then place = place + 1 end
    for i = 1, 65534 do
        local se = sim:object(i)
        if se then
            if XrrPlayers():IsPlayerDummy(i) then
                local av = level.object_by_id(i)
                if av and av:alive() and (av:character_rank() or 0) > rank then place = place + 1 end
            elseif IsStalker(nil, se:clsid()) and se:alive()
               and se:community() ~= "zombied" and se:community() ~= "trader"
               and not story_objects.story_id_by_object_id[se.id]
               and se:rank() > rank then
                place = place + 1
            end
        end
    end
    return place
end

-- Not can_show: vanilla's hides every row on the host while its PDA is closed.
local function log_rows(t)
    for i = 1, ROWS do
        local name = pda.coc_rankings_set_name(i)
        if name == "" then break end
        t.log("ROW " .. name)
    end
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        local av
        t.wait_until(function() av = avatar() return av ~= nil end, 90, "the peer's avatar")
        t.wait(25)   -- past the peer's second request
        local rank = av:character_rank()
        t.log(string.format("PLACE %d (rank %d, full sweep)", sweep_place(rank), rank))
        t.log("modded-exes calculate_rankings live: " .. tostring(pda.coc_ranking_list ~= nil))
        log_rows(t)
    end,

    peer = function(t)
        t.wait_until(function() return pda.coc_rankings_can_show(1) end, 60, "the host's ranking reply")
        t.wait(8)   -- room for the re-request a late PeerDb rank restore sends
        local size = pda.get_rankings_array_size()
        t.log(string.format("PLACE %s (rank %d, received)",
            pda.coc_rankings_set_name(size + 1):match("^(%d+)%.") or "?", db.actor:character_rank()))
        log_rows(t)
        t.wait(25)   -- stay until the host has logged
    end,
}
