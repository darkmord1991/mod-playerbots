/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "NaxxActions.h"
#include "NaxxSpellIds.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"

namespace
{
    // From the foot of the stairs a helper is 65 yd away, the two helpers stand 81 yd apart.
    constexpr float PET_RANGE = 75.0f;

    // A bot this close to its post has arrived. The posts lie 0.6 yd above the floor, so a move to one never comes to
    // an end by itself: tanks, healers and casters only walked and did nothing else (bot raid of 2026-12-27).
    constexpr float POST_RANGE = 1.5f;

    bool IsAtPost(Player* bot, std::pair<float, float> const& post)
    {
        return bot->GetExactDist2d(post.first, post.second) < POST_RANGE;
    }
}

bool ThaddiusAttackNearestPetAction::isUseful()
{
    if (!helper.UpdateBossAI())
        return false;

    if (!helper.IsPhasePet())
        return false;

    Unit* target = helper.GetNearestPet();
    if (!target || !bot->IsWithinDistInMap(target, PET_RANGE))
        return false;

    return true;
}

bool ThaddiusAttackNearestPetAction::Execute(Event /*event*/)
{
    Unit* target = helper.GetNearestPet();
    if (!target)
        return false;

    // Up the stairs to the platform. A straight step towards the helper leads under it: two healers of each raid stood
    // there, 20 yd below their tank (bot raids of 2026-12-27 and 2026-12-28).
    if (!bot->IsWithinLOSInMap(target))
    {
        std::pair<float, float> const post = helper.PetPhaseGetPosForRanged();
        return MoveTo(bot->GetMapId(), post.first, post.second, helper.tankPosZ, false, false, false, false,
                      MovementPriority::MOVEMENT_COMBAT);
    }

    if (AI_VALUE(Unit*, "current target") != target)
        return Attack(target);

    // The tank goes on, it has to keep the helper at its place.
    if (!PlayerbotAI::IsTank(bot))
    {
        if (helper.IsPetAhead(target))
        {
            bot->AttackStop();
            bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
            if (Guardian* pet = bot->GetGuardianPet())
                pet->AttackStop();
        }
        else if (!bot->GetVictim() && PlayerbotAI::IsMelee(bot))
            return Attack(target);
    }

    if (PlayerbotAI::IsTank(bot) && AI_VALUE2(bool, "has aggro", "current target"))
    {
        std::pair<float, float> posForTank = helper.PetPhaseGetPosForTank();
        if (IsAtPost(bot, posForTank))
            return false;

        return MoveTo(bot->GetMapId(), posForTank.first, posForTank.second, helper.tankPosZ, false, false, false, false,
                      MovementPriority::MOVEMENT_COMBAT);
    }
    if (PlayerbotAI::IsRanged(bot))
    {
        std::pair<float, float> posForRanged = helper.PetPhaseGetPosForRanged();
        if (IsAtPost(bot, posForRanged))
            return false;

        return MoveTo(bot->GetMapId(), posForRanged.first, posForRanged.second, helper.tankPosZ, false, false, false,
                      false, MovementPriority::MOVEMENT_COMBAT);
    }
    return false;
}

bool ThaddiusMoveToPlatformAction::isUseful() { return true; }

bool ThaddiusMoveToPlatformAction::Execute(Event /*event*/)
{
    std::vector<std::pair<float, float>> position = {
        // high left
        {3462.99f, -2918.90f},
        // high right
        {3520.65f, -2976.51f},
        // low left
        {3471.36f, -2910.65f},
        // low right
        {3528.80f, -2967.04f},
        // center
        {3512.19f, -2928.58f},
    };
    float high_z = 312.00f, low_z = 304.02f;
    bool is_left = bot->GetDistance2d(position[0].first, position[0].second) <
                   bot->GetDistance2d(position[1].first, position[1].second);
    if (bot->GetPositionZ() >= (high_z - 3.0f))
    {
        // The edge does not lie on the floor either, so the distance decides, not the end of the walk.
        std::pair<float, float> const& edge = position[is_left ? 0 : 1];
        std::pair<float, float> const& landing = position[is_left ? 2 : 3];
        if (IsAtPost(bot, edge))
            JumpTo(bot->GetMapId(), landing.first, landing.second, low_z, MovementPriority::MOVEMENT_COMBAT);
        else
            MoveTo(bot->GetMapId(), edge.first, edge.second, high_z, false, false, false, false,
                   MovementPriority::MOVEMENT_COMBAT);

        return true;
    }

    // Healers and buffs have their turn while the raid waits for him.
    if (IsAtPost(bot, position[4]))
        return false;

    return MoveTo(bot->GetMapId(), position[4].first, position[4].second, low_z, false, false, false, false,
                  MovementPriority::MOVEMENT_COMBAT);
}

bool ThaddiusMovePolarityAction::isUseful()
{
    return !PlayerbotAI::IsMainTank(bot) || AI_VALUE2(bool, "has aggro", "current target");
}

bool ThaddiusMovePolarityAction::Execute(Event /*event*/)
{
    std::vector<std::pair<float, float>> position = {
        // left melee
        {3508.29f, -2920.12f},
        // left ranged
        {3501.72f, -2913.36f},
        // right melee
        {3519.74f, -2931.69f},
        // right ranged
        {3524.32f, -2936.26f},
        // center melee
        {3512.19f, -2928.58f},
        // center ranged
        {3504.68f, -2936.68f},
    };
    uint32 idx;
    if (NaxxSpellIds::HasAnyAura(bot,
            {NaxxSpellIds::NegativeCharge10, NaxxSpellIds::NegativeCharge25, NaxxSpellIds::NegativeCharge160,
             NaxxSpellIds::NegativeChargeStack}) ||
        botAI->HasAura("negative charge", bot, false, false, -1, true))
    {
        idx = 0;
    }
    else if (NaxxSpellIds::HasAnyAura(bot,
                 {NaxxSpellIds::PositiveCharge10, NaxxSpellIds::PositiveCharge25, NaxxSpellIds::PositiveCharge160,
                  NaxxSpellIds::PositiveChargeStack}) ||
             botAI->HasAura("positive charge", bot, false, false, -1, true))
    {
        idx = 1;
    }
    else
    {
        idx = 2;
    }
    idx = idx * 2 + PlayerbotAI::IsRanged(bot);
    return MoveTo(bot->GetMapId(), position[idx].first, position[idx].second, bot->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
}
