/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPMULTIPLIERS_H
#define PLAYERBOTS_VPMULTIPLIERS_H

#include "Multiplier.h"

class VPErtanContractionMultiplier : public Multiplier
{
public:
    VPErtanContractionMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "vp ertan contraction") {}
    float GetValue(Action* action) override;
};

class VPAsaadGroundingMultiplier : public Multiplier
{
public:
    VPAsaadGroundingMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "vp asaad grounding") {}
    float GetValue(Action* action) override;
};

class VPSkyfallStarMultiplier : public Multiplier
{
public:
    VPSkyfallStarMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "vp skyfall star") {}
    float GetValue(Action* action) override;
};

#endif
