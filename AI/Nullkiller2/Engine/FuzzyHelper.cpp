/*
 * FuzzyHelper.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
*/
#include "../StdInc.h"
#include "FuzzyHelper.h"

#include "../Goals/Goals.h"
#include "Nullkiller.h"

#include "../../../lib/mapObjectConstructors/AObjectTypeHandler.h"
#include "../../../lib/mapObjectConstructors/CObjectClassesHandler.h"
#include "../../../lib/gameState/InfoAboutArmy.h"
#include "../../../lib/IGameSettings.h"
#include "../../../lib/spells/CSpellHandler.h"

namespace NK2AI
{

ui64 FuzzyHelper::evaluateDanger(const int3 & tile, const CGHeroInstance * visitor, bool checkGuards)
{
	auto cb = aiNk->cc.get();
	const TerrainTile * t = cb->tryGetTile(tile);
	if(!t) //we can know about guard but can't check its tile (the edge of fow)
		return 190000000; //MUCH

	ui64 objectDanger = 0;
	ui64 guardDanger = 0;
	const auto * visions = visitor && cb->getSettings().getBoolean(EGameSettings::SPELLS_REALM_MAGIC)
		? LIBRARY->spells()->getByName("core:visions") : nullptr;
	const bool realmScouting = visions && visitor->learnedRealmMagicLevel(visions->getId()) > 0;
	auto estimateGuard = [&](const CGObjectInstance * object) -> ui64
	{
		const auto estimate = evaluateDanger(object);
		if(!realmScouting || object->ID != Obj::MONSTER || visitor->hasRealmVisions(object, BonusCustomSubtype::visionsMonsters))
			return estimate;

		const auto * army = dynamic_cast<const CArmedInstance *>(object);
		if(!army)
			return estimate;
		const auto exactStrength = army->getArmyStrength();
		if(exactStrength == 0)
			return estimate;
		const ArmyDescriptor visibleArmy(army, false);
		return static_cast<ui64>(estimate * (static_cast<double>(std::max(0, visibleArmy.getStrength())) / exactStrength));
	};

	auto visitableObjects = cb->getVisitableObjs(tile);
	// in some scenarios hero happens to be "under" the object (eg town). Then we consider ONLY the hero.
	if(vstd::contains_if(visitableObjects, objWithID<Obj::HERO>))
	{
		vstd::erase_if(visitableObjects, [](const CGObjectInstance * obj) -> bool
		{
				return !objWithID<Obj::HERO>(obj);
		});
	}

	if(const CGObjectInstance * dangerousObject = vstd::backOrNull(visitableObjects))
	{
		objectDanger = estimateGuard(dangerousObject);

		if(objWithID<Obj::HERO>(dangerousObject))
		{
			auto hero = dynamic_cast<const CGHeroInstance *>(dangerousObject);

			if(hero->getVisitedTown() && !hero->getVisitedTown()->getGarrisonHero())
			{
				objectDanger += evaluateDanger(hero->getVisitedTown());
			}
			objectDanger *= aiNk->heroManager->getFightingStrengthCached(hero);
		}
		if (objWithID<Obj::TOWN>(dangerousObject))
		{
			auto town = dynamic_cast<const CGTownInstance*>(dangerousObject);
			auto hero = town->getGarrisonHero();

			if (hero)
				objectDanger *= aiNk->heroManager->getFightingStrengthCached(hero);
		}

		if(dangerousObject->ID == Obj::SUBTERRANEAN_GATE)
		{
			//check guard on the other side of the gate
			auto it = aiNk->memory->knownSubterraneanGates.find(dangerousObject);
			// exit may be hidden again after it was seen, e.g. by Cover of Darkness
			if(it != aiNk->memory->knownSubterraneanGates.end() && cb->isVisible(it->second->visitablePos()))
			{
				auto guards = cb->getGuardingCreatures(it->second->visitablePos());

				for(auto cre : guards)
					vstd::amax(guardDanger, estimateGuard(cre));
			}
		}
	}

	if(checkGuards)
	{
		auto guards = cb->getGuardingCreatures(tile);
		for(auto cre : guards)
			vstd::amax(guardDanger, estimateGuard(cre)); //we are interested in strongest monster around
	}

	//TODO mozna odwiedzic blockvis nie ruszajac straznika
	return std::max(objectDanger, guardDanger);
}

ui64 FuzzyHelper::evaluateDanger(const CGObjectInstance * obj)
{
	auto cb = aiNk->cc.get();

	if(obj->tempOwner.isValidPlayer() && cb->getPlayerRelations(obj->tempOwner, aiNk->playerID) != PlayerRelations::ENEMIES) //owned or allied objects don't pose any threat
		return 0;

	switch(obj->ID)
	{
	case Obj::TOWN:
	{
		const CGTownInstance * town = dynamic_cast<const CGTownInstance *>(obj);
		auto danger = town->getUpperArmy()->estimateCombatValue();

		if(danger || town->getVisitingHero())
		{
			auto fortLevel = town->fortLevel();

			if (fortLevel == CGTownInstance::EFortLevel::CASTLE)
				danger += 10000;
			else if(fortLevel == CGTownInstance::EFortLevel::CITADEL)
				danger += 4000;
		}

		return danger;
	}

	case Obj::HERO:
	{
		const CGHeroInstance * hero = dynamic_cast<const CGHeroInstance *>(obj);
		return getHeroArmyStrengthWithCommander(hero, hero);
	}

	case Obj::ARTIFACT:
	case Obj::RESOURCE:
	{
		if(!vstd::contains(aiNk->memory->alreadyVisited, obj->id))
			return 0;
		[[fallthrough]];
	}
	default:
	{
		const CArmedInstance * a = dynamic_cast<const CArmedInstance *>(obj);
		if (a)
			return a->estimateCombatValue();
		else
			return 0;
	}
	}
}
}
