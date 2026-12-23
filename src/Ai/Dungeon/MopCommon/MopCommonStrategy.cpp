/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonStrategy.h"

#include "MopCommonMultipliers.h"

void MopDungeonCommonStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("mop hold fire", {NextAction("mop hold fire", ACTION_EMERGENCY + 8)}));
    triggers.push_back(new TriggerNode("mop safe zone", {NextAction("mop enter safe zone", ACTION_EMERGENCY + 7)}));
    triggers.push_back(
        new TriggerNode("mop special spot", {NextAction("mop special spot", ACTION_EMERGENCY + 6.5f)}));
    triggers.push_back(new TriggerNode("mop cone", {NextAction("mop leave cone", ACTION_EMERGENCY + 6)}));
    triggers.push_back(new TriggerNode("mop run out", {NextAction("mop run out", ACTION_EMERGENCY + 5)}));
    triggers.push_back(new TriggerNode("mop hazard near", {NextAction("mop avoid hazard", ACTION_EMERGENCY + 4)}));
    triggers.push_back(new TriggerNode("mop spread", {NextAction("mop spread", ACTION_EMERGENCY + 3)}));
    triggers.push_back(new TriggerNode("mop tank spot", {NextAction("mop tank spot", ACTION_EMERGENCY + 2)}));
    triggers.push_back(new TriggerNode("mop use object", {NextAction("mop use object", ACTION_EMERGENCY + 1)}));
    triggers.push_back(new TriggerNode("mop loose group", {NextAction("mop loose group", ACTION_RAID + 2)}));
    triggers.push_back(new TriggerNode("mop priority add", {NextAction("mop attack priority add", ACTION_RAID + 1)}));
}

void MopDungeonCommonStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new MopMovementMultiplier(botAI));
    multipliers.push_back(new MopTargetMultiplier(botAI));
}
