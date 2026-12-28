/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCWarlockPet.h"
#include "DCPetRules.h"
#include "PetState.h"
#include "Playerbots.h"
#include "SpellHistory.h"

namespace
{
constexpr uint32 SPELL_FEL_DOMINATION = 18708;

// Health Funnel costs the time for own spells: at 40% the fights got 3% longer and just as many warlocks died.
constexpr float DEMON_LOW_HEALTH_PCT = 20.0f;
constexpr float FUNNEL_MIN_HEALTH_PCT = 70.0f;

struct Demon
{
    char const* strategy;
    char const* spell;
    uint32 spellId;
};

// The same order as the alternatives in GenericWarlockNonCombatStrategy.
constexpr Demon DEMONS[] = {{"felguard", "summon felguard", 30146},
                            {"felhunter", "summon felhunter", 691},
                            {"succubus", "summon succubus", 712},
                            {"voidwalker", "summon voidwalker", 697},
                            {"imp", "summon imp", 688}};

char const* FindDemonSpell(PlayerbotAI* botAI, Player* bot)
{
    bool wanted = false;
    for (Demon const& demon : DEMONS)
    {
        wanted = wanted || botAI->HasStrategy(demon.strategy, BOT_STATE_NON_COMBAT);
        if (wanted && bot->HasSpell(demon.spellId))
            return demon.spell;
    }

    return nullptr;
}
}  // namespace

bool DCDemonLostInFightTrigger::IsActive()
{
    DarkChaos::PetState const state = DarkChaos::GetPetState(bot);
    if (state != DarkChaos::PetState::Dead && state != DarkChaos::PetState::NotOut)
        return false;

    bool const canSummon =
        bot->HasAura(SPELL_FEL_DOMINATION) ||
        (bot->HasSpell(SPELL_FEL_DOMINATION) && !bot->GetSpellHistory()->HasCooldown(SPELL_FEL_DOMINATION));
    return canSummon && !bot->IsMounted() && DCPetRules::IsRestoreOn(bot);
}

bool DCResummonDemonAction::isUseful()
{
    if (!bot->HasAura(SPELL_FEL_DOMINATION))
        return false;

    char const* demonSpell = FindDemonSpell(botAI, bot);
    if (!demonSpell)
        return false;

    spell = demonSpell;
    return DCPetRestoreAction::isUseful();
}

bool DCDemonLowHealthTrigger::IsActive()
{
    Pet* pet = bot->GetPet();
    if (!pet || !pet->IsAlive() || pet->GetHealthPct() >= DEMON_LOW_HEALTH_PCT)
        return false;

    Unit* victim = pet->GetVictim();
    return victim && victim->GetHealthPct() > pet->GetHealthPct() && bot->GetHealthPct() >= FUNNEL_MIN_HEALTH_PCT &&
           bot->getAttackers().empty() && DCPetRules::IsRestoreOn(bot);
}
