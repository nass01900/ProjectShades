-- phone.lua - sample: react to the in-game phone
-- Lives in: scripts\ShadesScripts\lua\phone.lua   (Menu: World -> Lua Scripts)
--
--   phone_is_up()        true while your character has the phone out
--   press(control, ms)   hold a game control for ms milliseconds (default 80), e.g. press("INPUT_JUMP", 100)
--                        (a control name, or its hash; the hold is re-applied every frame until the time is up)
--                        Example: press("INPUT_PHONE", 80) taps the phone button. Control names are game data;
--                        if one does nothing, the name is wrong for GTA VI (no error is raised).

local wasUp = false
local opened = 0

toast("phone.lua: pull out your phone")

while true do
    local up = phone_is_up()
    if up ~= wasUp then
        wasUp = up
        if up then
            opened = opened + 1
            toast("Phone out (" .. opened .. (opened == 1 and " time)" or " times)"))
        else
            toast("Phone put away")
        end
        log("phone " .. (up and "out" or "away"))
    end
    wait(100)
end
