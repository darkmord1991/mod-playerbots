/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_NEWRPGACTION_H
#define PLAYERBOTS_NEWRPGACTION_H

#include "DCQuestTalk.h"
#include "Duration.h"
#include "MovementActions.h"
#include "NewRpgBaseAction.h"
#include "NewRpgInfo.h"
#include "NewRpgStrategy.h"
#include "Object.h"
#include "ObjectDefines.h"
#include "ObjectGuid.h"
#include "PlayerbotAI.h"
#include "QuestDef.h"
#include "TravelMgr.h"
#include <string>

class GameObject;
class Player;

class TellRpgStatusAction : public NewRpgBaseAction
{
public:
    TellRpgStatusAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "rpg status") {}

    bool isUseful() override { return true; }
    bool Execute(Event event) override;

private:
    static constexpr char const* RPG_STATUS_CHANGED_KEY = "rpg_status_changed";
    static constexpr char const* RPG_STATUS_CHANGED_DEFAULT = "rpg status -> %status";

    void WhisperStatusChange(Player* owner, std::string const& statusName);
};

class StartRpgDoQuestAction : public Action
{
public:
    StartRpgDoQuestAction(PlayerbotAI* botAI) : Action(botAI, "start rpg do quest") {}

    bool Execute(Event event) override;
};

class NewRpgStatusUpdateAction : public NewRpgBaseAction
{
public:
    NewRpgStatusUpdateAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg status update")
    {
        // int statusCount = RPG_STATUS_END - 1;

        // transitionMat.resize(statusCount, std::vector<int>(statusCount, 0));

        // transitionMat[RPG_IDLE][RPG_GO_GRIND] = 20;
        // transitionMat[RPG_IDLE][RPG_GO_CAMP] = 15;
        // transitionMat[RPG_IDLE][RPG_WANDER_NPC] = 30;
        // transitionMat[RPG_IDLE][RPG_DO_QUEST] = 35;
    }
    bool isUseful() override { return true; }
    bool Execute(Event event) override;

protected:
    // static NewRpgStatusTransitionProb transitionMat;
    const int32 statusWanderNpcDuration = 5 * MINUTE  * IN_MILLISECONDS ;
    const int32 statusWanderRandomDuration = 5 * MINUTE  * IN_MILLISECONDS ;
    const int32 statusRestDuration = 30 * IN_MILLISECONDS ;
    const int32 statusDoQuestDuration = 30 * MINUTE  * IN_MILLISECONDS ;
    const int32 statusOutDoorPvPDuration = HOUR * IN_MILLISECONDS ;
    const int32 statusDoGatherDuration = 15 * MINUTE * IN_MILLISECONDS;
};

class NewRpgGoGrindAction : public NewRpgBaseAction
{
public:
    NewRpgGoGrindAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg go grind") {}
    bool Execute(Event event) override;
};

class NewRpgGoCampAction : public NewRpgBaseAction
{
public:
    NewRpgGoCampAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg go camp") {}
    bool Execute(Event event) override;
};

class NewRpgWanderRandomAction : public NewRpgBaseAction
{
public:
    NewRpgWanderRandomAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg wander random") {}
    bool Execute(Event event) override;
};

class NewRpgWanderNpcAction : public NewRpgBaseAction
{
public:
    NewRpgWanderNpcAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg move npcs") {}
    bool Execute(Event event) override;

    const uint32 npcStayTime = 8 * IN_MILLISECONDS;
};

class NewRpgDoQuestAction : public NewRpgBaseAction
{
public:
    NewRpgDoQuestAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg do quest") {}
    bool Execute(Event event) override;

protected:
    bool DoIncompleteQuest(NewRpgInfo::DoQuest& data);
    bool DoCompletedQuest(NewRpgInfo::DoQuest& data);
    bool PickUpQuest(NewRpgInfo::DoQuest& data);
    // DarkChaos: an object objective, or a kill credit an object gives (DCQuestTalk::GetCreditObjects), is done by
    // using the object, which bots otherwise only do for loot: a click, or the key item of an item lock used on it.
    struct QuestObjectOpening
    {
        bool opens{false};
        uint32 keyItem{0};   // 0: a click opens it
        uint32 keySpell{0};  // the key item's on-use spell
    };
    bool UseQuestObject(NewRpgInfo::DoQuest& data);
    bool AwaitQuestObjectCredit(NewRpgInfo::DoQuest& data);
    // The nearest of these objects the bot can use, or loot for `loot`.
    GameObject* FindQuestObject(NewRpgInfo::DoQuest const& data, std::vector<uint32> const& entries, float radius,
                                bool loot);
    // Counts the time spent on data.questObject, without fights and rests; true, and the object forgotten, once it
    // has taken questObjectReachTime.
    bool GiveUpQuestObject(NewRpgInfo::DoQuest& data);
    QuestObjectOpening GetQuestObjectOpening(GameObject* object);
    // Whether the object stands there ready to be used by this bot, and how its lock opens.
    bool IsQuestObjectReady(GameObject* object);
    QuestObjectOpening GetQuestLockOpening(GameObject* object);

    // DarkChaos: an objective whose item lies in objects: walks to the nearest one, which the loot strategy opens.
    // That strategy sees nothing beyond LootDistance, and the short random steps around the point seldom lead there.
    bool WalkToQuestLoot(NewRpgInfo::DoQuest& data);
    bool IsQuestLoot(GameObject* object);

    // DarkChaos: an objective whose credit a creature gives by gossip, spell click or the quest's item used on it
    // (NewRpgDoTalk.cpp).
    // The ways this bot can do the objective (or, for EXPLORE_OBJECTIVE_IDX, the quest's event); empty when none.
    std::vector<DCQuestTalk::Talk> GetObjectiveTalks(Quest const* quest, int32 objectiveIdx);
    bool TalkForQuest(NewRpgInfo::DoQuest& data);
    void TalkTo(Creature* talker, DCQuestTalk::Talk const& talk);
    // The item of the quest in the bot's bags with this on-use spell.
    Item* FindQuestItem(Quest const* quest, uint32 spellId);
    void UseQuestItemOn(Creature* target, Quest const* quest, uint32 spellId);
    bool HasQuestTalkCredit(uint32 questId, int32 objectiveIdx, uint16 countBefore);
    bool AwaitQuestTalkCredit(NewRpgInfo::DoQuest& data);
    bool IsQuestTalker(Creature* creature, std::vector<DCQuestTalk::Talk> const& talks);
    // How close to the creature the bot has to be, and its next step there.
    float GetQuestTalkDistance(Creature* talker, std::vector<DCQuestTalk::Talk> const& talks);
    void MoveToQuestTalker(Creature* talker, float distance);
    Creature* FindQuestTalker(NewRpgInfo::DoQuest& data, std::vector<DCQuestTalk::Talk> const& talks);

    // DarkChaos: an objective nothing on the map stands for is credited at its map point after a while
    // (DCQuestSpawnIndex::IsPointGoal).
    uint32 GetPointGoalStay(uint32 questId) const;
    bool CreditPointGoal(NewRpgInfo::DoQuest& data);
    bool GivePointGoal(Quest const* quest, int32 objectiveIdx);

    const uint32 poiStayTime = 5 * MINUTE * IN_MILLISECONDS;
    // Point goals: this close to the point counts as there, since the point is the middle of an area and can lie on a
    // slope, a roof or in a cave; the bot stays between the minimum and twice the minimum.
    const float pointGoalReach = 30.0f;
    const uint32 pointGoalStayMin = 1 * MINUTE * IN_MILLISECONDS;
    // At the POI the grind and loot strategies do the work; the bot stands this long between its short steps around
    // the point, each of which costs path searches.
    const uint32 poiWanderPauseMin = 4 * IN_MILLISECONDS;
    const uint32 poiWanderPauseMax = 9 * IN_MILLISECONDS;
    // DarkChaos: a quest area trigger the bot stands in is reported to the core at most this often.
    const uint32 triggerReportGap = 5 * IN_MILLISECONDS;
    // Object objectives: the bot looks for a usable object this close to itself once it is this close to its
    // point, at most this often, and leaves an object it has not reached in questObjectReachTime.
    const float questObjectSearchRadius = 40.0f;
    const float questLootSearchRadius = 60.0f;
    const uint32 questObjectSearchGap = NewRpgInfo::DoQuest::searchGap;
    const uint32 questObjectReachTime = 30 * IN_MILLISECONDS;
    // Two calls further apart than this had a fight, a rest or another action between them.
    const uint32 questObjectPause = 5 * IN_MILLISECONDS;
    // How long after a use (or after the end of its spell's cast) the bot waits for the objective's credit.
    const uint32 questObjectCreditWait = 3 * IN_MILLISECONDS;
    // How far from the object the bot stops to use it, and how far from a POI point an object spawn may stand to
    // become the bot's point (POI areas such as Decryption Made Easy's span ~350 yd).
    const float questObjectApproachDistance = 2.0f;
    const float questObjectSpawnRadius = 200.0f;
    // Talk objectives, with the distances and times above: how many talks without credit end the attempts, how often
    // the bot may ask the same creatures again, and how many menus deep an option may stand.
    const uint8 questTalkMaxFailures = 3;
    const uint32 questTalkRestartGap = 30 * IN_MILLISECONDS;
    // The longest talk of a quest has nine menus before the one with the answer.
    const uint32 questTalkMenuDepth = 10;
    // An item that reaches at least DCQuestTalk::ITEM_FAR_RANGE is used on a creature that would fight back, from its
    // range less the margin and at most from the last distance: about where the creature starts to notice the bot.
    const float questItemRangeMargin = 3.0f;
    const float questItemMaxDistance = 25.0f;
    // How long a bot waits at a quest giver for the quest before giving up on it.
    const uint32 pickUpStayTime = 30 * IN_MILLISECONDS;
};

class NewRpgTravelFlightAction : public NewRpgBaseAction
{
public:
    NewRpgTravelFlightAction(PlayerbotAI* botAI) : NewRpgBaseAction(botAI, "new rpg travel flight") {}
    bool Execute(Event event) override;

protected:
    void ContinueCrossMapTaxi();
};

#endif
