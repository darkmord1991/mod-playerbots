/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPTRIGGERS_H
#define PLAYERBOTS_VPTRIGGERS_H

#include "Trigger.h"

class VPErtanTooFarTrigger : public Trigger
{
public:
    VPErtanTooFarTrigger(PlayerbotAI* botAI) : Trigger(botAI, "vp ertan too far") {}
    bool IsActive() override;
};

class VPErtanContractionTrigger : public Trigger
{
public:
    VPErtanContractionTrigger(PlayerbotAI* botAI) : Trigger(botAI, "vp ertan contraction") {}
    bool IsActive() override;
};

class VPAltairusRepositionTrigger : public Trigger
{
public:
    VPAltairusRepositionTrigger(PlayerbotAI* botAI) : Trigger(botAI, "vp altairus reposition") {}
    bool IsActive() override;
};

class VPAsaadGroundingFieldTrigger : public Trigger
{
public:
    VPAsaadGroundingFieldTrigger(PlayerbotAI* botAI) : Trigger(botAI, "vp asaad grounding field") {}
    bool IsActive() override;
};

class VPSkyfallStarTrigger : public Trigger
{
public:
    VPSkyfallStarTrigger(PlayerbotAI* botAI) : Trigger(botAI, "vp skyfall star") {}
    bool IsActive() override;
};

#endif
