-- hello.lua - sample ShadesMenu Lua script
-- Lives in: scripts\ShadesScripts\lua\hello.lua
-- Menu: World -> Lua Scripts -> pick "hello.lua" -> Run / Stop / Reload
--
-- API
--   wait(ms)              pause this script (the game keeps running). Use it in every loop:
--                         a script that runs ~5M instructions or 100 ms without waiting is stopped.
--   toast(text)           on-screen message (max 3 per second)
--   log(text), print(...) line in the ScriptHookVI log, prefixed [ShadesMenu][Lua]
--   player_ped()          your character (an entity value), or nil
--   player_pos()          x, y, z of your character, or nil
--   now()                 milliseconds since Windows started
--   joaat(name)           game hash of a name
--   native(hash, ...)     call a game native by hash (only if this game build has it); returns an int.
--                         native_float / native_bool / native_entity / native_vec3 read other return types.
--                         Arguments: integers, floats (write 1.0, not 1), booleans, strings, entities,
--                         and {x=, y=, z=} tables for vectors.
--   SCRIPT_NAME           this file's name

toast("Hello from " .. SCRIPT_NAME .. "!")
log("started")

local GET_ENTITY_HEALTH = 0x158C3F087DC97878
local GET_CLOCK_HOURS   = 0x3D4E6E6637D30DF7

local count = 0
while true do
    count = count + 1
    local x, y, z = player_pos()
    if x then
        -- pcall: an unknown hash raises a Lua error; this keeps the loop going if one is missing
        local okH, health = pcall(native, GET_ENTITY_HEALTH, player_ped())
        local okC, hour   = pcall(native, GET_CLOCK_HOURS)
        toast(string.format("Lua #%d: %.0f, %.0f, %.0f | health %s | hour %s",
            count, x, y, z, okH and tostring(health) or "?", okC and tostring(hour) or "?"))
    end
    wait(5000)
end
