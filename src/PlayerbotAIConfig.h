/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_PLAYERBOTAICONFIG_H
#define PLAYERBOTS_PLAYERBOTAICONFIG_H

#include "DBCEnums.h"
#include "SharedDefines.h"
#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class WorldObject;

enum class BotCheatMask : uint32
{
    none = 0,
    taxi = 1,
    gold = 2,
    health = 4,
    mana = 8,
    power = 16,
    raid = 32,
    food = 64,
    maxMask = 128
};

enum class HealingManaEfficiency : uint8
{
    VERY_LOW = 1,
    LOW = 2,
    MEDIUM = 4,
    HIGH = 8,
    VERY_HIGH = 16,
    SUPERIOR = 32
};

enum class ShowHideCosmetic : uint8
{
    ALWAYS_HIDE = 0,
    ALWAYS_SHOW = 1,
    RANDOMIZE = 2
};

enum class AutoPartyBuffMode : uint8
{
    DISABLED = 0,
    RAID_ONLY = 1,
    GROUP_OR_RAID = 2
};

enum NewRpgStatus : int
{
    //Initial Status
    RPG_IDLE = 0,
    RPG_GO_GRIND = 1,
    RPG_GO_CAMP = 2,
    // Exploring nearby
    RPG_WANDER_RANDOM = 3,
    RPG_WANDER_NPC = 4,
    // Do Quest (based on quest status)
    RPG_DO_QUEST = 5,
    // Travel

    RPG_TRAVEL_FLIGHT = 6,
    // Taking a break
    RPG_REST = 7,
    RPG_OUTDOOR_PVP = 8,
    // Roam the current zone harvesting herb/ore nodes
    RPG_DO_GATHER = 9,
    RPG_STATUS_END = 10
};

#define MAX_SPECNO 20

// One level range/bucket used by the random bot level brackets sub-feature (see RandomBotLevelMgr).
struct LevelBracketConfig
{
    uint8 Lower = 1;
    uint8 Upper = 80;
    uint8 Pct = 0;
};

class PlayerbotAIConfig
{
public:
    static PlayerbotAIConfig& Instance()
    {
        static PlayerbotAIConfig instance;

        return instance;
    }

    bool Initialize();
    void LoadRandomBotLevelConfig();
    bool IsInRandomAccountList(uint32 id);
    bool IsInRandomQuestItemList(uint32 id);
    bool IsPvpProhibited(uint32 zoneId, uint32 areaId);
    bool IsPvpProhibited(WorldObject const* obj);  // DarkChaos: zone/area lists + IsNearContestedGuard
    bool IsNearContestedGuard(WorldObject const* obj);
    bool IsInPvpProhibitedZone(uint32 id);
    bool IsInPvpProhibitedArea(uint32 id);

    bool Enabled;
    bool DisabledWithoutRealPlayer;
    bool EnableICCBuffs;
    bool AllowAccountBots, AllowGuildBots, AllowTrustedAccountBots;
    bool RandomBotGuildNearby, RandomBotInvitePlayer, InviteChat;
    uint32 GlobalCoolDown, ReactDelay, MaxWaitForMove, DisableMoveSplinePath, ExpireActionTime,
        DispelAuraDuration, PassiveDelay, RepeatDelay, ErrorDelay, RpgDelay, SitDelay, ReturnDelay, LootDelay;
    bool DynamicReactDelay;
    float SightDistance, SpellDistance, ReactDistance, GrindDistance, LootDistance, ShootDistance, FleeDistance,
        TooCloseDistance, MeleeDistance, FollowDistance, WhisperDistance, ContactDistance, AoeRadius, RpgDistance,
        TargetPosRecalcDistance, FarDistance, HealDistance, AggroDistance;
    uint32 CriticalHealth, LowHealth, MediumHealth, AlmostFullHealth;
    uint32 LowMana, MediumMana, HighMana;
    bool AutoSaveMana;
    uint32 SaveManaThreshold;
    AutoPartyBuffMode AutoGreaterBlessings;
    uint32 BlessingRefreshThresholdSeconds;
    AutoPartyBuffMode AutoPartyBuffs;
    bool TellWhenMissingBuffReagents;
    uint32 MissingBuffReagentMessageCooldown;
    bool ForceRebuffOnReadyCheck;
    uint32 ForceRebuffMarginSecs;
    uint32 ForceRebuffIntervalSecs;
    bool AutoAvoidAoe;
    float MaxAoeAvoidRadius;
    std::set<uint32> AoeAvoidSpellWhitelist;
    bool TellWhenAvoidAoe;
    std::set<uint32> DisallowedGameObjects;
    std::set<uint32> AttunementQuests;
    std::set<uint32> UnobtainableItems;

    uint32 OpenGoSpell;
    bool RandomBotAutologin;
    bool BotAutologin;
    std::string RandomBotMapsAsString;
    float ProbTeleToBankers;
    float ProbTeleToQuestGivers;
    bool EnableWeightTeleToCityBankers;
    int WeightTeleToStormwind;
    int WeightTeleToIronforge;
    int WeightTeleToDarnassus;
    int WeightTeleToExodar;
    int WeightTeleToOrgrimmar;
    int WeightTeleToUndercity;
    int WeightTeleToThunderBluff;
    int WeightTeleToSilvermoonCity;
    int WeightTeleToShattrathCity;
    int WeightTeleToDalaran;
    std::vector<uint32> RandomBotMaps;
    std::vector<uint32> RandomBotQuestItems;
    std::vector<uint32> RandomBotAccounts;
    std::vector<uint32> RandomBotSpellIds;
    std::vector<uint32> RandomBotQuestIds;
    uint32 RandomBotTeleportDistance;
    float RandomGearLoweringChance;
    int32 RandomGearQualityLimit;
    int32 RandomGearScoreLimit;
    float RandomGearScoreRatio;
    bool PreferClassArmorType;
    bool PreferredSpecWeapons;
    float RandomBotMinLevelChance, RandomBotMaxLevelChance;
    float RandomBotRpgChance;
    uint32 MinRandomBots, MaxRandomBots;
    uint32 RandomBotCountMode;
    uint32 RandomBotUpdateInterval, RandomBotCountChangeMinInterval, RandomBotCountChangeMaxInterval;
    uint32 RandomBotCountMinTime, RandomBotCountMaxTime;
    uint32 MinRandomBotRandomizeTime, MaxRandomBotRandomizeTime;
    uint32 MinRandomBotChangeStrategyTime, MaxRandomBotChangeStrategyTime;
    uint32 MinRandomBotReviveTime, MaxRandomBotReviveTime;
    uint32 MinRandomBotTeleportInterval, MaxRandomBotTeleportInterval;
    uint32 MinRandomBotPvpTime, MaxRandomBotPvpTime;
    uint32 RandomBotsPerInterval;
    uint32 RandomBotPrintStatsInterval;
    uint32 MinRandomBotsPriceChangeInterval, MaxRandomBotsPriceChangeInterval;
    uint32 DisabledWithoutRealPlayerLoginDelay, DisabledWithoutRealPlayerLogoutDelay;
    bool RandomBotJoinLfg;
    bool RandomBotJoinLfgOutleveledExpansion;

    // Professions
    bool EnableFishingWithMaster;
    uint32 ClassMatchingProfessionChance;
    bool ProfessionRankCaps;
    bool ThirdProfession;
    uint32 ThirdProfessionLevel;  // 0: no third profession on this realm
    float FishingDistanceFromMaster, FishingDistance, EndFishingWithMaster;

    // chat
    bool RandomBotTalk;
    bool RandomBotEmote;
    bool RandomBotSuggestDungeons;
    bool EnableBroadcasts;
    bool EnableGreet;
    bool RandomBotSayWithoutMaster;
    bool AnnounceConsumableUse;

    uint32 BroadcastChanceMaxValue;

    uint32 BroadcastToGuildGlobalChance;
    uint32 BroadcastToWorldGlobalChance;
    uint32 BroadcastToGeneralGlobalChance;
    uint32 BroadcastToTradeGlobalChance;
    uint32 BroadcastToLFGGlobalChance;
    uint32 BroadcastToLocalDefenseGlobalChance;
    uint32 BroadcastToWorldDefenseGlobalChance;
    uint32 BroadcastToGuildRecruitmentGlobalChance;

    uint32 BroadcastChanceLootingItemPoor;
    uint32 BroadcastChanceLootingItemNormal;
    uint32 BroadcastChanceLootingItemUncommon;
    uint32 BroadcastChanceLootingItemRare;
    uint32 BroadcastChanceLootingItemEpic;
    uint32 BroadcastChanceLootingItemLegendary;
    uint32 BroadcastChanceLootingItemArtifact;

    uint32 BroadcastChanceQuestAccepted;
    uint32 BroadcastChanceQuestUpdateObjectiveCompleted;
    uint32 BroadcastChanceQuestUpdateObjectiveProgress;
    uint32 BroadcastChanceQuestUpdateFailedTimer;
    uint32 BroadcastChanceQuestUpdateComplete;
    uint32 BroadcastChanceQuestTurnedIn;

    uint32 BroadcastChanceKillNormal;
    uint32 BroadcastChanceKillElite;
    uint32 BroadcastChanceKillRareelite;
    uint32 BroadcastChanceKillWorldboss;
    uint32 BroadcastChanceKillRare;
    uint32 BroadcastChanceKillUnknown;
    uint32 BroadcastChanceKillPet;
    uint32 BroadcastChanceKillPlayer;

    uint32 BroadcastChanceLevelupGeneric;
    uint32 BroadcastChanceLevelupTenX;
    uint32 BroadcastChanceLevelupMaxLevel;

    uint32 BroadcastChanceSuggestInstance;
    uint32 BroadcastChanceSuggestQuest;
    uint32 BroadcastChanceSuggestGrindMaterials;
    uint32 BroadcastChanceSuggestGrindReputation;
    uint32 BroadcastChanceSuggestSell;
    uint32 BroadcastChanceSuggestSomething;

    uint32 BroadcastChanceSuggestSomethingToxic;

    uint32 BroadcastChanceSuggestToxicLinks;
    std::string ToxicLinksPrefix;
    uint32 ToxicLinksRepliesChance;

    uint32 BroadcastChanceSuggestThunderfury;
    uint32 ThunderfuryRepliesChance;

    uint32 BroadcastChanceGuildManagement;

    uint32 GuildRepliesRate;

    bool RandomBotJoinBG;
    bool RandomBotAutoJoinBG;

    std::string RandomBotAutoJoinICBrackets;
    std::string RandomBotAutoJoinEYBrackets;
    std::string RandomBotAutoJoinAVBrackets;
    std::string RandomBotAutoJoinABBrackets;
    std::string RandomBotAutoJoinWSBrackets;
    std::string RandomBotAutoJoinHLBGBrackets;  // DarkChaos: Hinterland BG

    uint32 RandomBotAutoJoinBGICCount;
    uint32 RandomBotAutoJoinBGEYCount;
    uint32 RandomBotAutoJoinBGAVCount;
    uint32 RandomBotAutoJoinBGABCount;
    uint32 RandomBotAutoJoinBGWSCount;
    uint32 RandomBotAutoJoinBGHLBGCount;  // DarkChaos: Hinterland BG

    uint32 RandomBotAutoJoinArenaBracket;

    uint32 RandomBotAutoJoinBGRatedArena2v2Count;
    uint32 RandomBotAutoJoinBGRatedArena3v3Count;
    uint32 RandomBotAutoJoinBGRatedArena5v5Count;

    uint32 RandomBotTeleLowerLevel, RandomBotTeleHigherLevel;
    std::map<uint32, std::pair<uint32, uint32>> ZoneBrackets;
    // DarkChaos: a zone's bracket for one faction only (Playerbots.ZoneBracket.Alliance.<zone> / .Horde.<zone>).
    std::map<uint32, std::pair<uint32, uint32>> AllianceZoneBrackets;
    std::map<uint32, std::pair<uint32, uint32>> HordeZoneBrackets;
    bool LogInGroupOnly, LogValuesPerTick;
    bool SummonAtInnkeepersEnabled;
    std::string CombatStrategies, NonCombatStrategies;
    std::string RandomBotCombatStrategies, RandomBotNonCombatStrategies;
    std::string ReactStrategies, RandomBotReactStrategies;
    bool ApplyInstanceStrategies;
    uint32 RandomBotMinLevel, RandomBotMaxLevel;
    float RandomChangeMultiplier;

    // std::string premadeLevelSpec[MAX_CLASSES][10][91]; //lvl 10 - 100
    // ClassSpecs classSpecs[MAX_CLASSES];

    std::string PremadeSpecName[MAX_CLASSES][MAX_SPECNO];
    std::string PremadeSpecGlyph[MAX_CLASSES][MAX_SPECNO];
    std::vector<uint32> ParsedSpecGlyph[MAX_CLASSES][MAX_SPECNO];
    std::string PremadeSpecLink[MAX_CLASSES][MAX_SPECNO][MAX_LEVEL];
    std::string PremadeHunterPetLink[3][21];
    std::vector<std::vector<uint32>> ParsedSpecLinkOrder[MAX_CLASSES][MAX_SPECNO][MAX_LEVEL];
    std::vector<std::vector<uint32>> ParsedHunterPetLinkOrder[3][21];
    uint32 RandomClassSpecProb[MAX_CLASSES][MAX_SPECNO];
    uint32 RandomClassSpecIndex[MAX_CLASSES][MAX_SPECNO];

    std::string CommandPrefix, CommandSeparator;
    std::string RandomBotAccountPrefix;
    uint32 RandomBotAccountCount;
    bool RandomBotRandomPassword;
    bool DeleteRandomBotAccounts;
    uint32 RandomBotGuildCount, RandomBotGuildSizeMax;
    bool DeleteRandomBotGuilds;
    std::vector<uint32> PvpProhibitedZoneIds;
    std::vector<uint32> PvpProhibitedAreaIds;
    bool FastReactInBG;

    bool RandomBotsWalkingRPG;
    bool RandomBotsWalkingRPGInDoors;
    uint32 MinEnchantingBotLevel;
    uint32 LimitEnchantExpansion;
    uint32 LimitGearExpansion;
    uint32 RandomBotStartingLevel;
    bool GearScoreCheck;
    bool RandomBotPreQuests;
    bool BotSendMailEnabled;

    bool GuildTaskEnabled;
    uint32 MinGuildTaskChangeTime, MaxGuildTaskChangeTime;
    uint32 MinGuildTaskAdvertisementTime, MaxGuildTaskAdvertisementTime;
    uint32 MinGuildTaskRewardTime, MaxGuildTaskRewardTime;
    uint32 GuildTaskAdvertCleanupTime;
    uint32 GuildTaskKillTaskDistance;

    uint32 IterationsPerTick;

    std::mutex LogMutex;
    bool EnableAutoTradeOnItemMention;
    std::vector<std::string> TradeActionExcludedPrefixes;
    std::vector<std::string> AllowedLogFiles;
    std::unordered_map<std::string, std::pair<FILE*, bool>> LogFiles;

    std::vector<std::string> BotCheats;
    uint32 BotCheatMask = 0;

    struct WorldBuff
    {
        uint32 SpellId;
        uint32 FactionId;
        uint32 ClassId;
        uint32 SpecId;
        uint32 MinLevel;
        uint32 MaxLevel;
    };

    std::vector<WorldBuff> WorldBuffs;

    uint32 CommandServerPort;
    bool PerfMonEnabled;
    bool SummonWhenGroup;
    ShowHideCosmetic RandomBotShowHelmet;
    ShowHideCosmetic RandomBotShowCloak;
    bool RandomBotFixedLevel;
    bool DisableRandomLevels;
    float RandomBotXPRate;
    uint32 RandomBotAllianceRatio;
    uint32 RandomBotHordeRatio;
    bool DisableDeathKnightLogin;
    bool LimitTalentsExpansion;
    uint32 BotActiveAlone;
    uint32 BotActiveAloneDurationSeconds;
    uint32 BotActiveAloneForceWhenInRadius;
    bool BotActiveAloneForceWhenInZone;
    bool BotActiveAloneForceWhenInMap;
    bool BotActiveAloneForceWhenIsFriend;
    bool BotActiveAloneForceWhenInGuild;
    bool BotActiveAloneSmartScale;
    uint32 BotActiveAloneSmartScaleDiffLimitFloor;
    uint32 BotActiveAloneSmartScaleDiffLimitCeiling;
    uint32 BotActiveAloneSmartScalePercentile;  // 50-100; 100 = the slowest tick of the last 500
    uint32 BotActiveAloneSmartScaleWhenMinLevel;
    uint32 BotActiveAloneSmartScaleWhenMaxLevel;
    // DarkChaos: idle-bot cost switches (Playerbots.DCPerf.*), see playerbots.conf.dist.
    bool DCSlowIdleTriggers;
    uint32 DCAiBudgetMs;
    // DarkChaos: walk back into line of sight of the target or the member to heal (Playerbots.DCRegainLineOfSight).
    bool DCRegainLineOfSight;
    // DarkChaos: healers and damage dealers keep out of idle packs during dungeon fights (Playerbots.DCBodyPullGuard).
    bool DCBodyPullGuard;
    // DarkChaos: solo random bots call idle bots nearby into fights they cannot win (Playerbots.DCCallForHelp.*).
    bool DCCallForHelp;
    float DCCallForHelpRange;
    float DCCallForHelpLevelGapRange;
    uint32 DCCallForHelpMaxHelpers;
    uint32 DCCallForHelpLevelsBelow;
    uint32 DCCallForHelpLevelsAbove;
    uint32 DCCallForHelpLevelGap;
    uint32 DCCallForHelpFleeLevelGap;
    uint32 DCCallForHelpFleeNormalLevelGap;
    uint32 DCCallForHelpFleeNormalAlwaysLevelGap;
    // DarkChaos: the random bots of a group whose player is gone go back to their own life after this many seconds
    // (Playerbots.DCOrphanGroupReleaseDelay, 0 = never), and a random bot still for Playerbots.DCStrandedMinutes with
    // nothing to wait for is freed (0 = never).
    uint32 DCOrphanGroupReleaseDelay;
    uint32 DCStrandedMinutes;

    bool FreeMethodLoot;
    int32 LootNeedRollLevel;
    bool LootGreedRollLevel;
    bool LootRollRecipe;
    bool LootRollDisenchant;
    std::string AutoPickReward;
    bool AutoEquipUpgradeLoot;
    float EquipUpgradeThreshold;
    bool TwoRoundsGearInit;
    bool SyncQuestWithPlayer;
    bool SyncQuestForPlayer;
    bool DropObsoleteQuests;
    bool AllowLearnTrainerSpells;
    bool AutoPickTalents;
    bool AutoPickTalentsForPlayerControlledBots;
    bool AutoUpgradeEquip;
    // Random bots of at least DCStaleGearMinLevel (0 = off) get an incremental gear pass on refresh while an
    // equipped item's required level trails theirs by DCStaleGearLevelGap. See PlayerbotFactory::RefreshStaleEquipment.
    uint32 DCStaleGearMinLevel;
    uint32 DCStaleGearLevelGap;
    // No bot PvP within this many yards (+ wander distance) of a contested guard's spawn: hitting a player there
    // flags the hitter (Unit::SetContestedPvP, also on retaliation) and the guards kill it. 0 = off.
    uint32 DCContestedGuardRadius;
    int32 HunterWolfPet;
    int32 DefaultPetStance;
    int32 PetChatCommandDebug;
    bool AutoLearnTrainerSpells;
    bool AutoDoQuests;
    bool EnableNewRpgStrategy;
    float RpgTargetSearchDistance;
    bool CollectDetailedQuestStats;

    // Azshara Crater is a small custom leveling zone, so the number of bots on it is capped and
    // they stay put until they outgrow it. See BotStartLocations::GetCraterStart().
    uint32 AzsharaCraterMaxBots;
    uint32 AzsharaCraterGraduationLevel;

    // Order in which bots play the crater quests: the quest-giver NPC entries of each hub, hubs in order.
    // See DCCraterQuestline.
    bool DCCraterQuestlineEnabled;
    std::vector<std::vector<uint32>> DCCraterQuestlineHubs;

    // DarkChaos leveling continents (maps 750/751, plus 861 The Molten Front). Bot slots per map, see DCMapRoster.
    std::map<uint32, uint32> DCMapBotCaps;
    // Maps whose quests are checked against their own spawns, see DCQuestSpawnIndex.
    std::vector<uint32> DCQuestSpawnMaps;
    // Quest POIs stored for the stock map (value) also count on the DC copy of it (key).
    std::map<uint32, uint32> DCQuestPoiMapAlias;
    // Quests given on those maps that bots never take (scripted, elite or item-use mechanics they cannot do).
    std::vector<uint32> DCSkipQuests;
    // Maps where an objective nothing stands for is credited at its quest map point, and quests that get all their
    // objectives that way; see DCQuestSpawnIndex::IsPointGoal.
    std::vector<uint32> DCPointCreditMaps;
    std::vector<uint32> DCPointCreditQuests;
    // Per map: the chance in percent that a bot's teleport for level goes to the scouts of today's world quests there,
    // see DCWorldQuests.
    std::map<uint32, uint32> DCWorldQuestVisits;
    // Minutes between automatic writes of playerbots_quest_stats.json; 0 = only on `rndbot questdump`.
    uint32 DCQuestStatsDumpMinutes;

    // Level a bot death knight starts at when it is placed at Ebon Hold instead of the crater.
    // See BotStartLocations::GetDeathKnightStartLevel().
    uint32 DeathKnightStartLevel;
    bool EnableTravelNodes;
    uint32 TravelNodeProbeSteps;
    float TravelNodeDirectDistance;
    std::unordered_map<NewRpgStatus, uint32> RpgStatusProbWeight;
    bool SyncLevelWithPlayers;
    bool RandomBotConcentrateInPlayerZone;
    bool AutoLearnQuestSpells;
    bool AutoTeleportForLevel;
    bool RandomBotGroupNearby;
    int32 EnableRandomBotTrading;
    uint32 TweakValue;  // Debugging config

    uint32 RandomBotArenaTeamMaxRating;
    uint32 RandomBotArenaTeamMinRating;
    uint32 RandomBotArenaTeam2v2Count;
    uint32 RandomBotArenaTeam3v3Count;
    uint32 RandomBotArenaTeam5v5Count;
    bool DeleteRandomBotArenaTeams;

    uint32 SelfBotLevel;
    bool DowngradeMaxLevelBot;
    bool EquipAndSpecPersistence;
    int32 EquipAndSpecPersistenceLevel;
    int32 GroupInvitationPermission;
    bool AllowBattlegroundCommands;
    bool BattlegroundBotsFollowMaster;
    bool KeepAltsInGroup = false;
    bool AllowSummonInCombat;
    bool AllowSummonWhenMasterIsDead;
    bool AllowSummonWhenBotIsDead;
    int ReviveBotWhenSummoned;
    bool BotRepairWhenSummon;
    bool AutoInitOnly;
    bool ResetInstanceIdForAltBots;
    float AutoInitEquipLevelLimitRatio;
    int32 MaxAddedBots;
    int32 AddClassCommand;
    int32 AddClassAccountPoolSize;
    bool AddClassRandomCharacter;
    int32 MaintenanceCommand;
    bool AltMaintenanceAttunementQs,
            AltMaintenanceBags,
            AltMaintenanceAmmo,
            AltMaintenanceFood,
            AltMaintenanceReagents,
            AltMaintenanceConsumables,
            AltMaintenancePotions,
            AltMaintenanceTalentTree,
            AltMaintenancePet,
            AltMaintenancePetTalents,
            AltMaintenanceClassSpells,
            AltMaintenanceAvailableSpells,
            AltMaintenanceSkills,
            AltMaintenanceReputation,
            AltMaintenanceSpecialSpells,
            AltMaintenanceMounts,
            AltMaintenanceGlyphs,
            AltMaintenanceKeyring,
            AltMaintenanceGemsEnchants;
    int32 AutoGearCommand, AutoGearCommandAltBots, AutoGearQualityLimit, AutoGearScoreLimit;
    int32 AutoGearBisCommand;

    uint32 UseGroundMountAtMinLevel;
    uint32 UseFastGroundMountAtMinLevel;
    uint32 UseFlyMountAtMinLevel;
    uint32 UseFastFlyMountAtMinLevel;
    // DarkChaos: the core rates mount speed by Riding skill alone (DC.MountSpeed.RidingSkill = 2), so a mount
    // that needs more Riding than the bot has still only runs at the bot's own Riding speed.
    bool MountSpeedFollowsRiding;

    // stagger flightpath takeoff
    uint32 BotTaxiDelayMin;
    uint32 BotTaxiDelayMax;
    uint32 BotTaxiGapMs;
    uint32 BotTaxiGapJitterMs;

    std::string const GetTimestampStr();
    bool HasLog(std::string const fileName)
    {
        return std::find(AllowedLogFiles.begin(), AllowedLogFiles.end(), fileName) != AllowedLogFiles.end();
    };
    bool OpenLog(std::string const fileName, char const* mode = "a");
    bool IsLogOpen(std::string const fileName)
    {
        auto it = LogFiles.find(fileName);
        return it != LogFiles.end() && it->second.second;
    }
    void Log(std::string const fileName, char const* str, ...);

    void LoadWorldBuff();

    static std::vector<std::vector<uint32>> ParseTempTalentsOrder(uint32 cls, std::string temp_talents_order);
    static std::vector<std::vector<uint32>> ParseTempPetTalentsOrder(uint32 spec, std::string temp_talents_order);

    bool RestrictHealerDPS = false;
    std::vector<uint32> RestrictedHealerDPSMaps;
    bool IsRestrictedHealerDPSMap(uint32 mapId) const;

    std::vector<uint32> ExcludedHunterPetFamilies;

    // Random bot level brackets (periodic redistribution across per-faction level ranges). See
    // RandomBotLevelMgr; percentages here are the as-configured values, not the runtime working copy.
    bool LevelBracketsEnabled;
    uint32 LevelBracketsCheckFrequency;
    uint32 LevelBracketsFlaggedCheckFrequency;
    uint32 LevelBracketsFlaggedProcessLimit;
    bool LevelBracketsIgnoreGuildWithRealPlayers;
    bool LevelBracketsIgnoreArenaTeamBots;
    bool LevelBracketsIgnoreFriendListed;
    std::vector<std::string> LevelBracketsExcludeNames;
    uint8 LevelBracketsNumRanges;
    std::vector<LevelBracketConfig> LevelBracketsAlliance;
    std::vector<LevelBracketConfig> LevelBracketsHorde;
    bool LevelBracketsDynamicDistribution;
    float LevelBracketsRealPlayerWeight;
    bool LevelBracketsSyncFactions;

    // Random bot level reset (reset random bots reaching max level). See RandomBotLevelMgr.
    bool ResetBotLevelEnabled;
    uint8 ResetBotLevelMaxLevel;
    uint8 ResetBotLevelResetTo;
    uint8 ResetBotLevelSkipFrom;
    uint8 ResetBotLevelSkipTo;
    uint8 ResetBotLevelChance;
    bool ResetBotLevelScaledChance;
    bool ResetBotLevelRestrictTimePlayed;
    uint32 ResetBotLevelMinTimePlayed;
    uint32 ResetBotLevelPlayedTimeCheckFrequency;
    bool ResetBotLevelIgnoreGuildWithRealPlayers;
    std::vector<std::string> ResetBotLevelExcludeNames;

private:
    PlayerbotAIConfig() = default;
    ~PlayerbotAIConfig() = default;

    PlayerbotAIConfig(PlayerbotAIConfig const&) = delete;
    PlayerbotAIConfig& operator=(PlayerbotAIConfig const&) = delete;

    PlayerbotAIConfig(PlayerbotAIConfig&&) = delete;
    PlayerbotAIConfig& operator=(PlayerbotAIConfig&&) = delete;
};

#define sPlayerbotAIConfig PlayerbotAIConfig::Instance()

#endif
