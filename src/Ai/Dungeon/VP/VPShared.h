/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPSHARED_H
#define PLAYERBOTS_VPSHARED_H

#include "Define.h"
#include "ObjectGuid.h"

class Creature;
class Player;
class Unit;

// The Vortex Pinnacle (map 657), the DarkChaos port of the Cataclysm dungeon. The ids and positions
// come from src/server/scripts/DC/VortexPinnacle; keep them in step with that script.
namespace VortexPinnacleBots
{
enum VortexPinnacleIds : uint32
{
    NPC_GRAND_VIZIER_ERTAN = 43878,
    NPC_ALTAIRUS = 43873,
    NPC_ASAAD = 43875,
    NPC_ERTANS_VORTEX = 46007,
    NPC_STORM_TARGET = 46387,
    NPC_UNSTABLE_GROUNDING_FIELD = 46492,
    NPC_GROUNDING_FIELD = 47000,
    NPC_SKYFALL_STAR = 52019,

    SPELL_CALL_THE_WIND_AURA = 88244,
};

// Ertan: Storm's Edge hits players further than 25 yards from him. The vortices orbit 25 yards out from a
// fixed ring centre and hit in 3 yards; on contraction they stop about 4.7 yards from that centre for 9 seconds.
constexpr float ERTAN_RING_X = -719.7f;
constexpr float ERTAN_RING_Y = 4.1f;
constexpr float ERTAN_MAX_DIST = 21.0f;
constexpr float ERTAN_HOLD_DIST = 15.0f;
constexpr float ERTAN_VORTEX_SCAN = 40.0f;
constexpr float ERTAN_CONTRACTED_RANGE = 12.0f;
constexpr float ERTAN_INNER_DANGER = 9.5f;
constexpr float ERTAN_STEP_OUT_DIST = 11.5f;

// Altairus: the Air Current that has the Call the Wind aura gives the wind direction. The boss
// script keeps its guid under data id 1.
constexpr int32 ALTAIRUS_DATA_AIR_CURRENT = 1;
constexpr float ALTAIRUS_SAFE_AREA_X = -1216.12f;
constexpr float ALTAIRUS_SAFE_AREA_Y = 64.026f;
constexpr float ALTAIRUS_SAFE_AREA_KEEP = 40.0f;
constexpr float ALTAIRUS_SAFE_AREA_LIMIT = 46.0f;
constexpr float ALTAIRUS_FRONT_HALF_ARC = 0.55f;
constexpr float ALTAIRUS_FRONT_PICK_ARC = 0.80f;
constexpr float ALTAIRUS_WIND_CHECK_MARGIN = 0.05f;
constexpr float ALTAIRUS_WIND_PICK_MARGIN = 0.35f;
constexpr float NO_WIND = -1.0f;

// Asaad: the boss script returns the storm targets of the current triangle under data ids 0..2.
constexpr float ASAAD_TRIANGLE_Z = 646.7143f;
constexpr float ASAAD_FIELD_ARRIVE = 2.5f;
constexpr float SKYFALL_STAR_RANGE = 45.0f;

// The live, engaged VP boss this bot fights, or null.
Creature* GetEngagedBoss(Player* bot, uint32 entry);
ObjectGuid FindEngagedBossGuid(Player* bot);

bool IsErtanContracted(Creature* ertan);

// The orientation of the current wind, or NO_WIND.
float GetAltairusWind(Player* bot, Creature* altairus);
// The boss script gives Downwind when |wind - facing| <= pi/2, without wrap. A bot that faces
// Altairus from the angle theta (Altairus to bot) faces theta + pi.
bool IsUpwindAt(float wind, float theta, float margin);
bool IsInAltairusFront(Player* bot, Creature* altairus, float theta, float halfArc);
bool IsAltairusBadSpot(Player* bot, Creature* altairus);

bool IsAsaadGroundingActive(Player* bot);
bool GetAsaadFieldCentre(Player* bot, Creature* asaad, float& x, float& y, float& z);

ObjectGuid FindSkyfallStarGuid(Player* bot);
}  // namespace VortexPinnacleBots

#endif
