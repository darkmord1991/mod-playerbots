/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetRules.h"
#include "Group.h"
#include "HalfTest.h"
#include "Map.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"

namespace
{
bool HasOtherTankNear(Player* bot, Group* group)
{
    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        Player* member = ref->GetSource();
        if (member && member != bot && member->IsAlive() &&
            bot->IsWithinDistInMap(member, sPlayerbotAIConfig.SightDistance) && PlayerbotAI::IsTank(member))
            return true;
    }

    return false;
}
}  // namespace

bool DCPetRules::IsRestoreOn(Player const* bot)
{
    return !DarkChaos::IsRuleOff(DarkChaos::HalfTestRule::BotPetRestore, bot->GetGUID().GetCounter());
}

bool DCPetRules::WantsTaunts(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!group)
        return true;

    // In a dungeon also without a living tank, or the taunts come on when the tank dies.
    if (bot->GetMap()->IsDungeon())
        return false;

    return !IsRestoreOn(bot) || bot->GetMap()->Instanceable() || !HasOtherTankNear(bot, group);
}
