/*
 * RealmMagic.h, part of VCMI engine
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include "../IGameSettings.h"
#include "../json/JsonNode.h"
#include "../int3.h"

class CGHeroInstance;
class IGameInfoCallback;
class CTown;
class BuildingID;

namespace RealmMagic
{
/// Reuses reachability fields until isCurrent() detects a change in map objects or access permissions.
class DLL_LINKAGE TravelAccessQuery
{
	struct Impl;
	std::unique_ptr<Impl> impl;
public:
	TravelAccessQuery(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source);
	~TravelAccessQuery();
	bool isCurrent() const;
	bool isAllowed(const int3 & destination);
	bool canLand(const int3 & destination);
};

/// Shares reachability between origins connected by unguarded, bidirectional land movement in one map state.
class DLL_LINKAGE TravelAccessCache
{
	struct Impl;
	std::unique_ptr<Impl> impl;
public:
	TravelAccessCache(const IGameInfoCallback & cb, const CGHeroInstance & hero);
	~TravelAccessCache();
	TravelAccessQuery & from(const int3 & origin);
};

struct DLL_LINKAGE ConstructionReward
{
	int amount;
	bool highArcana;
};
DLL_LINKAGE std::optional<ConstructionReward> constructionReward(const CTown & town, BuildingID building);
DLL_LINKAGE bool isTravelDestinationAllowed(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & source, const int3 & destination);
DLL_LINKAGE bool canLandAfterFly(const IGameInfoCallback & cb, const CGHeroInstance & hero, const int3 & destination);

inline bool withinRadius(const int3 & source, const int3 & target, int64_t radius, int planePenalty = 0)
{
	const auto available = radius - (source.z != target.z ? planePenalty : 0);
	if(available < 0)
		return false;
	const int64_t dx = int64_t(source.x) - target.x;
	const int64_t dy = int64_t(source.y) - target.y;
	if(available >= std::abs(dx) + std::abs(dy))
		return true;
	return dx * dx + dy * dy <= available * available;
}

inline constexpr int townPortalPlanePenalty = 5;

inline int64_t townPortalRadius(int level, int64_t power)
{
	return level == 3 ? std::min<int64_t>(15, 5 + power) : std::min<int64_t>(30, 10 + power);
}

inline int comparePortalDistance(const int3 & source, const int3 & left, const int3 & right)
{
	const int64_t leftSquared = source.dist2dSQ(left);
	const int64_t rightSquared = source.dist2dSQ(right);
	const bool leftChangesPlane = source.z != left.z;
	const bool rightChangesPlane = source.z != right.z;
	if(leftChangesPlane == rightChangesPlane)
		return (leftSquared > rightSquared) - (leftSquared < rightSquared);
	if(rightChangesPlane)
		return -comparePortalDistance(source, right, left);

	// Compare sqrt(leftSquared) + 5 to sqrt(rightSquared) without rounding.
	const auto difference = rightSquared - leftSquared - 25;
	if(difference < 0)
		return 1;
	const auto crossed = 100 * leftSquared;
	return (crossed > difference * difference) - (crossed < difference * difference);
}

struct Version
{
	int level = 0;
	int heroLevel = 0;
	int price = 0;
	int mana = 0;

	bool usesHighArcana() const { return level >= 4; }
};

inline std::vector<Version> versions(const IGameSettings & settings, const std::string & spellKey)
{
	if(!settings.getBoolean(EGameSettings::SPELLS_REALM_MAGIC))
		return {};

	std::vector<Version> result;
	for(const auto & [levelKey, data] : settings.getValue(EGameSettings::SPELLS_REALM_MAGIC_CATALOG)[spellKey].Struct())
	{
		if(levelKey.size() != 1 || levelKey.front() < '1' || levelKey.front() > '5')
			continue;

		if(!data.isStruct() || !data["heroLevel"].isNumber() || !data["price"].isNumber() || !data["mana"].isNumber())
			continue;
		const auto heroLevel = data["heroLevel"].Integer();
		const auto price = data["price"].Integer();
		const auto mana = data["mana"].Integer();
		if(heroLevel < 1 || heroLevel > INT32_MAX || price < 1 || price > INT32_MAX || mana < 0 || mana > INT32_MAX)
			continue;

		result.push_back({levelKey.front() - '0', static_cast<int>(heroLevel), static_cast<int>(price), static_cast<int>(mana)});
	}
	return result;
}

inline bool isResearchSpell(const IGameSettings & settings, const std::string & spellKey)
{
	return !versions(settings, spellKey).empty();
}

struct ResearchPrice
{
	int64_t arcaneKnowledge;
	int64_t highArcana;
};

inline std::optional<ResearchPrice> researchBalances(int64_t arcaneKnowledge, int64_t highArcana, const Version & target, const Version * previous)
{
	if(previous && previous->level >= target.level)
		return std::nullopt;

	auto & payment = target.usesHighArcana() ? highArcana : arcaneKnowledge;
	const bool sameCurrency = previous && previous->usesHighArcana() == target.usesHighArcana();
	const int required = sameCurrency ? target.price - previous->price : target.price;
	if(payment < required)
		return std::nullopt;

	payment -= required;
	if(previous && !sameCurrency)
		(previous->usesHighArcana() ? highArcana : arcaneKnowledge) += previous->price;

	return ResearchPrice{arcaneKnowledge, highArcana};
}
}
