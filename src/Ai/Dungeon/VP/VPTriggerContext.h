/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPTRIGGERCONTEXT_H
#define PLAYERBOTS_VPTRIGGERCONTEXT_H

#include "NamedObjectContext.h"
#include "VPTriggers.h"

class CataDungeonVPTriggerContext : public NamedObjectContext<Trigger>
{
public:
    CataDungeonVPTriggerContext()
    {
        creators["vp ertan too far"] = &CataDungeonVPTriggerContext::ertan_too_far;
        creators["vp ertan contraction"] = &CataDungeonVPTriggerContext::ertan_contraction;
        creators["vp altairus reposition"] = &CataDungeonVPTriggerContext::altairus_reposition;
        creators["vp asaad grounding field"] = &CataDungeonVPTriggerContext::asaad_grounding_field;
        creators["vp skyfall star"] = &CataDungeonVPTriggerContext::skyfall_star;
    }

private:
    static Trigger* ertan_too_far(PlayerbotAI* botAI) { return new VPErtanTooFarTrigger(botAI); }
    static Trigger* ertan_contraction(PlayerbotAI* botAI) { return new VPErtanContractionTrigger(botAI); }
    static Trigger* altairus_reposition(PlayerbotAI* botAI) { return new VPAltairusRepositionTrigger(botAI); }
    static Trigger* asaad_grounding_field(PlayerbotAI* botAI) { return new VPAsaadGroundingFieldTrigger(botAI); }
    static Trigger* skyfall_star(PlayerbotAI* botAI) { return new VPSkyfallStarTrigger(botAI); }
};

#endif
