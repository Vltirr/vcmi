/*
 * CSpellWindow.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CWindowObject.h"
#include "../widgets/IVideoHolder.h"

class CGHeroInstance;
class SpellbookSchoolTabs;
class CGTownInstance;
class CSpell;

class IImage;
class CanvasImage;
class CAnimImage;
class CPicture;
class CLabel;
class CGStatusBar;
class CPlayerInterface;
class CSpellWindow;
class CTextInput;
class TransparentFilledRectangle;
class CToggleButton;
class VideoWidgetOnce;

/// The spell window
class CSpellWindow : public CWindowObject, public IVideoHolder
{
	class LevelTab;
	class Favorites;
	struct SpellEntry
	{
		const CSpell * spell;
		int realmLevel = 0;
		operator const CSpell *() const { return spell; }
		const CSpell * operator->() const { return spell; }
	};
	class SpellArea : public CIntObject
	{
		const CSpell * mySpell;
		int schoolLevel; //range: 0 none, 3 - expert
		int realmLevel = 0;
		std::string temporaryRequirement;
		CSpellWindow * owner;
		std::shared_ptr<CPicture> image;
		std::shared_ptr<CPicture> schoolBorder;
		std::shared_ptr<CLabel> name;
		std::shared_ptr<CLabel> level;
		std::shared_ptr<CLabel> cost;
		std::string learnedSpellRequirement() const;
		Rect favoriteArea() const;
		bool favoriteHovered = false;
	public:
		SpellArea(Rect pos, CSpellWindow * owner);
		~SpellArea();
		void setSpell(const CSpell * spell, int version = 0);

		void clickPressed(const Point & cursorPosition) override;
		void showPopupWindow(const Point & cursorPosition) override;
		void hover(bool on) override;
		void mouseMoved(const Point & cursorPosition, const Point & lastUpdateDistance) override;
		bool receiveEvent(const Point & cursorPosition, int eventType) const override;
		void showAll(Canvas & to) override;
	};

	class InteractiveArea : public CIntObject
	{
		std::function<void()> onLeft;
		std::function<void()> onRight;
		std::function<bool(const Point &)> excludesPoint;
		CSpellWindow * owner;
		bool turnOnRelease = false;

		std::string hoverText;
		std::string helpText;
		void activateLeft();
	public:
		void clickPressed(const Point & cursorPosition) override;
		void clickReleased(const Point & cursorPosition) override;
		void showPopupWindow(const Point & cursorPosition) override;
		void hover(bool on) override;

		InteractiveArea(const Rect &myRect, const std::function<void()> & funcL, int helpTextId, CSpellWindow * _owner, bool turnOnRelease = false);
		InteractiveArea(const Rect &myRect, const std::function<void()> & funcL, std::string textId, CSpellWindow * _owner);
		InteractiveArea(const Rect &myRect, const std::function<void()> & funcL, CSpellWindow * _owner);
		void setHelp(const std::string & hover, const std::string & help);
		void setSchoolAction(SpellSchool school);
		void setHitExclusion(std::function<bool(const Point &)> predicate);
		bool receiveEvent(const Point & position, int eventType) const override;
	};

	std::shared_ptr<CPicture> leftCorner;
	std::shared_ptr<CPicture> rightCorner;

	// clickable page-turn areas
	std::shared_ptr<InteractiveArea> leftCornerArea;
	std::shared_ptr<InteractiveArea> rightCornerArea;

	std::shared_ptr<SpellbookSchoolTabs> schoolTab;
	std::vector<std::shared_ptr<CAnimImage>> schoolTabCustom;
	std::vector<std::shared_ptr<InteractiveArea>> customSchoolAreas;
	std::shared_ptr<CAnimImage> schoolPicture;
	std::shared_ptr<CPicture> schoolPictureCustom;

	std::array<std::shared_ptr<SpellArea>, 24> spellAreas;
	std::shared_ptr<CLabel> mana;
	std::shared_ptr<InteractiveArea> manaArea;
	std::shared_ptr<CGStatusBar> statusBar;

	std::vector<std::shared_ptr<InteractiveArea>> interactiveAreas;

	std::shared_ptr<CTextInput> searchBox;
	std::shared_ptr<TransparentFilledRectangle> searchBoxRectangle;
	std::shared_ptr<CLabel> searchBoxDescription;
	std::shared_ptr<CPicture> searchQuill;
	std::shared_ptr<CPicture> clearSearch;
	std::shared_ptr<CLabel> emptyResults;
	std::array<std::shared_ptr<LevelTab>, 6> levelTabs;
	std::array<std::shared_ptr<CPicture>, 2> contextRibbons;
	std::array<std::shared_ptr<CPicture>, 2> footerArtwork;
	std::shared_ptr<InteractiveArea> contextArea;
	std::shared_ptr<IImage> levelHelpBackground;
	std::shared_ptr<Favorites> favorites;
	unsigned selectedLevels = 0;
	bool positionedHelp = false;
	std::string hoverHelp;
	Rect hoverHelpAnchor;
	uint32_t hoverHelpDelay = 0;
	bool enhancedLayout = false;

	void buildEnhancedBackground(bool archive);
	void buildLevelTabs();
	void selectLevel(int level, bool additive);
	void setHoverHelp(const std::string & text);
	void drawHoverHelp(Canvas & to);
	void updateContextRibbon();

	std::shared_ptr<CToggleButton> showAllSpells;
	std::shared_ptr<CLabel> showAllSpellsDescription;
	std::shared_ptr<CPicture> availabilityBookmark;
	std::array<std::shared_ptr<CPicture>, 2> availabilityBookmarkIcons;
	std::shared_ptr<InteractiveArea> availabilityBookmarkArea;
	bool showOnlyCastableSpells = false;

	std::shared_ptr<VideoWidgetOnce> video;

	bool isBigSpellbook;
	int spellsPerPage;
	int offL;
	int offR;
	int offRM;
	int offT;
	int offB;

	std::map<SpellSchool, int> sitesPerTabAdv;
	std::map<SpellSchool, int> sitesPerTabBattle;

	const int MAX_CUSTOM_SPELL_SCHOOLS = 5;
	const int MAX_CUSTOM_SPELL_SCHOOLS_BIG = 6;
	std::vector<SpellSchool> customSpellSchools;

	bool battleSpellsOnly; //if true, only battle spells are displayed; if false, only adventure map spells are displayed
	SpellSchool selectedTab;
	std::vector<SpellSchool> additionalSchools;
	bool matchesSchool(const CSpell & spell) const;
	bool hasSchoolHeader() const;
	void addSchool(SpellSchool school);
	int currentPage; //changes when corners are clicked
	std::vector<SpellEntry> mySpells;
	std::optional<PlayerColor> archiveOwner;
	std::map<SpellID, std::vector<ObjectInstanceID>> archiveSpells;
	std::shared_ptr<CanvasImage> archiveBackdrop;
	std::shared_ptr<CanvasImage> archiveBlurredBackdrop;
	Point archiveBackdropSize;
	int archiveBackdropScaling = 0;
	double archiveDarkness = 0.35;
	double archiveBlurMix = 1.0;
	Point archiveBackdropPosition;
	Point archiveBookOffset;
	bool personalArchive = false;
	void updateArchiveLayout();
	void updateArchiveBackdrop();
	std::string archiveDescription(const CSpell * spell) const;

	const CGHeroInstance * myHero; //hero whose spells are presented
	CPlayerInterface * myInt;

	void processSpells();
	bool isSpellUnavailable(const CSpell * spell) const;
	std::string spellTemporaryBlockReason(const CSpell * spell) const;
	int displayedSpellLevel(const CSpell * spell) const;
	int displayedRealmMagicLevel(const CSpell * spell) const;
	std::string displayedSpellDescription(const CSpell * spell, int schoolLevel, int realmLevel = 0) const;
	bool isSpellBlockedByWisdom(const CSpell * spell, int realmLevel = 0) const;
	void toggleSpellAvailability();
	void updateAvailabilityBookmark();
	void searchInput();
	void refreshSpells(int page);
	void computeSpellsPerArea(); //recalculates spellAreas::mySpell

	void setSchoolImages(SpellSchool school);

	void setCurrentPage(int value);
	void turnPageLeft();
	void turnPageRight();

	void onVideoPlaybackFinished() override;

	bool openOnBattleSpells;
	std::function<void(SpellID)> onSpellSelect; //external processing of selected spell

public:
	CSpellWindow(const CGHeroInstance * _myHero, CPlayerInterface * _myInt, bool openOnBattleSpells = true, const std::function<void(SpellID)> & onSpellSelect = nullptr, const CGTownInstance * archiveTown = nullptr);
	~CSpellWindow();

	void fexitb();
	void fadvSpellsb();
	void fbattleSpellsb();
	void toggleSearchBoxFocus();
	void fmanaPtsb();

	void fLcornerb();
	void fRcornerb();

	void selectSchool(SpellSchool school);
	int pagesWithinCurrentTab();

	void keyPressed(EShortcut key) override;
	void tick(uint32_t msPassed) override;

	void show(Canvas & to) override;
	void showAll(Canvas & to) override;
	void onScreenResize() override;
};
