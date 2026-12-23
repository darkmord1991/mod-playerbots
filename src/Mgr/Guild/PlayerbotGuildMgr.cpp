/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PlayerbotGuildMgr.h"
#include "CharacterCache.h"
#include "DatabaseEnv.h"
#include "Guild.h"
#include "GuildMgr.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "RandomPlayerbotFactory.h"
#include "ScriptMgr.h"
#include "WorldSession.h"
#include <algorithm>
#include <shared_mutex>

void PlayerbotGuildMgr::Init()
{
    _guildCache.clear();
    if (sPlayerbotAIConfig.DeleteRandomBotGuilds)
        DeleteRandomBotGuilds();

    LoadGuildNames();
    ValidateGuildCache();
}

bool PlayerbotGuildMgr::CreateGuild(Player* player, std::string guildName)
{
    Guild* guild = new Guild();
    if (!guild->Create(player, guildName))
    {
        LOG_ERROR("playerbots", "Error creating guild [ {} ] with leader [ {} ]", guildName,
            player->GetName());
        delete guild;
        return false;
    }
    sGuildMgr->AddGuild(guild);

    LOG_DEBUG("playerbots", "Guild created: id={} name='{}'", guild->GetId(), guildName);
    SetGuildEmblem(guild->GetId());

    GuildCache entry;
    entry.name = guildName;
    entry.memberCount = 1;
    entry.status = 1;
    entry.maxMembers = sPlayerbotAIConfig.RandomBotGuildSizeMax;
    entry.faction = player->GetTeamId();

    _guildCache[guild->GetId()] = entry;

    auto const nameItr = _guildNames.find(guildName);
    if (nameItr != _guildNames.end())
        nameItr->second = false;

    return true;
}

bool PlayerbotGuildMgr::SetGuildEmblem(uint32 guildId)
{
    Guild* guild = sGuildMgr->GetGuildById(guildId);
    if (!guild)
        return false;

    // create random emblem
    uint32 st, cl, br, bc, bg;
    bg = urand(0, 51);
    bc = urand(0, 17);
    cl = urand(0, 17);
    br = urand(0, 7);
    st = urand(0, 180);

    guild->HandleSetEmblem(EmblemInfo(st, cl, br, bc, bg));
    return true;
}

std::string PlayerbotGuildMgr::AssignToGuild(Player* player)
{
    if (!player)
        return "";

    uint8_t playerFaction = player->GetTeamId();
    std::vector<GuildCache*> partiallyfilledguilds;
    partiallyfilledguilds.reserve(_guildCache.size());

    for (auto& keyValue : _guildCache)
    {
        GuildCache& cached = keyValue.second;
        if (!cached.hasRealPlayer && cached.status == 1 && cached.faction == playerFaction)
            partiallyfilledguilds.push_back(&cached);
    }

    if (!partiallyfilledguilds.empty())
    {
        size_t idx = static_cast<size_t>(urand(0, static_cast<int>(partiallyfilledguilds.size()) - 1));
        return (partiallyfilledguilds[idx]->name);
    }

    size_t count = std::count_if(
        _guildCache.begin(), _guildCache.end(),
        [](std::pair<const uint32, GuildCache> const& pair)
        {
            return !pair.second.hasRealPlayer;
        }
        );

    if (count < sPlayerbotAIConfig.RandomBotGuildCount)
    {
        for (auto& key : _shuffled_guild_keys)
        {
            if (_guildNames[key])
            {
                LOG_INFO("playerbots","Assigning player [{}] to guild [{}]", player->GetName(), key);
                return key;
            }
        }
        LOG_ERROR("playerbots","No available guild names left.");
    }
    return "";
}

void PlayerbotGuildMgr::OnGuildUpdate(Guild* guild)
{
    auto it = _guildCache.find(guild->GetId());
    if (it == _guildCache.end())
        return;

    GuildCache& entry = it->second;
    entry.memberCount = guild->GetMemberCount();
    if (entry.memberCount < entry.maxMembers)
        entry.status = 1;
    else if (entry.memberCount >= entry.maxMembers)
        entry.status = 2; // Full
    std::string guildName = guild->GetName();
    for (auto& it : _guildNames)
    {
        if (it.first == guildName)
        {
            it.second = false;
            break;
        }
    }
}

void PlayerbotGuildMgr::ResetGuildCache()
{
    _guildCache.clear();

    for (auto& nameEntry : _guildNames)
        nameEntry.second = true;
}

void PlayerbotGuildMgr::LoadGuildNames()
{
    LOG_INFO("playerbots", "Loading guild names from playerbots_guild_names...");

    _guildNames.clear();
    _shuffled_guild_keys.clear();

    QueryResult result = CharacterDatabase.Query(
        "SELECT {} FROM playerbots_guild_names",
        RandomPlayerbotFactory::GetGuildNameSelector("name"));

    if (!result)
    {
        LOG_ERROR("playerbots", "No entries found in playerbots_guild_names. List is empty.");
        return;
    }

    do
    {
        Field* fields = result->Fetch();

        std::string name = fields[0].Get<std::string>();
        if (!name.empty())
            _guildNames[name] = true;
    } while (result->NextRow());

    for (auto& pair : _guildNames)
        _shuffled_guild_keys.push_back(pair.first);

    std::random_device rd;
    std::mt19937 g(rd());

    std::shuffle(_shuffled_guild_keys.begin(), _shuffled_guild_keys.end(), g);
    LOG_INFO("playerbots", "Loaded {} guild entries from playerbots_guild_names table.", _guildNames.size());
}

void PlayerbotGuildMgr::ValidateGuildCache()
{
    QueryResult result = CharacterDatabase.Query("SELECT guildid, name FROM guild");
    if (!result)
    {
        LOG_ERROR("playerbots", "No guilds found in database, resetting guild cache");
        ResetGuildCache();
        return;
    }

    std::unordered_map<uint32, std::string> dbGuilds;
    do
    {
        Field* fields = result->Fetch();
        uint32 guildId = fields[0].Get<uint32>();
        std::string guildName = fields[1].Get<std::string>();
        dbGuilds[guildId] = guildName;
    } while (result->NextRow());

    for (auto it = dbGuilds.begin(); it != dbGuilds.end(); it++)
    {
        uint32 guildId = it->first;
        GuildCache cache;
        cache.name = it->second;
        cache.maxMembers = sPlayerbotAIConfig.RandomBotGuildSizeMax;

        Guild* guild = sGuildMgr ->GetGuildById(guildId);
        if (!guild)
            continue;

        cache.memberCount = guild->GetMemberCount();
        ObjectGuid leaderGuid = guild->GetLeaderGUID();
        CharacterCacheEntry const* leaderEntry = sCharacterCache->GetCharacterCacheByGuid(leaderGuid);
        uint32 leaderAccount = leaderEntry->AccountId;
        cache.hasRealPlayer = !(sPlayerbotAIConfig.IsInRandomAccountList(leaderAccount));
        cache.faction = Player::TeamIdForRace(leaderEntry->Race);
        if (cache.memberCount == 0)
            cache.status = 0; // empty
        else if (cache.memberCount < cache.maxMembers)
            cache.status = 1; // partially filled
        else
            cache.status = 2; // full

        _guildCache.insert_or_assign(guildId, cache);
        for (auto& it : _guildNames)
        {
            if (it.first == cache.name)
            {
                it.second = false;
                break;
            }
        }
    }
}

void PlayerbotGuildMgr::DeleteRandomBotGuilds()
{
    LOG_INFO("playerbots", "Deleting randombot guilds...");
    std::vector<uint32> guildsToDisband;

    if (QueryResult result = CharacterDatabase.Query("SELECT guildid, leaderguid FROM guild"))
    {
        do
        {
            Field* fields = result->Fetch();
            uint32 guildId = fields[0].Get<uint32>();
            ObjectGuid leader = ObjectGuid::Create<HighGuid::Player>(fields[1].Get<uint32>());

            // The leader's account is checked instead of the 'add' event or anything else that depends on the
            // bot being online.
            if (sPlayerbotAIConfig.IsInRandomAccountList(sCharacterCache->GetCharacterAccountIdByGuid(leader)))
                guildsToDisband.push_back(guildId);
        } while (result->NextRow());
    }

    for (uint32 guildId : guildsToDisband)
    {
        if (Guild* guild = sGuildMgr->GetGuildById(guildId))
            guild->Disband();
    }
    LOG_INFO("playerbots", "Randombot guilds deleted");
}

bool PlayerbotGuildMgr::IsRealGuild(Player* bot)
{
    if (!bot)
        return false;
    uint32 guildId = bot->GetGuildId();
    if (!guildId)
        return false;

    return IsRealGuild(guildId);
}

bool PlayerbotGuildMgr::IsRealGuild(uint32 guildId)
{
    if (!guildId)
        return false;

    auto it = _guildCache.find(guildId);
    if (it == _guildCache.end())
        return false;

    // A "real guild" is one whose leader's account is not in the bot accounts list.
    // Guild membership by real players does not affect this, only the leader's account type does.
    return it->second.hasRealPlayer;
}

void PlayerbotGuildMgr::UpdateOnlineRealMembers(uint32 diff)
{
    _onlineRealMembersTimer += diff;
    if (_onlineRealMembersTimer < IN_MILLISECONDS)
        return;

    uint32 addsBefore;
    {
        std::lock_guard<std::mutex> lock(_onlineRealMembersLock);
        addsBefore = _onlineRealMembersAdds;
    }

    // Built outside the lock readers take: the world thread walks every player here, the map threads only copy one
    // guild's short list per bot guild message. Every connected player counts, in the world or not (a loading screen):
    // Guild::BroadcastToGuild reached them all.
    std::unordered_map<uint32, std::vector<ObjectGuid>> members;
    {
        std::shared_lock<std::shared_mutex> lock(*HashMapHolder<Player>::GetLock());
        for (auto const& [guid, player] : ObjectAccessor::GetPlayers())
        {
            if (!player)
                continue;

            WorldSession const* session = player->GetSession();
            if (!session || session->IsBot())
                continue;

            if (uint32 const guildId = player->GetGuildId())
                members[guildId].push_back(guid);
        }
    }

    std::lock_guard<std::mutex> lock(_onlineRealMembersLock);
    // A player added while this list was built may be missing from it: keep the current list and build again
    if (_onlineRealMembersAdds != addsBefore)
        return;

    _onlineRealMembers.swap(members);
    _onlineRealMembersTimer = 0;
}

void PlayerbotGuildMgr::AddOnlineRealMember(uint32 guildId, ObjectGuid guid)
{
    if (!guildId)
        return;

    std::lock_guard<std::mutex> lock(_onlineRealMembersLock);
    ++_onlineRealMembersAdds;
    std::vector<ObjectGuid>& members = _onlineRealMembers[guildId];
    if (std::find(members.begin(), members.end(), guid) == members.end())
        members.push_back(guid);
}

std::vector<ObjectGuid> PlayerbotGuildMgr::GetOnlineRealMembers(uint32 guildId) const
{
    std::lock_guard<std::mutex> lock(_onlineRealMembersLock);
    auto const itr = _onlineRealMembers.find(guildId);
    return itr != _onlineRealMembers.end() ? itr->second : std::vector<ObjectGuid>();
}

class BotGuildCacheWorldScript : public WorldScript
{
    public:

        BotGuildCacheWorldScript() : WorldScript("BotGuildCacheWorldScript"), _validateTimer(0){}

        void OnUpdate(uint32 diff) override
        {
            PlayerbotGuildMgr::instance().UpdateOnlineRealMembers(diff);

            _validateTimer += diff;

            if (_validateTimer >= _validateInterval) // Validate every hour
            {
                _validateTimer = 0;
                PlayerbotGuildMgr::instance().ValidateGuildCache();
                LOG_INFO("playerbots", "Scheduled guild cache validation");
            }
        }

    private:
        uint32 _validateInterval = HOUR*IN_MILLISECONDS;
        uint32 _validateTimer;
};

// A real player who logs in or joins a guild hears bots' guild chat from that moment, as with the member walk of
// Guild::BroadcastToGuild, not only after the next rebuild.
class BotGuildRealMemberLoginScript : public PlayerScript
{
public:
    BotGuildRealMemberLoginScript() : PlayerScript("BotGuildRealMemberLoginScript", {PLAYERHOOK_ON_LOGIN}) {}

    void OnPlayerLogin(Player* player) override
    {
        if (player && player->GetSession() && !player->GetSession()->IsBot())
            PlayerbotGuildMgr::instance().AddOnlineRealMember(player->GetGuildId(), player->GetGUID());
    }
};

class BotGuildRealMemberJoinScript : public GuildScript
{
public:
    BotGuildRealMemberJoinScript() : GuildScript("BotGuildRealMemberJoinScript", {GUILDHOOK_ON_ADD_MEMBER}) {}

    void OnAddMember(Guild* guild, Player* player, uint8& /*plRank*/) override
    {
        if (guild && player && player->GetSession() && !player->GetSession()->IsBot())
            PlayerbotGuildMgr::instance().AddOnlineRealMember(guild->GetId(), player->GetGUID());
    }
};

void PlayerBotsGuildValidationScript()
{
    new BotGuildCacheWorldScript();
    new BotGuildRealMemberLoginScript();
    new BotGuildRealMemberJoinScript();
}
