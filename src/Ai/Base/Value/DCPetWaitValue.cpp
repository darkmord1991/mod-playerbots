/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetWaitValue.h"
#include "DCPetMonitor.h"
#include "DCPetRules.h"
#include "Map.h"
#include "PetState.h"
#include "Player.h"
#include "Playerbots.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include <algorithm>

namespace
{
constexpr uint32 MAX_WAIT_MS = 30 * IN_MILLISECONDS;
constexpr uint32 PAUSE_MS = 10 * MINUTE * IN_MILLISECONDS;

// Longer than the cast that brings the pet back (10 s), because the AI does not run during a cast. A longer gap
// shows that something else, such as a fight, ended the wait.
constexpr uint32 MAX_GAP_MS = 15 * IN_MILLISECONDS;

// The pet of a rider needs a moment to come back after the bot got off. After that time the bot pulls without it.
constexpr uint32 MAX_GET_OFF_MS = 4 * IN_MILLISECONDS;
constexpr uint32 GET_OFF_PAUSE_MS = MINUTE * IN_MILLISECONDS;

constexpr float MAX_HEIGHT_ON_GROUND = 3.0f;

enum RestoreSpells : uint32
{
    SPELL_CALL_PET = 883,
    SPELL_REVIVE_PET = 982,
    SPELL_SUMMON_IMP = 688
};

// A pet that a mount, a vehicle or a flight put away comes back by itself.
bool IsPetMissing(Player const* bot)
{
    DarkChaos::PetState const state = DarkChaos::GetPetState(bot);
    return state == DarkChaos::PetState::Dead || state == DarkChaos::PetState::NotOut;
}

// The spell that brings the missing pet back, nullptr if the bot does not know it.
SpellInfo const* GetRestoreSpell(Player const* bot)
{
    uint32 spellId = 0;
    if (bot->getClass() == CLASS_HUNTER)
        spellId = DarkChaos::GetPetState(bot) == DarkChaos::PetState::Dead ? SPELL_REVIVE_PET : SPELL_CALL_PET;
    else if (PetStable const* stable = bot->GetPetStable())
    {
        // A demon that the bot setup created has no spell. All summons cost about the same, so ask for the first.
        PetStable::PetInfo const& demon = stable->CurrentPet ? *stable->CurrentPet : stable->UnslottedPets.front();
        spellId = demon.CreatedBySpellId ? demon.CreatedBySpellId : uint32(SPELL_SUMMON_IMP);
    }

    return spellId && bot->HasSpell(spellId) ? sSpellMgr->GetSpellInfo(spellId) : nullptr;
}

bool HasPowerFor(Player const* bot, SpellInfo const* spellInfo)
{
    return int32(bot->GetPower(Powers(spellInfo->PowerType))) >=
           spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask());
}

// Without the cheat a bot can be out of water.
bool CanDrink(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    return botAI && botAI->HasCheat(BotCheatMask::food);
}

// A bot on a flying mount has the flying flag on the ground too.
bool IsInAir(Player* bot)
{
    if (!bot->IsFlying())
        return false;

    float const z = bot->GetPositionZ();
    return z - bot->GetMapWaterOrGroundLevel(bot->GetPositionX(), bot->GetPositionY(), z) > MAX_HEIGHT_ON_GROUND;
}

bool CanWait(Player* bot)
{
    return DCPetRules::IsRestoreOn(bot) && !bot->IsInCombat() && !bot->duel && !bot->GetVehicle() &&
           !bot->IsInFlight() && !bot->GetMap()->Instanceable() && !IsInAir(bot);
}
}  // namespace

bool DCPetWait::HoldPull(Player* bot)
{
    uint32 const now = std::max(getMSTime(), 1u);
    if (bot->IsMounted() && DarkChaos::GetPetState(bot) == DarkChaos::PetState::PutAway && CanWait(bot) &&
        (!_getOffMs || getMSTimeDiff(_getOffMs, now) >= GET_OFF_PAUSE_MS))
        _getOffMs = now;

    if (IsGettingOff(bot, now))
        return true;

    if (!IsPetMissing(bot))
    {
        End();
        return false;
    }

    return CanWait(bot) && GetRestoreSpell(bot) && Run(now);
}

bool DCPetWait::IsStandingBy(Player* bot)
{
    uint32 const now = std::max(getMSTime(), 1u);
    if (IsGettingOff(bot, now))
        return true;

    if (!IsPetMissing(bot))
    {
        End();
        return false;
    }

    SpellInfo const* spellInfo = CanWait(bot) ? GetRestoreSpell(bot) : nullptr;
    if (!spellInfo || bot->GetSpellHistory()->HasCooldown(spellInfo->Id) ||
        (!HasPowerFor(bot, spellInfo) && !CanDrink(bot)))
        return false;

    // A bot alone does not wait for its next pull: it would ride on without its pet and be attacked on the way.
    if (bot->GetGroup() && !IsRunning(now))
        return false;

    return Run(now);
}

bool DCPetWait::NeedsDrink(Player* bot)
{
    SpellInfo const* spellInfo = IsPetMissing(bot) ? GetRestoreSpell(bot) : nullptr;
    return spellInfo && !HasPowerFor(bot, spellInfo);
}

// Starts a wait or goes on with it. False after one that did not help.
bool DCPetWait::Run(uint32 now)
{
    if (!IsRunning(now))
    {
        if (_gaveUpMs && getMSTimeDiff(_gaveUpMs, now) < PAUSE_MS)
            return false;

        _startMs = now;
        DCPetMonitor::NoteWait(DCPetMonitor::Wait::Started);
    }

    _lastMs = now;
    return true;
}

bool DCPetWait::IsRunning(uint32 now)
{
    if (!_startMs)
        return false;

    if (getMSTimeDiff(_lastMs, now) >= MAX_GAP_MS)
    {
        _startMs = 0;
        return false;
    }

    if (getMSTimeDiff(_startMs, now) < MAX_WAIT_MS)
        return true;

    _startMs = 0;
    _gaveUpMs = now;
    DCPetMonitor::NoteWait(DCPetMonitor::Wait::GaveUp);
    return false;
}

void DCPetWait::End()
{
    if (!_startMs)
        return;

    _startMs = 0;
    DCPetMonitor::NoteWait(DCPetMonitor::Wait::PetBack);
}

bool DCPetWait::IsGettingOff(Player* bot, uint32 now) const
{
    return _getOffMs && getMSTimeDiff(_getOffMs, now) < MAX_GET_OFF_MS &&
           DarkChaos::GetPetState(bot) == DarkChaos::PetState::PutAway && CanWait(bot);
}
