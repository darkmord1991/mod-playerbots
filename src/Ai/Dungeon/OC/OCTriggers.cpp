/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "OCTriggers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool DrakosUnstableSphereTrigger::IsActive()
{
    // Doesn't seem to be much point trying to get melee to dodge this,
    // they get hit anyway and it just causes a lot of running around and chaos
    if (PlayerbotAI::IsTank(bot)) { return false; }

    GuidVector targets = AI_VALUE(GuidVector, "nearest hostile npcs");
    for (auto& target : targets)
    {
        Unit* unit = botAI->GetUnit(target);
        if (unit && unit->GetEntry() == NPC_UNSTABLE_SPHERE)
        {
            return true;
        }
    }
    return false;
}

bool OculusPortalTrigger::IsActive()
{
    if (bot->GetMapId() != MAP_THE_OCULUS)
        return false;

    // On a drake the bot flies to the master instead of walking to the portal.
    if (bot->GetVehicle())
        return false;

    Player* master = botAI->GetMaster();
    if (!master || master->GetMapId() != MAP_THE_OCULUS)
        return false;

    // Master (or the drake carrying him) already crossed over, bot has not.
    WorldObject const* masterAnchor = master->GetVehicleBase() ? master->GetVehicleBase() : master;
    return IsOnOculusPlatform(masterAnchor) && !IsOnOculusPlatform(bot);
}

bool DrakeMountTrigger::IsActive()
{
    Player* master = botAI->GetMaster();
    if (!master) { return false; }

    return master->GetVehicleBase() && !bot->GetVehicleBase();
}

bool DrakeDismountTrigger::IsActive()
{
    Player* master = botAI->GetMaster();
    if (!master) { return false; }

    return !master->GetVehicleBase() && bot->GetVehicleBase();
}

bool GroupFlyingTrigger::IsActive()
{
    Player* master = botAI->GetMaster();
    if (!master) { return false; }

    return master->GetVehicleBase() && bot->GetVehicleBase();
}

bool DrakeCombatTrigger::IsActive()
{
    GuidVector targets = AI_VALUE(GuidVector, "possible targets");
    return !targets.empty();
}

bool VarosCloudstriderTrigger::IsActive()
{
    return FindThreatTarget(bot, "varos cloudstrider");
}

bool UromArcaneExplosionTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "mage-lord urom");
    return boss && boss->FindCurrentSpellBySpellId(SPELL_EMPOWERED_ARCANE_EXPLOSION);
}

bool UromTimeBombTrigger::IsActive()
{
    return bot->HasAura(SPELL_TIME_BOMB);
}
