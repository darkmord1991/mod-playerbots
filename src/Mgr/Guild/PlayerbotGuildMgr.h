/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_PLAYERBOTGUILDMGR_H
#define PLAYERBOTS_PLAYERBOTGUILDMGR_H

#include "Guild.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include <mutex>
#include <unordered_map>
#include <vector>

class PlayerbotGuildMgr
{
public:
    static PlayerbotGuildMgr& instance()
    {
        static PlayerbotGuildMgr instance;

        return instance;
    }

    void Init();
    std::string AssignToGuild(Player* player);
    void LoadGuildNames();
    void ValidateGuildCache();
    void ResetGuildCache();
    bool CreateGuild(Player* player, std::string guildName);
    void OnGuildUpdate  (Guild* guild);
    bool SetGuildEmblem(uint32 guildId);
    void DeleteRandomBotGuilds();
    bool IsRealGuild(uint32 guildId);
    bool IsRealGuild(Player* bot);

    // The connected real (non-bot) players of every guild. A bot's guild chat goes to these players only
    // (PlayerbotAI::SayToGuild), so it never needs to walk a guild's member list. A player is added the moment they
    // log in or join (AddOnlineRealMember); the world thread rebuilds the whole list once a second to drop the ones
    // who left, and the sender checks each player again anyway.
    void UpdateOnlineRealMembers(uint32 diff);
    void AddOnlineRealMember(uint32 guildId, ObjectGuid guid);
    std::vector<ObjectGuid> GetOnlineRealMembers(uint32 guildId) const;

private:
    PlayerbotGuildMgr() = default;
    ~PlayerbotGuildMgr() = default;

    PlayerbotGuildMgr(PlayerbotGuildMgr const&) = delete;
    PlayerbotGuildMgr& operator=(PlayerbotGuildMgr const&) = delete;

    PlayerbotGuildMgr(PlayerbotGuildMgr&&) = delete;
    PlayerbotGuildMgr& operator=(PlayerbotGuildMgr&&) = delete;

    std::unordered_map<std::string, bool> _guildNames;

    struct GuildCache
    {
        std::string name;
        uint8 status;
        uint32 maxMembers = 0;
        uint32 memberCount = 0;
        uint8 faction = 0;
        bool hasRealPlayer = false;
    };
    std::unordered_map<uint32 , GuildCache> _guildCache;
    std::vector<std::string> _shuffled_guild_keys;

    mutable std::mutex _onlineRealMembersLock;
    std::unordered_map<uint32, std::vector<ObjectGuid>> _onlineRealMembers; // guild id -> its real players online
    uint32 _onlineRealMembersTimer = 0;
    uint32 _onlineRealMembersAdds = 0; // AddOnlineRealMember calls, so a rebuild never drops one made meanwhile
};

void PlayerBotsGuildValidationScript();

#endif
