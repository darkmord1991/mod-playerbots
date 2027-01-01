/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Playerbots.h"
#include "AllSpellScript.h"
#include "BattleGroundTactics.h"
#include "BattlefieldScript.h"
#include "Channel.h"
#include "CheckMountStateAction.h"
#include "Config.h"
#include "BuiltInConfig.h"
#include "DBUpdater.h"
#include "DatabaseEnv.h"
#include "DatabaseLoader.h"
#include "GameObject.h"
#include "PlayerbotsDatabase.h"
#include <mysqld_error.h>
#include "AllMapScript.h"
#include "GatherNodeMgr.h"
#include "GlobalScript.h"
#include "GuildTaskMgr.h"
#include "GuildValues.h"
#include "LootAction.h"
#include "LootObjectStack.h"
#include "PlayerScript.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotCommandScript.h"
#include "PlayerbotGuildMgr.h"
#include "PlayerbotSpellRepository.h"
#include "PlayerbotWorldThreadProcessor.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptMgr.h"
#include "ServerScript.h"
#include "SessionScript.h"
#include "SpellInfo.h"
#include "WorldScript.h"
#include "GameTime.h"
#include "Group.h"
#include "Map.h"
#include "PerfMonitor.h"
#include "cmath"
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <unordered_map>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif

namespace
{
    // Playerbots.DCPerf.AiBudgetMs. In SquidBots' peak study 96% of map update peaks were the sum of 1,400-1,500 bot
    // updates on one continent thread, none above 10-15 ms. Ported from SquidBots (Zyth45/mod-playerbots 7fdc9687).
    // A tick is (map, game time); a map is updated by one thread, so the running total is per thread.
    struct AiBudgetTick
    {
        Map const* map = nullptr;
        uint64 at = 0;
        uint64 spentUs = 0;
    };
    thread_local AiBudgetTick CurrentAiBudgetTick;

    AiBudgetTick& GetAiBudgetTick(Player* bot)
    {
        Map const* map = bot->GetMap();
        uint64 const at = GameTime::GetGameTimeMS().count();
        if (CurrentAiBudgetTick.map != map || CurrentAiBudgetTick.at != at)
            CurrentAiBudgetTick = { map, at, 0 };

        return CurrentAiBudgetTick;
    }

    bool InGroupWithRealPlayer(Player* bot)
    {
        Group* group = bot->GetGroup();
        if (!group)
            return false;

        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (member && member != bot && !GET_PLAYERBOT_AI(member))
                return true;
        }

        return false;
    }

    // Over the map's budget a bot skips its AI this tick, unless it skipped the last one, fights, or is with or near a
    // real player.
    bool SkipAiForBudget(Player* bot, PlayerbotAI* botAI)
    {
        if (!sPlayerbotAIConfig.DCAiBudgetMs || !bot->GetMap())
            return false;

        if (GetAiBudgetTick(bot).spentUs < uint64(sPlayerbotAIConfig.DCAiBudgetMs) * 1000)
        {
            botAI->AiBudgetSkipped = false;
            return false;
        }

        bool const skip = !botAI->AiBudgetSkipped && !bot->IsInCombat() && !InGroupWithRealPlayer(bot) &&
                          !botAI->HasPlayerNearby(100.0f);
        botAI->AiBudgetSkipped = skip;
        if (skip)
            if (PerfMonitorOperation* pmo = sPerfMonitor.start(PERF_MON_TOTAL, "DCPerf::AiBudgetSkip"))
                pmo->finish();

        return skip;
    }

    // Map-change trace of bots, only with the "playerbots" logger at debug level.
    constexpr int MAP_TRACE_MAX_FRAMES = 20;

    struct BotMapTrace
    {
        uint32 mapId = MAPID_INVALID;
        uint32 requestedMapId = MAPID_INVALID;
    };

    std::mutex BotMapTraceLock;
    std::unordered_map<ObjectGuid, BotMapTrace> BotMapTraces;

    bool MapTraceEnabled()
    {
        return sLog->ShouldLog("playerbots", LOG_LEVEL_DEBUG);
    }

    // Frames as "worldserver(+0x...)": the offsets match the addresses that "nm worldserver" shows.
    std::string CallStackText()
    {
#if defined(__GLIBC__)
        void* frames[MAP_TRACE_MAX_FRAMES];
        int const count = backtrace(frames, MAP_TRACE_MAX_FRAMES);
        char** symbols = backtrace_symbols(frames, count);
        if (!symbols)
            return "-";

        std::string text;
        for (int i = 1; i < count; ++i)
        {
            std::string_view symbol(symbols[i]);
            size_t const open = symbol.find('(');
            size_t const slash = symbol.rfind('/', open);
            size_t const close = symbol.find(')', open);
            size_t const begin = slash == std::string_view::npos ? 0 : slash + 1;
            size_t const end = close == std::string_view::npos ? symbol.size() : close + 1;
            if (!text.empty())
                text += ' ';

            text += symbol.substr(begin, end - begin);
        }

        free(symbols);
        return text;
#else
        return "-";
#endif
    }

    void TraceBotFarTeleport(Player* player, PlayerbotAI* botAI, uint32 mapId, float x, float y, float z,
                             uint32 options)
    {
        {
            std::lock_guard<std::mutex> lock(BotMapTraceLock);
            BotMapTraces[player->GetGUID()].requestedMapId = mapId;
        }

        LOG_DEBUG("playerbots",
                  "[MapTrace] Bot {} (level {}) teleport request map {} ({:.2f}, {:.2f}, {:.2f}) -> map {} ({:.2f}, "
                  "{:.2f}, {:.2f}) options {} alive {} flight {} taxi {}->{} motion {} rpg {} stack {}",
                  player->GetName(), player->GetLevel(), player->GetMapId(), player->GetPositionX(),
                  player->GetPositionY(), player->GetPositionZ(), mapId, x, y, z, options, player->IsAlive(),
                  player->IsInFlight(), player->m_taxi.GetTaxiSource(), player->m_taxi.GetTaxiDestination(),
                  uint32(player->GetMotionMaster()->GetCurrentMovementGeneratorType()),
                  NewRpgInfo::StatusName(botAI->rpgInfo.GetStatus()), CallStackText());
    }

    // Every map change of a bot goes through Player::TeleportTo, except the login. Log the other ones.
    // Record all players: a bot gets its AI only after the map entry of its login.
    void TraceBotMapEntry(Player* player)
    {
        uint32 const mapId = player->GetMapId();
        uint32 lastMapId = MAPID_INVALID;
        uint32 requestedMapId = MAPID_INVALID;
        {
            std::lock_guard<std::mutex> lock(BotMapTraceLock);
            BotMapTrace& trace = BotMapTraces[player->GetGUID()];
            lastMapId = trace.mapId;
            requestedMapId = trace.requestedMapId;
            trace.mapId = mapId;
            trace.requestedMapId = MAPID_INVALID;
        }

        if (lastMapId == MAPID_INVALID || lastMapId == mapId || requestedMapId == mapId || !GET_PLAYERBOT_AI(player))
            return;

        LOG_DEBUG("playerbots",
                  "[MapTrace] Bot {} (level {}) entered map {} ({:.2f}, {:.2f}, {:.2f}) from map {} without a teleport "
                  "request (requested map {}) stack {}",
                  player->GetName(), player->GetLevel(), mapId, player->GetPositionX(), player->GetPositionY(),
                  player->GetPositionZ(), lastMapId, requestedMapId, CallStackText());
    }

    void ForgetBotMapTrace(Player* player)
    {
        std::lock_guard<std::mutex> lock(BotMapTraceLock);
        BotMapTraces.erase(player->GetGUID());
    }
}

class PlayerbotsDatabaseScript : public DatabaseScript
{
public:
    PlayerbotsDatabaseScript() : DatabaseScript("PlayerbotsDatabaseScript") {}

    bool OnModuleDatabasesLoading() override
    {
        std::string const dbString = sConfigMgr->GetOption<std::string>("PlayerbotsDatabaseInfo", "");
        if (dbString.empty())
        {
            LOG_ERROR("server.playerbots", "Playerbots database is not specified in configuration file");
            return false;
        }

        uint8 const workerThreads = sConfigMgr->GetOption<uint8>("PlayerbotsDatabase.WorkerThreads", 1);
        uint8 const synchThreads = sConfigMgr->GetOption<uint8>("PlayerbotsDatabase.SynchThreads", 2);
        PlayerbotsDatabase.SetConnectionInfo(dbString, workerThreads, synchThreads);

        bool const updatesEnabled = sConfigMgr->GetOption<bool>("Playerbots.Updates.EnableDatabases", true);
        if (updatesEnabled && !DBUpdaterUtil::CheckExecutable())
            return false;

        uint32 error = PlayerbotsDatabase.Open();
        if (error == ER_BAD_DB_ERROR && updatesEnabled)
        {
            // Database missing: create it through the mysql CLI and connect again
            if (!ModuleDBUpdater::Create(PlayerbotsDatabase))
                return false;

            error = PlayerbotsDatabase.Open();
        }

        if (error)
        {
            LOG_ERROR("server.playerbots", "Cannot connect to the playerbots database, error {}", error);
            return false;
        }

        if (updatesEnabled)
        {
            DBUpdaterInfo const info = {
                "Playerbots",
                BuiltInConfig::GetSourceDirectory() + "/modules/mod-playerbots",
                BuiltInConfig::GetSourceDirectory() + "/modules/mod-playerbots/data/sql/playerbots/base/",
                "db_playerbot"
            };

            if (!ModuleDBUpdater::Populate(PlayerbotsDatabase, info))
            {
                LOG_ERROR("server.playerbots", "Could not populate the playerbots database, see log for details.");
                return false;
            }

            if (!ModuleDBUpdater::Update(PlayerbotsDatabase, info))
            {
                LOG_ERROR("server.playerbots", "Could not update the playerbots database, see log for details.");
                return false;
            }
        }

        if (!PlayerbotsDatabase.PrepareStatements())
        {
            LOG_ERROR("server.playerbots", "Could not prepare statements of the playerbots database, see log for details.");
            return false;
        }

        return true;
    }

    void OnModuleDatabasesKeepAlive() override { PlayerbotsDatabase.KeepAlive(); }

    void OnModuleDatabasesClosing() override { PlayerbotsDatabase.Close(); }

    void OnDatabaseWarnAboutSyncQueries(bool apply) override { PlayerbotsDatabase.WarnAboutSyncQueries(apply); }

    void OnDatabaseGetDBRevision(std::map<std::string, std::string>& revisions) override
    {
        std::string revision;
        if (QueryResult resultPlayerbot =
                PlayerbotsDatabase.Query("SELECT date FROM version_db_playerbots ORDER BY date DESC LIMIT 1"))
        {
            Field* fields = resultPlayerbot->Fetch();
            revision = fields[0].Get<std::string>();
        }

        if (revision.empty())
            revision = "Unknown Playerbots Database Revision";

        revisions["Playerbots"] = revision;
    }
};

class PlayerbotsPlayerScript : public PlayerScript
{
public:
    PlayerbotsPlayerScript() : PlayerScript("PlayerbotsPlayerScript", {
        PLAYERHOOK_ON_LOGIN,
        PLAYERHOOK_ON_BEFORE_LOGOUT,
        PLAYERHOOK_CAN_MARK_ACCOUNT_OFFLINE,
        PLAYERHOOK_ON_AFTER_UPDATE,
        PLAYERHOOK_ON_CREATURE_KILL_CREDIT,
        PLAYERHOOK_ON_BEFORE_PETITION_SIGN,
        PLAYERHOOK_ON_BEFORE_CRITERIA_PROGRESS,
        PLAYERHOOK_ON_BEFORE_ACHI_COMPLETE,
        PLAYERHOOK_CAN_PLAYER_USE_PRIVATE_CHAT,
        PLAYERHOOK_CAN_PLAYER_USE_GROUP_CHAT,
        PLAYERHOOK_CAN_PLAYER_USE_GUILD_CHAT,
        PLAYERHOOK_CAN_PLAYER_USE_CHANNEL_CHAT,
        PLAYERHOOK_ON_GIVE_EXP,
        PLAYERHOOK_ON_BEFORE_TELEPORT,
        PLAYERHOOK_ON_MAP_CHANGED
    }) {}

    void OnPlayerLogin(Player* player) override
    {
        if (!player->GetSession()->IsHeadless())
        {
            PlayerbotsMgr::instance().AddPlayerbotData(player, false);
            sRandomPlayerbotMgr.OnPlayerLogin(player);

            // Before modifying the following messages, please make sure it does not violate the GNU GPLv2
            // license especially if you are distributing a repack or hosting a public server
            // e.g. you can replace the URL with your own repository,
            // but it should be publicly accessible and include all modifications you've made
            if (sPlayerbotAIConfig.Enabled)
            {
                ChatHandler(player->GetSession()).SendSysMessage(
                    "|cff00ff00This server runs with |cff00ccffmod-playerbots|r "
                    "|cffcccccchttps://github.com/mod-playerbots/mod-playerbots|r");
            }

            if (sPlayerbotAIConfig.Enabled || sPlayerbotAIConfig.RandomBotAutologin)
            {
                std::string maxAllowedBotCount = std::to_string(sRandomPlayerbotMgr.GetMaxAllowedBotCount());

                ChatHandler(player->GetSession()).SendSysMessage(
                    "|cff00ff00Playerbots:|r The server is configured with " + maxAllowedBotCount + " bots.");
            }
        }
    }

    void OnPlayerBeforeLogout(Player* player) override
    {
        ForgetBotMapTrace(player);

        if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
        {
            PlayerbotAI* botAI = PlayerbotsMgr::instance().GetPlayerbotAI(player);

            if (botAI == nullptr || IsSelfBot(player))
                playerbotMgr->LogoutAllBots();
        }

        sRandomPlayerbotMgr.OnPlayerLogout(player);

        if (player->GetSession()->IsHeadless())
            _headlessLoggingOut = player->GetGUID();
    }

    bool OnPlayerCanMarkAccountOffline(ObjectGuid guid, uint32 /*accountId*/) override
    {
        if (guid != _headlessLoggingOut)
            return true;

        _headlessLoggingOut.Clear();
        return false;
    }

    void OnPlayerCreatureKillCredit(Player* player, Creature* killed) override
    {
        GuildTaskMgr::instance().CheckKillTask(player, killed);
        StoreLootAction::HandOffKeyClaim(killed);
    }

    void OnPlayerBeforePetitionSign(Player* player, ObjectGuid /*petitionGuid*/, bool& alreadySignedByAccount) override
    {
        if (!alreadySignedByAccount)
            return;

        // bots share accounts, so the same-account rule must not stop them from signing each other
        if (PlayerbotsMgr::instance().GetPlayerbotAI(player) != nullptr)
            alreadySignedByAccount = false;
    }

    bool OnPlayerBeforeTeleport(Player* player, uint32 mapid, float x, float y, float z, float /*orientation*/,
                                uint32 options, Unit* /*target*/) override
    {
        if (player && player->IsInWorld() && player->GetMapId() != mapid && MapTraceEnabled())
            if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(player))
                TraceBotFarTeleport(player, botAI, mapid, x, y, z, options);

        /* for now commmented out until proven its actually required
        * havent seen any proof CleanVisibilityReferences() is needed

        // If the player is not safe to touch, do nothing
        if (!player)
            return true;

        // If same map or not in world do nothing
        if (!player->IsInWorld() || player->GetMapId() == mapid)
            return true;

        // If this is a SelfBot, do nothing
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(player);
        if (!botAI || IsSelfBot(player))
            return true;

        // Cross-map bot teleport: defer visibility reference cleanup.
        // CleanVisibilityReferences() erases this bot's GUID from other objects' visibility containers.
        // This is intentionally done via the event queue (instead of directly here) because erasing
        // from other players' visibility maps inside the teleport call stack can hit unsafe re-entrancy
        // or iterator invalidation while visibility updates are in progress
        ObjectGuid guid = player->GetGUID();
        player->m_Events.AddEventAtOffset(
            [guid, mapid]()
            {
                // do nothing, if the player is not safe to touch
                Player* p = ObjectAccessor::FindPlayer(guid);
                if (!p || !p->IsInWorld() || p->IsDuringRemoveFromWorld())
                    return;

                // do nothing if we are already on the target map
                if (p->GetMapId() == mapid)
                    return;

                p->GetObjectVisibilityContainer().CleanVisibilityReferences();
            },
            Milliseconds(0));

        */

        return true;
    }

    // Bots update map strategies in HandleTeleportAck, which selfbots never reach.
    void OnPlayerMapChanged(Player* player) override
    {
        if (player->IsChangingLayer())
        {
            if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(player))
                botAI->HandleLayerChange();

            return;
        }

        if (MapTraceEnabled())
            TraceBotMapEntry(player);

        if (!IsSelfBot(player))
            return;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(player);

        if (sPlayerbotAIConfig.ApplyInstanceStrategies)
            botAI->ApplyInstanceStrategies(player->GetMapId(), true);

        if (sPlayerbotAIConfig.RestrictHealerDPS)
            botAI->EvaluateHealerDpsStrategy();
    }

    void OnPlayerAfterUpdate(Player* player, uint32 diff) override
    {
        PlayerbotAI* const botAI = PlayerbotsMgr::instance().GetPlayerbotAI(player);

        if (botAI != nullptr && SkipAiForBudget(player, botAI))
            botAI->AiBudgetWaitMs += diff;
        else if (botAI != nullptr)
        {
            uint32 const elapsed = diff + botAI->AiBudgetWaitMs;
            botAI->AiBudgetWaitMs = 0;

            if (sPlayerbotAIConfig.DCAiBudgetMs)
            {
                auto const aiStart = std::chrono::steady_clock::now();
                botAI->UpdateAI(elapsed);
                if (player->GetMap())
                    GetAiBudgetTick(player).spentUs += uint64(std::chrono::duration_cast<std::chrono::microseconds>(
                                                                  std::chrono::steady_clock::now() - aiStart)
                                                                  .count());
            }
            else
                botAI->UpdateAI(elapsed);

            // A passive/minimal bot can be on a 20 s check delay when it enters dark water.
            // Wake it once on entry; later ticks keep the delay that UpdateAI() sets.
            bool const inDarkWater = botAI->IsInDarkWater();
            if (botAI->ConsumeDarkWaterEntry() && inDarkWater && !botAI->CanUpdateAI())
                botAI->SetNextCheckDelay(0);
        }

        if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
        {
            playerbotMgr->UpdateAI(diff);
        }
    }

    using PlayerScript::OnPlayerCanUseChat;  // keep the base overloads visible

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 lang, std::string& msg, Player* receiver) override
    {
        if (type != CHAT_MSG_WHISPER || lang == LANG_ADDON)
        {
            return true;
        }

        PlayerbotAI* const botAI = PlayerbotsMgr::instance().GetPlayerbotAI(receiver);

        if (botAI == nullptr)
        {
            return true;
        }

        botAI->HandleCommand(type, msg, player);

        // hotfix; otherwise the server will crash when whispering logout
        // https://github.com/mod-playerbots/mod-playerbots/pull/1838
        // TODO: find the root cause and solve it. (does not happen in party chat)
        if (msg == "logout")
            return false;

        return true;
    }

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 lang, std::string& msg, Group* group) override
    {
        // Addon traffic (DBM, Carbonite, ...) is no bot command; its text used to trigger item commands like trade.
        if (lang == LANG_ADDON)
            return true;

        for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
        {
            Player* const member = itr->GetSource();

            if (member == nullptr)
                continue;

            PlayerbotAI* const botAI = PlayerbotsMgr::instance().GetPlayerbotAI(member);

            if (botAI == nullptr)
                continue;

            botAI->HandleCommand(type, msg, player);
        }

        return true;
    }

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 lang, std::string& msg, Guild* /*guild*/) override
    {
        if (type != CHAT_MSG_GUILD || lang == LANG_ADDON)
            return true;

        PlayerbotMgr* playerbotMgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);

        if (playerbotMgr == nullptr)
            return true;

        for (PlayerBotMap::const_iterator it = playerbotMgr->GetPlayerBotsBegin(); it != playerbotMgr->GetPlayerBotsEnd(); ++it)
        {
            Player* const bot = it->second;

            if (bot == nullptr)
                continue;

            if (bot->GetGuildId() != player->GetGuildId())
                continue;

            PlayerbotsMgr::instance().GetPlayerbotAI(bot)->HandleCommand(type, msg, player);
        }

        return true;
    }

    bool OnPlayerCanUseChat(Player* player, uint32 type, uint32 /*lang*/, std::string& msg, Channel* channel) override
    {
        PlayerbotMgr* const playerbotMgr = PlayerbotsMgr::instance().GetPlayerbotMgr(player);

        if (playerbotMgr != nullptr && channel->GetFlags() & 0x18)
            playerbotMgr->HandleCommand(type, msg);

        sRandomPlayerbotMgr.HandleCommand(type, msg, player);

        return true;
    }

    bool OnPlayerBeforeAchievementComplete(Player* player, AchievementEntry const* achievement) override
    {
        if ((sRandomPlayerbotMgr.IsRandomBot(player) || sRandomPlayerbotMgr.IsAddclassBot(player)) &&
            (achievement->flags & (ACHIEVEMENT_FLAG_REALM_FIRST_REACH | ACHIEVEMENT_FLAG_REALM_FIRST_KILL)))
        {
            return false;
        }

        return true;
    }

    void OnPlayerGiveXP(Player* player, uint32& amount, Unit* /*victim*/, uint8 /*xpSource*/) override
    {
        // early return
        if (sPlayerbotAIConfig.RandomBotXPRate == 1.0 || !player)
            return;

        // no XP multiplier, when player is no bot.
        if (!player->GetSession()->IsHeadless() || !sRandomPlayerbotMgr.IsRandomBot(player))
            return;

        // no XP multiplier, when bot is in a group with a real player.
        if (Group* group = player->GetGroup())
        {
            for (GroupReference* gref = group->GetFirstMember(); gref; gref = gref->next())
            {
                Player* member = gref->GetSource();
                if (!member)
                    continue;

                if (!member->GetSession()->IsHeadless())
                    return;
            }
        }

        // otherwise apply bot XP multiplier.
        amount = static_cast<uint32>(std::round(static_cast<float>(amount) * sPlayerbotAIConfig.RandomBotXPRate));
    }

private:
    static inline thread_local ObjectGuid _headlessLoggingOut;
};

class PlayerbotsMiscScript : public MiscScript
{
public:
    PlayerbotsMiscScript() : MiscScript("PlayerbotsMiscScript", {MISCHOOK_ON_DESTRUCT_PLAYER}) {}

    void OnDestructPlayer(Player* player) override
    {
        // A Player whose load from the database failed (no characters row, another account's character, or a banned
        // one: Player::LoadFromDB returns before Object::_Create) is deleted with no update fields, so GetGUID would
        // read a null pointer. It never got a botAI nor a PlayerbotMgr: nothing to free. Its name is still empty,
        // because LoadFromDB and Create set it right after Object::_Create.
        if (!player || player->GetName().empty())
            return;

        PlayerbotsMgr::instance().ForgetMaster(player);

        PlayerbotAI* botAI = PlayerbotsMgr::instance().GetPlayerbotAI(player);

        if (botAI != nullptr)
            delete botAI;

        if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
            delete playerbotMgr;
    }
};

class PlayerbotsServerScript : public ServerScript
{
public:
    PlayerbotsServerScript() : ServerScript("PlayerbotsServerScript", {
        SERVERHOOK_ON_PACKET_SENT,
        SERVERHOOK_CAN_PACKET_RECEIVE
    }) {}

    void OnPacketSent(WorldSession* session, WorldPacket const& packet) override
    {
        // Runs for every packet sent to every session; most have no handler on either side below.
        if (!PlayerbotAI::HandlesOutgoingOpcode(packet.GetOpcode()))
            return;

        Player* player = session->GetPlayer();

        if (player == nullptr)
            return;

        PlayerbotAI* botAI = PlayerbotsMgr::instance().GetPlayerbotAI(player);

        if (botAI != nullptr)
            botAI->HandleBotOutgoingPacket(packet);

        if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
            playerbotMgr->HandleMasterOutgoingPacket(packet);
    }

    bool CanPacketReceive(WorldSession* session, WorldPacket const& packet) override
    {
        if (Player* player = session->GetPlayer())
            if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
                playerbotMgr->HandleMasterIncomingPacket(packet);

        return true;
    }
};

class PlayerbotsSessionScript : public SessionScript
{
public:
    PlayerbotsSessionScript() : SessionScript("PlayerbotsSessionScript", {
        SESSIONHOOK_ON_UPDATE
    }) {}

    // Runs on the world thread for every real session: drains the packet queues of the bots it owns
    void OnSessionUpdate(WorldSession* session, uint32 /*diff*/) override
    {
        if (Player* player = session->GetPlayer())
            if (PlayerbotMgr* playerbotMgr = GET_PLAYERBOT_MGR(player))
                playerbotMgr->UpdateSessions();
    }
};

class PlayerbotsAllMapScript : public AllMapScript
{
public:
    PlayerbotsAllMapScript() : AllMapScript("PlayerbotsAllMapScript", {
        ALLMAPHOOK_CAN_SEND_OBJECT_UPDATES_TO_PLAYER
    }) {}

    // Bots have no client to render object updates; only self bots still need them
    bool CanSendObjectUpdatesToPlayer(Map* /*map*/, Player* player) override
    {
        PlayerbotAI* botAI = PlayerbotsMgr::instance().GetPlayerbotAI(player);

        if (botAI == nullptr)
            return true;

        return IsSelfBot(player);
    }
};

class PlayerbotsGlobalScript : public GlobalScript
{
public:
    PlayerbotsGlobalScript() : GlobalScript("PlayerbotsGlobalScript", {
        GLOBALHOOK_CAN_CREATE_LFG_PROPOSAL
    }) {}

    // Never form a dungeon group made only of bots
    bool CanCreateLfgProposal(lfg::Lfg5Guids const& guids) override
    {
        for (ObjectGuid const& guid : guids.guids)
        {
            Player* player = ObjectAccessor::FindPlayer(guid);

            if (guid.IsGroup() || IsRealPlayer(player) || IsSelfBot(player))
                return true;
        }

        return false;
    }
};

class PlayerbotsWorldScript : public WorldScript
{
public:
    PlayerbotsWorldScript() : WorldScript("PlayerbotsWorldScript", {
        WORLDHOOK_ON_BEFORE_WORLD_INITIALIZED,
        WORLDHOOK_ON_UPDATE,
        WORLDHOOK_ON_SHUTDOWN
    }) {}

    void OnBeforeWorldInitialized() override
    {
        // Before modifying the following messages, please make sure it does not violate the GNU GPLv2
        // license especially if you are distributing a repack or hosting a public server
        // e.g. you can replace the URL with your own repository,
        // but it should be publicly accessible and include all modifications you've made
        LOG_INFO("server.loading", "╔══════════════════════════════════════════════════════════╗");
        LOG_INFO("server.loading", "║                                                          ║");
        LOG_INFO("server.loading", "║              AzerothCore Playerbots Module               ║");
        LOG_INFO("server.loading", "║                                                          ║");
        LOG_INFO("server.loading", "╟──────────────────────────────────────────────────────────╢");
        LOG_INFO("server.loading", "║     mod-playerbots is a community-driven open-source     ║");
        LOG_INFO("server.loading", "║  project based on AzerothCore, licensed under GNU GPLv2  ║");
        LOG_INFO("server.loading", "╟──────────────────────────────────────────────────────────╢");
        LOG_INFO("server.loading", "║     https://github.com/mod-playerbots/mod-playerbots     ║");
        LOG_INFO("server.loading", "╚══════════════════════════════════════════════════════════╝");

        uint32 oldMSTime = getMSTime();

        LOG_INFO("server.loading", " ");
        LOG_INFO("server.loading", "Load Playerbots Config...");

        sPlayerbotAIConfig.Initialize();

        LOG_INFO("server.loading", ">> Loaded playerbots config in {} ms", GetMSTimeDiffToNow(oldMSTime));
        LOG_INFO("server.loading", " ");

        PlayerbotSpellRepository::Instance().Initialize();
        CheckMountStateAction::LoadPreferredMounts();

        LOG_INFO("server.loading", "Loading gather node index...");
        GatherNodeMgr::instance().Load();

        LOG_INFO("server.loading", "Playerbots World Thread Processor initialized");
    }

    void OnUpdate(uint32 diff) override
    {
        PlayerbotHolder::UpdatePendingLogins();  // Headless sessions whose login holder is in flight
        sRandomPlayerbotMgr.UpdateSessions();  // Per-bot packet queues, world thread only
        PlayerbotWorldThreadProcessor::instance().Update(diff);
        PetitionSnapshot::Instance().Refresh();
        sRandomPlayerbotMgr.UpdateAI(diff);  // World thread only
        sRandomPlayerbotMgr.ReleaseOrphanGroups();  // World thread only, every 10 s
        sRandomPlayerbotMgr.ReleaseItemValues(diff);  // World thread only: no map thread runs now
        PlayerbotAI::UpdateSmartScaleDiff(diff);  // World thread only: UpdateTime's table is written here
    }

    // Runs before the sessions are kicked on server shutdown
    void OnShutdown() override
    {
        LOG_INFO("playerbots", "Logging out all bots...");
        sRandomPlayerbotMgr.LogoutAllBots();
        PlayerbotHolder::ClearPendingLogins();
    }
};

class PlayerBotsBGScript : public BGScript
{
public:
    PlayerBotsBGScript() : BGScript("PlayerBotsBGScript") {}

    void OnBattlegroundStart(Battleground* bg) override
    {
        BGStrategyData data;
        BattlegroundTypeId bgType = bg->GetBgTypeID();
        if (bgType == BATTLEGROUND_RB)  // a random-queue game: the rolled map
            bgType = bg->GetBgTypeID(true);

        switch (bgType)
        {
            case BATTLEGROUND_WS:
                data.allianceStrategy = urand(0, WS_STRATEGY_MAX - 1);
                data.hordeStrategy = urand(0, WS_STRATEGY_MAX - 1);
                break;
            case BATTLEGROUND_AB:
                data.allianceStrategy = urand(0, AB_STRATEGY_MAX - 1);
                data.hordeStrategy = urand(0, AB_STRATEGY_MAX - 1);
                break;
            case BATTLEGROUND_AV:
                data.allianceStrategy = urand(0, AV_STRATEGY_MAX - 1);
                data.hordeStrategy = urand(0, AV_STRATEGY_MAX - 1);
                break;
            case BATTLEGROUND_EY:
                data.allianceStrategy = urand(0, EY_STRATEGY_MAX - 1);
                data.hordeStrategy = urand(0, EY_STRATEGY_MAX - 1);
                break;
            default:
                break;
        }

        BGTactics::SetBotStrategies(bg->GetInstanceID(), data);
    }

    void OnBattlegroundEnd(Battleground* bg, TeamId /*winnerTeam*/) override
    {
        BGTactics::ClearBotStrategies(bg->GetInstanceID());
    }
};

// Workaround for missing InitEnabledHooksIfNeeded for new BattlefieldScript in ScriptMgr
class PlayerbotsBattlefieldScript : public BattlefieldScript
{
public:
    PlayerbotsBattlefieldScript() : BattlefieldScript("PlayerbotsBattlefieldScript") { }
};

// Gathering and opening spells have a cast bar, and a busy node or chest is often taken by another player
// or bot before a bot's cast finishes. The core re-runs CheckCast when the cast bar completes but has no
// "target despawned" rule for open-lock spells, so the cast goes through and Spell::SendLoot rejects it as
// "Possible hacking attempt ... on respawn time". Fail the bot's cast at that re-check instead and drop the
// object from its loot bookkeeping, so it picks another target rather than retrying this one.
class PlayerbotsSpellScript : public AllSpellScript
{
public:
    PlayerbotsSpellScript() : AllSpellScript("PlayerbotsSpellScript", { ALLSPELLHOOK_ON_SPELL_CHECK_CAST }) { }

    void OnSpellCheckCast(Spell* spell, bool /*strict*/, SpellCastResult& res) override
    {
        if (res != SPELL_CAST_OK)
            return;

        // Runs for every cast on the server: keep the common case (no despawned gameobject target) cheap.
        GameObject* go = spell->m_targets.GetGOTarget();
        if (!go || go->isSpawned())
            return;

        if (!spell->GetSpellInfo()->HasEffect(SPELL_EFFECT_OPEN_LOCK))
            return;

        Player* caster = spell->GetCaster() ? spell->GetCaster()->ToPlayer() : nullptr;
        if (!caster)
            return;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(caster);
        if (!botAI)
            return;

        res = SPELL_FAILED_BAD_TARGETS;

        AiObjectContext* context = botAI->GetAiObjectContext();
        ObjectGuid const guid = go->GetGUID();
        AI_VALUE(LootObjectStack*, "available loot")->Remove(guid);

        if (AI_VALUE(LootObject, "loot target").guid == guid)
            context->GetValue<LootObject>("loot target")->Set(LootObject());
    }
};

void AddPlayerbotsSecureLoginScripts();
void AddPlayerbotsSelfBotAfkScripts();
void AddSC_Aq40BotScripts();
void AddSC_BlackTempleBotScripts();
void AddSC_HyjalBotScripts();
void AddSC_IcecrownBotScripts();
void AddSC_MagtheridonBotScripts();
void AddSC_RubySanctumBotScripts();
void AddSC_SerpentshrineCavernBotScripts();
void AddSC_TempestKeepBotScripts();
void AddSC_SunwellBotScripts();
void AddSC_ZulGurubBotScripts();
void AddSC_randombot_level_mgr();
void AddSC_dc_groupfinder_bots();
void AddSC_dc_bot_cosmetics();
void AddSC_dc_pet_monitor();
void AddSC_dc_hinterland_chatter();
void AddSC_dc_hinterland_monitor();
void AddSC_dc_bot_challenge_modes();
void AddSC_dc_upgrade_items();
void AddSC_dc_heirloom_upgrade();
void AddSC_dc_bot_mythic_run();
void AddSC_dc_bot_great_vault();

void AddPlayerbotsScripts()
{
    new PlayerbotsBattlefieldScript();
    new PlayerbotsSpellScript();
    new PlayerbotsDatabaseScript();
    new PlayerbotsPlayerScript();
    new PlayerbotsMiscScript();
    new PlayerbotsServerScript();
    new PlayerbotsSessionScript();
    new PlayerbotsAllMapScript();
    new PlayerbotsGlobalScript();
    new PlayerbotsWorldScript();
    new PlayerBotsBGScript();
    AddPlayerbotsSecureLoginScripts();
    AddPlayerbotsSelfBotAfkScripts();
    AddPlayerbotsCommandscripts();
    PlayerBotsGuildValidationScript();
    AddSC_Aq40BotScripts();
    AddSC_BlackTempleBotScripts();
    AddSC_HyjalBotScripts();
    AddSC_IcecrownBotScripts();
    AddSC_MagtheridonBotScripts();
    AddSC_RubySanctumBotScripts();
    AddSC_SerpentshrineCavernBotScripts();
    AddSC_TempestKeepBotScripts();
    AddSC_SunwellBotScripts();
    AddSC_ZulGurubBotScripts();
    AddSC_randombot_level_mgr();
    AddSC_dc_groupfinder_bots();
    AddSC_dc_bot_cosmetics();
    AddSC_dc_pet_monitor();
    AddSC_dc_hinterland_chatter();
    AddSC_dc_hinterland_monitor();
    AddSC_dc_bot_challenge_modes();
    AddSC_dc_upgrade_items();
    AddSC_dc_heirloom_upgrade();
    AddSC_dc_bot_mythic_run();
    AddSC_dc_bot_great_vault();
}
