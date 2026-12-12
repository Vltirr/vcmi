#pragma once

#include "AdventureSpellEffect.h"

class CSpell;
class CGTownInstance;

class DLL_LINKAGE ManaAlchemyEffect final : public IAdventureSpellEffect
{
	const CSpell * owner;
	const CGTownInstance * destination(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const;
public:
	explicit ManaAlchemyEffect(const CSpell * spell);
	bool canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const override;
	bool canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const override;
	ESpellCastResult beginCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const AdventureSpellMechanics & mechanics) const override;
	ESpellCastResult applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const override;
};
