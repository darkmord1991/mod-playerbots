/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CataCommonStrategy.h"

#include "CataCommonMultipliers.h"

void CataDungeonCommonStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("cata safe zone", {NextAction("cata enter safe zone", ACTION_EMERGENCY + 6)}));
    triggers.push_back(new TriggerNode("cata run out", {NextAction("cata run out", ACTION_EMERGENCY + 5)}));
    triggers.push_back(new TriggerNode("cata hazard near", {NextAction("cata avoid hazard", ACTION_EMERGENCY + 4)}));
    triggers.push_back(new TriggerNode("cata boss drag", {NextAction("cata drag boss", ACTION_EMERGENCY + 3)}));
    triggers.push_back(new TriggerNode("cata priority add", {NextAction("cata attack priority add", ACTION_RAID + 1)}));
}

void CataDungeonCommonStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new CataRunOutMultiplier(botAI));
    multipliers.push_back(new CataSafeZoneMultiplier(botAI));
    multipliers.push_back(new CataPriorityAddMultiplier(botAI));
    multipliers.push_back(new CataBossDragMultiplier(botAI));
}
