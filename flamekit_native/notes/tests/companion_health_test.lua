-- hp_of / health / the alive and death reads (0.15.606) with emf.attribute mocked
package.path = "flamekit/?.lua;" .. package.path
local fails = 0
local function check(ok, what) print((ok and "ok   " or "FAIL ") .. what) if not ok then fails = fails + 1 end end
local vals = { [5] = { health = 120, max_health = 300 }, [6] = { health = 0, max_health = 300 } }
local env = setmetatable({ emf = { attribute = function(w, id, a) local v = vals[id] return v and v[a] end } }, { __index = _G })
-- only the hp_of / health functions of 03_follow (the file needs the companions' other globals to load whole)
local src = io.open("flamekit/features/companions/03_follow.lua"):read("a")
local a = src:find("function hp_of", 1, true)
local b = src:find("\nend", src:find("function health", a, true), true) + 4
assert(load(src:sub(a, b), "hp", "t", env))()
local h, m = env.hp_of({}, 5)
check(h == 120 and m == 300, "a body's health and maximum: " .. tostring(h) .. " / " .. tostring(m))
check(env.health({}, 5) == 120, "health() for the logs: 120")
check(env.hp_of({}, 9) == nil and env.health({}, 9) == -1, "unreadable: nil, and -1 for the logs")
env.emf.attribute = function() error("unknown attribute") end
check(env.hp_of({}, 5) == nil, "an error from emf.attribute: nil (no error out)")
print(fails == 0 and "ALL PASSED (companion health)" or (fails .. " FAILED"))
