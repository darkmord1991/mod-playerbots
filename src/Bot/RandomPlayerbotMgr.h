/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_RANDOMPLAYERBOTMGR_H
#define PLAYERBOTS_RANDOMPLAYERBOTMGR_H

#include "DatabaseEnv.h"
#include "GameTime.h"
#include "NewRpgInfo.h"
#include "ObjectGuid.h"
#include "PlayerbotCommandServer.h"
#include "PlayerbotMgr.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

struct BattlegroundInfo
{
    std::vector<uint32> bgInstances;
    std::vector<uint32> ratedArenaInstances;
    std::vector<uint32> skirmishArenaInstances;
    uint32 bgInstanceCount = 0;
    uint32 ratedArenaInstanceCount = 0;
    uint32 skirmishArenaInstanceCount = 0;
    uint32 minLevel = 0;
    uint32 maxLevel = 0;
    uint32 activeRatedArenaQueue = 0;     // 0 = Inactive, 1 = Active
    uint32 activeSkirmishArenaQueue = 0;  // 0 = Inactive, 1 = Active
    uint32 activeBgQueue = 0;             // 0 = Inactive, 1 = Active

    // Bots (Arena)
    uint32 ratedArenaBotCount = 0;
    uint32 skirmishArenaBotCount = 0;

    // Bots (Battleground)
    uint32 bgHordeBotCount = 0;
    uint32 bgAllianceBotCount = 0;

    // Players (Arena)
    uint32 ratedArenaPlayerCount = 0;
    uint32 skirmishArenaPlayerCount = 0;

    // Players (Battleground)
    uint32 bgHordePlayerCount = 0;
    uint32 bgAlliancePlayerCount = 0;

    std::vector<uint32> bgPlayerInstances;
    std::map<uint32, uint32> bgInstanceCapacity;
    std::map<uint32, std::array<uint32, 2>> bgInstanceBots;
    uint32 bgAutoJoinTarget = 0;

    uint32 DemandedBgSlotsPerTeam(uint32 queueTeamSize, TeamId team) const
    {
        uint32 slots = activeBgQueue * queueTeamSize;
        uint32 botOnlyCounted = 0;
        for (auto const& [instanceId, capacity] : bgInstanceCapacity)
        {
            if (std::find(bgPlayerInstances.begin(), bgPlayerInstances.end(), instanceId) != bgPlayerInstances.end())
                slots += capacity;
            else if (botOnlyCounted < bgAutoJoinTarget)
            {
                slots += capacity;
                ++botOnlyCounted;
            }
            // a bot-only instance past the auto-join target only counts the bots it already has
            else if (auto bots = bgInstanceBots.find(instanceId); bots != bgInstanceBots.end())
                slots += bots->second[team];
        }
        return slots;
    }
};

class ChatHandler;
class Group;
class PerfMonitorOperation;
class WorldLocation;

struct CachedEvent
{
    uint32 value = 0;
    uint32 lastChangeTime = 0;
    uint32 validIn = 0;
    std::string data;

    bool IsEmpty() const { return !lastChangeTime; }
};

struct BotEventCache
{
    bool loaded = false;
    std::unordered_map<std::string, CachedEvent> events;
};

// https://gist.github.com/bradley219/5373998

class botPIDImpl;
class botPID
{
public:
    // Kp -  proportional gain
    // Ki -  Integral gain
    // Kd -  derivative gain
    // dt -  loop interval time
    // max - maximum value of manipulated variable
    // min - minimum value of manipulated variable
    botPID(double dt, double max, double min, double Kp, double Ki, double Kd);
    void adjust(double Kp, double Ki, double Kd);
    void reset();

    double calculate(double setpoint, double pv);
    ~botPID();

private:
    botPIDImpl* pimpl;
};

class RandomPlayerbotMgr : public PlayerbotHolder
{
public:
    static RandomPlayerbotMgr& instance()
    {
        static RandomPlayerbotMgr instance;

        return instance;
    }

    void LogPlayerLocation();
    void UpdateAIInternal(uint32 elapsed, bool minimal = false) override;

    uint32 activeBots = 0;
    static bool HandlePlayerbotConsoleCommand(ChatHandler* handler, char const* args);
    bool IsRandomBot(Player* bot);
    bool IsRandomBot(ObjectGuid::LowType bot);
    bool IsAddclassBot(Player* bot);
    bool IsAddclassBot(ObjectGuid::LowType bot);
    void Randomize(Player* bot);
    void Clear(Player* bot);
    void RandomizeFirst(Player* bot);
    void RandomizeMin(Player* bot);
    void IncreaseLevel(Player* bot);
    void ScheduleTeleport(uint32 bot, uint32 time = 0);
    void ScheduleChangeStrategy(uint32 bot, uint32 time = 0);
    void HandleCommand(uint32 type, std::string const text, Player* fromPlayer, std::string channelName = "");
    std::string const HandleRemoteCommand(std::string const request);
    void OnPlayerLogout(Player* player);
    void OnPlayerLogin(Player* player);
    void OnPlayerLoginError(uint32 bot);
    // A group whose random bots wait for a player who is gone (Playerbots.DCOrphanGroupReleaseDelay): a player's
    // character is in it and none is connected, not even in a battleground or on a loading screen; or its bots follow
    // a player who left it; or a real player was seen in it and none is left. Never a battleground, dungeon finder or
    // bot dungeon run group, nor one holding a connected player, selfbot or alt. `left`: orphaned because the player
    // left it, not because he is offline. Only reads, so map threads may ask too.
    bool IsOrphanGroup(Group const* group, bool* left = nullptr);
    // World thread, every tick: every 10 s, the random bots of the groups orphaned for that delay leave them.
    void ReleaseOrphanGroups();
    // World thread, every tick, after the map updates: deletes the per-item values of a few bots, so that each bot
    // gets one visit per cycle (AiObjectContext::ReleaseItemValues). No map thread runs at this time.
    void ReleaseItemValues(uint32 diff);
    // A connected real player (or selfbot) among the group's members.
    static bool GroupHasRealPlayer(Group const* group);
    Player* GetRandomPlayer();
    std::vector<Player*> GetPlayers() { return players; };
    // A copy of the bot map, for a caller that logs bots in or out (or may) while it loops.
    PlayerBotMap GetAllBots() { return playerBots; };
    // The bot map in place, for a caller that only reads it: a copy allocates one node per bot. World thread only, and
    // nothing in the loop may log a bot in or out. Ported from SquidBots (Zyth45/mod-playerbots 28be5e5b).
    PlayerBotMap const& GetAllBotsRef() const { return playerBots; }
    void InitArenaTeams();
    void PrintStats();
    void PrintQuestTotals(NewRpgStatistic const& stats);
    NewRpgStatistic CollectQuestStats();
    void PrintQuestStats();
    void ExportQuestStatsToJson();
    double GetBuyMultiplier(Player* bot);
    double GetSellMultiplier(Player* bot);
    void AddTradeDiscount(Player* bot, Player* master, int32 value);
    void SetTradeDiscount(Player* bot, Player* master, uint32 value);
    uint32 GetTradeDiscount(Player* bot, Player* master);
    void Refresh(Player* bot);
    // A teleport for level (a level up, the timer, a refresh, a slot elsewhere, bankers) or for grinding (a revive):
    // with Playerbots.DCLevelupTeleportGuard it never arrives within 150 yards of a real player.
    void RandomTeleportForLevel(Player* bot);
    void RandomTeleportForLevel(Player* bot, bool allowHearth);
    void RandomTeleportGrindForLevel(Player* bot);
    // Playerbots.DCLevelupTeleportGuard, read at each use so ".reload config" applies it at once. Under
    // LEVEL_TELEPORT_GUARD_MIN_LEVEL the hubs for a bot's level are its starting area: neither a level up nor a revive
    // teleports it then.
    static bool LevelTeleportGuard();
    static constexpr uint8 LEVEL_TELEPORT_GUARD_MIN_LEVEL = 6;
    void RandomTeleportForRpg(Player* bot);
    uint32 GetMaxAllowedBotCount();
    bool ProcessBot(Player* player);
    void Revive(Player* player);
    void ChangeStrategy(Player* player);
    void ChangeStrategyOnce(Player* player);
    uint32 GetValue(Player* bot, std::string const& type);
    uint32 GetValue(uint32 bot, std::string const& type);
    std::string GetData(uint32 bot, std::string const& type);
    void SetValue(uint32 bot, std::string const& type, uint32 value, std::string const& data = "");
    void SetValue(Player* bot, std::string const& type, uint32 value, std::string const& data = "");
    bool IsSpecPvp(uint32 bot, uint8 cls);
    bool IsSpecCat(uint32 bot);
    void Remove(Player* bot);
    // DarkChaos: retire a character from the random bot rotation. Used when a
    // bot can no longer legitimately play - a hardcore challenge mode death.
    void RetireBot(ObjectGuid guid, uint32 forSeconds);
    ObjectGuid GetBattleMasterGUID(Player* bot, BattlegroundTypeId bgTypeId);
    CreatureData const* GetCreatureDataByEntry(uint32 entry);
    void LoadBattleMastersCache();
    std::map<uint32, std::map<uint32, BattlegroundInfo>> BattlegroundData;
    std::map<uint32, std::map<uint32, std::map<TeamId, uint32>>> VisualBots;
    std::map<uint32, std::map<uint32, std::map<uint32, uint32>>> Supporters;
    std::map<TeamId, std::vector<uint32>> LfgDungeons;
    void CheckBgQueue();
    void CheckLfgQueue();
    void CheckPlayers();
    void LogBattlegroundInfo();

    std::map<TeamId, std::map<BattlegroundTypeId, std::vector<uint32>>> getBattleMastersCache()
    {
        return BattleMastersCache;
    }

    float getActivityMod() { return activityMod; }
    float getActivityPercentage() { return activityMod * 100.0f; }
    void setActivityPercentage(float percentage) { activityMod = percentage / 100.0f; }
    static uint8 GetTeamClassIdx(bool isAlliance, uint8 claz) { return isAlliance * 20 + claz; }

    void PrepareAddclassCache();
    void Init();
    std::map<uint8, std::unordered_set<ObjectGuid>> addclassCache;

    // Account type management
    void AssignAccountTypes();
    bool IsAddClassAccount(uint32 accountId) const;

protected:
    void OnBotLoginInternal(Player* const bot) override;

private:
    RandomPlayerbotMgr() : PlayerbotHolder()
    {
        this->playersLevel = sPlayerbotAIConfig.RandomBotStartingLevel;

        if (sPlayerbotAIConfig.Enabled || sPlayerbotAIConfig.RandomBotAutologin)
        {
            PlayerbotCommandServer::instance().Start();
        }

        BattlegroundData.clear();  // Clear here and here only.

        // Cleanup on server start: orphaned pet data that's often left behind by bot pets that no longer exist in the DB
        CharacterDatabase.Execute("DELETE FROM pet_aura WHERE guid NOT IN (SELECT id FROM character_pet)");
        CharacterDatabase.Execute("DELETE FROM pet_spell WHERE guid NOT IN (SELECT id FROM character_pet)");
        CharacterDatabase.Execute("DELETE FROM pet_spell_cooldown WHERE guid NOT IN (SELECT id FROM character_pet)");

        for (int bracket = BG_BRACKET_ID_FIRST; bracket < MAX_BATTLEGROUND_BRACKETS; ++bracket)
        {
            for (int queueType = BATTLEGROUND_QUEUE_AV; queueType < MAX_BATTLEGROUND_QUEUE_TYPES; ++queueType)
            {
                this->BattlegroundData[queueType][bracket] = BattlegroundInfo();
            }
        }

        this->BgCheckTimer = 0;
        this->LfgCheckTimer = 0;
        this->PlayersCheckTimer = 0;
    }

    ~RandomPlayerbotMgr() = default;

    RandomPlayerbotMgr(RandomPlayerbotMgr const&) = delete;
    RandomPlayerbotMgr& operator=(RandomPlayerbotMgr const&) = delete;

    RandomPlayerbotMgr(RandomPlayerbotMgr&&) = delete;
    RandomPlayerbotMgr& operator=(RandomPlayerbotMgr&&) = delete;

    // pid values are set in constructor
    botPID pid = botPID(1, 50, -50, 0, 0, 0);
    float activityMod = 0.25;
    bool _isBotInitializing = true;
    bool _isBotLogging = true;
    // DarkChaos: re-randomizing a bot that already has its level and gear costs ~40 ms. After a restart every bot
    // whose timer ran out during the downtime is due at once (491 in the first 3 minutes on 2026-11-08, with
    // 400-550 ms Playerbots.UpdateBots ticks), so one update pass does at most this many. The rest wait for a
    // later pass. A bot that still needs RandomizeFirst is never held back.
    // Atomic: ProcessBot() also runs from RandomBotUpdateAction on the map threads, which share this budget.
    static constexpr int32 MAX_REPEAT_RANDOMIZE_PER_PASS = 2;
    std::atomic<int32> _repeatRandomizeBudget{MAX_REPEAT_RANDOMIZE_PER_PASS};
    std::atomic<uint32> _repeatRandomizeDeferred{0};
    bool _botCountRolled = false;
    time_t _nextScheduledCountUpdate = 0;
    uint32 _rolledCountMode = 0;
    NewRpgStatistic rpgStasticTotal;
    void LoadEventCache(uint32 bot);
    // Caller must hold _eventCacheMutex; the pointer is only valid while it is held.
    CachedEvent* FindEvent(uint32 bot, std::string const& event);
    uint32 GetEventValue(uint32 bot, std::string const& event);
    std::string GetEventData(uint32 bot, std::string const& event);
    uint32 SetEventValue(uint32 bot, std::string const& event, uint32 value, uint32 validIn,
                         std::string const& data = "");
    void GetBots();
    std::vector<uint32> GetBgBots(uint32 bracket);
    time_t BgCheckTimer;
    time_t LfgCheckTimer;
    time_t PlayersCheckTimer;
    time_t RealPlayerLastTimeSeen = 0;
    time_t DelayLoginBotsTimer;
    time_t printStatsTimer;
    time_t questStatsDumpTimer = 0;  // DarkChaos: see Playerbots.DCQuestStats.DumpMinutes
    uint32 AddRandomBots();
    uint32 RemoveRandomBots();
    uint32 GetScheduledBotCount();
    bool IsRemovableBot(Player* bot);
    bool ProcessBot(uint32 bot);
    void ScheduleRandomize(uint32 bot, uint32 time);
    void RandomTeleport(Player* bot);
    // False: the bot stays where it is.
    bool RandomTeleport(Player* bot, std::vector<WorldLocation>& locs, bool hearth = false, bool guardArrival = false);
    // DarkChaos: to a scout of today's world quests (Playerbots.DCLevelAreas.WorldQuestVisits).
    bool TeleportToWorldQuests(Player* bot);
    uint32 GetZoneLevel(uint16 mapId, float teleX, float teleY, float teleZ);
    void UpdatePlayerZones();
    // World thread only: where the real players stand, every 2 seconds (RealPlayerNear reads it from map threads).
    void UpdatePlayerSpots();
    bool RealPlayerNear(uint32 mapId, float x, float y, float z, float range);
    std::vector<WorldLocation> GetPlayerZoneTeleportLocations(std::vector<WorldLocation> const& locs, Player* bot);
    std::vector<WorldLocation> GetPlayerZoneHubLocations(std::vector<WorldLocation> const& hubs, Player* bot);
    std::set<std::pair<uint32, uint32>> GetPlayerZones();
    std::vector<WorldLocation> FilterPlayerZoneTeleportLocations(
        std::vector<WorldLocation> const& locs, Player* bot, std::set<std::pair<uint32, uint32>> const& playerMapZones);
    typedef void (RandomPlayerbotMgr::*ConsoleCommandHandler)(Player*);
    std::vector<Player*> players;

    // std::map<uint32, std::vector<WorldLocation>> rpgLocsCache;
    std::map<uint32, std::map<uint32, std::vector<WorldLocation>>> rpgLocsCacheLevel;
    std::map<TeamId, std::map<BattlegroundTypeId, std::vector<uint32>>> BattleMastersCache;
    std::unordered_map<uint32, ObjectGuid::LowType> BattleMasterSpawnIds;
    // Read and written from the map update threads as well as the world thread.
    std::unordered_map<uint32, BotEventCache> eventCache;
    std::mutex _eventCacheMutex;
    std::unordered_set<uint32> currentBots;
    uint32 playersLevel;
    // Written on the world thread, read from map threads.
    std::set<std::pair<uint32, uint32>> _playerZones;
    std::mutex _playerZonesLock;
    // Real players' positions in the open world (UpdatePlayerSpots), written on the world thread, read from map threads.
    struct PlayerSpot
    {
        uint32 mapId;
        float x;
        float y;
        float z;
    };
    std::vector<PlayerSpot> _playerSpots;
    std::mutex _playerSpotsLock;
    uint32 _playerSpotsAt = 0;
    // ReleaseOrphanGroups (world thread): group -> since when it has been orphaned, and the next check.
    std::unordered_map<ObjectGuid::LowType, time_t> _orphanGroups;
    time_t _orphanCheckAt = 0;
    // The groups a real player was seen in (written by ReleaseOrphanGroups, read by IsOrphanGroup from map threads).
    std::unordered_set<ObjectGuid::LowType> _playerGroups;
    std::mutex _playerGroupsLock;
    // ReleaseItemValues (world thread): the last bot visited, the bot visits earned, and the totals of this cycle.
    ObjectGuid _itemValueCursor;
    uint64 _itemValueBudget = 0;
    uint32 _itemValueCycleBots = 0;
    uint64 _itemValueCycleReleased = 0;
    uint64 _itemValueCycleUs = 0;

    // Account lists
    std::vector<uint32> rndBotTypeAccounts;             // Accounts marked as RNDbot (type 1)
    std::vector<uint32> addClassTypeAccounts;           // Accounts marked as AddClass (type 2)

    //void ScaleBotActivity();      // Deprecated function
    static inline uint32 NowSeconds() { return static_cast<uint32>(GameTime::GetGameTime().count()); }
};

#define sRandomPlayerbotMgr RandomPlayerbotMgr::instance()

#endif
