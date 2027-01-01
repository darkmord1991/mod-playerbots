/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_PLAYERBOTAI_H
#define PLAYERBOTS_PLAYERBOTAI_H

#include "Chat.h"
#include "ChatFilter.h"
#include "ChatHelper.h"
#include "CreatureData.h"
#include "Event.h"
#include "ForceRebuff.h"
#include "Item.h"
#include "NewRpgInfo.h"
#include "NewRpgStrategy.h"
#include "ObjectGuid.h"
#include "PlayerbotAIBase.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotSecurity.h"
#include "PlayerbotTextMgr.h"
#include "PlayerMovementMgr.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "Util.h"
#include "WorldPacket.h"
#include <atomic>
#include <bitset>
#include <mutex>
#include <stack>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Action;
class AiObjectContext;
class Creature;
class Engine;
class ExternalEventHelper;
class Group;
class ReactionEngine;
class Gameobject;
class Item;
class Player;
class PlayerbotMgr;
class Spell;
class SpellInfo;
class Unit;
class WorldObject;
class WorldPosition;

struct CreatureData;
struct GameObjectData;

enum StrategyType : uint32;

enum HealingItemId
{
    HEALTHSTONE = 5512,
    MAJOR_HEALING_POTION = 13446,
    WHIPPER_ROOT_TUBER = 11951,
    NIGHT_DRAGON_BREATH = 11952,
    LIMITED_INVULNERABILITY_POTION = 3387,
    GREATER_DREAMLESS_SLEEP_POTION = 22886,
    SUPERIOR_HEALING_POTION = 3928,
    CRYSTAL_RESTORE = 11564,
    DREAMLESS_SLEEP_POTION = 12190,
    GREATER_HEALING_POTION = 1710,
    HEALING_POTION = 929,
    LESSER_HEALING_POTION = 858,
    DISCOLORED_HEALING_POTION = 3391,
    MINOR_HEALING_POTION = 118,
    VOLATILE_HEALING_POTION = 28100,
    SUPER_HEALING_POTION = 22829,
    CRYSTAL_HEALING_POTION = 13462,
    FEL_REGENERATION_POTION = 28101,
    MAJOR_DREAMLESS_SLEEP_POTION = 20002
};

enum BotState
{
    BOT_STATE_COMBAT = 0,
    BOT_STATE_NON_COMBAT = 1,
    BOT_STATE_DEAD = 2,
    BOT_STATE_REACTION = 3,

    BOT_STATE_MAX
};

bool IsRealPlayer(Player* player);
bool IsSelfBot(Player* player);
bool IsAlliance(uint8 race);

class PlayerbotChatHandler : protected ChatHandler
{
public:
    explicit PlayerbotChatHandler(Player* pMasterPlayer);
    void sysmessage(std::string const str) { SendSysMessage(str.c_str()); }
    uint32 extractQuestId(std::string const str);
    uint32 extractSpellId(std::string const str)
    {
        char* source = (char*)str.c_str();
        return extractSpellIdFromLink(source);
    }
};

class MinValueCalculator
{
public:
    MinValueCalculator(float def = 0.0f) : param(nullptr), minValue(def) {}

    void probe(float value, void* p)
    {
        if (!param || minValue >= value)
        {
            minValue = value;
            param = p;
        }
    }

    void* param;
    float minValue;
};
enum ChatChannelSource
{
    SRC_GUILD,
    SRC_WORLD,
    SRC_GENERAL,
    SRC_TRADE,
    SRC_LOOKING_FOR_GROUP,
    SRC_LOCAL_DEFENSE,
    SRC_WORLD_DEFENSE,
    SRC_GUILD_RECRUITMENT,

    SRC_SAY,
    SRC_WHISPER,
    SRC_EMOTE,
    SRC_TEXT_EMOTE,
    SRC_YELL,

    SRC_PARTY,
    SRC_RAID,

    SRC_UNDEFINED
};
static std::map<ChatChannelSource, std::string> ChatChannelSourceStr = {
    {SRC_GUILD, "SRC_GUILD"},
    {SRC_WORLD, "SRC_WORLD"},
    {SRC_GENERAL, "SRC_GENERAL"},
    {SRC_TRADE, "SRC_TRADE"},
    {SRC_LOOKING_FOR_GROUP, "SRC_LOOKING_FOR_GROUP"},
    {SRC_LOCAL_DEFENSE, "SRC_LOCAL_DEFENSE"},
    {SRC_WORLD_DEFENSE, "SRC_WORLD_DEFENSE"},
    {SRC_GUILD_RECRUITMENT, "SRC_GUILD_RECRUITMENT"},

    {SRC_SAY, "SRC_SAY"},
    {SRC_WHISPER, "SRC_WHISPER"},
    {SRC_EMOTE, "SRC_EMOTE"},
    {SRC_TEXT_EMOTE, "SRC_TEXT_EMOTE"},
    {SRC_YELL, "SRC_YELL"},

    {SRC_PARTY, "SRC_PARTY"},
    {SRC_RAID, "SRC_RAID"},

    {SRC_UNDEFINED, "SRC_UNDEFINED"}};

enum ChatChannelId
{
    GENERAL = 1,
    TRADE = 2,
    LOCAL_DEFENSE = 22,
    WORLD_DEFENSE = 23,
    LOOKING_FOR_GROUP = 26,
    GUILD_RECRUITMENT = 25,
};

enum RoguePoisonId
{
    INSTANT_POISON      = 6947,
    INSTANT_POISON_II   = 6949,
    INSTANT_POISON_III  = 6950,
    INSTANT_POISON_IV   = 8926,
    INSTANT_POISON_V    = 8927,
    INSTANT_POISON_VI   = 8928,
    INSTANT_POISON_VII  = 21927,
    INSTANT_POISON_VIII = 43230,
    INSTANT_POISON_IX   = 43231,
    DEADLY_POISON       = 2892,
    DEADLY_POISON_II    = 2893,
    DEADLY_POISON_III   = 8984,
    DEADLY_POISON_IV    = 8985,
    DEADLY_POISON_V     = 20844,
    DEADLY_POISON_VI    = 22053,
    DEADLY_POISON_VII   = 22054,
    DEADLY_POISON_VIII  = 43232,
    DEADLY_POISON_IX    = 43233
};

// DarkChaos: poison ranks above level 80, one every 6 levels from 81 to 159 (tools/balance/gen_class_items.py),
// highest first. Ranks 1-9 sit at 423101+ / 423111+, ranks 10-14 at 423151+ / 423161+.
static constexpr uint32 DC_INSTANT_POISONS[] = {
    423155, 423154, 423153, 423152, 423151, 423109, 423108, 423107, 423106, 423105, 423104, 423103, 423102, 423101
};
static constexpr uint32 DC_DEADLY_POISONS[] = {
    423165, 423164, 423163, 423162, 423161, 423119, 423118, 423117, 423116, 423115, 423114, 423113, 423112, 423111
};

enum SharpeningStoneId
{
    ROUGH_SHARPENING_STONE      = 2862,
    COARSE_SHARPENING_STONE     = 2863,
    HEAVY_SHARPENING_STONE      = 2871,
    SOLID_SHARPENING_STONE      = 7964,
    DENSE_SHARPENING_STONE      = 12404,
    ELEMENTAL_SHARPENING_STONE  = 18262,
    FEL_SHARPENING_STONE        = 23528,
    ADAMANTITE_SHARPENING_STONE = 23529
};

enum WeightstoneId
{
    ROUGH_WEIGHTSTONE      = 3239,
    COARSE_WEIGHTSTONE     = 3240,
    HEAVY_WEIGHTSTONE      = 3241,
    SOLID_WEIGHTSTONE      = 7965,
    DENSE_WEIGHTSTONE      = 12643,
    FEL_WEIGHTSTONE        = 28420,
    ADAMANTITE_WEIGHTSTONE = 28421
};

enum WizardOilId
{
    MINOR_WIZARD_OIL      = 20744,
    LESSER_WIZARD_OIL     = 20746,
    WIZARD_OIL            = 20750,
    BRILLIANT_WIZARD_OIL  = 20749,
    SUPERIOR_WIZARD_OIL   = 22522
};

enum ManaOilId
{
    MINOR_MANA_OIL        = 20745,
    LESSER_MANA_OIL       = 20747,
    BRILLIANT_MANA_OIL    = 20748,
    SUPERIOR_MANA_OIL     = 22521
};

enum class BotTypeNumber : uint8
{
    ACTIVITY_TYPE_NUMBER = 1,
    GROUPER_TYPE_NUMBER = 2,
    GUILDER_TYPE_NUMBER = 3,
};

enum class GrouperType : uint8
{
    SOLO = 0,
    MEMBER = 1,
    LEADER_2 = 2,
    LEADER_3 = 3,
    LEADER_4 = 4,
    LEADER_5 = 5
};

enum class GuilderType : uint8
{
    SOLO = 0,
    TINY = 30,
    SMALL = 50,
    MEDIUM = 70,
    LARGE = 120,
    VERY_LARGE = 250
};

enum ActivityType
{
    GRIND_ACTIVITY = 1,
    RPG_ACTIVITY = 2,
    TRAVEL_ACTIVITY = 3,
    OUT_OF_PARTY_ACTIVITY = 4,
    PACKET_ACTIVITY = 5,
    DETAILED_MOVE_ACTIVITY = 6,
    PARTY_ACTIVITY = 7,
    REACT_ACTIVITY = 8,
    ALL_ACTIVITY = 9,

    MAX_ACTIVITY_TYPE
};

enum BotRoles : uint8
{
    BOT_ROLE_NONE = 0x00,
    BOT_ROLE_TANK = 0x01,
    BOT_ROLE_HEALER = 0x02,
    BOT_ROLE_DPS = 0x04
};

enum HUNTER_TABS
{
    HUNTER_TAB_BEAST_MASTERY,
    HUNTER_TAB_MARKSMANSHIP,
    HUNTER_TAB_SURVIVAL,
};

enum ROGUE_TABS
{
    ROGUE_TAB_ASSASSINATION,
    ROGUE_TAB_COMBAT,
    ROGUE_TAB_SUBTLETY,
};

enum PRIEST_TABS
{
    PRIEST_TAB_DISCIPLINE,
    PRIEST_TAB_HOLY,
    PRIEST_TAB_SHADOW,
};

enum DEATH_KNIGHT_TABS
{
    DEATH_KNIGHT_TAB_BLOOD,
    DEATH_KNIGHT_TAB_FROST,
    DEATH_KNIGHT_TAB_UNHOLY,
};

enum DRUID_TABS
{
    DRUID_TAB_BALANCE,
    DRUID_TAB_FERAL,
    DRUID_TAB_RESTORATION,
};

enum MAGE_TABS
{
    MAGE_TAB_ARCANE,
    MAGE_TAB_FIRE,
    MAGE_TAB_FROST,
};

enum SHAMAN_TABS
{
    SHAMAN_TAB_ELEMENTAL,
    SHAMAN_TAB_ENHANCEMENT,
    SHAMAN_TAB_RESTORATION,
};

enum PALADIN_TABS
{
    PALADIN_TAB_HOLY,
    PALADIN_TAB_PROTECTION,
    PALADIN_TAB_RETRIBUTION,
};

enum WARLOCK_TABS
{
    WARLOCK_TAB_AFFLICTION,
    WARLOCK_TAB_DEMONOLOGY,
    WARLOCK_TAB_DESTRUCTION,
};

enum WARRIOR_TABS
{
    WARRIOR_TAB_ARMS,
    WARRIOR_TAB_FURY,
    WARRIOR_TAB_PROTECTION,
};

class PacketHandlingHelper
{
public:
    void AddHandler(uint16 opcode, std::string const handler);
    void Handle(ExternalEventHelper& helper);
    void AddPacket(WorldPacket const& packet);
    // Drops the waiting packets about creatures, objects and players of the layer the bot left.
    void DropMapPackets();

private:
    std::map<uint16, std::string> handlers;
    std::bitset<NUM_MSG_TYPES> _handledOpcodes;
    // Packets also arrive from other threads (dungeon finder update, players on other maps). Ported from SquidBots
    // (Zyth45/mod-playerbots d82e32be).
    std::mutex _queueLock;
    std::stack<WorldPacket> queue;
};

class ChatCommandHolder
{
public:
    ChatCommandHolder(std::string const command, ObjectGuid owner, PlayerbotSecurityLevel requiredLevel,
                      uint32 type = CHAT_MSG_WHISPER, time_t time = 0)
        : command(command), owner(owner), requiredLevel(requiredLevel), type(type), time(time)
    {
    }
    ChatCommandHolder(ChatCommandHolder const& other)
        : command(other.command),
          owner(other.owner),
          requiredLevel(other.requiredLevel),
          type(other.type),
          time(other.time)
    {
    }

    std::string const& GetCommand() { return command; }
    ObjectGuid GetOwnerGuid() { return owner; }
    PlayerbotSecurityLevel GetRequiredLevel() { return requiredLevel; }
    uint32& GetType() { return type; }
    time_t& GetTime() { return time; }

private:
    std::string const command;
    ObjectGuid owner;
    PlayerbotSecurityLevel requiredLevel;  // what the sender needed when the command was accepted
    uint32 type;
    time_t time;
};

class PlayerbotAI : public PlayerbotAIBase
{
    // Consumes queued chat commands from FindReaction(); needs HandleCommands().
    friend class ReactionEngine;

public:
    PlayerbotAI();
    PlayerbotAI(Player* bot);
    virtual ~PlayerbotAI();

    void UpdateAI(uint32 elapsed, bool minimal = false) override;
    void UpdateAIInternal(uint32 elapsed, bool minimal = false) override;
    bool UpdateAIReaction(uint32 elapsed, bool minimal, bool canControlSelf);
    Engine* GetCurrentEngine() const { return currentEngine; }
    void SetActionDuration(Action const* action);
    using PlayerbotAIBase::SetActionDuration;

    std::string const HandleRemoteCommand(std::string const command);
    void HandleCommand(uint32 type, std::string const text, Player* fromPlayer);
    void QueueChatResponse(const ChatQueuedReply reply);
    void HandleBotOutgoingPacket(WorldPacket const& packet);
    void HearChat(WorldPacket const& packet);
    void RunTradeStatus();
    void HandleMasterIncomingPacket(WorldPacket const& packet);
    void HandleMasterOutgoingPacket(WorldPacket const& packet);
    // Whether any bot reacts to this opcode from or to its master. PlayerbotMgr asks before walking every
    // random bot for a real player's packet; the constructor registers exactly these opcodes.
    static bool HandlesMasterIncomingOpcode(uint16 opcode);
    static bool HandlesMasterOutgoingOpcode(uint16 opcode);
    // Whether a packet sent to a player gives a bot or a master anything to do: false for object updates,
    // movement and the combat log, which would cost two map lookups and two calls that do nothing.
    static bool HandlesOutgoingOpcode(uint16 opcode);
    void HandleTeleportAck();
    // The bot is now in another layer of its map, at the same place: forgets the creatures, objects and players of
    // the old one and goes on with what it did. World thread only, inside Map::AddPlayerToMap.
    void HandleLayerChange();
    void TeleportTo(WorldLocation loc, bool resetAI = false);
    void ChangeEngine(BotState type);
    void ChangeEngineOnCombat();
    void ChangeEngineOnNonCombat();
    void DoNextAction(bool minimal = false);
    virtual bool DoSpecificAction(std::string const name, Event event = Event(), bool silent = false,
                                  std::string const qualifier = "");
    void ChangeStrategy(std::string const name, BotState type);
    void ClearStrategies(BotState type);
    void SelectiveResetStrategies(BotState type);
    std::vector<std::string> GetStrategies(BotState type);
    Strategy* GetStrategy(std::string const name, BotState type);
    void ApplyInstanceStrategies(uint32 mapId, bool tellMaster = false);
    bool IsInNonRaidDungeon() const;
    bool HasTargetExclusions() const;
    void EvaluateHealerDpsStrategy();
    bool ContainsStrategy(StrategyType type);
    bool HasStrategy(std::string const name, BotState type);
    BotState GetState() { return currentState; };
    void ResetStrategies(bool load = false);
    void ReInitCurrentEngine();
    void Reset(bool full = false);
    void LeaveOrDisbandGroup();
    static bool IsTank(Player* player, bool bySpec = false);
    static bool IsHeal(Player* player, bool bySpec = false);
    static bool IsDps(Player* player, bool bySpec = false);
    // DarkChaos: a spec that needs a shield although its class can dual wield (protection warrior).
    static bool KeepsOffhandForShield(Player* player);
    static bool IsRanged(Player* player, bool bySpec = false);
    static bool IsMelee(Player* player, bool bySpec = false);
    static bool IsCaster(Player* player, bool bySpec = false);
    static bool IsRangedDps(Player* player, bool bySpec = false);
    static bool IsCombo(Player* player);
    static ObjectGuid GetMainTankGuid(Group* group);
    static bool IsMainTank(Player* player);
    static bool IsExplicitMainTank(Player* player);
    static bool IsBotMainTank(Player* player);
    static uint32 GetGroupTankNum(Player* player);
    static bool IsAssistTank(Player* player);
    static bool IsAssistTankOfIndex(Player* player, uint8 index, bool indexLivingOnly = false);
    static bool IsAssistHealOfIndex(Player* player, uint8 index, bool indexLivingOnly = false);
    static bool IsAssistRangedDpsOfIndex(Player* player, uint8 index, bool indexLivingOnly = false);
    bool HasAggro(Unit* unit);
    bool IsMovementImpaired(Unit* unit);
    static int32 GetAssistTankIndex(Player* player);
    int32 GetGroupSlotIndex(Player* player);
    int32 GetRangedIndex(Player* player);
    int32 GetClassIndex(Player* player, uint8 cls);
    int32 GetRangedDpsIndex(Player* player);
    int32 GetMeleeIndex(Player* player);

    Creature* GetCreature(ObjectGuid guid);
    Unit* GetUnit(ObjectGuid guid);
    Player* GetPlayer(ObjectGuid guid);
    static Unit* GetUnit(CreatureData const* creatureData);
    GameObject* GetGameObject(ObjectGuid guid);
    // static GameObject* GetGameObject(GameObjectData const* gameObjectData);
    WorldObject* GetWorldObject(ObjectGuid guid);
    std::vector<Player*> GetAllPlayersInGroup();
    std::vector<Player*> GetRealPlayersInGroup();
    AreaTableEntry const* GetCurrentArea();
    AreaTableEntry const* GetCurrentZone();
    static std::string GetLocalizedAreaName(AreaTableEntry const* entry);
    static std::string GetLocalizedCreatureName(uint32 entry);
    static std::string GetLocalizedGameObjectName(uint32 entry);
    static constexpr size_t MAX_CHAT_MESSAGE_BYTES = 255;
    bool TellMaster(std::ostringstream& stream, PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    bool TellMaster(std::string const text, PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    bool TellMasterNoFacing(std::ostringstream& stream,
                            PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    bool TellMasterNoFacing(std::string const text,
                            PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    bool TellError(std::string const text, PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    bool SayToGuild(std::string const& msg);
    // Queue the message for the world thread; true means it was queued, not that a channel took it.
    bool SayToWorld(std::string const& msg);
    bool SayToChannel(std::string const& msg, ChatChannelId const& chanId);
    // What SayToWorld and SayToChannel run on the world thread.
    bool SayToWorldNow(std::string const& msg);
    bool SayToChannelNow(std::string const& msg, ChatChannelId chanId);
    bool SayToParty(std::string const& msg);
    bool SayToRaid(std::string const& msg);
    bool Yell(std::string const& msg);
    bool Say(std::string const& msg);
    bool Whisper(std::string const& msg, std::string const& receiverName);

    void SpellInterrupted(uint32 spellid);
    int32 CalculateGlobalCooldown(uint32 spellid);
    void RequestSpellInterrupt();
    void RemoveAura(std::string const name);
    void RemoveShapeshift();
    void WaitForSpellCast(Spell* spell);
    bool PlaySound(uint32 emote);
    bool PlayEmote(uint32 emote);
    void Ping(float x, float y);
    Item* FindPoison() const;
    Item* FindBandage() const;
    Item* FindOpenableItem() const;
    Item* FindOpenJunkItem() const;
    Item* FindLockedItem() const;
    Item* FindConsumable(uint32 itemId) const;
    Item* FindStoneFor(Item* weapon) const;
    Item* FindOilFor(Item* weapon) const;
    Item* FindDeadlyPoison() const { return FindHighestRankPoison(true); }
    Item* FindInstantPoison() const { return FindHighestRankPoison(false); }
    void ImbueItem(Item* item, uint32 targetFlag, ObjectGuid targetGUID);
    void ImbueItem(Item* item, uint8 targetInventorySlot);
    void ImbueItem(Item* item, Unit* target);
    void ImbueItem(Item* item);
    void EnchantItemT(uint32 spellid, uint8 slot);
    int32 GetNearGroupMemberCount(float dis = sPlayerbotAIConfig.SightDistance);

    virtual bool CanCastSpell(std::string const name, Unit* target, Item* itemTarget = nullptr);
    virtual bool CastSpell(std::string const name, Unit* target, Item* itemTarget = nullptr);
    virtual bool HasSpell(std::string const spellName) const;
    virtual bool HasAura(std::string const spellName, Unit* player, bool maxStack = false, bool checkIsOwner = false,
                         int maxAmount = -1, bool checkDuration = false);
    virtual bool HasAnyAuraOf(Unit* player, ...);

    virtual bool IsInterruptableSpellCasting(Unit* player, std::string const spell);
    virtual bool HasAuraToDispel(Unit* player, uint32 dispelType);
    bool CanCastSpell(uint32 spellid, Unit* target, bool checkHasSpell = true, Item* itemTarget = nullptr,
                      Item* castItem = nullptr);
    bool CanCastSpell(uint32 spellid, GameObject* goTarget, bool checkHasSpell = true, Item* castItem = nullptr);
    bool CanCastSpell(uint32 spellid, float x, float y, float z, bool checkHasSpell = true,
                      Item* itemTarget = nullptr);

    Aura* GetAura(std::string const spellName, Unit* unit, bool checkIsOwner = false, bool checkDuration = false,
                  int checkStack = -1);
    bool CastSpell(uint32 spellId, Unit* target, Item* itemTarget = nullptr);
    bool CastSpell(uint32 spellId, float x, float y, float z, Item* itemTarget = nullptr);
    bool canDispel(SpellInfo const* spellInfo);

    bool CanCastVehicleSpell(uint32 spellid, Unit* target);
    bool CastVehicleSpell(uint32 spellId, Unit* target);
    bool CastVehicleSpell(uint32 spellId, float x, float y, float z);
    bool IsInVehicle(bool canControl = false, bool canCast = false, bool canAttack = false, bool canTurn = false,
                     bool fixed = false);

    uint32 GetEquipGearScore(Player* player);
    //uint32 GetEquipGearScore(Player* player, bool withBags, bool withBank);
    static uint32 GetMixedGearScore(Player* player, bool withBags, bool withBank, uint32 topN = 0);
    bool HasSkill(SkillType skill);
    bool IsAllowedCommand(std::string const text);
    float GetRange(std::string const type);

    Player* GetBot() { return bot; }
    Player* GetMaster() { return master; }
    Player* FindNewMaster();

    // Get the group leader or the master of the bot.
    // Checks if the bot is summoned an altbot of a player
    bool IsAltBot();
    bool HasGameClientMaster();
    // Playerbots.LogInGroupOnly: trace a bot only while a player has it in a group.
    bool ShouldTraceLog();
    Player* GetGroupLeader();
    uint32 GetFixedBotNumber(uint32 maxNum = 100);
    GrouperType GetGrouperType();
    GuilderType GetGuilderType();
    bool HasPlayerNearby(WorldPosition* pos, float range = sPlayerbotAIConfig.ReactDistance);
    bool HasPlayerNearby(float range = sPlayerbotAIConfig.ReactDistance);
    bool AllowActive(ActivityType activityType);
    bool AllowActivity(ActivityType activityType = ALL_ACTIVITY, bool checkNow = false);
    bool IsActivityAllowedCached() const { return AllowActiveCached[ALL_ACTIVITY]; }
    // The last AllowActive(ALL_ACTIVITY) kept the bot active for a reason of its own (real player near, group, queue,
    // instance), not only by the BotActiveAlone rotation (Playerbots.DCPerf.SlowIdleTriggers).
    bool IsForcedActive() const { return _forcedActive; }
    // A lift stops for some seconds only. The lift code calls FocusOnLift at each step: boarding, ride and exit.
    // For LIFT_FOCUS_HOLD_MS after the last call, the bot stays active and reacts after the base react delay.
    void FocusOnLift();
    bool HasLiftFocus();
    uint32 AutoScaleActivity(uint32 mod);
    // World thread only: caches Playerbots.botActiveAloneSmartScalePercentile of the world's tick times for
    // AutoScaleActivity, once a second.
    static void UpdateSmartScaleDiff(uint32 diff);

    // Check if player is safe to use.
    bool IsSafe(Player* player);
    bool IsSafe(WorldObject* obj);
    ChatChannelSource GetChatChannelSource(Player* bot, uint32 type, std::string channelName);

    bool StarterLevelDistanceCheck(Player* player, WorldLocation const& loc, bool fromStartUp = false);

    bool HasCheat(BotCheatMask mask)
    {
        return ((uint32)mask & (uint32)cheatMask) != 0 ||
               ((uint32)mask & (uint32)sPlayerbotAIConfig.BotCheatMask) != 0;
    }
    BotCheatMask GetCheat() { return cheatMask; }
    void SetCheat(BotCheatMask mask) { cheatMask = mask; }

    void SetMaster(Player* newMaster) { master = newMaster; }
    AiObjectContext* GetAiObjectContext() { return aiObjectContext; }
    ChatHelper* GetChatHelper() { return &chatHelper; }
    bool IsOpposing(Player* player);
    static bool IsOpposing(uint8 race1, uint8 race2);
    PlayerbotSecurity* GetSecurity() { return &security; }

    Position GetJumpDestination() { return jumpDestination; }
    void SetJumpDestination(Position pos) { jumpDestination = pos; }
    void ResetJumpDestination() { jumpDestination = Position(); }

    bool CanMove();
    bool IsInRealGuild();
    static std::vector<std::string> dispel_whitelist;
    bool EqualLowercaseName(std::string s1, std::string s2);
    InventoryResult CanEquipItem(uint8 slot, uint16& dest, Item* pItem, bool swap, bool not_loading = true) const;
    uint8 FindEquipSlot(ItemTemplate const* proto, uint32 slot, bool swap) const;
    std::vector<Item*> GetInventoryAndEquippedItems();
    std::vector<Item*> GetInventoryItems();
    uint32 GetInventoryItemsCountWithId(uint32 itemId);

    /**
     * Consolidate all stackable items in the bot's bags: merge partial stacks of the same
     * entry into the fullest stacks until at most one partial stack remains per entry
     * (the client's "Consolidate" button; WotLK has no server-side equivalent). Uses the
     * core's SwapItem merge path, so no quest/progress hooks fire for moved stacks.
     */
    void ConsolidateItems();
    bool HasItemInInventory(uint32 itemId);
    std::vector<std::pair<Quest const*, uint32>> GetCurrentQuestsRequiringItemId(uint32 itemId);
    uint32 GetReactDelay();

    std::vector<Quest const*> GetAllCurrentQuests();
    std::vector<Quest const*> GetCurrentIncompleteQuests();
    std::set<uint32> GetAllCurrentQuestIds();
    std::set<uint32> GetCurrentIncompleteQuestIds();
    void PetFollow();
    static float GetItemScoreMultiplier(ItemQualities quality);
    static bool IsHealingSpell(uint32 spellFamilyName, flag96 spellFamilyFlags);
    static SpellFamilyNames Class2SpellFamilyName(uint8 cls);
    NewRpgInfo rpgInfo;
    NewRpgStatistic rpgStatistic;
    std::unordered_set<uint32> countedQuestCompletions;
    void RecordQuestAccepted(uint32 questId);
    void RecordQuestCompleted(uint32 questId);
    void RecordQuestRewarded(uint32 questId);
    void RecordQuestDropped(uint32 questId, QuestDropReason reason);
    void RecordQuestAbandoned(uint32 questId, QuestAbandonReason reason);
    // DarkChaos: once per bot, quest and reason; only while CollectDetailedQuestStats is on.
    void RecordQuestStuck(uint32 questId, QuestStuckReason reason);
    std::unordered_set<uint64> reportedQuestStuck;
    // DarkChaos: a quest the bot gave up, or dropped from a full log, is left alone for lowPriorityQuestTime and counts
    // as new after that. Kept until the next restart, these quests ran up and bots found fewer to take every hour.
    void SetLowPriorityQuest(uint32 questId);
    bool IsLowPriorityQuest(uint32 questId) const;
    std::unordered_map<uint32, uint32> lowPriorityQuests;  // quest id, getMSTime() when it was left
    time_t bgReleaseAttemptTime = 0;
    ForceRebuffState forceRebuff;

    // Dark-water escape: survival state shared by the general trigger/action in every engine.
    struct WaterEscapeState
    {
        WorldPosition Target;  // nearest safe water/land point, cached while escaping
        WorldPosition Step;    // current <=50 yd step, kept until reached
        std::vector<std::pair<WorldPosition, uint32>> BlockedTargets;  // rejected targets and expiry
        uint32 TargetCheckMs{0};                                       // last target search timestamp
        uint32 WaterCheckMs{0};                                        // last liquid query timestamp
        uint32 RelocateCheckMs{0};                                     // last relocation attempt timestamp
        uint32 StepSplineId{0};                                        // accepted escape spline
        bool InDarkWater{false};                                       // throttled liquid query result
        bool Searched{false};                                          // a search has run since entering dark water
        bool EnteredDarkWater{false};                                  // consumed once by the update hook
    };
    WaterEscapeState WaterEscape;
    bool IsInDarkWater();
    bool IsPositionInDarkWater(WorldObject const* object);
    bool IsCorpseInDarkWater();
    bool ConsumeDarkWaterEntry();
    WorldPosition FindDarkWaterEscapeTarget();

    // Schedules a callback to run once after <delayMs> milliseconds.
    void AddTimedEvent(std::function<void()> callback, uint32 delayMs);

    // Playerbots.DCPerf.AiBudgetMs: the bot skipped its AI last tick, and the update time it has not used yet.
    bool AiBudgetSkipped = false;
    uint32 AiBudgetWaitMs = 0;

private:
    static void _fillGearScoreData(Player* player, Item* item, std::vector<uint32>* gearScore, uint32& twoHandScore,
                                   bool mixed = false);
    bool IsTellAllowed(PlayerbotSecurityLevel securityLevel = PLAYERBOT_SECURITY_ALLOW_ALL);
    void UpdateAIGroupMaster();
    // Gives the reaction engine the instance strategies that the combat or non-combat engine has, and no others.
    void SyncReactionInstanceStrategies();
    Item* FindItemInInventory(std::function<bool(ItemTemplate const*)> checkItem) const;
    void ForEachItemInInventory(std::function<bool(Item* item, ItemTemplate const* proto)> visit) const;
    Item* FindHighestRankPoison(bool deadly) const;
    void HandleCommands();
    void HandleCommand(uint32 type, std::string const& text, Player& fromPlayer, const uint32 lang = LANG_UNIVERSAL);
    // A bot left hanging in the air after a taxi flight falls to its floor (DoNextAction, every 10 s out of combat)
    void DropToFloorIfHanging();
    // A random bot still for Playerbots.DCStrandedMinutes with nothing to wait for is freed (UpdateAI, every 30 s)
    void CheckStranded();
    inline bool IsValidUnit(Unit const* unit) const
    {
        return unit && unit->IsInWorld() && !unit->IsDuringRemoveFromWorld();
    }
    inline bool IsValidPlayer(Player const* player) const
    {
        return player && player->GetSession() && player->IsInWorld() && !player->IsDuringRemoveFromWorld() &&
               !player->GetMovementMgr().IsBeingTeleported();
    }
protected:
    Player* bot;
    Player* master;
    uint32 accountId;
    AiObjectContext* aiObjectContext;
    Engine* currentEngine;
    Engine* engines[BOT_STATE_MAX];
    BotState currentState;
    ChatHelper chatHelper;
    std::list<ChatCommandHolder> chatCommands;
    std::list<ChatQueuedReply> chatReplies;
    // Chat heard on another thread, read in the bot's own update (HearChat).
    static constexpr std::size_t MAX_HEARD_CHAT = 32;
    std::mutex _heardChatLock;
    std::vector<WorldPacket> _heardChat;
    // Trade window statuses, sent from the trader's thread, run in the bot's own update (RunTradeStatus).
    static constexpr std::size_t MAX_TRADE_STATUS = 16;
    std::mutex _tradeStatusLock;
    std::vector<WorldPacket> _tradeStatus;
    std::atomic<bool> _tradeStatusPending{false};
    PacketHandlingHelper botOutgoingPacketHandlers;
    PacketHandlingHelper masterIncomingPacketHandlers;
    PacketHandlingHelper masterOutgoingPacketHandlers;
    CompositeChatFilter chatFilter;
    PlayerbotSecurity security;
    std::map<std::string, time_t> whispers;
    std::pair<ChatMsg, time_t> currentChat;
    static std::set<std::string> unsecuredCommands;
    bool AllowActiveCached[MAX_ACTIVITY_TYPE];
    bool AllowActiveCheckStarted[MAX_ACTIVITY_TYPE];
    uint32 AllowActiveCheckTimer[MAX_ACTIVITY_TYPE];  // BotUpdateClock ms
    bool _forcedActive = true;
    uint32 _liftFocusMs = 0;  // The time of the last FocusOnLift (BotUpdateClock), 0: no focus.
    ReactionEngine* reactionEngine = nullptr;
    bool inCombat = false;
    BotCheatMask cheatMask = BotCheatMask::none;
    Position jumpDestination = Position();
    uint32 nextTransportCheck = 0;
    uint32 hangingCheckedAt = 0;
    // When DropToFloorIfHanging last saw the bot in a taxi flight (getMSTime, 0: not since TAXI_LANDING_MS).
    uint32 taxiFlightSeenAt = 0;
    // CheckStranded: where the bot stands still since when (getMSTime, 0: unset), and its last check. pausedMs is
    // the part of that stop the activity throttle paused the bot; seenMs is the last call of CheckStranded.
    struct StrandedTrace
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        uint32 mapId = 0;
        uint32 sinceMs = 0;
        uint32 checkMs = 0;
        uint32 seenMs = 0;
        uint32 pausedMs = 0;
    } stranded;
    bool spellInterruptRequested = false;
};

#endif
