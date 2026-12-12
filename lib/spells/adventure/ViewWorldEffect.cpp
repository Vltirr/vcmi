/*
 * ViewWorldEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "ViewWorldEffect.h"

#include "../CSpell.h"
#include "../RealmMagic.h"

#include "../../CPlayerState.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapping/CMap.h"
#include "../../modding/LibraryLoadContext.h"
#include "../../networkPacks/PacksForClient.h"

ViewWorldEffect::ViewWorldEffect(LibraryLoadContext & context, const CSpell * s, const JsonNode & config)
	: owner(s)
{
	showTerrain = config["showTerrain"].Bool();

	for(const auto & objectNode : config["objects"].Struct())
	{
		if(objectNode.second.Bool())
		{
			context.resolver.requestIdentifier(objectNode.second.getModScope(), "object", objectNode.first, [this](si32 index)
			{
				filteredObjects.push_back(MapObjectID(index));
			});
		}
	}
}

ESpellCastResult ViewWorldEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	ShowWorldViewEx pack;

	pack.player = parameters.caster->getCasterOwner();
	pack.showTerrain = showTerrain;

	const auto * hero = parameters.caster->getHeroCaster();
	const int level = hero ? hero->castableRealmMagicLevel(owner) : 0;
	if(level > 0 && (owner->getJsonKey() == "core:viewAir" || owner->getJsonKey() == "core:viewEarth"))
	{
		const bool earth = owner->getJsonKey() == "core:viewEarth";
		const auto origin = hero->visitablePos();
		const int64_t power = hero->getEffectPower(owner);
		const int64_t radius = level == 1 ? 10 + 5 * power : 10 * power;
		pack.showTerrain = earth;
		pack.terrainCenter = origin;
		pack.terrainRadius = radius;
		for(const auto & obj : env->getMap()->getObjects())
		{
			if(!obj || !RealmMagic::withinRadius(origin, obj->visitablePos(), radius))
				continue;

			if(earth && (obj->ID == Obj::RESOURCE || obj->ID == Obj::MINE || obj->ID == Obj::ABANDONED_MINE))
				pack.objectPositions.emplace_back(obj);
			if(!earth && (obj->ID == Obj::ARTIFACT || obj->ID == Obj::TOWN))
				pack.objectPositions.emplace_back(obj);
			if(!earth && level == 3 && obj->ID == Obj::HERO)
			{
				const auto * observed = dynamic_cast<const CGHeroInstance *>(obj);
				if(observed && env->getCb()->getPlayerRelations(pack.player, observed->getOwner()) == PlayerRelations::ENEMIES
					&& (!observed->hasBonusOfType(BonusType::DISGUISED)
						|| env->getCb()->isVisibleFor(observed->visitablePos(), pack.player)))
					pack.objectPositions.emplace_back(obj);
			}
		}
		env->apply(pack);
		return ESpellCastResult::OK;
	}

	const auto & fowMap = env->getCb()->getPlayerTeam(parameters.caster->getCasterOwner())->fogOfWarMap;

	for(const auto & obj : env->getMap()->getObjects())
	{
		//deleted object remain as empty pointer
		if(obj && vstd::contains(filteredObjects, obj->ID))
		{
			ObjectPosInfo posInfo(obj);

			if(fowMap[posInfo.pos] == 0)
				pack.objectPositions.push_back(posInfo);
		}
	}

	env->apply(pack);

	return ESpellCastResult::OK;
}
