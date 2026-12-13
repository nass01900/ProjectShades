-- phone_probe.lua - research script: asks the game which render targets the phone prop has.
-- Lives in: scripts\ShadesScripts\lua\phone_probe.lua   (Menu: World -> Lua Scripts)
--
-- Why: GTA VI keeps the script render-target system (SET_TEXT_RENDER_ID, per-entity render targets, Bink movies
-- on entity screens). If the phone prop has its own render target, scripts can draw onto the phone glass with the
-- game's own natives, without hooking DirectX. This only READS ids and logs them; it draws nothing.
-- Pull your phone out after starting it. Results go to the toast and to ScriptHookVI.log.

local RT_ID_OF_ENTITY   = 0x05DB53CE80F94EE6  -- HUD::_GET_ENTITY_RENDER_TARGET_ID(entity, slot) -> int
local RT_HASH_OF_ENTITY = 0x0966BC4A9F574FC6  -- ENTITY::_GET_RENDERTARGET_HASH_OF_ENTITY(entity, slot) -> int
local DEFAULT_RT_ID     = 0x92C93F43E72CA7D7  -- HUD::GET_DEFAULT_SCRIPT_RENDERTARGET_RENDER_ID() -> int

local function try(hash, ...)
    local ok, v = pcall(native, hash, ...)
    if ok then return tostring(v) end
    return "error: " .. tostring(v)
end

log("default script render id = " .. try(DEFAULT_RT_ID))
toast("phone_probe.lua: take your phone out")

local reported = false
while not reported do
    if phone_is_up() then
        local phone = phone_entity()
        if phone then
            local parts = {}
            for slot = 0, 3 do
                local id = try(RT_ID_OF_ENTITY, phone, slot)
                local h = try(RT_HASH_OF_ENTITY, phone, slot)
                log(string.format("phone %s slot %d: render id %s, rt hash %s", tostring(phone), slot, id, h))
                parts[#parts + 1] = slot .. "=" .. id
            end
            toast("Phone render ids: " .. table.concat(parts, "  "))
            reported = true
        end
    end
    wait(250)
end
log("done")
