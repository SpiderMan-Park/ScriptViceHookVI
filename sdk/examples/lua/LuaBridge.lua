-- The bridge calls this function once per unblocked gameplay tick.
-- Keep state here. Returning nil leaves the host log untouched.
local calls = 0
return function(tick, build)
    calls = calls + 1
    if calls == 1 or calls % 600 == 0 then
        return string.format("Lua tick %d | build %d | calls %d", tick, build, calls)
    end
end
