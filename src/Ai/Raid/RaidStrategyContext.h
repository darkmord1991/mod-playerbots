/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_RAIDSTRATEGYCONTEXT_H
#define PLAYERBOTS_RAIDSTRATEGYCONTEXT_H

#include "Aq20Strategy.h"
#include "Aq40Strategy.h"
#include "BTStrategy.h"
#include "BWLStrategy.h"
#include "EoEStrategy.h"
#include "GruulStrategy.h"
#include "HyjalStrategy.h"
#include "ICCStrategy.h"
#include "KaraStrategy.h"
#include "MCStrategy.h"
#include "MagStrategy.h"
#include "MopCommonStrategy.h"
#include "Naxx160Strategy.h"
#include "NaxxStrategy.h"
#include "OSStrategy.h"
#include "OnyStrategy.h"
#include "RSStrategy.h"
#include "SSCStrategy.h"
#include "SWPStrategy.h"
#include "Strategy.h"
#include "TKStrategy.h"
#include "UldStrategy.h"
#include "VoAStrategy.h"
#include "ZAStrategy.h"
#include "ZGStrategy.h"

class RaidStrategyContext : public NamedObjectContext<Strategy>
{
public:
    RaidStrategyContext() : NamedObjectContext<Strategy>(false, true)
    {
        Register<RaidAq20Strategy>("aq20");
        Register<RaidAq40Strategy>("aq40");
        Register<RaidMcStrategy>("moltencore");
        Register<RaidBwlStrategy>("bwl");
        Register<RaidZulGurubStrategy>("zulgurub");
        Register<RaidKarazhanStrategy>("karazhan");
        Register<RaidGruulsLairStrategy>("gruulslair");
        Register<RaidMagtheridonStrategy>("magtheridon");
        Register<RaidNaxxStrategy>("naxx");
        Register<RaidSscStrategy>("ssc");
        Register<RaidTempestKeepStrategy>("tempestkeep");
        Register<RaidHyjalStrategy>("hyjal");
        Register<RaidBlackTempleStrategy>("blacktemple");
        Register<RaidZulAmanStrategy>("zulaman");
        Register<RaidSwpStrategy>("sunwell");
        Register<RaidOsStrategy>("wotlk-os");
        Register<RaidEoEStrategy>("wotlk-eoe");
        Register<RaidVoAStrategy>("voa");
        Register<RaidUlduarStrategy>("ulduar");
        Register<RaidOnyxiaStrategy>("onyxia");
        Register<RaidIccStrategy>("icc");
        Register<RaidRsStrategy>("rs");
        // Mists of Pandaria (DarkChaos ports)
        RegisterNamed<MopDungeonCommonStrategy>("mop-tes"); // Terrace of Endless Spring
        RegisterNamed<MopDungeonCommonStrategy>("mop-msv"); // Mogu'shan Vaults
        RegisterNamed<MopDungeonCommonStrategy>("mop-hof"); // Heart of Fear
        RegisterNamed<MopDungeonCommonStrategy>("mop-tot"); // Throne of Thunder
        RegisterNamed<MopDungeonCommonStrategy>("mop-soo"); // Siege of Orgrimmar
        // Legion, Broken Isles (DarkChaos ports)
        RegisterNamed<MopDungeonCommonStrategy>("legion-en"); // The Emerald Nightmare
        RegisterNamed<MopDungeonCommonStrategy>("legion-tov"); // Trial of Valor
        RegisterNamed<MopDungeonCommonStrategy>("legion-nh"); // The Nighthold
        RegisterNamed<MopDungeonCommonStrategy>("legion-tos"); // Tomb of Sargeras
        RegisterNamed<MopDungeonCommonStrategy>("legion-ant"); // Antorus, the Burning Throne
        // Cataclysm (DarkChaos ports)
        RegisterNamed<MopDungeonCommonStrategy>("cata-tofw"); // Throne of the Four Winds
        RegisterNamed<MopDungeonCommonStrategy>("cata-bot"); // The Bastion of Twilight
        RegisterNamed<MopDungeonCommonStrategy>("cata-bwd"); // Blackwing Descent
        // Old raids at a new level (DarkChaos)
        Register<RaidNaxx160Strategy>("naxx160"); // Naxxramas, level 160
    }
};

#endif
