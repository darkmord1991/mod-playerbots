/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONMULTIPLIERS_H
#define PLAYERBOTS_CATACOMMONMULTIPLIERS_H

#include "Multiplier.h"

class CataRunOutMultiplier : public Multiplier
{
public:
    CataRunOutMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "cata run out") {}
    float GetValue(Action* action) override;
};

class CataSafeZoneMultiplier : public Multiplier
{
public:
    CataSafeZoneMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "cata safe zone") {}
    float GetValue(Action* action) override;
};

class CataPriorityAddMultiplier : public Multiplier
{
public:
    CataPriorityAddMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "cata priority add") {}
    float GetValue(Action* action) override;
};

class CataBossDragMultiplier : public Multiplier
{
public:
    CataBossDragMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "cata boss drag") {}
    float GetValue(Action* action) override;
};

#endif
