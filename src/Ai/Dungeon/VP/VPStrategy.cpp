/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VPStrategy.h"

#include "VPMultipliers.h"

void CataDungeonVPStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Asaad
    triggers.push_back(
        new TriggerNode("vp asaad grounding field", {NextAction("vp asaad grounding field", ACTION_EMERGENCY + 5)}));
    triggers.push_back(new TriggerNode("vp skyfall star", {NextAction("vp attack skyfall star", ACTION_RAID + 1)}));

    // Grand Vizier Ertan
    triggers.push_back(
        new TriggerNode("vp ertan contraction", {NextAction("vp ertan step out", ACTION_EMERGENCY + 4)}));
    triggers.push_back(new TriggerNode("vp ertan too far", {NextAction("vp ertan move in", ACTION_RAID + 3)}));

    // Altairus
    triggers.push_back(
        new TriggerNode("vp altairus reposition", {NextAction("vp altairus reposition", ACTION_RAID + 2)}));
}

void CataDungeonVPStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new VPErtanContractionMultiplier(botAI));
    multipliers.push_back(new VPAsaadGroundingMultiplier(botAI));
    multipliers.push_back(new VPSkyfallStarMultiplier(botAI));
}
