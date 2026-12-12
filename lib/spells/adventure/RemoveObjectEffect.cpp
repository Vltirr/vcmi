/*
 * RemoveObjectEffect.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "RemoveObjectEffect.h"

#include "../CSpell.h"
#include "../RealmMagic.h"

#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapping/CMap.h"
#include "../../networkPacks/PacksForClient.h"
#include "../../modding/LibraryLoadContext.h"

RemoveObjectEffect::RemoveObjectEffect(LibraryLoadContext & context, const CSpell * s, const JsonNode & config)
	: AdventureSpellRangedEffect(config)
	, owner(s)
	, failMessage(MetaString::createFromTextID("core.genrltxt.337")) //%s tried to scuttle the boat, but failed
	, cursor(config["cursor"].String())
{
	for(const auto & objectNode : config["objects"].Struct())
	{
		if(objectNode.second.Bool())
		{
			context.resolver.requestIdentifier(objectNode.second.getModScope(), "object", objectNode.first, [this](si32 index)
			{
				removedObjects.push_back(MapObjectID(index));
			});
		}
	}
}

std::string RemoveObjectEffect::getCursorForTarget(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	return cursor;
}

bool RemoveObjectEffect::canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	const auto * hero = caster->getHeroCaster();
	const bool realm = hero && hero->castableRealmMagicLevel(owner) > 0 && owner->getJsonKey() == "core:scuttleBoat";
	if(realm)
	{
		const auto origin = hero->visitablePos();
		const auto radius = std::min<int64_t>(25, 2LL * hero->getEffectPower(owner));
		if(origin.z != pos.z || !cb->isInTheMap(pos) || !cb->isVisibleFor(pos, caster->getCasterOwner()) || !RealmMagic::withinRadius(origin, pos, radius))
			return false;
	}
	else if (!isTargetInRange(cb, caster, pos))
		return false;

	const TerrainTile * t = cb->getTileUnchecked(pos);
	if(!t || t->visitableObjects.empty())
		return false;

	const CGObjectInstance * topObject = cb->getObj(t->visitableObjects.back());

	return topObject && vstd::contains(removedObjects, topObject->ID);
}

ESpellCastResult RemoveObjectEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	const auto schoolLevel = parameters.caster->getSpellSchoolLevel(owner);
	//check if spell works at all
	const auto * hero = parameters.caster->getHeroCaster();
	const bool realm = hero && hero->castableRealmMagicLevel(owner) > 0 && owner->getJsonKey() == "core:scuttleBoat";
	if(!realm && env->getRNG()->nextInt(0, 99) >= owner->getLevelPower(schoolLevel)) //power is % chance of success
	{
		InfoWindow iw;
		iw.player = parameters.caster->getCasterOwner();
		iw.text = failMessage;
		iw.text.replaceTextID(parameters.caster->getCasterNameTextID());
		env->apply(iw);
		return ESpellCastResult::OK;
	}

	const TerrainTile & t = env->getMap()->getTile(parameters.pos);

	RemoveObject ro;
	ro.initiator = parameters.caster->getCasterOwner();
	ro.objectID = t.visitableObjects.back();
	env->apply(ro);
	return ESpellCastResult::OK;
}
