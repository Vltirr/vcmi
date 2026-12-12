#include "StdInc.h"
#include "ManaAlchemyEffect.h"

#include "../CSpell.h"
#include "../Problem.h"
#include "../RealmMagic.h"
#include "../../CPlayerState.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapObjects/CGTownInstance.h"
#include "../../networkPacks/PacksForClient.h"

ManaAlchemyEffect::ManaAlchemyEffect(const CSpell * spell) : owner(spell)
{
}

const CGTownInstance * ManaAlchemyEffect::destination(const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	const auto * hero = caster->getHeroCaster();
	if(!hero || !pos.isValid())
		return nullptr;
	for(const auto * town : cb->getPlayerState(hero->getOwner())->getTowns())
		if(town->visitablePos() == pos && town->hallLevel() >= 0
			&& hero->visitablePos().z == pos.z
			&& RealmMagic::withinRadius(hero->visitablePos(), pos, 5LL + hero->getEffectPower(owner)))
			return town;
	return nullptr;
}

bool ManaAlchemyEffect::canBeCastImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster) const
{
	const auto * hero = caster->getHeroCaster();
	if(!hero || !cb->getSettings().getBoolean(EGameSettings::SPELLS_REALM_MAGIC)
		|| hero->castableRealmMagicLevel(owner) < 1 || !hero->canCastThisSpell(owner))
		return false;
	const auto * player = cb->getPlayerState(hero->getOwner());
	const auto cooldowns = player->getBonuses(Selector::type()(BonusType::SPELL_CAST_COUNTER)
		.And(Selector::source(BonusSource::SPELL_EFFECT, BonusSourceID(owner->id))));
	if(!cooldowns->empty())
	{
		auto message = MetaString::createFromTextID("vcmi.realmMagic.manaAlchemy.cooldown");
		message.replaceNumber(cooldowns->front()->turnsRemain);
		problem.add(std::move(message));
		return false;
	}
	for(const auto * town : player->getTowns())
		if(destination(cb, caster, town->visitablePos()))
			return true;
	problem.add(MetaString::createFromTextID("vcmi.realmMagic.manaAlchemy.noTown"));
	return false;
}

bool ManaAlchemyEffect::canBeCastAtImpl(spells::Problem & problem, const IGameInfoCallback * cb, const spells::Caster * caster, const int3 & pos) const
{
	return canBeCastImpl(problem, cb, caster) && (!pos.isValid() || destination(cb, caster, pos));
}

ESpellCastResult ManaAlchemyEffect::beginCast(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters, const AdventureSpellMechanics &) const
{
	spells::detail::ProblemImpl problem;
	if(!canBeCastAtImpl(problem, env->getCb(), parameters.caster, parameters.pos))
		return ESpellCastResult::CANCEL;
	if(parameters.pos.isValid())
		return ESpellCastResult::OK;
	MapObjectSelectDialog request;
	request.player = parameters.caster->getCasterOwner();
	request.title.appendName(owner->id);
	request.description.appendTextID("vcmi.realmMagic.manaAlchemy.selectTown");
	request.icon = Component(ComponentType::SPELL, owner->id);
	for(const auto * town : env->getCb()->getPlayerState(request.player)->getTowns())
		if(destination(env->getCb(), parameters.caster, town->visitablePos()))
			request.objects.push_back(town->id);
	env->askToSelectTown(request, owner->id, parameters.caster->getHeroCaster()->id);
	return ESpellCastResult::PENDING;
}

ESpellCastResult ManaAlchemyEffect::applyAdventureEffects(SpellCastEnvironment * env, const AdventureSpellCastParameters & parameters) const
{
	spells::detail::ProblemImpl problem;
	const auto * hero = parameters.caster->getHeroCaster();
	const auto * town = destination(env->getCb(), parameters.caster, parameters.pos);
	if(!hero || !town || hero->mana < hero->getSpellCost(owner)
		|| !canBeCastImpl(problem, env->getCb(), hero))
		return ESpellCastResult::CANCEL;
	Bonus production(BonusDuration::N_DAYS, BonusType::TOWN_HALL_INCOME_PERCENT, BonusSource::SPELL_EFFECT,
		static_cast<int>(std::min<int64_t>(25, 5LL + 2LL * hero->getEffectPower(owner))), BonusSourceID(owner->id));
	production.turnsRemain = 3;
	logGlobal->debug("Mana Alchemy hero %d town %d day %d mana %d percent %d",
		hero->id.getNum(), town->id.getNum(), env->getCb()->getCalendar().getCurrentDay(), hero->getSpellCost(owner), production.val);
	GiveBonus townEffect(GiveBonus::ETarget::OBJECT, town->id, production);
	env->apply(townEffect);
	Bonus cooldown(BonusDuration::N_DAYS, BonusType::SPELL_CAST_COUNTER, BonusSource::SPELL_EFFECT, 1, BonusSourceID(owner->id));
	cooldown.turnsRemain = 7;
	GiveBonus kingdomCooldown(GiveBonus::ETarget::PLAYER, hero->getOwner(), cooldown);
	env->apply(kingdomCooldown);
	return ESpellCastResult::OK;
}
