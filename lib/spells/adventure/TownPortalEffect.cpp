/*
 * TownPortalEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "TownPortalEffect.h"

#include "TownRelatedAdventureSpellEffect.h"
#include "../CSpell.h"
#include "../RealmMagic.h"

#include "../../CPlayerState.h"
#include "../../IGameSettings.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapObjects/CGTownInstance.h"
#include "../../mapping/CMap.h"
#include "../../networkPacks/PacksForClient.h"

namespace
{
bool hasFreeHeroSlot(const CGTownInstance & town)
{
	return !town.getVisitingHero() || !town.getGarrisonHero();
}
}

TownPortalEffect::TownPortalEffect(const CSpell * s, const JsonNode & config)
	: TownRelatedAdventureSpellEffect(s, config["allowTownSelection"].Bool(), config["skipOccupiedTowns"].Bool())
	, movementPointsRequired(config["movementPointsRequired"].Integer())
	, movementPointsTaken(config["movementPointsTaken"].Integer())
{
}

bool TownPortalEffect::shouldOfferTownInDialog(const CGTownInstance * town) const
{
	return town->getVisitingHero() == nullptr;
}

const CGTownInstance * TownPortalEffect::realmDestination(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	const auto * hero = parameters.caster->getHeroCaster();
	const auto level = hero->castableRealmMagicLevel(owner);
	const auto origin = hero->visitablePos();
	const auto power = hero->getEffectPower(owner);
	const auto radius = RealmMagic::townPortalRadius(level, power);
	const CGTownInstance * destination = nullptr;
	for(const auto & color : env->getCb()->getPlayerTeam(hero->getOwner())->players)
		for(const auto * town : env->getCb()->getPlayerState(color)->getTowns())
		{
			const auto pos = town->visitablePos();
			if(pos == origin || !RealmMagic::withinRadius(origin, pos, radius, RealmMagic::townPortalPlanePenalty))
				continue;
			if(level == 4)
			{
				if(pos == parameters.pos)
					return town;
				continue;
			}
			const auto comparison = destination ? RealmMagic::comparePortalDistance(origin, pos, destination->visitablePos()) : -1;
			if(comparison < 0 || (comparison == 0 && town->id < destination->id))
				destination = town;
		}
	return destination;
}

ESpellCastResult TownPortalEffect::beginCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const AdventureSpellMechanics & mechanics) const
{
	const auto * hero = parameters.caster->getHeroCaster();
	const auto level = hero ? hero->castableRealmMagicLevel(owner) : 0;
	if(level == 0)
		return TownRelatedAdventureSpellEffect::beginCast(env, parameters, mechanics);

	if(hero->movementPointsRemaining() < 300)
	{
		InfoWindow iw;
		iw.player = hero->getOwner();
		iw.text.appendTextID("core.genrltxt.125");
		env->apply(iw);
		return ESpellCastResult::CANCEL;
	}
	if(level == 4 && !parameters.pos.isValid())
	{
		MapObjectSelectDialog request;
		request.player = hero->getOwner();
		configureDialogTitleAndDescription(request.title, request.description);
		request.icon = Component(ComponentType::SPELL, owner->id);
		const auto origin = hero->visitablePos();
		const auto radius = RealmMagic::townPortalRadius(level, hero->getEffectPower(owner));
		for(const auto & color : env->getCb()->getPlayerTeam(hero->getOwner())->players)
			for(const auto * town : env->getCb()->getPlayerState(color)->getTowns())
				if(town->visitablePos() != origin && hasFreeHeroSlot(*town)
					&& RealmMagic::withinRadius(origin, town->visitablePos(), radius, RealmMagic::townPortalPlanePenalty))
					request.objects.push_back(town->id);
		if(request.objects.empty())
			return onNoTownToSelect(env, parameters);
		env->askToSelectTown(request, owner->id, hero->id);
		return ESpellCastResult::PENDING;
	}

	const auto * destination = realmDestination(env, parameters);
	if(!destination)
		return onNoTownToSelect(env, parameters);
	if(!hasFreeHeroSlot(*destination))
	{
		InfoWindow iw;
		iw.player = hero->getOwner();
		iw.text.appendTextID("core.genrltxt.123");
		env->apply(iw);
		return ESpellCastResult::CANCEL;
	}
	return ESpellCastResult::OK;
}

void TownPortalEffect::configureDialogTitleAndDescription(MetaString & title, MetaString & description) const
{
	title.appendTextID("core.jktext.40");
	description.appendTextID("core.jktext.41");
}

ESpellCastResult TownPortalEffect::beginCastExtraChecks(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const std::vector<const CGTownInstance *> &) const
{
	if(static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()) < movementPointsTaken)
	{
		InfoWindow iw;
		iw.player = parameters.caster->getCasterOwner();
		iw.text.appendTextID("core.genrltxt.125");
		env->apply(iw);
		return ESpellCastResult::CANCEL;
	}

	return ESpellCastResult::OK;
}

ESpellCastResult TownPortalEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	if(const auto * hero = parameters.caster->getHeroCaster(); hero && hero->castableRealmMagicLevel(owner) > 0)
	{
		const auto * destination = realmDestination(env, parameters);
		if(hero->movementPointsRemaining() < 300 || hero->mana < hero->getSpellCost(owner)
			|| !destination || !hasFreeHeroSlot(*destination))
			return ESpellCastResult::CANCEL;

		const auto mode = destination->getVisitingHero() ? EMovementMode::TOWN_PORTAL_GARRISON : EMovementMode::TOWN_PORTAL;
		if(!env->moveHero(hero->id, hero->convertFromVisitablePos(destination->visitablePos()), mode))
			return ESpellCastResult::CANCEL;

		SetMovePoints movePoints;
		movePoints.hid = hero->id;
		movePoints.val = std::max<int64_t>(0, int64_t(hero->movementPointsRemaining()) - 300);
		env->apply(movePoints);
		return ESpellCastResult::OK;
	}
	const CGTownInstance * destination = nullptr;

	if(!parameters.caster->getHeroCaster())
	{
		env->complain("Not a hero caster!");
		return ESpellCastResult::ERROR;
	}

	if(!allowTownSelection)
	{
		std::vector<const CGTownInstance *> pool = getPlayerTeamTowns(env, parameters);
		destination = findNearestTown(parameters, pool);

		if(nullptr == destination)
			return ESpellCastResult::ERROR;

		if(static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()) < movementPointsRequired)
			return ESpellCastResult::ERROR;

		if(destination->getVisitingHero())
		{
			InfoWindow iw;
			iw.player = parameters.caster->getCasterOwner();
			iw.text.appendTextID("core.genrltxt.123");
			env->apply(iw);
			return ESpellCastResult::CANCEL;
		}
	}
	else if(env->getMap()->isInTheMap(parameters.pos))
	{
		const TerrainTile & tile = env->getMap()->getTile(parameters.pos);

		ObjectInstanceID topObjID = tile.topVisitableObj(false);
		const CGObjectInstance * topObj = env->getMap()->getObject(topObjID);

		if(!topObj)
		{
			env->complain("Destination tile is not visitable" + parameters.pos.toString());
			return ESpellCastResult::ERROR;
		}
		else if(topObj->ID == Obj::HERO)
		{
			env->complain("Can't teleport to occupied town at " + parameters.pos.toString());
			return ESpellCastResult::ERROR;
		}
		else if(topObj->ID != Obj::TOWN)
		{
			env->complain("No town at destination tile " + parameters.pos.toString());
			return ESpellCastResult::ERROR;
		}

		destination = dynamic_cast<const CGTownInstance *>(topObj);

		if(nullptr == destination)
		{
			env->complain("[Internal error] invalid town object at " + parameters.pos.toString());
			return ESpellCastResult::ERROR;
		}

		const auto relations = env->getCb()->getPlayerRelations(destination->tempOwner, parameters.caster->getCasterOwner());

		if(relations == PlayerRelations::ENEMIES)
		{
			env->complain("Can't teleport to enemy!");
			return ESpellCastResult::ERROR;
		}

		if(static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()) < movementPointsRequired)
		{
			env->complain("This hero has not enough movement points!");
			return ESpellCastResult::ERROR;
		}

		if(destination->getVisitingHero())
		{
			env->complain("[Internal error] Can't teleport to occupied town");
			return ESpellCastResult::ERROR;
		}
	}
	else
	{
		env->complain("Invalid destination tile");
		return ESpellCastResult::ERROR;
	}

	const TerrainTile & from = env->getMap()->getTile(parameters.caster->getHeroCaster()->visitablePos());
	const TerrainTile & dest = env->getMap()->getTile(destination->visitablePos());

	if(!dest.entrableTerrain(&from))
	{
		InfoWindow iw;
		iw.player = parameters.caster->getCasterOwner();
		iw.text.appendTextID("core.genrltxt.135");
		env->apply(iw);
		return ESpellCastResult::ERROR;
	}

	return ESpellCastResult::OK;
}

void TownPortalEffect::endCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	if(const auto * hero = parameters.caster->getHeroCaster(); hero && hero->castableRealmMagicLevel(owner) > 0)
		return;
	const CGTownInstance * destination = nullptr;

	if(!allowTownSelection)
	{
		std::vector<const CGTownInstance *> pool = getPlayerTeamTowns(env, parameters);
		destination = findNearestTown(parameters, pool);
	}
	else
	{
		const TerrainTile & tile = env->getMap()->getTile(parameters.pos);
		ObjectInstanceID topObjID = tile.topVisitableObj(false);
		const CGObjectInstance * topObj = env->getMap()->getObject(topObjID);

		destination = dynamic_cast<const CGTownInstance *>(topObj);
	}

	if(env->moveHero(ObjectInstanceID(parameters.caster->getCasterUnitId()), parameters.caster->getHeroCaster()->convertFromVisitablePos(destination->visitablePos()), EMovementMode::TOWN_PORTAL))
	{
		SetMovePoints smp;
		smp.hid = ObjectInstanceID(parameters.caster->getCasterUnitId());
		if(movementPointsTaken < static_cast<int>(parameters.caster->getHeroCaster()->movementPointsRemaining()))
			smp.val = parameters.caster->getHeroCaster()->movementPointsRemaining() - movementPointsTaken;
		else
			smp.val = 0;
		env->apply(smp);
	}
}
