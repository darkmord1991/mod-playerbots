/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCWARLOCKPET_H
#define PLAYERBOTS_DCWARLOCKPET_H

#include "DCPetRestoreAction.h"
#include "GenericSpellActions.h"
#include "Trigger.h"

// In a fight: the demon is gone, and Fel Domination makes a new one possible (half the cast time and mana).
class DCDemonLostInFightTrigger : public Trigger
{
public:
    DCDemonLostInFightTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc demon lost in fight") {}

    bool IsActive() override;
};

// Summons the demon of the bot's non-combat strategy, or the next one it knows. Only under Fel Domination.
class DCResummonDemonAction : public DCPetRestoreAction
{
public:
    DCResummonDemonAction(PlayerbotAI* botAI)
        : DCPetRestoreAction(botAI, "dc resummon demon", DCPetMonitor::Restore::Summon)
    {
    }

    bool isUseful() override;
};

// In a fight: the demon loses against its target, and the bot has health to give.
class DCDemonLowHealthTrigger : public Trigger
{
public:
    DCDemonLowHealthTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc demon low health", IN_MILLISECONDS) {}

    bool IsActive() override;
};

class CastHealthFunnelAction : public CastAuraSpellAction
{
public:
    CastHealthFunnelAction(PlayerbotAI* botAI) : CastAuraSpellAction(botAI, "health funnel") {}

    std::string const GetTargetName() override { return "pet target"; }
};

#endif
