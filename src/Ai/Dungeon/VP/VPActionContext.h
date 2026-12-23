/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPACTIONCONTEXT_H
#define PLAYERBOTS_VPACTIONCONTEXT_H

#include "NamedObjectContext.h"
#include "VPActions.h"

class CataDungeonVPActionContext : public NamedObjectContext<Action>
{
public:
    CataDungeonVPActionContext()
    {
        creators["vp ertan move in"] = &CataDungeonVPActionContext::ertan_move_in;
        creators["vp ertan step out"] = &CataDungeonVPActionContext::ertan_step_out;
        creators["vp altairus reposition"] = &CataDungeonVPActionContext::altairus_reposition;
        creators["vp asaad grounding field"] = &CataDungeonVPActionContext::asaad_grounding_field;
        creators["vp attack skyfall star"] = &CataDungeonVPActionContext::attack_skyfall_star;
    }

private:
    static Action* ertan_move_in(PlayerbotAI* botAI) { return new VPErtanMoveInAction(botAI); }
    static Action* ertan_step_out(PlayerbotAI* botAI) { return new VPErtanStepOutAction(botAI); }
    static Action* altairus_reposition(PlayerbotAI* botAI) { return new VPAltairusRepositionAction(botAI); }
    static Action* asaad_grounding_field(PlayerbotAI* botAI) { return new VPAsaadGroundingFieldAction(botAI); }
    static Action* attack_skyfall_star(PlayerbotAI* botAI) { return new VPAttackSkyfallStarAction(botAI); }
};

#endif
