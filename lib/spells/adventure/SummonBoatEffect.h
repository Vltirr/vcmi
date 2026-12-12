/*
 * SummonBoatEffect.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "AdventureSpellEffect.h"

class CGBoat;
class CGHeroInstance;

class SummonBoatEffect final : public IAdventureSpellEffect
{
	const CSpell * owner;
	BoatId createdBoat = BoatId::NONE;
	bool useExistingBoat;

public:
	SummonBoatEffect(LibraryLoadContext & context, const CSpell * s, const JsonNode & config);

	bool canCreateNewBoat() const;
	int getSuccessChance(const spells::Caster * caster) const;
	bool isRealmBoatCandidate(const CGHeroInstance & hero, const int3 & origin, const CGBoat & boat) const;

private:
	bool canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const final;
	ESpellCastResult applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const final;
};
