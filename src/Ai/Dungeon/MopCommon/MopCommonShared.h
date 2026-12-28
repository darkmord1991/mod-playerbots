/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONSHARED_H
#define PLAYERBOTS_MOPCOMMONSHARED_H

#include <list>
#include <vector>

#include "MopDungeonRules.h"
#include "ObjectGuid.h"
#include "Position.h"

class Aura;
class Creature;
class Player;
class Unit;
class WorldObject;

// Reads the rule tables for one bot. Every Find* function returns the unit that the bot has to react to now, or an
// empty guid.
namespace MopDungeonBots
{
uint8 GetRole(Player* bot);

// In heroic and in a raid of 25 a spell can have an id of its own. The rules name the normal one, and these functions
// find both: always use them instead of HasAura and the like.
Aura* GetSpellAura(Unit* unit, uint32 spellId);
bool HasSpellAura(Unit* unit, uint32 spellId);
uint32 GetSpellStacks(Unit* unit, uint32 spellId);
bool IsCasting(Unit* unit, uint32 spellId);

// The living creatures of an entry, and the nearest one that is in the fight and casts castSpell or carries aura (in
// minStacks or more), if one is set.
std::list<Creature*> GetLiving(Player* bot, uint32 entry, float range);
// The same for several entries with one search: a look at all rows of a raid must not search once for each of them.
std::list<Creature*> GetLiving(Player* bot, std::vector<uint32> const& entries, float range);
Creature* FindEngagedBoss(Player* bot, uint32 entry, uint32 castSpell = 0, uint32 aura = 0, uint8 minStacks = 1);
// Moves the spot to the ground that the bot can reach in a straight line; false if nothing is there.
bool FindGround(Player* bot, Position& spot);

// FindGround for somebody who tries many places in a row. Each look costs a ray over the path mesh, so only the first
// MAX_LOOKS are taken; the others count as places without ground.
class GroundLooks
{
public:
    explicit GroundLooks(Player* bot) : _bot(bot) {}

    bool Find(Position& spot)
    {
        if (!_left)
            return false;

        --_left;
        return FindGround(_bot, spot);
    }

private:
    static constexpr uint8 MAX_LOOKS = 24;

    Player* _bot;
    uint8 _left = MAX_LOOKS;
};

// The hazard that the bot stands deepest in.
ObjectGuid FindHazardGuid(Player* bot);
HazardRule const* FindHazardRule(Player* bot, Creature* hazard);
float GetHazardRadius(Creature* hazard, HazardRule const& rule);
// The other live hazards of the same entry near the bot. An escape spot must not be in one of them.
std::vector<Position> CollectOtherHazards(Player* bot, Creature* except, HazardRule const& rule);

// The current target is such a hazard itself, and the bot waits near it for the end.
bool IsTargetHazard(Player* bot);

// The caster that people run out from. The bot can already be out of range.
ObjectGuid FindRunOutGuid(Player* bot);
RunOutRule const* FindRunOutRule(Player* bot, Creature* caster);

// The caster whose cone the bot stands in.
ObjectGuid FindConeGuid(Player* bot);
ConeRule const* FindConeRule(Player* bot, Creature* caster);
// The caster near the bot that turns its cone to a random side now.
Creature* FindTurningCaster(Player* bot);
// The side that the cone moves to: 1 left, -1 right, 0 it stands still (or nobody knows yet).
int32 GetConeTurn(Player* bot, ConeRule const& rule);
// The spot lies in the cone, with a margin before its edge (wider on the side that the cone moves to).
bool IsInCone(Position const& spot, Creature* caster, ConeRule const& rule, int32 turn);
// Where the bot leaves the cone: the same distance from the caster, past the edge of the arc.
Position GetConeExit(Player* bot, Creature* caster, ConeRule const& rule, int32 turn, bool otherSide);

// The anchor of the active safe zone. The bot can already stand in it.
ObjectGuid FindSafeZoneAnchorGuid(Player* bot);
SafeZoneRule const* FindSafeZoneRule(Player* bot, Creature* anchor);

// A place that is clear of everybody the bot has to give way to in a loose group, and within reach of the target.
bool FindLooseSpot(Player* bot, Unit* target, Position& spot);

// The group member that the bot has to get away from, because one of the two carries a spread aura.
ObjectGuid FindSpreadPartnerGuid(Player* bot);
float GetSpreadDistance(Player* bot, Player* partner);

// The group member of the same roles that stands too close. Only one of the two moves.
ObjectGuid FindLoosePartnerGuid(Player* bot);
float GetLooseDistance(Player* bot);

// The skull mark comes first, then the rows.
ObjectGuid FindPriorityAddGuid(Player* bot);

// The add that the bot has to hold now, and the spell for it.
ObjectGuid FindControlAddGuid(Player* bot);
uint32 GetControlSpell(Player* bot, Creature* add);

// The current target, if nobody of the bot's role may hit it now.
ObjectGuid FindHoldFireGuid(Player* bot);
// Such a unit near the bot: area spells would hit it.
bool IsHoldFireUnitNear(Player* bot);
// Is this attacker none of the bot's business: a row says so, or another tank has it?
bool IsIgnored(Player* bot, Unit* attacker, std::vector<Unit*> const& attackers);

// The boss that the bot tanks away from its spot; for a spot of several roles also while the bot stands on it.
ObjectGuid FindTankSpotBossGuid(Player* bot);
TankSpotRule const* FindTankSpotRule(Player* bot, Creature* boss);

// The boss that the bot, a second tank, has to take over now.
ObjectGuid FindTankSwapBossGuid(Player* bot);

// The boss that another tank has while the bot, a tank as well, still carries more of the aura: not to be taunted back.
ObjectGuid FindTankSwapHeldBossGuid(Player* bot);

// The object or creature that the bot has to use now.
ObjectGuid FindUseGuid(Player* bot);

// The answer of the dungeon's own code.
SpecialSpot FindSpecialSpot(Player* bot, SpecialSpot const& last);

// A member carries an aura that must not end yet: see KeepAuraRule.
bool IsDispelForbidden(Player* bot);

// Heals do nothing now: see HealWindowRule.
bool IsHealingHeld(Player* bot);

// What the bot has to do with the creatures that players steer: the one it steers, or the object it has to click now.
ObjectGuid FindSteerGuid(Player* bot);
SteerRule const* FindSteerRule(Player* bot, Creature* creature);
// The bot steers such a creature: everything else it did would break the spell.
bool IsSteering(Player* bot);

// The other living members of the bot's group on its map.
std::vector<Player*> GetOtherMembers(Player* bot);
}  // namespace MopDungeonBots

#endif
