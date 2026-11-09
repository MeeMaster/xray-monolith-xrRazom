-- Anomaly DevTools (build.ps1 -Mod devtools) on our build: it loads from its archive,
-- profiles a module set for a while, and exports. Logs the top functions by total time;
-- the CSV and .folded flamegraph land in the role's appdata\logs.
-- -ExtraArgs "-xrr_prof_sec N -xrr_prof_mods a,b" override the window and the module set.
local SEC  = tonumber(command_line():match("%-xrr_prof_sec%s+(%d+)")) or 60
local MODS = command_line():match("%-xrr_prof_mods%s+([%w_,]+)")
local TOP  = 15

-- xr_logic indexes xr_conditions / xr_effects by name each logic tick, so the wrappers
-- see those calls; anything handed to RegisterScriptCallback by reference is invisible.
local function module_set()
    if MODS then
        local list = {}
        for m in MODS:gmatch("[^,]+") do list[#list + 1] = m end
        return list
    end
    local list = { "xr_conditions", "xr_effects", "xr_logic" }
    for _, m in ipairs(devtools_profiler.discover_modules()) do
        if m:find("^xrr_") then list[#list + 1] = m end
    end
    return list
end

local function line_count(path)
    local f = io.open(path, "r")
    if not f then return 0 end
    local n = 0
    for _ in f:lines() do n = n + 1 end
    f:close()
    return n
end

local function profile(t, role)
    local P = devtools_profiler
    if not t.check(P ~= nil and P.enable ~= nil, "devtools_profiler loaded") then
        return t.fail("DevTools is not deployed: build.ps1 -SkipBuild -Mod devtools")
    end
    t.check(profile_timer ~= nil, "profile_timer bound")
    t.wait_until(function() return ImGui and ImGui.Groups and ImGui.Groups.DevTools end, 15,
                 "the DevTools ImGui menu")

    local mods = module_set()
    for _, m in ipairs(mods) do P.register_module(m) end
    P.enable()
    t.check(P.is_enabled(), "profiling enabled",
            string.format("%d modules, %d functions wrapped", #mods, P.get_wrapped_function_count()))
    t.log(string.format("profiling %d s: %s", SEC, table.concat(mods, ", ")))

    t.wait(SEC)

    local stats = P.get_all_stats()
    local rows = {}
    for name, s in pairs(stats) do
        if s.call_count > 0 then rows[#rows + 1] = { name = name, s = s } end
    end
    table.sort(rows, function(a, b) return a.s.total_ms > b.s.total_ms end)
    t.log(string.format("%d functions called in %d s", #rows, SEC))
    for i = 1, math.min(TOP, #rows) do
        local s = rows[i].s
        t.log(string.format("TOP %2d %-48s calls %7d  total %9.2f ms  avg %.4f  max %.3f  self %9.2f",
                            i, rows[i].name, s.call_count, s.total_ms, s.avg_ms, s.max_ms, s.self_total_ms))
    end

    local cond_calls = 0
    for _, r in ipairs(rows) do
        if r.name:find("^xr_conditions%.") then cond_calls = cond_calls + r.s.call_count end
    end
    t.check(MODS ~= nil or cond_calls > 0, "xr_conditions calls profiled", tostring(cond_calls))
    t.check(P.get_safety_stats().skipped_depth == 0, "no call-depth skips",
            tostring(P.get_safety_stats().skipped_depth))

    -- $app_data_root$\devtools\, the exports' default folder, is never created by DevTools.
    local base = getFS():update_path("$logs$", "") .. "xrr_devtools_" .. role
    local csv_ok  = P.export_to_csv(base .. ".csv")
    local fold_ok = P.export_flamegraph(base .. ".folded")
    t.check(csv_ok and line_count(base .. ".csv") > 1, "CSV exported", base .. ".csv")
    t.check(fold_ok and line_count(base .. ".folded") > 0, "flamegraph exported", base .. ".folded")
    -- No P.disable(): unwrapping writes back the saved originals over any later patch.
end

return {
    save    = "29",
    timeout = 360,
    host = function(t) profile(t, "host") end,
    peer = function(t) profile(t, "peer") end,
}
