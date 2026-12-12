/*
 * SharedMageGuildsTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleTestFixture.h"
#include "mock/TinyH3MBuilder.h"
#include "../../../lib/CPlayerState.h"
#include "../../../lib/GameSettings.h"
#include "../../../lib/GameLibrary.h"
#include "../../../lib/callback/CCallback.h"
#include "../../../lib/filesystem/Filesystem.h"
#include "../../../lib/gameState/InfoAboutArmy.h"
#include "../../../lib/modding/CModHandler.h"
#include "../../../lib/mapObjects/CGHeroInstance.h"
#include "../../../lib/mapObjects/CGTownInstance.h"
#include "../../../lib/networkPacks/PacksForClient.h"
#include "../../../lib/spells/CSpell.h"
#include "../../../server/CGameHandler.h"
#include "../../../lib/serializer/CMemorySerializer.h"
#include "../../../lib/spells/RealmMagic.h"
#include "../../../lib/spells/Problem.h"
#include "../../../lib/spells/ISpellMechanics.h"
#include "../../../lib/texts/TextLocalizationContainer.h"
#include "../../../lib/spells/adventure/DimensionDoorEffect.h"
#include "../../../lib/spells/adventure/ManaAlchemyEffect.h"
#include "../../../server/ServerSpellCastEnvironment.h"
#include "../../../lib/spells/CSpellHandler.h"
#include "../../../lib/modding/LibraryLoadContext.h"
#include "../../../lib/bonuses/BonusParameters.h"
#include "../../../lib/bonuses/Propagators.h"
#include "../../../lib/bonuses/Updaters.h"
#include "../../../lib/bonuses/Limiters.h"

#include <cstdlib>
#include <chrono>
#include <vcmi/spells/Service.h>

namespace
{
class ArchiveGameServer : public RecordingGameServer
{
public:
	std::vector<InfoWindow> notices;
	std::vector<ShowWorldViewEx> worldViews;
	void applyPack(CPackForClient & pack) override
	{
		if(const auto * notice = dynamic_cast<InfoWindow *>(&pack))
			notices.push_back(*notice);
		if(const auto * view = dynamic_cast<ShowWorldViewEx *>(&pack))
			worldViews.push_back(*view);
		RecordingGameServer::applyPack(pack);
	}
};

class SharedMageGuildsTest : public BattleTestFixture
{
public:
	ArchiveGameServer archiveServer;
	CGTownInstance * local = nullptr;
	CGTownInstance * remote = nullptr;
	CGTownInstance * enemy = nullptr;
	void SetUp() override
	{
		BattleTestFixture::SetUp();
		overrideSettingBeforeInit(EGameSettings::TOWNS_SHARED_MAGE_GUILDS, true);
		overrideSettingBeforeInit(EGameSettings::SPELLS_LEARN_NOW_CAST_LATER, true);
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false).playerActive(PlayerColor(0)).playerActive(PlayerColor(1))
			.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0)).heroGarrison({{CreatureID(0), 1}})
			.hero({7, 7, 0}, HeroTypeID(1), PlayerColor(1)).heroGarrison({{CreatureID(0), 1}})
			.town({12, 12, 0}, FactionID::CASTLE, PlayerColor(0))
			.town({20, 20, 0}, FactionID::TOWER, PlayerColor(0))
			.town({28, 28, 0}, FactionID::CONFLUX, PlayerColor(1));
		startWithMap(std::move(builder));
		archiveServer.gameState = gameState();
		gameHandler = std::make_shared<CGameHandler>(archiveServer, gameState());
		attackerSideHero = findHeroByOwner(PlayerColor(0));
		defenderSideHero = findHeroByOwner(PlayerColor(1));
		giveArtifact(attackerSideHero, ArtifactID::SPELLBOOK, ArtifactPosition::SPELLBOOK);
		attackerSideHero->removeAllSpells();
		attackerSideHero->setSecSkillLevel(SecondarySkill::WISDOM, 0, ChangeValueMode::ABSOLUTE);
		auto towns = findAll<CGTownInstance>();
		local = towns.at(0);
		remote = towns.at(1);
		enemy = towns.at(2);
		for(auto * town : towns)
		{
			town->removeAllBuildings();
			town->addBuilding(BuildingID::MAGES_GUILD_1);
			town->spells.assign(GameConstants::SPELL_LEVELS, {});
		}
		local->spells.at(0) = {SpellID::MAGIC_ARROW};
		remote->addBuilding(BuildingID::MAGES_GUILD_5);
		remote->spells.at(0) = {SpellID::MAGIC_ARROW, SpellID::HASTE};
		remote->spells.at(4) = {SpellID::IMPLOSION};
		enemy->spells.at(0) = {SpellID::SLOW};
	}
};

class RealmTravelReachabilityTest : public TinyMapGameTest
{
protected:
	Services * gameServices() override { return LIBRARY; }
	void revealMap()
	{
		for(auto & [id, team] : gameState()->teams)
			std::fill(team.fogOfWarMap.begin(), team.fogOfWarMap.end(), 1);
	}
	void expectBothSpells(const int3 & destination, bool allowed)
	{
		auto * hero = findHeroByOwner(PlayerColor(0));
		map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
		JsonNode catalog;
		catalog["core:dimensionDoor"]["5"]["heroLevel"].Integer() = 22;
		catalog["core:dimensionDoor"]["5"]["price"].Integer() = 100;
		catalog["core:dimensionDoor"]["5"]["mana"].Integer() = 150;
		map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
		hero->level = 22;
		hero->learnRealmMagicVersion(SpellID(8), 5);
		hero->setPrimarySkill(PrimarySkill::SPELL_POWER, 20, ChangeValueMode::ABSOLUTE);
		const DimensionDoorEffect door(SpellID(8).toSpell(), JsonNode());
		EXPECT_EQ(RealmMagic::isTravelDestinationAllowed(*gameState(), *hero, hero->visitablePos(), destination), allowed);
		EXPECT_EQ(RealmMagic::canLandAfterFly(*gameState(), *hero, destination), allowed);
		EXPECT_EQ(door.isValidTargetFrom(gameState().get(), hero, hero->visitablePos(), destination), allowed);
	}
};

class ManaAlchemySpellHandler : public CSpellHandler
{
public:
	using CSpellHandler::loadFromJson;
};

class TownSelectionEnvironment : public ServerSpellCastEnvironment
{
public:
	std::vector<ObjectInstanceID> offered;
	explicit TownSelectionEnvironment(CGameHandler * handler) : ServerSpellCastEnvironment(handler) {}
	void askToSelectTown(const MapObjectSelectDialog & request, SpellID, ObjectInstanceID) override
	{
		offered = request.objects;
	}
};

class ManaAlchemyTest : public SharedMageGuildsTest
{
protected:
	std::shared_ptr<CSpell> ownedSpell;
	const CSpell * spell = nullptr;
	void SetUp() override
	{
		SharedMageGuildsTest::SetUp();
		JsonNode definition;
		definition["name"].String() = "Mana Alchemy test spell";
		definition["type"].String() = "adventure";
		definition["targetType"].String() = "NO_TARGET";
		definition["flags"]["positive"].Bool() = true;
		definition["level"].Integer() = 1;
		for(const auto * level : {"none", "basic", "advanced", "expert"})
		{
			definition["levels"][level]["cost"].Integer() = 30;
			definition["levels"][level]["range"].String() = "X";
			definition["levels"][level]["adventureEffect"]["type"].String() = "manaAlchemy";
		}
		LibraryLoadContext context(*LIBRARY);
		ManaAlchemySpellHandler handler;
		ownedSpell = handler.loadFromJson(context, "core", definition, "manaAlchemyTest", 5);
		handler.objects.push_back(ownedSpell);
		handler.afterLoadFinalization(context);
		spell = ownedSpell.get();
		map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
		JsonNode catalog;
		catalog["core:viewAir"]["1"]["heroLevel"].Integer() = 3;
		catalog["core:viewAir"]["1"]["price"].Integer() = 40;
		catalog["core:viewAir"]["1"]["mana"].Integer() = 30;
		catalog["core:manaAlchemyTest"] = catalog["core:viewAir"];
		map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
		attackerSideHero->level = 3;
		defenderSideHero->level = 3;
		attackerSideHero->learnRealmMagicVersion(spell->id, 1);
		defenderSideHero->learnRealmMagicVersion(spell->id, 1);
		giveArtifact(defenderSideHero, ArtifactID::SPELLBOOK, ArtifactPosition::SPELLBOOK);
		attackerSideHero->setPrimarySkill(PrimarySkill::SPELL_POWER, 5, ChangeValueMode::ABSOLUTE);
		attackerSideHero->mana = 200;
		defenderSideHero->mana = 200;
		attackerSideHero->pos = local->visitablePos() + int3(3, 0, 0) + attackerSideHero->getVisitableOffset();
		local->addBuilding(BuildingID::VILLAGE_HALL);
		remote->addBuilding(BuildingID::VILLAGE_HALL);
		enemy->addBuilding(BuildingID::VILLAGE_HALL);
	}
	ESpellCastResult cast(CGHeroInstance * hero, CGTownInstance * town)
	{
		ServerSpellCastEnvironment environment(gameHandler.get());
		AdventureSpellCastParameters parameters;
		parameters.caster = hero;
		parameters.pos = town->visitablePos();
		return spell->adventureCast(&environment, parameters) ? ESpellCastResult::OK : ESpellCastResult::CANCEL;
	}
	bool available(CGHeroInstance * hero)
	{
		spells::detail::ProblemImpl problem;
		return ManaAlchemyEffect(spell).canBeCastImpl(problem, gameState().get(), hero);
	}
	void nextDay()
	{
		NewTurn turn;
		turn.day = gameState()->day + 1;
		for(const auto & [color, player] : gameState()->players)
			for(const auto * town : player.getTowns())
				turn.playerIncome[color] += town->dailyIncome();
		gameHandler->sendAndApply(turn);
	}
};

TEST_F(ManaAlchemyTest, ThreeCollectionsUseTheCurrentHallAndFixedCastPower)
{
	const auto base = local->dailyIncome()[EGameResID::GOLD];
	ASSERT_EQ(cast(attackerSideHero, local), ESpellCastResult::OK);
	EXPECT_EQ(attackerSideHero->mana, 170);
	EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], base * 115 / 100);
	attackerSideHero->setPrimarySkill(PrimarySkill::SPELL_POWER, 30, ChangeValueMode::ABSOLUTE);
	int collections = 0;
	for(int day = 0; day < 4; ++day)
	{
		if(day == 1)
		{
			local->addBuilding(BuildingID::TOWN_HALL);
			EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], base * 2 * 115 / 100);
		}
		if(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT))
			++collections;
		const auto balance = gameState()->getPlayerState(PlayerColor(0))->resources[EGameResID::GOLD];
		const auto income = local->dailyIncome()[EGameResID::GOLD] + remote->dailyIncome()[EGameResID::GOLD];
		nextDay();
		EXPECT_EQ(gameState()->getPlayerState(PlayerColor(0))->resources[EGameResID::GOLD], balance + income);
	}
	EXPECT_EQ(collections, 3);
	EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], base * 2);
}

TEST_F(ManaAlchemyTest, SevenDayCooldownIsSharedByHeroesButNotByOpponents)
{
	ASSERT_TRUE(available(attackerSideHero));
	ASSERT_EQ(cast(attackerSideHero, local), ESpellCastResult::OK);
	EXPECT_FALSE(available(attackerSideHero));
	defenderSideHero->pos = enemy->visitablePos() + int3(3, 0, 0) + defenderSideHero->getVisitableOffset();
	EXPECT_TRUE(available(defenderSideHero));
	gameHandler->setOwner(defenderSideHero, PlayerColor(0));
	defenderSideHero->pos = remote->visitablePos() + int3(3, 0, 0) + defenderSideHero->getVisitableOffset();
	EXPECT_FALSE(available(defenderSideHero));
	EXPECT_EQ(cast(defenderSideHero, remote), ESpellCastResult::CANCEL);
	for(int day = 1; day <= 7; ++day)
	{
		nextDay();
		EXPECT_EQ(available(attackerSideHero), day == 7);
		EXPECT_EQ(available(defenderSideHero), day == 7);
	}
}

TEST_F(ManaAlchemyTest, CapturePermanentlyRemovesProductionButNotCooldown)
{
	const auto base = local->dailyIncome()[EGameResID::GOLD];
	ASSERT_EQ(cast(attackerSideHero, local), ESpellCastResult::OK);
	gameHandler->setOwner(local, PlayerColor(1));
	EXPECT_FALSE(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT));
	EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], base);
	gameHandler->setOwner(local, PlayerColor(0));
	EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], base);
	EXPECT_FALSE(available(attackerSideHero));
}

TEST_F(ManaAlchemyTest, ResumingAfterFirstCollectionPreservesIncomeAndCooldown)
{
	ASSERT_EQ(cast(attackerSideHero, local), ESpellCastResult::OK);
	const auto townId = local->id;
	nextDay();
	const auto saved = gameState()->saveToMemory();

	using Day = std::tuple<int64_t, int, int>;
	auto collect = [&](std::vector<Day> & observations)
	{
		for(int i = 0; i < 7; ++i)
		{
			const auto * town = dynamic_cast<const CGTownInstance *>(gameState()->getObjInstance(townId));
			ASSERT_TRUE(town);
			const auto * player = gameState()->getPlayerState(PlayerColor(0));
			const auto cooldown = player->getBonusesOfType(BonusType::SPELL_CAST_COUNTER);
			observations.emplace_back(player->resources[EGameResID::GOLD],
				town->valOfBonuses(BonusType::TOWN_HALL_INCOME_PERCENT),
				cooldown->empty() ? 0 : cooldown->front()->turnsRemain);
			nextDay();
		}
	};

	std::vector<Day> continuous;
	std::vector<Day> resumed;
	collect(continuous);
	gameState()->loadFromMemory(saved);
	collect(resumed);
	ASSERT_EQ(continuous.size(), 7u);
	ASSERT_EQ(resumed.size(), continuous.size());
	EXPECT_EQ(resumed, continuous);
	EXPECT_EQ(std::get<1>(resumed.front()), 15);
	EXPECT_EQ(std::get<2>(resumed.back()), 0);
}

TEST_F(ManaAlchemyTest, OnlyOwnTownsInExactRadiusOnSamePlaneAreValid)
{
	const ManaAlchemyEffect effect(spell);
	spells::detail::ProblemImpl problem;
	const auto target = local->visitablePos();
	const auto place = [&](int3 offset) { attackerSideHero->pos = target + offset + attackerSideHero->getVisitableOffset(); };
	place({10, 0, 0});
	EXPECT_TRUE(effect.canBeCastAtImpl(problem, gameState().get(), attackerSideHero, target));
	place({8, 6, 0});
	EXPECT_TRUE(effect.canBeCastAtImpl(problem, gameState().get(), attackerSideHero, target));
	place({8, 7, 0});
	EXPECT_FALSE(effect.canBeCastAtImpl(problem, gameState().get(), attackerSideHero, target));
	place({0, 0, 1});
	EXPECT_FALSE(effect.canBeCastAtImpl(problem, gameState().get(), attackerSideHero, target));
	place({3, 0, 0});
	EXPECT_FALSE(effect.canBeCastAtImpl(problem, gameState().get(), attackerSideHero, enemy->visitablePos()));
	EXPECT_EQ(cast(attackerSideHero, enemy), ESpellCastResult::CANCEL);
}

TEST_F(ManaAlchemyTest, CapAndBonusPersistenceExcludeOtherGoldAndResources)
{
	attackerSideHero->setPrimarySkill(PrimarySkill::SPELL_POWER, 30, ChangeValueMode::ABSOLUTE);
	Bonus extra(BonusDuration::PERMANENT, BonusType::GENERATE_RESOURCE, BonusSource::OTHER, 100, BonusSourceID(), BonusSubtypeID(GameResID(GameResID::GOLD)));
	local->addNewBonus(std::make_shared<Bonus>(extra));
	const auto before = local->dailyIncome();
	ASSERT_EQ(cast(attackerSideHero, local), ESpellCastResult::OK);
	const auto effect = local->getBonusesOfType(BonusType::TOWN_HALL_INCOME_PERCENT)->front();
	EXPECT_EQ(effect->val, 25);
	EXPECT_EQ(local->dailyIncome()[EGameResID::GOLD], before[EGameResID::GOLD] + (before[EGameResID::GOLD] - 100) / 4);
	EXPECT_EQ(local->dailyIncome()[EGameResID::WOOD], before[EGameResID::WOOD]);
	const auto cooldown = gameState()->getPlayerState(PlayerColor(0))->getBonusesOfType(BonusType::SPELL_CAST_COUNTER)->front();
	CMemorySerializer memory;
	memory.oser & *effect;
	memory.oser & *cooldown;
	Bonus restoredEffect, restoredCooldown;
	memory.iser & restoredEffect;
	memory.iser & restoredCooldown;
	EXPECT_EQ(restoredEffect.type, BonusType::TOWN_HALL_INCOME_PERCENT);
	EXPECT_EQ(restoredEffect.val, 25);
	EXPECT_EQ(restoredEffect.turnsRemain, 3);
	EXPECT_EQ(restoredCooldown.turnsRemain, 7);
	EXPECT_EQ(restoredCooldown.sid, BonusSourceID(spell->id));
	EXPECT_TRUE(memory.isFullyRead());
}

TEST_F(ManaAlchemyTest, PendingTownSelectionSpendsNothingAndConfirmationPaysOnce)
{
	TownSelectionEnvironment environment(gameHandler.get());
	AdventureSpellCastParameters parameters;
	parameters.caster = attackerSideHero;
	parameters.pos = int3(-1, -1, -1);
	ASSERT_TRUE(spell->adventureCast(&environment, parameters));
	ASSERT_FALSE(environment.offered.empty());
	EXPECT_EQ(attackerSideHero->mana, 200);
	EXPECT_FALSE(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT));
	EXPECT_TRUE(available(attackerSideHero));
	parameters.pos = local->visitablePos();
	spell->getAdventureMechanics().performCast(&environment, parameters);
	EXPECT_EQ(attackerSideHero->mana, 170);
	EXPECT_TRUE(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT));
	EXPECT_EQ(cast(attackerSideHero, local), ESpellCastResult::CANCEL);
	EXPECT_EQ(attackerSideHero->mana, 170);
}

TEST_F(ManaAlchemyTest, CaptureWhileSelectingAndInsufficientManaConsumeNothing)
{
	TownSelectionEnvironment environment(gameHandler.get());
	AdventureSpellCastParameters parameters;
	parameters.caster = attackerSideHero;
	parameters.pos = int3(-1, -1, -1);
	ASSERT_TRUE(spell->adventureCast(&environment, parameters));
	gameHandler->setOwner(local, PlayerColor(1));
	parameters.pos = local->visitablePos();
	spell->getAdventureMechanics().performCast(&environment, parameters);
	EXPECT_EQ(attackerSideHero->mana, 200);
	EXPECT_FALSE(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT));
	gameHandler->setOwner(local, PlayerColor(0));
	EXPECT_TRUE(available(attackerSideHero));
	attackerSideHero->mana = 29;
	EXPECT_EQ(cast(attackerSideHero, local), ESpellCastResult::CANCEL);
	EXPECT_EQ(attackerSideHero->mana, 29);
	EXPECT_FALSE(local->hasBonusOfType(BonusType::TOWN_HALL_INCOME_PERCENT));
}

TEST_F(RealmTravelReachabilityTest, dailyLimitNamesTheMapHeroAndSpellInTheClientLanguage)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).hero({8, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}});
	startWithMap(std::move(builder));
	auto * hero = findHeroByOwner(PlayerColor(0));
	hero->nameCustomTextId = "map.realmmagictravel.objects.hero_0.name";
	hero->level = 22;
	hero->mana = 999;
	hero->setMovementPoints(10000);
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	JsonNode catalog;
	for(const auto & [key, level] : {std::pair{"core:townPortal", 4}, {"core:dimensionDoor", 5}, {"core:waterWalk", 4}})
	{
		auto & version = catalog[key][std::to_string(level)];
		version["heroLevel"].Integer() = 22;
		version["price"].Integer() = 100;
		version["mana"].Integer() = 150;
	}
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
	const std::array<std::pair<const char *, const char *>, 3> limitedSpells{{
		{"core:townPortal", "Portal a la ciudad"}, {"core:dimensionDoor", "Portal dimensional"}, {"core:waterWalk", "Caminar sobre el agua"}}};
	for(const auto & [key, spanishName] : limitedSpells)
	{
		const auto * definition = LIBRARY->spells()->getByName(key);
		ASSERT_NE(definition, nullptr);
		const auto * spell = definition->getId().toSpell();
		hero->learnRealmMagicVersion(spell->getId(), std::string(key) == "core:dimensionDoor" ? 5 : 4);
		ASSERT_TRUE(hero->canCastThisSpell(spell));
		hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::SPELL_CAST_COUNTER, BonusSource::SPELL_EFFECT, 1, BonusSourceID(spell->getId())));
		spells::detail::ProblemImpl problem;
		EXPECT_FALSE(spell->getAdventureMechanics().canBeCast(problem, gameState().get(), hero));
		for(const bool spanish : {false, true})
		{
			TextLocalizationContainer translator;
			translator.registerString("core", "vcmi.realmMagic.dailyLimit", std::string(spanish ? "%s no puede volver a lanzar %s hoy." : "%s cannot cast %s again today."));
			translator.registerString("core", hero->nameCustomTextId, std::string(spanish ? "Investigador" : "Researcher"));
			const std::string name = spanish ? spanishName : LIBRARY->staticTexts()->translate(spell->getNameTextID());
			translator.registerString("core", spell->getNameTextID(), name);
			std::vector<std::string> messages;
			problem.getAll(messages, translator);
			ASSERT_EQ(messages.size(), 1u);
			EXPECT_EQ(messages.front(), spanish ? "Investigador no puede volver a lanzar " + name + " hoy." : "Researcher cannot cast " + name + " again today.");
		}
	}
}

TEST_F(RealmTravelReachabilityTest, guardAtTheOnlyEntranceProtectsTheWholeRoom)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 18; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 18 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	const int3 target(14, 14, 0);
	EXPECT_FALSE(gameState()->isTileGuardedUnchecked(target));
	expectBothSpells(target, false);
	auto * guard = findObjectAt({10, 14, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	expectBothSpells(target, true);
}

TEST_F(RealmTravelReachabilityTest, physicalIsolationByWaterOrMountainsPermitsLanding)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.resource({15, 13, 0}, GameResID::GOLD, 2000);
	for(int y = 0; y < 36; ++y)
		builder.terrain({9, y, 0}, TerrainId::WATER);
	for(int x = 12; x <= 18; ++x)
		for(int y = 10; y <= 18; ++y)
			if(x == 12 || x == 18 || y == 10 || y == 18)
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	hero->mana = 0;
	expectBothSpells({11, 14, 0}, true);
	expectBothSpells({15, 14, 0}, true);
	hero->realmMagicFlightCrossedWater = true;
	hero->realmMagicFlightOrigin = hero->visitablePos();
	expectBothSpells({15, 14, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, isolatedIslandCannotBypassGuardedEntrance)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({12, 14, 0}, CreatureID(0), 20);
	for(int y = 0; y < 36; ++y)
		builder.terrain({9, y, 0}, TerrainId::WATER);
	for(int x = 12; x <= 20; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 12 || x == 20 || y == 10 || y == 18) && !(x == 12 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({16, 14, 0}, false);
	expectBothSpells({11, 20, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, accessibleMonolithBypassesGuardWithoutCombat)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20)
		.oneWayPortalEntrance({6, 20, 0}, 0).oneWayPortalExit({16, 12, 0}, 0);
	for(int x = 10; x <= 20; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 20 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({16, 14, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, waterOpeningIntoGuardedRoomDoesNotRemoveProtection)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 20; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 20 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	builder.terrain({15, 18, 0}, TerrainId::WATER);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({16, 14, 0}, false);
}

TEST_F(RealmTravelReachabilityTest, everyEntranceMustRequireCombatToProtectTheRoom)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20)
		.monster({20, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 20; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 20 || y == 10 || y == 18) && !((x == 10 || x == 20) && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({16, 14, 0}, false);
	auto * guard = findObjectAt({20, 14, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	expectBothSpells({16, 14, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, islandCannotBypassGuardAtOneWayPortalEntrance)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({12, 20, 0}, CreatureID(0), 20)
		.oneWayPortalEntrance({13, 20, 0}, 0).oneWayPortalExit({24, 12, 0}, 0);
	for(int y = 0; y < 36; ++y)
		builder.terrain({9, y, 0}, TerrainId::WATER);
	for(int x = 20; x <= 28; ++x)
		for(int y = 10; y <= 18; ++y)
			if(x == 20 || x == 28 || y == 10 || y == 18)
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({24, 14, 0}, false);
	auto * guard = findObjectAt({12, 20, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	expectBothSpells({24, 14, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, largeEnclosureRemainsProtectedFromAnIsland)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({2, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({6, 14, 0}, CreatureID(0), 20);
	for(int y = 0; y < 36; ++y)
		builder.terrain({4, y, 0}, TerrainId::WATER);
	for(int x = 6; x <= 34; ++x)
		for(int y = 1; y <= 34; ++y)
			if((x == 6 || x == 34 || y == 1 || y == 34) && !(x == 6 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	expectBothSpells({12, 14, 0}, false);
	expectBothSpells({5, 20, 0}, true);
}

TEST_F(RealmTravelReachabilityTest, hiddenGuardAndHiddenAccessUseTheFullMapWithoutRevealingIt)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 20; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 20 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	auto & fog = gameState()->teams.begin()->second.fogOfWarMap;
	std::fill(fog.begin(), fog.end(), 0);
	const std::vector<uint8_t> originalFog(fog.begin(), fog.end());
	expectBothSpells({16, 14, 0}, false);
	EXPECT_EQ(std::vector<uint8_t>(fog.begin(), fog.end()), originalFog);
	auto * guard = findObjectAt({10, 14, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	expectBothSpells({16, 14, 0}, true);
	EXPECT_EQ(std::vector<uint8_t>(fog.begin(), fog.end()), originalFog);
}

TEST_F(RealmTravelReachabilityTest, dimensionDoorUsesEightTileRadiusFromVisitablePosition)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).hero({10, 14, 0}, HeroTypeID(0), PlayerColor(0));
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	expectBothSpells(hero->visitablePos() + int3(1, 0, 0), true);
	hero->setPrimarySkill(PrimarySkill::SPELL_POWER, 8, ChangeValueMode::ABSOLUTE);
	const DimensionDoorEffect door(SpellID(8).toSpell(), JsonNode());
	const auto origin = hero->visitablePos();
	for(const auto & offset : std::array<int3, 5>{{{8, 0, 0}, {-8, 0, 0}, {0, 8, 0}, {9, 0, 0}, {8, 1, 0}}})
	{
		const bool inRange = RealmMagic::withinRadius(origin, origin + offset, 8);
		EXPECT_EQ(inRange, offset.dist2dSQ(int3(0, 0, 0)) <= 64);
		EXPECT_EQ(door.isValidTargetFrom(gameState().get(), hero, origin, origin + offset), inRange);
	}
}

TEST_F(RealmTravelReachabilityTest, flyCanTransitGuardedLandWithoutLandingOrLosingItsOrigin)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).hero({8, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 18; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 18 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	const auto fly = SpellID(6);
	hero->learnRealmMagicVersion(fly, 5);
	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::FLYING_MOVEMENT, BonusSource::SPELL_EFFECT, 42, BonusSourceID(fly)));
	hero->setMovementPoints(10000);
	RecordingGameServer server;
	server.gameState = gameState();
	CGameHandler handler(server, gameState());
	const auto origin = hero->visitablePos();
	const auto first = origin + int3(1, 0, 0);
	ASSERT_TRUE(handler.prepareRealmMagicFlight(hero->id, {origin, first, first + int3(1, 0, 0)}));
	ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos(first), EMovementMode::STANDARD, true, PlayerColor(0), EPathfindingLayer::AIR));
	ASSERT_TRUE(hero->realmMagicFlightOrigin);
	EXPECT_EQ(*hero->realmMagicFlightOrigin, origin);
	const auto inside = first + int3(1, 0, 0);
	ASSERT_FALSE(RealmMagic::canLandAfterFly(*gameState(), *hero, inside));
	const auto beforeRejected = hero->movementPointsRemaining();
	EXPECT_FALSE(handler.moveHero(hero->id, hero->convertFromVisitablePos(inside), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::LAND));
	EXPECT_EQ(hero->visitablePos(), first);
	EXPECT_EQ(hero->movementPointsRemaining(), beforeRejected);
	ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos(inside), EMovementMode::STANDARD, true, PlayerColor(0), EPathfindingLayer::LAND));
	EXPECT_EQ(*hero->realmMagicFlightOrigin, origin);
	const auto beforeStop = hero->movementPointsRemaining();
	EXPECT_FALSE(handler.moveHero(hero->id, hero->anchorPos(), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::LAND));
	EXPECT_EQ(hero->movementPointsRemaining(), beforeStop);
	EXPECT_TRUE(hero->realmMagicFlightOrigin);
	ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos(first), EMovementMode::STANDARD, true, PlayerColor(0), EPathfindingLayer::AIR));
	const auto beforeLanding = hero->movementPointsRemaining();
	ASSERT_TRUE(handler.moveHero(hero->id, hero->anchorPos(), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::LAND));
	EXPECT_EQ(hero->visitablePos(), first);
	EXPECT_EQ(hero->movementPointsRemaining(), beforeLanding);
	EXPECT_FALSE(hero->realmMagicFlightOrigin);
	ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos(origin), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::LAND));
	EXPECT_FALSE(hero->realmMagicFlightOrigin);
	EXPECT_LT(hero->movementPointsRemaining(), beforeRejected);
}

TEST_F(RealmTravelReachabilityTest, reusableQueryMatchesFreshQueriesAcrossIsolatedAndGuardedRegions)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({12, 14, 0}, CreatureID(0), 20);
	for(int y = 0; y < 36; ++y)
		builder.terrain({9, y, 0}, TerrainId::WATER);
	for(int x = 12; x <= 30; ++x)
		for(int y = 10; y <= 18; ++y)
			if(((x <= 20 && (x == 12 || x == 20 || y == 10 || y == 18)) && !(x == 12 && y == 14))
				|| (x >= 24 && (x == 24 || x == 30 || y == 10 || y == 18)))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	const std::array<int3, 8> targets{{{10, 14, 0}, {16, 14, 0}, {26, 14, 0}, {17, 14, 0}, {27, 14, 0}, {16, 15, 0}, {26, 15, 0}, {31, 14, 0}}};
	std::vector<bool> expected;
	const auto freshStart = std::chrono::steady_clock::now();
	for(const auto & target : targets)
		expected.push_back(RealmMagic::canLandAfterFly(*gameState(), *hero, target));
	const auto freshEnd = std::chrono::steady_clock::now();
	RealmMagic::TravelAccessQuery query(*gameState(), *hero, hero->visitablePos());
	for(size_t i = 0; i < targets.size(); ++i)
		EXPECT_EQ(query.canLand(targets[i]), expected[i]);
	RealmMagic::TravelAccessCache shared(*gameState(), *hero);
	const std::array<int3, 3> otherOrigins{{{7, 13, 0}, {10, 14, 0}, {26, 14, 0}}};
	for(const auto & origin : otherOrigins)
	{
		RealmMagic::TravelAccessQuery fresh(*gameState(), *hero, origin);
		auto & cached = shared.from(origin);
		for(const auto & target : targets)
			EXPECT_EQ(cached.canLand(target), fresh.canLand(target)) << origin.toString() << " to " << target.toString();
	}
	EXPECT_EQ(&shared.from({7, 13, 0}), &shared.from({7, 15, 0}));
	EXPECT_NE(&shared.from({7, 13, 0}), &shared.from({10, 14, 0}));
	const auto cachedStart = std::chrono::steady_clock::now();
	for(int repeat = 0; repeat < 100; ++repeat)
		for(size_t i = 0; i < targets.size(); ++i)
			ASSERT_EQ(query.canLand(targets[i]), expected[i]);
	const auto cachedEnd = std::chrono::steady_clock::now();
	RecordProperty("fresh_8_queries_us", std::chrono::duration_cast<std::chrono::microseconds>(freshEnd - freshStart).count());
	RecordProperty("cached_800_queries_us", std::chrono::duration_cast<std::chrono::microseconds>(cachedEnd - cachedStart).count());
}

TEST_F(RealmTravelReachabilityTest, reusableQueryIgnoresOwnMovementButDetectsAccessAndOtherObjectChanges)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).playerActive(PlayerColor(1))
		.hero({7, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.hero({30, 30, 0}, HeroTypeID(1), PlayerColor(1))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 18; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 18 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	RealmMagic::TravelAccessQuery query(*gameState(), *hero, hero->visitablePos());
	ASSERT_FALSE(query.canLand({14, 14, 0}));
	ChangeObjPos moved;
	moved.objid = hero->id;
	moved.nPos = hero->visitablePos() + int3(0, 1, 0);
	gameState()->apply(moved);
	EXPECT_TRUE(query.isCurrent());
	auto * other = findHeroByOwner(PlayerColor(1));
	moved.objid = other->id;
	moved.nPos = other->visitablePos() + int3(0, 1, 0);
	gameState()->apply(moved);
	EXPECT_FALSE(query.isCurrent());
	RealmMagic::TravelAccessQuery afterMove(*gameState(), *hero, hero->visitablePos());
	auto * guard = findObjectAt({10, 14, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	EXPECT_FALSE(afterMove.isCurrent());
	RealmMagic::TravelAccessQuery afterBattle(*gameState(), *hero, hero->visitablePos());
	EXPECT_TRUE(afterBattle.canLand({14, 14, 0}));
}

TEST_F(RealmTravelReachabilityTest, sealedGoldRoomIsReachableFromRoomWithPortalOnLargeMap)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(108, false).playerActive(PlayerColor(0)).hero({39, 26, 0}, HeroTypeID(0), PlayerColor(0))
		.oneWayPortalEntrance({37, 25, 0}, 0).oneWayPortalExit({20, 38, 0}, 0)
		.monster({54, 26, 0}, CreatureID(0), 20).monster({54, 38, 0}, CreatureID(0), 20);
	for(const auto & bounds : std::array<std::array<int, 4>, 4>{{{{34, 40, 22, 28}}, {{32, 36, 40, 44}}, {{54, 66, 22, 30}}, {{54, 66, 34, 42}}}})
		for(int x = bounds[0]; x <= bounds[1]; ++x)
			for(int y = bounds[2]; y <= bounds[3]; ++y)
				if((x == bounds[0] || x == bounds[1] || y == bounds[2] || y == bounds[3])
					&& !(x == 54 && (y == 26 || y == 38)))
					builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	const auto begin = std::chrono::steady_clock::now();
	EXPECT_TRUE(RealmMagic::canLandAfterFly(*gameState(), *hero, {34, 43, 0}));
	const auto end = std::chrono::steady_clock::now();
	RecordProperty("sealed_destination_us", std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count());
}

TEST_F(RealmTravelReachabilityTest, islandBehindTwoWaterTilesAllowsArrivalFromOutside)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(108, false).playerActive(PlayerColor(0)).hero({67, 19, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({54, 26, 0}, CreatureID(0), 20).monster({54, 38, 0}, CreatureID(0), 20);
	for(int x = 57; x <= 63; ++x)
		for(int y = 17; y <= 21; ++y)
			if(x < 59 || x > 61 || y < 19 || y > 20)
				builder.terrain({x, y, 0}, TerrainId::WATER);
	for(const int center : {26, 38})
		for(int x = 54; x <= 66; ++x)
			for(int y = center - 4; y <= center + 4; ++y)
				if((x == 54 || x == 66 || y == center - 4 || y == center + 4) && !(x == 54 && y == center))
					builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	const auto begin = std::chrono::steady_clock::now();
	EXPECT_TRUE(RealmMagic::canLandAfterFly(*gameState(), *hero, {61, 19, 0}));
	RecordProperty("island_arrival_us", std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - begin).count());
	expectBothSpells({61, 19, 0}, true);
	const auto fly = SpellID(6);
	hero->learnRealmMagicVersion(fly, 5);
	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::FLYING_MOVEMENT, BonusSource::SPELL_EFFECT, 42, BonusSourceID(fly)));
	hero->setMovementPoints(10000);
	RecordingGameServer server;
	server.gameState = gameState();
	CGameHandler handler(server, gameState());
	const auto beforePreparation = hero->visitablePos();
	const auto movementBeforePreparation = hero->movementPointsRemaining();
	const auto prepareBegin = std::chrono::steady_clock::now();
	ASSERT_TRUE(handler.prepareRealmMagicFlight(hero->id, {{65, 19, 0}, {64, 19, 0}, {63, 19, 0}, {62, 19, 0}, {61, 19, 0}}));
	RecordProperty("server_preparation_us", std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - prepareBegin).count());
	EXPECT_EQ(hero->visitablePos(), beforePreparation);
	EXPECT_EQ(hero->movementPointsRemaining(), movementBeforePreparation);
	for(int x = 65; x >= 62; --x)
		ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos({x, 19, 0}), EMovementMode::STANDARD, true, PlayerColor(0),
			x >= 64 ? EPathfindingLayer::LAND : EPathfindingLayer::AIR));
	ASSERT_TRUE(hero->realmMagicFlightOrigin);
	EXPECT_EQ(*hero->realmMagicFlightOrigin, beforePreparation);
	const auto arrivalBegin = std::chrono::steady_clock::now();
	ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos({61, 19, 0}), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::AIR));
	RecordProperty("prepared_server_arrival_us", std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - arrivalBegin).count());
	EXPECT_EQ(hero->visitablePos(), int3(61, 19, 0));
	EXPECT_FALSE(hero->realmMagicFlightOrigin);
}

TEST_F(RealmTravelReachabilityTest, preparedFlightRechecksGuardAccessAfterTheMapChanges)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PlayerColor(0)).hero({8, 14, 0}, HeroTypeID(0), PlayerColor(0))
		.monster({10, 14, 0}, CreatureID(0), 20);
	for(int x = 10; x <= 18; ++x)
		for(int y = 10; y <= 18; ++y)
			if((x == 10 || x == 18 || y == 10 || y == 18) && !(x == 10 && y == 14))
				builder.terrain({x, y, 0}, TerrainId::ROCK);
	startWithMap(std::move(builder));
	revealMap();
	auto * hero = findHeroByOwner(PlayerColor(0));
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	const auto fly = SpellID(6);
	hero->learnRealmMagicVersion(fly, 5);
	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::FLYING_MOVEMENT, BonusSource::SPELL_EFFECT, 42, BonusSourceID(fly)));
	hero->setMovementPoints(10000);
	RecordingGameServer server;
	server.gameState = gameState();
	CGameHandler handler(server, gameState());
	EXPECT_FALSE(handler.prepareRealmMagicFlight(hero->id, {{-1, 14, 0}}));
	ASSERT_TRUE(handler.prepareRealmMagicFlight(hero->id, {{14, 14, 0}}));
	for(int x = 8; x <= 13; ++x)
		ASSERT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos({x, 14, 0}), EMovementMode::STANDARD, true, PlayerColor(0), EPathfindingLayer::AIR));
	const auto movement = hero->movementPointsRemaining();
	EXPECT_FALSE(handler.moveHero(hero->id, hero->convertFromVisitablePos({14, 14, 0}), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::AIR));
	EXPECT_EQ(hero->movementPointsRemaining(), movement);
	auto * guard = findObjectAt({10, 14, 0});
	ASSERT_NE(guard, nullptr);
	RemoveObject remove(guard->id, PlayerColor(0));
	gameState()->apply(remove);
	EXPECT_TRUE(handler.moveHero(hero->id, hero->convertFromVisitablePos({14, 14, 0}), EMovementMode::STANDARD, false, PlayerColor(0), EPathfindingLayer::AIR));
	EXPECT_FALSE(hero->realmMagicFlightOrigin);
}

TEST_F(SharedMageGuildsTest, UnionPreservesSourcesAndExcludesOtherOwners)
{
	const auto archive = gameState()->getArcaneArchive(PlayerColor(0));
	EXPECT_EQ(archive.size(), 3u);
	EXPECT_EQ(archive.at(SpellID::MAGIC_ARROW).size(), 2u);
	EXPECT_FALSE(archive.count(SpellID::SLOW));
	gameHandler->giveSpells(local, attackerSideHero);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
	EXPECT_FALSE(attackerSideHero->canCastThisSpell(SpellID(SpellID::IMPLOSION).toSpell()));
}

TEST_F(SharedMageGuildsTest, DisabledUsesLocalGuildAndClassicLearningStillRequiresWisdom)
{
	map()->overrideGameSetting(EGameSettings::TOWNS_SHARED_MAGE_GUILDS, JsonNode(false));
	gameHandler->giveSpells(local, attackerSideHero);
	EXPECT_FALSE(attackerSideHero->spellbookContainsSpell(SpellID::HASTE));
	map()->overrideGameSetting(EGameSettings::TOWNS_SHARED_MAGE_GUILDS, JsonNode(true));
	map()->overrideGameSetting(EGameSettings::SPELLS_LEARN_NOW_CAST_LATER, JsonNode(false));
	gameHandler->giveSpells(local, attackerSideHero);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::HASTE));
	EXPECT_FALSE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
	attackerSideHero->setSecSkillLevel(SecondarySkill::WISDOM, MasteryLevel::EXPERT, ChangeValueMode::ABSOLUTE);
	gameHandler->giveSpells(local, attackerSideHero);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
}

TEST_F(SharedMageGuildsTest, ResearchAndOwnershipRefreshVisitorWithoutRemovingLearnedSpells)
{
	attackerSideHero->pos = local->visitablePos() + attackerSideHero->getVisitableOffset();
	local->setVisitingHero(attackerSideHero);
	gameHandler->giveSpells(local, attackerSideHero);
	SetResearchedSpells research;
	research.tid = remote->id;
	research.level = 0;
	research.spells = {SpellID::SLOW};
	research.accepted = true;
	gameHandler->sendAndApply(research);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::SLOW));
	EXPECT_FALSE(gameState()->getArcaneArchive(PlayerColor(0)).count(SpellID::HASTE));
	EXPECT_TRUE(gameState()->getArcaneArchive(PlayerColor(0)).count(SpellID::MAGIC_ARROW));
	SetObjectProperty property;
	property.id = remote->id;
	property.what = ObjProperty::OWNER;
	property.identifier = ObjPropertyID(PlayerColor(1));
	gameHandler->sendAndApply(property);
	EXPECT_FALSE(gameState()->getArcaneArchive(PlayerColor(0)).count(SpellID::IMPLOSION));
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
}

TEST_F(SharedMageGuildsTest, UnbuiltLevelsExcludedAndAuroraContributionDisappearsWithOwnership)
{
	local->spells.at(4) = {SpellID::TOWN_PORTAL};
	EXPECT_FALSE(gameState()->getMageGuildSpells(local).count(SpellID::TOWN_PORTAL));
	gameHandler->setOwner(enemy, PlayerColor(0));
	enemy->addBuilding(enemy->getTown()->getBuildingType(BuildingSubID::AURORA_BOREALIS));
	const auto full = gameState()->getArcaneArchive(PlayerColor(0));
	EXPECT_GT(full.size(), 3u);
	gameHandler->setOwner(enemy, PlayerColor(1));
	EXPECT_EQ(gameState()->getArcaneArchive(PlayerColor(0)).size(), 3u);
}

TEST_F(SharedMageGuildsTest, PlayerCallbackCannotReadOpponentsArchive)
{
	revealMap(PlayerColor(0));
	const auto cb = makeCallback(PlayerColor(0));
	EXPECT_FALSE(cb->getArcaneArchive(PlayerColor(0)).empty());
	EXPECT_TRUE(cb->getArcaneArchive(PlayerColor(1)).empty());
}

TEST_F(SharedMageGuildsTest, EffectiveSettingsSurviveSaveAndLoad)
{
	const auto saved = gameState()->saveToMemory();
	gameState()->loadFromMemory(saved);
	EXPECT_TRUE(gameState()->getSettings().getBoolean(EGameSettings::TOWNS_SHARED_MAGE_GUILDS));
	EXPECT_FALSE(gameState()->getSettings().getBoolean(EGameSettings::SPELLS_ARCANE_ARCHIVE_PERSONAL));
}

TEST_F(SharedMageGuildsTest, RealmMagicConstructionAndResearchStayWithTheirPlayer)
{
	const PlayerColor red(0);
	const PlayerColor blue(1);
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	JsonNode catalog;
	catalog["core:viewAir"]["1"]["heroLevel"].Integer() = 3;
	catalog["core:viewAir"]["1"]["price"].Integer() = 40;
	catalog["core:viewAir"]["1"]["mana"].Integer() = 12;
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
	const auto spell = SpellID(5);
	ASSERT_TRUE(gameState()->isAllowed(spell));

	auto & redState = gameState()->players.at(red);
	EXPECT_EQ(redState.arcaneKnowledge, 0);
	NewStructures building;
	building.tid = local->id;
	local->removeBuilding(BuildingID::MAGES_GUILD_1);
	building.bid = {BuildingID::MAGES_GUILD_1};
	gameHandler->sendAndApply(building);
	EXPECT_EQ(redState.arcaneKnowledge, 20);
	EXPECT_FALSE(gameHandler->researchRealmMagic(red, spell, 1));

	building.bid = {BuildingID::MAGES_GUILD_2};
	gameHandler->sendAndApply(building);
	gameHandler->sendAndApply(building);
	EXPECT_EQ(redState.arcaneKnowledge, 60);

	ASSERT_TRUE(gameHandler->researchRealmMagic(red, spell, 1));
	EXPECT_EQ(redState.arcaneKnowledge, 20);
	EXPECT_EQ(redState.realmMagicResearch.at(spell), 1);
	EXPECT_FALSE(gameHandler->researchRealmMagic(red, spell, 1));

	attackerSideHero->level = 3;
	gameHandler->giveSpells(local, attackerSideHero, true);
	EXPECT_EQ(attackerSideHero->castableRealmMagicLevel(spell.toSpell()), 1);
	EXPECT_EQ(attackerSideHero->getSpellCost(spell.toSpell()), 12);

	gameHandler->setOwner(local, blue);
	EXPECT_EQ(redState.realmMagicResearch.at(spell), 1);
	EXPECT_EQ(redState.arcaneKnowledge, 20);
	EXPECT_EQ(gameState()->players.at(blue).arcaneKnowledge, 0);
	building.bid = {BuildingID::MAGES_GUILD_3};
	gameHandler->sendAndApply(building);
	EXPECT_EQ(gameState()->players.at(blue).arcaneKnowledge, 80);

	const auto heroId = attackerSideHero->id;
	const auto saved = gameState()->saveToMemory();
	gameState()->loadFromMemory(saved);
	EXPECT_EQ(gameState()->players.at(red).realmMagicResearch.at(spell), 1);
	EXPECT_EQ(gameState()->players.at(red).arcaneKnowledge, 20);
	EXPECT_EQ(gameState()->players.at(blue).arcaneKnowledge, 80);
	ASSERT_NE(gameState()->getHero(heroId), nullptr);
	EXPECT_EQ(gameState()->getHero(heroId)->learnedRealmMagicLevel(spell), 1);
}

TEST_F(SharedMageGuildsTest, RealmResearchTeachesStationaryHeroesAndUsesHeroLevels)
{
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	map()->overrideGameSetting(EGameSettings::SPELLS_LEARN_NOW_CAST_LATER, JsonNode(false));
	JsonNode catalog;
	for(const auto & [level, requirement, mana] : std::array<std::tuple<int, int, int>, 2>{{{3, 12, 50}, {4, 17, 100}}})
	{
		auto & version = catalog["core:townPortal"][std::to_string(level)];
		version["heroLevel"].Integer() = requirement;
		version["price"].Integer() = level == 3 ? 160 : 50;
		version["mana"].Integer() = mana;
	}
	catalog["core:dimensionDoor"]["5"]["heroLevel"].Integer() = 22;
	catalog["core:dimensionDoor"]["5"]["price"].Integer() = 100;
	catalog["core:dimensionDoor"]["5"]["mana"].Integer() = 150;
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
	const auto portal = SpellID(9);
	const auto door = SpellID(8);
	attackerSideHero->level = 12;
	attackerSideHero->pos = local->visitablePos() + attackerSideHero->getVisitableOffset();
	local->setVisitingHero(attackerSideHero);
	auto & player = gameState()->players.at(PlayerColor(0));
	player.highArcana = 150;
	ASSERT_TRUE(gameHandler->researchRealmMagic(PlayerColor(0), portal, 4));
	EXPECT_EQ(player.realmMagicResearch.at(portal), 4);
	EXPECT_EQ(attackerSideHero->learnedRealmMagicLevel(portal), 3);
	EXPECT_EQ(attackerSideHero->getSpellCost(portal.toSpell()), 50);
	attackerSideHero->level = 17;
	gameHandler->giveSpells(local, attackerSideHero, true);
	EXPECT_EQ(attackerSideHero->castableRealmMagicLevel(portal.toSpell()), 4);
	EXPECT_EQ(attackerSideHero->getSpellCost(portal.toSpell()), 100);

	map()->overrideGameSetting(EGameSettings::SPELLS_LEARN_NOW_CAST_LATER, JsonNode(true));
	ASSERT_TRUE(gameHandler->researchRealmMagic(PlayerColor(0), door, 5));
	EXPECT_EQ(attackerSideHero->learnedRealmMagicLevel(door), 5);
	EXPECT_EQ(attackerSideHero->castableRealmMagicLevel(door.toSpell()), 0);
	EXPECT_EQ(attackerSideHero->getSpellCost(door.toSpell()), 150);
	attackerSideHero->level = 22;
	EXPECT_EQ(attackerSideHero->castableRealmMagicLevel(door.toSpell()), 5);
	EXPECT_TRUE(attackerSideHero->canCastThisSpell(door.toSpell()));
}

class RealmDisguiseTest : public SharedMageGuildsTest, public testing::WithParamInterface<bool>
{
};

TEST_P(RealmDisguiseTest, ConcealsArmyAndViewAirUntilCastersNextTurn)
{
	const bool casterPlaysLast = GetParam();
	const PlayerColor casterColor(casterPlaysLast ? 1 : 0);
	const PlayerColor observerColor(casterPlaysLast ? 0 : 1);
	auto * caster = casterPlaysLast ? defenderSideHero : attackerSideHero;
	auto * observer = casterPlaysLast ? attackerSideHero : defenderSideHero;
	const SpellID disguise(SpellID::decode("core:disguise"));
	const SpellID viewAir(SpellID::decode("core:viewAir"));
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	JsonNode catalog;
	for(const auto key : {"core:disguise", "core:viewAir"})
	{
		auto & version = catalog[key]["3"];
		version["heroLevel"].Integer() = 12;
		version["price"].Integer() = 160;
		version["mana"].Integer() = 35;
	}
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
	giveArtifact(defenderSideHero, ArtifactID::SPELLBOOK, ArtifactPosition::SPELLBOOK);
	observer->level = 12;
	observer->mana = 200;
	observer->learnRealmMagicVersion(viewAir, 3);
	observer->setPrimarySkill(PrimarySkill::SPELL_POWER, 3, ChangeValueMode::ABSOLUTE);
	caster->level = 12;
	caster->mana = 100;
	caster->learnRealmMagicVersion(disguise, 3);
	caster->clearSlots();
	caster->addToSlot(SlotID(0), CreatureID(0), 30);
	for(auto & [id, team] : gameState()->teams)
		std::fill(team.fogOfWarMap.begin(), team.fogOfWarMap.end(), 1);

	CCallback observerView(gameState(), observerColor, nullptr);
	InfoAboutHero info;
	ASSERT_TRUE(observerView.getHeroInfo(caster, info, observer));
	const auto realCount = info.army.at(SlotID(0)).getCount();
	ASSERT_GT(realCount, 0);
	const auto expectViewAir = [&](bool revealsHero)
	{
		const auto previousCasts = archiveServer.worldViews.size();
		gameHandler->castSpell(observer, viewAir, int3(-1, -1, -1));
		ASSERT_EQ(archiveServer.worldViews.size(), previousCasts + 1);
		const auto & view = archiveServer.worldViews.back();
		EXPECT_EQ(view.player, observerColor);
		EXPECT_EQ(std::any_of(view.objectPositions.begin(), view.objectPositions.end(), [&](const ObjectPosInfo & object)
		{
			return object.id == Obj::HERO && object.owner == casterColor && object.pos == caster->visitablePos();
		}), revealsHero);
	};
	expectViewAir(true);

	PlayerStartsTurn startsCaster;
	startsCaster.player = casterColor;
	gameHandler->sendAndApply(startsCaster);
	gameHandler->castSpell(caster, disguise, int3(-1, -1, -1));
	ASSERT_TRUE(caster->hasBonusOfType(BonusType::DISGUISED));
	gameHandler->sendAndApply(startsCaster); // Resuming an already active turn must keep the effect.
	EXPECT_TRUE(caster->hasBonusOfType(BonusType::DISGUISED));
	PlayerEndsTurn endsCaster;
	endsCaster.player = casterColor;
	gameHandler->sendAndApply(endsCaster);
	NewTurn nextDay;
	nextDay.day = 2;
	if(casterPlaysLast)
		gameHandler->sendAndApply(nextDay);
	PlayerStartsTurn startsObserver;
	startsObserver.player = observerColor;
	gameHandler->sendAndApply(startsObserver);

	ASSERT_TRUE(observerView.getHeroInfo(caster, info, observer));
	EXPECT_EQ(info.army.at(SlotID(0)).getCount(), 0);
	expectViewAir(true);
	auto & observerFog = gameState()->teams.at(gameState()->getPlayerTeam(observerColor)->id).fogOfWarMap;
	observerFog[caster->visitablePos()] = 0;
	expectViewAir(false);
	observerFog[caster->visitablePos()] = 1;

	PlayerEndsTurn endsObserver;
	endsObserver.player = observerColor;
	gameHandler->sendAndApply(endsObserver);
	if(!casterPlaysLast)
		gameHandler->sendAndApply(nextDay);
	gameHandler->sendAndApply(startsCaster);
	EXPECT_FALSE(caster->hasBonusOfType(BonusType::DISGUISED));
	ASSERT_TRUE(observerView.getHeroInfo(caster, info, observer));
	EXPECT_EQ(info.army.at(SlotID(0)).getCount(), realCount);
	expectViewAir(true);
}

INSTANTIATE_TEST_SUITE_P(TurnOrder, RealmDisguiseTest, testing::Bool());

TEST_F(SharedMageGuildsTest, RealmTownPortalIVOffersTownWithVisitorAndArrivesInGarrison)
{
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC, JsonNode(true));
	JsonNode catalog;
	auto & version = catalog["core:townPortal"]["4"];
	version["heroLevel"].Integer() = 17;
	version["price"].Integer() = 50;
	version["mana"].Integer() = 100;
	map()->overrideGameSetting(EGameSettings::SPELLS_REALM_MAGIC_CATALOG, catalog);
	const SpellID portal(SpellID::decode("core:townPortal"));
	attackerSideHero->level = 22;
	attackerSideHero->learnRealmMagicVersion(portal, 4);
	attackerSideHero->mana = 200;
	attackerSideHero->setMovementPoints(1000);

	gameHandler->setOwner(defenderSideHero, PlayerColor(0));
	ASSERT_TRUE(gameHandler->moveHero(defenderSideHero->id, defenderSideHero->convertFromVisitablePos(local->visitablePos()), EMovementMode::TOWN_PORTAL));
	ASSERT_EQ(local->getVisitingHero(), defenderSideHero);
	ASSERT_EQ(local->getGarrisonHero(), nullptr);

	TownSelectionEnvironment environment(gameHandler.get());
	AdventureSpellCastParameters parameters;
	parameters.caster = attackerSideHero;
	parameters.pos = int3(-1, -1, -1);
	ASSERT_TRUE(portal.toSpell()->adventureCast(&environment, parameters));
	ASSERT_TRUE(vstd::contains(environment.offered, local->id));
	EXPECT_EQ(attackerSideHero->mana, 200);
	EXPECT_EQ(attackerSideHero->movementPointsRemaining(), 1000);

	parameters.pos = local->visitablePos();
	portal.toSpell()->getAdventureMechanics().performCast(&environment, parameters);
	EXPECT_EQ(local->getVisitingHero(), defenderSideHero);
	EXPECT_EQ(local->getGarrisonHero(), attackerSideHero);
	EXPECT_EQ(attackerSideHero->mana, 100);
	EXPECT_EQ(attackerSideHero->movementPointsRemaining(), 700);
}

TEST_F(SharedMageGuildsTest, RemoteConstructionTeachesGarrisonAndOnlyNewSpellsProduceNotice)
{
	gameState()->players.at(PlayerColor(0)).human = true;
	attackerSideHero->pos = local->visitablePos() + attackerSideHero->getVisitableOffset();
	local->setGarrisonedHero(attackerSideHero);
	remote->removeBuilding(BuildingID::MAGES_GUILD_5);
	NewStructures construction;
	construction.tid = remote->id;
	construction.bid = {BuildingID::MAGES_GUILD_5};
	gameHandler->sendAndApply(construction);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
	ASSERT_EQ(archiveServer.notices.size(), 1u);
	EXPECT_EQ(archiveServer.notices.front().components.size(), 1u);
	construction.bid = {BuildingID::TOWN_HALL};
	gameHandler->sendAndApply(construction);
	EXPECT_EQ(archiveServer.notices.size(), 1u);
}

TEST_F(SharedMageGuildsTest, NewTurnRefreshesStationaryHeroWithoutRetroactiveNotice)
{
	gameState()->players.at(PlayerColor(0)).human = true;
	attackerSideHero->pos = local->visitablePos() + attackerSideHero->getVisitableOffset();
	local->setVisitingHero(attackerSideHero);
	NewTurn turn;
	turn.day = 2;
	gameHandler->sendAndApply(turn);
	EXPECT_TRUE(attackerSideHero->spellbookContainsSpell(SpellID::IMPLOSION));
	EXPECT_TRUE(archiveServer.notices.empty());
}

TEST_F(SharedMageGuildsTest, LibraryContributesTheAdditionalOfferedSpell)
{
	remote->spells.at(0) = {SpellID::MAGIC_ARROW, SpellID::HASTE, SpellID::SLOW,
		SpellID::SHIELD, SpellID::STONE_SKIN, SpellID::BLESS};
	EXPECT_FALSE(gameState()->getArcaneArchive(PlayerColor(0)).count(SpellID::BLESS));
	NewStructures construction;
	construction.tid = remote->id;
	construction.bid = {remote->getTown()->getBuildingType(BuildingSubID::LIBRARY)};
	gameHandler->sendAndApply(construction);
	EXPECT_TRUE(gameState()->getArcaneArchive(PlayerColor(0)).count(SpellID::BLESS));
}

TEST_F(SharedMageGuildsTest, LargeAuroraAdditionUsesOneTextNotice)
{
	gameState()->players.at(PlayerColor(0)).human = true;
	NewStructures construction;
	construction.tid = enemy->id;
	construction.bid = {enemy->getTown()->getBuildingType(BuildingSubID::AURORA_BOREALIS)};
	gameHandler->sendAndApply(construction);
	archiveServer.notices.clear();
	gameHandler->setOwner(enemy, PlayerColor(0));
	ASSERT_EQ(archiveServer.notices.size(), 1u);
	EXPECT_TRUE(archiveServer.notices.front().components.empty());
	EXPECT_GT(gameState()->getArcaneArchive(PlayerColor(0)).size(), 8u);
}

TEST(ArcaneWebModuleTest, ActiveModulesMatchConfiguration)
{
	const char * selected = std::getenv("ARCANE_WEB_MODULES");
	if(!selected)
		GTEST_SKIP() << "Requires an isolated module-combination profile";
	const std::string combination(selected);
	ASSERT_EQ(combination.size(), 2u);
	const bool arcaneWeb = combination.at(0) == '1';
	const bool lncl = combination.at(1) == '1';
	EXPECT_EQ(LIBRARY->settingsHandler->getBoolean(EGameSettings::TOWNS_SHARED_MAGE_GUILDS), arcaneWeb);
	EXPECT_EQ(LIBRARY->settingsHandler->getBoolean(EGameSettings::SPELLS_LEARN_NOW_CAST_LATER), lncl);
	EXPECT_EQ(LIBRARY->settingsHandler->getBoolean(EGameSettings::SPELLS_ARCANE_ARCHIVE_PERSONAL), arcaneWeb && lncl);
	const auto & mods = LIBRARY->modh->getActiveMods();
	EXPECT_EQ(vstd::contains(mods, std::string("further-horizons.arcane-web-lncl")), arcaneWeb && lncl);
	EXPECT_EQ(CResourceHandler::get()->existsResource(ResourcePath("SPRITES/arcaneArchive/library", EResType::IMAGE)), arcaneWeb);
}

TEST(ArcaneWebSettings, LegacySaveDoesNotActivateNewRulesFromInstalledModules)
{
	GameSettings restored;
	JsonNode enabled;
	enabled["towns"]["sharedMageGuilds"].Bool() = true;
	enabled["spells"]["arcaneArchivePersonal"].Bool() = true;
	restored.loadBase(enabled);
	CMemorySerializer memory;
	memory.oser & JsonNode();
	memory.iser.version = ESerializationVersion::UPSTREAM_CURRENT;
	memory.iser & restored;
	EXPECT_FALSE(restored.getBoolean(EGameSettings::TOWNS_SHARED_MAGE_GUILDS));
	EXPECT_FALSE(restored.getBoolean(EGameSettings::SPELLS_ARCANE_ARCHIVE_PERSONAL));
	EXPECT_TRUE(memory.isFullyRead());
}

TEST(ArcaneWebSettings, InvalidModValuesRetainBooleanDefaultsAndInvalidSaveIsRejected)
{
	for(const auto & path : {std::pair{"towns", "sharedMageGuilds"}, std::pair{"spells", "arcaneArchivePersonal"}})
	{
		GameSettings settings;
		settings.loadBase(LIBRARY->settingsHandler->getFullConfig());
		JsonNode invalid;
		invalid[path.first][path.second].String() = "enabled";
		settings.loadBase(invalid);
		EXPECT_FALSE(settings.getBoolean(EGameSettings::TOWNS_SHARED_MAGE_GUILDS));
		EXPECT_FALSE(settings.getBoolean(EGameSettings::SPELLS_ARCANE_ARCHIVE_PERSONAL));
		CMemorySerializer memory;
		memory.oser & invalid;
		memory.iser.version = ESerializationVersion::CURRENT;
		EXPECT_THROW(memory.iser & settings, std::runtime_error);
	}
}
}
