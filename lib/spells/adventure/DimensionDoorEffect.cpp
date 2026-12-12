/*
 * DimensionDoorEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "DimensionDoorEffect.h"
#include "../CSpell.h"
#include "../RealmMagic.h"


#include "../../IGameSettings.h"
#include "../../CPlayerState.h"
#include "../../callback/CGameInfoCallback.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../gameState/CGameState.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapObjects/Quest.h"
#include "../../mapping/TerrainTile.h"
#include "../../mapping/CMap.h"
#include "../../networkPacks/PacksForClient.h"
#include "../../pathfinder/CGPathNode.h"
#include "../../pathfinder/INodeStorage.h"
#include "../../pathfinder/PathfindingRules.h"
#include "../../pathfinder/PathfinderOptions.h"
#include "../../pathfinder/CPathfinder.h"

#include <list>

namespace RealmMagic
{
namespace
{
class RealmTravelMapInfo final : public CGameInfoCallback
{
	const CGameState & state;
	TeamState visibleTeam;
public:
	explicit RealmTravelMapInfo(const IGameInfoCallback & cb) : state(cb.gameState())
	{
		visibleTeam.fogOfWarMap = MapTilesStorage<uint8_t>(cb.getMapSize());
		std::fill(visibleTeam.fogOfWarMap.begin(), visibleTeam.fogOfWarMap.end(), 1);
	}
	CGameState & gameState() override { return const_cast<CGameState &>(state); }
	const CGameState & gameState() const override { return state; }
	const TeamState * getPlayerTeam(PlayerColor) const override { return &visibleTeam; }
	std::vector<ObjectInstanceID> getVisibleTeleportObjects(std::vector<ObjectInstanceID> ids, PlayerColor) const override { return ids; }
	void calculatePaths(const std::shared_ptr<PathfinderConfig> & config) const override
	{
		CPathfinder pathfinder(*this, config);
		pathfinder.calculatePaths();
	}
};

class ConventionalReachabilityRule final : public IPathfindingRule
{
public:
	void process(const PathNodeInfo & source, CDestinationNodeInfo & destination, const PathfinderConfig * config, CPathfinderHelper *) const override
	{
		destination.cost += 1;
		destination.movementLeft = 1;
		destination.turn = 0;
		const bool battle = destination.action == EPathNodeAction::BATTLE || destination.action == EPathNodeAction::TELEPORT_BATTLE;
		destination.blocked = (battle && !config->options.ignoreGuards) || !destination.isBetterWay();
		if(battle && config->options.ignoreGuards)
			destination.action = EPathNodeAction::NORMAL;
		if(!destination.blocked)
			config->nodeStorage->commit(destination, source);
	}
};

void calculateConventionalPaths(CPathsInfo & paths, const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source, bool ignoreGuards, bool useTeleports = true)
{
	auto config = std::make_shared<SingleHeroPathfinderConfig>(paths, cb, &hero);
	config->options.startTile = source;
	config->options.useFlying = false;
	config->options.useWaterWalking = false;
	config->options.canUseCast = false;
	config->options.useDimensionDoor = false;
	config->options.useEmbarkAndDisembark = true;
	config->options.ignoreGuards = ignoreGuards;
	config->options.useTeleportWhirlpool = false;
	config->options.useTeleportTwoWay = useTeleports;
	config->options.useTeleportOneWay = useTeleports;
	config->options.useTeleportOneWayRandom = useTeleports;
	// Use steps for ordering, with no turn or movement budget.
	const auto costRule = std::find_if(config->rules.begin(), config->rules.end(), [](const auto & rule)
	{
		return dynamic_cast<const MovementCostRule *>(rule.get()) != nullptr;
	});
	*costRule = std::make_shared<ConventionalReachabilityRule>();
	cb.calculatePaths(config);
}

bool reachable(const CPathsInfo & paths, const int3 & destination)
{
	const auto * node = paths.getNode(destination, EPathfindingLayer::LAND);
	return node->reachable() && node->action != EPathNodeAction::BATTLE && node->action != EPathNodeAction::TELEPORT_BATTLE;
}

bool isUnobstructedLand(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & position)
{
	const auto * tile = cb.getTileUnchecked(position);
	return tile && tile->entrableTerrain(true, false) && !cb.isTileGuardedUnchecked(position)
		&& std::ranges::all_of(tile->blockingObjects, [&](const auto & id) { return id == hero.id; })
		&& std::ranges::all_of(tile->visitableObjects, [&](const auto & id) { return id == hero.id; });
}
}

struct TravelAccessQuery::Impl
{
	using ObjectState = std::tuple<ObjectInstanceID, int3, PlayerColor, const ObjectTemplate *, bool, bool, bool>;
	const CGHeroInstance & hero;
	const int3 source;
	const PlayerColor owner;
	const bool embarked;
	RealmTravelMapInfo fullMap;
	std::vector<ObjectState> objects;
	std::unique_ptr<CPathsInfo> safe;
	std::unique_ptr<CPathsInfo> throughGuards;
	std::map<int3, bool> isolatedAreas;

	Impl(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source)
		: hero(hero), source(source), owner(hero.getOwner()), embarked(hero.inBoat()), fullMap(cb), objects(snapshot())
	{
	}
	std::vector<ObjectState> snapshot() const
	{
		std::vector<ObjectState> result;
		for(const auto & object : fullMap.gameState().getMap().objects)
			if(object && object->id != hero.id)
			{
				const auto * quest = object->asQuestSource();
				result.emplace_back(object->id, object->anchorPos(), object->getOwner(), object->appearance.get(),
					object->passableFor(&hero), object->isBlockedVisitable(), quest && quest->requiresVisitBeforePassing(hero.getOwner()));
			}
		return result;
	}
	bool hasDirectLandRoute(const int3 & destination) const
	{
		if(embarked || hero.patrol.patrolling || source.z != destination.z)
			return false;
		if(!isUnobstructedLand(fullMap, hero, source))
			return false;

		auto current = source;
		while(current != destination)
		{
			const int3 next(current.x + std::clamp(destination.x - current.x, -1, 1),
				current.y + std::clamp(destination.y - current.y, -1, 1), current.z);
			if(!isUnobstructedLand(fullMap, hero, next) || !fullMap.checkForVisitableDir(current, next))
				return false;
			current = next;
		}
		return true;
	}
	bool hasMandatoryGuardFromOutside(const int3 & destination, CPathsInfo & geometry)
	{
		const auto & cb = fullMap;
		const auto size = cb.getMapSize();
		calculateConventionalPaths(geometry, cb, hero, destination, false, false);
		// Trace the exterior of the destination's physical region. Non-local teleport
		// edges belong to the access checks below, not to the geometric contour.
		std::set<int3> exterior;
		std::vector<int3> pending;
		auto addExterior = [&](const int3 & tile)
		{
			if(cb.isInTheMap(tile) && !reachable(geometry, tile) && !cb.isTileGuardedUnchecked(tile) && exterior.insert(tile).second)
				pending.push_back(tile);
		};
		for(int z = 0; z < size.z; ++z)
		{
			for(int x = 0; x < size.x; ++x)
			{
				addExterior({x, 0, z});
				addExterior({x, size.y - 1, z});
			}
			for(int y = 0; y < size.y; ++y)
			{
				addExterior({0, y, z});
				addExterior({size.x - 1, y, z});
			}
		}
		const std::array<int3, 4> contourSteps{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}}};
		for(size_t i = 0; i < pending.size(); ++i)
		{
			const auto tile = pending[i];
			for(const auto & step : contourSteps)
				addExterior(tile + step);
		}
		std::vector<int3> entrances;
		for(int z = 0; z < size.z; ++z)
			for(int x = 0; x < size.x; ++x)
				for(int y = 0; y < size.y; ++y)
				{
					const int3 tile(x, y, z);
					const auto * terrain = cb.getTileUnchecked(tile);
					if(!exterior.count(tile) || !terrain->entrableTerrain(true, false) || terrain->blocked() || cb.isTileGuardedUnchecked(tile))
						continue;
					for(const auto & neighbour : int3::getDirs())
						if(cb.isInTheMap(tile + neighbour) && cb.isTileGuardedUnchecked(tile + neighbour))
						{
							entrances.push_back(tile);
							break;
						}
				}
		if(entrances.empty())
			return false;

		CPathsInfo safe(size, &hero);
		std::set<int3> covered;
		bool destinationProtected = false;
		for(const auto & entrance : entrances)
		{
			// The destination was unreachable even through guards from our source.
			// An entrance already reached by that search cannot lead to it either.
			if(covered.count(entrance) || reachable(*throughGuards, entrance))
				continue;
			calculateConventionalPaths(safe, cb, hero, entrance, false);
			if(reachable(safe, destination))
				return false;
			for(const auto & candidate : entrances)
				if(reachable(safe, candidate))
					covered.insert(candidate);
			CPathsInfo entrancePaths(size, &hero);
			calculateConventionalPaths(entrancePaths, cb, hero, entrance, true);
			destinationProtected |= reachable(entrancePaths, destination);
		}
		return destinationProtected;
	}
	bool allowed(const int3 & destination)
	{
		if(source == destination)
			return true;
		if(const auto found = isolatedAreas.find(destination); found != isolatedAreas.end())
			return found->second;
		if(safe && reachable(*safe, destination))
			return true;
		if(throughGuards && reachable(*throughGuards, destination))
			return false;
		if(!safe && hasDirectLandRoute(destination))
			return true;
		// A bounded proof for small regions enclosed only by physical barriers.
		// Larger regions and any guarded or interactive access use the full search.
		constexpr size_t physicalProofLimit = 256;
		std::vector<int3> localTiles{destination};
		std::set<int3> localRegion{destination};
		const auto * initialTile = fullMap.getTileUnchecked(destination);
		bool physicalOnly = initialTile && initialTile->entrableTerrain(true, false)
			&& !fullMap.isTileGuardedUnchecked(destination)
			&& std::ranges::none_of(initialTile->blockingObjects, [&](const auto & id) { return id != hero.id; })
			&& std::ranges::none_of(initialTile->visitableObjects, [&](const auto & id) { return id != hero.id; });
		for(size_t i = 0; i < localTiles.size() && physicalOnly; ++i)
		{
			const auto position = localTiles[i];
			for(const auto & direction : int3::getDirs())
			{
				const auto neighbour = position + direction;
				const auto * tile = fullMap.getTileUnchecked(neighbour);
				if(!tile)
					continue;
				if(tile->isWater() || fullMap.isTileGuardedUnchecked(neighbour)
					|| std::ranges::any_of(tile->visitableObjects, [&](const auto & id)
						{ return id != hero.id && fullMap.getObjInstance(id)->ID != Obj::RESOURCE; }))
				{
					physicalOnly = false;
					break;
				}
				if(!tile->entrableTerrain(true, false)
					|| std::ranges::any_of(tile->blockingObjects, [&](const auto & id) { return id != hero.id; })
					|| !fullMap.checkForVisitableDir(position, neighbour) || !fullMap.checkForVisitableDir(neighbour, position))
					continue;
				if(localRegion.insert(neighbour).second)
					localTiles.push_back(neighbour);
				if(localTiles.size() > physicalProofLimit)
				{
					physicalOnly = false;
					break;
				}
			}
		}
		if(physicalOnly)
		{
			for(const auto & tile : localTiles)
				isolatedAreas.emplace(tile, true);
			return true;
		}
		if(!safe)
		{
			safe = std::make_unique<CPathsInfo>(fullMap.getMapSize(), &hero);
			calculateConventionalPaths(*safe, fullMap, hero, source, false);
		}
		if(reachable(*safe, destination))
			return true;
		if(!throughGuards)
		{
			throughGuards = std::make_unique<CPathsInfo>(fullMap.getMapSize(), &hero);
			calculateConventionalPaths(*throughGuards, fullMap, hero, source, true);
		}
		if(reachable(*throughGuards, destination))
			return false;
		CPathsInfo geometry(fullMap.getMapSize(), &hero);
		const bool result = !hasMandatoryGuardFromOutside(destination, geometry);
		const auto size = fullMap.getMapSize();
		for(int x = 0; x < size.x; ++x)
			for(int y = 0; y < size.y; ++y)
			{
				const int3 tile(x, y, destination.z);
				const auto * node = geometry.getNode(tile, EPathfindingLayer::LAND);
				if(reachable(geometry, tile) && node->action == EPathNodeAction::NORMAL
					&& !fullMap.getTileUnchecked(tile)->visitable())
					isolatedAreas.emplace(tile, result);
			}
		isolatedAreas[destination] = result;
		return result;
	}
};

TravelAccessQuery::TravelAccessQuery(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source)
	: impl(std::make_unique<Impl>(cb, hero, source))
{
}
TravelAccessQuery::~TravelAccessQuery() = default;

bool TravelAccessQuery::isCurrent() const
{
	return impl->owner == impl->hero.getOwner() && impl->embarked == impl->hero.inBoat() && impl->objects == impl->snapshot();
}

bool TravelAccessQuery::isAllowed(const int3 & destination)
{
	return impl->allowed(destination);
}

bool TravelAccessQuery::canLand(const int3 & destination)
{
	const auto * tile = impl->fullMap.getTileUnchecked(destination);
	return tile && tile->entrableTerrain(true, false) && !impl->fullMap.isTileGuardedUnchecked(destination)
		&& impl->source.z == destination.z && impl->allowed(destination);
}

struct TravelAccessCache::Impl
{
	const IGameInfoCallback & cb;
	const CGHeroInstance & hero;
	MapTilesStorage<int3> regions;
	std::list<std::pair<int3, TravelAccessQuery>> active;
	const size_t maxQueries;

	Impl(const IGameInfoCallback & cb, const CGHeroInstance & hero)
		: cb(cb), hero(hero), regions(cb.getMapSize()),
		maxQueries(cb.getMapSize().x * cb.getMapSize().y * cb.getMapSize().z <= 2 * 72 * 72 ? 8 : 2)
	{
		std::fill(regions.begin(), regions.end(), int3(-1));
	}

	int3 regionAt(const int3 & origin)
	{
		if(regions[origin].isValid())
			return regions[origin];
		regions[origin] = origin;
		if(hero.inBoat() || hero.patrol.patrolling || !isUnobstructedLand(cb, hero, origin))
			return origin;

		std::vector<int3> pending{origin};
		for(size_t i = 0; i < pending.size(); ++i)
		{
			const auto tile = pending[i];
			for(const auto & direction : int3::getDirs())
			{
				const auto next = tile + direction;
				if(!cb.isInTheMap(next) || regions[next].isValid() || !isUnobstructedLand(cb, hero, next)
					|| !cb.checkForVisitableDir(tile, next) || !cb.checkForVisitableDir(next, tile))
					continue;
				regions[next] = origin;
				pending.push_back(next);
			}
		}
		return origin;
	}
};

TravelAccessCache::TravelAccessCache(const IGameInfoCallback & cb, const CGHeroInstance & hero)
	: impl(std::make_unique<Impl>(cb, hero))
{
}

TravelAccessCache::~TravelAccessCache() = default;

TravelAccessQuery & TravelAccessCache::from(const int3 & origin)
{
	const auto region = impl->regionAt(origin);
	auto & active = impl->active;
	const auto entry = std::ranges::find_if(active, [&](const auto & item) { return item.first == region; });
	if(entry == active.end())
	{
		active.emplace_front(std::piecewise_construct, std::forward_as_tuple(region), std::forward_as_tuple(impl->cb, impl->hero, region));
		if(active.size() > impl->maxQueries)
			active.pop_back();
	}
	else
		active.splice(active.begin(), active, entry);
	return active.front().second;
}

bool isTravelDestinationAllowed(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source, const int3 & destination)
{
	TravelAccessQuery query(cb, hero, source);
	return query.isAllowed(destination);
}

bool canLandAfterFly(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & destination)
{
	const auto origin = hero.realmMagicFlightOrigin.value_or(hero.visitablePos());
	TravelAccessQuery query(cb, hero, origin);
	return query.canLand(destination);
}
}

DimensionDoorEffect::DimensionDoorEffect(const CSpell * s, const JsonNode & config)
	: AdventureSpellRangedEffect(config)
	, owner(s)
	, cursor(config["cursor"].String())
	, cursorGuarded(config["cursorGuarded"].String())
	, movementPointsRequired(config["movementPointsRequired"].Integer())
	, movementPointsTaken(config["movementPointsTaken"].Integer())
	, waterLandFailureTakesPoints(config["waterLandFailureTakesPoints"].Bool())
	, exposeFow(config["exposeFow"].Bool())
{
}

int DimensionDoorEffect::getMovementPointsRequired() const
{
	return movementPointsRequired;
}

int DimensionDoorEffect::getMovementPointsTaken() const
{
	return movementPointsTaken;
}

bool DimensionDoorEffect::doesWaterLandFailureTakePoints() const
{
	return waterLandFailureTakesPoints;
}

bool DimensionDoorEffect::doesExposeFogOfWar() const
{
	return exposeFow;
}

std::string DimensionDoorEffect::getCursorForTarget(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	if(!cb->getSettings().getBoolean(EGameSettings::SPELLS_DIMENSION_DOOR_TRIGGERS_GUARDS))
		return cursor;

	// A hidden landing may be invalid or safe; only visible guarded landings need an attack cursor.
	if(!exposeFow && !cb->isVisibleFor(pos, caster->getCasterOwner()))
		return cursor;

	if(!cb->isTileGuardedUnchecked(pos))
		return cursor;

	return cursorGuarded;
}

bool DimensionDoorEffect::canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const
{
	if(!caster->getHeroCaster())
		return false;

	const auto * hero = caster->getHeroCaster();
	const bool realm = hero->castableRealmMagicLevel(owner) > 0;
	if(realm ? hero->movementPointsRemaining() < 300 : hero->movementPointsRemaining() <= movementPointsRequired)
	{
		problem.add(MetaString::createFromTextID("core.genrltxt.125"));
		return false;
	}

	return true;
}

bool DimensionDoorEffect::isValidTargetFrom(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & source, const int3 & destination) const
{
	return isValidTargetFrom(cb, caster, source, destination, nullptr);
}

bool DimensionDoorEffect::isValidTargetFrom(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & source, const int3 & destination, RealmMagic::TravelAccessQuery * access) const
{
	if(const auto * hero = caster->getHeroCaster(); hero && hero->castableRealmMagicLevel(owner) > 0)
	{
		if(source.z != destination.z || source == destination || !cb->isInTheMap(destination)
			|| !RealmMagic::withinRadius(source, destination, std::min(20, hero->getEffectPower(owner))))
			return false;
		const auto * tile = cb->getTileUnchecked(destination);
		return tile && tile->isLand() && !tile->blocked() && !cb->isTileGuardedUnchecked(destination)
			&& (access ? access->isAllowed(destination) : RealmMagic::isTravelDestinationAllowed(*cb, *hero, source, destination));
	}

	if(!AdventureSpellRangedEffect::isValidTargetFrom(cb, caster, source, destination))
		return false;

	const TerrainTile * dest = cb->getTileUnchecked(destination);
	const TerrainTile * curr = cb->getTileUnchecked(source);

	if(!dest)
		return false;

	if(!curr)
		return false;

	if(exposeFow)
	{
		if(!dest->isClear(curr))
			return false;
	}
	else
	{
		if(dest->blocked())
			return false;
	}

	return true;
}

bool DimensionDoorEffect::canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	if(!caster->getHeroCaster())
		return false;

	const auto * hero = caster->getHeroCaster();
	const bool realm = hero->castableRealmMagicLevel(owner) > 0;
	const auto origin = realm ? hero->visitablePos() : hero->getSightCenter();
	if(realm && hero->inBoat())
		return false;
	return isValidTargetFrom(cb, caster, origin, pos);
}

ESpellCastResult DimensionDoorEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	const auto * hero = parameters.caster->getHeroCaster();
	if(hero->castableRealmMagicLevel(owner) > 0)
	{
		const auto origin = hero->visitablePos();
		if(!env->moveHero(hero->id, hero->convertFromVisitablePos(parameters.pos), EMovementMode::DIMENSION_DOOR))
			return ESpellCastResult::CANCEL;
		logGlobal->debug("Realm Dimension Door hero %d from %s to %s radius %d",
			hero->id.getNum(), origin.toString(), parameters.pos.toString(), std::min(20, hero->getEffectPower(owner)));
		SetMovePoints points;
		points.hid = hero->id;
		points.val = std::max<int64_t>(0, int64_t(hero->movementPointsRemaining()) - 300);
		env->apply(points);
		return ESpellCastResult::OK;
	}
	int3 casterPosition = parameters.caster->getHeroCaster()->getSightCenter();
	const TerrainTile * dest = env->getCb()->getTile(parameters.pos);
	const TerrainTile * curr = env->getCb()->getTile(casterPosition);

	if(!dest->isClear(curr))
	{
		InfoWindow iw;
		iw.player = parameters.caster->getCasterOwner();

		// tile is either blocked or not possible to move (e.g. water <-> land)
		if(waterLandFailureTakesPoints)
		{
			// SOD: DD to such "wrong" terrain results in mana and move points spending, but fails to move hero
			iw.text = MetaString::createFromTextID("core.genrltxt.70"); // Dimension Door failed!
			env->apply(iw);
			// no return - resources will be spent
		}
		else
		{
			// HotA: game will show error message without taking mana or move points, even when DD into terra incognita
			iw.text = MetaString::createFromTextID("vcmi.dimensionDoor.seaToLandError");
			env->apply(iw);
			return ESpellCastResult::CANCEL;
		}
	}

	SetMovePoints smp;
	smp.hid = ObjectInstanceID(parameters.caster->getCasterUnitId());
	const int points = movementPointsTaken;
	if(points < static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()))
		smp.val = parameters.caster->getHeroCaster()->movementPointsRemaining() - points;
	else
		smp.val = 0;
	env->apply(smp);

	return ESpellCastResult::OK;
}

void DimensionDoorEffect::endCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	if(parameters.caster->getHeroCaster()->castableRealmMagicLevel(owner) > 0)
		return;
	int3 casterPosition = parameters.caster->getHeroCaster()->getSightCenter();
	const TerrainTile * dest = env->getCb()->getTile(parameters.pos);
	const TerrainTile * curr = env->getCb()->getTile(casterPosition);

	if(dest->isClear(curr))
		env->moveHero(ObjectInstanceID(parameters.caster->getCasterUnitId()), parameters.caster->getHeroCaster()->convertFromVisitablePos(parameters.pos), EMovementMode::DIMENSION_DOOR);
}
