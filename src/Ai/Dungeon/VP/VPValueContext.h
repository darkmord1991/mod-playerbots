/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPVALUECONTEXT_H
#define PLAYERBOTS_VPVALUECONTEXT_H

#include "NamedObjectContext.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "VPShared.h"
#include "Value.h"

class VPEngagedBossValue : public CalculatedValue<ObjectGuid>
{
public:
    VPEngagedBossValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "vp engaged boss", 500) {}

protected:
    ObjectGuid Calculate() override { return VortexPinnacleBots::FindEngagedBossGuid(bot); }
};

class VPErtanContractedValue : public BoolCalculatedValue
{
public:
    VPErtanContractedValue(PlayerbotAI* botAI) : BoolCalculatedValue(botAI, "vp ertan contracted", 250) {}

protected:
    bool Calculate() override
    {
        Creature* ertan = VortexPinnacleBots::GetEngagedBoss(bot, VortexPinnacleBots::NPC_GRAND_VIZIER_ERTAN);
        return ertan && VortexPinnacleBots::IsErtanContracted(ertan);
    }
};

class VPAltairusBadSpotValue : public BoolCalculatedValue
{
public:
    VPAltairusBadSpotValue(PlayerbotAI* botAI) : BoolCalculatedValue(botAI, "vp altairus bad spot", 400) {}

protected:
    bool Calculate() override
    {
        Creature* altairus = VortexPinnacleBots::GetEngagedBoss(bot, VortexPinnacleBots::NPC_ALTAIRUS);
        return altairus && VortexPinnacleBots::IsAltairusBadSpot(bot, altairus);
    }
};

class VPAsaadGroundingValue : public BoolCalculatedValue
{
public:
    VPAsaadGroundingValue(PlayerbotAI* botAI) : BoolCalculatedValue(botAI, "vp asaad grounding", 250) {}

protected:
    bool Calculate() override { return VortexPinnacleBots::IsAsaadGroundingActive(bot); }
};

class VPAsaadOutsideFieldValue : public BoolCalculatedValue
{
public:
    VPAsaadOutsideFieldValue(PlayerbotAI* botAI) : BoolCalculatedValue(botAI, "vp asaad outside field", 250) {}

protected:
    bool Calculate() override
    {
        if (!VortexPinnacleBots::IsAsaadGroundingActive(bot))
            return false;

        Creature* asaad = VortexPinnacleBots::GetEngagedBoss(bot, VortexPinnacleBots::NPC_ASAAD);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!asaad || !VortexPinnacleBots::GetAsaadFieldCentre(bot, asaad, x, y, z))
            return false;

        return bot->GetExactDist2d(x, y) > VortexPinnacleBots::ASAAD_FIELD_ARRIVE;
    }
};

class VPSkyfallStarValue : public CalculatedValue<ObjectGuid>
{
public:
    VPSkyfallStarValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "vp skyfall star", 500) {}

protected:
    ObjectGuid Calculate() override { return VortexPinnacleBots::FindSkyfallStarGuid(bot); }
};

class CataDungeonVPValueContext : public NamedObjectContext<UntypedValue>
{
public:
    CataDungeonVPValueContext()
    {
        creators["vp engaged boss"] = &CataDungeonVPValueContext::engaged_boss;
        creators["vp ertan contracted"] = &CataDungeonVPValueContext::ertan_contracted;
        creators["vp altairus bad spot"] = &CataDungeonVPValueContext::altairus_bad_spot;
        creators["vp asaad grounding"] = &CataDungeonVPValueContext::asaad_grounding;
        creators["vp asaad outside field"] = &CataDungeonVPValueContext::asaad_outside_field;
        creators["vp skyfall star"] = &CataDungeonVPValueContext::skyfall_star;
    }

private:
    static UntypedValue* engaged_boss(PlayerbotAI* botAI) { return new VPEngagedBossValue(botAI); }
    static UntypedValue* ertan_contracted(PlayerbotAI* botAI) { return new VPErtanContractedValue(botAI); }
    static UntypedValue* altairus_bad_spot(PlayerbotAI* botAI) { return new VPAltairusBadSpotValue(botAI); }
    static UntypedValue* asaad_grounding(PlayerbotAI* botAI) { return new VPAsaadGroundingValue(botAI); }
    static UntypedValue* asaad_outside_field(PlayerbotAI* botAI) { return new VPAsaadOutsideFieldValue(botAI); }
    static UntypedValue* skyfall_star(PlayerbotAI* botAI) { return new VPSkyfallStarValue(botAI); }
};

#endif
