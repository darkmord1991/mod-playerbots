/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONSTRATEGY_H
#define PLAYERBOTS_MOPCOMMONSTRATEGY_H

#include "Strategy.h"

// One class for all `mop-*` strategies: the rows in Rules/ select the moves per map.
class MopDungeonCommonStrategy : public Strategy
{
public:
    MopDungeonCommonStrategy(PlayerbotAI* botAI, std::string const name) : Strategy(botAI), _name(name) {}
    std::string const getName() override { return _name; }
    void InitTriggers(std::vector<TriggerNode*>& triggers) override;
    void InitMultipliers(std::vector<Multiplier*>& multipliers) override;
    bool HasTargetExclusions() const override;
    void AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type) override;

private:
    std::string const _name;
};

#endif
