#pragma once

#include "CWindowObject.h"
#include "../RealmMagicAppearance.h"
#include "render/Colors.h"

class CButton;
class CLabel;
class CMultiLineLabel;
class CSpell;
class CTextInput;
class CRealmMagicSpellButton;
class CPicture;
class CGTownInstance;

class CRealmMagicWindow final : public CWindowObject
{
	struct SpellEntry
	{
		const CSpell * spell;
		int level;
		std::shared_ptr<CRealmMagicSpellButton> button;
	};
	std::vector<std::shared_ptr<CIntObject>> entries;
	std::vector<SpellEntry> spellButtons;
	std::vector<std::shared_ptr<CIntObject>> knowledgeIndicators;
	std::set<const CIntObject *> hiddenLayoutWidgets;
	RealmMagicAppearance appearance;
	JsonNode rowStyle;
	std::shared_ptr<CIntObject> realmTitleWidget;
	std::array<std::shared_ptr<CLabel>, 3> displayValues;
	struct CurrencyIcon
	{
		std::shared_ptr<CPicture> knowledge;
		std::shared_ptr<CPicture> arcana;
		Point origin;
		bool refund;
	};
	std::vector<CurrencyIcon> currencyIcons;
	struct LayoutTextCopy
	{
		std::shared_ptr<CLabel> source;
		std::shared_ptr<CLabel> target;
		bool refund;
	};
	std::vector<LayoutTextCopy> layoutTextCopies;
	std::shared_ptr<CLabel> arcaneKnowledge;
	std::shared_ptr<CLabel> highArcana;
	std::shared_ptr<CLabel> title;
	std::shared_ptr<CMultiLineLabel> description;
	std::array<std::shared_ptr<CLabel>, 4> researchValues;
	std::shared_ptr<CLabel> refundLabel;
	std::shared_ptr<CLabel> refundOrigin;
	std::array<int, 5> rowPages{};
	std::array<std::shared_ptr<CButton>, 5> previousPage;
	std::array<std::shared_ptr<CButton>, 5> nextPage;
	std::string searchQuery;
	std::shared_ptr<CButton> research;
	std::shared_ptr<CLabel> researchText;
	std::function<void()> toggleSearch;
	ColorRGBA researchEnabledColor = Colors::WHITE;
	std::shared_ptr<CTextInput> search;
	std::shared_ptr<CPicture> searchPlate;
	const CSpell * selectedSpell = nullptr;
	int selectedLevel = 0;
	bool wide;
	int64_t lastAK = -1;
	int64_t lastHA = -1;
	int lastPurchasedLevel = -1;

	void refresh();
	void refreshNative();
	void select(const CSpell * spell, int level);
	void layoutSpellRows();

public:
	static std::shared_ptr<CIntObject> townActiveSpellsIcon(const Point & position, const CGTownInstance * town);
	static void showActiveSpells(const CGTownInstance * town = nullptr);
	CRealmMagicWindow();
	void showAll(Canvas & to) override;
	void tick(uint32_t msPassed) override;
	void keyPressed(EShortcut key) override;
};
