/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "GenericHunterNonCombatStrategy.h"
#include "DCPetBeforePullMultiplier.h"
#include "Playerbots.h"

GenericHunterNonCombatStrategy::GenericHunterNonCombatStrategy(PlayerbotAI* botAI) : NonCombatStrategy(botAI)
{
    // No custom ActionNodeFactory needed
}

void GenericHunterNonCombatStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    NonCombatStrategy::InitTriggers(triggers);

    triggers.push_back(new TriggerNode("trueshot aura", { NextAction("trueshot aura", 2.0f) }));
    triggers.push_back(new TriggerNode("often", { NextAction("apply stone", 1.0f),
                                                  NextAction("apply oil", 1.0f) }));
    triggers.push_back(new TriggerNode("low ammo", { NextAction("say::low ammo", ACTION_NORMAL) }));
    triggers.push_back(new TriggerNode("no track", { NextAction("track humanoids", ACTION_NORMAL) }));
    triggers.push_back(new TriggerNode("no ammo", { NextAction("equip upgrades packet action", ACTION_HIGH + 1) }));
}

void HunterPetStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("no pet", { NextAction("call pet", 60.0f) }));
    triggers.push_back(new TriggerNode("has pet", { NextAction("toggle pet spell", 60.0f) }));
    triggers.push_back(new TriggerNode("new pet", { NextAction("set pet stance", 60.0f),
                                                    NextAction("toggle pet spell", 60.0f) }));
    triggers.push_back(new TriggerNode("pet not happy", { NextAction("feed pet", 60.0f) }));
    triggers.push_back(new TriggerNode("hunters pet medium health", { NextAction("mend pet", 60.0f) }));
    triggers.push_back(new TriggerNode("hunters pet dead", { NextAction("revive pet", 60.0f) }));
    // DarkChaos: below the casts that bring the pet back, above quests, loot and travel
    triggers.push_back(new TriggerNode("dc stand by for pet", { NextAction("dc stand by for pet", ACTION_HIGH + 2) }));
    // DarkChaos: random bots show their stabled pets too
    triggers.push_back(new TriggerNode("dc change pet", { NextAction("dc change pet", ACTION_HIGH + 2) }));
    triggers.push_back(new TriggerNode("dc pet talents", { NextAction("dc pet talents", ACTION_HIGH + 2) }));
    // DarkChaos: a fed pet has a bonus for an hour
    triggers.push_back(new TriggerNode("dc pet not fed", { NextAction("dc feed pet", ACTION_HIGH + 2) }));
}

void HunterPetStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new DCPetBeforePullMultiplier(botAI));
}
