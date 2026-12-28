/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "RandomPlayerbotMgr.h"
#include "PlayerbotsDatabase.h"
#include "AiFactory.h"
#include "Battleground.h"
#include "BattlegroundMgr.h"
#include "BotStartLocation.h"
#include "DCQuestSpawnIndex.h"
#include "DCWorldQuests.h"
#include "Cell.h"
#include "CellImpl.h"
#include "ChannelMgr.h"
#include "CharacterCache.h"
#include "Common.h"
#include "Config.h"
#include "DBCStores.h"
#include "DBCStructure.h"
#include "DCBotMythicRun.h"  // DarkChaos
#include "DCHinterlandQueueBalance.h"  // DarkChaos
#include "DCHinterlandTactics.h"  // DarkChaos
#include "DCPetMonitor.h"  // DarkChaos
#include "DatabaseEnv.h"
#include "Define.h"
#include "FleeManager.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Group.h"
#include "JsonUtils.h"
#include "LFGMgr.h"
#include "MapMgr.h"
#include "NewRpgInfo.h"
#include "NewRpgStrategy.h"
#include "ObjectGuid.h"
#include "PerfMonitor.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotFactory.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "Position.h"
#include "RaceMgr.h"
#include "Random.h"
#include "RandomPlayerbotFactory.h"
#include "ServerFacade.h"
#include "SharedDefines.h"
#include "Timer.h"
#include "TravelMgr.h"
#include "Unit.h"
#include "World.h"
#include "WorldSessionMgr.h"
#include "dc_update_profiler.h"
#include <algorithm>
#include <boost/thread/thread.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>

namespace
{
    // Azshara Crater is a small custom leveling zone with a capped number of slots (CraterRoster).
    // A bot holding one stays on the crater until it has outgrown it.
    bool StaysInCrater(Player* bot)
    {
        return bot->GetMapId() == BotStartLocations::GetCraterStart().mapId &&
               bot->GetLevel() < sPlayerbotAIConfig.AzsharaCraterGraduationLevel &&
               CraterRoster::IsResident(bot->GetGUID().GetCounter());
    }

    // A bot found on the crater keeps its slot, or takes a free one. Only when neither is possible is
    // it surplus: saved there before the cap counted logged-out bots, or cut by a lowered cap.
    bool IsCraterSurplus(Player* bot)
    {
        return bot->GetMapId() == BotStartLocations::GetCraterStart().mapId &&
               !CraterRoster::Claim(bot->GetGUID().GetCounter());
    }

    // Without a crater slot a death knight belongs at the Ebon Hold start in the level 55-58 Scarlet
    // Enclave; rolled below that it dies, revives at its corpse and dies again.
    uint32 DeathKnightLevelFloor(Player* bot)
    {
        return BotStartLocations::GetDeathKnightLevelFloor(bot);
    }
}

struct GuidClassRaceInfo
{
    ObjectGuid::LowType guid;
    uint32 rClass;
    uint32 rRace;
};

void PrintStatsThread() { sRandomPlayerbotMgr.PrintStats(); }

void activatePrintStatsThread()
{
    boost::thread t(PrintStatsThread);
    t.detach();
}

void CheckBgQueueThread() { sRandomPlayerbotMgr.CheckBgQueue(); }

void activateCheckBgQueueThread()
{
    boost::thread t(CheckBgQueueThread);
    t.detach();
}

void CheckLfgQueueThread() { sRandomPlayerbotMgr.CheckLfgQueue(); }

void activateCheckLfgQueueThread()
{
    boost::thread t(CheckLfgQueueThread);
    t.detach();
}

void CheckPlayersThread() { sRandomPlayerbotMgr.CheckPlayers(); }

void activateCheckPlayersThread()
{
    boost::thread t(CheckPlayersThread);
    t.detach();
}

class botPIDImpl
{
public:
    botPIDImpl(double dt, double max, double min, double Kp, double Ki, double Kd);
    ~botPIDImpl();
    double calculate(double setpoint, double pv);
    void adjust(double Kp, double Ki, double Kd)
    {
        _Kp = Kp;
        _Ki = Ki;
        _Kd = Kd;
    }
    void reset() { _integral = 0; }

private:
    double _dt;
    double _max;
    double _min;
    double _Kp;
    double _Ki;
    double _Kd;
    double _pre_error;
    double _integral;
};

botPID::botPID(double dt, double max, double min, double Kp, double Ki, double Kd)
{
    pimpl = new botPIDImpl(dt, max, min, Kp, Ki, Kd);
}
void botPID::adjust(double Kp, double Ki, double Kd) { pimpl->adjust(Kp, Ki, Kd); }
void botPID::reset() { pimpl->reset(); }
double botPID::calculate(double setpoint, double pv) { return pimpl->calculate(setpoint, pv); }
botPID::~botPID() { delete pimpl; }

/**
 * Implementation
 */
botPIDImpl::botPIDImpl(double dt, double max, double min, double Kp, double Ki, double Kd)
    : _dt(dt), _max(max), _min(min), _Kp(Kp), _Ki(Ki), _Kd(Kd), _pre_error(0), _integral(0)
{
}

double botPIDImpl::calculate(double setpoint, double pv)
{
    // Calculate error
    double error = setpoint - pv;

    // Proportional term
    double Pout = _Kp * error;

    // Integral term
    _integral += error * _dt;
    double Iout = _Ki * _integral;

    // Derivative term
    double derivative = (error - _pre_error) / _dt;
    double Dout = _Kd * derivative;

    // Calculate total output
    double output = Pout + Iout + Dout;

    // Restrict to max/min
    if (output > _max)
    {
        output = _max;
        _integral -= error * _dt;  // Stop integral buildup at max
    }
    else if (output < _min)
    {
        output = _min;
        _integral -= error * _dt;  // Stop integral buildup at min
    }

    // Save error to previous error
    _pre_error = error;

    return output;
}

botPIDImpl::~botPIDImpl() {}

uint32 RandomPlayerbotMgr::GetMaxAllowedBotCount() { return GetEventValue(0, "bot_count"); }

void RandomPlayerbotMgr::LogPlayerLocation()
{
    activeBots = 0;

    try
    {
        sPlayerbotAIConfig.OpenLog("player_location.csv", "w");

        if (sPlayerbotAIConfig.RandomBotAutologin)
        {
            for (auto const& i : GetAllBotsRef())  // read only: writes the location log
            {
                Player* bot = i.second;
                if (!bot)
                    continue;

                std::ostringstream out;
                out << sPlayerbotAIConfig.GetTimestampStr() << "+00,";
                out << "RND"
                    << ",";
                out << bot->GetName() << ",";
                out << std::fixed << std::setprecision(2);
                WorldPosition(bot).printWKT(out);
                out << bot->GetOrientation() << ",";
                out << std::to_string(bot->getRace()) << ",";
                out << std::to_string(bot->getClass()) << ",";
                out << bot->GetMapId() << ",";
                out << bot->GetLevel() << ",";
                out << bot->GetHealth() << ",";
                out << bot->GetPowerPct(bot->getPowerType()) << ",";
                out << bot->GetMoney() << ",";

                if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
                {
                    out << std::to_string(uint8(botAI->GetGrouperType())) << ",";
                    out << std::to_string(uint8(botAI->GetGuilderType())) << ",";
                    out << (botAI->AllowActivity(ALL_ACTIVITY) ? "active" : "inactive") << ",";
                    out << (botAI->IsActive() ? "active" : "delay") << ",";
                    out << botAI->HandleRemoteCommand("state") << ",";

                    if (botAI->AllowActivity(ALL_ACTIVITY))
                        activeBots++;
                }
                else
                {
                    out << 0 << "," << 0 << ",err,err,err,";
                }

                out << (bot->IsInCombat() ? "combat" : "safe") << ",";
                out << (bot->isDead() ? (bot->GetCorpse() ? "ghost" : "dead") : "alive");

                sPlayerbotAIConfig.Log("player_location.csv", out.str().c_str());
            }

            for (auto i : GetPlayers())
            {
                Player* bot = i;
                if (!bot)
                    continue;

                std::ostringstream out;
                out << sPlayerbotAIConfig.GetTimestampStr() << "+00,";
                out << "PLR"
                    << ",";
                out << bot->GetName() << ",";
                out << std::fixed << std::setprecision(2);
                WorldPosition(bot).printWKT(out);
                out << bot->GetOrientation() << ",";
                out << std::to_string(bot->getRace()) << ",";
                out << std::to_string(bot->getClass()) << ",";
                out << bot->GetMapId() << ",";
                out << bot->GetLevel() << ",";
                out << bot->GetHealth() << ",";
                out << bot->GetPowerPct(bot->getPowerType()) << ",";
                out << bot->GetMoney() << ",";

                if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
                {
                    out << std::to_string(uint8(botAI->GetGrouperType())) << ",";
                    out << std::to_string(uint8(botAI->GetGuilderType())) << ",";
                    out << (botAI->AllowActivity(ALL_ACTIVITY) ? "active" : "inactive") << ",";
                    out << (botAI->IsActive() ? "active" : "delay") << ",";
                    out << botAI->HandleRemoteCommand("state") << ",";

                    if (botAI->AllowActivity(ALL_ACTIVITY))
                        activeBots++;
                }
                else
                {
                    out << 0 << "," << 0 << ",player,player,player,";
                }

                out << (bot->IsInCombat() ? "combat" : "safe") << ",";
                out << (bot->isDead() ? (bot->GetCorpse() ? "ghost" : "dead") : "alive");

                sPlayerbotAIConfig.Log("player_location.csv", out.str().c_str());
            }
        }
    }
    catch (...)
    {
        return;
        // This is to prevent some thread-unsafeness. Crashes would happen if bots get added or removed.
        // We really don't care here. Just skip a log. Making this thread-safe is not worth the effort.
    }
}

void RandomPlayerbotMgr::UpdateAIInternal(uint32 /*elapsed*/, bool /*minimal*/)
{
    if (totalPmo)
        totalPmo->finish();

    totalPmo = sPerfMonitor.start(PERF_MON_TOTAL, "RandomPlayerbotMgr::FullTick");

    if (!sPlayerbotAIConfig.RandomBotAutologin || !sPlayerbotAIConfig.Enabled)
        return;

    if (sPlayerbotAIConfig.RandomBotConcentrateInPlayerZone)
        UpdatePlayerZones();

    UpdatePlayerSpots();

    /*if (sPlayerbotAIConfig.enablePrototypePerformanceDiff)
    {
        LOG_INFO("playerbots", "---------------------------------------");
        LOG_INFO("playerbots",
                 "PROTOTYPE: Playerbot performance enhancements are active. Issues and instability may occur.");
        LOG_INFO("playerbots", "---------------------------------------");
        ScaleBotActivity();
    }*/

    uint32 maxAllowedBotCount = GetEventValue(0, "bot_count");

    // Trackers reset is needed to enforce count mode changes done by a live config reload.
    if (sPlayerbotAIConfig.RandomBotCountMode != _rolledCountMode)
    {
        _rolledCountMode = sPlayerbotAIConfig.RandomBotCountMode;
        _botCountRolled = false;
        _nextScheduledCountUpdate = 0;
    }

    // A live config reload can move Min/MaxRandomBots past the held count, which forces a re-roll.
    bool countOutOfRange =
        maxAllowedBotCount < sPlayerbotAIConfig.MinRandomBots || maxAllowedBotCount > sPlayerbotAIConfig.MaxRandomBots;

    switch (sPlayerbotAIConfig.RandomBotCountMode)
    {
        case 1:
            // Mode 1 (variable): roll a count at server start and re-roll it every RandomBotCountChangeMin/MaxInterval.
            // The start roll is forced, in case there's a stale count from another mode.
            if (!_botCountRolled || !maxAllowedBotCount || countOutOfRange)
            {
                maxAllowedBotCount = urand(sPlayerbotAIConfig.MinRandomBots, sPlayerbotAIConfig.MaxRandomBots);
                SetEventValue(0, "bot_count", maxAllowedBotCount,
                              urand(sPlayerbotAIConfig.RandomBotCountChangeMinInterval,
                                    sPlayerbotAIConfig.RandomBotCountChangeMaxInterval));
                _botCountRolled = true;
            }
            break;
        case 2:
        {
            // Mode 2 (scheduled): population count is set according to a schedule from GetScheduledBotCount, that
            // changes on a fixed timing, every RandomBotCountChangeMinInterval.
            time_t now = GameTime::GetGameTime().count();
            if (now >= _nextScheduledCountUpdate)
            {
                maxAllowedBotCount = GetScheduledBotCount();
                SetEventValue(0, "bot_count", maxAllowedBotCount, DAY);
                _nextScheduledCountUpdate = now + sPlayerbotAIConfig.RandomBotCountChangeMinInterval;
            }
            break;
        }
        default:
            // Mode 0 (static): roll a count once at server start and hold it for the whole run.
            if (!_botCountRolled || countOutOfRange)
            {
                maxAllowedBotCount = urand(sPlayerbotAIConfig.MinRandomBots, sPlayerbotAIConfig.MaxRandomBots);
                SetEventValue(0, "bot_count", maxAllowedBotCount, YEAR);
                _botCountRolled = true;
            }
            break;
    }

    GetBots();
    // Copied deliberately: ProcessBot() erases from currentBots while this is
    // being iterated below, so the loops must run over a snapshot.
    // A vector in the same order: one allocation per tick instead of one per bot. Ported from SquidBots
    // (Zyth45/mod-playerbots a8317a26).
    std::vector<uint32> const availableBots(currentBots.begin(), currentBots.end());
    uint32 availableBotCount = availableBots.size();
    uint32 onlineBotCount = playerBots.size();

    uint32 onlineBotFocus = 75;
    if (onlineBotCount < (uint32)(sPlayerbotAIConfig.MinRandomBots * 90 / 100))
        onlineBotFocus = 25;

    // only keep updating till initializing time has completed,
    // which prevents unneeded expensive GameTime calls.
    if (_isBotInitializing)
    {
        _isBotInitializing = GameTime::GetUptime().count() < sPlayerbotAIConfig.MaxRandomBots * (0.11 + 0.4);
    }

    uint32 updateIntervalTurboBoost = _isBotInitializing ? 1 : sPlayerbotAIConfig.RandomBotUpdateInterval;
    SetNextCheckDelay(updateIntervalTurboBoost * (onlineBotFocus + 25) * 10);

    PerfMonitorOperation* pmo = sPerfMonitor.start(
        PERF_MON_TOTAL,
        onlineBotCount < maxAllowedBotCount ? "RandomPlayerbotMgr::Login" : "RandomPlayerbotMgr::UpdateAIInternal");

    bool realPlayerIsLogged = false;
    if (sPlayerbotAIConfig.DisabledWithoutRealPlayer)
    {
        if (sWorldSessionMgr->GetActiveAndQueuedSessionCount() > 0)
        {
            RealPlayerLastTimeSeen = time(nullptr);
            realPlayerIsLogged = true;

            if (DelayLoginBotsTimer == 0)
            {
                DelayLoginBotsTimer = time(nullptr) + sPlayerbotAIConfig.DisabledWithoutRealPlayerLoginDelay;
            }
        }
        else
        {
            if (DelayLoginBotsTimer)
            {
                DelayLoginBotsTimer = 0;
            }

            if (RealPlayerLastTimeSeen != 0 && onlineBotCount > 0 &&
                time(nullptr) > RealPlayerLastTimeSeen + sPlayerbotAIConfig.DisabledWithoutRealPlayerLogoutDelay)
            {
                LogoutAllBots();
                LOG_INFO("playerbots", "Logout all bots due no real player session.");
            }
        }

        if (availableBotCount < maxAllowedBotCount &&
            (sPlayerbotAIConfig.DisabledWithoutRealPlayer == false ||
             (realPlayerIsLogged && DelayLoginBotsTimer != 0 && time(nullptr) >= DelayLoginBotsTimer)))
        {
            AddRandomBots();
        }
    }
    else if (availableBotCount < maxAllowedBotCount)
    {
        AddRandomBots();
    }

    // If the randombot population requires a trim this cycle, it is not executed when DisabledWithoutRealPlayer is
    // enabled and there are no real players logged-in. In that case, DisabledWithoutRealPlayer handles logouts.
    if (availableBotCount > maxAllowedBotCount &&
        (!sPlayerbotAIConfig.DisabledWithoutRealPlayer || realPlayerIsLogged))
        RemoveRandomBots();

    if (sPlayerbotAIConfig.SyncLevelWithPlayers && !players.empty())
    {
        if (time(nullptr) > (PlayersCheckTimer + 60))
            sRandomPlayerbotMgr.CheckPlayers();
    }

    if (sPlayerbotAIConfig.RandomBotJoinBG /* && !players.empty()*/)
    {
        if (time(nullptr) > (BgCheckTimer + 35))
            sRandomPlayerbotMgr.CheckBgQueue();
    }

    if (sPlayerbotAIConfig.RandomBotJoinLfg /* && !players.empty()*/)
    {
        if (time(nullptr) > (LfgCheckTimer + 30))
            sRandomPlayerbotMgr.CheckLfgQueue();
    }

    if (sPlayerbotAIConfig.RandomBotAutologin && sPlayerbotAIConfig.RandomBotPrintStatsInterval &&
        time(nullptr) > (printStatsTimer + sPlayerbotAIConfig.RandomBotPrintStatsInterval))
    {
        if (!printStatsTimer)
        {
            printStatsTimer = time(nullptr);
        }
        else
        {
            sRandomPlayerbotMgr.PrintStats();
            // activatePrintStatsThread();
        }
    }

    // DarkChaos: keep LogsDir/playerbots_quest_stats.json current without anyone typing `rndbot questdump`.
    if (sPlayerbotAIConfig.DCQuestStatsDumpMinutes && sPlayerbotAIConfig.CollectDetailedQuestStats &&
        sPlayerbotAIConfig.EnableNewRpgStrategy)
    {
        time_t const now = time(nullptr);
        if (!questStatsDumpTimer)
            questStatsDumpTimer = now;
        else if (now > questStatsDumpTimer + static_cast<time_t>(sPlayerbotAIConfig.DCQuestStatsDumpMinutes) * MINUTE)
        {
            questStatsDumpTimer = now;
            ExportQuestStatsToJson();
        }
    }
    uint32 updateBots = sPlayerbotAIConfig.RandomBotsPerInterval * onlineBotFocus / 100;
    uint32 maxNewBots =
        onlineBotCount < maxAllowedBotCount &&
                (sPlayerbotAIConfig.DisabledWithoutRealPlayer == false ||
                 (realPlayerIsLogged && DelayLoginBotsTimer != 0 && time(nullptr) >= DelayLoginBotsTimer))
            ? maxAllowedBotCount - onlineBotCount
            : 0;
    uint32 loginBots = std::min(sPlayerbotAIConfig.RandomBotsPerInterval - updateBots, maxNewBots);

    if (!availableBots.empty())
    {
        // Update bots
        {
            DarkChaos::ScopedUpdateProfiler _prof("Playerbots.UpdateBots");
            _repeatRandomizeBudget.store(MAX_REPEAT_RANDOMIZE_PER_PASS);
            _repeatRandomizeDeferred.store(0);
            for (auto bot : availableBots)
            {
                if (!GetPlayerBot(bot))
                    continue;

                if (ProcessBot(bot))
                {
                    updateBots--;
                }

                if (!updateBots)
                    break;
            }

            if (uint32 const deferred = _repeatRandomizeDeferred.load())
                LOG_DEBUG("playerbots", "{} bot randomizations deferred to a later pass ({} per pass)",
                          deferred, MAX_REPEAT_RANDOMIZE_PER_PASS);
        }

        if (loginBots && botLoading.empty())
        {
            DarkChaos::ScopedUpdateProfiler _prof("Playerbots.LoginBots");
            loginBots += updateBots;
            loginBots = std::min(loginBots, maxNewBots);

            LOG_DEBUG("playerbots", "{} new bots prepared to login", loginBots);

            // Log in bots
            for (auto bot : availableBots)
            {
                if (GetPlayerBot(bot))
                    continue;

                if (ProcessBot(bot))
                {
                    loginBots--;
                }

                if (!loginBots)
                    break;
            }

            DelayLoginBotsTimer = 0;
        }
    }

    if (pmo)
        pmo->finish();

    if (sPlayerbotAIConfig.HasLog("player_location.csv"))
    {
        LogPlayerLocation();
    }
}

// void RandomPlayerbotMgr::ScaleBotActivity()
//{
//     float activityPercentage = getActivityPercentage();
//
//     // if (activityPercentage >= 100.0f || activityPercentage <= 0.0f) pid.reset(); //Stop integer buildup during
//     // max/min activity
//
//     //    % increase/decrease                   wanted diff                                         , avg diff
//     float activityPercentageMod = pid.calculate(
//         sRandomPlayerbotMgr.GetPlayers().empty() ? sPlayerbotAIConfig.diffEmpty :
//         sPlayerbotAIConfig.diffWithPlayer, sWorldUpdateTime.GetAverageUpdateTime());
//
//     activityPercentage = activityPercentageMod + 50;
//
//     // Cap the percentage between 0 and 100.
//     activityPercentage = std::max(0.0f, std::min(100.0f, activityPercentage));
//
//     setActivityPercentage(activityPercentage);
// }

// Assigns accounts as RNDbot accounts (type 1) based on MaxRandomBots, and assigns accounts as AddClass
// accounts (type 2) based AddClassAccountPoolSize. Type 1 and 2 assignments are permenant, unless MaxRandomBots
// or AddClassAccountPoolSize are set to 0. If so, their associated accounts will be unassigned (type 0)
void RandomPlayerbotMgr::AssignAccountTypes()
{
    LOG_INFO("playerbots", "Assigning account types for random bot accounts...");

    // Clear existing filtered lists
    rndBotTypeAccounts.clear();
    addClassTypeAccounts.clear();

    // First, get ALL randombot accounts from the database
    std::vector<uint32> allRandomBotAccounts;
    QueryResult allAccounts = LoginDatabase.Query(
        "SELECT id FROM account WHERE username LIKE '{}%%' ORDER BY id",
        sPlayerbotAIConfig.RandomBotAccountPrefix.c_str());

    if (allAccounts)
    {
        do
        {
            Field* fields = allAccounts->Fetch();
            uint32 accountId = fields[0].Get<uint32>();
            allRandomBotAccounts.push_back(accountId);
        } while (allAccounts->NextRow());
    }

    LOG_INFO("playerbots", "Found {} total randombot accounts in database", allRandomBotAccounts.size());

    // Check existing assignments
    PlayerbotsDatabasePreparedStatement* assignmentsStmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_SEL_ACCOUNT_TYPE);
    PreparedQueryResult existingAssignments = PlayerbotsDatabase.Query(assignmentsStmt);
    std::map<uint32, uint8> currentAssignments;
    uint32 foreignAssignments = 0;

    if (existingAssignments)
    {
        do
        {
            Field* fields = existingAssignments->Fetch();
            uint32 accountId = fields[0].Get<uint32>();
            uint8 accountType = fields[1].Get<uint8>();

            // A row can outlive its account, or name one that no longer has the bot prefix: that one is a player's.
            if (std::binary_search(allRandomBotAccounts.begin(), allRandomBotAccounts.end(), accountId))
                currentAssignments[accountId] = accountType;
            else
                ++foreignAssignments;
        } while (existingAssignments->NextRow());
    }

    if (foreignAssignments)
        LOG_WARN("playerbots", "Ignored {} rows of playerbots_account_type whose account is no random bot account",
                 foreignAssignments);

    // Mark ALL randombot accounts as unassigned if not already assigned
    for (uint32 accountId : allRandomBotAccounts)
    {
        if (currentAssignments.find(accountId) == currentAssignments.end())
        {
            PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_INS_ACCOUNT_TYPE);
            stmt->SetData(0, accountId);
            stmt->SetData(1, uint8(0));
            PlayerbotsDatabase.DirectExecute(stmt);
            currentAssignments[accountId] = 0;
        }
    }

    // Calculate needed RNDbot accounts, including the character slots held by retired bots
    uint32 neededRndBotAccounts = RandomPlayerbotFactory::CalculateNeededRndBotAccounts();
    if (uint32 retired = RandomPlayerbotFactory::CountRetiredRandomBots())
        LOG_INFO("playerbots", "{} retired random bots still hold character slots; RNDbot account pool sized to {}",
                 retired, neededRndBotAccounts);

    // Count existing assigned accounts
    uint32 existingRndBotAccounts = 0;
    uint32 existingAddClassAccounts = 0;

    for (auto const& [accountId, accountType] : currentAssignments)
    {
        if (accountType == 1)
            existingRndBotAccounts++;
        else if (accountType == 2)
            existingAddClassAccounts++;
    }

    // Assign RNDbot accounts from lowest position if needed
    if (existingRndBotAccounts < neededRndBotAccounts)
    {
        uint32 toAssign = neededRndBotAccounts - existingRndBotAccounts;
        uint32 assigned = 0;

        for (uint32 i = 0; i < allRandomBotAccounts.size() && assigned < toAssign; i++)
        {
            uint32 accountId = allRandomBotAccounts[i];
            if (currentAssignments[accountId] == 0) // Unassigned
            {
                PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_UPD_ACCOUNT_TYPE);
                stmt->SetData(0, uint8(1));
                stmt->SetData(1, accountId);
                PlayerbotsDatabase.DirectExecute(stmt);
                currentAssignments[accountId] = 1;
                assigned++;
            }
        }

        if (assigned < toAssign)
            LOG_ERROR("playerbots", "Not enough unassigned accounts to fulfill RNDbot requirements. Need {} more accounts.", toAssign - assigned);
    }

    // Assign AddClass accounts from highest position if needed
    uint32 neededAddClassAccounts = sPlayerbotAIConfig.AddClassAccountPoolSize;

    if (existingAddClassAccounts < neededAddClassAccounts)
    {
        uint32 toAssign = neededAddClassAccounts - existingAddClassAccounts;
        uint32 assigned = 0;

        for (size_t idx = allRandomBotAccounts.size(); idx-- > 0 && assigned < toAssign;)
        {
            uint32 accountId = allRandomBotAccounts[idx];
            if (currentAssignments[accountId] == 0) // Unassigned
            {
                PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_UPD_ACCOUNT_TYPE);
                stmt->SetData(0, uint8(2));
                stmt->SetData(1, accountId);
                PlayerbotsDatabase.DirectExecute(stmt);
                currentAssignments[accountId] = 2;
                assigned++;
            }
        }

        if (assigned < toAssign)
            LOG_ERROR("playerbots", "Not enough unassigned accounts to fulfill AddClass requirements. Need {} more accounts.", toAssign - assigned);
    }

    // Populate filtered account lists with ALL accounts of each type
    for (auto const& [accountId, accountType] : currentAssignments)
    {
        if (accountType == 1)
            rndBotTypeAccounts.push_back(accountId);
        else if (accountType == 2)
            addClassTypeAccounts.push_back(accountId);
    }

    LOG_INFO("playerbots", "Account type assignment complete: {} RNDbot accounts, {} AddClass accounts, {} unassigned",
             rndBotTypeAccounts.size(), addClassTypeAccounts.size(),
             currentAssignments.size() - rndBotTypeAccounts.size() - addClassTypeAccounts.size());
}

bool RandomPlayerbotMgr::IsAccountType(uint32 accountId, uint8 accountType)
{
    // AssignAccountTypes fixes these two lists at startup and nothing changes them while the server runs,
    // so answer from memory: this is asked on every bot login and from bot trade handling on map threads.
    if (accountType == 1)
        return std::find(rndBotTypeAccounts.begin(), rndBotTypeAccounts.end(), accountId) != rndBotTypeAccounts.end();

    if (accountType == 2)
        return std::find(addClassTypeAccounts.begin(), addClassTypeAccounts.end(), accountId) !=
               addClassTypeAccounts.end();

    PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_SEL_ACCOUNT_TYPE_BY_ACCOUNT_AND_TYPE);
    stmt->SetData(0, accountId);
    stmt->SetData(1, accountType);
    return PlayerbotsDatabase.Query(stmt) != nullptr;
}

bool RandomPlayerbotMgr::IsAddClassAccount(uint32 accountId) const
{
    return std::find(addClassTypeAccounts.begin(), addClassTypeAccounts.end(), accountId) !=
           addClassTypeAccounts.end();
}

// Logs-in bots in 4 phases. Phase 1 logs Alliance bots up to how much is expected according to the faction ratio,
// and Phase 2 logs-in the remainder Horde bots to reach the total maxAllowedBotCount. If maxAllowedBotCount is not
// reached after Phase 2, the function goes back to log-in Alliance bots and reach maxAllowedBotCount. This is done
// because not every account is guaranteed 5A/5H bots, so the true ratio might be skewed by a few percentages.
// Finally, Phase 4 is reached if and only if the value of RandomBotAccountCount is lower than it should.
uint32 RandomPlayerbotMgr::AddRandomBots()
{
    DarkChaos::ScopedUpdateProfiler _prof("Playerbots.AddRandomBots");
    uint32 maxAllowedBotCount = GetEventValue(0, "bot_count");
    static time_t missingBotsTimer = 0;

    if (currentBots.size() < maxAllowedBotCount)
    {
        // Calculate how many bots to add
        maxAllowedBotCount -= currentBots.size();
        maxAllowedBotCount = std::min(sPlayerbotAIConfig.RandomBotsPerInterval, maxAllowedBotCount);

        // Single RNG instance for all shuffling
        std::mt19937 rng(std::chrono::steady_clock::now().time_since_epoch().count());

        // Only need to track the Alliance count, as it's in Phase 1
        uint32 totalRatio = sPlayerbotAIConfig.RandomBotAllianceRatio + sPlayerbotAIConfig.RandomBotHordeRatio;
        uint32 allowedAllianceCount = maxAllowedBotCount * (sPlayerbotAIConfig.RandomBotAllianceRatio) / totalRatio;

        uint32 remainder = maxAllowedBotCount * (sPlayerbotAIConfig.RandomBotAllianceRatio) % totalRatio;

        // Fix #1082: Randomly add one based on reminder
        if (remainder && urand(1, totalRatio) <= remainder)
            allowedAllianceCount++;

        // Pre-map all characters from every RNDbot account.
        struct CharacterInfo
        {
            uint32 guid;
            uint8 rClass;
            uint8 rRace;
            uint32 accountId;
        };
        std::vector<CharacterInfo> allCharacters;

        // One query for the whole pool. Asking per account cost a round trip per RNDbot account (507 on
        // this realm) on every call, and this runs every half second on the world thread while the bots
        // are being added after a restart.
        std::string accountList;
        for (uint32 accountId : rndBotTypeAccounts)
        {
            if (!accountList.empty())
                accountList += ',';

            accountList += std::to_string(accountId);
        }

        if (!accountList.empty())
        {
            if (QueryResult result = CharacterDatabase.Query(
                    "SELECT guid, class, race, account FROM characters WHERE account IN ({})", accountList))
            {
                do
                {
                    Field* fields = result->Fetch();
                    CharacterInfo info;
                    info.guid = fields[0].Get<uint32>();
                    info.rClass = fields[1].Get<uint8>();
                    info.rRace = fields[2].Get<uint8>();
                    info.accountId = fields[3].Get<uint32>();
                    allCharacters.push_back(info);
                } while (result->NextRow());
            }
        }

        // Shuffle for class balance
        std::shuffle(allCharacters.begin(), allCharacters.end(), rng);

        // Separate characters by faction for phased login
        std::vector<CharacterInfo> allianceChars;
        std::vector<CharacterInfo> hordeChars;

        for (auto const& charInfo : allCharacters)
        {
            if (IsAlliance(charInfo.rRace))
                allianceChars.push_back(charInfo);

            else
                hordeChars.push_back(charInfo);
        }

        // Lambda to handle bot login logic
        auto tryLoginBot = [&](CharacterInfo const& charInfo) -> bool
        {
            // DarkChaos: a live "logout" event is RetireBot()'s marker. Upstream #2774 dropped this check along
            // with its periodic rotation, the only other writer, but without it a retired bot logs straight back in.
            if (GetEventValue(charInfo.guid, "add") ||
                GetEventValue(charInfo.guid, "logout") ||
                GetPlayerBot(charInfo.guid) ||
                currentBots.contains(charInfo.guid) ||
                (sPlayerbotAIConfig.DisableDeathKnightLogin && charInfo.rClass == CLASS_DEATH_KNIGHT))
                return false;

            SetEventValue(charInfo.guid, "add", 1, YEAR);
            currentBots.insert(charInfo.guid);

            return true;
        };

        // PHASE 1: Log-in Alliance bots up to allowedAllianceCount
        for (auto const& charInfo : allianceChars)
        {
            if (!allowedAllianceCount)
                break;

            if (tryLoginBot(charInfo))
            {
                maxAllowedBotCount--;
                allowedAllianceCount--;
            }
        }

        // PHASE 2: Log-in Horde bots up to maxAllowedBotCount
        for (auto const& charInfo : hordeChars)
        {
            if (!maxAllowedBotCount)
                break;

            if (tryLoginBot(charInfo))
                maxAllowedBotCount--;
        }

        // PHASE 3: If maxAllowedBotCount wasn't reached, log-in more Alliance bots
        for (auto const& charInfo : allianceChars)
        {
            if (!maxAllowedBotCount)
                break;

            if (tryLoginBot(charInfo))
                maxAllowedBotCount--;
        }

        // PHASE 4: An error is given if maxAllowedBotCount is still not reached
        if (maxAllowedBotCount)
        {
            if (missingBotsTimer == 0)
                missingBotsTimer = time(nullptr);

            if (time(nullptr) - missingBotsTimer >= 10)
            {
                int divisor = RandomPlayerbotFactory::CalculateAvailableCharsPerAccount();
                uint32 moreAccountsNeeded = (maxAllowedBotCount + divisor - 1) / divisor;
                LOG_ERROR("playerbots",
                          "Can't log-in all the requested bots. Try increasing RandomBotAccountCount in your conf file.\n"
                          "{} more accounts needed.", moreAccountsNeeded);
                missingBotsTimer = 0;   // Reset timer so error is not spammed every tick
            }
        }
        else
            missingBotsTimer = 0;       // Reset timer if logins for this interval were successful
    }
    else
        missingBotsTimer = 0;           // Reset timer if there's enough bots

    return currentBots.size();
}

// Whether a randombot can be safely logged out right now for a population downsize. Ineligible Bots are skipped
// and simply get trimmed on a later tick, if they become free and there's still unfulfilled demand for logouts.
bool RandomPlayerbotMgr::IsRemovableBot(Player* bot)
{
    if (!bot || !bot->IsInWorld() || !IsRandomBot(bot))
        return false;

    if (bot->IsInCombat())
        return false;

    // In-flight or mid-teleport.
    if (bot->HasUnitState(UNIT_STATE_IN_FLIGHT) || bot->IsBeingTeleported())
        return false;

    // In a battleground, battlefield (Wintergrasp), arena or any of their queues.
    if (bot->InBattleground() || bot->InBattlefield() || bot->InArena() || bot->InBattlegroundQueue())
        return false;

    // In a dungeon or raid (IsDungeon() covers both).
    if (bot->GetMap()->IsDungeon())
        return false;

    // Controlled by a real player. IsRandomBot is not enough if a real player is logged into a randombot.
    if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
    {
        if (botAI->HasGameClientMaster())
            return false;
    }

    // Grouped with a real player (including a selfbot).
    if (Group* group = bot->GetGroup())
    {
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (IsRealPlayer(member) || IsSelfBot(member))
                return false;
        }
    }

    return true;
}

// Logs out randombots when the online population is above the target count for this cycle.
uint32 RandomPlayerbotMgr::RemoveRandomBots()
{
    uint32 maxAllowedBotCount = GetEventValue(0, "bot_count");

    if (currentBots.size() <= maxAllowedBotCount)
        return 0;

    // Per-tick cap keeps the downsize gradual, matching how AddRandomBots throttles logins.
    uint32 toRemove = std::min(sPlayerbotAIConfig.RandomBotsPerInterval,
                               (uint32)(currentBots.size() - maxAllowedBotCount));

    // Ineligible bots still count toward their faction, as they keep occupying its share.
    std::vector<ObjectGuid> allianceBots;
    std::vector<ObjectGuid> hordeBots;
    uint32 onlineAlliance = 0;
    uint32 onlineHorde = 0;
    for (auto const& [guid, bot] : playerBots)
    {
        if (!IsRandomBot(bot))
            continue;

        bool isAlliance = IsAlliance(bot->getRace());
        if (isAlliance)
            onlineAlliance++;
        else
            onlineHorde++;

        if (!IsRemovableBot(bot))
            continue;

        if (isAlliance)
            allianceBots.push_back(guid);
        else
            hordeBots.push_back(guid);
    }

    // Each faction is trimmed to its share of the target, so one at or below its share is left alone.
    uint32 totalRatio = sPlayerbotAIConfig.RandomBotAllianceRatio + sPlayerbotAIConfig.RandomBotHordeRatio;
    uint32 keepAlliance = maxAllowedBotCount * sPlayerbotAIConfig.RandomBotAllianceRatio / totalRatio;
    uint32 remainder = maxAllowedBotCount * sPlayerbotAIConfig.RandomBotAllianceRatio % totalRatio;
    if (remainder && urand(1, totalRatio) <= remainder)
        keepAlliance++;
    uint32 keepHorde = maxAllowedBotCount - keepAlliance;

    uint32 removeAlliance = onlineAlliance > keepAlliance ? onlineAlliance - keepAlliance : 0;
    uint32 removeHorde = onlineHorde > keepHorde ? onlineHorde - keepHorde : 0;

    // Never remove more than are actually available in each faction this tick.
    removeAlliance = std::min(removeAlliance, (uint32)allianceBots.size());
    removeHorde = std::min(removeHorde, (uint32)hordeBots.size());

    // Proportional split, so a budget-limited tick does not drain one faction first.
    if (removeAlliance + removeHorde > toRemove)
    {
        uint32 budgetAlliance = toRemove * removeAlliance / (removeAlliance + removeHorde);
        removeAlliance = std::min(removeAlliance, budgetAlliance);
        removeHorde = std::min(removeHorde, toRemove - budgetAlliance);
    }

    // playerBots is ordered by GUID, so without a shuffle the lowest GUIDs would always be the ones logged out.
    std::shuffle(allianceBots.begin(), allianceBots.end(), RandomEngine::Instance());
    std::shuffle(hordeBots.begin(), hordeBots.end(), RandomEngine::Instance());

    std::vector<ObjectGuid> toLogout;
    toLogout.insert(toLogout.end(), allianceBots.begin(), allianceBots.begin() + removeAlliance);
    toLogout.insert(toLogout.end(), hordeBots.begin(), hordeBots.begin() + removeHorde);

    // Reuse the same teardown as the 'add' event expiry path from ProcessBot.
    for (ObjectGuid guid : toLogout)
    {
        uint32 bot = guid.GetCounter();
        SetEventValue(bot, "add", 0, 0);
        currentBots.erase(bot);
        LogoutPlayerBot(guid);
    }

    if (!toLogout.empty())
        LOG_DEBUG("playerbots", "Logged-out {} randombots to match target count of {}", toLogout.size(),
                  maxAllowedBotCount);

    return toLogout.size();
}

// Population target for RandomBotCountMode 2: a 24 hour cycle ramping from MinRandomBots at RandomBotCountMinTime
// up to MaxRandomBots at RandomBotCountMaxTime, then back down. The target population count is calculated from the
// clock at each interval, so the count is never desynced by a server shutdown/restart.
uint32 RandomPlayerbotMgr::GetScheduledBotCount()
{
    uint32 minCount = sPlayerbotAIConfig.MinRandomBots;
    uint32 maxCount = sPlayerbotAIConfig.MaxRandomBots;

    // No variation if either of the min/max values are equal to each other.
    if (sPlayerbotAIConfig.RandomBotCountMinTime == sPlayerbotAIConfig.RandomBotCountMaxTime || minCount == maxCount)
        return maxCount;

    // Timings are tracked by the second for accurate ramping.
    std::tm localTime = Acore::Time::TimeBreakdown(GameTime::GetGameTime().count());
    uint32 localTimeOfDay = localTime.tm_hour * HOUR + localTime.tm_min * MINUTE + localTime.tm_sec;
    uint32 minCountTime = sPlayerbotAIConfig.RandomBotCountMinTime * HOUR;
    uint32 maxCountTime = sPlayerbotAIConfig.RandomBotCountMaxTime * HOUR;

    // Offsets run forward from minCountTime and wrap, so a maxCountTime earlier in the day needs no separate case.
    uint32 sinceMinCount = (localTimeOfDay + DAY - minCountTime) % DAY;
    uint32 riseDuration = (maxCountTime + DAY - minCountTime) % DAY;
    uint32 fallDuration = DAY - riseDuration;

    uint64 range = maxCount - minCount; // uint64, for a cursed server with more than 49710 bots.

    if (sinceMinCount < riseDuration)
        return static_cast<uint32>(minCount + range * sinceMinCount / riseDuration);

    return static_cast<uint32>(maxCount - range * (sinceMinCount - riseDuration) / fallDuration);
}

void RandomPlayerbotMgr::LoadBattleMastersCache()
{
    BattleMastersCache.clear();
    BattleMasterSpawnIds.clear();

    LOG_INFO("playerbots", "Loading Battlemasters Cache...");

    QueryResult result = WorldDatabase.Query("SELECT `entry`,`bg_template` FROM `battlemaster_entry`");

    if (!result)
    {
        return;
    }

    std::vector<std::pair<uint32, uint32>> battleMasterEntries;
    do
    {
        Field* fields = result->Fetch();
        uint32 entry = fields[0].Get<uint32>();
        battleMasterEntries.emplace_back(entry, fields[1].Get<uint32>());
        BattleMasterSpawnIds.emplace(entry, 0);
    } while (result->NextRow());

    // Resolve every entry to its first spawn once; 0 marks entries with no static spawn.
    for (auto const& [spawnId, creatureData] : sObjectMgr->GetAllCreatureData())
    {
        auto spawnIt = BattleMasterSpawnIds.find(creatureData.id);
        if (spawnIt != BattleMasterSpawnIds.end() && !spawnIt->second)
            spawnIt->second = spawnId;
    }

    uint32 count = 0;

    for (auto const& [entry, bgTypeId] : battleMasterEntries)
    {
        ++count;

        CreatureTemplate const* bmaster = sObjectMgr->GetCreatureTemplate(entry);
        if (!bmaster)
            continue;

        // A faction that the DBC lacks counts as neutral. Ported from SquidBots (Zyth45/mod-playerbots c390ba5f), idea
        // by yuanf225.
        FactionTemplateEntry const* bmFaction = sFactionTemplateStore.LookupEntry(bmaster->faction);
        uint32 bmFactionId = bmFaction ? bmFaction->faction : 0;
        FactionEntry const* bmParentFaction = sFactionStore.LookupEntry(bmFactionId);
        uint32 bmParentTeam = bmParentFaction ? bmParentFaction->team : 0;
        TeamId bmTeam = TEAM_NEUTRAL;
        if (bmParentTeam == 891)
            bmTeam = TEAM_ALLIANCE;

        if (bmFactionId == 189)
            bmTeam = TEAM_ALLIANCE;

        if (bmParentTeam == 892)
            bmTeam = TEAM_HORDE;

        if (bmFactionId == 66)
            bmTeam = TEAM_HORDE;

        BattleMastersCache[bmTeam][BattlegroundTypeId(bgTypeId)].insert(
            BattleMastersCache[bmTeam][BattlegroundTypeId(bgTypeId)].end(), entry);
        LOG_DEBUG("playerbots", "Cached Battlemaster #{} for BG Type {} ({})", entry, bgTypeId,
                  bmTeam == TEAM_ALLIANCE ? "Alliance"
                  : bmTeam == TEAM_HORDE  ? "Horde"
                                          : "Neutral");
    }

    LOG_INFO("playerbots", ">> Loaded {} battlemaster entries", count);
}

std::vector<uint32> parseBrackets(std::string const& str)
{
    std::vector<uint32> brackets;
    std::stringstream ss(str);
    std::string item;

    while (std::getline(ss, item, ','))
    {
        brackets.push_back(static_cast<uint32>(std::stoi(item)));
    }

    return brackets;
}

void RandomPlayerbotMgr::CheckBgQueue()
{
    if (!BgCheckTimer)
    {
        BgCheckTimer = time(nullptr);
        return;  // Exit immediately after initializing the timer
    }

    if (time(nullptr) < BgCheckTimer)
    {
        return;  // No need to proceed if the current time is less than the timer
    }

    // Update the timer to the current time
    BgCheckTimer = time(nullptr);

    LOG_DEBUG("playerbots", "Checking BG Queue...");

    // Initialize Battleground Data (do not clear here)

    for (int bracket = BG_BRACKET_ID_FIRST; bracket < MAX_BATTLEGROUND_BRACKETS; ++bracket)
    {
        for (int queueType = BATTLEGROUND_QUEUE_AV; queueType < MAX_BATTLEGROUND_QUEUE_TYPES; ++queueType)
        {
            BattlegroundData[queueType][bracket] = BattlegroundInfo();
        }
    }

    // DarkChaos: Hinterland BG. Its queue type has no SharedDefines enumerator, and BATTLEGROUND_QUEUE_HLBG is
    // defined in the scripts library, which modules do not link - so resolve it through the core's own
    // battleground-to-queue table (queue type 14).
    BattlegroundQueueTypeId const hlbgQueueTypeId =
        BattlegroundMgr::BGQueueTypeId(BattlegroundTypeId(DC_BATTLEGROUND_HLBG_TYPE_ID), 0);
    DCHinterlandQueue::ClassCounts hlbgClasses{};  // see DCHinterlandQueueBalance.h

    // A participant may level past the queue's bracket while waiting or inside the match.
    // Use the bracket assigned by the queue or the instance, never their current level.
    auto getQueueBracket = [&](Player* participant, Battleground* bg, uint8 slot,
                               BattlegroundQueueTypeId queueTypeId, uint32 mapId) -> PvPDifficultyEntry const*
    {
        if (participant->InBattleground() && participant->GetCurrentBattlegroundQueueSlot() == slot)
            return bg ? GetBattlegroundBracketById(mapId, bg->GetBracketId()) : nullptr;

        GroupQueueInfo groupInfo;
        BattlegroundQueue& queue = sBattlegroundMgr->GetBattlegroundQueue(queueTypeId);
        if (!queue.GetPlayerGroupInfoData(participant->GetGUID(), &groupInfo))
            return nullptr;
        return GetBattlegroundBracketById(mapId, BattlegroundBracketId(groupInfo.BracketId));
    };

    // Process real players and populate Battleground Data with player/queue count
    // Opens a queue for bots to join
    for (Player* player : players)
    {
        // Skip player if not currently in a queue
        if (!player->InBattlegroundQueue())
            continue;

        Battleground* bg = player->GetBattleground(true);
        if (bg && bg->GetStatus() == STATUS_WAIT_LEAVE)
            continue;

        TeamId teamId = player->GetTeamId();

        for (uint8 queueType = 0; queueType < PLAYER_MAX_BATTLEGROUND_QUEUES; ++queueType)
        {
            BattlegroundQueueTypeId queueTypeId = player->GetBattlegroundQueueTypeId(queueType);
            if (queueTypeId == BATTLEGROUND_QUEUE_NONE)
                continue;

            // Check if real player is able to create/join this queue
            BattlegroundTypeId bgTypeId = sBattlegroundMgr->BGTemplateId(queueTypeId);
            uint32 mapId = sBattlegroundMgr->GetBattlegroundTemplate(bgTypeId)->GetMapId();
            PvPDifficultyEntry const* pvpDiff = getQueueBracket(player, bg, queueType, queueTypeId, mapId);
            if (!pvpDiff)
                continue;

            // If player is allowed, populate the BattlegroundData with the appropriate level requirements
            BattlegroundBracketId bracketId = pvpDiff->GetBracketId();
            BattlegroundData[queueTypeId][bracketId].minLevel = pvpDiff->minLevel;
            BattlegroundData[queueTypeId][bracketId].maxLevel = pvpDiff->maxLevel;

            // Arena logic
            bool isRated = false;
            if (BattlegroundMgr::BGArenaType(queueTypeId))
            {
                BattlegroundQueue& bgQueue = sBattlegroundMgr->GetBattlegroundQueue(queueTypeId);
                GroupQueueInfo ginfo;

                if (bgQueue.GetPlayerGroupInfoData(player->GetGUID(), &ginfo))
                {
                    isRated = ginfo.IsRated;
                }

                if (bgQueue.IsPlayerInvitedToRatedArena(player->GetGUID()) ||
                    (player->InArena() && bg->isRated()))
                    isRated = true;

                if (isRated)
                    BattlegroundData[queueTypeId][bracketId].ratedArenaPlayerCount++;
                else
                    BattlegroundData[queueTypeId][bracketId].skirmishArenaPlayerCount++;
            }
            // BG Logic
            else
            {
                if (teamId == TEAM_ALLIANCE)
                    BattlegroundData[queueTypeId][bracketId].bgAlliancePlayerCount++;
                else
                    BattlegroundData[queueTypeId][bracketId].bgHordePlayerCount++;

                if (queueTypeId == hlbgQueueTypeId && DCHinterlandQueue::ValidSlot(teamId, player->getClass()))
                    ++hlbgClasses[teamId][player->getClass()];

                // If a player has joined the BG, update the instance count in BattlegroundData (for consistency)
                if (player->InBattleground() && player->GetCurrentBattlegroundQueueSlot() == queueType)
                {
                    std::vector<uint32>* instanceIds = nullptr;
                    uint32 instanceId = bg->GetInstanceID();

                    instanceIds = &BattlegroundData[queueTypeId][bracketId].bgInstances;
                    if (instanceIds &&
                        std::find(instanceIds->begin(), instanceIds->end(), instanceId) == instanceIds->end())
                        instanceIds->push_back(instanceId);

                    BattlegroundData[queueTypeId][bracketId].bgInstanceCount = instanceIds->size();

                    std::vector<uint32>& playerInstances = BattlegroundData[queueTypeId][bracketId].bgPlayerInstances;
                    if (std::find(playerInstances.begin(), playerInstances.end(), instanceId) == playerInstances.end())
                        playerInstances.push_back(instanceId);
                    BattlegroundData[queueTypeId][bracketId].bgInstanceCapacity[instanceId] =
                        bg->GetMaxPlayersPerTeam();
                }
            }

            if (!player->IsInvitedForBattlegroundInstance() && !player->InBattleground())
            {
                if (BattlegroundMgr::BGArenaType(queueTypeId))
                {
                    if (isRated)
                        BattlegroundData[queueTypeId][bracketId].activeRatedArenaQueue = 1;
                    else
                        BattlegroundData[queueTypeId][bracketId].activeSkirmishArenaQueue = 1;
                }
                else
                {
                    BattlegroundData[queueTypeId][bracketId].activeBgQueue = 1;
                }
            }
        }
    }

    // Process player bots
    for (auto& [guid, bot] : playerBots)
    {
        if (!bot || !bot->InBattlegroundQueue() || !bot->IsInWorld() || !IsRandomBot(bot))
            continue;

        Battleground* bg = bot->GetBattleground(true);
        if (bg && bg->GetStatus() == STATUS_WAIT_LEAVE)
            continue;

        TeamId teamId = bot->GetTeamId();

        for (uint8 queueType = 0; queueType < PLAYER_MAX_BATTLEGROUND_QUEUES; ++queueType)
        {
            BattlegroundQueueTypeId queueTypeId = bot->GetBattlegroundQueueTypeId(queueType);
            if (queueTypeId == BATTLEGROUND_QUEUE_NONE)
                continue;

            BattlegroundTypeId bgTypeId = sBattlegroundMgr->BGTemplateId(queueTypeId);
            uint32 mapId = sBattlegroundMgr->GetBattlegroundTemplate(bgTypeId)->GetMapId();
            PvPDifficultyEntry const* pvpDiff = getQueueBracket(bot, bg, queueType, queueTypeId, mapId);
            if (!pvpDiff)
                continue;

            BattlegroundBracketId bracketId = pvpDiff->GetBracketId();
            BattlegroundData[queueTypeId][bracketId].minLevel = pvpDiff->minLevel;
            BattlegroundData[queueTypeId][bracketId].maxLevel = pvpDiff->maxLevel;

            if (BattlegroundMgr::BGArenaType(queueTypeId))
            {
                bool isRated = false;
                BattlegroundQueue& bgQueue = sBattlegroundMgr->GetBattlegroundQueue(queueTypeId);
                GroupQueueInfo ginfo;

                if (bgQueue.GetPlayerGroupInfoData(guid, &ginfo))
                {
                    isRated = ginfo.IsRated;
                }

                if (bgQueue.IsPlayerInvitedToRatedArena(guid) || (bot->InArena() && bg->isRated()))
                    isRated = true;

                if (isRated)
                    BattlegroundData[queueTypeId][bracketId].ratedArenaBotCount++;
                else
                    BattlegroundData[queueTypeId][bracketId].skirmishArenaBotCount++;
            }
            else
            {
                if (teamId == TEAM_ALLIANCE)
                    BattlegroundData[queueTypeId][bracketId].bgAllianceBotCount++;
                else
                    BattlegroundData[queueTypeId][bracketId].bgHordeBotCount++;

                if (queueTypeId == hlbgQueueTypeId && DCHinterlandQueue::ValidSlot(teamId, bot->getClass()))
                    ++hlbgClasses[teamId][bot->getClass()];
            }

            if (bot->InBattleground() && bot->GetCurrentBattlegroundQueueSlot() == queueType)
            {
                std::vector<uint32>* instanceIds = nullptr;
                uint32 instanceId = bg->GetInstanceID();
                bool isArena = false;
                bool isRated = false;

                // Arena logic
                if (bot->InArena())
                {
                    isArena = true;
                    if (bg->isRated())
                    {
                        isRated = true;
                        instanceIds = &BattlegroundData[queueTypeId][bracketId].ratedArenaInstances;
                    }
                    else
                    {
                        instanceIds = &BattlegroundData[queueTypeId][bracketId].skirmishArenaInstances;
                    }
                }
                // BG Logic
                else
                {
                    instanceIds = &BattlegroundData[queueTypeId][bracketId].bgInstances;
                    BattlegroundData[queueTypeId][bracketId].bgInstanceCapacity[instanceId] =
                        bg->GetMaxPlayersPerTeam();
                    ++BattlegroundData[queueTypeId][bracketId].bgInstanceBots[instanceId][teamId];
                }

                if (instanceIds &&
                    std::find(instanceIds->begin(), instanceIds->end(), instanceId) == instanceIds->end())
                    instanceIds->push_back(instanceId);

                if (isArena)
                {
                    if (isRated)
                        BattlegroundData[queueTypeId][bracketId].ratedArenaInstanceCount = instanceIds->size();
                    else
                        BattlegroundData[queueTypeId][bracketId].skirmishArenaInstanceCount = instanceIds->size();
                }
                else
                {
                    BattlegroundData[queueTypeId][bracketId].bgInstanceCount = instanceIds->size();
                }
            }
        }
    }

    // If enabled, wait for the bots to have logged in before queueing for Arena's / BG's.
    // DarkChaos: 99% is enough. Waiting for every single one stopped all auto-joined BGs for good as soon as
    // a few bots could not be replaced.
    constexpr uint32 autoJoinOnlinePct = 99;
    if (sPlayerbotAIConfig.RandomBotAutoJoinBG &&
        playerBots.size() * 100 >= static_cast<size_t>(GetMaxAllowedBotCount()) * autoJoinOnlinePct)
    {
        uint32 randomBotAutoJoinArenaBracket = sPlayerbotAIConfig.RandomBotAutoJoinArenaBracket;
        uint32 randomBotAutoJoinBGRatedArena2v2Count = sPlayerbotAIConfig.RandomBotAutoJoinBGRatedArena2v2Count;
        uint32 randomBotAutoJoinBGRatedArena3v3Count = sPlayerbotAIConfig.RandomBotAutoJoinBGRatedArena3v3Count;
        uint32 randomBotAutoJoinBGRatedArena5v5Count = sPlayerbotAIConfig.RandomBotAutoJoinBGRatedArena5v5Count;

        uint32 randomBotAutoJoinBGICCount = sPlayerbotAIConfig.RandomBotAutoJoinBGICCount;
        uint32 randomBotAutoJoinBGEYCount = sPlayerbotAIConfig.RandomBotAutoJoinBGEYCount;
        uint32 randomBotAutoJoinBGAVCount = sPlayerbotAIConfig.RandomBotAutoJoinBGAVCount;
        uint32 randomBotAutoJoinBGABCount = sPlayerbotAIConfig.RandomBotAutoJoinBGABCount;
        uint32 randomBotAutoJoinBGWSCount = sPlayerbotAIConfig.RandomBotAutoJoinBGWSCount;
        uint32 randomBotAutoJoinBGHLBGCount = sPlayerbotAIConfig.RandomBotAutoJoinBGHLBGCount;  // DarkChaos

        std::vector<uint32> icBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinICBrackets);
        std::vector<uint32> eyBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinEYBrackets);
        std::vector<uint32> avBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinAVBrackets);
        std::vector<uint32> abBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinABBrackets);
        std::vector<uint32> wsBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinWSBrackets);
        // DarkChaos: Hinterland BG
        std::vector<uint32> hlbgBrackets = parseBrackets(sPlayerbotAIConfig.RandomBotAutoJoinHLBGBrackets);

        // Check both bgInstanceCount / bgInstances.size
        // to help counter against potentional inconsistencies
        auto updateRatedArenaInstanceCount = [&](uint32 queueType, uint32 bracket, uint32 minCount)
        {
            if (BattlegroundData[queueType][bracket].activeRatedArenaQueue == 0 &&
                BattlegroundData[queueType][bracket].ratedArenaInstanceCount < minCount &&
                BattlegroundData[queueType][bracket].ratedArenaInstances.size() < minCount)
                BattlegroundData[queueType][bracket].activeRatedArenaQueue = 1;
        };

        auto updateBGInstanceCount = [&](uint32 queueType, std::vector<uint32> brackets, uint32 minCount)
        {
            for (uint32 bracket : brackets)
            {
                BattlegroundData[queueType][bracket].bgAutoJoinTarget = minCount;
                if (BattlegroundData[queueType][bracket].activeBgQueue == 0 &&
                    BattlegroundData[queueType][bracket].bgInstanceCount < minCount &&
                    BattlegroundData[queueType][bracket].bgInstances.size() < minCount)
                {
                    BattlegroundData[queueType][bracket].activeBgQueue = 1;

                    // DarkChaos: the level range is otherwise only filled in from a player or bot already
                    // in the queue, and LogBattlegroundInfo skips brackets without one - so a queue opened
                    // here for nobody never showed up in the log as "Active Queue: 1".
                    if (BattlegroundData[queueType][bracket].minLevel == 0)
                    {
                        BattlegroundTypeId bgTypeId = BattlegroundMgr::BGTemplateId(BattlegroundQueueTypeId(queueType));
                        Battleground* bgTemplate = sBattlegroundMgr->GetBattlegroundTemplate(bgTypeId);
                        PvPDifficultyEntry const* pvpDiff = bgTemplate
                            ? GetBattlegroundBracketById(bgTemplate->GetMapId(), BattlegroundBracketId(bracket))
                            : nullptr;
                        if (pvpDiff)
                        {
                            BattlegroundData[queueType][bracket].minLevel = pvpDiff->minLevel;
                            BattlegroundData[queueType][bracket].maxLevel = pvpDiff->maxLevel;
                        }
                    }
                }
            }
        };

        // Update rated arena instance counts
        updateRatedArenaInstanceCount(BATTLEGROUND_QUEUE_2v2, randomBotAutoJoinArenaBracket,
                                      randomBotAutoJoinBGRatedArena2v2Count);
        updateRatedArenaInstanceCount(BATTLEGROUND_QUEUE_3v3, randomBotAutoJoinArenaBracket,
                                      randomBotAutoJoinBGRatedArena3v3Count);
        updateRatedArenaInstanceCount(BATTLEGROUND_QUEUE_5v5, randomBotAutoJoinArenaBracket,
                                      randomBotAutoJoinBGRatedArena5v5Count);

        // Update battleground instance counts
        updateBGInstanceCount(BATTLEGROUND_QUEUE_IC, icBrackets, randomBotAutoJoinBGICCount);
        updateBGInstanceCount(BATTLEGROUND_QUEUE_EY, eyBrackets, randomBotAutoJoinBGEYCount);
        updateBGInstanceCount(BATTLEGROUND_QUEUE_AV, avBrackets, randomBotAutoJoinBGAVCount);
        updateBGInstanceCount(BATTLEGROUND_QUEUE_AB, abBrackets, randomBotAutoJoinBGABCount);
        updateBGInstanceCount(BATTLEGROUND_QUEUE_WS, wsBrackets, randomBotAutoJoinBGWSCount);

        // DarkChaos: Hinterland BG, queue type resolved at the top. Count 0 (the default) leaves the queue untouched.
        if (hlbgQueueTypeId != BATTLEGROUND_QUEUE_NONE)
            updateBGInstanceCount(hlbgQueueTypeId, hlbgBrackets, randomBotAutoJoinBGHLBGCount);
    }

    // DarkChaos: the recount replaces what JoinQueue added since the last check, see DCHinterlandQueueBalance.h
    DCHinterlandQueue::Balance::Instance().Store(hlbgClasses);
    if (std::string const mix = DCHinterlandQueue::Describe(hlbgClasses); !mix.empty())
        LOG_INFO("playerbots", "BG:HLBG class mix A/H: {}", mix);

    LogBattlegroundInfo();
}

void RandomPlayerbotMgr::LogBattlegroundInfo()
{
    for (auto const& queueTypePair : BattlegroundData)
    {
        uint8 queueType = queueTypePair.first;

        BattlegroundQueueTypeId queueTypeId = BattlegroundQueueTypeId(queueType);

        if (uint8 type = BattlegroundMgr::BGArenaType(queueTypeId))
        {
            for (auto const& bracketIdPair : queueTypePair.second)
            {
                auto& bgInfo = bracketIdPair.second;
                if (bgInfo.minLevel == 0)
                    continue;
                LOG_INFO("playerbots",
                         "ARENA:{} {}: Player (Skirmish:{}, Rated:{}) Bots (Skirmish:{}, Rated:{}) Total (Skirmish:{} "
                         "Rated:{}), Instances (Skirmish:{} Rated:{})",
                         type == ARENA_TYPE_2v2   ? "2v2"
                         : type == ARENA_TYPE_3v3 ? "3v3"
                                                  : "5v5",
                         std::to_string(bgInfo.minLevel) + "-" + std::to_string(bgInfo.maxLevel),
                         bgInfo.skirmishArenaPlayerCount, bgInfo.ratedArenaPlayerCount, bgInfo.skirmishArenaBotCount,
                         bgInfo.ratedArenaBotCount, bgInfo.skirmishArenaPlayerCount + bgInfo.skirmishArenaBotCount,
                         bgInfo.ratedArenaPlayerCount + bgInfo.ratedArenaBotCount, bgInfo.skirmishArenaInstanceCount,
                         bgInfo.ratedArenaInstanceCount);
            }
            continue;
        }

        BattlegroundTypeId bgTypeId = BattlegroundMgr::BGTemplateId(queueTypeId);
        std::string _bgType;
        switch (bgTypeId)
        {
            case BATTLEGROUND_AV:
                _bgType = "AV";
                break;
            case BATTLEGROUND_WS:
                _bgType = "WSG";
                break;
            case BATTLEGROUND_AB:
                _bgType = "AB";
                break;
            case BATTLEGROUND_EY:
                _bgType = "EotS";
                break;
            case BATTLEGROUND_RB:
                _bgType = "Random";
                break;
            case BATTLEGROUND_SA:
                _bgType = "SotA";
                break;
            case BATTLEGROUND_IC:
                _bgType = "IoC";
                break;
            // DarkChaos: Hinterland BG has no BattlegroundTypeId enumerator, see DCHinterlandTactics.h
            case BattlegroundTypeId(DC_BATTLEGROUND_HLBG_TYPE_ID):
                _bgType = "HLBG";
                break;
            default:
                _bgType = "Other";
                break;
        }

        for (auto const& bracketIdPair : queueTypePair.second)
        {
            auto& bgInfo = bracketIdPair.second;
            if (bgInfo.minLevel == 0)
                continue;

            LOG_INFO("playerbots",
                     "BG:{} {}: Player ({}:{}) Bot ({}:{}) Total (A:{} H:{}), Instances {}, Active Queue: {}", _bgType,
                     std::to_string(bgInfo.minLevel) + "-" + std::to_string(bgInfo.maxLevel),
                     bgInfo.bgAlliancePlayerCount, bgInfo.bgHordePlayerCount, bgInfo.bgAllianceBotCount,
                     bgInfo.bgHordeBotCount, bgInfo.bgAlliancePlayerCount + bgInfo.bgAllianceBotCount,
                     bgInfo.bgHordePlayerCount + bgInfo.bgHordeBotCount, bgInfo.bgInstanceCount, bgInfo.activeBgQueue);
        }
    }
    LOG_DEBUG("playerbots", "BG Queue check finished");
}

void RandomPlayerbotMgr::CheckLfgQueue()
{
    if (!LfgCheckTimer || time(nullptr) > (LfgCheckTimer + 30))
        LfgCheckTimer = time(nullptr);

    LOG_DEBUG("playerbots", "Checking LFG Queue...");

    // Clear LFG list
    LfgDungeons[TEAM_ALLIANCE].clear();
    LfgDungeons[TEAM_HORDE].clear();

    for (std::vector<Player*>::iterator i = players.begin(); i != players.end(); ++i)
    {
        Player* player = *i;
        if (!player || !player->IsInWorld())
            continue;

        Group* group = player->GetGroup();
        ObjectGuid guid = group ? group->GetGUID() : player->GetGUID();

        lfg::LfgState gState = sLFGMgr->GetState(guid);
        if (gState != lfg::LFG_STATE_NONE && gState < lfg::LFG_STATE_DUNGEON)
        {
            lfg::LfgDungeonSet const& dList = sLFGMgr->GetSelectedDungeons(player->GetGUID());
            for (lfg::LfgDungeonSet::const_iterator itr = dList.begin(); itr != dList.end(); ++itr)
            {
                lfg::LFGDungeonData const* dungeon = sLFGMgr->GetLFGDungeon(*itr);
                if (!dungeon)
                    continue;

                LfgDungeons[player->GetTeamId()].push_back(dungeon->id);
            }
        }
    }

    LOG_DEBUG("playerbots", "LFG Queue check finished");
}

void RandomPlayerbotMgr::CheckPlayers()
{
    if (!PlayersCheckTimer || time(nullptr) > (PlayersCheckTimer + 60))
        PlayersCheckTimer = time(nullptr);

    LOG_INFO("playerbots", "Checking Players...");

    if (!playersLevel)
        playersLevel = sPlayerbotAIConfig.RandomBotStartingLevel;

    for (std::vector<Player*>::iterator i = players.begin(); i != players.end(); ++i)
    {
        Player* player = *i;

        if (player->IsGameMaster())
            continue;

        // if (player->GetSession()->GetSecurity() > SEC_PLAYER)
        //     continue;

        if (player->GetLevel() > playersLevel)
            playersLevel = player->GetLevel() + 3;
    }

    LOG_INFO("playerbots", "Max player level is {}, max bot level set to {}", playersLevel - 3, playersLevel);
}

void RandomPlayerbotMgr::ScheduleRandomize(uint32 bot, uint32 time) { SetEventValue(bot, "randomize", 1, time); }

void RandomPlayerbotMgr::ScheduleTeleport(uint32 bot, uint32 time)
{
    if (!time)
        time = 60 + urand(sPlayerbotAIConfig.RandomBotUpdateInterval, sPlayerbotAIConfig.RandomBotUpdateInterval * 3);

    SetEventValue(bot, "teleport", 1, time);
}

void RandomPlayerbotMgr::ScheduleChangeStrategy(uint32 bot, uint32 time)
{
    if (!time)
        time = urand(sPlayerbotAIConfig.MinRandomBotChangeStrategyTime,
                     sPlayerbotAIConfig.MaxRandomBotChangeStrategyTime);

    SetEventValue(bot, "change_strategy", 1, time);
}

bool RandomPlayerbotMgr::ProcessBot(uint32 bot)
{
    ObjectGuid botGUID = ObjectGuid::Create<HighGuid::Player>(bot);
    Player* player = GetPlayerBot(botGUID);
    PlayerbotAI* botAI = player ? GET_PLAYERBOT_AI(player) : nullptr;

    uint32 isValid = GetEventValue(bot, "add");
    if (!isValid)
    {
        if (!player || !player->GetGroup())
        {
            if (player)
                LOG_DEBUG("playerbots", "Bot #{} {}:{} <{}>: log out", bot, IsAlliance(player->getRace()) ? "A" : "H",
                          player->GetLevel(), player->GetName().c_str());
            else
                LOG_DEBUG("playerbots", "Bot #{}: log out", bot);

            SetEventValue(bot, "add", 0, 0);
            currentBots.erase(bot);

            if (player)
                LogoutPlayerBot(botGUID);
        }

        return false;
    }

    uint32 randomTime;
    if (!player)
    {
        AddPlayerBot(botGUID, 0);
        randomTime = urand(1, 2);

        uint32 randomBotUpdateInterval = _isBotInitializing ? 1 : sPlayerbotAIConfig.RandomBotUpdateInterval;
        randomTime = urand(std::max(5, static_cast<int>(randomBotUpdateInterval * 0.5)),
                           std::max(12, static_cast<int>(randomBotUpdateInterval * 2)));
        SetEventValue(bot, "update", 1, randomTime);

        // do not randomize or teleport immediately after server start (prevent lagging)
        if (!GetEventValue(bot, "randomize"))
        {
            randomTime = urand(3, std::max(4, static_cast<int>(randomBotUpdateInterval * 0.4)));
            ScheduleRandomize(bot, randomTime);
        }
        if (!GetEventValue(bot, "teleport"))
        {
            randomTime = urand(std::max(7, static_cast<int>(randomBotUpdateInterval * 0.7)),
                               std::max(14, static_cast<int>(randomBotUpdateInterval * 1.4)));
            ScheduleTeleport(bot, randomTime);
        }

        return true;
    }

    if (!player->IsInWorld())
        return false;

    if (player->GetGroup() || player->HasUnitState(UNIT_STATE_IN_FLIGHT))
        return false;

    uint32 update = GetEventValue(bot, "update");
    if (!update)
    {
        if (botAI)
            botAI->GetAiObjectContext()->GetValue<bool>("random bot update")->Set(true);

        bool update = true;
        if (botAI)
        {
            // botAI->GetAiObjectContext()->GetValue<bool>("random bot update")->Set(true);
            if (!sRandomPlayerbotMgr.IsRandomBot(player))
                update = false;

            if (player->GetGroup() && botAI->GetGroupLeader())
            {
                PlayerbotAI* groupLeaderBotAI = GET_PLAYERBOT_AI(botAI->GetGroupLeader());
                if (!groupLeaderBotAI || IsSelfBot(botAI->GetGroupLeader()))
                    update = false;
            }

            // if (botAI->HasPlayerNearby(sPlayerbotAIConfig.GrindDistance))
            //     update = false;
        }

        if (update)
            ProcessBot(player);

        randomTime = urand(sPlayerbotAIConfig.MinRandomBotReviveTime, sPlayerbotAIConfig.MaxRandomBotReviveTime);
        SetEventValue(bot, "update", 1, randomTime);

        return true;
    }

    return false;
}

bool RandomPlayerbotMgr::ProcessBot(Player* bot)
{

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return false;

    // DarkChaos: a bot in a bot dungeon run belongs to the run until it hands the bot back. The run's
    // group is led by a random bot, so the leave-group rule below would break it up, and the
    // re-rolls, teleports and revives further down would pull a member out of the instance. Reached
    // through the "random bot update" action, which no real player nearby ever holds off in there.
    if (DCBotMythicRun::IsManaged(bot->GetGUID()))
        return false;

    if (bot->InBattleground())
        return false;

    if (bot->InBattlegroundQueue())
        return false;

     uint32 botId = bot->GetGUID().GetCounter();

    // if death revive
    if (bot->isDead())
    {
        if (!GetEventValue(botId, "dead"))
        {
            uint32 randomTime =
                urand(sPlayerbotAIConfig.MinRandomBotReviveTime, sPlayerbotAIConfig.MaxRandomBotReviveTime);
            LOG_DEBUG("playerbots", "Mark bot {} as dead, will be revived in {}s.", bot->GetName().c_str(),
                      randomTime);
            SetEventValue(botId, "dead", 1, DAY);
            SetEventValue(botId, "revive", 1, randomTime);
            return false;
        }

        if (!GetEventValue(botId, "revive"))
        {
            Revive(bot);
            return true;
        }

        return false;
    }

    // leave group if leader is rndbot
    Group* group = bot->GetGroup();
    if (group && !group->isLFGGroup() && IsRandomBot(group->GetLeader()))
    {
        botAI->LeaveOrDisbandGroup();
        LOG_INFO("playerbots", "Bot {} remove from group since leader is random bot.", bot->GetName().c_str());
    }

    // A bot on Azshara Crater without a slot leaves it, whatever it is doing. A death knight below the
    // ordinary death knight level is re-rolled first, because off the crater it belongs to Ebon Hold.
    if (IsCraterSurplus(bot))
    {
        LOG_DEBUG("playerbots", "Bot #{} <{}>: no Azshara Crater slot, moving it off the crater", botId,
                  bot->GetName());
        if (bot->getClass() == CLASS_DEATH_KNIGHT && bot->GetLevel() < DeathKnightLevelFloor(bot))
            RandomizeFirst(bot);
        else
            RandomTeleportForLevel(bot);

        return true;
    }

    // A death knight below its floor anywhere else is re-rolled now, not when its randomize timer comes up
    // (up to MaxRandomBotRandomizeTime away): until then it is stuck in that death loop.
    if (bot->getClass() == CLASS_DEATH_KNIGHT && bot->GetLevel() < DeathKnightLevelFloor(bot))
    {
        LOG_DEBUG("playerbots", "Bot #{} <{}>: death knight at level {}, below its floor, re-rolled", botId,
                  bot->GetName(), bot->GetLevel());
        RandomizeFirst(bot);
        return true;
    }

    // Same for a capped leveling continent (DCMapRoster). While every hub for its level is full it stays put
    // without a slot and tries again next time.
    if (DCMapRoster::IsCapped(bot->GetMapId()) && !DCMapRoster::Claim(bot->GetMapId(), bot->GetGUID().GetCounter()))
    {
        LOG_DEBUG("playerbots", "Bot #{} <{}>: no slot on map {}, moving it off", botId, bot->GetName(),
                  bot->GetMapId());
        RandomTeleportForLevel(bot);
        return true;
    }

    // only randomize and teleport idle bots
    bool idleBot = false;
    if (TravelTarget* target = botAI->GetAiObjectContext()->GetValue<TravelTarget*>("travel target")->Get())
    {
        if (target->getTravelState() == TravelState::TRAVEL_STATE_IDLE)
        {
            idleBot = true;
        }
    }
    else
    {
        idleBot = true;
    }

    // The new RPG strategy does not set the travel target, so the test above always finds the bot idle.
    if (sPlayerbotAIConfig.EnableNewRpgStrategy)
    {
        NewRpgStatus const status = botAI->rpgInfo.GetStatus();
        idleBot = !bot->GetTransport() &&
                  (status == RPG_IDLE || status == RPG_REST || status == RPG_WANDER_RANDOM || status == RPG_WANDER_NPC);
    }

    if (idleBot)
    {
        // randomize
        uint32 randomize = GetEventValue(botId, "randomize");

        // Same test as Randomize(): these bots get RandomizeFirst, their first level and gear, so they never wait.
        bool const needsFirstRandomize = bot->GetLevel() < 3 ||
            (bot->GetLevel() < 56 && bot->getClass() == CLASS_DEATH_KNIGHT);
        if (!randomize && !needsFirstRandomize && _repeatRandomizeBudget.fetch_sub(1) <= 0)
        {
            // Over this pass's budget: the event stays due and a later pass picks the bot up.
            ++_repeatRandomizeDeferred;
        }
        else if (!randomize)
        {
            // bool randomiser = true;
            // if (player->GetGuildId())
            // {
            //     if (Guild* guild = sGuildMgr->GetGuildById(player->GetGuildId()))
            //     {
            //         if (guild->GetLeaderGUID() == player->GetGUID())
            //         {
            //             for (std::vector<Player*>::iterator i = players.begin(); i != players.end(); ++i)
            //                 GuildTaskMgr::instance().Update(*i, player);
            //         }

            //         uint32 accountId = sCharacterCache->GetCharacterAccountIdByGuid(guild->GetLeaderGUID());
            //         if (!sPlayerbotAIConfig.IsInRandomAccountList(accountId))
            //         {
            //             uint8 rank = player->GetRank();
            //             randomiser = rank < 4 ? false : true;
            //         }
            //     }
            // }
            // if (randomiser)
            // {
            Randomize(bot);
            LOG_DEBUG("playerbots", "Bot #{} {}:{} <{}>: randomized", botId,
                      bot->GetTeamId() == TEAM_ALLIANCE ? "A" : "H", bot->GetLevel(), bot->GetName());
            uint32 randomTime =
                urand(sPlayerbotAIConfig.MinRandomBotRandomizeTime, sPlayerbotAIConfig.MaxRandomBotRandomizeTime);
            ScheduleRandomize(botId, randomTime);
            return true;
        }

        // uint32 changeStrategy = GetEventValue(bot, "change_strategy");
        // if (!changeStrategy)
        // {
        //     LOG_INFO("playerbots", "Changing strategy for bot  #{} <{}>", bot, player->GetName().c_str());
        //     ChangeStrategy(player);
        //     return true;
        // }

        uint32 teleport = GetEventValue(botId, "teleport");
        if (!teleport)
        {
            LOG_DEBUG("playerbots", "Bot #{} <{}>: teleport for level and refresh", botId, bot->GetName());
            Refresh(bot);
            uint32 time = urand(sPlayerbotAIConfig.MinRandomBotTeleportInterval,
                                sPlayerbotAIConfig.MaxRandomBotTeleportInterval);
            // DarkChaos: world quests keep a bot busy for less than an hour, and it may find nothing else there.
            if (TeleportToWorldQuests(bot))
                time = std::min<uint32>(time, urand(40 * MINUTE, 60 * MINUTE));
            else
                RandomTeleportForLevel(bot);
            ScheduleTeleport(botId, time);
            return true;
        }
    }

    return false;
}

void RandomPlayerbotMgr::Revive(Player* player)
{
    uint32 bot = player->GetGUID().GetCounter();

    // LOG_INFO("playerbots", "Bot {} revived", player->GetName().c_str());
    SetEventValue(bot, "dead", 0, 0);
    SetEventValue(bot, "revive", 0, 0);

    Refresh(player);
    // Under level 6 the grinding hubs are the starting area: a bot revived there rises where it lay instead of
    // appearing at the start (Playerbots.DCLevelupTeleportGuard). Ported from SquidBots (Zyth45/mod-playerbots
    // 1267285c).
    if (LevelTeleportGuard() && player->GetLevel() < LEVEL_TELEPORT_GUARD_MIN_LEVEL)
        return;

    RandomTeleportGrindForLevel(player);
}

namespace
{
// What RandomTeleport reads of a candidate location; the same for every bot of one phase and collision height.
struct TeleportSpot
{
    uint32 zoneId = 0;
    uint32 areaId = 0;
    bool inWater = false;
    float ground = INVALID_HEIGHT;
};

std::mutex TeleportSpotsLock;
std::unordered_map<std::string, TeleportSpot> TeleportSpots;  // map:x:y:z:phase:collision height -> spot

// Each terrain lookup takes the target map's grid lock and may load the cell from disk, from whichever map thread the
// bot is on; read a location once, then remember it. Ported from SquidBots (Zyth45/mod-playerbots 42df5dd4).
TeleportSpot SpotOf(Map* map, Player* bot, float x, float y, float z)
{
    uint32 const phase = bot->GetPhaseMask();
    float const height = bot->GetCollisionHeight();
    std::string const key = std::to_string(map->GetId()) + ":" + std::to_string(x) + ":" + std::to_string(y) + ":" +
                            std::to_string(z) + ":" + std::to_string(phase) + ":" + std::to_string(height);
    {
        std::lock_guard<std::mutex> guard(TeleportSpotsLock);
        auto const it = TeleportSpots.find(key);
        if (it != TeleportSpots.end())
            return it->second;
    }

    TeleportSpot spot;
    spot.zoneId = map->GetZoneId(phase, x, y, z);
    spot.areaId = map->GetAreaId(phase, x, y, z);
    spot.inWater = map->IsInWater(phase, x, y, z, height);
    spot.ground = map->GetHeight(phase, x, y, z + 0.5f);

    std::lock_guard<std::mutex> guard(TeleportSpotsLock);
    if (TeleportSpots.size() > 200000)
        TeleportSpots.clear();
    TeleportSpots.emplace(key, spot);
    return spot;
}

// Where a teleport to a banker arrives: the banker stands inside its bank, and every bot sent there (a quarter of the
// level teleports, ProbTeleToBankers) stood in the bank with its home set there; SquidBots counted 49 teleports of 44
// bots into the Stormwind bank in 25 minutes. The arrival is now the first point around the banker, ring after ring
// (10 to 40 yards, 16 directions), that is outdoors, out of water, within 6 yards of the banker's floor and on the
// terrain itself (within a yard of the map's grid, never a roof by the door). The banker's own spot when it stands
// outdoors already or none is found (a city built on a model floor only). Once per banker spot. Ported from
// Zyth45/mod-playerbots 42d8a337 and 22df48f7.
std::mutex BankArrivalsLock;
std::unordered_map<std::string, WorldLocation> BankArrivals;  // map:x:y:z of the banker -> the arrival

WorldLocation BankArrival(WorldLocation const& banker)
{
    std::string const key = std::to_string(banker.GetMapId()) + ":" + std::to_string(banker.GetPositionX()) + ":" +
                            std::to_string(banker.GetPositionY()) + ":" + std::to_string(banker.GetPositionZ());
    {
        std::lock_guard<std::mutex> guard(BankArrivalsLock);
        auto const it = BankArrivals.find(key);
        if (it != BankArrivals.end())
            return it->second;
    }

    static constexpr float Rings[] = {10.0f, 15.0f, 20.0f, 25.0f, 30.0f, 35.0f, 40.0f};
    static constexpr uint32 Directions = 16;
    static constexpr float MaxRise = 6.0f;          // from the banker's floor
    static constexpr float OnTerrain = 1.0f;        // over the map's grid height

    WorldLocation arrival = banker;
    if (Map* map = sMapMgr->FindMap(banker.GetMapId(), 0))
    {
        PositionFullTerrainStatus here;
        map->GetFullTerrainStatusForPosition(PHASEMASK_NORMAL, banker.GetPositionX(), banker.GetPositionY(),
                                             banker.GetPositionZ() + 0.5f, 2.0f, here);
        bool found = here.outdoors;
        for (float const ring : Rings)
        {
            for (uint32 i = 0; i < Directions && !found; ++i)
            {
                float const angle = 2.0f * float(M_PI) * float(i) / float(Directions);
                float const x = banker.GetPositionX() + ring * std::cos(angle);
                float const y = banker.GetPositionY() + ring * std::sin(angle);
                float const z = map->GetHeight(PHASEMASK_NORMAL, x, y, banker.GetPositionZ() + 4.0f);
                float const grid = map->GetGridHeight(x, y);
                if (z <= INVALID_HEIGHT || grid <= INVALID_HEIGHT || std::fabs(z - banker.GetPositionZ()) > MaxRise ||
                    z - grid > OnTerrain)
                    continue;

                PositionFullTerrainStatus there;
                map->GetFullTerrainStatusForPosition(PHASEMASK_NORMAL, x, y, z + 0.5f, 2.0f, there);
                if (there.outdoors && there.liquidInfo.Status == LIQUID_MAP_NO_WATER)
                {
                    arrival = WorldLocation(banker.GetMapId(), x, y, z, banker.GetOrientation());
                    found = true;
                }
            }

            if (found)
                break;
        }
    }

    std::lock_guard<std::mutex> guard(BankArrivalsLock);
    BankArrivals.emplace(key, arrival);
    return arrival;
}
}

// How far a real player sees a bot appear: the departure check of RandomTeleport uses the same 150 yards.
static constexpr float TELEPORT_ARRIVAL_SEEN_RANGE = 150.0f;

bool RandomPlayerbotMgr::LevelTeleportGuard()
{
    return sConfigMgr->GetOption<bool>("Playerbots.DCLevelupTeleportGuard", true, false);
}

bool RandomPlayerbotMgr::RandomTeleport(Player* bot, std::vector<WorldLocation>& locs, bool hearth, bool guardArrival)
{
    // ignore when alrdy teleported or not in the world yet.
    if (bot->IsBeingTeleported() || !bot->IsInWorld())
        return false;

    // no teleport / movement update when rooted.
    if (bot->IsRooted())
        return false;

    // ignore when in queue for battle grounds.
    if (bot->InBattlegroundQueue())
        return false;

    // ignore when in battle grounds or arena.
    if (bot->InBattleground() || bot->InArena())
        return false;

    // ignore when in group (e.g. world, dungeons, raids) and leader is not a player.
    if (bot->GetGroup() && !bot->GetGroup()->IsLeader(bot->GetGUID()))
        return false;

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (botAI)
    {
        // ignore when in when taxi with boat/zeppelin and has players nearby
        if (bot->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) && bot->HasUnitState(UNIT_STATE_IGNORE_PATHFINDING) &&
            botAI->HasPlayerNearby())
            return false;
    }

    // if (sPlayerbotAIConfig.RandomBotRpgChance < 0)
    //     return;

    if (locs.empty())
    {
        LOG_DEBUG("playerbots", "Cannot teleport bot {} - no locations available", bot->GetName().c_str());
        return false;
    }

    std::vector<WorldPosition> tlocs;
    for (auto& loc : locs)
        tlocs.push_back(WorldPosition(loc));
    // A crater resident that has not outgrown it never leaves it; one that has is free to go
    // anywhere. Any other bot may go there only while a slot is free.
    uint32 const craterMapId = BotStartLocations::GetCraterStart().mapId;
    ObjectGuid::LowType const botGuid = bot->GetGUID().GetCounter();
    bool const stayInCrater = StaysInCrater(bot);
    bool const craterOpen = CraterRoster::IsResident(botGuid) || CraterRoster::HasFreeSlot();
    // Capped leveling continents (DCMapRoster): only while the bot holds a slot there or one is free.
    std::map<uint32, bool> dcMapOpen;
    for (auto const& [mapId, cap] : sPlayerbotAIConfig.DCMapBotCaps)
        dcMapOpen[mapId] = DCMapRoster::CanEnter(mapId, botGuid);

    // Do not teleport to maps disabled in config
    tlocs.erase(std::remove_if(tlocs.begin(), tlocs.end(),
                               [craterMapId, stayInCrater, craterOpen, &dcMapOpen](WorldPosition l)
                               {
                                   bool const isCrater = l.GetMapId() == craterMapId;
                                   if (isCrater ? !craterOpen : stayInCrater)
                                       return true;

                                   auto const dcMap = dcMapOpen.find(l.GetMapId());
                                   if (dcMap != dcMapOpen.end() && !dcMap->second)
                                       return true;

                                   std::vector<uint32>::iterator i =
                                       find(sPlayerbotAIConfig.RandomBotMaps.begin(),
                                            sPlayerbotAIConfig.RandomBotMaps.end(), l.GetMapId());
                                   return i == sPlayerbotAIConfig.RandomBotMaps.end();
                               }),
                tlocs.end());
    if (tlocs.empty())
    {
        LOG_DEBUG("playerbots", "Cannot teleport bot {} - all locations removed by filter", bot->GetName().c_str());
        return false;
    }

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "RandomTeleportByLocations");

    bool const arrivalGuard = guardArrival && LevelTeleportGuard();
    std::shuffle(std::begin(tlocs), std::end(tlocs), RandomEngine::Instance());
    for (uint32 i = 0; i < tlocs.size(); i++)
    {
        WorldLocation loc = tlocs[i];

        float x = loc.GetPositionX();  // + (attemtps > 0 ? urand(0, sPlayerbotAIConfig.GrindDistance) -
                                       // sPlayerbotAIConfig.GrindDistance / 2 : 0);
        float y = loc.GetPositionY();  // + (attemtps > 0 ? urand(0, sPlayerbotAIConfig.GrindDistance) -
                                       // sPlayerbotAIConfig.GrindDistance / 2 : 0);
        float z = loc.GetPositionZ();

        Map* map = sMapMgr->FindMap(loc.GetMapId(), 0);
        if (!map)
            continue;

        TeleportSpot const spot = SpotOf(map, bot, x, y, z);
        AreaTableEntry const* zone = sAreaTableStore.LookupEntry(spot.zoneId);
        if (!zone)
            continue;

        AreaTableEntry const* area = sAreaTableStore.LookupEntry(spot.areaId);
        if (!area)
            continue;

        // Do not teleport to enemy zones if level is low
        if (zone->team == 4 && bot->GetTeamId() == TEAM_ALLIANCE)
            continue;

        if (zone->team == 2 && bot->GetTeamId() == TEAM_HORDE)
            continue;

        if (spot.inWater)
            continue;

        float ground = spot.ground;
        if (ground <= INVALID_HEIGHT)
            continue;

        z = 0.05f + ground;

        if (!botAI->StarterLevelDistanceCheck(bot, loc, true))
            continue;

        // A teleport for level or grinding: the departure is already unseen (150 yards, below) and so is the arrival:
        // a location with a real player within 150 yards of it is left for the next one, none left and the bot stays
        // where it is until its next teleport. Ported from SquidBots (Zyth45/mod-playerbots f4df9b4a, 1267285c).
        if (arrivalGuard && RealPlayerNear(loc.GetMapId(), x, y, z, TELEPORT_ARRIVAL_SEEN_RANGE))
            continue;

        LocaleConstant const& locale = sWorld->GetDefaultDbcLocale();
        LOG_DEBUG("playerbots",
                  "Random teleporting bot {} (level {}) to Map: {} ({}) Zone: {} ({}) Area: {} ({}) ZoneLevel: {} "
                  "AreaLevel: {} {},{},{} ({}/{} "
                  "locations)",
                  bot->GetName().c_str(), bot->GetLevel(), map->GetId(), map->GetMapName(), zone->ID,
                  zone->area_name[locale], area->ID, area->area_name[locale], zone->area_level, area->area_level, x, y,
                  z, i + 1, tlocs.size());

        if (hearth)
        {
            bot->SetHomebind(loc, zone->ID);
        }

        // Prevent blink to be detected by visible real players
        if (botAI->HasPlayerNearby(150.0f))
        {
            break;
        }

        // The filter above saw the rosters as they were then, and other map threads teleport bots
        // too. Take the slot now that the bot is really going, or hand it back when it leaves. The
        // continent slot is taken first so that a full continent never costs the bot its crater slot.
        bool const toCappedMap = DCMapRoster::IsCapped(loc.GetMapId());
        if (toCappedMap && !DCMapRoster::Claim(loc.GetMapId(), botGuid))
            continue;

        if (loc.GetMapId() == craterMapId)
        {
            if (!CraterRoster::Claim(botGuid))
                continue;
        }
        else
            CraterRoster::Release(botGuid);

        if (!toCappedMap)
            DCMapRoster::Release(botGuid);

        botAI->TeleportTo(WorldLocation(loc.GetMapId(), x, y, z, loc.GetOrientation()), true);
        if (pmo)
            pmo->finish();

        return true;
    }

    if (pmo)
        pmo->finish();

    // LOG_ERROR("playerbots", "Cannot teleport bot {} - no locations available ({} locations)", bot->GetName().c_str(),
    //           tlocs.size());

    return false;
}

void RandomPlayerbotMgr::PrepareAddclassCache()
{
    // Using accounts marked as type 2 (AddClass)
    int32 collected = 0;

    for (uint32 accountId : addClassTypeAccounts)
    {
        for (uint8 claz = CLASS_WARRIOR; claz <= CLASS_DRUID; claz++)
        {
            if (claz == 10)
                continue;

            QueryResult results = CharacterDatabase.Query(
                "SELECT guid, race FROM characters "
                "WHERE account = {} AND class = '{}' AND online = 0",
                accountId, claz);

            if (results)
            {
                do
                {
                    Field* fields = results->Fetch();
                    ObjectGuid guid = ObjectGuid(HighGuid::Player, fields[0].Get<uint32>());
                    uint32 race = fields[1].Get<uint32>();
                    bool isAlliance = race == 1 || race == 3 || race == 4 || race == 7 || race == 11;
                    addclassCache[GetTeamClassIdx(isAlliance, claz)].insert(guid);
                    collected++;
                } while (results->NextRow());
            }
        }
    }

    LOG_INFO("playerbots", ">> {} characters collected for addclass command from {} AddClass accounts.", collected, addClassTypeAccounts.size());
}

void RandomPlayerbotMgr::Init()
{
    if (sPlayerbotAIConfig.AddClassCommand)
        sRandomPlayerbotMgr.PrepareAddclassCache();

    if (sPlayerbotAIConfig.RandomBotJoinBG)
        sRandomPlayerbotMgr.LoadBattleMastersCache();

    PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_DEL_RANDOM_BOTS_BY_EVENT);
    stmt->SetData(0, std::string("add"));
    PlayerbotsDatabase.DirectExecute(stmt);
}

void RandomPlayerbotMgr::InitArenaTeams()
{
    if (sPlayerbotAIConfig.DeleteRandomBotArenaTeams)
    {
        RandomPlayerbotFactory::DeleteBotArenaTeams();
        return;
    }

    RandomPlayerbotFactory::LoadArenaTeamData();

    LOG_INFO("playerbots", "Bot arena teams: 2v2={}/{}, 3v3={}/{}, 5v5={}/{}",
             RandomPlayerbotFactory::GetBotArenaTeamCount(ARENA_TYPE_2v2), sPlayerbotAIConfig.RandomBotArenaTeam2v2Count,
             RandomPlayerbotFactory::GetBotArenaTeamCount(ARENA_TYPE_3v3), sPlayerbotAIConfig.RandomBotArenaTeam3v3Count,
             RandomPlayerbotFactory::GetBotArenaTeamCount(ARENA_TYPE_5v5), sPlayerbotAIConfig.RandomBotArenaTeam5v5Count);
}

bool RandomPlayerbotMgr::TeleportToWorldQuests(Player* bot)
{
    if (sPlayerbotAIConfig.RandomBotConcentrateInPlayerZone || StaysInCrater(bot))
        return false;

    for (auto const& [mapId, chance] : sPlayerbotAIConfig.DCWorldQuestVisits)
    {
        if (!roll_chance_i(chance))
            continue;

        std::vector<WorldLocation> scouts = DCWorldQuests::GetScouts(bot, mapId);
        if (!scouts.empty() && RandomTeleport(bot, scouts, /*hearth=*/false, /*guardArrival=*/true))
            return true;
    }

    return false;
}

void RandomPlayerbotMgr::RandomTeleportForLevel(Player* bot)
{
    if (bot->InBattleground())
        return;

    // One weighted roll across the three destination classes, so each config value is an exact
    // share of the roll (they are peers, not nested gates):
    //   quest giver   : ProbTeleToQuestGivers
    //   city/banker   : ProbTeleToBankers (level >= 10 only)
    //   innkeeper/hub : the remainder (1 - quest giver - banker); absorbs any branch that had
    //                   no destination (no valid giver, below level 10, empty city cache)
    //
    // A crater bot takes neither: it has no banker to visit and plays the crater's own questline, so it
    // must not be pulled off the map to find one.
    bool const staysInCrater = StaysInCrater(bot);
    uint32 roll = urand(0, 99);

    if (!staysInCrater && roll < sPlayerbotAIConfig.ProbTeleToQuestGivers * 100)
    {
        std::vector<WorldLocation> qlocs = sTravelMgr.GetValidQuestGiverLocations(bot);

        // Concentrated servers keep bots near players: only givers in a player zone count, and
        // otherwise the roll falls through to the hub path.
        if (!qlocs.empty() && sPlayerbotAIConfig.RandomBotConcentrateInPlayerZone)
        {
            std::vector<WorldLocation> playerZoneLocs = GetPlayerZoneTeleportLocations(qlocs, bot);
            qlocs = std::move(playerZoneLocs);
        }

        if (!qlocs.empty())
        {
            LOG_DEBUG("playerbots", "Random teleporting bot {} to a quest giver ({} candidates)",
                      bot->GetName().c_str(), qlocs.size());
            RandomTeleport(bot, qlocs, /*hearth=*/false, /*guardArrival=*/true);
            return;
        }
    }
    else if (!staysInCrater && bot->GetLevel() >= 10
             && roll < (sPlayerbotAIConfig.ProbTeleToQuestGivers + sPlayerbotAIConfig.ProbTeleToBankers) * 100)
    {
        std::vector<WorldLocation> locs = sTravelMgr.GetCityLocations(bot);
        if (!locs.empty())
        {
            // Outdoors around the bank, not inside it (BankArrival); the home is set there too
            for (WorldLocation& loc : locs)
                loc = BankArrival(loc);
            RandomTeleport(bot, locs, /*hearth=*/true, /*guardArrival=*/true);
            return;
        }
    }

    std::vector<WorldLocation> locs = sTravelMgr.GetTeleportLocations(bot);

    if (sPlayerbotAIConfig.RandomBotConcentrateInPlayerZone)
    {
        std::vector<WorldLocation> playerZoneLocs = GetPlayerZoneHubLocations(locs, bot);
        if (!playerZoneLocs.empty())
            locs = std::move(playerZoneLocs);
    }

    if (!locs.empty())
    {
        RandomTeleport(bot, locs, /*hearth=*/false, /*guardArrival=*/true);
        return;
    }
}

// Returns the subset of teleport locations that lie in a zone currently occupied by a real
// (non-GM) player, so random bots can be gathered where players actually are. Returns an empty
// vector when no player is online or none of the locations match, letting the caller fall back
// to the default world-wide behaviour.
std::vector<WorldLocation> RandomPlayerbotMgr::GetPlayerZoneTeleportLocations(std::vector<WorldLocation> const& locs,
                                                                              Player* bot)
{
    return FilterPlayerZoneTeleportLocations(locs, bot, GetPlayerZones());
}

// Same filter for the bot's level hubs, falling back to the hubs of nearby levels.
std::vector<WorldLocation> RandomPlayerbotMgr::GetPlayerZoneHubLocations(std::vector<WorldLocation> const& hubs,
                                                                         Player* bot)
{
    std::set<std::pair<uint32, uint32>> const playerMapZones = GetPlayerZones();
    std::vector<WorldLocation> filtered = FilterPlayerZoneTeleportLocations(hubs, bot, playerMapZones);

    // Hubs are indexed only for their zone's level range; the legacy cache already includes the margin.
    if (!filtered.empty() || playerMapZones.empty() || !sPlayerbotAIConfig.EnableNewRpgStrategy)
        return filtered;

    uint32 botLevel = bot->GetLevel();
    uint32 maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
    uint32 higher = sPlayerbotAIConfig.RandomBotTeleHigherLevel;
    uint32 lower = sPlayerbotAIConfig.RandomBotTeleLowerLevel;
    uint32 maxOffset = std::min(std::max(higher, lower), maxLevel);
    for (uint32 offset = 1; offset <= maxOffset; ++offset)
    {
        if (offset <= higher && botLevel > offset)
            filtered = FilterPlayerZoneTeleportLocations(sTravelMgr.GetTeleportLocations(bot, botLevel - offset), bot,
                                                         playerMapZones);

        if (filtered.empty() && offset <= lower && botLevel + offset <= maxLevel)
            filtered = FilterPlayerZoneTeleportLocations(sTravelMgr.GetTeleportLocations(bot, botLevel + offset), bot,
                                                         playerMapZones);

        if (!filtered.empty())
            break;
    }

    return filtered;
}

std::set<std::pair<uint32, uint32>> RandomPlayerbotMgr::GetPlayerZones()
{
    std::lock_guard<std::mutex> lock(_playerZonesLock);
    return _playerZones;
}

std::vector<WorldLocation> RandomPlayerbotMgr::FilterPlayerZoneTeleportLocations(
    std::vector<WorldLocation> const& locs, Player* bot, std::set<std::pair<uint32, uint32>> const& playerMapZones)
{
    std::vector<WorldLocation> filtered;
    if (playerMapZones.empty())
        return filtered;

    std::set<uint32> playerMaps;
    for (auto const& mapZone : playerMapZones)
        playerMaps.insert(mapZone.first);

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    for (WorldLocation const& loc : locs)
    {
        if (playerMaps.find(loc.GetMapId()) == playerMaps.end())
            continue;

        uint32 zoneId = sMapMgr->GetZoneId(PHASEMASK_NORMAL, loc);
        if (playerMapZones.find(std::make_pair(loc.GetMapId(), zoneId)) == playerMapZones.end())
            continue;

        // Skip enemy-faction zones, matching the check in RandomTeleport. This has to be done here:
        // the caller only falls back to normal teleporting when the filtered set is empty, so keeping
        // a hostile location would let the downstream team check drain the set and strand the bot.
        if (AreaTableEntry const* zone = sAreaTableStore.LookupEntry(zoneId))
        {
            if (zone->team == 4 && bot->GetTeamId() == TEAM_ALLIANCE)
                continue;

            if (zone->team == 2 && bot->GetTeamId() == TEAM_HORDE)
                continue;
        }

        if (std::find(sPlayerbotAIConfig.RandomBotMaps.begin(), sPlayerbotAIConfig.RandomBotMaps.end(),
                      loc.GetMapId()) == sPlayerbotAIConfig.RandomBotMaps.end())
            continue;

        if (botAI && !botAI->StarterLevelDistanceCheck(bot, loc, true))
            continue;

        filtered.push_back(loc);
    }

    return filtered;
}

// World thread only.
void RandomPlayerbotMgr::UpdatePlayerZones()
{
    std::set<std::pair<uint32, uint32>> playerMapZones;

    for (Player* player : players)
    {
        if (!player || !player->IsInWorld() || player->IsGameMaster())
            continue;

        if (!IsRealPlayer(player) && !IsSelfBot(player))
            continue;

        Map* map = player->GetMap();
        if (!map)
            continue;

        // WorldLocation has no instance id.
        if (map->Instanceable())
            continue;

        uint32 zoneId =
            map->GetZoneId(PHASEMASK_NORMAL, player->GetPositionX(), player->GetPositionY(), player->GetPositionZ());
        playerMapZones.insert(std::make_pair(map->GetId(), zoneId));
    }

    std::lock_guard<std::mutex> lock(_playerZonesLock);
    _playerZones = std::move(playerMapZones);
}

// World thread only. Map threads must not walk `players` (it changes at every login and logout), so the arrival check
// of a level up reads this copy, at most 2 seconds old: 150 yards are far more than a player moves in that time.
void RandomPlayerbotMgr::UpdatePlayerSpots()
{
    constexpr uint32 PLAYER_SPOTS_INTERVAL_MS = 2000;
    if (GetMSTimeDiffToNow(_playerSpotsAt) < PLAYER_SPOTS_INTERVAL_MS)
        return;

    _playerSpotsAt = getMSTime();

    std::vector<PlayerSpot> spots;
    for (Player* player : players)
    {
        // A GM in invisible mode does not count; every other player does.
        if (!player || !player->IsInWorld() || (player->IsGameMaster() && !player->isGMVisible()))
            continue;

        if (!IsRealPlayer(player) && !IsSelfBot(player))
            continue;

        Map* map = player->GetMap();
        // A teleport destination is a spot of the open world (WorldLocation has no instance id).
        if (!map || map->Instanceable())
            continue;

        spots.push_back({map->GetId(), player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()});
    }

    std::lock_guard<std::mutex> lock(_playerSpotsLock);
    _playerSpots = std::move(spots);
}

bool RandomPlayerbotMgr::RealPlayerNear(uint32 mapId, float x, float y, float z, float range)
{
    float const rangeSq = range * range;
    std::lock_guard<std::mutex> lock(_playerSpotsLock);
    for (PlayerSpot const& spot : _playerSpots)
    {
        if (spot.mapId != mapId)
            continue;

        float const dx = spot.x - x;
        float const dy = spot.y - y;
        float const dz = spot.z - z;
        if (dx * dx + dy * dy + dz * dz <= rangeSq)
            return true;
    }

    return false;
}

void RandomPlayerbotMgr::RandomTeleportGrindForLevel(Player* bot)
{
    if (bot->InBattleground())
        return;

    std::vector<WorldLocation> locs = sTravelMgr.GetTeleportLocations(bot);
    LOG_DEBUG("playerbots", "Random teleporting bot {} for level {} ({} locations available)", bot->GetName().c_str(),
              bot->GetLevel(), locs.size());

    RandomTeleport(bot, locs, /*hearth=*/false, /*guardArrival=*/true);
}

void RandomPlayerbotMgr::RandomTeleport(Player* bot)
{
    if (bot->InBattleground())
        return;

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "RandomTeleport");
    std::vector<WorldLocation> locs;

    std::list<Unit*> targets;
    float range = sPlayerbotAIConfig.RandomBotTeleportDistance;
    Acore::AnyUnitInObjectRangeCheck u_check(bot, range);
    Acore::UnitListSearcher<Acore::AnyUnitInObjectRangeCheck> searcher(bot, targets, u_check);
    Cell::VisitObjects(bot, searcher, range);

    if (!targets.empty())
    {
        for (Unit* unit : targets)
        {
            bot->UpdatePosition(*unit);
            FleeManager manager(bot, sPlayerbotAIConfig.SightDistance, 0, true);
            float rx, ry, rz;
            if (manager.CalculateDestination(&rx, &ry, &rz))
            {
                WorldLocation loc(bot->GetMapId(), rx, ry, rz);
                locs.push_back(loc);
            }
        }
    }
    else
    {
        RandomTeleportForLevel(bot);
    }

    if (pmo)
        pmo->finish();

    Refresh(bot);
}

void RandomPlayerbotMgr::Randomize(Player* bot)
{
    if (bot->InBattleground())
        return;

    if (bot->GetLevel() < 3 || (bot->GetLevel() < 56 && bot->getClass() == CLASS_DEATH_KNIGHT))
    {
        RandomizeFirst(bot);
    }
    else if (bot->GetLevel() < sPlayerbotAIConfig.RandomBotMaxLevel || !sPlayerbotAIConfig.DowngradeMaxLevelBot)
    {
        uint8 level = bot->GetLevel();
        PlayerbotFactory factory(bot, level);
        factory.Randomize(true);
        // IncreaseLevel(bot);
    }
    else
    {
        RandomizeFirst(bot);
    }
}

void RandomPlayerbotMgr::IncreaseLevel(Player* bot)
{
    uint32 maxLevel = sPlayerbotAIConfig.RandomBotMaxLevel;
    if (maxLevel > sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL))
        maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "IncreaseLevel");
    uint32 lastLevel = GetValue(bot, "level");
    uint32 level = bot->GetLevel() + 1;
    if (level > maxLevel)
    {
        level = maxLevel;
    }
    if (lastLevel != level)
    {
        PlayerbotFactory factory(bot, level);
        factory.Randomize(true);
    }

    if (pmo)
        pmo->finish();
}

void RandomPlayerbotMgr::RandomizeFirst(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return;

    uint32 maxLevel = sPlayerbotAIConfig.RandomBotMaxLevel;
    if (maxLevel > sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL))
        maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);

    // if lvl sync is enabled, max level is limited by online players lvl
    if (sPlayerbotAIConfig.SyncLevelWithPlayers)
        maxLevel = std::max(sPlayerbotAIConfig.RandomBotMinLevel,
                            std::min(playersLevel, sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL)));

    uint32 minLevel = sPlayerbotAIConfig.RandomBotMinLevel;
    uint32 const dkFloor = DeathKnightLevelFloor(bot);
    if (bot->getClass() == CLASS_DEATH_KNIGHT)
    {
        maxLevel = std::max(maxLevel, dkFloor);
        minLevel = std::max(minLevel, dkFloor);
    }

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "RandomizeFirst");

    uint32 level;

    if (sPlayerbotAIConfig.DowngradeMaxLevelBot && bot->GetLevel() >= sPlayerbotAIConfig.RandomBotMaxLevel)
    {
        if (bot->getClass() == CLASS_DEATH_KNIGHT)
        {
            level = dkFloor;
        }
        else
            level = sPlayerbotAIConfig.RandomBotMinLevel;
    }
    else
    {
        // Roll for the top or the bottom of the level range, otherwise land anywhere in between.
        float maxLevelChance = sPlayerbotAIConfig.RandomBotMaxLevelChance;
        float minLevelChance = sPlayerbotAIConfig.RandomBotMinLevelChance;
        uint32 roll = urand(1, 100);

        if (roll <= 100 * maxLevelChance)
            level = maxLevel;
        else if (roll <= 100 * (maxLevelChance + minLevelChance))
            level = minLevel;
        else
            level = urand(minLevel, maxLevel);
    }

    if (sPlayerbotAIConfig.DisableRandomLevels)
    {
        level = bot->getClass() == CLASS_DEATH_KNIGHT
                    ? std::max(sPlayerbotAIConfig.RandomBotStartingLevel, dkFloor)
                    : sPlayerbotAIConfig.RandomBotStartingLevel;
    }

    SetValue(bot, "level", level);
    PlayerbotFactory factory(bot, level);
    factory.Randomize(false);

    uint32 randomTime =
        urand(sPlayerbotAIConfig.MinRandomBotRandomizeTime, sPlayerbotAIConfig.MaxRandomBotRandomizeTime);

    PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_UPD_RANDOM_BOTS);
    stmt->SetData(0, randomTime);
    stmt->SetData(1, "bot_delete");
    stmt->SetData(2, bot->GetGUID().GetCounter());
    PlayerbotsDatabase.Execute(stmt);

    // teleport to a random inn for bot level
    botAI->Reset(true);

    if (bot->GetGroup())
        botAI->LeaveOrDisbandGroup();

    if (pmo)
        pmo->finish();

    RandomTeleportForLevel(bot);
}

void RandomPlayerbotMgr::RandomizeMin(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return;

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "RandomizeMin");
    uint32 level = sPlayerbotAIConfig.RandomBotMinLevel;
    if (bot->getClass() == CLASS_DEATH_KNIGHT)
        level = std::max(level, DeathKnightLevelFloor(bot));

    SetValue(bot, "level", level);
    PlayerbotFactory factory(bot, level);
    factory.Randomize(false);

    uint32 randomTime =
        urand(sPlayerbotAIConfig.MinRandomBotRandomizeTime, sPlayerbotAIConfig.MaxRandomBotRandomizeTime);

    PlayerbotsDatabasePreparedStatement* stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_UPD_RANDOM_BOTS);
    stmt->SetData(0, randomTime);
    stmt->SetData(1, "bot_delete");
    stmt->SetData(2, bot->GetGUID().GetCounter());
    PlayerbotsDatabase.Execute(stmt);

    // teleport to a random inn for bot level
    botAI->Reset(true);

    if (bot->GetGroup())
        botAI->LeaveOrDisbandGroup();

    if (pmo)
        pmo->finish();
}

void RandomPlayerbotMgr::Clear(Player* bot)
{
    PlayerbotFactory factory(bot, bot->GetLevel());
    factory.ClearEverything();
}

uint32 RandomPlayerbotMgr::GetZoneLevel(uint16 mapId, float teleX, float teleY, float /*teleZ*/)
{
    uint32 maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);

    uint32 level = 0;
    QueryResult results = WorldDatabase.Query(
        "SELECT AVG(t.minlevel) minlevel, AVG(t.maxlevel) maxlevel FROM creature c "
        "INNER JOIN creature_template t ON c.id = t.entry WHERE map = {} AND minlevel > 1 AND ABS(position_x - {}) < "
        "{} AND ABS(position_y - {}) < {}",
        mapId, teleX, sPlayerbotAIConfig.RandomBotTeleportDistance / 2, teleY,
        sPlayerbotAIConfig.RandomBotTeleportDistance / 2);

    if (results)
    {
        Field* fields = results->Fetch();
        uint8 minLevel = fields[0].Get<uint8>();
        uint8 maxLevel = fields[1].Get<uint8>();
        level = urand(minLevel, maxLevel);
        if (level > maxLevel)
            level = maxLevel;
    }
    else
    {
        level = urand(1, maxLevel);
    }

    return level;
}

void RandomPlayerbotMgr::Refresh(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return;

    if (bot->isDead())
    {
        bot->ResurrectPlayer(1.0f);
        bot->SpawnCorpseBones();
        botAI->ResetStrategies(false);
    }

    // if (sPlayerbotAIConfig.DisableRandomLevels)
    //     return;

    if (bot->InBattleground())
        return;

    LOG_DEBUG("playerbots", "Refreshing bot {} <{}>", bot->GetGUID().ToString().c_str(), bot->GetName().c_str());

    PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_RNDBOT, "Refresh");

    botAI->Reset();

    bot->DurabilityRepairAll(false, 1.0f, false);
    bot->SetFullHealth();
    bot->SetPvP(sWorld->IsPvPRealm());
    PlayerbotFactory factory(bot, bot->GetLevel());
    factory.Refresh();

    if (bot->GetMaxPower(POWER_MANA) > 0)
        bot->SetPower(POWER_MANA, bot->GetMaxPower(POWER_MANA));

    if (bot->GetMaxPower(POWER_ENERGY) > 0)
        bot->SetPower(POWER_ENERGY, bot->GetMaxPower(POWER_ENERGY));

    uint32 money = bot->GetMoney();
    bot->SetMoney(money + 500 * sqrt(urand(1, bot->GetLevel() * 5)));

    if (bot->GetGroup())
        botAI->LeaveOrDisbandGroup();

    if (pmo)
        pmo->finish();
}

bool RandomPlayerbotMgr::IsRandomBot(Player* bot)
{
    if (bot && GET_PLAYERBOT_AI(bot))
    {
        if (IsSelfBot(bot))
            return false;
    }
    if (bot)
    {
        return IsRandomBot(bot->GetGUID().GetCounter());
    }

    return false;
}

bool RandomPlayerbotMgr::IsRandomBot(ObjectGuid::LowType bot)
{
    // The set lookup first: it is the cheapest test and rejects most callers. Ported from SquidBots
    // (Zyth45/mod-playerbots ba909c7b).
    if (!currentBots.contains(bot))
        return false;

    ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(bot);
    return sPlayerbotAIConfig.IsInRandomAccountList(sCharacterCache->GetCharacterAccountIdByGuid(guid));
}

bool RandomPlayerbotMgr::IsAddclassBot(Player* bot)
{
    if (bot && GET_PLAYERBOT_AI(bot))
    {
        if (IsSelfBot(bot))
            return false;
    }
    if (bot)
    {
        return IsAddclassBot(bot->GetGUID().GetCounter());
    }

    return false;
}

bool RandomPlayerbotMgr::IsAddclassBot(ObjectGuid::LowType bot)
{
    ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(bot);

    // Check the cache with faction considerations
    for (uint8 claz = CLASS_WARRIOR; claz <= CLASS_DRUID; claz++)
    {
        if (claz == 10)
            continue;

        for (uint8 isAlliance = 0; isAlliance <= 1; isAlliance++)
        {
            if (addclassCache[GetTeamClassIdx(isAlliance, claz)].find(guid) !=
                addclassCache[GetTeamClassIdx(isAlliance, claz)].end())
            {
                return true;
            }
        }
    }

    // If not in cache, check the account type
    uint32 accountId = sCharacterCache->GetCharacterAccountIdByGuid(guid);
    if (accountId && IsAccountType(accountId, 2)) // Type 2 = AddClass
    {
        return true;
    }

    return false;
}

void RandomPlayerbotMgr::GetBots()
{
    if (!currentBots.empty())
        return;

    PlayerbotsDatabasePreparedStatement* stmt =
        PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_SEL_RANDOM_BOTS_BY_OWNER_AND_EVENT);
    stmt->SetData(0, 0);
    stmt->SetData(1, "add");
    uint32 maxAllowedBotCount = GetEventValue(0, "bot_count");
    if (PreparedQueryResult result = PlayerbotsDatabase.Query(stmt))
    {
        do
        {
            Field* fields = result->Fetch();
            uint32 bot = fields[0].Get<uint32>();
            if (GetEventValue(bot, "add"))
                currentBots.insert(bot);

            if (currentBots.size() >= maxAllowedBotCount)
                break;
        } while (result->NextRow());
    }
}

std::vector<uint32> RandomPlayerbotMgr::GetBgBots(uint32 bracket)
{
    // if (!currentBgBots.empty()) return currentBgBots;

    std::vector<uint32> BgBots;

    PlayerbotsDatabasePreparedStatement* stmt =
        PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_SEL_RANDOM_BOTS_BY_EVENT_AND_VALUE);
    stmt->SetData(0, "bg");
    stmt->SetData(1, bracket);
    if (PreparedQueryResult result = PlayerbotsDatabase.Query(stmt))
    {
        do
        {
            Field* fields = result->Fetch();
            uint32 bot = fields[0].Get<uint32>();
            BgBots.push_back(bot);
        } while (result->NextRow());
    }

    return BgBots;
}

// Loads a bot's stored events the first time they are needed.
//
// Bot AI reads this cache from the map update threads - several at once (IsSpecPvp from
// ItemUsageValue and TrainerAction, PlayerbotFactory from the maintenance actions) - while it was an
// unguarded unordered_map. Concurrent inserts rehash it under a reader, which can loop forever or
// crash, and the first read of every bot happens right after startup. The query runs without the
// lock so a slow database round trip does not stall the other map threads; a result that lost the
// race to another loader or to SetEventValue is dropped.
void RandomPlayerbotMgr::LoadEventCache(uint32 bot)
{
    {
        std::lock_guard<std::mutex> lock(_eventCacheMutex);
        auto const itr = eventCache.find(bot);
        if (itr != eventCache.end() && itr->second.loaded)
            return;
    }

    std::unordered_map<std::string, CachedEvent> events;

    PlayerbotsDatabasePreparedStatement* stmt =
        PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_SEL_RANDOM_BOTS_BY_OWNER_AND_BOT);
    stmt->SetData(0, 0);
    stmt->SetData(1, bot);

    if (PreparedQueryResult result = PlayerbotsDatabase.Query(stmt))
    {
        do
        {
            Field* fields = result->Fetch();

            CachedEvent e;
            e.value = fields[1].Get<uint32>();
            e.lastChangeTime = fields[2].Get<uint32>();
            e.validIn = fields[3].Get<uint32>();
            e.data = fields[4].Get<std::string>();

            events.emplace(fields[0].Get<std::string>(), std::move(e));
        } while (result->NextRow());
    }

    std::lock_guard<std::mutex> lock(_eventCacheMutex);
    BotEventCache& cache = eventCache[bot];
    if (cache.loaded)
        return;

    cache.events = std::move(events);
    cache.loaded = true;
}

CachedEvent* RandomPlayerbotMgr::FindEvent(uint32 bot, std::string const& event)
{
    auto const cacheItr = eventCache.find(bot);
    if (cacheItr == eventCache.end())
        return nullptr;

    BotEventCache& cache = cacheItr->second;

    auto it = cache.events.find(event);
    if (it == cache.events.end())
        return nullptr;

    CachedEvent& e = it->second;

    // remove expired events
    if (e.validIn && (NowSeconds() - e.lastChangeTime) >= e.validIn && event != "specNo" && event != "specLink")
    {
        cache.events.erase(it);
        return nullptr;
    }

    return &e;
}

bool RandomPlayerbotMgr::IsSpecPvp(uint32 bot, uint8 cls)
{
    uint32 stored = GetValue(bot, "specNo");
    if (!stored)
        return false;
    uint32 specIndex = stored - 1;
    std::string const& name = sPlayerbotAIConfig.PremadeSpecName[cls][specIndex];
    return !name.empty() && name.find("pvp") != std::string::npos;
}

uint32 RandomPlayerbotMgr::GetEventValue(uint32 bot, std::string const& event)
{
    LoadEventCache(bot);

    std::lock_guard<std::mutex> lock(_eventCacheMutex);
    if (CachedEvent* e = FindEvent(bot, event))
        return e->value;

    return 0;
}

std::string RandomPlayerbotMgr::GetEventData(uint32 bot, std::string const& event)
{
    LoadEventCache(bot);

    std::lock_guard<std::mutex> lock(_eventCacheMutex);
    if (CachedEvent* e = FindEvent(bot, event))
        return e->data;

    return "";
}

uint32 RandomPlayerbotMgr::SetEventValue(uint32 bot, std::string const& event, uint32 value, uint32 validIn,
                                         std::string const& data)
{
    // Load before writing: marking a never-read bot as loaded would hide its other stored events.
    LoadEventCache(bot);

    PlayerbotsDatabaseTransaction trans = PlayerbotsDatabase.BeginTransaction();

    PlayerbotsDatabasePreparedStatement* stmt =
        PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_DEL_RANDOM_BOTS_BY_OWNER_AND_EVENT);
    stmt->SetData(0, 0);
    stmt->SetData(1, bot);
    stmt->SetData(2, event.c_str());
    trans->Append(stmt);

    if (value)
    {
        stmt = PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_INS_RANDOM_BOTS);
        stmt->SetData(0, 0);
        stmt->SetData(1, bot);
        stmt->SetData(2, NowSeconds());
        stmt->SetData(3, validIn);
        stmt->SetData(4, event.c_str());
        stmt->SetData(5, value);

        if (!data.empty())
            stmt->SetData(6, data.c_str());
        else
            stmt->SetData(6);  // NULL

        trans->Append(stmt);
    }

    // Update in-memory cache
    std::lock_guard<std::mutex> lock(_eventCacheMutex);

    // Committed under the cache lock, so the pool queues the writes in the order the cache applied
    // them. That ordering holds while PlayerbotsDatabase.WorkerThreads is 1; with several async
    // connections the commits can overtake each other.
    PlayerbotsDatabase.CommitTransaction(trans);

    BotEventCache& cache = eventCache[bot];
    cache.loaded = true;

    if (!value)
    {
        cache.events.erase(event);
        return 0;
    }

    CachedEvent& e = cache.events[event];  // create-on-write is OK here
    e.value = value;
    e.lastChangeTime = NowSeconds();
    e.validIn = validIn;
    e.data = data;

    return value;
}

uint32 RandomPlayerbotMgr::GetValue(uint32 bot, std::string const& type) { return GetEventValue(bot, type); }

uint32 RandomPlayerbotMgr::GetValue(Player* bot, std::string const& type)
{
    return GetValue(bot->GetGUID().GetCounter(), type);
}

std::string RandomPlayerbotMgr::GetData(uint32 bot, std::string const& type) { return GetEventData(bot, type); }

void RandomPlayerbotMgr::SetValue(uint32 bot, std::string const& type, uint32 value, std::string const& data)
{
    SetEventValue(bot, type, value, DAY, data);
}

void RandomPlayerbotMgr::SetValue(Player* bot, std::string const& type, uint32 value, std::string const& data)
{
    SetValue(bot->GetGUID().GetCounter(), type, value, data);
}

bool RandomPlayerbotMgr::HandlePlayerbotConsoleCommand(ChatHandler* /*handler*/, char const* args)
{
    if (!sPlayerbotAIConfig.Enabled)
    {
        LOG_ERROR("playerbots", "Playerbots system is currently disabled!");
        return false;
    }

    if (!args || !*args)
    {
        LOG_ERROR("playerbots", "Usage: rndbot stats/queststats/questdump/update/reset/init/refresh/add/remove");
        return false;
    }

    std::string const cmd = args;

    if (cmd == "reset")
    {
        PlayerbotsDatabase.Execute(PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_DEL_RANDOM_BOTS));
        {
            std::lock_guard<std::mutex> lock(sRandomPlayerbotMgr._eventCacheMutex);
            sRandomPlayerbotMgr.eventCache.clear();
        }
        LOG_INFO("playerbots", "Random bots were reset for all players. Please restart the Server.");
        return true;
    }

    if (cmd == "stats")
    {
        sRandomPlayerbotMgr.PrintStats();
        // activatePrintStatsThread();
        return true;
    }

    if (cmd == "queststats")
    {
        sRandomPlayerbotMgr.PrintQuestStats();
        return true;
    }

    if (cmd == "questdump")
    {
        sRandomPlayerbotMgr.ExportQuestStatsToJson();
        return true;
    }

    if (cmd == "reload")
    {
        sPlayerbotAIConfig.Initialize();
        return true;
    }

    if (cmd == "update")
    {
        sRandomPlayerbotMgr.UpdateAIInternal(0);
        return true;
    }

    std::map<std::string, ConsoleCommandHandler> handlers;
    // handlers["initmin"] = &RandomPlayerbotMgr::RandomizeMin;
    handlers["init"] = &RandomPlayerbotMgr::RandomizeFirst;
    handlers["clear"] = &RandomPlayerbotMgr::Clear;
    handlers["levelup"] = handlers["level"] = &RandomPlayerbotMgr::IncreaseLevel;
    handlers["refresh"] = &RandomPlayerbotMgr::Refresh;
    handlers["teleport"] = &RandomPlayerbotMgr::RandomTeleportForLevel;
    // handlers["rpg"] = &RandomPlayerbotMgr::RandomTeleportForRpg;
    handlers["revive"] = &RandomPlayerbotMgr::Revive;
    handlers["grind"] = &RandomPlayerbotMgr::RandomTeleport;
    handlers["change_strategy"] = &RandomPlayerbotMgr::ChangeStrategy;

    for (std::map<std::string, ConsoleCommandHandler>::iterator j = handlers.begin(); j != handlers.end(); ++j)
    {
        std::string const prefix = j->first;
        if (cmd.find(prefix) != 0)
            continue;

        std::string const name = cmd.size() > prefix.size() + 1 ? cmd.substr(1 + prefix.size()) : "%";

        std::vector<uint32> botIds;
        for (std::vector<uint32>::iterator i = sPlayerbotAIConfig.RandomBotAccounts.begin();
             i != sPlayerbotAIConfig.RandomBotAccounts.end(); ++i)
        {
            uint32 account = *i;
            if (QueryResult results = CharacterDatabase.Query(
                    "SELECT guid FROM characters WHERE account = {} AND name like '{}'", account, name.c_str()))
            {
                do
                {
                    Field* fields = results->Fetch();

                    uint32 botId = fields[0].Get<uint32>();
                    ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(botId);
                    if (!sRandomPlayerbotMgr.IsRandomBot(guid.GetCounter()))
                    {
                        continue;
                    }
                    Player* bot = ObjectAccessor::FindPlayer(guid);
                    if (!bot)
                        continue;

                    botIds.push_back(botId);
                } while (results->NextRow());
            }
        }

        if (botIds.empty())
        {
            LOG_INFO("playerbots", "Nothing to do");
            return false;
        }

        uint32 processed = 0;
        for (std::vector<uint32>::iterator i = botIds.begin(); i != botIds.end(); ++i)
        {
            ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(*i);
            Player* bot = ObjectAccessor::FindPlayer(guid);
            if (!bot)
                continue;

            LOG_INFO("playerbots", "[{}/{}] Processing command {} for bot {}", processed++, botIds.size(), cmd.c_str(),
                     bot->GetName().c_str());

            ConsoleCommandHandler handler = j->second;
            (sRandomPlayerbotMgr.*handler)(bot);
        }

        return true;
    }

    // std::vector<std::string> messages = sRandomPlayerbotMgr.HandlePlayerbotCommand(args);
    // for (std::vector<std::string>::iterator i = messages.begin(); i != messages.end(); ++i)
    // {
    //     LOG_INFO("playerbots", "{}", i->c_str());
    // }
    return true;
}

void RandomPlayerbotMgr::HandleCommand(uint32 type, std::string const text, Player* fromPlayer, std::string channelName)
{
    for (PlayerBotMap::const_iterator it = GetPlayerBotsBegin(); it != GetPlayerBotsEnd(); ++it)
    {
        Player* const bot = it->second;
        if (!bot)
            continue;

        if (!channelName.empty())
        {
            if (ChannelMgr* cMgr = ChannelMgr::forTeam(bot->GetTeamId()))
            {
                Channel* chn = cMgr->GetChannel(channelName, bot);
                if (!chn)
                    continue;
            }
        }

        if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
            botAI->HandleCommand(type, text, fromPlayer);
    }
}

void RandomPlayerbotMgr::OnPlayerLogout(Player* player)
{
    DisablePlayerBot(player->GetGUID());

    for (PlayerBotMap::const_iterator it = GetPlayerBotsBegin(); it != GetPlayerBotsEnd(); ++it)
    {
        Player* const bot = it->second;
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (botAI && player == botAI->GetMaster())
        {
            botAI->SetMaster(nullptr);
            if (!bot->InBattleground())
            {
                botAI->ResetStrategies();
            }
        }
    }

    std::vector<Player*>::iterator i = std::find(players.begin(), players.end(), player);
    if (i != players.end())
        players.erase(i);
}

// Ported from SquidBots (Zyth45/mod-playerbots 648c3463, 40b5152c, fa8d4e75).
bool RandomPlayerbotMgr::IsOrphanGroup(Group const* group, bool* left)
{
    if (left)
        *left = false;
    if (!group || group->isBGGroup() || group->isBFGroup() || group->isLFGGroup())
        return false;

    bool characterOffline = false;
    bool masterGone = false;
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        // A bot dungeon run (DCMythicBots) hands its bots back itself.
        if (DCBotMythicRun::IsManaged(slot.guid))
            return false;

        // FindConnectedPlayer also finds a player in a battleground (another group) or on a loading screen.
        if (Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid))
        {
            // A player, a selfbot, or an alt or addclass bot, which is only online with its owner: never orphaned.
            PlayerbotAI* memberAI = GET_PLAYERBOT_AI(member);
            if (!memberAI || !IsRandomBot(member))
                return false;

            // The player who formed the group left it (/leave): the core keeps his bots together, all random bots,
            // and they stood still, still following him.
            Player* master = memberAI->GetMaster();
            if (master && !GET_PLAYERBOT_AI(master) && master->GetGroup() != group &&
                master->GetOriginalGroup() != group)
                masterGone = true;
        }
        else if (!sPlayerbotAIConfig.IsInRandomAccountList(sCharacterCache->GetCharacterAccountIdByGuid(slot.guid)))
            characterOffline = true;  // a player's character, offline: the core keeps him in his raid
    }

    // A real player was seen in this group and none is left (a /leave and then a logout clears the bots' master, so
    // masterGone no longer tells it). The random bots' own leveling parties never held a player and are never touched.
    bool bornAroundPlayer = false;
    {
        std::lock_guard<std::mutex> lock(_playerGroupsLock);
        bornAroundPlayer = _playerGroups.count(group->GetGUID().GetCounter()) > 0;
    }

    bool const orphan = characterOffline || masterGone || bornAroundPlayer;
    if (left)
        *left = orphan && !characterOffline;  // the player left it and does not come back to it
    return orphan;
}

bool RandomPlayerbotMgr::GroupHasRealPlayer(Group const* group)
{
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (Player* member = ObjectAccessor::FindConnectedPlayer(slot.guid))
            if (IsRealPlayer(member) || IsSelfBot(member))
                return true;
    return false;
}

// The core keeps a player who logs out in his raid, and the bots he left there had no master and stood still until he
// came back. One look per group, never per bot, so that the whole group goes at once.
void RandomPlayerbotMgr::ReleaseOrphanGroups()
{
    uint32 const delay = sPlayerbotAIConfig.DCOrphanGroupReleaseDelay;
    if (!delay)
    {
        _orphanGroups.clear();
        std::lock_guard<std::mutex> lock(_playerGroupsLock);
        _playerGroups.clear();
        return;
    }

    time_t const now = time(nullptr);
    if (now < _orphanCheckAt)
        return;
    _orphanCheckAt = now + 10;

    // Groups of bots only, groups with a player connected and groups gone since the last pass drop out of the map.
    std::unordered_set<ObjectGuid::LowType> seen;
    std::unordered_map<ObjectGuid::LowType, time_t> orphans;
    std::vector<std::pair<Group*, time_t>> due;
    std::unordered_set<ObjectGuid::LowType> playerGroups;
    {
        std::lock_guard<std::mutex> lock(_playerGroupsLock);
        playerGroups = _playerGroups;
    }

    for (auto const& [guid, bot] : playerBots)
    {
        Group* group = bot ? bot->GetGroup() : nullptr;
        if (!group || !seen.insert(group->GetGUID().GetCounter()).second)
            continue;

        // The mark of a group formed around a real player (a raid, a party he invited bots into, or joined)
        if (!group->isBGGroup() && !group->isBFGroup() && GroupHasRealPlayer(group))
            playerGroups.insert(group->GetGUID().GetCounter());

        bool left = false;
        if (!IsOrphanGroup(group, &left) || sLFGMgr->GetState(group->GetGUID()) != lfg::LFG_STATE_NONE)
            continue;

        auto const known = _orphanGroups.find(group->GetGUID().GetCounter());
        time_t const since = known != _orphanGroups.end() ? known->second : now;
        orphans.emplace(group->GetGUID().GetCounter(), since);
        // A player who left his group does not come back to it: his bots go after 30 seconds at most.
        if (now - since >= time_t(left ? std::min<uint32>(delay, 30) : delay))
            due.emplace_back(group, since);
    }
    _orphanGroups.swap(orphans);

    // Marks of the groups gone since the last pass go too (a group id is not given again until a restart).
    for (auto it = playerGroups.begin(); it != playerGroups.end();)
        it = seen.count(*it) ? std::next(it) : playerGroups.erase(it);
    {
        std::lock_guard<std::mutex> lock(_playerGroupsLock);
        _playerGroups.swap(playerGroups);
    }

    for (auto const& [group, since] : due)
    {
        // A member in a battleground is linked here through its original group only; a bot on its way somewhere goes
        // on a later pass.
        ObjectGuid const groupGuid = group->GetGUID();
        std::vector<Player*> leaving;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (member && member->GetGroup() == group && IsRandomBot(member) && GetPlayerBot(member->GetGUID()) &&
                member->IsInWorld() && !member->IsBeingTeleported())
                leaving.push_back(member);
        }
        if (leaving.empty())
            continue;

        // A leave as on /leave; the last ones disband the group, so it is never touched after the first one.
        for (Player* member : leaving)
            if (Group* current = member->GetGroup(); current && current->GetGUID() == groupGuid)
                member->RemoveFromGroup(GROUP_REMOVEMETHOD_LEAVE);

        uint32 released = 0;
        for (Player* member : leaving)
        {
            if (member->GetGroup())
                continue;

            ++released;
            // Back to the life of a random bot, as UpdateAIGroupMaster does for a bot out of its group.
            if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(member))
            {
                botAI->SetMaster(nullptr);
                botAI->Reset(true);
                botAI->ResetStrategies();
            }
        }
        LOG_INFO("playerbots", "Released {} random bots of a group whose players are offline or gone for {}s",
                 released, uint32(now - since));
        break;  // one group per pass
    }
}

void RandomPlayerbotMgr::ReleaseItemValues(uint32 diff)
{
    // Each bot gets one visit in this time: with 5,000 bots and a 60 ms world tick, that is one bot per tick.
    static constexpr uint64 ITEM_VALUE_CYCLE_MS = 10 * MINUTE * IN_MILLISECONDS;

    if (playerBots.empty())
        return;

    _itemValueBudget += uint64(playerBots.size()) * diff;
    uint64 visits = _itemValueBudget / ITEM_VALUE_CYCLE_MS;
    if (!visits)
        return;

    _itemValueBudget -= visits * ITEM_VALUE_CYCLE_MS;
    visits = std::min<uint64>(visits, playerBots.size());  // after a long tick, do not visit a bot two times

    auto const start = std::chrono::steady_clock::now();
    for (; visits; --visits)
    {
        auto itr = playerBots.upper_bound(_itemValueCursor);
        if (itr == playerBots.end())
        {
            if (_itemValueCycleBots)
                LOG_INFO("playerbots", "Item values: released {} of {} bots in one cycle, {} ms on the world thread",
                         _itemValueCycleReleased, _itemValueCycleBots, _itemValueCycleUs / 1000);

            _itemValueCycleBots = 0;
            _itemValueCycleReleased = 0;
            _itemValueCycleUs = 0;
            itr = playerBots.begin();
        }

        _itemValueCursor = itr->first;
        ++_itemValueCycleBots;
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(itr->second);
        if (botAI && botAI->GetAiObjectContext())
            _itemValueCycleReleased += botAI->GetAiObjectContext()->ReleaseItemValues();
    }

    _itemValueCycleUs += std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
}

void RandomPlayerbotMgr::OnBotLoginInternal(Player* const bot)
{
    if (_isBotLogging)
    {
        LOG_INFO("playerbots", "{}/{} Bot {} logged in", playerBots.size(),
                 sRandomPlayerbotMgr.GetMaxAllowedBotCount(), bot->GetName().c_str());

        if (playerBots.size() == sRandomPlayerbotMgr.GetMaxAllowedBotCount())
        {
            _isBotLogging = false;
        }
    }

    // Run guild recovery/assignment at login to handle empty guild tables after restart.
    if (sPlayerbotAIConfig.RandomBotGuildCount > 0)
    {
        PlayerbotFactory factory(bot, bot->GetLevel());
        factory.InitGuild();
    }

    // DarkChaos: re-rolls before PlayerbotFactory::ReapplyTalents() saved bots with talents but without their
    // spells. Give the spells back, then the trainer ranks that build on them.
    PlayerbotFactory talentRepair(bot, bot->GetLevel());
    if (uint32 const restored = talentRepair.RestoreTalentSpells())
    {
        talentRepair.InitAvailableSpells();
        LOG_INFO("playerbots", "Bot {} (level {}): {} talent spell(s) were missing, learned again.", bot->GetName(),
            bot->GetLevel(), restored);
    }

    RandomPlayerbotFactory::AssignBotToArenaTeam(bot);

    if (sPlayerbotAIConfig.RandomBotFixedLevel)
    {
        bot->SetPlayerFlag(PLAYER_FLAGS_NO_XP_GAIN);
    }
    else
    {
        bot->RemovePlayerFlag(PLAYER_FLAGS_NO_XP_GAIN);
    }
}

void RandomPlayerbotMgr::OnPlayerLogin(Player* player)
{
    uint32 botsNearby = 0;

    for (PlayerBotMap::const_iterator it = GetPlayerBotsBegin(); it != GetPlayerBotsEnd(); ++it)
    {
        Player* const bot = it->second;
        if (player == bot /* || GET_PLAYERBOT_AI(player)*/)  // TEST
            continue;

        Cell playerCell(player->GetPositionX(), player->GetPositionY());
        Cell botCell(bot->GetPositionX(), bot->GetPositionY());

        // if (playerCell == botCell)
        // botsNearby++;

        Group* group = bot->GetGroup();
        if (!group)
            continue;

        for (GroupReference* gref = group->GetFirstMember(); gref; gref = gref->next())
        {
            Player* member = gref->GetSource();
            PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
            if (botAI && member == player && (!botAI->GetMaster() || GET_PLAYERBOT_AI(botAI->GetMaster())))
            {
                if (!bot->InBattleground())
                {
                    botAI->SetMaster(player);
                    botAI->ResetStrategies();
                    botAI->TellMaster(PlayerbotTextMgr::instance().GetBotTextOrDefault(
                        "hello", "Hello", {}));
                }

                break;
            }
        }
    }

    if (botsNearby > 100 && false)
    {
        WorldPosition botPos(player);

        // botPos.GetReachableRandomPointOnGround(player, sPlayerbotAIConfig.ReactDistance * 2, true);

        // player->TeleportTo(botPos);
        // player->Relocate(botPos.coord_x, botPos.coord_y, botPos.coord_z, botPos.orientation);

        if (!player->GetFactionTemplateEntry())
        {
            botPos.GetReachableRandomPointOnGround(player, sPlayerbotAIConfig.ReactDistance * 2, true);
        }
        else
        {
            std::vector<TravelDestination*> dests = TravelMgr::instance().getRpgTravelDestinations(player, true, true, 200000.0f);

            do
            {
                RpgTravelDestination* dest = (RpgTravelDestination*)dests[urand(0, dests.size() - 1)];
                CreatureTemplate const* cInfo = dest->GetCreatureTemplate();
                if (!cInfo)
                    continue;

                FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);
                ReputationRank reaction = Unit::GetFactionReactionTo(player->GetFactionTemplateEntry(), factionEntry);

                if (reaction > REP_NEUTRAL && dest->nearestPoint(&botPos)->GetMapId() == player->GetMapId())
                {
                    botPos = *dest->nearestPoint(&botPos);
                    break;
                }
            } while (true);
        }

        player->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
        player->TeleportTo(botPos);

        // player->Relocate(botPos.getX(), botPos.getY(), botPos.getZ(), botPos.getO());
    }

    if (IsRandomBot(player))
    {
        // ObjectGuid::LowType guid = player->GetGUID().GetCounter(); //not used, conditional could be rewritten for
        // simplicity. line marked for removal.
        player->SetPvP(sWorld->IsPvPRealm());
    }
    else
    {
        players.push_back(player);
        LOG_DEBUG("playerbots", "Including non-random bot player {} into random bot update", player->GetName().c_str());
    }
}

void RandomPlayerbotMgr::OnPlayerLoginError(uint32 bot)
{
    SetEventValue(bot, "add", 0, 0);
    currentBots.erase(bot);
}

Player* RandomPlayerbotMgr::GetRandomPlayer()
{
    if (players.empty())
        return nullptr;

    uint32 index = urand(0, players.size() - 1);
    return players[index];
}

void RandomPlayerbotMgr::PrintStats()
{
    printStatsTimer = time(nullptr);
    LOG_INFO("playerbots", "Random Bots Stats: {} online", playerBots.size());

    std::map<uint8, uint32> alliance, horde;
    for (uint32 i = 0; i < 10; ++i)
    {
        alliance[i] = 0;
        horde[i] = 0;
    }

    std::map<uint8, uint32> perRace;
    std::map<uint8, uint32> perClass;

    std::map<uint8, uint32> lvlPerRace;
    std::map<uint8, uint32> lvlPerClass;
    for (uint8 race = RACE_HUMAN; race < sRaceMgr->GetMaxRaces(); ++race)
    {
        perRace[race] = 0;
        lvlPerRace[race] = 0;
    }

    for (uint8 cls = CLASS_WARRIOR; cls < MAX_CLASSES; ++cls)
    {
        perClass[cls] = 0;
        lvlPerClass[cls] = 0;
    }

    uint32 dps = 0;
    uint32 heal = 0;
    uint32 tank = 0;
    uint32 active = 0;
/*    uint32 update = 0;
    uint32 randomize = 0;
    uint32 teleport = 0;
    uint32 changeStrategy = 0;*/
    uint32 dead = 0;
    uint32 combat = 0;
    // uint32 revive = 0; //not used, line marked for removal.
    uint32 inFlight = 0;
    uint32 moving = 0;
    uint32 mounted = 0;
    uint32 inBg = 0;
    uint32 rest = 0;
    uint32 engine_noncombat = 0;
    uint32 engine_combat = 0;
    uint32 engine_dead = 0;
    std::unordered_map<NewRpgStatus, int> rpgStatusCount;
    // static NewRpgStatistic rpgStasticTotal;
    std::unordered_map<uint32, int> zoneCount;
    DCPetMonitor::Report pets;
    uint8 maxBotLevel = 0;
    for (PlayerBotMap::iterator i = playerBots.begin(); i != playerBots.end(); ++i)
    {
        Player* bot = i->second;
        if (IsAlliance(bot->getRace()))
            ++alliance[bot->GetLevel()];
        else
            ++horde[bot->GetLevel()];
        maxBotLevel = std::max(maxBotLevel, bot->GetLevel());

        ++perRace[bot->getRace()];
        ++perClass[bot->getClass()];

        lvlPerClass[bot->getClass()] += bot->GetLevel();
        lvlPerRace[bot->getRace()] += bot->GetLevel();

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI)
        {
            LOG_ERROR("playerbots", "Player/Bot {} is registered in sRandomPlayerbotMgr playerBots and has no bot AI!", bot->GetName().c_str());
            continue;
        }

        if (botAI->IsActivityAllowedCached())
            ++active;
        /* TODO: Review statistics on rpg merge
        if (botAI->GetAiObjectContext()->GetValue<bool>("random bot update")->Get())
            ++update;

        uint32 botId = bot->GetGUID().GetCounter();
        if (!GetEventValue(botId, "randomize"))
            ++randomize;

        if (!GetEventValue(botId, "teleport"))
            ++teleport;

        if (!GetEventValue(botId, "change_strategy"))
            ++changeStrategy;
        */
        if (bot->isDead())
        {
            ++dead;
            // if (!GetEventValue(botId, "dead"))
            //++revive;
        }
        if (bot->IsInCombat())
            ++combat;

        pets.Add(bot);

        if (bot->isMoving())
            ++moving;

        if (bot->IsInFlight())
            ++inFlight;

        if (bot->IsMounted())
            ++mounted;

        if (bot->InBattleground() || bot->InArena())
            ++inBg;

        if (bot->HasFlag(PLAYER_FLAGS, PLAYER_FLAGS_RESTING))
            ++rest;

        if (botAI->GetState() == BOT_STATE_NON_COMBAT)
            ++engine_noncombat;

        else if (botAI->GetState() == BOT_STATE_COMBAT)
            ++engine_combat;

        else
            ++engine_dead;

        if (PlayerbotAI::IsHeal(bot, false))
            ++heal;

        else if (PlayerbotAI::IsTank(bot, false))
            ++tank;

        else
            ++dps;

        zoneCount[bot->GetZoneId()]++;

        if (sPlayerbotAIConfig.EnableNewRpgStrategy)
        {
            rpgStatusCount[botAI->rpgInfo.GetStatus()]++;
            rpgStasticTotal += botAI->rpgStatistic;
            botAI->rpgStatistic = NewRpgStatistic();
        }
    }

    LOG_INFO("playerbots", "Bots level:");
    // uint32 maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
    uint32_t currentAlliance = 0, currentHorde = 0;
    uint32_t step = std::max(1, static_cast<int>((maxBotLevel + 4) / 8));
    uint32_t from = 1;

    // uint32: with a bot of level 255 online a uint8 counter never gets past the last level
    for (uint32 i = 1; i <= maxBotLevel; ++i)
    {
        currentAlliance += alliance[i];
        currentHorde += horde[i];

        if (((i + 1) % step == 0) || i == maxBotLevel)
        {
            if (currentAlliance || currentHorde)
                LOG_INFO("playerbots", "    {}..{}: {} alliance, {} horde", from, i, currentAlliance, currentHorde);
            currentAlliance = 0;
            currentHorde = 0;
            from = i + 1;
        }
    }

    LOG_INFO("playerbots", "Bots race:");
    for (uint8 race = RACE_HUMAN; race < sRaceMgr->GetMaxRaces(); ++race)
    {
        if (perRace[race])
        {
            uint32 lvl = lvlPerRace[race] * 10 / perRace[race];
            float flvl = lvl / 10.0f;
            LOG_INFO("playerbots", "    {}: {}, avg lvl: {}", ChatHelper::FormatRace(race).c_str(), perRace[race],
                     flvl);
        }
    }

    LOG_INFO("playerbots", "Bots class:");
    for (uint8 cls = CLASS_WARRIOR; cls < MAX_CLASSES; ++cls)
    {
        if (perClass[cls])
        {
            uint32 lvl = lvlPerClass[cls] * 10 / perClass[cls];
            float flvl = lvl / 10.0f;
            LOG_INFO("playerbots", "    {}: {}, avg lvl: {}", ChatHelper::FormatClass(cls).c_str(), perClass[cls],
                     flvl);
        }
    }

    LOG_INFO("playerbots", "Bots role:");
    LOG_INFO("playerbots", "    tank: {}, heal: {}, dps: {}", tank, heal, dps);

    LOG_INFO("playerbots", "Bots status:");
    LOG_INFO("playerbots", "    Active: {}", active);
    LOG_INFO("playerbots", "    Moving: {}", moving);

    // LOG_INFO("playerbots", "Bots to:");
    // LOG_INFO("playerbots", "    update: {}", update);
    // LOG_INFO("playerbots", "    randomize: {}", randomize);
    // LOG_INFO("playerbots", "    teleport: {}", teleport);
    // LOG_INFO("playerbots", "    change_strategy: {}", changeStrategy);
    // LOG_INFO("playerbots", "    revive: {}", revive);

    LOG_INFO("playerbots", "    In flight: {}", inFlight);
    LOG_INFO("playerbots", "    On mount: {}", mounted);
    LOG_INFO("playerbots", "    In combat: {}", combat);
    LOG_INFO("playerbots", "    In BG: {}", inBg);
    LOG_INFO("playerbots", "    In Rest: {}", rest);
    LOG_INFO("playerbots", "    Dead: {}", dead);

    if (sPlayerbotAIConfig.EnableNewRpgStrategy)
    {
        LOG_INFO("playerbots", "Bots rpg status:");
        LOG_INFO("playerbots",
                 "    Idle: {}, Rest: {}, GoGrind: {}, GoCamp: {}, MoveRandom: {}, MoveNpc: {}, DoQuest: {}, "
                 "TravelFlight: {}, OutdoorPvP: {}, DoGather: {}",
                 rpgStatusCount[RPG_IDLE], rpgStatusCount[RPG_REST], rpgStatusCount[RPG_GO_GRIND],
                 rpgStatusCount[RPG_GO_CAMP], rpgStatusCount[RPG_WANDER_RANDOM], rpgStatusCount[RPG_WANDER_NPC],
                 rpgStatusCount[RPG_DO_QUEST], rpgStatusCount[RPG_TRAVEL_FLIGHT], rpgStatusCount[RPG_OUTDOOR_PVP],
                 rpgStatusCount[RPG_DO_GATHER]);

        PrintQuestTotals(rpgStasticTotal);
    }

    LOG_INFO("playerbots", "Bots engine:", dead);
    LOG_INFO("playerbots", "    Non-combat: {}, Combat: {}, Dead: {}", engine_noncombat, engine_combat, engine_dead);
    pets.Print();
}

NewRpgStatistic RandomPlayerbotMgr::CollectQuestStats()
{
    // Merge each bot's pending statistics on top of the last aggregation, so the report is fresh
    // even when PrintStats has not run yet.
    NewRpgStatistic total = rpgStasticTotal;
    for (PlayerBotMap::iterator i = playerBots.begin(); i != playerBots.end(); ++i)
    {
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(i->second);
        if (!botAI)
            continue;

        total += botAI->rpgStatistic;
    }
    return total;
}

void RandomPlayerbotMgr::PrintQuestTotals(NewRpgStatistic const& stats)
{
    LOG_INFO("playerbots", "Bots total quests:");
    LOG_INFO("playerbots", "    Accepted: {}, Completed: {}, Rewarded: {}, Dropped: {}, Abandoned: {}",
             stats.questAccepted, stats.questCompleted, stats.questRewarded, stats.questDropped,
             stats.questAbandoned);

    if (stats.questAccepted > 0)
    {
        LOG_INFO("playerbots", "    Completed: {:.2f}%, Rewarded: {:.2f}%, Dropped: {:.2f}%, Abandoned: {:.2f}%",
                 stats.questCompleted * 100.0f / stats.questAccepted,
                 stats.questRewarded * 100.0f / stats.questAccepted,
                 stats.questDropped * 100.0f / stats.questAccepted,
                 stats.questAbandoned * 100.0f / stats.questAccepted);
    }
}

void RandomPlayerbotMgr::PrintQuestStats()
{
    if (!sPlayerbotAIConfig.EnableNewRpgStrategy)
    {
        LOG_INFO("playerbots", "New RPG strategy is not enabled. Quest stats not available.");
        return;
    }

    LOG_INFO("playerbots", "=== QUEST STATISTICS REPORT ===");
    NewRpgStatistic const total = CollectQuestStats();
    PrintQuestTotals(total);
    LOG_INFO("playerbots", "");

    if (!sPlayerbotAIConfig.CollectDetailedQuestStats)
    {
        LOG_INFO("playerbots", "Detailed quest stats are disabled. Set Playerbots.CollectDetailedQuestStats = 1.");
        return;
    }

    constexpr size_t dropReasonCount = static_cast<size_t>(QuestDropReason::Count);
    constexpr size_t abandonReasonCount = static_cast<size_t>(QuestAbandonReason::Count);
    std::array<uint32, dropReasonCount> dropTotals{};
    std::array<uint32, abandonReasonCount> abandonTotals{};
    for (auto const& [questId, counters] : total.byQuest)
    {
        for (size_t i = 0; i < dropReasonCount; ++i)
            dropTotals[i] += counters.dropped[i];
        for (size_t i = 0; i < abandonReasonCount; ++i)
            abandonTotals[i] += counters.abandoned[i];
    }

    uint32 dropTotal = 0;
    for (uint32 count : dropTotals)
        dropTotal += count;
    if (dropTotal)
    {
        LOG_INFO("playerbots", "Quest drop reasons:");
        for (size_t i = 0; i < dropReasonCount; ++i)
            if (dropTotals[i])
                LOG_INFO("playerbots", "    {}: {}", QuestDropReasonName(static_cast<QuestDropReason>(i)),
                         dropTotals[i]);
        LOG_INFO("playerbots", "");
    }

    uint32 abandonTotal = 0;
    for (uint32 count : abandonTotals)
        abandonTotal += count;
    if (abandonTotal)
    {
        LOG_INFO("playerbots", "Quest abandon reasons:");
        for (size_t i = 0; i < abandonReasonCount; ++i)
            if (abandonTotals[i])
                LOG_INFO("playerbots", "    {}: {}", QuestAbandonReasonName(static_cast<QuestAbandonReason>(i)),
                         abandonTotals[i]);
        LOG_INFO("playerbots", "");
    }

    struct ProblemQuest
    {
        uint32 questId{0};
        uint32 problems{0};
        std::string reasons;
    };

    std::vector<ProblemQuest> problems;
    problems.reserve(total.byQuest.size());
    for (auto const& [questId, counters] : total.byQuest)
    {
        uint32 problemCount = 0;
        std::string reasons;
        for (size_t i = 0; i < dropReasonCount; ++i)
        {
            if (!counters.dropped[i])
                continue;
            problemCount += counters.dropped[i];
            if (!reasons.empty())
                reasons += ", ";
            reasons += std::string(QuestDropReasonName(static_cast<QuestDropReason>(i))) + " x" +
                       std::to_string(counters.dropped[i]);
        }
        for (size_t i = 0; i < abandonReasonCount; ++i)
        {
            if (!counters.abandoned[i])
                continue;
            problemCount += counters.abandoned[i];
            if (!reasons.empty())
                reasons += ", ";
            reasons += std::string(QuestAbandonReasonName(static_cast<QuestAbandonReason>(i))) + " x" +
                       std::to_string(counters.abandoned[i]);
        }
        for (size_t i = 0; i < counters.stuck.size(); ++i)
        {
            if (!counters.stuck[i])
                continue;
            problemCount += counters.stuck[i];
            if (!reasons.empty())
                reasons += ", ";
            reasons += std::string(QuestStuckReasonName(static_cast<QuestStuckReason>(i))) + " x" +
                       std::to_string(counters.stuck[i]);
        }

        if (problemCount)
            problems.push_back({questId, problemCount, std::move(reasons)});
    }

    if (!problems.empty())
    {
        std::sort(problems.begin(), problems.end(),
                  [](ProblemQuest const& a, ProblemQuest const& b) { return a.problems > b.problems; });

        LOG_INFO("playerbots", "Top quest problems (dropped + abandoned):");
        for (size_t i = 0; i < problems.size() && i < 10; ++i)
        {
            Quest const* quest = sObjectMgr->GetQuestTemplate(problems[i].questId);
            LOG_INFO("playerbots", "    [{}] {} x{} ({})", problems[i].questId,
                     quest ? quest->GetTitle() : "Unknown Quest", problems[i].problems, problems[i].reasons);
        }
    }

    LOG_INFO("playerbots", "=== END QUEST STATISTICS REPORT ===");
}

void RandomPlayerbotMgr::ExportQuestStatsToJson()
{
    if (!sPlayerbotAIConfig.EnableNewRpgStrategy)
    {
        LOG_ERROR("playerbots", "New RPG strategy is not enabled. Quest stats not available.");
        return;
    }

    if (!sPlayerbotAIConfig.CollectDetailedQuestStats)
    {
        LOG_ERROR("playerbots", "Detailed quest stats are disabled. Set Playerbots.CollectDetailedQuestStats = 1.");
        return;
    }

    NewRpgStatistic const total = CollectQuestStats();

    auto dropName = [](size_t i) { return QuestDropReasonName(static_cast<QuestDropReason>(i)); };
    auto abandonName = [](size_t i) { return QuestAbandonReasonName(static_cast<QuestAbandonReason>(i)); };

    auto reasonsToJson = [](auto const& counts, auto nameFor)
    {
        std::ostringstream out;
        out << "{";
        bool first = true;
        for (size_t i = 0; i < counts.size(); ++i)
        {
            if (!counts[i])
                continue;
            if (!first)
                out << ", ";
            out << "\"" << JsonEscape(nameFor(i)) << "\": " << counts[i];
            first = false;
        }
        out << "}";
        return out.str();
    };

    struct QuestRow
    {
        uint32 questId{0};
        QuestCounters counters;
        uint32 Total() const
        {
            uint32 count = counters.accepted + counters.completed + counters.rewarded;
            for (uint32 value : counters.dropped)
                count += value;
            for (uint32 value : counters.abandoned)
                count += value;
            for (uint32 value : counters.stuck)
                count += value;
            return count;
        }
    };

    std::vector<QuestRow> rows;
    rows.reserve(total.byQuest.size());
    for (auto const& [questId, counters] : total.byQuest)
        rows.push_back({questId, counters});

    std::sort(rows.begin(), rows.end(), [](QuestRow const& a, QuestRow const& b) { return a.Total() > b.Total(); });

    constexpr size_t dropReasonCount = static_cast<size_t>(QuestDropReason::Count);
    constexpr size_t abandonReasonCount = static_cast<size_t>(QuestAbandonReason::Count);
    std::array<uint32, dropReasonCount> dropTotals{};
    std::array<uint32, abandonReasonCount> abandonTotals{};
    std::array<uint32, static_cast<size_t>(QuestStuckReason::Count)> stuckTotals{};
    for (QuestRow const& row : rows)
    {
        for (size_t i = 0; i < dropReasonCount; ++i)
            dropTotals[i] += row.counters.dropped[i];
        for (size_t i = 0; i < abandonReasonCount; ++i)
            abandonTotals[i] += row.counters.abandoned[i];
        for (size_t i = 0; i < stuckTotals.size(); ++i)
            stuckTotals[i] += row.counters.stuck[i];
    }
    auto stuckName = [](size_t i) { return QuestStuckReasonName(static_cast<QuestStuckReason>(i)); };
    auto zonesToJson = [](std::vector<uint32> const& zones)
    {
        std::string json = "[";
        for (size_t i = 0; i < zones.size(); ++i)
            json += (i ? ", " : "") + std::to_string(zones[i]);
        return json + "]";
    };

    char stamp[32] = "";
    std::time_t const now = std::time(nullptr);
    if (std::tm const* utc = std::gmtime(&now))
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", utc);

    std::ostringstream out;
    out << "{\n";
    out << "  \"generatedAt\": " << static_cast<uint64>(now) << ",\n";
    out << "  \"generatedAtUtc\": \"" << stamp << "\",\n";
    out << "  \"totals\": {\n";
    out << "    \"accepted\": " << total.questAccepted << ",\n";
    out << "    \"completed\": " << total.questCompleted << ",\n";
    out << "    \"rewarded\": " << total.questRewarded << ",\n";
    out << "    \"dropped\": " << total.questDropped << ",\n";
    out << "    \"abandoned\": " << total.questAbandoned << "\n";
    out << "  },\n";
    out << "  \"dropReasons\": " << reasonsToJson(dropTotals, dropName) << ",\n";
    out << "  \"abandonReasons\": " << reasonsToJson(abandonTotals, abandonName) << ",\n";
    // DarkChaos: quests a bot held but could not work on, and quests no bot takes because the map they are
    // offered on lacks their turn-in or a target (DCQuestSpawnIndex).
    out << "  \"stuckReasons\": " << reasonsToJson(stuckTotals, stuckName) << ",\n";
    out << "  \"unplayable\": [";
    std::vector<std::pair<uint32, uint32>> const unplayable = DCQuestSpawnIndex::GetUnplayable();
    for (size_t i = 0; i < unplayable.size(); ++i)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(unplayable[i].second);
        out << (i ? "," : "") << "\n    {\"map\": " << unplayable[i].first << ", \"id\": " << unplayable[i].second
            << ", \"name\": \"" << JsonEscape(quest ? quest->GetTitle() : "Unknown Quest") << "\"}";
    }
    out << (unplayable.empty() ? "],\n" : "\n  ],\n");
    out << "  \"quests\": [\n";

    for (size_t i = 0; i < rows.size(); ++i)
    {
        QuestRow const& row = rows[i];
        Quest const* quest = sObjectMgr->GetQuestTemplate(row.questId);
        uint32 dropped = 0;
        uint32 abandoned = 0;
        uint32 stuck = 0;
        for (uint32 value : row.counters.dropped)
            dropped += value;
        for (uint32 value : row.counters.abandoned)
            abandoned += value;
        for (uint32 value : row.counters.stuck)
            stuck += value;

        out << "    {\n";
        out << "      \"id\": " << row.questId << ",\n";
        out << "      \"name\": \"" << JsonEscape(quest ? quest->GetTitle() : "Unknown Quest") << "\",\n";
        out << "      \"sort\": " << (quest ? quest->GetZoneOrSort() : 0) << ",\n";
        out << "      \"zones\": " << zonesToJson(TravelMgr::instance().GetQuestZones(row.questId)) << ",\n";
        out << "      \"stuck\": " << stuck << ",\n";
        out << "      \"stuckReasons\": " << reasonsToJson(row.counters.stuck, stuckName) << ",\n";
        out << "      \"accepted\": " << row.counters.accepted << ",\n";
        out << "      \"completed\": " << row.counters.completed << ",\n";
        out << "      \"rewarded\": " << row.counters.rewarded << ",\n";
        out << "      \"dropped\": " << dropped << ",\n";
        out << "      \"abandoned\": " << abandoned << ",\n";
        out << "      \"dropReasons\": " << reasonsToJson(row.counters.dropped, dropName) << ",\n";
        out << "      \"abandonReasons\": " << reasonsToJson(row.counters.abandoned, abandonName) << "\n";
        out << "    }" << (i + 1 < rows.size() ? "," : "") << "\n";
    }

    out << "  ]\n";
    out << "}\n";

    WriteJsonFile(LogsJsonPath("playerbots_quest_stats.json"), out.str(), "Quest stats");
}

double RandomPlayerbotMgr::GetBuyMultiplier(Player* bot)
{
    uint32 id = bot->GetGUID().GetCounter();
    uint32 value = GetEventValue(id, "buymultiplier");
    if (!value)
    {
        value = urand(50, 120);
        uint32 validIn = urand(sPlayerbotAIConfig.MinRandomBotsPriceChangeInterval,
                               sPlayerbotAIConfig.MaxRandomBotsPriceChangeInterval);
        SetEventValue(id, "buymultiplier", value, validIn);
    }

    return (double)value / 100.0;
}

double RandomPlayerbotMgr::GetSellMultiplier(Player* bot)
{
    uint32 id = bot->GetGUID().GetCounter();
    uint32 value = GetEventValue(id, "sellmultiplier");
    if (!value)
    {
        value = urand(80, 250);
        uint32 validIn = urand(sPlayerbotAIConfig.MinRandomBotsPriceChangeInterval,
                               sPlayerbotAIConfig.MaxRandomBotsPriceChangeInterval);
        SetEventValue(id, "sellmultiplier", value, validIn);
    }

    return (double)value / 100.0;
}

void RandomPlayerbotMgr::AddTradeDiscount(Player* bot, Player* master, int32 value)
{
    if (!master)
        return;

    uint32 discount = GetTradeDiscount(bot, master);
    int32 result = (int32)discount + value;
    discount = (result < 0 ? 0 : result);

    SetTradeDiscount(bot, master, discount);
}

void RandomPlayerbotMgr::SetTradeDiscount(Player* bot, Player* master, uint32 value)
{
    if (!master)
        return;

    uint32 botId = bot->GetGUID().GetCounter();
    uint32 masterId = master->GetGUID().GetCounter();

    std::ostringstream name;
    name << "trade_discount_" << masterId;
    SetEventValue(botId, name.str(), value, DAY);
}

uint32 RandomPlayerbotMgr::GetTradeDiscount(Player* bot, Player* master)
{
    if (!master)
        return 0;

    uint32 botId = bot->GetGUID().GetCounter();
    uint32 masterId = master->GetGUID().GetCounter();

    std::ostringstream name;
    name << "trade_discount_" << masterId;
    return GetEventValue(botId, name.str());
}

std::string const RandomPlayerbotMgr::HandleRemoteCommand(std::string const request)
{
    std::string::const_iterator pos = std::find(request.begin(), request.end(), ',');
    if (pos == request.end())
    {
        std::ostringstream out;
        out << "invalid request: " << request;
        return out.str();
    }

    std::string const command = std::string(request.begin(), pos);
    ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(atoi(std::string(pos + 1, request.end()).c_str()));
    Player* bot = GetPlayerBot(guid);
    if (!bot)
        return "invalid guid";

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return "invalid guid";

    return botAI->HandleRemoteCommand(command);
}

void RandomPlayerbotMgr::ChangeStrategy(Player* player)
{
    uint32 bot = player->GetGUID().GetCounter();

    if (frand(0.f, 100.f) > sPlayerbotAIConfig.RandomBotRpgChance)
    {
        LOG_INFO("playerbots", "Bot #{} <{}>: sent to grind spot", bot, player->GetName().c_str());
        ScheduleTeleport(bot, 30);
    }
    else
    {
        LOG_INFO("playerbots", "Changing strategy for bot #{} <{}> to RPG", bot, player->GetName().c_str());
        LOG_INFO("playerbots", "Bot #{} <{}>: sent to inn", bot, player->GetName().c_str());
        RandomTeleportForLevel(player);
        SetEventValue(bot, "teleport", 1, sPlayerbotAIConfig.MaxRandomBotTeleportInterval);
    }

    ScheduleChangeStrategy(bot);
}

void RandomPlayerbotMgr::ChangeStrategyOnce(Player* player)
{
    uint32 bot = player->GetGUID().GetCounter();

    if (frand(0.f, 100.f) > sPlayerbotAIConfig.RandomBotRpgChance)  // select grind / pvp
    {
        LOG_INFO("playerbots", "Bot #{} <{}>: sent to grind spot", bot, player->GetName().c_str());
        RandomTeleportForLevel(player);
        Refresh(player);
    }
    else
    {
        LOG_INFO("playerbots", "Bot #{} <{}>: sent to inn", bot, player->GetName().c_str());
        RandomTeleportForLevel(player);
    }
}

void RandomPlayerbotMgr::RandomTeleportForRpg(Player* bot)
{
    uint32 race = bot->getRace();
    uint32 level = bot->GetLevel();
    LOG_DEBUG("playerbots", "Random teleporting bot {} for RPG ({} locations available)", bot->GetName().c_str(),
              rpgLocsCacheLevel[race].size());
    RandomTeleport(bot, rpgLocsCacheLevel[race][level], true);
}

void RandomPlayerbotMgr::Remove(Player* bot)
{
    ObjectGuid owner = bot->GetGUID();

    PlayerbotsDatabasePreparedStatement* stmt =
        PlayerbotsDatabase.GetPreparedStatement(PLAYERBOTS_DEL_RANDOM_BOTS_BY_OWNER);
    stmt->SetData(0, 0);
    stmt->SetData(1, owner.GetCounter());
    PlayerbotsDatabase.Execute(stmt);

    {
        std::lock_guard<std::mutex> lock(_eventCacheMutex);
        eventCache.erase(owner.GetCounter());
    }

    LogoutPlayerBot(owner);
}

// DarkChaos: take a character out of the rotation without kicking it.
//
// KickPlayer() is useless on a bot - the session has no socket and is not owned
// by WorldSessionMgr, so the kick flag is never read. This is the supported
// route instead: clearing "add" makes ProcessBot() log the bot out on its next
// tick (safely, outside the login path), and the "logout" event is the one
// thing tryLoginBot() checks that keeps AddRandomBots() from picking the
// character up again.
//
// forSeconds is a long lease rather than a permanent flag: if it ever lapses the
// caller sees the bot log in once more and simply retires it again.
void RandomPlayerbotMgr::RetireBot(ObjectGuid guid, uint32 forSeconds)
{
    uint32 bot = guid.GetCounter();

    SetEventValue(bot, "logout", 1, forSeconds);
    SetEventValue(bot, "add", 0, 0);
}

CreatureData const* RandomPlayerbotMgr::GetCreatureDataByEntry(uint32 entry)
{
    if (entry != 0)
    {
        for (auto const& itr : sObjectMgr->GetAllCreatureData())
            if (itr.second.id == entry)
                return &itr.second;
    }

    return nullptr;
}

ObjectGuid RandomPlayerbotMgr::GetBattleMasterGUID(Player* bot, BattlegroundTypeId bgTypeId)
{
    ObjectGuid battleMasterGUID = ObjectGuid::Empty;

    TeamId team = bot->GetTeamId();
    std::vector<uint32> Bms;

    for (auto i = std::begin(BattleMastersCache[team][bgTypeId]); i != std::end(BattleMastersCache[team][bgTypeId]);
         ++i)
    {
        Bms.insert(Bms.end(), *i);
    }

    for (auto i = std::begin(BattleMastersCache[TEAM_NEUTRAL][bgTypeId]);
         i != std::end(BattleMastersCache[TEAM_NEUTRAL][bgTypeId]); ++i)
    {
        Bms.insert(Bms.end(), *i);
    }

    if (Bms.empty())
        return battleMasterGUID;

    float dist1 = FLT_MAX;

    for (auto i = begin(Bms); i != end(Bms); ++i)
    {
        CreatureData const* data = nullptr;
        auto spawnIt = BattleMasterSpawnIds.find(*i);
        if (spawnIt == BattleMasterSpawnIds.end())
            data = sRandomPlayerbotMgr.GetCreatureDataByEntry(*i);
        else if (spawnIt->second)
            data = sObjectMgr->GetCreatureData(spawnIt->second);

        if (!data)
            continue;

        Unit* Bm = PlayerbotAI::GetUnit(data);
        if (!Bm)
            continue;

        if (bot->GetMapId() != Bm->GetMapId())
            continue;

        // return first available guid on map if queue from anywhere
        if (!BattlegroundMgr::IsArenaType(bgTypeId))
        {
            battleMasterGUID = Bm->GetGUID();
            break;
        }

        AreaTableEntry const* zone = sAreaTableStore.LookupEntry(Bm->GetZoneId());
        if (!zone)
            continue;

        if (zone->team == 4 && bot->GetTeamId() == TEAM_ALLIANCE)
            continue;

        if (zone->team == 2 && bot->GetTeamId() == TEAM_HORDE)
            continue;

        if (Bm->getDeathState() == DeathState::Dead)
            continue;

        float dist2 = ServerFacade::instance().GetDistance2d(bot, data->posX, data->posY);
        if (dist2 < dist1)
        {
            dist1 = dist2;
            battleMasterGUID = Bm->GetGUID();
        }
    }

    return battleMasterGUID;
}
