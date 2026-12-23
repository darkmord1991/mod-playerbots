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
        creators["maraudon"] = &DungeonStrategyContext::maraudon;       // Maraudon

        // Burning Crusade
        creators["tbc-ac"] = &DungeonStrategyContext::tbc_ac;           // Auchindoun: Auchenai Crypts
        creators["tbc-seth"] = &DungeonStrategyContext::tbc_seth;       // Auchindoun: Sethekk Halls
        creators["tbc-mech"] = &DungeonStrategyContext::tbc_mech;       // Tempest Keep: The Mechanar
        creators["tbc-ub"] = &DungeonStrategyContext::tbc_ub;           // Coilfang Reservoir: The Underbog
        creators["tbc-mgt"] = &DungeonStrategyContext::tbc_mgt;         // Magisters' Terrace
        creators["tbc-ramp"] = &DungeonStrategyContext::tbc_ramp;       // Hellfire Citadel: Hellfire Ramparts

        // Wrath of the Lich King
        creators["wotlk-uk"] = &DungeonStrategyContext::wotlk_uk;       // Utgarde Keep
        creators["wotlk-nex"] = &DungeonStrategyContext::wotlk_nex;     // The Nexus
        creators["wotlk-an"] = &DungeonStrategyContext::wotlk_an;       // Azjol-Nerub
        creators["wotlk-ok"] = &DungeonStrategyContext::wotlk_ok;       // Ahn'kahet: The Old Kingdom
        creators["wotlk-dtk"] = &DungeonStrategyContext::wotlk_dtk;     // Drak'Tharon Keep
        creators["wotlk-vh"] = &DungeonStrategyContext::wotlk_vh;       // The Violet Hold
        creators["wotlk-gd"] = &DungeonStrategyContext::wotlk_gd;       // Gundrak
        creators["wotlk-hos"] = &DungeonStrategyContext::wotlk_hos;     // Halls of Stone
        creators["wotlk-hol"] = &DungeonStrategyContext::wotlk_hol;     // Halls of Lightning
        creators["wotlk-occ"] = &DungeonStrategyContext::wotlk_occ;     // The Oculus
        creators["wotlk-up"] = &DungeonStrategyContext::wotlk_up;       // Utgarde Pinnacle
        creators["wotlk-cos"] = &DungeonStrategyContext::wotlk_cos;     // The Culling of Stratholme
        creators["wotlk-toc"] = &DungeonStrategyContext::wotlk_toc;     // Trial of the Champion
        creators["wotlk-pos"] = &DungeonStrategyContext::wotlk_pos;     // Pit of Saron
        creators["wotlk-fos"] = &DungeonStrategyContext::wotlk_fos;     // The Forge of Souls

        // Cataclysm (DarkChaos ports)
        creators["cata-vp"] = &DungeonStrategyContext::cata_vp;         // The Vortex Pinnacle
        creators["cata-sc"] = &DungeonStrategyContext::cata_sc;         // The Stonecore
        creators["cata-lc"] = &DungeonStrategyContext::cata_lc;         // Lost City of the Tol'vir
        creators["cata-gb"] = &DungeonStrategyContext::cata_gb;         // Grim Batol
        creators["cata-brc"] = &DungeonStrategyContext::cata_brc;       // Blackrock Caverns

        // Mists of Pandaria (DarkChaos ports)
        creators["mop-spm"] = &DungeonStrategyContext::mop_spm;         // Shado-Pan Monastery
        creators["mop-tjs"] = &DungeonStrategyContext::mop_tjs;         // Temple of the Jade Serpent
        creators["mop-ssb"] = &DungeonStrategyContext::mop_ssb;         // Stormstout Brewery
        creators["mop-gss"] = &DungeonStrategyContext::mop_gss;         // Gate of the Setting Sun
        creators["mop-mgp"] = &DungeonStrategyContext::mop_mgp;         // Mogu'shan Palace
        creators["mop-sh"] = &DungeonStrategyContext::mop_sh;           // Scarlet Halls
        creators["mop-sm"] = &DungeonStrategyContext::mop_sm;           // Scarlet Monastery
        creators["mop-scholo"] = &DungeonStrategyContext::mop_scholo;   // Scholomance (Mists of Pandaria)
        creators["mop-snt"] = &DungeonStrategyContext::mop_snt;         // Siege of Niuzao Temple
    }

private:
    static Strategy* maraudon(PlayerbotAI* botAI) { return new VanillaDungeonMaraudonStrategy(botAI); }
    static Strategy* tbc_ac(PlayerbotAI* botAI) { return new TbcDungeonAuchenaiCryptsStrategy(botAI); }
    static Strategy* tbc_seth(PlayerbotAI* botAI) { return new TbcDungeonSethekkHallsStrategy(botAI); }
    static Strategy* tbc_mech(PlayerbotAI* botAI) { return new TbcDungeonMechanarStrategy(botAI); }
    static Strategy* tbc_ub(PlayerbotAI* botAI) { return new TbcDungeonUnderbogStrategy(botAI); }
    static Strategy* tbc_mgt(PlayerbotAI* botAI) { return new TbcDungeonMagistersTerraceStrategy(botAI); }
    static Strategy* tbc_ramp(PlayerbotAI* botAI) { return new TbcDungeonHellfireRampartsStrategy(botAI); }
    static Strategy* wotlk_uk(PlayerbotAI* botAI) { return new WotlkDungeonUKStrategy(botAI); }
    static Strategy* wotlk_nex(PlayerbotAI* botAI) { return new WotlkDungeonNexStrategy(botAI); }
    static Strategy* wotlk_an(PlayerbotAI* botAI) { return new WotlkDungeonANStrategy(botAI); }
    static Strategy* wotlk_ok(PlayerbotAI* botAI) { return new WotlkDungeonOKStrategy(botAI); }
    static Strategy* wotlk_dtk(PlayerbotAI* botAI) { return new WotlkDungeonDTKStrategy(botAI); }
    static Strategy* wotlk_vh(PlayerbotAI* botAI) { return new WotlkDungeonVHStrategy(botAI); }
    static Strategy* wotlk_gd(PlayerbotAI* botAI) { return new WotlkDungeonGDStrategy(botAI); }
    static Strategy* wotlk_hos(PlayerbotAI* botAI) { return new WotlkDungeonHoSStrategy(botAI); }
    static Strategy* wotlk_hol(PlayerbotAI* botAI) { return new WotlkDungeonHoLStrategy(botAI); }
    static Strategy* wotlk_occ(PlayerbotAI* botAI) { return new WotlkDungeonOccStrategy(botAI); }
    static Strategy* wotlk_up(PlayerbotAI* botAI) { return new WotlkDungeonUPStrategy(botAI); }
    static Strategy* wotlk_cos(PlayerbotAI* botAI) { return new WotlkDungeonCoSStrategy(botAI); }
    static Strategy* wotlk_fos(PlayerbotAI* botAI) { return new WotlkDungeonFoSStrategy(botAI); }
    static Strategy* wotlk_pos(PlayerbotAI* botAI) { return new WotlkDungeonPoSStrategy(botAI); }
    static Strategy* wotlk_toc(PlayerbotAI* botAI) { return new WotlkDungeonToCStrategy(botAI); }
    static Strategy* cata_vp(PlayerbotAI* botAI) { return new CataDungeonVPStrategy(botAI); }
    static Strategy* cata_sc(PlayerbotAI* botAI) { return new CataDungeonCommonStrategy(botAI, "cata-sc"); }
    static Strategy* cata_lc(PlayerbotAI* botAI) { return new CataDungeonCommonStrategy(botAI, "cata-lc"); }
    static Strategy* cata_gb(PlayerbotAI* botAI) { return new CataDungeonCommonStrategy(botAI, "cata-gb"); }
    static Strategy* cata_brc(PlayerbotAI* botAI) { return new CataDungeonCommonStrategy(botAI, "cata-brc"); }
    static Strategy* mop_spm(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-spm"); }
    static Strategy* mop_tjs(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-tjs"); }
    static Strategy* mop_ssb(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-ssb"); }
    static Strategy* mop_gss(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-gss"); }
    static Strategy* mop_mgp(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-mgp"); }
    static Strategy* mop_sh(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-sh"); }
    static Strategy* mop_sm(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-sm"); }
    static Strategy* mop_scholo(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-scholo"); }
    static Strategy* mop_snt(PlayerbotAI* botAI) { return new MopDungeonCommonStrategy(botAI, "mop-snt"); }
};

#endif
