/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEONSTRATEGYCONTEXT_H
#define PLAYERBOTS_DUNGEONSTRATEGYCONTEXT_H

#include "ACStrategy.h"
#include "AKStrategy.h"
#include "ANStrategy.h"
#include "CataCommonStrategy.h"
#include "MopCommonStrategy.h"
#include "CoSStrategy.h"
#include "DTKStrategy.h"
#include "FoSStrategy.h"
#include "GDStrategy.h"
#include "HoLStrategy.h"
#include "HoSStrategy.h"
#include "MaraStrategy.h"
#include "MechStrategy.h"
#include "MgTStrategy.h"
#include "NexStrategy.h"
#include "OCStrategy.h"
#include "PoSStrategy.h"
#include "RampStrategy.h"
#include "SethStrategy.h"
#include "Strategy.h"
#include "TOCStrategy.h"
#include "UBStrategy.h"
#include "UKStrategy.h"
#include "UPStrategy.h"
#include "VPStrategy.h"
#include "VHStrategy.h"

class DungeonStrategyContext : public NamedObjectContext<Strategy>
{
public:
    DungeonStrategyContext() : NamedObjectContext<Strategy>(false, true)
    {
        // Vanilla
        Register<VanillaDungeonMaraudonStrategy>("maraudon");  // Maraudon

        // Burning Crusade
        Register<TbcDungeonAuchenaiCryptsStrategy>("tbc-ac");  // Auchindoun: Auchenai Crypts
        Register<TbcDungeonSethekkHallsStrategy>("tbc-seth");  // Auchindoun: Sethekk Halls
        Register<TbcDungeonMechanarStrategy>("tbc-mech");  // Tempest Keep: The Mechanar
        Register<TbcDungeonUnderbogStrategy>("tbc-ub");  // Coilfang Reservoir: The Underbog
        Register<TbcDungeonMagistersTerraceStrategy>("tbc-mgt");  // Magisters' Terrace
        // Hellfire Citadel: Hellfire Ramparts
        Register<TbcDungeonHellfireRampartsStrategy>("tbc-ramp");

        // Wrath of the Lich King
        Register<WotlkDungeonUKStrategy>("wotlk-uk");  // Utgarde Keep
        Register<WotlkDungeonNexStrategy>("wotlk-nex");  // The Nexus
        Register<WotlkDungeonANStrategy>("wotlk-an");  // Azjol-Nerub
        Register<WotlkDungeonOKStrategy>("wotlk-ok");  // Ahn'kahet: The Old Kingdom
        Register<WotlkDungeonDTKStrategy>("wotlk-dtk");  // Drak'Tharon Keep
        Register<WotlkDungeonVHStrategy>("wotlk-vh");  // The Violet Hold
        Register<WotlkDungeonGDStrategy>("wotlk-gd");  // Gundrak
        Register<WotlkDungeonHoSStrategy>("wotlk-hos");  // Halls of Stone
        Register<WotlkDungeonHoLStrategy>("wotlk-hol");  // Halls of Lightning
        Register<WotlkDungeonOccStrategy>("wotlk-occ");  // The Oculus
        Register<WotlkDungeonUPStrategy>("wotlk-up");  // Utgarde Pinnacle
        Register<WotlkDungeonCoSStrategy>("wotlk-cos");  // The Culling of Stratholme
        Register<WotlkDungeonToCStrategy>("wotlk-toc");  // Trial of the Champion
        Register<WotlkDungeonPoSStrategy>("wotlk-pos");  // Pit of Saron
        Register<WotlkDungeonFoSStrategy>("wotlk-fos");  // The Forge of Souls
        // Cataclysm (DarkChaos ports)
        Register<CataDungeonVPStrategy>("cata-vp"); // The Vortex Pinnacle
        RegisterNamed<CataDungeonCommonStrategy>("cata-sc"); // The Stonecore
        RegisterNamed<CataDungeonCommonStrategy>("cata-lc"); // Lost City of the Tol'vir
        RegisterNamed<CataDungeonCommonStrategy>("cata-gb"); // Grim Batol
        RegisterNamed<CataDungeonCommonStrategy>("cata-brc"); // Blackrock Caverns
        // Mists of Pandaria (DarkChaos ports)
        RegisterNamed<MopDungeonCommonStrategy>("mop-spm"); // Shado-Pan Monastery
        RegisterNamed<MopDungeonCommonStrategy>("mop-tjs"); // Temple of the Jade Serpent
        RegisterNamed<MopDungeonCommonStrategy>("mop-ssb"); // Stormstout Brewery
        RegisterNamed<MopDungeonCommonStrategy>("mop-gss"); // Gate of the Setting Sun
        RegisterNamed<MopDungeonCommonStrategy>("mop-mgp"); // Mogu'shan Palace
        RegisterNamed<MopDungeonCommonStrategy>("mop-sh"); // Scarlet Halls
        RegisterNamed<MopDungeonCommonStrategy>("mop-sm"); // Scarlet Monastery
        RegisterNamed<MopDungeonCommonStrategy>("mop-scholo"); // Scholomance (Mists of Pandaria)
        RegisterNamed<MopDungeonCommonStrategy>("mop-snt"); // Siege of Niuzao Temple
        // Legion, Broken Isles (DarkChaos ports)
        RegisterNamed<MopDungeonCommonStrategy>("legion-eoa"); // Eye of Azshara
        RegisterNamed<MopDungeonCommonStrategy>("legion-votw"); // Vault of the Wardens
        RegisterNamed<MopDungeonCommonStrategy>("legion-dht"); // Darkheart Thicket
        RegisterNamed<MopDungeonCommonStrategy>("legion-brh"); // Black Rook Hold
        RegisterNamed<MopDungeonCommonStrategy>("legion-nl"); // Neltharion's Lair
        RegisterNamed<MopDungeonCommonStrategy>("legion-hov"); // Halls of Valor
        RegisterNamed<MopDungeonCommonStrategy>("legion-mos"); // Maw of Souls
        RegisterNamed<MopDungeonCommonStrategy>("legion-cos"); // Court of Stars
        RegisterNamed<MopDungeonCommonStrategy>("legion-arc"); // The Arcway
        RegisterNamed<MopDungeonCommonStrategy>("legion-vh"); // Assault on Violet Hold
        RegisterNamed<MopDungeonCommonStrategy>("legion-kara"); // Return to Karazhan
        RegisterNamed<MopDungeonCommonStrategy>("legion-coen"); // Cathedral of Eternal Night
        RegisterNamed<MopDungeonCommonStrategy>("legion-seat"); // Seat of the Triumvirate
    }
};

#endif
