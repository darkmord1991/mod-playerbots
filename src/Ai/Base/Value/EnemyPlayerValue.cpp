/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "EnemyPlayerValue.h"
#include "AttackersValue.h"
#include "Battleground.h"
#include "CellImpl.h"
#include "CombatManager.h"
#include "DCHinterlandTactics.h"  // DarkChaos
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Playerbots.h"
#include "PvpValues.h"
#include "ServerFacade.h"
#include "Vehicle.h"

// AcceptUnit keeps players only, but the search took the creatures too. Ported from SquidBots (Zyth45/mod-playerbots
// 5335e583).
namespace
{
    // The cheap conditions of AcceptUnit, asked before the reaction and visibility ones.
    class EnemyPlayerInRangeCheck
    {
    public:
        EnemyPlayerInRangeCheck(Player* bot, PlayerbotAI* botAI, float range)
            : botAI(botAI), unfriendly(bot, bot, range)
        {
        }

        bool operator()(Player* player)
        {
            return botAI->IsOpposing(player) && player->IsPvP() && unfriendly(player);
        }

    private:
        PlayerbotAI* botAI;
        Acore::AnyUnfriendlyUnitInObjectRangeCheck unfriendly;
    };

    bool HasPetOnPlayerOrPet(Player* bot)
    {
        for (Unit* controlled : bot->m_Controlled)
        {
            Unit* victim = controlled ? controlled->GetVictim() : nullptr;
            if (victim && (victim->IsPlayer() || victim->GetGUID().IsPet()))
                return true;
        }

        return false;
    }
}

void NearestEnemyPlayersValue::FindUnits(std::list<Unit*>& targets)
{
    // AttackersValue::IsPossibleTarget calls the pets of the bot off a player or a pet where PvP is prohibited, so
    // it must see every unit then.
    if (HasPetOnPlayerOrPet(bot))
    {
        PossibleTargetsValue::FindUnits(targets);
        return;
    }

    EnemyPlayerInRangeCheck check(bot, botAI, range);
    Acore::PlayerListSearcher<EnemyPlayerInRangeCheck> searcher(bot, targets, check);
    Cell::VisitObjects(bot, searcher, range);
}

bool NearestEnemyPlayersValue::AcceptUnit(Unit* unit)
{
    // Apply parent's filtering first (includes level difference checks)
    if (!PossibleTargetsValue::AcceptUnit(unit))
        return false;

    bool inCannon = botAI->IsInVehicle(false, true);
    Player* enemy = dynamic_cast<Player*>(unit);
    if (enemy && botAI->IsOpposing(enemy) && enemy->IsPvP() &&
        !sPlayerbotAIConfig.IsPvpProhibited(enemy) &&
        !enemy->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NON_ATTACKABLE_2) &&
        ((inCannon || !enemy->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_NOT_SELECTABLE))) &&
        /*!enemy->HasStealthAura() && !enemy->HasInvisibilityAura()*/ (bot->InBattleground() ? bot->CanSeeOrDetect(enemy) : enemy->CanSeeOrDetect(bot)) &&
        !(enemy->HasSpiritOfRedemptionAura()))
    {
        // If with master, only attack if master is PvP flagged
        Player* master = botAI->GetMaster();
        if (master && !master->IsPvP() && !master->IsFFAPvP())
            return false;

        return true;
    }

    return false;
}

Unit* EnemyPlayerValue::Calculate()
{
    bool controllingCannon = false;
    bool controllingVehicle = false;
    bool passenger = false;
    if (Vehicle* vehicle = bot->GetVehicle())
    {
        VehicleSeatEntry const* seat = vehicle->GetSeatForPassenger(bot);
        if (!seat || (!seat->CanControl() && !(seat->m_flags & VEHICLE_SEAT_FLAG_CAN_ATTACK)))
            return nullptr;  // a passenger seat that can't attack
        if (!seat->CanControl())
            passenger = true;  // fights from its seat: it can't close in
        else if (botAI->IsInVehicle(false, false, false, false, true))
            controllingCannon = true;
        else
            controllingVehicle = true;
    }

    // 1. Check units we are currently in PvP combat with.
    std::vector<Unit*> targets;
    Unit* pVictim = bot->GetVictim();
    for (auto const& [guid, combatRef] : bot->GetCombatManager().GetPvPCombatRefs())
    {
        Unit* pTarget = combatRef->GetOther(bot);
        if (IsUnavailableCombatTarget(bot, pTarget))
            continue;
        if (pTarget == pVictim || !pTarget->IsPlayer() ||
            !(bot->InBattleground() ? bot->CanSeeOrDetect(pTarget) : pTarget->CanSeeOrDetect(bot)) ||
            !bot->IsWithinDist(pTarget, VISIBILITY_DISTANCE_NORMAL) || !AttackersValue::IsAllowedByCore(pTarget, bot))
            continue;

        if ((bot->GetTeamId() == TEAM_HORDE && pTarget->HasAura(23333)) ||
            (bot->GetTeamId() == TEAM_ALLIANCE && pTarget->HasAura(23335)))
            return pTarget;

        targets.push_back(pTarget);
    }

    if (!targets.empty())
    {
        std::sort(targets.begin(), targets.end(),
                  [&](Unit const* pUnit1, Unit const* pUnit2)
                  { return bot->GetDistance(pUnit1) < bot->GetDistance(pUnit2); });

        return *targets.begin();
    }

    // 2. Find enemy player in range.

    GuidVector players = AI_VALUE(GuidVector, "nearest enemy players");
    float const maxAggroDistance = GetMaxAttackDistance();
    for (auto const& gTarget : players)
    {
        Unit* pUnit = botAI->GetUnit(gTarget);
        if (!pUnit || IsUnavailableCombatTarget(bot, pUnit))
            continue;

        Player* pTarget = dynamic_cast<Player*>(pUnit);
        if (!pTarget)
            continue;

        if (pTarget == pVictim)
            continue;

        if (bot->GetTeamId() == TEAM_HORDE)
        {
            if (pTarget->HasAura(23333))
                return pTarget;
        }
        else
        {
            if (pTarget->HasAura(23335))
                return pTarget;
        }

        // Aggro weak enemies from further away.
        // If controlling mobile vehicle only agro close enemies (otherwise will never reach objective)
        // DarkChaos: no such timidity in Hinterland BG. The health test compares raw
        // pools, so in a 40-a-side match roughly half of every team is "weaker" than
        // whoever it is looking at and would only start on enemies inside 20 yards -
        // which is how two full teams ran past each other without a fight.
        bool const inHinterland = DCHinterlandTacticsAction::IsInHinterlandBG(bot);
        uint32 const aggroDistance = passenger            ? 30.0f
                                     : controllingVehicle ? 5.0f
                                     : (controllingCannon || inHinterland || bot->GetHealth() > pTarget->GetHealth())
                                         ? maxAggroDistance
                                         : 20.0f;
        if (!bot->IsWithinDist(pTarget, aggroDistance))
            continue;

        if (bot->IsWithinLOSInMap(pTarget) &&
            (controllingCannon || (fabs(bot->GetPositionZ() - pTarget->GetPositionZ()) < 30.0f)))
            return pTarget;
    }

    // 3. Check party attackers.

    if (Group* pGroup = bot->GetGroup())
    {
        for (GroupReference* itr = pGroup->GetFirstMember(); itr != nullptr; itr = itr->next())
        {
            if (Unit* pMember = itr->GetSource())
            {
                if (pMember == bot)
                    continue;

                if (ServerFacade::instance().GetDistance2d(bot, pMember) > 30.0f)
                    continue;

                if (Unit* pAttacker = pMember->getAttackerForHelper())
                    if (!IsUnavailableCombatTarget(bot, pAttacker) && pAttacker->IsPlayer() &&
                        bot->IsWithinDist(pAttacker, maxAggroDistance * 2.0f) && bot->IsWithinLOSInMap(pAttacker) &&
                        pAttacker != pVictim &&
                        (bot->InBattleground() ? bot->CanSeeOrDetect(pAttacker) : pAttacker->CanSeeOrDetect(bot)) &&
                        AttackersValue::IsAllowedByCore(pAttacker, bot))
                        return pAttacker;
            }
        }
    }

    return nullptr;
}

float EnemyPlayerValue::GetMaxAttackDistance()
{
    if (!bot->GetBattleground())
        return 60.0f;

    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return 40.0f;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType == BATTLEGROUND_IC)
    {
        if (botAI->IsInVehicle(false, true))
            return 120.0f;
    }

    // DarkChaos: Hinterland BG is an open-field deathmatch, not a flag map, so
    // the engage range is the open-world one (Playerbots.DCHinterland.EngageDistance).
    if (bgType == BattlegroundTypeId(DC_BATTLEGROUND_HLBG_TYPE_ID))
        return DCHinterlandTacticsAction::GetEngageDistance();

    return 40.0f;
}
