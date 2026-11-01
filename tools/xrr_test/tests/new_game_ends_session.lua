-- Host only: New Game from the main menu ends the host's session first, so it never
-- rides into the new world, where a joiner would be routed nowhere. The VM restarts
-- with the new game; a marker file tells the two runs apart.
local MARKER = "xrr_t_new_game.marker"

local function marker_path() return getFS():update_path("$logs$", MARKER) end

-- flush() only asks the logger thread; the wait lets it write before the read. The
-- file is named for the Windows user at startup; user_name() can change later.
local function log_lines(t)
    flush()
    t.wait(1)
    local f = io.open(getFS():update_path("$logs$", "xray_" .. (os.getenv("USERNAME") or user_name()) .. ".log"), "r")
    if not f then return {} end
    local out = {}
    for l in f:lines() do out[#out + 1] = l end
    f:close()
    return out
end

return {
    save    = "29",
    timeout = 300,

    host = function(t)
        -- The game's os table has no remove: a cleared marker is an empty file.
        local m = io.open(marker_path(), "r")
        local armed = m and m:read("*a") == "1"
        if m then m:close() end
        if not armed then
            t.wait_until(function() return XrrNet():IsListening() end, 30, "the host session")
            t.check(true, "host session listening before New Game")
            local f = io.open(marker_path(), "w")
            f:write("1")
            f:close()
            -- The menu patch installs on the class when the main menu is built. Same
            -- tick: an open menu pauses the game, and with it this coroutine.
            t.log("New Game from the main menu")
            t.cmd("main_menu on")
            ui_main_menu.main_menu.StartGame({})
            t.wait(1e6)   -- this VM dies with the new game
        end
        local f = io.open(marker_path(), "w")
        f:close()

        local lines, asked, ended, ready = log_lines(t), nil, nil, nil
        for i, l in ipairs(lines) do
            if l:find("[xrr_test][host] New Game from the main menu", 1, true) then asked = i end
            if l:find("end_session: is_host=1", 1, true) then ended = i end
            if l:find("[xrr_test][host] READY", 1, true) then ready = i end
        end
        t.check(ended ~= nil, "New Game ended the host's session")
        t.check(asked and ended and ready and asked < ended and ended < ready,
                "the session ended before the new world came up",
                string.format("asked %s, ended %s, new world %s", tostring(asked), tostring(ended), tostring(ready)))
    end,
}
