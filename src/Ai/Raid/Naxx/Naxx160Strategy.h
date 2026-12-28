/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_NAXX160STRATEGY_H
#define PLAYERBOTS_NAXX160STRATEGY_H

#include "MopCommonStrategy.h"

// Naxxramas of level 160 (map 2921). The rows in MopCommon/Rules/VanillaRulesNaxxramas.cpp, and from the raid of level
// 80 the dances that need more than a row. Its other moves do not fit: these bosses are not the same fights any more.
class RaidNaxx160Strategy : public MopDungeonCommonStrategy
{
public:
    RaidNaxx160Strategy(PlayerbotAI* botAI) : MopDungeonCommonStrategy(botAI, "naxx160") {}
    void InitTriggers(std::vector<TriggerNode*>& triggers) override;
    void InitMultipliers(std::vector<Multiplier*>& multipliers) override;
};

#endif
