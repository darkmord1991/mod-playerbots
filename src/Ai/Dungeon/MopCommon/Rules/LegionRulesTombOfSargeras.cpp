/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "Creature.h"
#include "EncounterHelpers.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"

// Tomb of Sargeras (map 1676). Scripts in src/server/scripts/DC/BrokenIsles/TombOfSargeras. A player of level 255 has
// about 103,000 health. The circles that the scripts measure with IsWithinDist2d reach 1.5 yd further, by the combat
// reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees every ground effect that is a real one (effect 27): Belac's Suffocating Dark, Harjatan's pools,
//   Twilight Volley and Lunar Barrage of the Sisters, Sassz'ine's Concealing Murk, the Avatar's fel fire and Lingering
//   Darkness, the fire of Kil'jaeden's orbs.
// - ToSBossAI takes at most 15 to 45 % of a bot's health with one blow of a spell. Rows are only for blows that come
//   several at a time, for damage over time (it has no such limit) and for what somebody has to do.
// - Goroth: Shattering Star needs no lane, it takes a spike by itself.
// - Inquisition: Calcified Quills run in a narrow cone (25,582, heroic) that nobody sees before they come. Pangs of
//   Guilt is interrupted by the generic AI.
// - Sisters: the line of the moon and its colours, the shots of the hunters and the embrace are played for bots.
// - Sassz'ine: twelve tornadoes come as a wall without a gap; her fish's maw shuts by itself after 14 s.
// - Desolate Host: the script gives each bot its realm, and dooms are carried to the front by themselves.
// - Maiden of Vigilance: colours, hammers, the change of the tank and her shield are played by the script for bots.
// - Avatar: the pylons (his Maiden steps into the beam herself), Unbound Chaos, Black Winds (8 %).
// - Kil'jaeden: Bursting Dreadflame, the singularity, his flight (everything hurts 99 % less) and Illidan's sight. The
//   flaming orb goes for one player whom it always finds; 20 % once is less than half a minute of running.
namespace MopDungeonBots
{
namespace
{
enum TombOfSargerasIds : uint32
{
    // Numbers of the encounters in tomb_of_sargeras_dc.h
    ENCOUNTER_TOS_HARJATAN = 2,
    ENCOUNTER_TOS_DESOLATE_HOST = 5,
    ENCOUNTER_TOS_FALLEN_AVATAR = 7,
    ENCOUNTER_TOS_KILJAEDEN = 8,

    // The invisible trigger on which the scripts lay their marks and pools (PlaceMark); the aura says what it is
    NPC_TOS_MARK = 12999,

    // Goroth
    NPC_GOROTH = 115844,
    NPC_GOROTH_INFERNAL_SPIKE = 116976,
    SPELL_GOROTH_BURNING_ARMOR = 231363,         // 6 s on his victim, then it bursts
    SPELL_GOROTH_MELTED_ARMOR = 234264,
    SPELL_GOROTH_COMET_MARK = 232249,            // 5 s
    SPELL_GOROTH_FEL_POOL_LOOK = 234331,         // heroic

    // Demonic Inquisition
    NPC_ATRIGAN = 116689,
    NPC_BELAC = 116691,
    SPELL_ATRIGAN_BONE_SAW = 233441,             // full energy, 16 s
    SPELL_ATRIGAN_SCYTHE_SWEEP = 233426,         // 4 s cast, he keeps the facing
    SPELL_BELAC_FEL_SQUALL = 235230,             // full energy, 16 s
    SPELL_BELAC_ECHOING_ANGUISH = 233983,

    // Harjatan
    NPC_HARJATAN = 116407,
    NPC_HARJATAN_WAVEMENDER = 116569,
    NPC_HARJATAN_GLADIATOR = 117596,
    SPELL_HARJATAN_JAGGED_ABRASION = 231998,
    SPELL_HARJATAN_AQUEOUS_BURST = 231729,       // 6 s
    SPELL_GLADIATOR_DRIVEN_ASSAULT = 234128,

    // Sisters of the Moon
    NPC_YATHAE = 118374,
    NPC_LUNASPYRE = 118518,
    NPC_YATHAE_MOONTALON = 119205,
    SPELL_LUNASPYRE_LUNAR_FIRE = 239264,
    SPELL_LUNASPYRE_LUNAR_BEACON = 236712,

    // Mistress Sassz'ine
    NPC_SASSZINE = 115767,
    NPC_SASSZINE_ABYSS_STALKER = 115795,
    NPC_SASSZINE_JELLYFISH = 115896,
    NPC_SASSZINE_WAVERUNNER = 115902,
    SPELL_SASSZINE_BURDEN_OF_PAIN = 230201,
    SPELL_JELLYFISH_THUNDERING_SHOCK = 230362,   // 3 s cast
    SPELL_SASSZINE_INK_LOOK = 232905,

    // The Desolate Host
    NPC_ENGINE_OF_SOULS = 118460,                // realm of the living
    NPC_SOUL_QUEEN_DEJAHNA = 118462,             // realm of the spirits
    NPC_HOST_TEMPLAR = 118715,
    NPC_HOST_BONEWARDEN = 118728,
    NPC_HOST_PRIESTESS = 118729,
    NPC_HOST_RESIDUE = 118730,
    SPELL_HOST_TORMENTED_CRIES = 235989,
    SPELL_HOST_SPEAR_OF_ANGUISH = 235924,        // heroic
    SPELL_HOST_SOULBIND = 236459,                // on one of each realm
    SPELL_HOST_SOUL_ROT_LOOK = 64469,

    // Maiden of Vigilance
    SPELL_MAIDEN_LIGHT_REMANENCE = 237994,       // heroic, looks of the two pools
    SPELL_MAIDEN_FEL_REMANENCE = 238316,

    // Fallen Avatar
    NPC_FALLEN_AVATAR = 116939,
    NPC_AVATAR_MAIDEN = 117264,
    SPELL_AVATAR_DESOLATE = 236494,
    SPELL_AVATAR_BLADES_MARK = 237666,           // 5 s
    SPELL_AVATAR_RUPTURE_UPPER = 239132,         // 7.5 s cast
    SPELL_AVATAR_RUPTURE_LOWER = 235572,         // 7.5 s cast
    SPELL_AVATAR_FISSURE_LOOK = 240834,          // heroic, 11 s
    SPELL_AVATAR_DARK_MARK = 239739,             // 6 s and 8 s
    SPELL_MAIDEN_PROTOCOL_SHIELD = 241008,

    // Kil'jaeden
    NPC_KILJAEDEN = 117269,
    NPC_KILJAEDEN_ERUPTING_REFLECTION = 119206,
    NPC_KILJAEDEN_WAILING_REFLECTION = 119107,   // heroic
    NPC_KILJAEDEN_SHADOWSOUL = 121193,
    NPC_KILJAEDEN_OBELISK = 120270,
    SPELL_KILJAEDEN_FELCLAWS_WOUND = 245509,
    SPELL_KILJAEDEN_RAIN_LOOK = 234295,          // 9 s on the place of a small meteor
    SPELL_KILJAEDEN_HAIL_LOOK = 240911,          // of the big one
    SPELL_KILJAEDEN_FOCUSED_MARK = 238505,       // 5 s
    SPELL_KILJAEDEN_NETHER_GALE = 244834,        // on him while he flies
    SPELL_KILJAEDEN_THOUSAND_SOULS = 238999,     // 9 s cast
    SPELL_KILJAEDEN_RIFT_OPEN = 239130,
    SPELL_KILJAEDEN_OBELISK_GLOW = 239785,       // 5 s before it bursts
};

constexpr HazardRule HAZARDS[] = {
    // Goroth. Infernal Burning comes every minute: 66,602 and 27,365 every two seconds for ten seconds, unless a spike
    // stands anywhere (CoverPlayers). A comet destroys the spikes within 10 yd of its player, so he walks away from
    // them,
    {NPC_GOROTH_INFERNAL_SPIKE, 12.5f, 0, false, ROLE_ALL, SPELL_GOROTH_COMET_MARK},
    // and so does the armour of the tank (heroic: 25 yd, there he saves what he can).
    {NPC_GOROTH_INFERNAL_SPIKE, 14.0f, 0, false, ROLE_TANK, SPELL_GOROTH_BURNING_ARMOR},
    // Heroic. PoolRadius: 5 yd for 20 s, 4 % a second. The same look warns for 7 s before.
    {NPC_TOS_MARK, 7.0f, SPELL_GOROTH_FEL_POOL_LOOK},
    // Harjatan. The gladiator hunts one player for 10 s and hits half as hard again.
    {NPC_HARJATAN_GLADIATOR, 8.0f, SPELL_GLADIATOR_DRIVEN_ASSAULT, true, ROLE_NOT_TANK},
    // Sassz'ine. Who comes within 5 yd takes the ink along: 8,313 every two seconds for 8 s and a slow. Bots do not
    // bring it to Sarukel.
    {NPC_TOS_MARK, 7.5f, SPELL_SASSZINE_INK_LOOK},
    // Desolate Host. A templar leaves 2.5 yd of rot for 12 s, 3 % a second.
    {NPC_TOS_MARK, 5.0f, SPELL_HOST_SOUL_ROT_LOOK},
    // Maiden of Vigilance, heroic: 5 yd for 10 s, 3 % a second.
    {NPC_TOS_MARK, 7.0f, SPELL_MAIDEN_LIGHT_REMANENCE},
    {NPC_TOS_MARK, 7.0f, SPELL_MAIDEN_FEL_REMANENCE},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Inquisition. NearRadius: 4 torment every two seconds within 11 yd, 32 in one full energy. A hundred of them mean
    // 20 s in which hardly a blow hits. The tank stays: Atrigan only follows him slowly.
    {NPC_ATRIGAN, SPELL_ATRIGAN_BONE_SAW, SPELL_ATRIGAN_BONE_SAW, 0, 13.5f, ROLE_NOT_TANK},
    {NPC_BELAC, SPELL_BELAC_FEL_SQUALL, SPELL_BELAC_FEL_SQUALL, 0, 13.5f, ROLE_NOT_TANK},
    // Sassz'ine. 8 yd round each of up to five jellyfish, 15 % each. They come out of the players themselves, so the
    // circles of a group that stands together all lie on one place.
    {NPC_SASSZINE_JELLYFISH, SPELL_JELLYFISH_THUNDERING_SHOCK, 0, 0, 10.5f},
    // Avatar. 167,145 (heroic 238,780), up to 40 %, beside him and a tenth of it 40 yd away (RuptureRealities).
    {NPC_FALLEN_AVATAR, SPELL_AVATAR_RUPTURE_UPPER, 0, 0, 38.0f, ROLE_NOT_TANK},
    // The lower hall ends 38 yd from its middle.
    {NPC_FALLEN_AVATAR, SPELL_AVATAR_RUPTURE_LOWER, 0, 0, 34.0f, ROLE_NOT_TANK},
};

constexpr ConeRule CONES[] = {
    // Inquisition. 120 degrees in all, 20 yd, up to 30 % and 20 torment every 24.5 s.
    {NPC_ATRIGAN, SPELL_ATRIGAN_SCYTHE_SWEEP, 0, 62.0f, 21.5f, 0, ROLE_NOT_TANK},
    // Desolate Host. Nine times in 54 s a narrow cone over the whole room, 15 % and then 3 % a second for 8 s. The
    // trigger in it faces its way (Cry). It is in no fight, so it only has to be near.
    {NPC_TOS_MARK, 0, SPELL_HOST_TORMENTED_CRIES, 8.0f, 46.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Goroth. CometRadius: 10 yd, two at a time (25 players: three), 12 % each.
    {SPELL_GOROTH_COMET_MARK, 12.0f},
    // Inquisition. When it ends or is dispelled it bursts within 8 yd: 12 % and 10 torment.
    {SPELL_BELAC_ECHOING_ANGUISH, 10.0f},
    // Harjatan. It bursts after 6 s and leaves a pool of 6 yd for ten minutes.
    {SPELL_HARJATAN_AQUEOUS_BURST, 8.0f},
    // Sisters. Two fires of 8 yd fall where the carrier stands and burn for 60 s.
    {SPELL_LUNASPYRE_LUNAR_BEACON, 10.0f},
    // Desolate Host, heroic. The spear throws everybody within 5 yd into the other realm.
    {SPELL_HOST_SPEAR_OF_ANGUISH, 7.5f},
    // Avatar. Three blades (25 players: five), 10 yd round everybody they fly through, 15 % each.
    {SPELL_AVATAR_BLADES_MARK, 11.5f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Kil'jaeden drops his meteors on four players at once (25 players: seven). Each place needs somebody of its own,
    // and who stands in two of them at the same time dies.
    {NPC_KILJAEDEN, 9.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Inquisition. The two share their health, and who hits the one with full energy is tormented for it.
    {NPC_ATRIGAN, SPELL_ATRIGAN_BONE_SAW, {NPC_BELAC}},
    {NPC_BELAC, SPELL_BELAC_FEL_SQUALL, {NPC_ATRIGAN}},
    // Harjatan. New ones come every 36 s. The wavemender's burst leaves pools for ten minutes, the gladiator hunts.
    {NPC_HARJATAN, 0, {NPC_HARJATAN_WAVEMENDER, NPC_HARJATAN_GLADIATOR}},
    {.bossEntry = NPC_HARJATAN,
     .bossAura = 0,
     .addEntries = {NPC_HARJATAN_WAVEMENDER, NPC_HARJATAN_GLADIATOR},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Sisters. Below a quarter of its health it screeches every 6 s, 10,946 on everybody: dead quickly.
    {NPC_YATHAE, 0, {NPC_YATHAE_MOONTALON}},
    {.bossEntry = NPC_YATHAE,
     .bossAura = 0,
     .addEntries = {NPC_YATHAE_MOONTALON},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Sassz'ine. A waverunner lets go of its bot after 12 s and fights from then on, a stalker throws murk around.
    {NPC_SASSZINE, 0, {NPC_SASSZINE_WAVERUNNER, NPC_SASSZINE_ABYSS_STALKER}},
    {.bossEntry = NPC_SASSZINE,
     .bossAura = 0,
     .addEntries = {NPC_SASSZINE_WAVERUNNER, NPC_SASSZINE_ABYSS_STALKER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Desolate Host. Each realm sees its own servants only, and new ones come all the time. The bonewarden has little
    // health, the priestess screams at one after the other.
    {NPC_ENGINE_OF_SOULS, 0, {NPC_HOST_BONEWARDEN, NPC_HOST_TEMPLAR}},
    {NPC_SOUL_QUEEN_DEJAHNA, 0, {NPC_HOST_PRIESTESS, NPC_HOST_RESIDUE}},
    // Avatar. Cleansing Protocol: 184,318 on everybody (a bot 45 %) unless her shield of 5 % breaks within 18 s. Then
    // she loses a quarter of her health. At other times the raid stays with him: what is left of her heals him.
    {NPC_AVATAR_MAIDEN, SPELL_MAIDEN_PROTOCOL_SHIELD, {NPC_AVATAR_MAIDEN}},
    // Kil'jaeden. An erupting reflection burns everybody until it is dead, the wail of the other reaches 5 yd further
    // each time. In the darkness he cannot be hit before the five souls are dead, or two minutes have gone.
    {NPC_KILJAEDEN, 0, {NPC_KILJAEDEN_ERUPTING_REFLECTION, NPC_KILJAEDEN_WAILING_REFLECTION, NPC_KILJAEDEN_SHADOWSOUL}},
    {.bossEntry = NPC_KILJAEDEN,
     .bossAura = 0,
     .addEntries = {NPC_KILJAEDEN_WAILING_REFLECTION},
     .roles = ROLE_TANK,
     .offTankOnly = true},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // Inquisition. Belac stands still at (6422.1, -803.1). Here Atrigan is 20 yd from him, so nobody who hits the one
    // is in reach of the full energy of the other. ArenaRadius 50 round (6424, -796).
    {NPC_ATRIGAN, 0, 0, 6424.5f, -775.0f, 3011.7f, 5.0f},
};

// The scripts take the boss off a tank bot by themselves (RelieveTank). These rows keep it from taunting him back.
constexpr TankSwapRule TANK_SWAPS[] = {
    // Goroth: twice the damage for 20 s.
    {NPC_GOROTH, SPELL_GOROTH_MELTED_ARMOR, 1},
    {NPC_HARJATAN, SPELL_HARJATAN_JAGGED_ABRASION, 4},
    {NPC_LUNASPYRE, SPELL_LUNASPYRE_LUNAR_FIRE, 2},
    // A part of each blow that the carrier takes goes to the whole raid.
    {NPC_SASSZINE, SPELL_SASSZINE_BURDEN_OF_PAIN, 1},
    {NPC_FALLEN_AVATAR, SPELL_AVATAR_DESOLATE, 2},
    // MaxBotWounds
    {NPC_KILJAEDEN, SPELL_KILJAEDEN_FELCLAWS_WOUND, 3},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // One tank for each of them: she has to stand in the beam of a pylon, 23 yd from him.
    {{NPC_FALLEN_AVATAR, NPC_AVATAR_MAIDEN}, true},
};

constexpr float MARK_SCAN = 45.0f;
constexpr float STEP_SCAN = 14.0f;
// The bot leaves this far before the edge, and goes this far past it.
constexpr float STEP_ENTER_MARGIN = 0.3f;
constexpr float STEP_EXIT_MARGIN = 1.0f;
constexpr float STEP_CASTER_REACH = 28.0f;
constexpr uint32 STEP_ANGLES = 12;

struct TombCircle
{
    Position Centre;
    float Radius;
};

// Two lines through a place, at right angles to each other
struct TombCross
{
    Position Centre;                         // with the direction of one of the lines
    float HalfWidth;
};

struct TombDangers
{
    std::vector<TombCircle> Circles;
    std::vector<TombCross> Crosses;

    bool IsFree(Position const& spot, float margin) const
    {
        for (TombCircle const& circle : Circles)
            if (spot.GetExactDist2d(&circle.Centre) < circle.Radius + margin)
                return false;

        for (TombCross const& cross : Crosses)
        {
            float const x = spot.GetPositionX() - cross.Centre.GetPositionX();
            float const y = spot.GetPositionY() - cross.Centre.GetPositionY();
            float const cosine = std::cos(cross.Centre.GetOrientation());
            float const sine = std::sin(cross.Centre.GetOrientation());
            if (std::min(std::abs(y * cosine - x * sine), std::abs(x * cosine + y * sine)) < cross.HalfWidth + margin)
                return false;
        }

        return true;
    }
};

Position GetTombPoint(Position const& centre, float distance, float angle)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

SpecialSpot StayHere(Player* bot)
{
    return {true, bot->GetPosition(), false, true};
}

// The nearest place outside of all dangers, if there is one in reach of the target.
SpecialSpot FindTombStepAside(Player* bot, TombDangers const& dangers, SpecialSpot const& last)
{
    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) < STEP_SCAN &&
        bot->GetExactDist2d(&last.spot) > 0.8f && dangers.IsFree(last.spot, STEP_ENTER_MARGIN))
        return last;

    if (dangers.IsFree(*bot, STEP_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    float reach = 0.0f;
    if (target && bot->IsValidAttackTarget(target))
        reach = (GetRole(bot) & ROLE_RANGED) ? STEP_CASTER_REACH + target->GetCombatReach()
                                             : bot->GetMeleeRange(target);

    for (bool const inReach : {true, false})
    {
        if (inReach && reach <= 0.0f)
            continue;

        GroundLooks looks(bot);
        for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f})
            for (uint32 i = 0; i < STEP_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(STEP_ANGLES);
                Position spot = GetTombPoint(*bot, distance, angle);
                // The second round takes only the places that the first one left out.
                bool const isInReach = reach > 0.0f && target->GetExactDist2d(&spot) <= reach;
                if (isInReach != inReach || !dangers.IsFree(spot, STEP_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && dangers.IsFree(spot, STEP_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}

// Places that somebody has to stand in

struct TombSoak
{
    Position Place;
    float Radius;
    uint8 Holders;
    bool IsForTank = false;
};

// One of the holders burns for up to nine tenths of its health: rather somebody who has that much.
constexpr float SOAK_HEALTH_PCT = 70.0f;
constexpr float SOAK_WRONG_ROLE = 100.0f;
constexpr float SOAK_TOO_WEAK = 50.0f;

// The place that this bot has to hold, or nullptr. Every bot goes through the same list and comes to the same answer.
TombSoak const* FindOwnSoak(Player* bot, std::vector<TombSoak> const& soaks)
{
    if (soaks.empty())
        return nullptr;

    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    for (TombSoak const& soak : soaks)
    {
        std::size_t missing = soak.Holders;
        std::vector<std::pair<float, Player*>> candidates;
        for (Player* member : members)
        {
            float distance = member->GetExactDist2d(&soak.Place);
            // A player goes where he likes. If he stands there, he counts.
            if (!GET_PLAYERBOT_AI(member))
            {
                if (distance < soak.Radius && missing)
                    --missing;
                continue;
            }

            if ((GetRole(member) == ROLE_TANK) != soak.IsForTank)
                distance += SOAK_WRONG_ROLE;
            if (member->GetHealthPct() < SOAK_HEALTH_PCT)
                distance += SOAK_TOO_WEAK;
            candidates.emplace_back(distance, member);
        }

        missing = std::min(missing, candidates.size());
        std::partial_sort(candidates.begin(), candidates.begin() + missing, candidates.end());
        for (std::size_t i = 0; i < missing; ++i)
        {
            if (candidates[i].second == bot)
                return &soak;

            std::erase(members, candidates[i].second);
        }
    }

    return nullptr;
}

// Inside of its own place, and outside of the others if that is possible.
SpecialSpot HoldSoak(Player* bot, TombSoak const& own, std::vector<TombSoak> const& soaks)
{
    TombDangers others;
    for (TombSoak const& soak : soaks)
        if (&soak != &own)
            others.Circles.push_back({soak.Place, soak.Radius});

    float const inside = own.Radius - 1.5f;
    if (bot->GetExactDist2d(&own.Place) < inside && others.IsFree(*bot, 0.0f))
        return StayHere(bot);

    if (!others.IsFree(own.Place, 0.0f))
        for (uint32 i = 0; i < STEP_ANGLES; ++i)
        {
            Position spot = GetTombPoint(own.Place, inside, 2.0f * float(M_PI) * float(i) / float(STEP_ANGLES));
            if (others.IsFree(spot, 0.0f) && FindGround(bot, spot))
                return {true, spot};
        }

    if (bot->GetExactDist2d(&own.Place) < 1.0f)
        return StayHere(bot);

    return {true, own.Place};
}

// A blow that everybody near its victim shares. A bot survives it alone, the script sees to that; a player does not.
void CollectMarkedPlayers(Player* bot, uint32 mark, float radius, uint8 holders, std::vector<TombSoak>& soaks)
{
    for (Player* member : GetOtherMembers(bot))
        if (!GET_PLAYERBOT_AI(member) && HasSpellAura(member, mark))
            soaks.push_back({member->GetPosition(), radius, holders});
}

// Harjatan

constexpr uint32 RAGE_FROM_ENERGY = 60;
constexpr float RAGE_RADIUS = 20.0f;
constexpr float RAGE_SPOT = 17.0f;
constexpr std::size_t RAGE_SHARES = 6;

// Unchecked Rage every 20 s, as soon as he has 100 energy (5 a second): 206,500 (heroic 289,000) shared by the bots
// within 20 yd. With fewer than five of them he hits a quarter harder for the rest of the fight. So the nearest of the
// others come closer when he is about to do it.
SpecialSpot FindHarjatanSpot(Player* bot)
{
    if (!(GetRole(bot) & ROLE_RANGED))
        return {};

    Creature* harjatan = FindEngagedBoss(bot, NPC_HARJATAN);
    if (!harjatan || harjatan->GetPower(POWER_ENERGY) < RAGE_FROM_ENERGY)
        return {};

    float const own = bot->GetExactDist2d(harjatan);
    std::size_t nearer = 0;
    for (Player* member : GetOtherMembers(bot))
        if (member->GetExactDist2d(harjatan) < own)
            ++nearer;

    if (nearer >= RAGE_SHARES)
        return {};

    if (own < RAGE_RADIUS)
        return StayHere(bot);

    Position spot = GetTombPoint(*harjatan, RAGE_SPOT, harjatan->GetAngle(bot));
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot{};
}

// The Desolate Host

constexpr float SOULBIND_NEAR = 4.0f;

// Two players are bound across the realms: 4 % every two seconds for everybody within 10 yd of either, until they stand
// within 5 yd. Two bots are freed after 8 s, a bot and a player only after 60 s.
SpecialSpot FindDesolateHostSpot(Player* bot)
{
    if (!HasSpellAura(bot, SPELL_HOST_SOULBIND))
        return {};

    Player* partner = nullptr;
    for (Player* member : GetOtherMembers(bot))
        if (HasSpellAura(member, SPELL_HOST_SOULBIND) &&
            (!partner || bot->GetExactDist2d(member) < bot->GetExactDist2d(partner)))
            partner = member;

    if (!partner || bot->GetExactDist2d(partner) < SOULBIND_NEAR)
        return {};

    return {true, partner->GetPosition()};
}

// Fallen Avatar

// FissureRadius and the radius of the mark, with the reach of the player
constexpr float FISSURE_RADIUS = 7.5f;
constexpr float DARK_MARK_RADIUS = 9.5f;

SpecialSpot FindFallenAvatarSpot(Player* bot)
{
    if (GetRole(bot) == ROLE_TANK)
        return {};

    std::vector<TombSoak> soaks;
    // Dark Mark: 122,944 shared by all within 8 yd.
    CollectMarkedPlayers(bot, SPELL_AVATAR_DARK_MARK, DARK_MARK_RADIUS, 5, soaks);
    // Touch of Sargeras, heroic: those in a fissure share its blow. One with nobody in it takes 25 % of everybody.
    if (bot->GetMap()->IsHeroic())
        for (Creature* mark : GetLiving(bot, NPC_TOS_MARK, MARK_SCAN))
            if (HasSpellAura(mark, SPELL_AVATAR_FISSURE_LOOK))
                soaks.push_back({mark->GetPosition(), FISSURE_RADIUS, 3});

    TombSoak const* own = FindOwnSoak(bot, soaks);
    return own ? HoldSoak(bot, *own, soaks) : SpecialSpot{};
}

// Kil'jaeden

// RainRadius 3 and HailRadius 6, with the reach of the player
constexpr float RAIN_RADIUS = 4.5f;
constexpr float HAIL_RADIUS = 7.5f;
constexpr float SAME_METEOR = 2.0f;
// Half the width of a line of fire and the end of the line at the player's side
constexpr float FOCUSED_RADIUS = 5.0f;
constexpr float RIFT_RADIUS = 15.0f;
constexpr float RIFT_SPOT = 11.0f;
constexpr float RIFT_SCAN = 150.0f;
// Burst: 4.8 yd to each side of the four arms, measured from the middle of the player
constexpr float OBELISK_HALF_WIDTH = 5.0f;
constexpr float OBELISK_SCAN = 100.0f;

// Darkness of a Thousand Souls, every 90 s in the last part: 35 % and 32 % more in ten seconds for everybody who is not
// within 15 yd of the open rift. He goes to the middle of the deck three seconds before he casts, and the way can be
// 60 yd long. Whoever stays in the rift loses 3 % a second, so nobody goes there sooner.
SpecialSpot FindRiftSpot(Player* bot, Creature* kiljaeden)
{
    if (kiljaeden->GetReactState() != REACT_PASSIVE && !IsCasting(kiljaeden, SPELL_KILJAEDEN_THOUSAND_SOULS))
        return {};

    for (Creature* mark : GetLiving(bot, NPC_TOS_MARK, RIFT_SCAN))
    {
        if (!HasSpellAura(mark, SPELL_KILJAEDEN_RIFT_OPEN))
            continue;

        if (bot->GetExactDist2d(mark) < RIFT_RADIUS - 2.0f)
            return StayHere(bot);

        Position spot = GetTombPoint(*mark, RIFT_SPOT, mark->GetAngle(bot));
        if (!FindGround(bot, spot))
            spot = mark->GetPosition();
        return {true, spot};
    }

    return {};
}

SpecialSpot FindKiljaedenSpot(Player* bot, SpecialSpot const& last)
{
    Creature* kiljaeden = FindEngagedBoss(bot, NPC_KILJAEDEN);
    if (!kiljaeden || HasSpellAura(kiljaeden, SPELL_KILJAEDEN_NETHER_GALE))
        return {};

    SpecialSpot const rift = FindRiftSpot(bot, kiljaeden);
    if (rift.active)
        return rift;

    // Armageddon. One bot in each circle takes the meteor (24 % and half its health again in ten seconds, the big one
    // more), the others stay out. A meteor that hits nobody takes 38 % of everybody.
    std::vector<TombSoak> soaks;
    TombDangers dangers;
    for (Creature* mark : GetLiving(bot, NPC_TOS_MARK, MARK_SCAN))
    {
        bool const isHail = HasSpellAura(mark, SPELL_KILJAEDEN_HAIL_LOOK);
        if (!isHail && !HasSpellAura(mark, SPELL_KILJAEDEN_RAIN_LOOK))
            continue;

        TombSoak const soak = {mark->GetPosition(), isHail ? HAIL_RADIUS : RAIN_RADIUS, 1, isHail};
        dangers.Circles.push_back({soak.Place, soak.Radius});
        // Two on the same place: whoever takes one takes both.
        if (std::none_of(soaks.begin(), soaks.end(), [&soak](TombSoak const& other)
            {
                return soak.Place.GetExactDist2d(&other.Place) < SAME_METEOR;
            }))
            soaks.push_back(soak);
    }

    // Focused Dreadflame: 103,259 (heroic 154,889) shared by all in the line from him to the marked one.
    CollectMarkedPlayers(bot, SPELL_KILJAEDEN_FOCUSED_MARK, FOCUSED_RADIUS, 4, soaks);
    // The list has to be in the same order for every bot, whichever mark is nearest to it.
    std::sort(soaks.begin(), soaks.end(), [](TombSoak const& left, TombSoak const& right)
    {
        return std::pair(left.Place.GetPositionX(), left.Place.GetPositionY()) <
               std::pair(right.Place.GetPositionX(), right.Place.GetPositionY());
    });
    if (TombSoak const* own = FindOwnSoak(bot, soaks))
        return HoldSoak(bot, *own, soaks);

    // One to five obelisks burst in a cross over the whole deck, 15 % for each arm.
    for (Creature* obelisk : GetLiving(bot, NPC_KILJAEDEN_OBELISK, OBELISK_SCAN))
        if (HasSpellAura(obelisk, SPELL_KILJAEDEN_OBELISK_GLOW))
            dangers.Crosses.push_back({obelisk->GetPosition(), OBELISK_HALF_WIDTH});

    return FindTombStepAside(bot, dangers, last);
}

SpecialSpot FindTombOfSargerasSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    std::optional<uint32> const encounter = EncounterHelpers::GetBossInProgress(bot, 1676);
    if (!encounter)
        return {};

    switch (*encounter)
    {
        case ENCOUNTER_TOS_HARJATAN:
            return FindHarjatanSpot(bot);
        case ENCOUNTER_TOS_DESOLATE_HOST:
            return FindDesolateHostSpot(bot);
        case ENCOUNTER_TOS_FALLEN_AVATAR:
            return FindFallenAvatarSpot(bot);
        case ENCOUNTER_TOS_KILJAEDEN:
            return FindKiljaedenSpot(bot, last);
        default:
            return {};
    }
}
}  // namespace

DungeonRules const RULES_LEGION_TOMB_OF_SARGERAS = {
    .mapId = 1676,
    .strategy = "legion-tos",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindTombOfSargerasSpot,
};
}  // namespace MopDungeonBots
