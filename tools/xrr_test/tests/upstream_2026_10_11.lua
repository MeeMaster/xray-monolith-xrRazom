-- Host + peer: the xrRazom seams the 2026.10.11 upstream merge touched.
-- create_on_level spawns on the host and is gated on a peer; axr_main's new
-- Pre/Post tiers and before-constraints survive xrr_callbacks' callback_set override.
local function callback_order(t, tag)
    local name = "xrr_test_order_" .. tag
    AddScriptCallback(name)
    local seen = {}
    local function mark(id) return function() seen[#seen + 1] = id end end
    local a, b, c, e = mark("a"), mark("b"), mark("c"), mark("e")
    RegisterScriptCallback(name, a)
    RegisterScriptCallbackPost(name, c)
    RegisterScriptCallback(name, e, a)        -- e before a
    RegisterScriptCallbackPre(name, b)
    SendScriptCallback(name)
    local got = table.concat(seen, ",")
    t.check(got == "b,e,a,c", "callback tiers and constraints", got)
    for _, f in ipairs({ a, b, c, e }) do UnregisterScriptCallback(name, f) end
end

local function create_on_level_here()
    local a = db.actor
    return alife():create_on_level("medkit", level.name(), a:position(), a:level_vertex_id())
end

return {
    save    = "29",
    timeout = 360,

    host = function(t)
        t.wait(3)
        callback_order(t, "host")

        local se = create_on_level_here()
        t.check(se ~= nil, "create_on_level spawns on the host")
        if se then
            -- spawn-antifreeze delivers the client object a few frames later
            local id = se.id
            t.wait_until(function() return level.object_by_id(id) ~= nil end, 15, "create_on_level object online")
            alife():release(alife():object(id), true)
            t.wait_until(function() return level.object_by_id(id) == nil end, 15, "create_on_level object released")
        end
    end,

    peer = function(t)
        t.check(XrrIsConnected(), "peer connected")
        callback_order(t, "peer")
        t.check(create_on_level_here() == nil, "create_on_level gated on the peer")
    end,
}
