/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetTriggers.h"
#include "DCPetRules.h"
#include "DCPetWaitValue.h"
#include "PetState.h"
#include "Playerbots.h"
#include "SpellHistory.h"
#include "SpellMgr.h"

namespace
{
enum LastingPetSpells : uint32
{
    SPELL_RAISE_DEAD = 46584,
    SPELL_RAISE_DEAD_WITHOUT_CORPSE = 48289,
    SPELL_MASTER_OF_GHOULS = 52143,
    SPELL_SUMMON_WATER_ELEMENTAL = 31687,
    SPELL_GLYPH_OF_ETERNAL_WATER = 70937
};

constexpr uint32 ITEM_CORPSE_DUST = 37201;

// There is seldom a corpse before a fight. Then a ghoul costs corpse dust, except with a glyph.
bool CanRaiseWithoutCorpse(Player* bot)
{
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(SPELL_RAISE_DEAD_WITHOUT_CORPSE);
    return bot->HasItemCount(ITEM_CORPSE_DUST) || (spellInfo && bot->CanNoReagentCast(spellInfo));
}
}  // namespace

bool DCStandByForPetTrigger::IsActive() { return AI_VALUE(DCPetWait&, "dc pet wait").IsStandingBy(bot); }

bool DCPetBeforeFightTrigger::IsActive()
{
    bool const isMage = bot->getClass() == CLASS_MAGE;
    if (!bot->HasAura(isMage ? SPELL_GLYPH_OF_ETERNAL_WATER : SPELL_MASTER_OF_GHOULS))
        return false;

    DarkChaos::PetState const state = DarkChaos::GetPetState(bot);
    if (state != DarkChaos::PetState::NotOut && state != DarkChaos::PetState::None)
        return false;

    uint32 const spellId = isMage ? SPELL_SUMMON_WATER_ELEMENTAL : SPELL_RAISE_DEAD;
    return !bot->IsMounted() && bot->HasSpell(spellId) && !bot->GetSpellHistory()->HasCooldown(spellId) &&
           (isMage || CanRaiseWithoutCorpse(bot)) && DCPetRules::IsRestoreOn(bot);
}

// The non-combat strategy uses the same "new pet" object, so each pet is reported one time, in or out of combat.
bool DCNewPetInFightTrigger::IsActive()
{
    return DCPetRules::IsRestoreOn(bot) && context->GetTrigger("new pet")->IsActive();
}

bool DCHasPetInFightTrigger::IsActive()
{
    return DCPetRules::IsRestoreOn(bot) && context->GetTrigger("has pet")->IsActive();
}
