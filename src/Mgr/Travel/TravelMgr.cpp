/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "TravelMgr.h"

#include "QuestLevelRules.h"
#include "AreaDefines.h"
#include "BotStartLocation.h"
#include "CellImpl.h"
#include "ChatHelper.h"
#include "Corpse.h"
#include "Creature.h"
#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "DCSpawnEntries.h"
#include "DCWorldQuests.h"
#include "DatabaseEnv.h"
#include "GameEventMgr.h"
#include "Log.h"
#include "Map.h"
#include "MapMgr.h"
#include "NewRpgHelpers.h"
#include "ModelIgnoreFlags.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Playerbots.h"
#include "RaceMgr.h"
#include "StringFormat.h"
#include "Talentspec.h"
#include "TransportMgr.h"
#include "TravelNode.h"
#include "World.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <tuple>
#include <unordered_set>

namespace
{
    constexpr uint32 PATHING_CREATURE_ENTRY = 1;
    constexpr float CROSS_MAP_DISTANCE = 200000.0f;
}

// Navigation data

struct Capital
{
    uint32              zoneId;
    TeamId              team;
    char const*         name;
    std::vector<uint16> bankers;
};

static const std::vector<Capital> capitals = {
    { AREA_STORMWIND_CITY,  TEAM_ALLIANCE, "Stormwind",     {2455, 2456, 2457} },
    { AREA_IRONFORGE,       TEAM_ALLIANCE, "Ironforge",     {2460, 2461, 5099} },
    { AREA_DARNASSUS,       TEAM_ALLIANCE, "Darnassus",     {4155, 4208, 4209} },
    { AREA_THE_EXODAR,      TEAM_ALLIANCE, "Exodar",        {17773, 18350, 16710} },
    { AREA_ORGRIMMAR,       TEAM_HORDE,    "Orgrimmar",     {3320, 3309, 3318} },
    { AREA_UNDERCITY,       TEAM_HORDE,    "Undercity",     {4549, 2459, 2458, 4550} },
    { AREA_THUNDER_BLUFF,   TEAM_HORDE,    "Thunder Bluff", {2996, 8356, 8357} },
    { AREA_SILVERMOON_CITY, TEAM_HORDE,    "Silvermoon",    {17631, 17632, 17633, 16615, 16616, 16617} },
    { AREA_SHATTRATH_CITY,  TEAM_NEUTRAL,  "Shattrath",     {19246, 19338, 19034, 19318} },
    { AREA_DALARAN,         TEAM_NEUTRAL,  "Dalaran",       {30604, 30605, 30607, 28675, 28676, 28677, 29530} }
};

// Dalaran is the last stock banker city. Not DEFAULT_MAX_LEVEL: a raised level cap raises that too.
static constexpr uint32 STOCK_BANKER_MAX_LEVEL = 80;

static Capital const* FindCapitalByZone(uint32 zoneId)
{
    for (Capital const& capital : capitals)
        if (capital.zoneId == zoneId)
            return &capital;
    return nullptr;
}

static Capital const* FindCapitalByBanker(uint16 bankerEntry)
{
    for (Capital const& capital : capitals)
        for (uint16 bankerId : capital.bankers)
            if (bankerId == bankerEntry)
                return &capital;
    return nullptr;
}

static int GetCityWeight(uint32 zoneId)
{
    switch (zoneId)
    {
        case AREA_STORMWIND_CITY:  return sPlayerbotAIConfig.WeightTeleToStormwind;
        case AREA_IRONFORGE:       return sPlayerbotAIConfig.WeightTeleToIronforge;
        case AREA_DARNASSUS:       return sPlayerbotAIConfig.WeightTeleToDarnassus;
        case AREA_THE_EXODAR:      return sPlayerbotAIConfig.WeightTeleToExodar;
        case AREA_ORGRIMMAR:       return sPlayerbotAIConfig.WeightTeleToOrgrimmar;
        case AREA_UNDERCITY:       return sPlayerbotAIConfig.WeightTeleToUndercity;
        case AREA_THUNDER_BLUFF:   return sPlayerbotAIConfig.WeightTeleToThunderBluff;
        case AREA_SILVERMOON_CITY: return sPlayerbotAIConfig.WeightTeleToSilvermoonCity;
        case AREA_SHATTRATH_CITY:  return sPlayerbotAIConfig.WeightTeleToShattrathCity;
        case AREA_DALARAN:         return sPlayerbotAIConfig.WeightTeleToDalaran;
    }
    return 0;
}

WorldPosition::WorldPosition(std::string const str)
{
    std::vector<std::string> tokens = split(str, '|');
    if (tokens.size() == 5)
    {
        try
        {
            m_mapId = std::stoi(tokens[0]);
            m_positionX = std::stof(tokens[1]);
            m_positionY = std::stof(tokens[2]);
            m_positionZ = std::stof(tokens[3]);
            m_orientation = std::stof(tokens[4]);
        }
        catch (std::exception const&)
        {
            m_mapId = 0;
            m_positionX = 0.0f;
            m_positionY = 0.0f;
            m_positionZ = 0.0f;
            m_orientation = 0.0f;
        }
    }
}

WorldPosition::WorldPosition(uint32 mapId, Position const& pos)
    : WorldLocation(mapId, pos.GetPositionX(), pos.GetPositionY(), pos.GetPositionZ(), pos.GetOrientation())
{
}

WorldPosition::WorldPosition(WorldObject const* wo)
{
    if (wo)
    {
        set(WorldLocation(wo->GetMapId(), wo->GetPositionX(), wo->GetPositionY(), wo->GetPositionZ(),
                          wo->GetOrientation()));
    }
}

WorldPosition::WorldPosition(std::vector<WorldPosition*> list, WorldPositionConst conType)
{
    uint32 size = list.size();
    if (!size)
        return;

    if (size == 1)
        set(*list.front());
    else if (conType == WP_RANDOM)
        set(*list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
    {
        set(std::accumulate(list.begin(), list.end(), WorldLocation(list[0]->GetMapId(), 0, 0, 0, 0),
                            [size](WorldLocation i, WorldPosition* j)
                            {
                                i.m_positionX += j->GetPositionX() / size;
                                i.m_positionY += j->GetPositionY() / size;
                                i.m_positionZ += j->GetPositionZ() / size;
                                i.NormalizeOrientation(i.m_orientation += j->GetOrientation() / size);
                                return i;
                            }));
    }
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(*pos.closestSq(list));
    }
}

WorldPosition::WorldPosition(std::vector<WorldPosition> list, WorldPositionConst conType)
{
    uint32 size = list.size();
    if (!size)
        return;

    if (size == 1)
        set(list.front());
    else if (conType == WP_RANDOM)
        set(list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
    {
        set(std::accumulate(list.begin(), list.end(), WorldLocation(list[0].GetMapId(), 0, 0, 0, 0),
                            [size](WorldLocation i, WorldPosition& j)
                            {
                                i.m_positionX += j.GetPositionX() / size;
                                i.m_positionY += j.GetPositionY() / size;
                                i.m_positionZ += j.GetPositionZ() / size;
                                i.NormalizeOrientation(i.m_orientation += j.GetOrientation() / size);
                                return i;
                            }));
    }
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(pos.closestSq(list));
    }
}

WorldPosition::WorldPosition(uint32 mapid, GridCoord grid)
    : WorldLocation(mapid, (int32(grid.x_coord) - CENTER_GRID_ID - 0.5) * SIZE_OF_GRIDS + CENTER_GRID_OFFSET,
                    (int32(grid.y_coord) - CENTER_GRID_ID - 0.5) * SIZE_OF_GRIDS + CENTER_GRID_OFFSET, 0, 0)
{
}

WorldPosition::WorldPosition(uint32 mapid, CellCoord cell)
    : WorldLocation(
          mapid, (int32(cell.x_coord) - CENTER_GRID_CELL_ID - 0.5) * SIZE_OF_GRID_CELL + CENTER_GRID_CELL_OFFSET,
          (int32(cell.y_coord) - CENTER_GRID_CELL_ID - 0.5) * SIZE_OF_GRID_CELL + CENTER_GRID_CELL_OFFSET, 0, 0)
{
}

void WorldPosition::set(WorldLocation const& pos) { WorldRelocate(pos); }

void WorldPosition::set(WorldPosition const& pos)
{
    WorldRelocate(pos.m_mapId, pos.GetPositionX(), pos.GetPositionY(), pos.GetPositionZ(), pos.GetOrientation());
}

void WorldPosition::set(WorldObject const* pos)
{
    WorldRelocate(pos->GetMapId(), pos->GetPositionX(), pos->GetPositionY(), pos->GetPositionZ(), pos->GetOrientation());
}

void WorldPosition::setMapId(uint32 id)
{
    m_mapId = id;
}

void WorldPosition::setX(float x) { m_positionX = x; }

void WorldPosition::setY(float y) { m_positionY = y; }

void WorldPosition::setZ(float z) { m_positionZ = z; }

void WorldPosition::setO(float o) { m_orientation = o; }

WorldPosition::operator bool() const
{
    return GetMapId() != 0 || GetPositionX() != 0 || GetPositionY() != 0 || GetPositionZ() != 0;
}

bool operator==(WorldPosition const& p1, WorldPosition const& p2)
{
    return p1.GetMapId() == p2.GetMapId() && p2.GetPositionX() == p1.GetPositionX() &&
           p2.GetPositionY() == p1.GetPositionY() && p2.GetPositionZ() == p1.GetPositionZ() &&
           p2.GetOrientation() == p1.GetOrientation();
}

bool operator!=(WorldPosition const& p1, WorldPosition const& p2) { return !(p1 == p2); }

WorldPosition& WorldPosition::operator+=(WorldPosition const& p1)
{
    m_positionX += p1.GetPositionX();
    m_positionY += p1.GetPositionY();
    m_positionZ += p1.GetPositionZ();
    return *this;
}

WorldPosition& WorldPosition::operator-=(WorldPosition const& p1)
{
    m_positionX -= p1.GetPositionX();
    m_positionY -= p1.GetPositionY();
    m_positionZ -= p1.GetPositionZ();
    return *this;
}

bool WorldPosition::isOverworld()
{
    return GetMapId() == MAP_EASTERN_KINGDOMS || GetMapId() == MAP_KALIMDOR || GetMapId() == MAP_OUTLAND ||
           GetMapId() == MAP_NORTHREND;
}

bool WorldPosition::isInWater(WorldObject const* unit)
{
    Map* map = getMap(unit);
    return map && map->IsInWater(PHASEMASK_NORMAL, GetPositionX(), GetPositionY(), GetPositionZ(),
                                 DEFAULT_COLLISION_HEIGHT);
};

bool WorldPosition::isUnderWater(WorldObject const* unit)
{
    Map* map = getMap(unit);
    return map && map->IsUnderWater(PHASEMASK_NORMAL, GetPositionX(), GetPositionY(), GetPositionZ(),
                                    DEFAULT_COLLISION_HEIGHT);
};

bool WorldPosition::isDarkWater()
{
    Map* map = getMap();
    if (!map)
        return false;

    LiquidData const& liquidData = map->GetLiquidData(PHASEMASK_NORMAL, GetPositionX(), GetPositionY(),
                                                      GetPositionZ(), DEFAULT_COLLISION_HEIGHT,
                                                      MAP_LIQUID_TYPE_WATER | MAP_LIQUID_TYPE_OCEAN);

    return (liquidData.Status & MAP_LIQUID_STATUS_SWIMMING) != 0 &&
           (liquidData.Flags & MAP_LIQUID_TYPE_DARK_WATER) != 0;
};

bool WorldPosition::setAtWaterSurface(WorldObject const* unit)
{
    if (!isInWater(unit) && !isUnderWater(unit))
        return false;
    Map* map = getMap(unit);
    if (!map)
        return false;
    // The water check above makes sure that this returns the water level, not the ground level.
    float const level = map->GetWaterOrGroundLevel(PHASEMASK_NORMAL,
                                                   GetPositionX(),
                                                   GetPositionY(),
                                                   GetPositionZ());
    if (level <= INVALID_HEIGHT)
        return false;
    setZ(level + 0.5f);
    return true;
}

bool WorldPosition::IsValid()
{
    return !(GetMapId() == MAPID_INVALID && GetPositionX() == 0 && GetPositionY() == 0 && GetPositionZ() == 0);
}

WorldPosition WorldPosition::relPoint(WorldPosition* center)
{
    return WorldPosition(GetMapId(), GetPositionX() - center->GetPositionX(), GetPositionY() - center->GetPositionY(),
                         GetPositionZ() - center->GetPositionZ(), GetOrientation());
}

WorldPosition WorldPosition::offset(WorldPosition* center)
{
    return WorldPosition(GetMapId(), GetPositionX() + center->GetPositionX(), GetPositionY() + center->GetPositionY(),
                         GetPositionZ() + center->GetPositionZ(), GetOrientation());
}

float WorldPosition::size()
{
    return GetExactDist(0.0f, 0.0f, 0.0f);
}

float WorldPosition::distance(WorldPosition* center)
{
    if (GetMapId() == center->GetMapId())
        return GetExactDist(center->GetPositionX(), center->GetPositionY(), center->GetPositionZ());

    return CROSS_MAP_DISTANCE;
};

float WorldPosition::fDist(WorldPosition* center)
{
    if (GetMapId() == center->GetMapId())
        return GetExactDist2d(center->GetPositionX(), center->GetPositionY());

    return CROSS_MAP_DISTANCE;
};

float mapTransfer::fDist(WorldPosition start, WorldPosition end)
{
    return start.fDist(pointFrom) + portalLength + pointTo.fDist(end);
}

// When moving from this along list return last point that falls within range.
// Distance is move distance along path.
WorldPosition WorldPosition::lastInRange(std::vector<WorldPosition> list, float minDist, float maxDist)
{
    WorldPosition rPoint;

    float startDist = 0.0f;

    // Enter the path at the closest point.
    for (auto& p : list)
    {
        float curDist = distance(p);
        if (startDist < curDist || p == list.front())
            startDist = curDist + 0.1f;
    }

    float totalDist = 0.0f;

    // Follow the path from the last nearest point
    // Return last point in range.
    for (auto& p : list)
    {
        float curDist = distance(p);

        if (totalDist > 0)  // We have started the path. Keep counting.
            totalDist += p.distance(std::prev(&p, 1));

        if (curDist == startDist)  // Start the path here.
            totalDist = startDist;

        if (minDist > 0 && totalDist < minDist)
            continue;

        if (maxDist > 0 && totalDist > maxDist)
            continue;  // We do not break here because the path may loop back and have a second startDist point.

        rPoint = p;
    }

    return rPoint;
};

// Todo: remove or adjust to above standard.
WorldPosition WorldPosition::firstOutRange(std::vector<WorldPosition> list, float minDist, float maxDist)
{
    WorldPosition rPoint;

    for (auto& p : list)
    {
        if (minDist > 0 && distance(p) < minDist)
            return p;

        if (maxDist > 0 && distance(p) > maxDist)
            return p;

        rPoint = p;
    }

    return rPoint;
}

// Returns true if (on the x-y plane) the position is inside the three points.
bool WorldPosition::isInside(WorldPosition* p1, WorldPosition* p2, WorldPosition* p3)
{
    if (GetMapId() != p1->GetMapId() || GetMapId() != p2->GetMapId() || GetMapId() != p3->GetMapId())
        return false;

    float d1, d2, d3;
    bool has_neg, has_pos;

    d1 = mSign(p1, p2);
    d2 = mSign(p2, p3);
    d3 = mSign(p3, p1);

    has_neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    has_pos = (d1 > 0) || (d2 > 0) || (d3 > 0);

    return !(has_neg && has_pos);
}

MapEntry const* WorldPosition::getMapEntry() { return sMapStore.LookupEntry(GetMapId()); };

uint32 WorldPosition::getInstanceId()
{
    if (Map* map = sMapMgr->FindBaseMap(GetMapId()))
        return map->GetInstanceId();

    return 0;
}

Map* WorldPosition::getMap()
{
    return sMapMgr->FindMap(GetMapId(), getMapEntry()->Instanceable() ? getInstanceId() : 0);
}

Map* WorldPosition::getMap(WorldObject const* unit)
{
    Map* map = unit ? unit->FindMap() : nullptr;
    return map && map->GetId() == GetMapId() && !map->Instanceable() ? map : getMap();
}

float WorldPosition::getHeight()  // remove const - whipowill
{
    return getMap()->GetHeight(GetPositionX(), GetPositionY(), GetPositionZ());
}

G3D::Vector3 WorldPosition::getVector3() { return G3D::Vector3(GetPositionX(), GetPositionY(), GetPositionZ()); }

std::string const WorldPosition::print()
{
    std::ostringstream out;
    out << GetMapId() << std::fixed << std::setprecision(2);
    out << ';' << GetPositionX();
    out << ';' << GetPositionY();
    out << ';' << GetPositionZ();
    out << ';' << GetOrientation();

    return out.str();
}

std::string const WorldPosition::to_string()
{
    std::stringstream out;
    out << GetMapId() << '|';
    out << GetPositionX() << '|';
    out << GetPositionY() << '|';
    out << GetPositionZ() << '|';
    out << GetOrientation();
    return out.str();
}

std::vector<std::string> WorldPosition::split(std::string const& s, char delimiter)
{
    std::vector<std::string> tokens;
    std::string token;
    std::istringstream tokenStream(s);
    while (std::getline(tokenStream, token, delimiter))
    {
        tokens.push_back(token);
    }
    return tokens;
}

void WorldPosition::printWKT(std::vector<WorldPosition> points, std::ostringstream& out, uint32 dim, bool loop)
{
    switch (dim)
    {
        case 0:
            if (points.size() == 1)
                out << "\"POINT(";
            else
                out << "\"MULTIPOINT(";
            break;
        case 1:
            out << "\"LINESTRING(";
            break;
        case 2:
            out << "\"POLYGON((";
    }

    for (auto& p : points)
        out << p.getDisplayX() << " " << p.getDisplayY() << (!loop && &p == &points.back() ? "" : ",");

    if (loop)
        out << points.front().getDisplayX() << " " << points.front().getDisplayY();

    out << (dim == 2 ? "))\"," : ")\",");
}

WorldPosition WorldPosition::getDisplayLocation()
{
    WorldPosition pos = TravelNodeMap::instance().getMapOffset(GetMapId());
    return offset(const_cast<WorldPosition*>(&pos));
}

uint16 WorldPosition::getAreaId()
{
    return sMapMgr->GetAreaId(PHASEMASK_NORMAL, GetMapId(), GetPositionX(), GetPositionY(), GetPositionZ());
}

AreaTableEntry const* WorldPosition::getArea()
{
    uint16 areaId = getAreaId();
    if (!areaId)
        return nullptr;

    return sAreaTableStore.LookupEntry(areaId);
}

std::string const WorldPosition::getAreaName(bool fullName, bool zoneName)
{
    if (!isOverworld())
    {
        MapEntry const* map = sMapStore.LookupEntry(GetMapId());
        if (map)
            return map->name[0];
    }

    AreaTableEntry const* area = getArea();
    if (!area)
        return "";

    std::string areaName = area->area_name[0];

    if (fullName)
    {
        uint16 zoneId = area->zone;

        while (zoneId > 0)
        {
            AreaTableEntry const* parentArea = sAreaTableStore.LookupEntry(zoneId);
            if (!parentArea)
                break;

            std::string const subAreaName = parentArea->area_name[0];

            if (zoneName)
                areaName = subAreaName;
            else
                areaName = subAreaName + " " + areaName;

            zoneId = parentArea->zone;
        }
    }

    return areaName;
}

std::set<Transport*> WorldPosition::getTransports(uint32 /*entry*/)
{
    /*
    if (!entry)
        return getMap()->m_transports;
    else
    {
    */
    std::set<Transport*> transports;
    /*
    for (auto transport : getMap()->m_transports)
        if (transport->GetEntry() == entry)
            transports.insert(transport);

    return transports;
}
*/
    return transports;
}

std::vector<GridCoord> WorldPosition::getGridCoord(WorldPosition secondPos)
{
    std::vector<GridCoord> retVec;

    int lx = std::min(getGridCoord().x_coord, secondPos.getGridCoord().x_coord);
    int ly = std::min(getGridCoord().y_coord, secondPos.getGridCoord().y_coord);
    int ux = std::max(getGridCoord().x_coord, secondPos.getGridCoord().x_coord);
    int uy = std::max(getGridCoord().y_coord, secondPos.getGridCoord().y_coord);

    int32 border = 1;

    lx = std::min(std::max(border, lx), MAX_NUMBER_OF_GRIDS - border);
    ly = std::min(std::max(border, ly), MAX_NUMBER_OF_GRIDS - border);
    ux = std::min(std::max(border, ux), MAX_NUMBER_OF_GRIDS - border);
    uy = std::min(std::max(border, uy), MAX_NUMBER_OF_GRIDS - border);

    for (int x = lx - border; x <= ux + border; x++)
    {
        for (int y = ly - border; y <= uy + border; y++)
        {
            retVec.push_back(GridCoord(x, y));
        }
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromGridCoord(GridCoord gridCoord)
{
    std::vector<WorldPosition> retVec;
    GridCoord g;

    for (uint32 d = 0; d < 4; d++)
    {
        g = gridCoord;

        if (d == 1 || d == 2)
            g.inc_x(1);

        if (d == 2 || d == 3)
            g.inc_y(1);

        retVec.push_back(WorldPosition(GetMapId(), g));
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromCellCoord(CellCoord cellcoord)
{
    std::vector<WorldPosition> retVec;
    CellCoord p;

    for (uint32 d = 0; d < 4; d++)
    {
        p = cellcoord;

        if (d == 1 || d == 2)
            p.inc_x(1);

        if (d == 2 || d == 3)
            p.inc_y(1);

        retVec.push_back(WorldPosition(GetMapId(), p));
    }
    return retVec;
}

std::vector<WorldPosition> WorldPosition::gridFromCellCoord(CellCoord cellCoord)
{
    Cell c(cellCoord);

    return fromGridCoord(GridCoord(c.GridX(), c.GridY()));
}

std::vector<WorldPosition> WorldPosition::fromPointsArray(std::vector<G3D::Vector3> path)
{
    std::vector<WorldPosition> retVec;
    for (auto p : path)
        retVec.push_back(WorldPosition(GetMapId(), p.x, p.y, p.z, GetOrientation()));

    return retVec;
}

Unit* TravelMgr::GetPathingCreature(uint32 mapId)
{
    auto it = pathingCreatures.find(mapId);
    if (it != pathingCreatures.end())
        return it->second;

    Map* map = sMapMgr->CreateBaseMap(mapId);
    if (!map)
        return nullptr;

    for (uint32 x = 0; x < MAX_NUMBER_OF_GRIDS; ++x)
        for (uint32 y = 0; y < MAX_NUMBER_OF_GRIDS; ++y)
            map->EnsureGridCreated(GridCoord(x, y));

    Creature* creature = new Creature();
    if (!creature->Create(map->GenerateLowGuid<HighGuid::Unit>(), map, PHASEMASK_NORMAL,
                        PATHING_CREATURE_ENTRY, 0, 0.0f, 0.0f, 0.0f, 0.0f))
    {
        delete creature;
        return nullptr;
    }

    pathingCreatures[mapId] = creature;
    return creature;
}

void TravelMgr::ReleasePathingCreatures()
{
    for (auto& entry : pathingCreatures)
        delete entry.second;

    pathingCreatures.clear();
}

// A single pathfinding attempt from one position to another. Returns pathfinding status and path.
std::vector<WorldPosition> WorldPosition::getPathStepFrom(WorldPosition startPos, PathGenerator& path, Unit const* unit)
{
    // Use the overload with an explicit start. Without it, each step starts at the current position
    // of the unit, and the chain does not advance.
    if (!path.CalculatePath(startPos.GetPositionX(), startPos.GetPositionY(), startPos.GetPositionZ(),
                            GetPositionX(), GetPositionY(), GetPositionZ(), false))
        return {};

    Movement::PointsArray points = path.GetPath();
    PathType type = path.GetPathType();

    // AC can set NORMAL together with NOT_USING_PATH or NOPATH. Each one is a 2-point BuildShortcut line through
    // the terrain. SHORT is such a line only without INCOMPLETE: SetKeepLimitedPath gives both, with real points.
    if (!(type & (PATHFIND_NORMAL | PATHFIND_INCOMPLETE)) ||
        (type & (PATHFIND_NOT_USING_PATH | PATHFIND_NOPATH | PATHFIND_SHORTCUT)) ||
        ((type & PATHFIND_SHORT) && !(type & PATHFIND_INCOMPLETE)))
        return {};

    std::vector<WorldPosition> retvec = fromPointsArray(points);
    if (retvec.empty())
        return {};

    // Add a 5y step underwater, because water volumes often have little navmesh.
    if (type & PATHFIND_INCOMPLETE)
    {
        WorldPosition end = *this;
        WorldPosition lastPoint = retvec.back();
        float dist = lastPoint.distance(&end);

        if (dist < 50.0f && lastPoint.isUnderWater(unit) && end.isUnderWater(unit))
        {
            Map* m = end.getMap(unit);
            bool inLos = m && m->isInLineOfSight(
                lastPoint.GetPositionX(), lastPoint.GetPositionY(), lastPoint.GetPositionZ() + 1.0f,
                end.GetPositionX(), end.GetPositionY(), end.GetPositionZ() + 1.0f,
                PHASEMASK_NORMAL, LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
            if (inLos)
            {
                if (dist < 5.0f)
                    retvec.push_back(end);
                else
                {
                    float dx = end.GetPositionX() - lastPoint.GetPositionX();
                    float dy = end.GetPositionY() - lastPoint.GetPositionY();
                    float dz = end.GetPositionZ() - lastPoint.GetPositionZ();
                    float scale = 5.0f / dist;
                    retvec.emplace_back(end.GetMapId(),
                                        lastPoint.GetPositionX() + dx * scale,
                                        lastPoint.GetPositionY() + dy * scale,
                                        lastPoint.GetPositionZ() + dz * scale);
                }
            }
        }
    }

    return retvec;
}

bool WorldPosition::cropPathTo(std::vector<WorldPosition>& path, float maxDistance)
{
    if (path.empty())
        return false;

    auto bestPos = std::min_element(path.begin(), path.end(),
                                    [this](WorldPosition i, WorldPosition j)
                                    { return this->sqDistance(i) < this->sqDistance(j); });

    bool insRange = this->sqDistance(*bestPos) <= maxDistance * maxDistance;

    if (bestPos == path.end())
        return insRange;

    path.erase(std::next(bestPos), path.end());

    return insRange;
}

// A sequential series of pathfinding attempts. Returns the complete path and if the patfinder eventually found a way to
// the destination.
std::vector<WorldPosition> WorldPosition::getPathFromPath(std::vector<WorldPosition> startPath, Unit* bot,
                                                          uint8 maxAttempt, PathProbeInfo* info, bool keepLimited)
{
    PathProbeInfo localInfo;
    PathProbeInfo& probe = info ? *info : localInfo;
    probe = PathProbeInfo();

    // We start at the end of the last path.
    WorldPosition currentPos = startPath.back();

    // No pathfinding across maps.
    if (GetMapId() != currentPos.GetMapId())
        return {};

    std::vector<WorldPosition> subPath, fullPath = startPath;

    Unit* pathUnit = bot ? bot : TravelMgr::instance().GetPathingCreature(GetMapId());
    if (!pathUnit)
        return fullPath;

    PathGenerator path(pathUnit);
    // The temporary creature that makes the node links has no bot filter. Without this, it walks on lava
    // and steep ground, and the stored paths go to the spline without changes.
    if (!bot)
    {
        path.SetExcludeFlags(NAV_MAGMA | NAV_SLIME | NAV_GROUND_STEEP);
        path.SetNavTerrainCost(NAV_WATER, 5.0f);
    }

    // The node links have no bot. They keep the old rule, so that the saved graph does not change.
    path.SetKeepLimitedPath(bot && keepLimited);

    // Each step to a far target searches the full node pool, and all steps run in one tick. The bot walks the first
    // part of the route before the code searches the next part.
    constexpr uint32 LIMITED_MAX_STEPS = 2;
    uint32 limitedSteps = 0;

    // A chain can stay at one place until the last attempt: each step ends at the same point, but the height
    // correction of the path moves this point more than TargetPosRecalcDistance. Each step searches the full
    // node pool. Thus the chain stops after some steps in sequence that end near an earlier end.
    // The distance must be less than 5y, because the chain moves in steps of 5y underwater.
    constexpr float NO_GAIN_DISTANCE = 3.0f;
    constexpr uint32 NO_GAIN_MAX_STEPS = 3;
    std::vector<WorldPosition> stepEnds = {currentPos};
    uint32 noGainSteps = 0;

    // Limit the pathfinding attempts
    probe.stop = PathProbeStop::MaxSteps;
    for (uint32 i = 0; i < maxAttempt; i++)
    {
        // If not, BuildPolyPath recycles the old corridor, and the chain bends.
        path.Clear();

        subPath = getPathStepFrom(currentPos, path, pathUnit);
        ++probe.steps;
        probe.lastPathType = path.GetPathType();

        if (subPath.empty())
        {
            probe.stop = PathProbeStop::NoPath;
            break;
        }

        if (currentPos.distance(&subPath.back()) < sPlayerbotAIConfig.TargetPosRecalcDistance)
        {
            probe.stop = PathProbeStop::NoProgress;
            break;
        }

        fullPath.insert(fullPath.end(), std::next(subPath.begin(), 1), subPath.end());

        if (isPathTo(subPath))
        {
            probe.stop = PathProbeStop::Arrived;
            break;
        }

        currentPos = subPath.back();

        // The node links have no bot. They keep all attempts, so that the saved graph does not change.
        if (!bot)
            continue;

        bool const noGain = std::any_of(stepEnds.begin(), stepEnds.end(),
                                        [&currentPos](WorldPosition const& end)
                                        {
                                            return currentPos.GetExactDistSq(end) <
                                                   NO_GAIN_DISTANCE * NO_GAIN_DISTANCE;
                                        });
        noGainSteps = noGain ? noGainSteps + 1 : 0;
        if (noGainSteps >= NO_GAIN_MAX_STEPS)
        {
            probe.stop = PathProbeStop::NoGain;
            break;
        }

        // Only SetKeepLimitedPath lets a step with this type come here. The stop is MaxSteps, set above.
        if ((probe.lastPathType & PATHFIND_SHORT) && ++limitedSteps >= LIMITED_MAX_STEPS)
            break;

        stepEnds.push_back(currentPos);
    }

    return fullPath;
}

std::vector<WorldPosition> WorldPosition::getPathFromGroundHeights(WorldPosition startPos, Unit* bot, uint8 maxAttempt,
                                                                   WorldPosition& groundPos, bool keepLimited)
{
    // The height step between the probes: z, z + 8 and z - 8.
    constexpr float GROUND_PROBE_STEP = 8.0f;
    // A ground z nearer than this to a z that a probe used before gives the same path.
    constexpr float GROUND_PROBE_SAME_Z = 0.5f;

    if (!bot || !bot->IsInWorld() || bot->GetMapId() != GetMapId() || startPos.GetMapId() != GetMapId())
        return {};

    std::array<float, 4> tried = {GetPositionZ()};
    uint32 triedCount = 1;
    for (float const offset : {0.0f, GROUND_PROBE_STEP, -GROUND_PROBE_STEP})
    {
        float const groundZ = bot->GetMapHeight(GetPositionX(), GetPositionY(), GetPositionZ() + offset);
        if (groundZ <= INVALID_HEIGHT ||
            std::any_of(tried.begin(), tried.begin() + triedCount,
                        [groundZ](float z) { return std::fabs(z - groundZ) < GROUND_PROBE_SAME_Z; }))
            continue;

        tried[triedCount++] = groundZ;

        WorldPosition ground(GetMapId(), GetPositionX(), GetPositionY(), groundZ, GetOrientation());
        std::vector<WorldPosition> path = ground.getPathFromPath({startPos}, bot, maxAttempt, nullptr, keepLimited);
        if (path.size() > 1)
        {
            groundPos = ground;
            return path;
        }
    }

    return {};
}

char const* PathProbeStopName(PathProbeStop stop)
{
    switch (stop)
    {
        case PathProbeStop::Arrived:
            return "arrived";
        case PathProbeStop::NoPath:
            return "nopath";
        case PathProbeStop::NoProgress:
            return "noprogress";
        case PathProbeStop::NoGain:
            return "nogain";
        case PathProbeStop::MaxSteps:
            return "maxsteps";
        case PathProbeStop::NoUnit:
            return "nounit";
    }

    return "?";
}

bool WorldPosition::GetNavMeshOffset(Unit* unit, float& horizontal, float& vertical) const
{
    constexpr float SEARCH_HALF_WIDTH = 10.0f;
    constexpr float SEARCH_HALF_HEIGHT = 60.0f;

    horizontal = vertical = 0.0f;

    if (!unit || !unit->GetMap() || unit->GetMapId() != GetMapId())
        return false;

    dtNavMeshQuery const* query = unit->GetMap()->GetMapCollisionData().GetMMapData().GetNavMeshQuery();
    if (!query)
        return false;

    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_WATER);
    filter.setExcludeFlags(NAV_MAGMA | NAV_SLIME | NAV_GROUND_STEEP);

    float const point[3] = {GetPositionY(), GetPositionZ(), GetPositionX()};
    float const extents[3] = {SEARCH_HALF_WIDTH, SEARCH_HALF_HEIGHT, SEARCH_HALF_WIDTH};
    float closest[3] = {0.0f, 0.0f, 0.0f};
    dtPolyRef polyRef = 0;

    if (dtStatusFailed(query->findNearestPoly(point, extents, &filter, &polyRef, closest)) || !polyRef)
        return false;

    horizontal = std::hypot(closest[2] - GetPositionX(), closest[0] - GetPositionY());
    vertical = closest[1] - GetPositionZ();
    return true;
}

std::string WorldPosition::GetNavMeshOffsetText(Unit* unit) const
{
    float horizontal = 0.0f;
    float vertical = 0.0f;
    if (!GetNavMeshOffset(unit, horizontal, vertical))
        return "none";
    return Acore::StringFormat("{:.1f}/{:.1f}", horizontal, vertical);
}

bool WorldPosition::GetReachableRandomPointOnGround(Player* bot, float radius, bool randomRange)
{
    radius *= randomRange ? rand_norm() : 1.f;
    float angle = rand_norm() * static_cast<float>(2 * M_PI);
    setX(GetPositionX() + radius * cosf(angle));
    setY(GetPositionY() + radius * sinf(angle));

    float x = GetPositionX();
    float y = GetPositionY();
    float z = GetPositionZ();
    bool canReach = getMap(bot)->CanReachPositionAndGetValidCoords(bot, x, y, z);
    setX(x);
    setY(y);
    setZ(z);

    return canReach;
}

uint32 WorldPosition::getUnitsAggro(GuidVector& units, Player* bot)
{
    units.erase(std::remove_if(units.begin(), units.end(),
                               [this, bot](ObjectGuid guid)
                               {
                                   Creature* creature = ObjectAccessor::GetCreature(*bot, guid);
                                   if (!creature)
                                       return true;

                                   return sqDistance(WorldPosition(creature)) >
                                          creature->GetAttackDistance(bot) * creature->GetAttackDistance(bot);
                               }),
                units.end());

    return units.size();
}

void FindPointCreatureData::operator()(CreatureData const& creatureData)
{
    if (!entry || creatureData.id == entry)
        if ((!point || creatureData.mapid == point.GetMapId()) &&
            (!radius || point.sqDistance(WorldPosition(creatureData.mapid, creatureData.posX, creatureData.posY,
                                                       creatureData.posZ)) < radius * radius))
        {
            data.push_back(&creatureData);
        }
}

void FindPointGameObjectData::operator()(GameObjectData const& gameobjectData)
{
    if (!entry || gameobjectData.id == entry)
        if ((!point || gameobjectData.mapid == point.GetMapId()) &&
            (!radius || point.sqDistance(WorldPosition(gameobjectData.mapid, gameobjectData.posX, gameobjectData.posY,
                                                       gameobjectData.posZ)) < radius * radius))
        {
            data.push_back(&gameobjectData);
        }
}

std::vector<CreatureData const*> WorldPosition::getCreaturesNear(float radius, uint32 entry)
{
    FindPointCreatureData worker(*this, radius, entry);
    for (auto const& itr : sObjectMgr->GetAllCreatureData())
        worker(itr.second);

    return worker.GetResult();
}

std::vector<GameObjectData const*> WorldPosition::getGameObjectsNear(float radius, uint32 entry)
{
    FindPointGameObjectData worker(*this, radius, entry);
    for (auto const& itr : sObjectMgr->GetAllGOData())
        worker(itr.second);

    return worker.GetResult();
}

CreatureTemplate const* GuidPosition::GetCreatureTemplate()
{
    return IsCreature() ? sObjectMgr->GetCreatureTemplate(GetEntry()) : nullptr;
}

GameObjectTemplate const* GuidPosition::GetGameObjectTemplate()
{
    return IsGameObject() ? sObjectMgr->GetGameObjectTemplate(GetEntry()) : nullptr;
}

Map* GuidPosition::FindMapOf(Player const* bot) const
{
    Map* map = bot->FindMap();
    return map && map->GetId() == GetMapId() ? map : nullptr;
}

WorldObject* GuidPosition::GetWorldObject(Player const* bot)
{
    Map* map = FindMapOf(bot);
    if (!*this || !map)
        return nullptr;

    switch (GetHigh())
    {
        case HighGuid::Player:
            return GetPlayer(bot);
        case HighGuid::Transport:
        case HighGuid::Mo_Transport:
        case HighGuid::GameObject:
            return GetGameObject(bot);
        case HighGuid::Vehicle:
        case HighGuid::Unit:
            return GetCreature(bot);
        case HighGuid::Pet:
            return map->GetPet(*this);
        case HighGuid::DynamicObject:
            return map->GetDynamicObject(*this);
        case HighGuid::Corpse:
            return map->GetCorpse(*this);
        default:
            return nullptr;
    }

    return nullptr;
}

GameObject* GuidPosition::GetGameObject(Player const* bot)
{
    Map* map = FindMapOf(bot);
    if (!*this || !map)
        return nullptr;

    if (!loadedFromDB)
        return map->GetGameObject(*this);

    auto const bounds = map->GetGameObjectBySpawnIdStore().equal_range(GetCounter());
    return bounds.first != bounds.second ? bounds.first->second : nullptr;
}

Unit* GuidPosition::GetUnit(Player const* bot)
{
    Map* map = FindMapOf(bot);
    if (!*this || !map)
        return nullptr;

    if (IsPlayer())
        return GetPlayer(bot);

    if (IsPet())
        return map->GetPet(*this);

    return GetCreature(bot);
}

Creature* GuidPosition::GetCreature(Player const* bot)
{
    Map* map = FindMapOf(bot);
    if (!*this || !map)
        return nullptr;

    if (!loadedFromDB)
        return map->GetCreature(*this);

    auto const bounds = map->GetCreatureBySpawnIdStore().equal_range(GetCounter());
    return bounds.first != bounds.second ? bounds.first->second : nullptr;
}

Player* GuidPosition::GetPlayer(Player const* bot)
{
    return IsPlayer() ? ObjectAccessor::GetPlayer(bot->FindMap(), *this) : nullptr;
}

bool GuidPosition::HasNpcFlag(NPCFlags flag) { return IsCreature() && GetCreatureTemplate()->npcflag & flag; }

GuidPosition::GuidPosition(WorldObject* wo) : ObjectGuid(wo->GetGUID()), WorldPosition(wo), loadedFromDB(false) {}

GuidPosition::GuidPosition(CreatureData const& creData)
    : ObjectGuid(HighGuid::Unit, creData.id, creData.spawnId),
      WorldPosition(creData.mapid, creData.posX, creData.posY, creData.posZ, creData.orientation)
{
    loadedFromDB = true;
}

GuidPosition::GuidPosition(GameObjectData const& goData)
    : ObjectGuid(HighGuid::GameObject, goData.id, goData.spawnId),
      WorldPosition(goData.mapid, goData.posX, goData.posY, goData.posZ, goData.orientation)
{
    loadedFromDB = true;
}

TravelDestination::~TravelDestination()
{
    for (WorldPosition* point : points)
        delete point;

    points.clear();
}

std::vector<WorldPosition*> TravelDestination::getPoints(bool ignoreFull)
{
    if (ignoreFull)
        return points;

    uint32 max = maxVisitorsPerPoint;
    if (!max)
        return points;

    std::vector<WorldPosition*> retVec;
    std::copy_if(points.begin(), points.end(), std::back_inserter(retVec),
                 [max](WorldPosition* p) { return p->getVisitors() < max; });
    return retVec;
}

WorldPosition* TravelDestination::nearestPoint(WorldPosition* pos)
{
    return *std::min_element(points.begin(), points.end(),
                             [pos](WorldPosition* i, WorldPosition* j) { return i->distance(pos) < j->distance(pos); });
}

std::vector<WorldPosition*> TravelDestination::touchingPoints(WorldPosition* pos)
{
    std::vector<WorldPosition*> ret_points;
    for (auto& point : points)
    {
        float dist = pos->distance(point);
        if (!dist)
            continue;

        if (dist > radiusMax * 2)
            continue;

        ret_points.push_back(point);
    }

    return ret_points;
};

std::vector<WorldPosition*> TravelDestination::sortedPoints(WorldPosition* pos)
{
    std::vector<WorldPosition*> ret_points = points;
    std::sort(ret_points.begin(), ret_points.end(),
              [pos](WorldPosition* i, WorldPosition* j) { return i->distance(pos) < j->distance(pos); });
    return ret_points;
};

std::vector<WorldPosition*> TravelDestination::nextPoint(WorldPosition* pos, bool ignoreFull)
{
    return TravelMgr::instance().getNextPoint(pos, ignoreFull ? points : getPoints());
}

bool TravelDestination::isFull(bool ignoreFull)
{
    if (!ignoreFull && maxVisitors > 0 && visitors >= maxVisitors)
        return true;

    if (maxVisitorsPerPoint > 0)
        if (getPoints(ignoreFull).empty())
            return true;

    return false;
}

std::string const QuestTravelDestination::getTitle() { return ChatHelper::FormatQuest(questTemplate); }

bool QuestRelationTravelDestination::isActive(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    AiObjectContext* context = botAI->GetAiObjectContext();

    if (botAI && !botAI->HasStrategy("rpg quest", BOT_STATE_NON_COMBAT))
        return false;

    if (relation == 0)
    {
        if ((int32)questTemplate->GetQuestLevel() >= (int32)bot->GetLevel() + (int32)5)
            return false;

        // skip for now this quest
        if (getPoints().front()->GetMapId() != bot->GetMapId())
            return false;

        if (!bot->GetMap()->GetEntry()->IsWorldMap() || !bot->CanTakeQuest(questTemplate, false))
            return false;

        //uint32 dialogStatus = TravelMgr::instance().getDialogStatus(bot, entry, questTemplate); //not used, shadowed by the next declaration, line marked for removal.

        if (AI_VALUE(bool, "can fight equal"))
        {
            if (AI_VALUE(uint8, "free quest log slots") < 5)
                return false;

            //None has yellow exclamation mark.
            if (!AI_VALUE2(bool, "group or", "following party,near leader,can accept quest npc::" + std::to_string(entry)))
                if (!AI_VALUE2(bool, "group or", "following party,near leader,can accept quest low level npc::" + std::to_string(entry) + "need quest objective::" + std::to_string(questId))) //Noone can do this quest for a usefull reward.
                    return false;
        }
        else
        {
            if (!AI_VALUE2(bool, "group or", "following party,near leader,can accept quest low level npc::" + std::to_string(entry))) //Noone can pick up this quest for money.
                return false;

            if (AI_VALUE(uint8, "free quest log slots") < 10)
                return false;
        }

        // Do not try to pick up dungeon/elite quests in instances without a group.
        if ((questTemplate->GetType() == QUEST_TYPE_ELITE || questTemplate->GetType() == QUEST_TYPE_DUNGEON) &&
            !AI_VALUE(bool, "can fight boss"))
            return false;
    }
    else
    {
        if (!AI_VALUE2(bool, "group or", "following party,near leader,can turn in quest npc::" + std::to_string(entry)))
            return false;

        //Do not try to hand-in dungeon/elite quests in instances without a group.
        if ((questTemplate->GetType() == QUEST_TYPE_ELITE || questTemplate->GetType() == QUEST_TYPE_DUNGEON) && !AI_VALUE(bool, "can fight boss"))
        {
            WorldPosition pos(bot);
            if (!this->nearestPoint(&pos)->isOverworld())
                return false;
        }
    }

    return true;
}

std::string const QuestRelationTravelDestination::getTitle()
{
    std::ostringstream out;

    if (relation == 0)
        out << "questgiver";
    else
        out << "questtaker";

    out << " " << ChatHelper::FormatWorldEntry(entry);
    return out.str();
}

bool QuestObjectiveTravelDestination::isActive(Player* bot)
{
    if (questTemplate->GetQuestLevel() > bot->GetLevel() + 1)
        return false;

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    AiObjectContext* context = botAI->GetAiObjectContext();
    if (questTemplate->GetQuestLevel() + 5 > bot->GetLevel() && !AI_VALUE(bool, "can fight equal"))
        return false;

    // Check mob level
    if (getEntry() > 0)
    {
        CreatureTemplate const* cInfo = sObjectMgr->GetCreatureTemplate(getEntry());
        if (!cInfo)
            return false;

        if ((int)cInfo->maxlevel - (int)bot->GetLevel() > 4)
            return false;

        // Do not try to hand-in dungeon/elite quests in instances without a group.
        if (cInfo->rank > CREATURE_ELITE_NORMAL)
        {
            WorldPosition pos(bot);
            if (!this->nearestPoint(const_cast<WorldPosition*>(&pos))->isOverworld() &&
                !AI_VALUE(bool, "can fight boss"))
                return false;

            if (!AI_VALUE(bool, "can fight elite"))
                return false;
        }
    }

    if (questTemplate->GetType() == QUEST_TYPE_ELITE && !AI_VALUE(bool, "can fight elite"))
        return false;

    if (!TravelMgr::instance().getObjectiveStatus(bot, questTemplate, objective))
        return false;

    WorldPosition botPos(bot);

    if (getEntry() > 0 && !isOut(&botPos))
    {
        GuidVector targets = AI_VALUE(GuidVector, "possible targets");

        for (auto& target : targets)
            if (target.GetEntry() == uint32(getEntry()) && target.IsCreature() && botAI->GetCreature(target) &&
                botAI->GetCreature(target)->IsAlive())
                return true;

        return false;
    }

    return true;
}

std::string const QuestObjectiveTravelDestination::getTitle()
{
    std::ostringstream out;

    out << "objective " << objective;

    if (itemId)
        out << " loot " << ChatHelper::FormatItem(sObjectMgr->GetItemTemplate(itemId), 0, 0) << " from";
    else
        out << " to kill";

    out << " " << ChatHelper::FormatWorldEntry(entry);
    return out.str();
}

bool RpgTravelDestination::isActive(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    AiObjectContext* context = botAI->GetAiObjectContext();

    CreatureTemplate const* cInfo = GetCreatureTemplate();
    if (!cInfo)
        return false;

    bool isUsefull = false;

    if (cInfo->npcflag & UNIT_NPC_FLAG_VENDOR)
        if (AI_VALUE2_LAZY(bool, "group or", "should sell,can sell,following party,near leader"))
            isUsefull = true;

    if (cInfo->npcflag & UNIT_NPC_FLAG_REPAIR)
        if (AI_VALUE2_LAZY(bool, "group or", "should repair,can repair,following party,near leader"))
            isUsefull = true;

    if (!isUsefull)
        return false;

    // Once the target rpged with it is added to the ignore list. We can now move on.
    GuidSet& ignoreList = GET_PLAYERBOT_AI(bot)->GetAiObjectContext()->GetValue<GuidSet&>("ignore rpg target")->Get();

    for (ObjectGuid const guid : ignoreList)
    {
        if (guid.GetEntry() == uint32(getEntry()))
            return false;

    }

    // A faction that the DBC lacks. Ported from SquidBots (Zyth45/mod-playerbots c390ba5f), idea by yuanf225.
    FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);
    if (!factionEntry)
        return false;

    ReputationRank reaction = bot->GetReputationRank(factionEntry->faction);

    return reaction > REP_NEUTRAL;
}

CreatureTemplate const* RpgTravelDestination::GetCreatureTemplate() { return sObjectMgr->GetCreatureTemplate(entry); }

std::string const RpgTravelDestination::getTitle()
{
    std::ostringstream out;

    if (entry > 0)
        out << "rpg npc ";

    out << " " << ChatHelper::FormatWorldEntry(entry);

    return out.str();
}

bool ExploreTravelDestination::isActive(Player* bot)
{
    AreaTableEntry const* area = sAreaTableStore.LookupEntry(areaId);

    if (area->area_level && (uint32)area->area_level > bot->GetLevel() && bot->GetLevel() < DEFAULT_MAX_LEVEL)
        return false;

    if (area->exploreFlag == 0xffff)
        return false;

    // DarkChaos: through Player::HasExploredAreaBit, which knows the words past the update fields; reading
    // PLAYER_EXPLORED_ZONES_1 + offset for an AreaBit of 4096 or more read whatever player field came next
    return !bot->HasExploredAreaBit(area->exploreFlag);
}

// std::string const ExploreTravelDestination::getTitle()
//{
//     return points[0]->getAreaName();
// };

bool GrindTravelDestination::isActive(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    AiObjectContext* context = botAI->GetAiObjectContext();

    if (!AI_VALUE(bool, "should get money"))
        return false;

    if (AI_VALUE(bool, "should sell"))
        return false;

    CreatureTemplate const* cInfo = GetCreatureTemplate();

    int32 botLevel = bot->GetLevel();

    uint8 botPowerLevel = AI_VALUE(uint8, "durability");
    float levelMod = botPowerLevel / 500.0f;   //(0-0.2f)
    float levelBoost = botPowerLevel / 50.0f;  //(0-2.0f)

    int32 maxLevel = std::max(botLevel * (0.5f + levelMod), botLevel - 5.0f + levelBoost);

    if ((int32)cInfo->maxlevel > maxLevel)  //@lvl5 max = 3, @lvl60 max = 57
        return false;

    int32 minLevel = std::max(botLevel * (0.4f + levelMod), botLevel - 12.0f + levelBoost);

    if ((int32)cInfo->maxlevel < minLevel)  //@lvl5 min = 3, @lvl60 max = 50
        return false;

    if (!cInfo->mingold)
        return false;

    if (cInfo->rank > CREATURE_ELITE_NORMAL && !AI_VALUE(bool, "can fight elite"))
        return false;

    // A faction that the DBC lacks. Ported from SquidBots (Zyth45/mod-playerbots c390ba5f), idea by yuanf225.
    FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);
    if (!factionEntry)
        return false;

    ReputationRank reaction = bot->GetReputationRank(factionEntry->faction);

    return reaction < REP_NEUTRAL;
}

CreatureTemplate const* GrindTravelDestination::GetCreatureTemplate() { return sObjectMgr->GetCreatureTemplate(entry); }

std::string const GrindTravelDestination::getTitle()
{
    std::ostringstream out;

    out << "grind mob ";

    out << " " << ChatHelper::FormatWorldEntry(entry);

    return out.str();
}

bool BossTravelDestination::isActive(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    AiObjectContext* context = botAI->GetAiObjectContext();

    if (!AI_VALUE(bool, "can fight boss"))
        return false;

    CreatureTemplate const* cInfo = getCreatureTemplate();

    /*
    int32 botLevel = bot->GetLevel();

    uint8 botPowerLevel = AI_VALUE(uint8, "durability");
    float levelMod = botPowerLevel / 500.0f; //(0-0.2f)
    float levelBoost = botPowerLevel / 50.0f; //(0-2.0f)

    int32 maxLevel = botLevel + 3.0;

    if ((int32)cInfo->MaxLevel > maxLevel) //@lvl5 max = 3, @lvl60 max = 57
        return false;

    int32 minLevel = botLevel - 10;

    if ((int32)cInfo->MaxLevel < minLevel) //@lvl5 min = 3, @lvl60 max = 50
        return false;
    */

    if ((int32)cInfo->maxlevel > bot->GetLevel() + 3)
        return false;

    FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(cInfo->faction);
    ReputationRank reaction = Unit::GetFactionReactionTo(bot->GetFactionTemplateEntry(), factionEntry);

    if (reaction >= REP_NEUTRAL)
        return false;

    WorldPosition botPos(bot);
    if (!isOut(&botPos))
    {
        GuidVector targets = AI_VALUE(GuidVector, "possible targets");

        for (auto& target : targets)
            if (target.GetEntry() == uint32(getEntry()) && target.IsCreature() && botAI->GetCreature(target) &&
                botAI->GetCreature(target)->IsAlive())
                return true;

        return false;
    }

    if (!AI_VALUE2(bool, "has upgrade", getEntry()))
        return false;

    return true;
}

CreatureTemplate const* BossTravelDestination::getCreatureTemplate() { return sObjectMgr->GetCreatureTemplate(entry); }

std::string const BossTravelDestination::getTitle()
{
    std::ostringstream out;
    out << "boss mob ";
    out << " " << ChatHelper::FormatWorldEntry(entry);

    return out.str();
}

TravelTarget::~TravelTarget()
{
    if (!tDestination)
        return;

    releaseVisitors();
    // TravelMgr::instance().botTargets.erase(std::remove(TravelMgr::instance().botTargets.begin(), TravelMgr::instance().botTargets.end(), this),
    // TravelMgr::instance().botTargets.end());
}

void TravelTarget::setTarget(TravelDestination* tDestination1, WorldPosition* wPosition1, bool groupCopy1)
{
    releaseVisitors();

    wPosition = wPosition1;
    tDestination = tDestination1;
    groupCopy = groupCopy1;
    forced = false;
    radius = 0;

    addVisitors();

    setStatus(TRAVEL_STATUS_TRAVEL);
}

void TravelTarget::copyTarget(TravelTarget* target)
{
    setTarget(target->tDestination, target->wPosition);
    groupCopy = target->isGroupCopy();
    forced = target->forced;
    extendRetryCount = target->extendRetryCount;
}

void TravelTarget::addVisitors()
{
    if (!visitor)
    {
        wPosition->addVisitor();
        tDestination->addVisitor();
    }

    visitor = true;
}

void TravelTarget::releaseVisitors()
{
    if (visitor)
    {
        if (tDestination)
            tDestination->remVisitor();
        if (wPosition)
            wPosition->remVisitor();
    }

    visitor = false;
}

float TravelTarget::distance(Player* bot)
{
    WorldPosition pos(bot);
    return wPosition->distance(&pos);
}

WorldPosition* TravelTarget::getPosition() { return wPosition; }

TravelDestination* TravelTarget::getDestination() { return tDestination; }

void TravelTarget::setStatus(TravelStatus status)
{
    m_status = status;
    startTime = getMSTime();

    switch (m_status)
    {
        case TRAVEL_STATUS_NONE:
        case TRAVEL_STATUS_PREPARE:
        case TRAVEL_STATUS_EXPIRED:
            statusTime = 1;
            break;
        case TRAVEL_STATUS_TRAVEL:
            statusTime = getMaxTravelTime() * 2 + sPlayerbotAIConfig.MaxWaitForMove;
            break;
        case TRAVEL_STATUS_WORK:
            statusTime = tDestination->getExpireDelay();
            break;
        case TRAVEL_STATUS_COOLDOWN:
            statusTime = tDestination->getCooldownDelay();
        default:
            break;
    }
}

bool TravelTarget::isActive()
{
    if (m_status == TRAVEL_STATUS_NONE || m_status == TRAVEL_STATUS_EXPIRED || m_status == TRAVEL_STATUS_PREPARE)
        return false;

    if (forced && isTraveling())
        return true;

    if (statusTime > 0 && getMSTime() - startTime > statusTime)
    {
        setStatus(TRAVEL_STATUS_EXPIRED);
        return false;
    }

    if (m_status == TRAVEL_STATUS_COOLDOWN)
        return true;

    if (isTraveling())
        return true;

    if (isWorking())
        return true;

    if (!tDestination->isActive(bot))  // Target has become invalid. Stop.
    {
        setStatus(TRAVEL_STATUS_COOLDOWN);
        return true;
    }

    return true;
};

uint32 TravelTarget::getMaxTravelTime()
{
    return (IN_MILLISECONDS * distance(bot)) / bot->GetSpeed(MOVE_RUN);
}

bool TravelTarget::isTraveling()
{
    if (m_status != TRAVEL_STATUS_TRAVEL)
        return false;

    if (!tDestination->isActive(bot) && !forced)  // Target has become invalid. Stop.
    {
        setStatus(TRAVEL_STATUS_COOLDOWN);
        return false;
    }

    WorldPosition pos(bot);

    bool HasArrived = tDestination->isIn(&pos, radius);

    if (HasArrived)
    {
        setStatus(TRAVEL_STATUS_WORK);
        return false;
    }

    if (!botAI->HasStrategy("travel", BOT_STATE_NON_COMBAT))
    {
        setTarget(TravelMgr::instance().nullTravelDestination, TravelMgr::instance().nullWorldPosition, true);
        return false;
    }

    return true;
}

bool TravelTarget::isWorking()
{
    if (m_status != TRAVEL_STATUS_WORK)
        return false;

    if (!tDestination->isActive(bot))  // Target has become invalid. Stop.
    {
        setStatus(TRAVEL_STATUS_COOLDOWN);
        return false;
    }

    WorldPosition pos(bot);

    /*
    bool HasLeft = tDestination->isOut(&pos);

    if (HasLeft)
    {
        setStatus(TRAVEL_STATUS_TRAVEL);
        return false;
    }
    */

    if (!botAI->HasStrategy("travel", BOT_STATE_NON_COMBAT))
    {
        setTarget(TravelMgr::instance().nullTravelDestination, TravelMgr::instance().nullWorldPosition, true);
        return false;
    }

    return true;
}

bool TravelTarget::isPreparing()
{
    if (m_status != TRAVEL_STATUS_PREPARE)
        return false;

    return true;
}

TravelState TravelTarget::getTravelState()
{
    if (!tDestination || tDestination->getName() == "NullTravelDestination")
        return TRAVEL_STATE_IDLE;

    if (tDestination->getName() == "QuestRelationTravelDestination")
    {
        if (((QuestRelationTravelDestination*)tDestination)->getRelation() == 0)
        {
            if (isTraveling() || isPreparing())
                return TRAVEL_STATE_TRAVEL_PICK_UP_QUEST;

            if (isWorking())
                return TRAVEL_STATE_WORK_PICK_UP_QUEST;
        }
        else
        {
            if (isTraveling() || isPreparing())
                return TRAVEL_STATE_TRAVEL_HAND_IN_QUEST;

            if (isWorking())
                return TRAVEL_STATE_WORK_HAND_IN_QUEST;
        }
    }
    else if (tDestination->getName() == "QuestObjectiveTravelDestination")
    {
        if (isTraveling() || isPreparing())
            return TRAVEL_STATE_TRAVEL_DO_QUEST;

        if (isWorking())
            return TRAVEL_STATE_WORK_DO_QUEST;
    }
    else if (tDestination->getName() == "RpgTravelDestination")
    {
        return TRAVEL_STATE_TRAVEL_RPG;
    }
    else if (tDestination->getName() == "ExploreTravelDestination")
    {
        return TRAVEL_STATE_TRAVEL_EXPLORE;
    }

    return TRAVEL_STATE_IDLE;
}

void TravelMgr::Clear()
{
    std::shared_lock<std::shared_mutex> lock(*HashMapHolder<Player>::GetLock());
    HashMapHolder<Player>::MapType const& m = ObjectAccessor::GetPlayers();
    for (HashMapHolder<Player>::MapType::const_iterator itr = m.begin(); itr != m.end(); ++itr)
        TravelMgr::setNullTravelTarget(itr->second);

    for (auto& quest : quests)
    {
        for (auto& dest : quest.second->questGivers)
        {
            delete dest;
        }

        for (auto& dest : quest.second->questTakers)
        {
            delete dest;
        }

        for (auto& dest : quest.second->questObjectives)
        {
            delete dest;
        }
    }

    questGivers.clear();
    quests.clear();
}

uint32 TravelMgr::getDialogStatus(Player* pPlayer, int32 questgiver, Quest const* pQuest)
{
    uint32 dialogStatus = DIALOG_STATUS_NONE;

    QuestRelationBounds rbounds;   // QuestRelations (quest giver)
    QuestRelationBounds irbounds;  // InvolvedRelations (quest finisher)

    uint32 questId = pQuest->GetQuestId();

    if (questgiver > 0)
    {
        rbounds = sObjectMgr->GetCreatureQuestRelationBounds(questgiver);
        irbounds = sObjectMgr->GetCreatureQuestInvolvedRelationBounds(questgiver);
    }
    else
    {
        rbounds = sObjectMgr->GetGOQuestRelationBounds(questgiver * -1);
        irbounds = sObjectMgr->GetGOQuestInvolvedRelationBounds(questgiver * -1);
    }

    // Check the marks for the quest finisher.
    for (QuestRelations::const_iterator itr = irbounds.first; itr != irbounds.second; ++itr)
    {
        if (itr->second != questId)
            continue;

        uint32 dialogStatusNew = DIALOG_STATUS_NONE;

        if (!pQuest)
        {
            continue;
        }

        QuestStatus status = pPlayer->GetQuestStatus(questId);

        if ((status == QUEST_STATUS_COMPLETE && !pPlayer->GetQuestRewardStatus(questId)) ||
            (pQuest->IsAutoComplete() && pPlayer->CanTakeQuest(pQuest, false)))
        {
            if (pQuest->IsAutoComplete() && pQuest->IsRepeatable())
            {
                dialogStatusNew = DIALOG_STATUS_REWARD_REP;
            }
            else
            {
                dialogStatusNew = DIALOG_STATUS_REWARD2;
            }
        }
        else if (status == QUEST_STATUS_INCOMPLETE)
        {
            dialogStatusNew = DIALOG_STATUS_INCOMPLETE;
        }

        if (dialogStatusNew > dialogStatus)
        {
            dialogStatus = dialogStatusNew;
        }
    }

    // Check the marks for the quest giver.
    for (QuestRelations::const_iterator itr = rbounds.first; itr != rbounds.second; ++itr)
    {
        if (itr->second != questId)
            continue;

        uint32 dialogStatusNew = DIALOG_STATUS_NONE;

        if (!pQuest)
        {
            continue;
        }

        QuestStatus status = pPlayer->GetQuestStatus(questId);

        if (status == QUEST_STATUS_NONE)  // Other code or the involved-relations check above sets the mark
                                          // for all other cases.
        {
            if (pPlayer->CanSeeStartQuest(pQuest))
            {
                if (pPlayer->SatisfyQuestLevel(pQuest, false))
                {
                    int32 lowLevelDiff = sWorld->getIntConfig(CONFIG_QUEST_LOW_LEVEL_HIDE_DIFF);
                    if (pQuest->IsAutoComplete() || (pQuest->IsRepeatable() && pPlayer->IsQuestRewarded(questId)))
                    {
                        dialogStatusNew = DIALOG_STATUS_REWARD_REP;
                    }
                    else if (lowLevelDiff < 0 ||
                             pPlayer->GetLevel() <= pPlayer->GetQuestLevel(pQuest) + uint32(lowLevelDiff))
                    {
                        dialogStatusNew = DIALOG_STATUS_AVAILABLE;
                    }
                    else
                    {
                        dialogStatusNew = DIALOG_STATUS_LOW_LEVEL_AVAILABLE;
                    }
                }
                else
                {
                    dialogStatusNew = DIALOG_STATUS_UNAVAILABLE;
                }
            }
        }

        if (dialogStatusNew > dialogStatus)
        {
            dialogStatus = dialogStatusNew;
        }
    }

    return dialogStatus;
}

// Selects a random WorldPosition from a list. Use a distance weighted distribution.
std::vector<WorldPosition*> TravelMgr::getNextPoint(WorldPosition* center, std::vector<WorldPosition*> points,
                                                    uint32 /*amount*/)
{
    std::vector<WorldPosition*> retVec;

    if (points.size() < 2)
    {
        if (points.size() == 1)
            retVec.push_back(points[0]);

        return retVec;
    }

    retVec = points;

    std::vector<uint32> weights;

    // List of weights based on distance (Gausian curve that starts at 100 and lower to 1 at 1000 distance)
    // std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [center](WorldPosition point) { return
    // 1 + 1000 * exp(-1 * pow(point.distance(center) / 400.0, 2)); });

    // List of weights based on distance (Twice the distance = half the weight). Caps out at 200.0000 range.
    std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights),
                   [center](WorldPosition* point)
                   { return static_cast<uint32>(200000.f / (1.f + point->distance(center))); });

    Acore::Containers::RandomShuffle(retVec);

    std::vector<float> dists;

    // Total sum of all those weights.
    /*
    uint32 sum = std::accumulate(weights.begin(), weights.end(), 0);

    //Pick a random point based on weights.
    for (uint32 nr = 0; nr < amount; nr++)
    {
        //Pick a random number in that range.
        uint32 rnd = urand(0, sum);

        for (unsigned i = 0; i < points.size(); ++i)
            if (rnd < weights[i] && (retVec.empty() || std::find(retVec.begin(), retVec.end(), points[i]) ==
    retVec.end()))
            {
                retVec.push_back(points[i]);
                break;
            }
            else
                rnd -= weights[i];
    }*/

    return retVec;
}

std::vector<WorldPosition> TravelMgr::getNextPoint(WorldPosition center, std::vector<WorldPosition> points,
                                                   uint32 amount)
{
    std::vector<WorldPosition> retVec;

    if (points.size() == 1)
    {
        retVec.push_back(points[0]);
        return retVec;
    }

    // List of weights based on distance (Gausian curve that starts at 100 and lower to 1 at 1000 distance)
    std::vector<uint32> weights;

    std::transform(points.begin(), points.end(), std::back_inserter(weights),
                   [center](WorldPosition point)
                   { return 1 + 1000 * static_cast<uint32>(exp(-1.f * pow(point.distance(center) / 400.f, 2.f))); });

    // Total sum of all those weights.
    uint32 sum = std::accumulate(weights.begin(), weights.end(), 0);

    // Pick a random number in that range.
    uint32 rnd = urand(0, sum);

    // Pick a random point based on weights.
    for (uint32 nr = 0; nr < amount; nr++)
    {
        for (unsigned i = 0; i < points.size(); ++i)
            if (rnd < weights[i] &&
                (retVec.empty() || std::find(retVec.begin(), retVec.end(), points[i]) == retVec.end()))
            {
                retVec.push_back(points[i]);
                break;
            }
            else
                rnd -= weights[i];
    }

    // Peiru: Crash failsafe - if the retVec is still empty but points exist, return first point
    if (retVec.empty() && points.size() > 0)
        retVec.push_back(points[0]);

    if (!retVec.empty())
        return retVec;

    assert(!"No valid point found.");

    return retVec;
}

QuestStatusData* TravelMgr::getQuestStatus(Player* bot, uint32 questId) { return &bot->getQuestStatusMap()[questId]; }

bool TravelMgr::getObjectiveStatus(Player* bot, Quest const* pQuest, uint32 objective)
{
    uint32 questId = pQuest->GetQuestId();
    if (!bot->IsActiveQuest(questId))
        return false;

    if (bot->GetQuestStatus(questId) != QUEST_STATUS_INCOMPLETE)
        return false;

    QuestStatusData* questStatus = TravelMgr::instance().getQuestStatus(bot, questId);

    uint32 reqCount = pQuest->RequiredItemCount[objective];
    uint32 hasCount = questStatus->ItemCount[objective];

    if (reqCount && hasCount < reqCount)
        return true;

    reqCount = pQuest->RequiredNpcOrGoCount[objective];
    hasCount = questStatus->CreatureOrGOCount[objective];

    if (reqCount && hasCount < reqCount)
        return true;

    return false;
}

std::vector<TravelDestination*> TravelMgr::getQuestTravelDestinations(Player* bot, int32 questId, bool ignoreFull,
                                                                      bool ignoreInactive, float maxDistance,
                                                                      bool ignoreObjectives)
{
    WorldPosition botLocation(bot);

    std::vector<TravelDestination*> retTravelLocations;

    if (!questId)
    {
        for (auto& dest : questGivers)
        {
            if (!ignoreInactive && !dest->isActive(bot))
                continue;

            if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                continue;

            retTravelLocations.push_back(dest);
        }
        for (auto& quest : quests)
        {
            for (auto& dest : quest.second->questTakers)
            {
                if (!ignoreInactive && !dest->isActive(bot))
                    continue;

                if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                    continue;

                retTravelLocations.push_back(dest);
            }

            if (!ignoreObjectives)
                for (auto& dest : quest.second->questObjectives)
                {
                    if (!ignoreInactive && !dest->isActive(bot))
                        continue;

                    if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                        continue;

                    retTravelLocations.push_back(dest);
                }
        }
    }
    else if (questId == -1)
    {
        for (auto& dest : questGivers)
        {
            if (!ignoreInactive && !dest->isActive(bot))
                continue;

            if (dest->isFull(ignoreFull))
                continue;

            if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                continue;

            retTravelLocations.push_back(dest);
        }
    }
    else
    {
        auto i = quests.find(questId);

        if (i != quests.end())
        {
            for (auto& dest : i->second->questTakers)
            {
                if (!ignoreInactive && !dest->isActive(bot))
                    continue;

                if (dest->isFull(ignoreFull))
                    continue;

                if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                    continue;

                retTravelLocations.push_back(dest);
            }

            if (!ignoreObjectives)
                for (auto& dest : i->second->questObjectives)
                {
                    if (!ignoreInactive && !dest->isActive(bot))
                        continue;

                    if (dest->isFull(ignoreFull))
                        continue;

                    if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
                        continue;

                    retTravelLocations.push_back(dest);
                }
        }
    }

    return retTravelLocations;
}

std::vector<TravelDestination*> TravelMgr::getRpgTravelDestinations(Player* bot, bool ignoreFull, bool ignoreInactive,
                                                                    float maxDistance)
{
    WorldPosition botLocation(bot);

    std::vector<TravelDestination*> retTravelLocations;

    for (auto& dest : rpgNpcs)
    {
        if (!ignoreInactive && !dest->isActive(bot))
            continue;

        if (dest->isFull(ignoreFull))
            continue;

        if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
            continue;

        retTravelLocations.push_back(dest);
    }

    return retTravelLocations;
}

std::vector<TravelDestination*> TravelMgr::getExploreTravelDestinations(Player* bot, bool ignoreFull,
                                                                        bool ignoreInactive)
{
    WorldPosition botLocation(bot);

    std::vector<TravelDestination*> retTravelLocations;

    for (auto& dest : exploreLocs)
    {
        if (!ignoreInactive && !dest.second->isActive(bot))
            continue;

        if (dest.second->isFull(ignoreFull))
            continue;

        retTravelLocations.push_back(dest.second);
    }

    return retTravelLocations;
}

std::vector<TravelDestination*> TravelMgr::getGrindTravelDestinations(Player* bot, bool ignoreFull, bool ignoreInactive,
                                                                      float maxDistance)
{
    WorldPosition botLocation(bot);

    std::vector<TravelDestination*> retTravelLocations;

    for (auto& dest : grindMobs)
    {
        if (!ignoreInactive && !dest->isActive(bot))
            continue;

        if (dest->isFull(ignoreFull))
            continue;

        if (maxDistance > 0 && dest->distanceTo(&botLocation) > maxDistance)
            continue;

        retTravelLocations.push_back(dest);
    }

    return retTravelLocations;
}

void TravelMgr::setNullTravelTarget(Player* player)
{
    if (!player)
        return;

    PlayerbotAI* playerBotAI = GET_PLAYERBOT_AI(player);
    if (!playerBotAI)
        return;

    TravelTarget* target = playerBotAI->GetAiObjectContext()->GetValue<TravelTarget*>("travel target")->Get();

    if (target)
        target->setTarget(TravelMgr::instance().nullTravelDestination, TravelMgr::instance().nullWorldPosition, true);
}

void TravelMgr::addMapTransfer(WorldPosition start, WorldPosition end, float portalDistance, bool makeShortcuts)
{
    uint32 sMap = start.GetMapId();
    uint32 eMap = end.GetMapId();

    if (sMap == eMap)
        return;

    // Calculate shortcuts.
    std::vector<std::tuple<WorldPosition, WorldPosition, float>> shortcuts;
    if (makeShortcuts)
    {
        for (auto& mapTransfers : mapTransfersMap)
        {
            uint32 sMapt = mapTransfers.first.first;
            uint32 eMapt = mapTransfers.first.second;

            for (auto& mapTransfer : mapTransfers.second)
            {
                if (eMapt == sMap && sMapt != eMap)  // [S1 >MT> E1 -> S2] >THIS> E2
                {
                    float newDistToEnd = mapTransDistance(*mapTransfer.getPointFrom(), start) + portalDistance;
                    if (mapTransDistance(*mapTransfer.getPointFrom(), end) > newDistToEnd)
                        shortcuts.emplace_back(*mapTransfer.getPointFrom(), end, newDistToEnd);
                }

                if (sMapt == eMap && eMapt != sMap)  // S1 >THIS> [E1 -> S2 >MT> E2]
                {
                    float newDistToEnd = portalDistance + mapTransDistance(end, *mapTransfer.getPointTo());
                    if (mapTransDistance(start, *mapTransfer.getPointTo()) > newDistToEnd)
                        shortcuts.emplace_back(start, *mapTransfer.getPointTo(), newDistToEnd);
                }
            }
        }
    }

    for (auto const& [from, to, dist] : shortcuts)
        addMapTransfer(from, to, dist, false);

    // Add actual transfer.
    auto mapTransfers = mapTransfersMap.find(std::make_pair(start.GetMapId(), end.GetMapId()));

    if (mapTransfers == mapTransfersMap.end())
        mapTransfersMap.insert({{sMap, eMap}, {mapTransfer(start, end, portalDistance)}});
    else
        mapTransfers->second.push_back(mapTransfer(start, end, portalDistance));
};

void TravelMgr::loadMapTransfers()
{
    mapTransfersMap.clear();

    for (auto& node : TravelNodeMap::instance().getNodes())
    {
        for (auto& link : *node->getLinks())
        {
            addMapTransfer(*node->getPosition(), *link.first->getPosition(), link.second->getDistance(), false);
        }
    }
}

float TravelMgr::mapTransDistance(WorldPosition start, WorldPosition end)
{
    uint32 sMap = start.GetMapId();
    uint32 eMap = end.GetMapId();

    if (sMap == eMap)
        return start.distance(end);

    float minDist = CROSS_MAP_DISTANCE;

    auto mapTransfers = mapTransfersMap.find({sMap, eMap});
    if (mapTransfers == mapTransfersMap.end())
        return minDist;

    for (auto& mapTrans : mapTransfers->second)
    {
        float dist = mapTrans.distance(start, end);

        if (dist < minDist)
            minDist = dist;
    }

    return minDist;
}

float TravelMgr::fastMapTransDistance(WorldPosition start, WorldPosition end)
{
    uint32 sMap = start.GetMapId();
    uint32 eMap = end.GetMapId();

    if (sMap == eMap)
        return start.fDist(end);

    float minDist = CROSS_MAP_DISTANCE;

    auto mapTransfers = mapTransfersMap.find({sMap, eMap});

    if (mapTransfers == mapTransfersMap.end())
        return minDist;

    for (auto& mapTrans : mapTransfers->second)
    {
        float dist = mapTrans.fDist(start, end);

        if (dist < minDist)
            minDist = dist;
    }

    return minDist;
}

QuestTravelDestination::QuestTravelDestination(uint32 questId1, float radiusMin1, float radiusMax1)
    : TravelDestination(radiusMin1, radiusMax1)
{
    questId = questId1;
    questTemplate = sObjectMgr->GetQuestTemplate(questId);
}

bool QuestTravelDestination::isActive(Player* bot) { return bot->IsActiveQuest(questId); }

bool QuestObjectiveTravelDestination::isCreature() { return GetQuestTemplate()->RequiredNpcOrGo[objective] > 0; }

uint32 QuestObjectiveTravelDestination::ReqCreature()
{
    return isCreature() ? GetQuestTemplate()->RequiredNpcOrGo[objective] : 0;
}

uint32 QuestObjectiveTravelDestination::ReqGOId()
{
    return !isCreature() ? abs(GetQuestTemplate()->RequiredNpcOrGo[objective]) : 0;
}

uint32 QuestObjectiveTravelDestination::ReqCount() { return GetQuestTemplate()->RequiredNpcOrGoCount[objective]; }

void TravelMgr::printGrid(uint32 mapId, int x, int y, std::string const type)
{
    std::string const fileName = "unload_grid.csv";

    if (sPlayerbotAIConfig.HasLog(fileName))
    {
        WorldPosition p = WorldPosition(mapId, 0, 0, 0, 0);

        std::ostringstream out;
        out << sPlayerbotAIConfig.GetTimestampStr();
        out << "+00, " << 0 << 0 << x << "," << y << ", " << type << ",";
        p.printWKT(p.fromGridCoord(GridCoord(x, y)), out, 1, true);
        sPlayerbotAIConfig.Log(fileName, out.str().c_str());
    }
}

void TravelMgr::printObj(WorldObject* obj, std::string const type)
{
    std::string fileName = "unload_grid.csv";

    if (sPlayerbotAIConfig.HasLog(fileName))
    {
        WorldPosition p = WorldPosition(obj);

        Cell cell(obj->GetPositionX(), obj->GetPositionY());

        std::vector<WorldPosition> vcell, vgrid;
        vcell = p.fromCellCoord(p.getCellCoord());
        vgrid = p.gridFromCellCoord(p.getCellCoord());

        {
            std::ostringstream out;
            out << sPlayerbotAIConfig.GetTimestampStr();
            out << "+00, " << obj->GetGUID().GetEntry() << "," << obj->GetGUID().GetCounter() << "," << cell.GridX()
                << "," << cell.GridY() << ", " << type << ",";

            p.printWKT(vcell, out, 1, true);
            sPlayerbotAIConfig.Log(fileName, out.str().c_str());
        }

        {
            std::ostringstream out;
            out << sPlayerbotAIConfig.GetTimestampStr();
            out << "+00, " << obj->GetGUID().GetEntry() << "," << obj->GetGUID().GetCounter() << "," << cell.GridX()
                << "," << cell.GridY() << ", " << type << ",";

            p.printWKT(vgrid, out, 1, true);
            sPlayerbotAIConfig.Log(fileName, out.str().c_str());
        }
    }

    fileName = "unload_obj.csv";

    if (sPlayerbotAIConfig.HasLog(fileName))
    {
        WorldPosition p = WorldPosition(obj);

        Cell cell(obj->GetPositionX(), obj->GetPositionY());
        {
            std::ostringstream out;
            out << sPlayerbotAIConfig.GetTimestampStr();
            out << "+00, " << obj->GetGUID().GetEntry() << "," << obj->GetGUID().GetCounter() << "," << cell.GridX()
                << "," << cell.GridY() << ", " << type << ",";

            p.printWKT({p}, out, 0);
            sPlayerbotAIConfig.Log(fileName, out.str().c_str());
        }
    }
}

void TravelMgr::Init()
{
    if (sPlayerbotAIConfig.Enabled)
    {
        if (!destinationCachesReady)
        {
            PrepareZone2LevelBracket();
            PrepareDestinationCache();
            // Startup, world thread: the credits talking gives come first, the spawn index counts their creatures.
            DCQuestTalk::Init();
            // Startup, world thread: loads the item sources from the world DB, then builds the index the
            // quest-giver index below and the bots' quest choice read.
            DCQuestSpawnIndex::Init();
            DCWorldQuests::Init();

            if (sPlayerbotAIConfig.ProbTeleToQuestGivers > 0.0f)
                PrepareQuestGiverTeleportIndex();
            else
                questGiverTeleportIndex.clear();

            destinationCachesReady = true;
        }
    }
    sTravelNodeMap.Init();
}

TravelMgr::FlightMasterInfo const* TravelMgr::GetNearestFlightMasterInfo(Player* bot) const
{
    auto const& flightMasterCache =
        (bot->GetTeamId() == TEAM_ALLIANCE) ? allianceFlightMasterCache : hordeFlightMasterCache;

    FlightMasterInfo const* nearest = nullptr;
    float nearestDistance = std::numeric_limits<float>::max();

    for (auto const& [dbGuid, info] : flightMasterCache)
    {
        if (info.pos.GetMapId() != bot->GetMapId())
            continue;

        // An area phase aura can move the bot out of the flight master's phase (The Shadow Vault puts
        // anyone short of its quest line into phase 2, its flight master is phase 1). The bot would walk
        // to a flight master it cannot see, fail to find it and pick the same one again.
        if (!(info.phaseMask & bot->GetPhaseMask()))
            continue;

        float distance = bot->GetExactDist2dSq(info.pos);
        if (distance < nearestDistance)
        {
            nearestDistance = distance;
            nearest = &info;
        }
    }

    return nearest;
}

std::vector<uint32> TravelMgr::GetFlightNodesInZone(uint32 zoneId, TeamId team, uint32 excludeNode) const
{
    auto const& cache = (team == TEAM_ALLIANCE) ? allianceFlightMasterCache : hordeFlightMasterCache;
    std::unordered_set<uint32> seen;
    std::vector<uint32> result;
    for (auto const& [entry, info] : cache)
    {
        if (info.zoneId != zoneId || info.taxiNodeId == 0 || info.taxiNodeId == excludeNode)
            continue;
        if (seen.insert(info.taxiNodeId).second)
            result.push_back(info.taxiNodeId);
    }
    return result;
}

std::vector<std::vector<uint32>> TravelMgr::GetOptimalFlightDestinations(Player* bot)
{
    std::vector<std::vector<uint32>> validDestinations;

    FlightMasterInfo const* nearestFlightMaster = GetNearestFlightMasterInfo(bot);
    if (!nearestFlightMaster)
        return validDestinations;

    uint32 fromNode = nearestFlightMaster->taxiNodeId;
    if (!fromNode)
        return validDestinations;

    TaxiNodesEntry const* startNode = sTaxiNodesStore.LookupEntry(fromNode);
    if (!startNode)
        return validDestinations;

    uint32 botLevel = bot->GetLevel();
    // A bot above every zone bracket flies to the top-bracket zones rather than finding no zone at all.
    uint32 const bracketLevel = maxBracketLevel ? std::min(botLevel, maxBracketLevel) : botLevel;

    // Bots already in a capital shouldn't have another capital picked as a
    // flight destination — that just shuffles them between cities.
    bool botInCapital = false;
    if (AreaTableEntry const* area = sAreaTableStore.LookupEntry(bot->GetZoneId()))
        botInCapital = (area->flags & AREA_FLAG_CAPITAL) != 0;

    std::vector<uint32> candidateZones;
    if (botLevel >= 10 && !botInCapital &&
        urand(0, 100) < sPlayerbotAIConfig.ProbTeleToBankers * 100)
    {
        TeamId botTeam = bot->GetTeamId();
        for (Capital const& capital : capitals)
        {
            if (capital.team != TEAM_NEUTRAL && capital.team != botTeam)
                continue;
            candidateZones.push_back(capital.zoneId);
        }
    }
    if (candidateZones.empty())
    {
        for (auto const& [zoneId, bracket] : zone2LevelBracket)
        {
            if (!bracket.InsideBracket(bracketLevel))
                continue;
            if (GetFlightNodesInZone(zoneId, bot->GetTeamId(), fromNode).empty())
                continue;
            candidateZones.push_back(zoneId);
        }
    }

    if (candidateZones.empty())
        return validDestinations;

    while (!candidateZones.empty())
    {
        uint32 zoneIndex = urand(0, candidateZones.size() - 1);
        uint32 pickedZone = candidateZones[zoneIndex];

        std::vector<uint32> usableNodes = GetFlightNodesInZone(pickedZone, bot->GetTeamId(), fromNode);

        if (!usableNodes.empty())
        {
            uint32 pickedNode = usableNodes[urand(0, usableNodes.size() - 1)];
            std::vector<uint32> path = sTravelNodeMap.FindTaxiPath(fromNode, pickedNode);
            if (!path.empty())
            {
                validDestinations.push_back(std::move(path));
                return validDestinations;
            }
        }

        candidateZones.erase(candidateZones.begin() + zoneIndex);
    }

    return validDestinations;
}

const std::vector<WorldLocation> TravelMgr::GetTeleportLocations(Player* bot)
{
    return GetTeleportLocations(bot, bot->GetLevel());
}

const std::vector<WorldLocation> TravelMgr::GetTeleportLocations(Player* bot, uint32 level)
{
    // DarkChaos: not an exact find. The caches stop at the highest zone bracket (80) while bots level far past it;
    // GetLevelCacheEntry reads the highest filled entry at or below the level, and never inserts (map threads).
    uint8 const cacheLevel = static_cast<uint8>(std::min<uint32>(level, 255));
    if (sPlayerbotAIConfig.EnableNewRpgStrategy)
        return GetLevelCacheEntry(
            bot->GetTeamId() == TEAM_ALLIANCE ? allianceHubsPerLevelCache : hordeHubsPerLevelCache, cacheLevel);

    // Every grind spot, whatever its phase: the bot's phase there is only known once it has arrived.
    std::vector<GrindSpot> const& spots = GetLevelCacheEntry(locsPerLevelCache, cacheLevel);
    std::vector<WorldLocation> locs;
    locs.reserve(spots.size());
    for (GrindSpot const& spot : spots)
        locs.push_back(spot.loc);

    return locs;
}

const std::vector<WorldLocation> TravelMgr::GetTravelHubs(Player* bot)
{
    uint8 const level = bot->GetLevel();
    return bot->GetTeamId() == TEAM_ALLIANCE ? GetLevelCacheEntry(allianceHubsPerLevelCache, level)
                                             : GetLevelCacheEntry(hordeHubsPerLevelCache, level);
}

std::vector<WorldLocation> TravelMgr::GetCityLocations(Player* bot)
{
    uint32 level = bot->GetLevel();
    TeamId botTeamId = bot->GetTeamId();

    // Exact level: above the stock cap a level without bankers of the bot's zone level means no bank at all.
    std::vector<NpcLocation> const& levelBankers =
        FindLevelCacheEntry(bankerLocsPerLevelCache, static_cast<uint8>(level));

    std::vector<WorldLocation> fallbackLocations;
    for (auto const& bLoc : levelBankers)
        if (botTeamId == TEAM_ALLIANCE ? bLoc.forAlliance : bLoc.forHorde)
            fallbackLocations.push_back(bLoc.loc);

    if (!sPlayerbotAIConfig.EnableWeightTeleToCityBankers)
        return fallbackLocations;

    std::unordered_set<uint32> validBankerCities;
    for (auto const& loc : levelBankers)
    {
        Capital const* capital = FindCapitalByBanker(loc.entry);
        if (!capital)
            continue;

        TeamId cityTeamId = capital->team;

        if (cityTeamId == botTeamId ||
            (cityTeamId == TEAM_NEUTRAL)
           )
            validBankerCities.insert(capital->zoneId);
    }
    // Fallback if no valid cities
    if (validBankerCities.empty())
        return fallbackLocations;

    // Apply weights to valid cities
    std::vector<uint32> weightedCities;
    for (uint32 zoneId : validBankerCities)
    {
        int weight = GetCityWeight(zoneId);
        if (weight <= 0)
            continue;

        for (int i = 0; i < weight; ++i)
            weightedCities.push_back(zoneId);
    }

    // Fallback if no valid cities
    if (weightedCities.empty())
        return fallbackLocations;

    // Pick a weighted city randomly, then a random banker in that city
    uint32 selectedCity = weightedCities[urand(0, weightedCities.size() - 1)];
    Capital const* selectedCapital = FindCapitalByZone(selectedCity);
    if (!selectedCapital)
        return fallbackLocations;
    auto const& bankers = selectedCapital->bankers;
    uint32 selectedBankerEntry = bankers[urand(0, bankers.size() - 1)];
    auto locIt = bankerEntryToLocation.find(selectedBankerEntry);
    if (locIt != bankerEntryToLocation.end())
        return { locIt->second };
    // Fallback if something went wrong
    return fallbackLocations;
}

std::vector<WorldLocation> TravelMgr::GetValidQuestGiverLocations(Player* bot)
{
    std::vector<WorldLocation> out;

    uint32 level = std::min<uint32>(bot->GetLevel(), sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL));
    auto levelIt = questGiverTeleportIndex.find(level);
    if (levelIt == questGiverTeleportIndex.end())
        return out;

    auto teamIt = levelIt->second.find(bot->GetTeamId());
    if (teamIt == levelIt->second.end())
        return out;

    int32 botLevel = (int32)bot->GetLevel();
    uint32 raceMask = bot->getRaceMask();
    uint32 classMask = bot->getClassMask();
    int32 lowLevelDiff = sWorld->getIntConfig(CONFIG_QUEST_LOW_LEVEL_HIDE_DIFF);

    for (auto const& cand : teamIt->second)
    {
        int32 effQuestLevel = (cand.questLevel > 0) ? cand.questLevel : (int32)botLevel;
        if (botLevel + QUEST_MAX_LEVELS_ABOVE_BOT < effQuestLevel)
            continue;
        // A negative hide-diff disables the low-level filter (core convention).
        if (lowLevelDiff >= 0 && botLevel > effQuestLevel + lowLevelDiff)
            continue;
        if (cand.allowableRaces && !(cand.allowableRaces & raceMask))
            continue;
        if (cand.requiredClasses && !(cand.requiredClasses & classMask))
            continue;

        auto const* quest = sObjectMgr->GetQuestTemplate(cand.questId);
        if (!quest)
            continue;
        if (bot->GetQuestStatus(cand.questId) != QUEST_STATUS_NONE)
            continue;
        if (!bot->CanTakeQuest(quest, false) || !bot->CanAddQuest(quest, false))
            continue;

        // The team bucket only guarantees the right side: neutral and friendly spawns are both
        // valid, hostile ones are skipped.
        CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(cand.giverEntry);
        if (creatureTemplate)
        {
            FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(creatureTemplate->faction);
            if (factionEntry &&
                Unit::GetFactionReactionTo(bot->GetFactionTemplateEntry(), factionEntry) <= REP_UNFRIENDLY)
                continue;
        }

        out.push_back(cand.loc);
    }

    return out;
}

void TravelMgr::PrepareZone2LevelBracket()
{
    // Classic WoW - starter zones
    zone2LevelBracket[AREA_DUN_MOROGH]        = {5, 12};
    zone2LevelBracket[AREA_ELWYNN_FOREST]     = {5, 12};
    zone2LevelBracket[AREA_DUROTAR]           = {5, 12};
    zone2LevelBracket[AREA_TIRISFAL_GLADES]   = {5, 12};
    zone2LevelBracket[AREA_TELDRASSIL]        = {5, 12};
    zone2LevelBracket[AREA_MULGORE]           = {5, 12};
    zone2LevelBracket[AREA_EVERSONG_WOODS]    = {5, 12};
    zone2LevelBracket[AREA_AZUREMYST_ISLE]    = {5, 12};

    // Classic WoW - low level zones
    zone2LevelBracket[AREA_THE_BARRENS]       = {10, 25};
    zone2LevelBracket[AREA_LOCH_MODAN]        = {10, 20};
    zone2LevelBracket[AREA_WESTFALL]          = {10, 21};
    zone2LevelBracket[AREA_SILVERPINE_FOREST] = {10, 23};
    zone2LevelBracket[AREA_DARKSHORE]         = {10, 21};
    zone2LevelBracket[AREA_GHOSTLANDS]        = {10, 22};
    zone2LevelBracket[AREA_BLOODMYST_ISLE]    = {10, 21};

    // Classic WoW - mid-level zones
    zone2LevelBracket[AREA_DUSKWOOD]             = {19, 33};
    zone2LevelBracket[AREA_WETLANDS]             = {21, 30};
    zone2LevelBracket[AREA_REDRIDGE_MOUNTAINS]   = {16, 28};
    zone2LevelBracket[AREA_HILLSBRAD_FOOTHILLS]  = {20, 34};
    zone2LevelBracket[AREA_ASHENVALE]            = {18, 33};
    zone2LevelBracket[AREA_THOUSAND_NEEDLES]     = {24, 36};
    zone2LevelBracket[AREA_STONETALON_MOUNTAINS] = {16, 29};

    // Classic WoW - 30-52 zones
    zone2LevelBracket[AREA_BADLANDS]            = {36, 46};
    zone2LevelBracket[AREA_SWAMP_OF_SORROWS]    = {36, 46};
    zone2LevelBracket[AREA_DUSTWALLOW_MARSH]    = {35, 46};
    zone2LevelBracket[AREA_AZSHARA]             = {45, 52};
    zone2LevelBracket[AREA_STRANGLETHORN_VALE]  = {32, 47};
    zone2LevelBracket[AREA_ARATHI_HIGHLANDS]    = {30, 42};
    zone2LevelBracket[AREA_THE_HINTERLANDS]     = {42, 51};
    zone2LevelBracket[AREA_SEARING_GORGE]       = {45, 51};
    zone2LevelBracket[AREA_FERALAS]             = {40, 52};
    zone2LevelBracket[AREA_DESOLACE]            = {30, 41};
    zone2LevelBracket[AREA_TANARIS]             = {41, 52};

    // Classic WoW - top level zones
    zone2LevelBracket[AREA_BLASTED_LANDS]        = {52, 57};
    zone2LevelBracket[AREA_WESTERN_PLAGUELANDS]  = {50, 60};
    zone2LevelBracket[AREA_BURNING_STEPPES]      = {51, 60};
    zone2LevelBracket[AREA_EASTERN_PLAGUELANDS]  = {54, 62};
    zone2LevelBracket[361]                       = {47, 57}; // Felwood (no AREA_ define)
    zone2LevelBracket[490]                       = {49, 56}; // Un'Goro Crater (no AREA_ define)
    zone2LevelBracket[AREA_WINTERSPRING]         = {54, 61};
    zone2LevelBracket[AREA_SILITHUS]             = {54, 63};

    // The Burning Crusade zones
    zone2LevelBracket[AREA_HELLFIRE_PENINSULA]    = {58, 66};
    zone2LevelBracket[AREA_NAGRAND]               = {64, 70};
    zone2LevelBracket[AREA_TEROKKAR_FOREST]       = {62, 73};
    zone2LevelBracket[AREA_SHADOWMOON_VALLEY]     = {66, 73};
    zone2LevelBracket[AREA_ZANGARMARSH]           = {60, 67};
    zone2LevelBracket[AREA_BLADES_EDGE_MOUNTAINS] = {64, 73};
    zone2LevelBracket[AREA_NETHERSTORM]           = {67, 73};
    zone2LevelBracket[AREA_ISLE_OF_QUEL_DANAS]    = {68, 73};

    // Wrath of the Lich King zones
    zone2LevelBracket[AREA_DRAGONBLIGHT]        = {71, 77};
    zone2LevelBracket[AREA_ZUL_DRAK]            = {74, 80};
    zone2LevelBracket[AREA_THE_STORM_PEAKS]     = {77, 80};
    zone2LevelBracket[210]                      = {77, 80}; // Icecrown Glacier (no AREA_ define)
    zone2LevelBracket[AREA_GRIZZLY_HILLS]       = {72, 78};
    zone2LevelBracket[AREA_HOWLING_FJORD]       = {68, 74};
    zone2LevelBracket[AREA_CRYSTALSONG_FOREST]  = {77, 80};
    zone2LevelBracket[AREA_BOREAN_TUNDRA]       = {68, 75};
    zone2LevelBracket[AREA_SHOLAZAR_BASIN]      = {75, 80};
    zone2LevelBracket[AREA_WINTERGRASP]         = {79, 80};

    // DarkChaos custom leveling zones
    zone2LevelBracket[268]                      = {1, 80};  // Azshara Crater (map 37)
    // Mount Hyjal continent (map 750), 80-130
    zone2LevelBracket[4929]                     = {80, 90};    // Darkshore (Alliance start)
    zone2LevelBracket[4930]                     = {80, 90};    // Azshara (Horde start)
    zone2LevelBracket[4931]                     = {88, 98};    // Ashenvale
    zone2LevelBracket[4927]                     = {96, 106};   // Felwood
    zone2LevelBracket[4926]                     = {104, 115};  // Winterspring
    zone2LevelBracket[4923]                     = {113, 130};  // Hyjal
    // The Molten Front (map 861, reached by portal from Hyjal's Sulfuron Spire), the 124-130 tail of map 750
    zone2LevelBracket[4925]                     = {124, 130};  // The Molten Front
    // Lordaeron continent (map 751), 130-160
    zone2LevelBracket[4933]                     = {130, 136};  // Tirisfal Glades
    zone2LevelBracket[4939]                     = {130, 136};  // Ruins of Gilneas
    zone2LevelBracket[4935]                     = {134, 140};  // Silverpine Forest
    zone2LevelBracket[4936]                     = {138, 144};  // Hillsbrad Foothills
    zone2LevelBracket[4938]                     = {142, 147};  // Arathi Highlands
    zone2LevelBracket[4937]                     = {145, 150};  // The Hinterlands
    zone2LevelBracket[4932]                     = {148, 153};  // Western Plaguelands
    zone2LevelBracket[4924]                     = {152, 160};  // Eastern Plaguelands
    // Tirisfal, Silverpine and Gilneas are Horde questing; the Alliance route of that stretch starts at the 7th
    // Legion Base Camp in Silverpine (130-137, 2026-11-12) and continues at the Stormpike camp in Hillsbrad.
    allianceZoneBracket.clear();
    hordeZoneBracket.clear();
    allianceZoneBracket[4935]                   = {130, 137};
    allianceZoneBracket[4936]                   = {137, 144};

    // Override with values from config
    for (auto const& [zoneId, bracketPair] : sPlayerbotAIConfig.ZoneBrackets)
        zone2LevelBracket[zoneId] = {bracketPair.first, bracketPair.second};
    for (auto const& [zoneId, bracketPair] : sPlayerbotAIConfig.AllianceZoneBrackets)
        allianceZoneBracket[zoneId] = {bracketPair.first, bracketPair.second};
    for (auto const& [zoneId, bracketPair] : sPlayerbotAIConfig.HordeZoneBrackets)
        hordeZoneBracket[zoneId] = {bracketPair.first, bracketPair.second};

    maxBracketLevel = 0;
    for (auto const* brackets : {&zone2LevelBracket, &allianceZoneBracket, &hordeZoneBracket})
        for (auto const& [zoneId, bracket] : *brackets)
            maxBracketLevel = std::max(maxBracketLevel, bracket.high);
}

TravelMgr::LevelBracket const* TravelMgr::GetZoneBracket(uint32 zoneId, TeamId team) const
{
    auto const& factionBrackets = team == TEAM_ALLIANCE ? allianceZoneBracket : hordeZoneBracket;
    auto itr = factionBrackets.find(zoneId);
    if (itr != factionBrackets.end())
        return &itr->second;

    itr = zone2LevelBracket.find(zoneId);
    return itr != zone2LevelBracket.end() ? &itr->second : nullptr;
}

void TravelMgr::AddQuestZone(uint32 questId, uint32 zoneId)
{
    std::vector<uint32>& zones = questZones[questId];
    if (std::find(zones.begin(), zones.end(), zoneId) == zones.end())
        zones.push_back(zoneId);
}

namespace
{
// DarkChaos: the terrain of the DC leveling continents still carries stock area ids on some cloned tiles.
// Wildhammer Keep on map 751 reads as The Hinterlands (47) and two camps on map 750 as Ashenvale (331), so
// their inns took the stock 42-51 and 20-30 brackets and drew low-level bots onto the maps. The spawn tables
// carry the DC zone, so on those maps (Playerbots.DCLevelAreas.QuestSpawnMaps) that one wins. Read once from
// TravelMgr::Init at startup, on the world thread.
std::unordered_map<ObjectGuid::LowType, uint32> LoadDCSpawnZones(char const* table)
{
    std::unordered_map<ObjectGuid::LowType, uint32> zones;
    if (sPlayerbotAIConfig.DCQuestSpawnMaps.empty())
        return zones;

    std::string mapList;
    for (uint32 mapId : sPlayerbotAIConfig.DCQuestSpawnMaps)
        mapList += (mapList.empty() ? "" : ",") + std::to_string(mapId);

    std::string const sql = Acore::StringFormat("SELECT guid, zoneId FROM {} WHERE map IN ({}) AND zoneId <> 0", table,
                                                mapList);  // sql-ok: table literal, map ids from config
    if (QueryResult result = WorldDatabase.Query(sql))
    {
        do
        {
            Field* fields = result->Fetch();
            zones[fields[0].Get<uint32>()] = fields[1].Get<uint16>();
        } while (result->NextRow());
    }

    return zones;
}
}  // namespace

uint32 TravelMgr::AddHub(WorldPosition const& loc, uint32 zoneId, bool forHorde, bool forAlliance)
{
    uint32 levels = 0;
    for (TeamId team : {TEAM_HORDE, TEAM_ALLIANCE})
    {
        if (!(team == TEAM_HORDE ? forHorde : forAlliance))
            continue;

        LevelBracket const* bracket = GetZoneBracket(zoneId, team);
        if (!bracket)
            continue;

        auto& cache = team == TEAM_HORDE ? hordeHubsPerLevelCache : allianceHubsPerLevelCache;
        for (uint32 level = bracket->low; level <= bracket->high; ++level)
            cache[level].push_back(loc);

        levels = std::max(levels, bracket->high - bracket->low + 1);
    }

    return levels;
}

bool TravelMgr::IsQuestHandledInZone(uint32 questId, uint32 zoneId) const
{
    auto itr = questZones.find(questId);
    return itr != questZones.end() && std::find(itr->second.begin(), itr->second.end(), zoneId) != itr->second.end();
}

std::vector<uint32> const& TravelMgr::GetQuestZones(uint32 questId) const
{
    static std::vector<uint32> const none;
    auto itr = questZones.find(questId);
    return itr != questZones.end() ? itr->second : none;
}

namespace
{
// A grind spot is left out when a monster this many levels above its mobs stands within that monster's aggro
// range of it, plus how far a grinding bot strays from the spot centre.
constexpr uint32 GRIND_THREAT_LEVEL_GAP = 8;
constexpr float GRIND_THREAT_ROAM_DISTANCE = 15.0f;
constexpr float GRIND_THREAT_CELL = 64.0f;  // >= MAX_AGGRO_RADIUS + roam, so the 8 neighbour cells suffice

struct GrindThreat
{
    float x;
    float y;
    float z;
    uint32 phaseMask;
    uint32 level;
    float detectionRange;  // aggro radius against its own level, see Creature::GetAggroRange
};

// A monster that attacks a player who comes close.
bool IsGrindThreat(CreatureTemplate const* creatureTemplate)
{
    if (creatureTemplate->npcflag ||
        (creatureTemplate->flags_extra & (CREATURE_FLAG_EXTRA_TRIGGER | CREATURE_FLAG_EXTRA_CIVILIAN)) ||
        (creatureTemplate->unit_flags & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NOT_SELECTABLE | UNIT_FLAG_IMMUNE_TO_PC)))
        return false;

    FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(creatureTemplate->faction);
    return faction && faction->IsHostileToPlayers();
}

int32 GrindThreatCell(float coord)
{
    return static_cast<int32>(std::floor(coord / GRIND_THREAT_CELL));
}
}  // namespace

void TravelMgr::PrepareDestinationCache()
{
    allianceFlightMasterCache.clear();
    hordeFlightMasterCache.clear();
    allianceHubsPerLevelCache.clear();
    hordeHubsPerLevelCache.clear();
    bankerLocsPerLevelCache.clear();
    bankerEntryToLocation.clear();
    locsPerLevelCache.clear();
    creatureSpawnsByTemplate.clear();

    uint32 maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
    uint32 flightMastersCount = 0;
    uint32 innkeepersCount = 0;
    uint32 bankerCount = 0;
    uint32 zoneBankerSlots = 0;  // (banker, level) pairs above the stock cap

    LOG_INFO("playerbots", "Preparing destination caches for {} levels...", maxLevel);

    // Make sure every configured map exists before the creature loop below looks one up. The world only
    // instantiates continents that carry a static transport (0, 1, 530, 571, ...) before scripts are
    // initialised; PreloadAllNonInstancedMapGrids runs later. Without this a custom continent such as
    // Azshara Crater (37) is dropped silently, because FindMap returns nullptr for every spawn on it.
    for (uint32 configuredMapId : sPlayerbotAIConfig.RandomBotMaps)
    {
        MapEntry const* configuredMap = sMapStore.LookupEntry(configuredMapId);
        if (!configuredMap)
        {
            LOG_WARN("playerbots", "Playerbots.RandomBotMaps lists map {}, which has no Map.dbc row - ignored.",
                     configuredMapId);
            continue;
        }

        if (configuredMap->Instanceable())
            continue;

        sMapMgr->CreateBaseMap(configuredMapId);
    }

    std::unordered_map<ObjectGuid::LowType, uint32> const dcCreatureZones = LoadDCSpawnZones("creature");
    std::unordered_map<ObjectGuid::LowType, uint32> const dcGameObjectZones = LoadDCSpawnZones("gameobject");
    std::map<std::tuple<uint32, uint32, uint32>, uint32> dcZoneOverrides;  // (map, terrain zone, table zone) -> count
    auto const spawnZoneOf = [&dcZoneOverrides](std::unordered_map<ObjectGuid::LowType, uint32> const& tableZones,
                                                ObjectGuid::LowType spawnId, uint32 mapId, uint32 terrainZone)
    {
        auto const itr = tableZones.find(spawnId);
        if (itr == tableZones.end() || itr->second == terrainZone)
            return terrainZone;

        ++dcZoneOverrides[std::make_tuple(mapId, terrainZone, itr->second)];
        return itr->second;
    };

    // Grind spots: creatures by 50 yd cell and phase mask, so a bot sees all of a spot's spawns or none of them (a
    // quest phase can hold phase-only copies of a whole camp).
    std::map<std::tuple<uint16, int32, int32, int32, uint32>, std::vector<CreatureData>> tempLocsCache;
    // Temporary map to group creatures by entry and area
    std::map<uint32, std::map<uint32, std::vector<WorldLocation>>> tempCreatureCache;
    // DarkChaos: monsters that start a fight, by map and GRIND_THREAT_CELL square, for the spot loop below.
    std::map<std::tuple<uint16, int32, int32>, std::vector<GrindThreat>> grindThreats;
    for (auto const& [guid, creatureData] : sObjectMgr->GetAllCreatureData())
    {
        CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(creatureData.id);
        if (!creatureTemplate)
            continue;

        uint16 mapId = creatureData.mapid;
        if (std::find(sPlayerbotAIConfig.RandomBotMaps.begin(), sPlayerbotAIConfig.RandomBotMaps.end(), mapId)
                      == sPlayerbotAIConfig.RandomBotMaps.end())
            continue;

        float x = creatureData.posX;
        float y = creatureData.posY;
        float z = creatureData.posZ;
        float orient = creatureData.orientation;
        uint32 templateEntry = creatureData.id;

        Map* map = sMapMgr->FindMap(mapId, 0);
        if (!map)
            continue;

        AreaTableEntry const* area = sAreaTableStore.LookupEntry(map->GetAreaId(PHASEMASK_NORMAL, x, y, z));
        if (!area)
            continue;

        uint32 areaId = area->zone ? area->zone : area->ID;
        // The zone hubs are filed under; it differs from areaId only on the DC leveling continents.
        uint32 const spawnZone = spawnZoneOf(dcCreatureZones, guid, mapId, areaId);

        for (uint32 entry : DCCreatureSpawnEntries(creatureData))
        {
            if (!entry)
                continue;

            // Both zones: the bot's own zone at run time comes from the terrain.
            for (auto [itr, end] = sObjectMgr->GetCreatureQuestRelationBounds(entry); itr != end; ++itr)
            {
                AddQuestZone(itr->second, areaId);
                AddQuestZone(itr->second, spawnZone);
            }
            for (auto [itr, end] = sObjectMgr->GetCreatureQuestInvolvedRelationBounds(entry); itr != end; ++itr)
            {
                AddQuestZone(itr->second, areaId);
                AddQuestZone(itr->second, spawnZone);
            }
        }

        if (IsGrindThreat(creatureTemplate))
            grindThreats[std::make_tuple(mapId, GrindThreatCell(x), GrindThreatCell(y))].push_back(
                {x, y, z, creatureData.phaseMask, creatureTemplate->minlevel, creatureTemplate->detection_range});

        // CREATURES
        if (creatureTemplate->npcflag == 0 &&
            creatureTemplate->lootid != 0 &&
            creatureTemplate->maxlevel - creatureTemplate->minlevel < 3 &&
            creatureTemplate->Entry != 32820 && creatureTemplate->Entry != 24196 &&
            creatureTemplate->Entry != 30627 && creatureTemplate->Entry != 30617 &&
            creatureData.spawntimesecs < 1000 &&
            creatureTemplate->faction != 11 && creatureTemplate->faction != 71 &&
            creatureTemplate->faction != 79 && creatureTemplate->faction != 85 &&
            creatureTemplate->faction != 188 && creatureTemplate->faction != 1575 &&
            (creatureTemplate->unit_flags & 256) == 0 &&
            (creatureTemplate->unit_flags & 4096) == 0 &&
            creatureTemplate->rank == 0)
        {
            int32 roundX = static_cast<int32>(std::lround(x / 50.0f));
            int32 roundY = static_cast<int32>(std::lround(y / 50.0f));
            int32 roundZ = static_cast<int32>(std::lround(z / 50.0f));
            tempLocsCache[std::make_tuple(mapId, roundX, roundY, roundZ, creatureData.phaseMask)].push_back(
                creatureData);
            tempCreatureCache[templateEntry][areaId].push_back(WorldLocation(mapId, x, y, z));
        }
        // FLIGHT MASTERS
        // Skip entry 29480, Grimwing (Storm Peaks). It has the FLIGHTMASTER flag, but it is not a
        // flight master that a player can use.
        else if ((creatureTemplate->npcflag & UNIT_NPC_FLAG_FLIGHTMASTER ||
                  creatureTemplate->npcflag & UNIT_NPC_FLAG_INNKEEPER) &&
                creatureTemplate->Entry != 29480)
        {
            FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(creatureTemplate->faction);
            if (!factionEntry)
                continue;

            bool forHorde = !(factionEntry->hostileMask & 4);
            bool forAlliance = !(factionEntry->hostileMask & 2);

            if (creatureTemplate->npcflag & UNIT_NPC_FLAG_FLIGHTMASTER)
            {
                WorldPosition pos(mapId, x, y, z, orient);
                if (forHorde)
                {
                    FlightMasterInfo info;
                    info.pos = pos;
                    info.zoneId = areaId;
                    info.taxiNodeId = sObjectMgr->GetNearestTaxiNode(x, y, z, mapId, TEAM_HORDE);
                    info.templateEntry = templateEntry;
                    info.dbGuid = guid;
                    info.phaseMask = creatureData.phaseMask;
                    hordeFlightMasterCache[guid] = info;
                }

                if (forAlliance)
                {
                    FlightMasterInfo info;
                    info.pos = pos;
                    info.zoneId = areaId;
                    info.taxiNodeId = sObjectMgr->GetNearestTaxiNode(x, y, z, mapId, TEAM_ALLIANCE);
                    info.templateEntry = templateEntry;
                    info.dbGuid = guid;
                    info.phaseMask = creatureData.phaseMask;
                    allianceFlightMasterCache[guid] = info;
                }
                flightMastersCount++;

                // Zones that have flight masters but no innkeepers — use flight master as hub
                static const std::set<uint32> zonesWithoutInnkeeper = {
                    AREA_BLASTED_LANDS,
                    AREA_AZSHARA,
                    AREA_WESTERN_PLAGUELANDS,
                    AREA_BURNING_STEPPES,
                    AREA_SEARING_GORGE,
                    361,  // Felwood (47-57)
                    490,  // Un'Goro Crater (49-56)
                    AREA_CRYSTALSONG_FOREST,
                    AREA_WINTERGRASP,
                    4939,  // DarkChaos Ruins of Gilneas (map 751): only a Horde bat handler
                    16925  // DarkChaos Burning Steppes (map 753): only Grimly Singefeather at Chiselgrip, both factions
                };
                if (zonesWithoutInnkeeper.count(spawnZone))
                {
                    WorldPosition loc(mapId, x + cos(orient) * 5.0f, y + sin(orient) * 5.0f, z + 0.5f, orient + M_PI);
                    AddHub(loc, spawnZone, forHorde, forAlliance);
                }
            }
            else if (creatureTemplate->npcflag & UNIT_NPC_FLAG_INNKEEPER)
            {
                WorldPosition loc(mapId, x + cos(orient) * 5.0f, y + sin(orient) * 5.0f, z + 0.5f, orient + M_PI);
                innkeepersCount += AddHub(loc, spawnZone, forHorde, forAlliance);
            }
        }
        // === BANKERS ===
        else if (creatureTemplate->npcflag & UNIT_NPC_FLAG_BANKER &&
                 creatureTemplate->npcflag != 135298 &&
                 creatureTemplate->minlevel != 55 &&
                 creatureTemplate->minlevel != 65 &&
                 creatureTemplate->faction != 35 && creatureTemplate->faction != 474 &&
                 creatureTemplate->faction != 69 && creatureTemplate->faction != 57 &&
                 creatureTemplate->Entry != 30606 && creatureTemplate->Entry != 30608 &&
                 creatureTemplate->Entry != 29282)
        {
            NpcLocation bLoc;
            bLoc.loc = WorldLocation(mapId, x + cos(orient) * 6.0f, y + sin(orient) * 6.0f, z + 2.0f, orient + M_PI);
            bLoc.entry = templateEntry;
            uint32 level = (creatureTemplate->minlevel + creatureTemplate->maxlevel + 1) / 2;
            FactionTemplateEntry const* bankerFaction = sFactionTemplateStore.LookupEntry(creatureTemplate->faction);
            auto const servesZoneLevel = [this, bankerFaction, spawnZone](TeamId team, uint32 botLevel)
            {
                uint32 const enemyMask = team == TEAM_HORDE ? FACTION_MASK_HORDE : FACTION_MASK_ALLIANCE;
                if (!bankerFaction || (bankerFaction->hostileMask & enemyMask))
                    return false;

                LevelBracket const* bracket = GetZoneBracket(spawnZone, team);
                return bracket && bracket->InsideBracket(botLevel);
            };
            for (uint32 l = 1; l <= maxLevel; l++)
            {
                // DarkChaos: past the stock cap a bot banks in a zone of its own level and faction, or not at all.
                // Dalaran took every bot from 71 up, and bots above 80 have no route back to their continent.
                if (l > STOCK_BANKER_MAX_LEVEL)
                {
                    NpcLocation zoneLoc = bLoc;
                    zoneLoc.forHorde = servesZoneLevel(TEAM_HORDE, l);
                    zoneLoc.forAlliance = servesZoneLevel(TEAM_ALLIANCE, l);
                    if (!zoneLoc.forHorde && !zoneLoc.forAlliance)
                        continue;

                    bankerLocsPerLevelCache[(uint8)l].push_back(zoneLoc);
                    ++zoneBankerSlots;
                    continue;
                }

                // Bots 1-60 go to base game bankers (all have minlevel 30 or 45)
                if (l <=60 && level > 45)
                    continue;

                // Bots 61-70 go to Shattrath bankers (all have minlevel 60 or 70)
                if ((l >=61 && l <=70) && (level < 60 || level > 70))
                    continue;

                // Bots 71-80 go to Dalaran bankers (all have minlevel 75)
                if ((l >=71) && level != 75)
                    continue;

                bankerLocsPerLevelCache[(uint8)l].push_back(bLoc);
                bankerEntryToLocation[bLoc.entry] = bLoc.loc;
            }
            bankerCount++;
        }
    }

    // Quest boards, chests and other object quest givers count for the quest's zones too (see IsQuestHandledInZone).
    for (auto const& [spawnId, goData] : sObjectMgr->GetAllGOData())
    {
        if (std::find(sPlayerbotAIConfig.RandomBotMaps.begin(), sPlayerbotAIConfig.RandomBotMaps.end(), goData.mapid) ==
            sPlayerbotAIConfig.RandomBotMaps.end())
            continue;

        auto const starters = sObjectMgr->GetGOQuestRelationBounds(goData.id);
        auto const enders = sObjectMgr->GetGOQuestInvolvedRelationBounds(goData.id);
        if (starters.first == starters.second && enders.first == enders.second)
            continue;

        Map* map = sMapMgr->FindMap(goData.mapid, 0);
        if (!map)
            continue;

        AreaTableEntry const* area =
            sAreaTableStore.LookupEntry(map->GetAreaId(PHASEMASK_NORMAL, goData.posX, goData.posY, goData.posZ));
        if (!area)
            continue;

        uint32 const zoneId = area->zone ? area->zone : area->ID;
        uint32 const spawnZone = spawnZoneOf(dcGameObjectZones, spawnId, goData.mapid, zoneId);
        for (auto itr = starters.first; itr != starters.second; ++itr)
        {
            AddQuestZone(itr->second, zoneId);
            AddQuestZone(itr->second, spawnZone);
        }
        for (auto itr = enders.first; itr != enders.second; ++itr)
        {
            AddQuestZone(itr->second, zoneId);
            AddQuestZone(itr->second, spawnZone);
        }
    }

    for (auto const& [key, count] : dcZoneOverrides)
        LOG_INFO("playerbots",
                 "DC zones: map {}: {} spawns are in zone {} by the terrain but zone {} by the spawn table; "
                 "hubs use the table zone, quests count for both.",
                 std::get<0>(key), count, std::get<1>(key), std::get<2>(key));

    // DarkChaos: a spot within aggro range of a monster far above its mobs gets its bots pulled and killed (stock
    // creatures placed on the custom maps keep their stock level, so such neighbours are common there).
    auto const isNextToHigherThreat = [&grindThreats](uint16 mapId, WorldLocation const& pos, uint32 phaseMask,
                                                      uint32 spotLevel)
    {
        int32 const cellX = GrindThreatCell(pos.GetPositionX());
        int32 const cellY = GrindThreatCell(pos.GetPositionY());
        for (int32 cell = 0; cell < 9; ++cell)  // the 3x3 cells around pos
        {
            auto const itr = grindThreats.find(std::make_tuple(mapId, cellX + cell % 3 - 1, cellY + cell / 3 - 1));
            if (itr == grindThreats.end())
                continue;

            auto const threatens = [&pos, phaseMask, spotLevel](GrindThreat const& threat)
            {
                if (!(threat.phaseMask & phaseMask) || threat.level < spotLevel + GRIND_THREAT_LEVEL_GAP)
                    return false;

                float const aggro = std::min(threat.detectionRange + float(threat.level - spotLevel), MAX_AGGRO_RADIUS);
                return pos.GetExactDist(threat.x, threat.y, threat.z) <= aggro + GRIND_THREAT_ROAM_DISTANCE;
            };
            if (std::any_of(itr->second.begin(), itr->second.end(), threatens))
                return true;
        }
        return false;
    };
    std::map<uint16, uint32> threatenedSpots;  // map -> grind spots left out

    // Process temporary caches
    for (auto const& [gridTuple, creatureDataList] : tempLocsCache)
    {
        if (creatureDataList.size() >= 2)
        {
            CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(creatureDataList[0].id);
            uint32 level = (creatureTemplate->minlevel + creatureTemplate->maxlevel + 1) / 2;

            std::vector<WorldPosition> spawns;
            spawns.reserve(creatureDataList.size());
            for (CreatureData const& creatureData : creatureDataList)
                spawns.emplace_back(std::get<0>(gridTuple), creatureData.posX, creatureData.posY, creatureData.posZ);

            // A real spawn, not the grid key * 50, which can be up to 25 yd in the air or underground, and not the
            // mean of the spawns either: that point can lie in a wall, a lake or over a cliff. It is the spawn of a
            // creature that walks which is nearest the mean (a bat or a bird has its spawn in the air). A cell with no
            // such creature gives no spot. Ported from SquidBots (Zyth45/mod-playerbots 3b83eb54).
            WorldPosition const centroid(spawns, WP_MEAN_CENTROID);
            CreatureData const* walkingSpawn = nullptr;
            float nearestDist = FLT_MAX;
            for (CreatureData const& creatureData : creatureDataList)
            {
                CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(creatureData.id);
                if (!proto || !proto->Movement.IsGroundAllowed() || proto->Movement.IsFlightAllowed())
                    continue;

                float const dist = centroid.GetExactDist(creatureData.posX, creatureData.posY, creatureData.posZ);
                if (dist < nearestDist)
                {
                    nearestDist = dist;
                    walkingSpawn = &creatureData;
                }
            }

            if (!walkingSpawn)
                continue;

            GrindSpot const spot{WorldLocation(std::get<0>(gridTuple), walkingSpawn->posX, walkingSpawn->posY,
                                               walkingSpawn->posZ),
                                 std::get<4>(gridTuple)};
            if (isNextToHigherThreat(std::get<0>(gridTuple), spot.loc, spot.phaseMask, level))
            {
                ++threatenedSpots[std::get<0>(gridTuple)];
                continue;
            }

            for (int32 l = (int32)level - (int32)sPlayerbotAIConfig.RandomBotTeleLowerLevel;
                 l <= (int32)level + (int32)sPlayerbotAIConfig.RandomBotTeleHigherLevel; l++)
            {
                if (l < 1 || l > int32(maxLevel))
                    continue;

                locsPerLevelCache[(uint8)l].push_back(spot);
            }
        }
    }
    for (auto const& [mapId, count] : threatenedSpots)
        LOG_INFO("playerbots",
                 "Grind spots: map {}: left out {} within aggro range of a monster {}+ levels above them.", mapId,
                 count, GRIND_THREAT_LEVEL_GAP);

    for (auto const& [entry, areaMap] : tempCreatureCache)
    {
        for (auto const& [area, locList] : areaMap)
        {
            if (locList.size() > 3)
                continue;

            float totalX = 0, totalY = 0, totalZ = 0;
            for (auto const& loc : locList)
            {
                totalX += loc.GetPositionX();
                totalY += loc.GetPositionY();
                totalZ += loc.GetPositionZ();
            }
            float avgX = totalX / locList.size();
            float avgY = totalY / locList.size();
            float avgZ = totalZ / locList.size();
            creatureSpawnsByTemplate[entry].push_back(WorldLocation(locList[0].GetMapId(), avgX, avgY, avgZ, 0));
        }
    }
    // Add travel hubs based on player start locations
    for (uint32 i = 1; i < sRaceMgr->GetMaxRaces(); i++)
    {
        // Races that borrow another race's start would duplicate the donor's hub.
        if (BotStartLocations::GetDonorRace(uint8(i)) != i)
            continue;

        for (uint32 j = 1; j < MAX_CLASSES; j++)
        {
            if (!sObjectMgr->GetPlayerInfo(i, j))
                continue;

            BotStartLocation const* info = BotStartLocations::Get(uint8(i), uint8(j));

            if (!info)
                continue;

            WorldPosition pos(info->mapId, info->x, info->y, info->z, info->o);

            for (int32 l = 1; l <= 5; l++)
            {
                if ((1 << (i - 1)) & sRaceMgr->GetAllianceRaceMask())
                    allianceHubsPerLevelCache[(uint8)l].push_back(pos);
                else
                    hordeHubsPerLevelCache[(uint8)l].push_back(pos);
            }
            break;
        }
    }

    for (uint32 level = 1; level <= maxLevel; ++level)
    {
        uint8 const key = static_cast<uint8>(level);
        locsPerLevelCache.try_emplace(key);
        allianceHubsPerLevelCache.try_emplace(key);
        hordeHubsPerLevelCache.try_emplace(key);
        bankerLocsPerLevelCache.try_emplace(key);
    }

    LOG_INFO("playerbots", ">> {} flight masters, {} innkeepers, {} bankers collected.", flightMastersCount,
             innkeepersCount, bankerCount);
    LOG_INFO("playerbots", ">> {} banker level slots above level {}, in zones of that level.", zoneBankerSlots,
             STOCK_BANKER_MAX_LEVEL);
}

void TravelMgr::PrepareQuestGiverTeleportIndex()
{
    questGiverTeleportIndex.clear();

    uint32 maxLevel = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
    int32 const window = QUEST_MAX_LEVELS_ABOVE_BOT;
    uint32 candidateCount = 0;

    // Spawns tagged for a positive game event sit in the upper half of GameEventCreatureGuids and
    // only exist while the event runs (e.g. the AQ War Effort givers). `creature_queststarter` and
    // `CanTakeQuest` ignore event state, so without this they would be indexed all year.
    std::unordered_set<ObjectGuid::LowType> eventSpawns;
    auto const& eventCreatureGuids = sGameEventMgr->GameEventCreatureGuids;
    for (size_t i = sGameEventMgr->GetEventMap().size(); i < eventCreatureGuids.size(); ++i)
        eventSpawns.insert(eventCreatureGuids[i].begin(), eventCreatureGuids[i].end());

    // Each team's player faction (its first race) for the kill-target check of NewRpgHelpers::IsQuestCapableDoing.
    ChrRacesEntry const* human = sChrRacesStore.LookupEntry(RACE_HUMAN);
    ChrRacesEntry const* orc = sChrRacesStore.LookupEntry(RACE_ORC);
    FactionTemplateEntry const* allianceFaction = human ? sFactionTemplateStore.LookupEntry(human->FactionID) : nullptr;
    FactionTemplateEntry const* hordeFaction = orc ? sFactionTemplateStore.LookupEntry(orc->FactionID) : nullptr;

    for (auto const& [guid, creData] : sObjectMgr->GetAllCreatureData())
    {
        if (eventSpawns.count(guid))
            continue;

        if (std::find(sPlayerbotAIConfig.RandomBotMaps.begin(), sPlayerbotAIConfig.RandomBotMaps.end(),
                      creData.mapid) == sPlayerbotAIConfig.RandomBotMaps.end())
            continue;

        CreatureTemplate const* creatureTemplate = sObjectMgr->GetCreatureTemplate(creData.id);
        if (!creatureTemplate)
            continue;

        auto const& relations = sObjectMgr->GetCreatureQuestRelationBounds(creData.id);
        if (relations.first == relations.second)
            continue;

        // Team filter from the giver's hostileMask (same idiom as PrepareDestinationCache).
        FactionTemplateEntry const* factionEntry = sFactionTemplateStore.LookupEntry(creatureTemplate->faction);
        if (!factionEntry)
            continue;  // invalid faction template - skip defensively
        bool forAlliance = !(factionEntry->hostileMask & 2);
        bool forHorde = !(factionEntry->hostileMask & 4);
        if (!forAlliance && !forHorde)
            continue;

        for (auto it = relations.first; it != relations.second; ++it)
        {
            auto const* quest = sObjectMgr->GetQuestTemplate(it->second);
            if (!quest)
                continue;

            // Static worth/capable parts are baked out; level and core checks run at call time.
            if (quest->IsRepeatable() || quest->IsSeasonal())
                continue;
            if (quest->GetType() != 0 || quest->GetSuggestedPlayers() >= 2)
                continue;

            QuestGiverTeleportCandidate cand;
            cand.questId = it->second;
            cand.giverEntry = creData.id;

            // ~5y in front of the spawn, facing it (same offset idiom as the other hubs).
            float o = creData.orientation;
            cand.loc = WorldLocation(creData.mapid,
                                     creData.posX + cos(o) * 5.0f,
                                     creData.posY + sin(o) * 5.0f,
                                     creData.posZ + 0.5f,
                                     o + M_PI);

            int32 qLevel = quest->GetQuestLevel();
            cand.questLevel = (qLevel > 0) ? (uint16)qLevel : 0;
            cand.allowableRaces = quest->GetAllowableRaces();
            cand.requiredClasses = quest->GetRequiredClasses();

            // Unknown quest levels span to maxLevel and are pruned at call time by CanTakeQuest.
            uint32 lo = quest->GetMinLevel() > 0 ? quest->GetMinLevel() : 1;
            int32 hi = (qLevel > 0) ? (qLevel + window) : (int32)maxLevel;
            // Not below the level the bot needs for what the quest has it kill.
            auto const levelToFight = [quest, mapId = creData.mapid](FactionTemplateEntry const* faction, TeamId team)
            {
                return int32(std::max(NewRpgHelpers::GetHighestKillTargetLevel(quest, faction, nullptr),
                                      DCQuestSpawnIndex::GetFightLevel(quest, mapId, team, nullptr)));
            };
            int32 const allianceLo = levelToFight(allianceFaction, TEAM_ALLIANCE) - window;
            int32 const hordeLo = levelToFight(hordeFaction, TEAM_HORDE) - window;
            for (uint32 level = lo; level <= maxLevel && (int32)level <= hi; ++level)
            {
                if (forAlliance && int32(level) >= allianceLo)
                {
                    questGiverTeleportIndex[level][TEAM_ALLIANCE].push_back(cand);
                    ++candidateCount;
                }
                if (forHorde && int32(level) >= hordeLo)
                {
                    questGiverTeleportIndex[level][TEAM_HORDE].push_back(cand);
                    ++candidateCount;
                }
            }
        }
    }

    LOG_INFO("playerbots", ">> Prepared quest-giver teleport index: {} candidates across {} levels.",
             candidateCount, questGiverTeleportIndex.size());
}
