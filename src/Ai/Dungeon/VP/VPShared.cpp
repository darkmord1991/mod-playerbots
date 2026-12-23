/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VPShared.h"

#include <cmath>
#include <list>

#include "Creature.h"
#include "CreatureAI.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "ThreatManager.h"

namespace
{
bool IsVpBossEntry(uint32 entry)
{
    return entry == VortexPinnacleBots::NPC_GRAND_VIZIER_ERTAN || entry == VortexPinnacleBots::NPC_ALTAIRUS ||
           entry == VortexPinnacleBots::NPC_ASAAD;
}

float AngleGap(float a, float b)
{
    float gap = std::abs(Position::NormalizeOrientation(a - b));
    if (gap > float(M_PI))
        gap = 2.0f * float(M_PI) - gap;
    return gap;
}
}  // namespace

namespace VortexPinnacleBots
{
ObjectGuid FindEngagedBossGuid(Player* bot)
{
    if (!bot->IsInCombat())
        return ObjectGuid::Empty;

    for (auto const& [guid, ref] : bot->GetThreatMgr().GetThreatenedByMeList())
    {
        Unit* unit = ref->GetOwner();
        if (unit && unit->IsCreature() && IsVpBossEntry(unit->GetEntry()) && unit->IsAlive() && unit->IsInWorld())
            return unit->GetGUID();
    }

    // A healer has no threat on the boss until the first heal lands.
    for (uint32 entry : {NPC_GRAND_VIZIER_ERTAN, NPC_ALTAIRUS, NPC_ASAAD})
    {
        Creature* boss = bot->FindNearestCreature(entry, 80.0f);
        if (boss && boss->IsInCombat())
            return boss->GetGUID();
    }

    return ObjectGuid::Empty;
}

Creature* GetEngagedBoss(Player* bot, uint32 entry)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return nullptr;

    ObjectGuid const guid = botAI->GetAiObjectContext()->GetValue<ObjectGuid>("vp engaged boss")->Get();
    if (guid.IsEmpty())
        return nullptr;

    Creature* boss = ObjectAccessor::GetCreature(*bot, guid);
    if (!boss || !boss->IsAlive() || boss->GetEntry() != entry)
        return nullptr;

    return boss;
}

bool IsErtanContracted(Creature* ertan)
{
    std::list<Creature*> vortices;
    ertan->GetCreatureListWithEntryInGrid(vortices, NPC_ERTANS_VORTEX, ERTAN_VORTEX_SCAN);
    for (Creature* vortex : vortices)
        if (vortex && vortex->IsAlive() && vortex->GetExactDist2d(ERTAN_RING_X, ERTAN_RING_Y) < ERTAN_CONTRACTED_RANGE)
            return true;

    return false;
}

float GetAltairusWind(Player* bot, Creature* altairus)
{
    CreatureAI* ai = altairus->AI();
    if (!ai)
        return NO_WIND;

    Creature* airCurrent = ObjectAccessor::GetCreature(*bot, ai->GetGUID(ALTAIRUS_DATA_AIR_CURRENT));
    if (!airCurrent || !airCurrent->HasAura(SPELL_CALL_THE_WIND_AURA))
        return NO_WIND;

    return airCurrent->GetOrientation();
}

bool IsUpwindAt(float wind, float theta, float margin)
{
    float const facing = Position::NormalizeOrientation(theta + float(M_PI));
    return std::abs(wind - facing) > float(M_PI) / 2.0f + margin;
}

bool IsInAltairusFront(Player* bot, Creature* altairus, float theta, float halfArc)
{
    Unit* victim = altairus->GetVictim();
    if (!victim || victim == bot)
        return false;

    return AngleGap(theta, altairus->GetAngle(victim)) < halfArc;
}

bool IsAltairusBadSpot(Player* bot, Creature* altairus)
{
    float const theta = altairus->GetAngle(bot);
    float const wind = GetAltairusWind(bot, altairus);
    if (wind >= 0.0f && !IsUpwindAt(wind, theta, ALTAIRUS_WIND_CHECK_MARGIN))
        return true;

    if (!PlayerbotAI::IsTank(bot) && IsInAltairusFront(bot, altairus, theta, ALTAIRUS_FRONT_HALF_ARC))
        return true;

    return bot->GetExactDist2d(ALTAIRUS_SAFE_AREA_X, ALTAIRUS_SAFE_AREA_Y) > ALTAIRUS_SAFE_AREA_LIMIT;
}

bool IsAsaadGroundingActive(Player* bot)
{
    Creature* asaad = GetEngagedBoss(bot, NPC_ASAAD);
    if (!asaad)
        return false;

    return asaad->FindNearestCreature(NPC_UNSTABLE_GROUNDING_FIELD, 100.0f) ||
           asaad->FindNearestCreature(NPC_GROUNDING_FIELD, 100.0f);
}

bool GetAsaadFieldCentre(Player* bot, Creature* asaad, float& x, float& y, float& z)
{
    if (CreatureAI* ai = asaad->AI())
    {
        float sumX = 0.0f, sumY = 0.0f, sumZ = 0.0f;
        uint8 found = 0;
        for (int32 i = 0; i < 3; ++i)
        {
            Creature* stormTarget = ObjectAccessor::GetCreature(*bot, ai->GetGUID(i));
            if (!stormTarget || stormTarget->GetEntry() != NPC_STORM_TARGET)
                break;

            sumX += stormTarget->GetPositionX();
            sumY += stormTarget->GetPositionY();
            sumZ += stormTarget->GetPositionZ();
            ++found;
        }

        if (found == 3)
        {
            x = sumX / 3.0f;
            y = sumY / 3.0f;
            z = sumZ / 3.0f;
            return true;
        }
    }

    // The Grounding Field spawns over the centre of the triangle.
    Creature* field = asaad->FindNearestCreature(NPC_GROUNDING_FIELD, 100.0f);
    if (!field)
        return false;

    x = field->GetPositionX();
    y = field->GetPositionY();
    z = ASAAD_TRIANGLE_Z;
    return true;
}

ObjectGuid FindSkyfallStarGuid(Player* bot)
{
    if (!GetEngagedBoss(bot, NPC_ASAAD))
        return ObjectGuid::Empty;

    std::list<Creature*> stars;
    bot->GetCreatureListWithEntryInGrid(stars, NPC_SKYFALL_STAR, SKYFALL_STAR_RANGE);

    Creature* best = nullptr;
    float bestDist = SKYFALL_STAR_RANGE;
    for (Creature* star : stars)
    {
        if (!star || !star->IsAlive() || !bot->IsValidAttackTarget(star))
            continue;

        float const dist = bot->GetExactDist2d(star);
        if (dist <= bestDist)
        {
            bestDist = dist;
            best = star;
        }
    }

    return best ? best->GetGUID() : ObjectGuid::Empty;
}
}  // namespace VortexPinnacleBots
