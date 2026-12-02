-- Host + peer, -Test with -ExtraArgs "-xrr_throw_first_update": in a session, a throw inside the
-- actor_on_first_update dispatch (the runner raises after the last listener) is caught by
-- xrRazom's guard around bind_stalker_ext.actor_on_first_update, which logs it, and the binder's
-- first update runs to its end: afterFirstUpdate is set after fill_primary_objects and
-- activate_slot. Unguarded, the throw leaves bind_stalker's actor_binder:update before them, and
-- its bCheckStart is already cleared, so they never run in that world.
local RAISED_LINE = "[xrRazom] actor_on_first_update chain raised: "
local THROWN      = "xrr_test: thrown at the end of the first-update dispatch"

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

local function count(lines, needle, also)
    local n = 0
    for _, line in ipairs(lines) do
        if line:find(needle, 1, true) and (not also or line:find(also, 1, true)) then n = n + 1 end
    end
    return n
end

local function checks(t, side)
    if not command_line():find("-xrr_throw_first_update", 1, true) then
        t.fail("run with -ExtraArgs \"-xrr_throw_first_update\"")
    end
    local lines = log_lines(t)
    local caught = count(lines, RAISED_LINE, THROWN)
    t.check(caught == 1, side .. ": the guard caught the throw in this world's first update", caught .. " lines")
    t.check(db.actor.afterFirstUpdate == true, side .. ": the binder's first update ran to its end",
            "afterFirstUpdate=" .. tostring(db.actor.afterFirstUpdate))
end

return {
    save    = "29",
    timeout = 120,

    host = function(t)
        t.check(XrrHosting == true, "host: in a session", tostring(XrrHosting))
        checks(t, "host")
        t.peers_done()
    end,

    peer = function(t)
        t.check(XrrSessionActive == true and XrrHosting == false, "peer: in a session")
        checks(t, "peer")
    end,
}
