/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CataCommonShared.h"

#include <cmath>
#include <list>

#include "Creature.h"
#include "Player.h"
#include "Playerbots.h"
#include "SpellAuras.h"
#include "SpellMgr.h"

namespace
{
using namespace CataDungeonBots;

enum CataMapIds : uint32
{
    MAP_BLACKROCK_CAVERNS = 645,
    MAP_GRIM_BATOL = 670,
    MAP_THE_STONECORE = 725,
    MAP_LOST_CITY_OF_THE_TOLVIR = 755,
};

enum CataNpcIds : uint32
{
    // The Stonecore
    NPC_OZRUK = 42188,
    NPC_GRAVITY_WELL = 42499,
    NPC_LAVA_FISSURE = 43242,

    // Lost City of the Tol'vir
    NPC_HEAVENS_FURY = 43801,
    NPC_SIAMAT = 44819,
    NPC_TOLVIR_LAND_MINE = 44840,
    NPC_SERVANT_OF_SIAMAT_1 = 45259,
    NPC_SERVANT_OF_SIAMAT_2 = 45268,
    NPC_SERVANT_OF_SIAMAT_3 = 45269,
    NPC_BLAZE_OF_THE_HEAVENS_FLAME = 48907,

    // Grim Batol
    NPC_DRAHGA_SHADOWBURNER = 40319,
    NPC_INVOKED_FLAMING_SPIRIT = 40357,
    NPC_ERUDAX = 40484,
    NPC_SHADOW_GALE_STALKER = 40567,
    NPC_FACELESS_CORRUPTOR_1 = 40600,
    NPC_FACELESS_CORRUPTOR_2 = 48844,

    // Blackrock Caverns
    NPC_ROMOGG_BONECRUSHER = 39665,
    NPC_KARSH_STEELBENDER = 39698,
    NPC_CHAINS_OF_WOE = 40447,
};

enum CataSpellIds : uint32
{
    SPELL_OZRUK_SHATTER = 78807,
    SPELL_OZRUK_ELEMENTIUM_SPIKE_SHIELD = 78835,
    SPELL_SIAMAT_DEFLECTING_WINDS = 84589,
    SPELL_KARSH_SUPERHEATED_ARMOR = 75846,
    SPELL_KARSH_SUPERHEATED_ARMOR_HC = 93567,
};

constexpr float BOSS_SCAN = 100.0f;
constexpr float ADD_SCAN = 60.0f;

// Gravity Well: pull 79332 and damage 79249 hit in 10 yd. Lava Fissure: eruption 80800 hits in 5 yd. Land Mine:
// a player in 2 yd sets it off (83112). Invoked Flaming Spirit: its Supernova (75238) hits in 10 yd.
// Barim: Heaven's Fury (81942) hits in 4 yd, each flame of the phoenix' trail (91196) in 3 yd until Repentance ends it.
constexpr HazardRule HAZARDS[] = {
    {MAP_THE_STONECORE, NPC_GRAVITY_WELL, 12.0f, false},
    {MAP_THE_STONECORE, NPC_LAVA_FISSURE, 6.5f, false},
    {MAP_LOST_CITY_OF_THE_TOLVIR, NPC_TOLVIR_LAND_MINE, 4.5f, false},
    {MAP_LOST_CITY_OF_THE_TOLVIR, NPC_HEAVENS_FURY, 5.5f, false},
    {MAP_LOST_CITY_OF_THE_TOLVIR, NPC_BLAZE_OF_THE_HEAVENS_FLAME, 5.0f, false},
    {MAP_GRIM_BATOL, NPC_INVOKED_FLAMING_SPIRIT, 12.0f, true},
};

// Ozruk: Shatter (3 s cast) hits in 15 yd. The boss script casts it when Elementium Spike Shield (10 s) ends.
constexpr RunOutRule RUN_OUTS[] = {
    {MAP_THE_STONECORE, NPC_OZRUK, SPELL_OZRUK_SHATTER, SPELL_OZRUK_ELEMENTIUM_SPIKE_SHIELD, 4000, 18.0f},
};

// Erudax: Shadow Gale spares only the players within 5 yd (2D) of its stalker. The stalker lives 15 s (75655).
constexpr SafeZoneRule SAFE_ZONES[] = {
    {MAP_GRIM_BATOL, NPC_ERUDAX, NPC_SHADOW_GALE_STALKER, 2.0f, 3.5f},
};

// Siamat: Deflecting Winds stays until the servants die. The Faceless Corruptors heal Erudax. The flaming spirit
// explodes at its target, so only the ranged DPS attack it.
constexpr PriorityAddRule PRIORITY_ADDS[] = {
    {MAP_LOST_CITY_OF_THE_TOLVIR,
     NPC_SIAMAT,
     SPELL_SIAMAT_DEFLECTING_WINDS,
     {NPC_SERVANT_OF_SIAMAT_1, NPC_SERVANT_OF_SIAMAT_2, NPC_SERVANT_OF_SIAMAT_3},
     false},
    {MAP_GRIM_BATOL, NPC_ERUDAX, 0, {NPC_FACELESS_CORRUPTOR_1, NPC_FACELESS_CORRUPTOR_2, 0}, false},
    {MAP_GRIM_BATOL, NPC_DRAHGA_SHADOWBURNER, 0, {NPC_INVOKED_FLAMING_SPIRIT, 0, 0}, true},
    // Rom'ogg: Chains of Woe (75539) pulls the party to him and roots it, The Skullcracker follows 3 s later. Killing
    // the chains frees everyone.
    {MAP_BLACKROCK_CAVERNS, NPC_ROMOGG_BONECRUSHER, 0, {NPC_CHAINS_OF_WOE, 0, 0}, false},
};

// Karsh: Quicksilver Armor (75842) takes 99 % off all damage. Each second he stands in the lava fountain (the
// Invisible Stalker 39842 at the hot spot; boss_karsh_steelbender.cpp spell_karsh_quicksilver_armor) removes it and
// adds a stack of Superheated Quicksilver Armor (17 s, +5 % damage taken per stack). Every new stack casts Heat Wave
// (1,500 x stacks) on the party and every melee hit adds Burning Metal (1,500 x stacks), so the tank keeps him at
// 3-9 stacks and lets the aura run out at 10, after which the armor comes back. His combat reach is 5: in the
// fountain check his centre must be within about 7 yd of the stalker, so the tank stands 3 yd past it; the cool
// spot is 19 yd out (mmaps probe 2026-12-18: one or two polys from the fountain to both spots).
constexpr BossDragRule BOSS_DRAGS[] = {
    {MAP_BLACKROCK_CAVERNS,
     NPC_KARSH_STEELBENDER,
     SPELL_KARSH_SUPERHEATED_ARMOR,
     SPELL_KARSH_SUPERHEATED_ARMOR_HC,
     3,
     10,
     6000,
     237.295f,
     784.776f,
     95.992f,
     3.0f,
     254.0f,
     793.9f,
     95.9f},
};

bool WantsHotSpot(Creature* boss, BossDragRule const& rule)
{
    Aura const* heat = boss->GetAura(rule.heatAura);
    if (!heat && rule.heatAuraHeroic)
        heat = boss->GetAura(rule.heatAuraHeroic);

    if (!heat)
        return true;

    uint8 const stacks = heat->GetStackAmount();
    if (stacks >= rule.maxStacks)
        return false;

    return stacks < rule.minStacks || heat->GetDuration() <= rule.refreshMs;
}

Creature* FindEngagedBoss(Player* bot, uint32 entry)
{
    if (!bot->IsInCombat())
        return nullptr;

    Creature* boss = bot->FindNearestCreature(entry, BOSS_SCAN);
    return boss && boss->IsInCombat() ? boss : nullptr;
}
}  // namespace

namespace CataDungeonBots
{
HazardRule const* FindHazardRule(uint32 mapId, uint32 entry)
{
    for (HazardRule const& rule : HAZARDS)
        if (rule.mapId == mapId && rule.entry == entry)
            return &rule;

    return nullptr;
}

RunOutRule const* FindRunOutRule(uint32 mapId, uint32 bossEntry)
{
    for (RunOutRule const& rule : RUN_OUTS)
        if (rule.mapId == mapId && rule.bossEntry == bossEntry)
            return &rule;

    return nullptr;
}

SafeZoneRule const* FindSafeZoneRule(uint32 mapId, uint32 anchorEntry)
{
    for (SafeZoneRule const& rule : SAFE_ZONES)
        if (rule.mapId == mapId && rule.anchorEntry == anchorEntry)
            return &rule;

    return nullptr;
}

BossDragRule const* FindBossDragRule(uint32 mapId, uint32 bossEntry)
{
    for (BossDragRule const& rule : BOSS_DRAGS)
        if (rule.mapId == mapId && rule.bossEntry == bossEntry)
            return &rule;

    return nullptr;
}

ObjectGuid FindHazardGuid(Player* bot)
{
    Creature* deepest = nullptr;
    float deepestDepth = 0.0f;
    for (HazardRule const& rule : HAZARDS)
    {
        if (rule.mapId != bot->GetMapId())
            continue;

        std::list<Creature*> hazards;
        bot->GetCreatureListWithEntryInGrid(hazards, rule.entry, rule.keepRadius);
        for (Creature* hazard : hazards)
        {
            if (!hazard || !hazard->IsAlive() || (rule.onlyWhenItsVictim && hazard->GetVictim() != bot))
                continue;

            float const depth = rule.keepRadius - bot->GetExactDist(hazard);
            if (depth > deepestDepth)
            {
                deepestDepth = depth;
                deepest = hazard;
            }
        }
    }

    return deepest ? deepest->GetGUID() : ObjectGuid::Empty;
}

std::vector<Position> CollectOtherHazards(Player* bot, Creature* except, float keepRadius)
{
    std::vector<Position> centres;
    std::list<Creature*> hazards;
    bot->GetCreatureListWithEntryInGrid(hazards, except->GetEntry(), keepRadius * 3.0f);
    for (Creature* hazard : hazards)
        if (hazard && hazard != except && hazard->IsAlive())
            centres.push_back(hazard->GetPosition());

    return centres;
}

ObjectGuid FindRunOutBossGuid(Player* bot)
{
    for (RunOutRule const& rule : RUN_OUTS)
    {
        if (rule.mapId != bot->GetMapId())
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry);
        if (!boss)
            continue;

        // On Heroic and Mythic the boss casts the difficulty's version of the spell.
        if (rule.castSpell && boss->FindCurrentSpellBySpellId(sSpellMgr->GetSpellIdForDifficulty(rule.castSpell, boss)))
            return boss->GetGUID();

        if (rule.warnAura)
            if (Aura const* aura = boss->GetAura(sSpellMgr->GetSpellIdForDifficulty(rule.warnAura, boss)))
                if (aura->GetDuration() <= rule.warnMs)
                    return boss->GetGUID();
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindSafeZoneAnchorGuid(Player* bot)
{
    for (SafeZoneRule const& rule : SAFE_ZONES)
    {
        if (rule.mapId != bot->GetMapId() || !FindEngagedBoss(bot, rule.bossEntry))
            continue;

        if (Creature* anchor = bot->FindNearestCreature(rule.anchorEntry, BOSS_SCAN))
            return anchor->GetGUID();
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindPriorityAddGuid(Player* bot)
{
    if (!PlayerbotAI::IsDps(bot))
        return ObjectGuid::Empty;

    for (PriorityAddRule const& rule : PRIORITY_ADDS)
    {
        if (rule.mapId != bot->GetMapId() || (rule.rangedOnly && !PlayerbotAI::IsRangedDps(bot)))
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry);
        if (!boss || (rule.bossAura && !boss->HasAura(rule.bossAura)))
            continue;

        Creature* best = nullptr;
        float bestDist = ADD_SCAN;
        for (uint32 entry : rule.addEntries)
        {
            if (!entry)
                continue;

            std::list<Creature*> adds;
            bot->GetCreatureListWithEntryInGrid(adds, entry, ADD_SCAN);
            for (Creature* add : adds)
            {
                if (!add || !add->IsAlive() || !bot->IsValidAttackTarget(add))
                    continue;

                float const dist = bot->GetExactDist(add);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    best = add;
                }
            }
        }

        if (best)
            return best->GetGUID();
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindDragBossGuid(Player* bot)
{
    if (!PlayerbotAI::IsTank(bot))
        return ObjectGuid::Empty;

    for (BossDragRule const& rule : BOSS_DRAGS)
    {
        if (rule.mapId != bot->GetMapId())
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry);
        if (boss && boss->GetVictim() == bot)
            return boss->GetGUID();
    }

    return ObjectGuid::Empty;
}

Position GetDragSpot(Creature* boss, BossDragRule const& rule)
{
    if (!WantsHotSpot(boss, rule))
        return Position(rule.coolX, rule.coolY, rule.coolZ);

    Position const hot(rule.hotX, rule.hotY, rule.hotZ);
    if (boss->GetExactDist2d(&hot) < 0.5f)
        return hot;

    // Beyond the hot spot on the line from the boss, so the boss walks onto it after the tank.
    float const angle = boss->GetAngle(&hot);
    return Position(rule.hotX + std::cos(angle) * rule.hotOvershoot, rule.hotY + std::sin(angle) * rule.hotOvershoot,
                    rule.hotZ);
}
}  // namespace CataDungeonBots
