/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCWorldQuests.h"

#include <cmath>
#include <unordered_map>

#include "DatabaseEnv.h"
#include "DBCStores.h"
#include "DCQuestSpawnIndex.h"
#include "Log.h"
#include "MapMgr.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "Timer.h"
#include "Unit.h"
#include "World.h"
#include "WorldConfig.h"

namespace
{
constexpr uint8 LAST_KIND_FOR_BOTS = 1;             // dc_world_quest.kind: 0 a field, 1 WANTED, 2 DANGER, 3-6 assault
constexpr float NEAR_RANGE = 1500.0f;               // bots work on goals up to this far away
constexpr float ZONE_RANGE = 3500.0f;               // and on world quests up to this far, in their own zone
constexpr float SCOUT_DISTANCE = 5.0f;

struct QuestField
{
    uint32 mapId;
    uint32 zoneId;
    Position middle;
};

struct Scout
{
    uint32 faction;
    WorldLocation spot;
    std::vector<Quest const*> quests;
};

std::unordered_map<uint32, QuestField> Fields;                  // quest -> where it is done
std::unordered_map<uint32, std::vector<Scout>> Scouts;          // map -> its scouts

void LoadFields()
{
    QueryResult result = WorldDatabase.Query(
        "SELECT quest, map, x, y, z FROM dc_world_quest WHERE radius > 0 AND kind <= {}", LAST_KIND_FOR_BOTS);
    if (!result)
        return;

    do
    {
        Field* fields = result->Fetch();
        uint32 const questId = fields[0].Get<uint32>();
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest || !quest->IsDaily() || quest->GetRequiredSkill())
            continue;

        QuestField& field = Fields[questId];
        field.mapId = fields[1].Get<uint16>();
        field.middle.Relocate(fields[2].Get<float>(), fields[3].Get<float>(), fields[4].Get<float>());
        field.zoneId = sMapMgr->GetZoneId(PHASEMASK_NORMAL, field.mapId, field.middle.GetPositionX(),
            field.middle.GetPositionY(), field.middle.GetPositionZ());
    } while (result->NextRow());
}

// The quests a creature gives whose field a bot reaches from there.
std::vector<Quest const*> QuestsAt(CreatureData const& data)
{
    std::vector<Quest const*> quests;
    uint32 zoneId = 0;
    auto const [first, last] = sObjectMgr->GetCreatureQuestRelationBounds(data.id);
    for (auto itr = first; itr != last; ++itr)
    {
        auto const field = Fields.find(itr->second);
        if (field == Fields.end() || field->second.mapId != data.mapid)
            continue;

        if (!zoneId)
            zoneId = sMapMgr->GetZoneId(PHASEMASK_NORMAL, data.mapid, data.posX, data.posY, data.posZ);

        float const distance = field->second.middle.GetExactDist2d(data.posX, data.posY);
        if (distance < NEAR_RANGE || (distance < ZONE_RANGE && field->second.zoneId == zoneId))
            quests.push_back(sObjectMgr->GetQuestTemplate(itr->second));
    }

    return quests;
}

void LoadScouts()
{
    for (auto const& [guid, data] : sObjectMgr->GetAllCreatureData())
    {
        std::vector<Quest const*> quests = QuestsAt(data);
        CreatureTemplate const* creature = quests.empty() ? nullptr : sObjectMgr->GetCreatureTemplate(data.id);
        if (!creature)
            continue;

        Scout scout;
        scout.faction = creature->faction;
        scout.spot = WorldLocation(data.mapid, data.posX + std::cos(data.orientation) * SCOUT_DISTANCE,
            data.posY + std::sin(data.orientation) * SCOUT_DISTANCE, data.posZ + 0.5f,
            Position::NormalizeOrientation(data.orientation + float(M_PI)));
        scout.quests = std::move(quests);
        Scouts[data.mapid].push_back(std::move(scout));
    }
}

bool HasQuestFor(Player* bot, Scout const& scout)
{
    int32 const lowLevelDiff = sWorld->getIntConfig(CONFIG_QUEST_LOW_LEVEL_HIDE_DIFF);
    for (Quest const* quest : scout.quests)
    {
        if (bot->GetLevel() < quest->GetMinLevel() ||
            (lowLevelDiff >= 0 && int32(bot->GetLevel()) > bot->GetQuestLevel(quest) + lowLevelDiff))
            continue;

        // The skip list too: some fields can only be reached by air.
        if (DCQuestSpawnIndex::IsPlayable(quest->GetQuestId(), scout.spot.GetMapId()) &&
            bot->GetQuestStatus(quest->GetQuestId()) == QUEST_STATUS_NONE && bot->CanTakeQuest(quest, false) &&
            bot->CanAddQuest(quest, false))
            return true;
    }

    return false;
}
}  // namespace

void DCWorldQuests::Init()
{
    uint32 const start = getMSTime();
    Fields.clear();
    Scouts.clear();

    LoadFields();
    if (!Fields.empty())
        LoadScouts();

    std::size_t scouts = 0;
    for (auto const& [mapId, list] : Scouts)
        scouts += list.size();

    LOG_INFO("playerbots", "World quests: {} for bots, {} scouts give them, in {} ms", Fields.size(), scouts,
        GetMSTimeDiffToNow(start));
}

bool DCWorldQuests::IsForBots(uint32 questId)
{
    return Fields.contains(questId);
}

bool DCWorldQuests::IsInReach(Player const* bot, uint32 questId)
{
    auto const field = Fields.find(questId);
    if (field == Fields.end() || field->second.mapId != bot->GetMapId())
        return false;

    float const distance = bot->GetDistance2d(field->second.middle.GetPositionX(), field->second.middle.GetPositionY());
    if (distance < NEAR_RANGE)
        return true;

    return distance < ZONE_RANGE &&
           (field->second.zoneId == bot->GetZoneId() || bot->GetQuestStatus(questId) != QUEST_STATUS_NONE);
}

std::vector<WorldLocation> DCWorldQuests::GetScouts(Player* bot, uint32 mapId)
{
    std::vector<WorldLocation> spots;
    auto const itr = Scouts.find(mapId);
    if (itr == Scouts.end())
        return spots;

    for (Scout const& scout : itr->second)
    {
        FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(scout.faction);
        if (faction && Unit::GetFactionReactionTo(bot->GetFactionTemplateEntry(), faction) <= REP_UNFRIENDLY)
            continue;

        if (HasQuestFor(bot, scout))
            spots.push_back(scout.spot);
    }

    return spots;
}
