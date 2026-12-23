-- SPDX-License-Identifier: GPL-3.0-or-later
-- Steamworks SDK 1.65 flat API, exposing the small part of luasteam used by
-- the Steam PC build. Balatro retains its achievement conditions and stats.
local steamworks = {}
local ffi = require('ffi')
ffi.cdef[[
int SteamAPI_InitFlat(char *error_message);
void SteamAPI_Shutdown(void);
void SteamAPI_RunCallbacks(void);
void *SteamAPI_SteamUser_v023(void);
void *SteamAPI_SteamUtils_v011(void);
void *SteamAPI_SteamUserStats_v013(void);
uint32_t SteamAPI_ISteamUtils_GetAppID(void *self);
uint64_t SteamAPI_ISteamUser_GetSteamID(void *self);
uint32_t SteamAPI_ISteamUserStats_GetNumAchievements(void *self);
const char *SteamAPI_ISteamUserStats_GetAchievementName(void *self, uint32_t index);
bool SteamAPI_ISteamUserStats_GetAchievement(void *self, const char *name, bool *achieved);
bool SteamAPI_ISteamUserStats_SetAchievement(void *self, const char *name);
bool SteamAPI_ISteamUserStats_GetStatInt32(void *self, const char *name, int32_t *value);
bool SteamAPI_ISteamUserStats_SetStatInt32(void *self, const char *name, int32_t value);
bool SteamAPI_ISteamUserStats_StoreStats(void *self);
]]

local api
local initialized = false
local active = false
local dirty = false

local function log(message)
    DS.log('Steamworks: ' .. message)
end

local function shutdown()
    if initialized then
        api.SteamAPI_Shutdown()
        initialized = false
        active = false
    end
end

local function connect(path)
    api = ffi.load(path)
    local message = ffi.new('char[1024]')
    local result = api.SteamAPI_InitFlat(message)
    if result ~= 0 then
        return nil, 'initialization failed (' .. result .. '): ' .. ffi.string(message)
    end
    initialized = true

    local utils = api.SteamAPI_SteamUtils_v011()
    local user = api.SteamAPI_SteamUser_v023()
    local stats = api.SteamAPI_SteamUserStats_v013()
    if utils == nil or user == nil or stats == nil or api.SteamAPI_ISteamUtils_GetAppID(utils) ~= 2379780 then
        return nil, 'required Balatro Steam interfaces unavailable'
    end

    -- Steam preloads the user's stats before launch in SDK 1.65. Verify
    -- read access before handing the achievement table to the game.
    local count = tonumber(api.SteamAPI_ISteamUserStats_GetNumAchievements(stats))
    local achieved = ffi.new('bool[1]')
    local earned = 0
    if count == 0 then return nil, 'achievement list unavailable' end
    for i = 0, count - 1 do
        local name = api.SteamAPI_ISteamUserStats_GetAchievementName(stats, i)
        if name == nil or not api.SteamAPI_ISteamUserStats_GetAchievement(stats, name, achieved) then
            return nil, 'current Steam achievements unavailable'
        end
        if achieved[0] then earned = earned + 1 end
    end

    local steam = {
        user = {},
        userStats = {},
        send_control = {last_sent_time = -200, last_sent_stage = -1, force = false},
    }
    local value = ffi.new('int32_t[1]')

    function steam.user.getSteamID()
        -- Keep the full 64-bit ID, without LuaJIT's integer suffix.
        return (tostring(api.SteamAPI_ISteamUser_GetSteamID(user)):gsub('ULL$', ''))
    end

    function steam.userStats.getAchievement(name)
        local ok = api.SteamAPI_ISteamUserStats_GetAchievement(stats, name, achieved)
        return ok, ok and achieved[0] or false
    end

    function steam.userStats.setAchievement(name)
        local ok = api.SteamAPI_ISteamUserStats_SetAchievement(stats, name)
        if ok then dirty = true end
        log(('setAchievement %s: %s'):format(name, tostring(ok)))
        return ok
    end

    function steam.userStats.getStatInt(name)
        local ok = api.SteamAPI_ISteamUserStats_GetStatInt32(stats, name, value)
        return ok, ok and tonumber(value[0]) or 0
    end

    function steam.userStats.setStatInt(name, number)
        local ok = api.SteamAPI_ISteamUserStats_SetStatInt32(stats, name, number)
        if ok then dirty = true end
        return ok
    end

    function steam.userStats.storeStats()
        local ok = api.SteamAPI_ISteamUserStats_StoreStats(stats)
        if ok then dirty = false end
        log('storeStats: ' .. tostring(ok))
        return ok
    end

    function steam.shutdown()
        if not initialized then return end
        if dirty then steam.userStats.storeStats() end
        api.SteamAPI_RunCallbacks()
        shutdown()
    end

    active = true
    log(('connected to AppID 2379780, %d achievements (%d earned)'):format(count, earned))
    return steam
end

function steamworks.install(path)
    local original_load = love.load
    function love.load(...)
        if original_load then original_load(...) end
        local ok, steam, reason = pcall(connect, path)
        if ok and steam then
            G.SETTINGS.ACHIEVEMENTS_EARNED = G.SETTINGS.ACHIEVEMENTS_EARNED or {}
            G.STEAM = steam
        else
            pcall(shutdown)
            log('using local achievements: ' .. tostring(ok and reason or steam))
        end
    end
end

function steamworks.update()
    if active then api.SteamAPI_RunCallbacks() end
end

return steamworks
