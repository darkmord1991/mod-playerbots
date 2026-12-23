/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONTRIGGERS_H
#define PLAYERBOTS_MOPCOMMONTRIGGERS_H

#include "Trigger.h"

// Active while the value of this name holds a unit: the values already look at the bot's own position and role.
class MopGuidTrigger : public Trigger
{
public:
    MopGuidTrigger(PlayerbotAI* botAI, std::string const name, std::string const value)
        : Trigger(botAI, name), _value(value)
    {
    }

    bool IsActive() override;

private:
    std::string const _value;
};

class MopRunOutTrigger : public Trigger
{
public:
    MopRunOutTrigger(PlayerbotAI* botAI) : Trigger(botAI, "mop run out") {}
    bool IsActive() override;
};

class MopSafeZoneTrigger : public Trigger
{
public:
    MopSafeZoneTrigger(PlayerbotAI* botAI) : Trigger(botAI, "mop safe zone") {}
    bool IsActive() override;
};

class MopTankSpotTrigger : public Trigger
{
public:
    MopTankSpotTrigger(PlayerbotAI* botAI) : Trigger(botAI, "mop tank spot") {}
    bool IsActive() override;
};

class MopSpecialSpotTrigger : public Trigger
{
public:
    MopSpecialSpotTrigger(PlayerbotAI* botAI) : Trigger(botAI, "mop special spot") {}
    bool IsActive() override;
};

class MopPriorityAddTrigger : public Trigger
{
public:
    MopPriorityAddTrigger(PlayerbotAI* botAI) : Trigger(botAI, "mop priority add") {}
    bool IsActive() override;
};

#endif
