/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONTRIGGERS_H
#define PLAYERBOTS_CATACOMMONTRIGGERS_H

#include "Trigger.h"

class CataHazardNearTrigger : public Trigger
{
public:
    CataHazardNearTrigger(PlayerbotAI* botAI) : Trigger(botAI, "cata hazard near") {}
    bool IsActive() override;
};

class CataRunOutTrigger : public Trigger
{
public:
    CataRunOutTrigger(PlayerbotAI* botAI) : Trigger(botAI, "cata run out") {}
    bool IsActive() override;
};

class CataSafeZoneTrigger : public Trigger
{
public:
    CataSafeZoneTrigger(PlayerbotAI* botAI) : Trigger(botAI, "cata safe zone") {}
    bool IsActive() override;
};

class CataPriorityAddTrigger : public Trigger
{
public:
    CataPriorityAddTrigger(PlayerbotAI* botAI) : Trigger(botAI, "cata priority add") {}
    bool IsActive() override;
};

class CataBossDragTrigger : public Trigger
{
public:
    CataBossDragTrigger(PlayerbotAI* botAI) : Trigger(botAI, "cata boss drag") {}
    bool IsActive() override;
};

#endif
