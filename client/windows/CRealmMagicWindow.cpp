#include "StdInc.h"
#include "CRealmMagicWindow.h"
#include "GUIClasses.h"
#include "CMessage.h"

#include "../CPlayerInterface.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../gui/Shortcut.h"
#include "../gui/WindowHandler.h"
#include "../widgets/Buttons.h"
#include "../widgets/CTextInput.h"
#include "../widgets/Images.h"
#include "../widgets/TextControls.h"
#include "../widgets/MiscWidgets.h"
#include "render/Canvas.h"
#include "render/IImage.h"
#include "../render/IRenderHandler.h"
#include "render/IFont.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/logging/CLogger.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/spells/CSpell.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/spells/RealmMagic.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/TextOperations.h"
#include "../../lib/mapObjects/CGTownInstance.h"

namespace
{
bool wideObservatory()
{
	const auto size = ENGINE->screenDimensions();
	return size.x >= 1280 && size.y >= 720;
}

ImagePath observatoryBackground()
{
	const RealmMagicAppearance appearance;
	const auto & background = appearance.board["resolutions"][wideObservatory() ? "1280x720" : "800x600"]["background"];
	if(background.isString() && CResourceHandler::get()->existsResource(ResourcePath("SPRITES/" + background.String(), EResType::IMAGE)))
		return ImagePath::builtin(background.String());
	const JsonNode config(JsonPath::builtin("config/widgets/realmMagic.json"));
	const auto & legacyAppearance = config["appearance"];
	const std::string variant = legacyAppearance.isString() && legacyAppearance.String() == "sin-cartografia" ? "sin-cartografia" : "con-cartografia";
	return ImagePath::builtin("realmMagic/layout-editor/" + variant + (wideObservatory() ? "-1280x720.png" : "-800x600.png"));
}

std::string tr(const std::string & key)
{
	return LIBRARY->generaltexth->translate("vcmi.realmMagic." + key);
}

std::string currency(const RealmMagic::Version & version)
{
	return version.usesHighArcana() ? "HA" : "AK";
}

Point textInkCenter(const std::vector<std::string> & lines, EFonts fontId)
{
	const auto font = ENGINE->renderHandler().loadFont(fontId);
	Point textSize(0, font->getLineHeight() * lines.size());
	for(const auto & line : lines)
		textSize.x = std::max<int>(textSize.x, font->getStringWidth(line));

	const Point padding(2, 2);
	Canvas sample(textSize + padding * 2, CanvasScalingPolicy::AUTO);
	sample.drawText(padding, fontId, Colors::WHITE, ETextAlignment::TOPLEFT, lines);
	const auto area = sample.getRenderArea();
	Point first = area.dimensions();
	Point last(-1, -1);
	for(int y = 0; y < area.h; ++y)
		for(int x = 0; x < area.w; ++x)
		{
			const auto pixel = sample.getPixel(Point(x, y));
			if(pixel.a < 64 || pixel.r < 128)
				continue;
			first.x = std::min(first.x, x);
			first.y = std::min(first.y, y);
			last.x = std::max(last.x, x);
			last.y = std::max(last.y, y);
		}
	if(last.x < first.x)
		return textSize / 2;

	const double pixelsPerUnit = sample.getScalingFactor();
	const Point inkCenter(std::lround((first.x + last.x + 1) / (2 * pixelsPerUnit)), std::lround((first.y + last.y + 1) / (2 * pixelsPerUnit)));
	return inkCenter - padding;
}

class RealmTownEffectIcon final : public LRClickableArea
{
	std::shared_ptr<CPicture> glyph;
public:
	RealmTownEffectIcon(const Point & position, const CGTownInstance * town)
		: LRClickableArea(Rect(position, Point(18, 18)), [town]() { CRealmMagicWindow::showActiveSpells(town); }, []() { GAME->interface()->showInfoDialog(tr("activeSpells")); })
	{
		OBJECT_CONSTRUCTION;
		auto path = RealmMagicAppearance().icon("active", "realmMagic/glyph-active-spells.png");
		if(path == "realmMagic/glyph-active-spells.png" && CResourceHandler::get()->existsResource(ResourcePath("SPRITES/realmMagic/town-active-spells.png", EResType::IMAGE)))
			path = "realmMagic/town-active-spells.png";
		glyph = std::make_shared<CPicture>(ImagePath::builtin(path), Point(1, 1));
		if(glyph->pos.dimensions() != Point(16, 16))
			glyph->scaleTo(Point(16, 16));
		glyph->removeUsedEvents(LCLICK | SHOW_POPUP);
		setRedrawParent(true);
	}
};
}

class CRealmMagicSpellButton final : public CButton
{
	std::shared_ptr<IImage> illustration;
	std::shared_ptr<IImage> halo;
	std::shared_ptr<IImage> selectionOutline;
	bool available = false;
	bool selected = false;
	uint8_t brightness = 255;

public:
	CRealmMagicSpellButton(Point position, const AnimationPath & animation, int frame, const std::string & name, std::function<void()> callback, const JsonNode & style)
		: CButton(position, animation, CButton::tooltip(name), callback)
		, illustration(ENGINE->renderHandler().loadImage(animation, frame, 0, EImageBlitMode::SIMPLE))
		, halo(ENGINE->renderHandler().loadImage(ImagePath::builtin(style["available"].isString() ? style["available"].String() : "realmMagic/research-available.png"), EImageBlitMode::SIMPLE))
		, selectionOutline(ENGINE->renderHandler().loadImage(ImagePath::builtin(style["selected"].isString() ? style["selected"].String() : "realmMagic/selection-outline.png"), EImageBlitMode::SIMPLE))
	{
		setImageOrder(frame, frame, frame, frame);
		halo->setAlpha(190);
		setRedrawParent(true);
	}

	void setResearchState(bool researched, bool affordable, bool isSelected)
	{
		const bool newAvailable = !researched && affordable;
		const uint8_t newBrightness = researched ? 255 : affordable ? 215 : 110;
		if(available == newAvailable && selected == isSelected && brightness == newBrightness)
			return;
		available = newAvailable;
		selected = isSelected;
		brightness = newBrightness;
		illustration->setBrightness(brightness);
		redraw();
	}

	void show(Canvas &) override
	{
		// Translucent layers need the window background restored before each repaint.
	}

	void showAll(Canvas & to) override
	{
		if(available)
			to.draw(halo, pos.topLeft());
		if(selected)
			to.draw(selectionOutline, pos.topLeft());
		to.draw(illustration, pos.topLeft());
	}
};

CRealmMagicWindow::CRealmMagicWindow()
	: CWindowObject(0, observatoryBackground())
	, wide(wideObservatory())
{
	OBJECT_CONSTRUCTION;
	addUsedEvents(TIME | KEYBOARD);

	const int width = wide ? 1280 : 800;
	const JsonNode layoutConfig(JsonPath::builtin("config/widgets/realmMagic.json"));
	const auto resolution = wide ? "1280x720" : "800x600";
	const auto & layout = appearance.board.isStruct() ? appearance.board["layouts"][resolution] : layoutConfig["layouts"][resolution];
	rowStyle = appearance.board["resolutions"][resolution];
	const bool editorControlGeometry = rowStyle["editorControlGeometry"].Bool();
	auto icon = [&](const std::string & name, const std::string & fallback) { return appearance.icon(name, fallback); };
	auto control = [&](const std::string & name, const std::string & fallback)
	{
		const auto & value = rowStyle["buttons"][name];
		return AnimationPath::builtin(value.isString() ? value.String() : fallback);
	};
	auto rectangle = [&](const std::string & id)
	{
		const auto & node = layout[id];
		if(!node.isStruct() || !node["x"].isNumber() || !node["y"].isNumber() || !node["w"].isNumber() || !node["h"].isNumber())
		{
			logGlobal->error("Realm Magic layout %s: invalid rectangle; using fallback", id);
			return Rect(64, wide ? 602 : 472, 100, 16);
		}
		const int x = std::clamp(static_cast<int>(node["x"].Float()), 0, width - 1);
		const int y = std::clamp(static_cast<int>(node["y"].Float()), 0, (wide ? 720 : 600) - 1);
		return Rect(x, y, std::clamp(static_cast<int>(node["w"].Float()), 1, width - x), std::clamp(static_cast<int>(node["h"].Float()), 1, (wide ? 720 : 600) - y));
	};
	auto contentRectangle = [&](const std::string & id)
	{
		auto rect = rectangle(id);
		const auto & padding = layout[id]["padding"];
		if(!padding.isStruct())
			return rect;
		auto inset = [&](const std::string & side, int limit)
		{
			const auto & value = padding[side];
			return value.isNumber() ? std::clamp(static_cast<int>(value.Float()), 0, limit) : 0;
		};
		const int left = inset("left", rect.w - 1);
		const int right = inset("right", rect.w - left - 1);
		const int top = inset("top", rect.h - 1);
		const int bottom = inset("bottom", rect.h - top - 1);
		return Rect(rect.x + left, rect.y + top, rect.w - left - right, rect.h - top - bottom);
	};
	auto applyVisibility = [&](const std::string & id, auto widget)
	{
		const auto & visible = layout[id]["visible"];
		if(visible.isBool() && !visible.Bool())
		{
			widget->disable();
			hiddenLayoutWidgets.insert(widget.get());
		}
		return widget;
	};
	auto font = [&](const std::string & id)
	{
		const auto & value = layout[id]["font"];
		const std::string name = value.isString() ? value.String() : "small";
		const std::array<std::string, 3> families = {"serif", "serifBold", "sans"};
		const auto & shadow = layout[id]["shadow"];
		auto fontProfile = [&](size_t family, int size)
		{
			const bool alternateShadow = shadow.isBool() && shadow.Bool() != (family != 2);
			const auto base = alternateShadow ? FONT_REALM_ALTERNATE_SHADOW_9 : FONT_REALM_SERIF_9;
			return static_cast<EFonts>(base + family * 16 + size - 9);
		};
		for(size_t family = 0; family < families.size(); ++family)
			for(int size = 9; size <= 24; ++size)
				if(name == families[family] + "-" + std::to_string(size))
					return fontProfile(family, size);
		if(name == "tiny") return fontProfile(2, 9);
		if(name == "medium") return fontProfile(1, 13);
		if(name == "big") return fontProfile(1, 18);
		return fontProfile(0, 11);
	};
	auto color = [&](const std::string & id)
	{
		const auto & value = layout[id]["color"];
		return value.isString() ? Colors::parseColor(value.String()).value_or(Colors::WHITE) : Colors::WHITE;
	};
	std::map<std::string, std::shared_ptr<CLabel>> layoutLabels;
	auto label = [&](const std::string & id, const std::string & text = std::string())
	{
		const auto & value = layout[id]["align"];
		const std::string align = value.isString() ? value.String() : "left";
		const auto & verticalValue = layout[id]["valign"];
		const std::string vertical = verticalValue.isString() ? verticalValue.String() : "center";
		const int row = vertical == "bottom" ? 2 : vertical == "center" ? 1 : 0;
		const int column = align == "right" ? 2 : align == "center" ? 1 : 0;
		const auto alignment = static_cast<ETextAlignment>(row * 3 + column);
		auto area = contentRectangle(id);
		const int lineHeight = ENGINE->renderHandler().loadFont(font(id))->getLineHeight();
		if(area.h < lineHeight)
		{
			if(row == 1) area.y -= (lineHeight - area.h) / 2;
			if(row == 2) area.y -= lineHeight - area.h;
			area.h = lineHeight;
		}
		auto result = applyVisibility(id, std::make_shared<CMultiLineLabel>(area, font(id), alignment, color(id), text));
		layoutLabels.emplace(id, result);
		return result;
	};
	auto picture = [&](const std::string & id, const std::string & asset)
	{
		const auto rect = rectangle(id);
		std::string path = "realmMagic/" + asset;
		const auto & plate = rowStyle["plates"][id];
		if(plate.isString()) path = plate.String();
		if(asset.ends_with("knowledge-24.png")) path = icon("knowledge", path);
		if(asset.ends_with("high-arcana-24.png")) path = icon("arcana", path);
		auto result = std::make_shared<CPicture>(ImagePath::builtin(path), rect.topLeft());
		if(result->pos.dimensions() != rect.dimensions())
			result->scaleTo(rect.dimensions());
		return applyVisibility(id, result);
	};
	auto buttonLayout = [&](const std::string & id, const std::shared_ptr<CButton> & button)
	{
		auto rect = rectangle(id);
		if(!editorControlGeometry && (id == "active" || id == "search" || id == "close"))
		{
			const int inset = wide ? 6 : 4;
			rect = Rect(rect.x + inset, rect.y + inset, rect.w - 2 * inset, rect.h - 2 * inset);
			button->moveBy(Point(inset, inset));
		}
		button->pos.w = rect.w;
		button->pos.h = rect.h;
		for(auto * child : button->children)
			if(auto * image = dynamic_cast<CAnimImage *>(child))
				image->setScale(rect.dimensions());
	};
	auto buttonGlyph = [&](const std::string & id, const std::string & asset)
	{
		auto result = std::make_shared<CPicture>(ImagePath::builtin(icon(id, "realmMagic/" + asset)), Point());
		const auto & glyphSize = rowStyle["utilityGlyphSize"][id];
		const int fallback = wide ? 20 : 16;
		const Point size = glyphSize.isVector() && glyphSize.Vector().size() == 2
			? Point(glyphSize[0].Integer(), glyphSize[1].Integer()) : Point(fallback, fallback);
		result->scaleTo(size);
		return result;
	};
	const auto & titleMode = layout["realmTitle"]["mode"];
	if(titleMode.isString() && titleMode.String() == "text")
	{
		const auto & text = layout["realmTitle"]["text"];
		realmTitleWidget = label("realmTitle", text.isString() ? text.String() : "Realm Magic");
	}
	else
		realmTitleWidget = picture("realmTitle", wide ? "title-relief-mid.png" : "title-relief-800.png");
	entries.push_back(realmTitleWidget);
	for(const auto & id : {"knowledge", "arcana"})
		entries.push_back(picture(std::string(id) + "Plate", wide ? "resource-wide.png" : "resource-compact-spaced.png"));
	arcaneKnowledge = label("knowledgeValue");
	highArcana = label("arcanaValue");
	knowledgeIndicators.push_back(picture("knowledgeIcon", "A/knowledge-24.png"));
	knowledgeIndicators.push_back(label("knowledgeLabel", tr("arcaneKnowledge")));
	knowledgeIndicators.push_back(arcaneKnowledge);
	entries.push_back(picture("arcanaIcon", "A/high-arcana-24.png"));
	entries.push_back(label("arcanaLabel", tr("highArcana")));
	title = label("spellTitle");
	entries.push_back(label("effectLabel", tr("effect")));
	description = label("description");
	const std::array<std::string, 4> fieldKeys = {"mana", "heroLevel", "price", "refund"};
	for(size_t index = 0; index < fieldKeys.size(); ++index)
	{
		auto fieldLabel = label(fieldKeys[index] + "Label", tr(fieldKeys[index]));
		entries.push_back(fieldLabel);
		if(index == 3)
			refundLabel = fieldLabel;
		researchValues[index] = label(fieldKeys[index] + "Value");
	}
	refundOrigin = label("refundOrigin");
	research = std::make_shared<CButton>(rectangle("research").topLeft(), control("research", "realmMagic/A/button-action"), CButton::tooltip(), [this]()
	{
		if(selectedSpell)
			GAME->interface()->cb->researchRealmMagic(selectedSpell->getId(), selectedLevel);
	});
	buttonLayout("research", research);
	const auto researchLabel = label("research", tr("research"));
	researchText = researchLabel;
	researchEnabledColor = color("research");
	auto researchOverlay = std::make_shared<CIntObject>();
	researchOverlay->pos = research->pos;
	researchOverlay->addChild(researchText.get());
	entries.push_back(researchText);
	research->setOverlay(researchOverlay);
	if(researchLabel->textSize.y > 0 && researchLabel->textSize.y <= researchLabel->pos.h)
	{
		const int verticalAlignment = vstd::to_underlying(researchLabel->alignment) / 3;
		const int textTop = researchLabel->pos.y + (researchLabel->pos.h - researchLabel->textSize.y) * verticalAlignment / 2;
		const int inkY = textTop + textInkCenter(researchLabel->getLines(), researchLabel->font).y;
		researchLabel->moveBy(Point(0, research->pos.center().y - inkY));
	}
	applyVisibility("research", research);
	research->setHoverEnabledWhenBlocked(true);
	const auto researchPosition = rectangle("research").topLeft();
	const auto firstUtility = rectangle("active");
	const auto lastUtility = rectangle("close");
	const Rect searchArea(firstUtility.x, std::max(firstUtility.y + firstUtility.h, lastUtility.y + lastUtility.h) + 4, lastUtility.x + lastUtility.w - firstUtility.x, 26);
	toggleSearch = [this, researchPosition, searchArea]()
	{
		if(!search->isDisabled())
		{
			search->setText("");
			searchQuery.clear();
			rowPages.fill(0);
			layoutSpellRows();
			search->disable();
			searchPlate->disable();
			research->moveTo(pos.topLeft() + researchPosition);
			redraw();
		}
		else
		{
			searchPlate->enable();
			search->enable();
			search->giveFocus();
			research->moveTo(pos.topLeft() + researchPosition + Point(0, std::max(0, searchArea.y + searchArea.h + 5 - researchPosition.y)));
			redraw();
		}
	};
	auto searchButton = std::make_shared<CButton>(rectangle("search").topLeft(), control("search", "realmMagic/A/button-small"), CButton::tooltip(tr("search")), toggleSearch);
	buttonLayout("search", searchButton);
	searchButton->setOverlay(buttonGlyph("search", "A/glyph-search.png"));
	entries.push_back(applyVisibility("search", searchButton));
	auto activeButton = std::make_shared<CButton>(rectangle("active").topLeft(), control("active", "realmMagic/A/button-small"), CButton::tooltip(tr("activeSpells")), []()
	{
		showActiveSpells();
	});
	buttonLayout("active", activeButton);
	activeButton->setOverlay(buttonGlyph("active", "glyph-active-spells.png"));
	entries.push_back(applyVisibility("active", activeButton));
	auto closeButton = std::make_shared<CButton>(rectangle("close").topLeft(), control("close", "realmMagic/A/button-small"), CButton::tooltip(), [this]() { close(); });
	buttonLayout("close", closeButton);
	closeButton->setOverlay(buttonGlyph("close", "A/glyph-close.png"));
	entries.push_back(applyVisibility("close", closeButton));
	const auto & plate = rowStyle["plates"]["knowledgePlate"];
	searchPlate = std::make_shared<CPicture>(ImagePath::builtin(plate.isString() ? plate.String() : (wide ? "realmMagic/resource-wide.png" : "realmMagic/resource-compact-spaced.png")), searchArea.topLeft());
	searchPlate->scaleTo(searchArea.dimensions());
	searchPlate->removeUsedEvents(LCLICK | SHOW_POPUP);
	searchPlate->disable();
	search = std::make_shared<CTextInput>(Rect(searchArea.topLeft() + Point(6, 3), searchArea.dimensions() - Point(12, 6)), FONT_SMALL, ETextAlignment::CENTERLEFT, false);
	search->setCallback([this](const std::string & query)
	{
		searchQuery = query;
		rowPages.fill(0);
		layoutSpellRows();
	});
	search->disable();

	std::vector<std::string> additionalControls;
	for(const auto & [id, node] : layout.Struct())
		if(id.rfind("extra_", 0) == 0)
			additionalControls.push_back(id);
	std::stable_sort(additionalControls.begin(), additionalControls.end(), [&](const auto & left, const auto & right)
	{
		const auto & a = layout[left]["order"];
		const auto & b = layout[right]["order"];
		return (a.isNumber() ? a.Float() : 0) < (b.isNumber() ? b.Float() : 0);
	});
	for(const auto & id : additionalControls)
	{
		const auto & node = layout[id];
		if(!node.isStruct() || !node["kind"].isString())
		{
			logGlobal->error("Realm Magic layout %s: invalid additional control; skipping", id);
			continue;
		}
		if(node["kind"].String() == "text" && node["text"].isString())
		{
			auto copy = label(id, node["text"].String());
			entries.push_back(copy);
			if(node["binding"].isString())
			{
				const auto & binding = node["binding"].String();
				const auto source = layoutLabels.find(binding);
				const std::array<std::string, 3> fields = {"range", "maxRange", "useLimit"};
				const auto field = std::find_if(fields.begin(), fields.end(), [&](const auto & key) { return binding == key + "Value" || binding == key + "Label"; });
				if(field != fields.end())
				{
					if(binding.ends_with("Label")) copy->setText(tr(*field));
					else displayValues[std::distance(fields.begin(), field)] = copy;
				}
				else if(binding.rfind("extra_", 0) != 0 && source != layoutLabels.end())
					layoutTextCopies.push_back({source->second, copy, binding.rfind("refund", 0) == 0});
				else if(binding == "realmTitle")
					copy->setText(layout["realmTitle"]["text"].isString() ? layout["realmTitle"]["text"].String() : "Realm Magic");
				else
					logGlobal->error("Realm Magic layout %s.binding: unknown source %s; using literal text", id, binding);
			}
		}
		else if(node["kind"].String() == "image" && node["asset"].isString()
			&& node["asset"].String().find("..") == std::string::npos
			&& CResourceHandler::get()->existsResource(ResourcePath("SPRITES/realmMagic/" + node["asset"].String(), EResType::IMAGE)))
		{
			if(node["binding"].isString() && (node["binding"].String() == "priceCurrency" || node["binding"].String() == "refundCurrency"))
			{
				auto knowledge = picture(id, "A/knowledge-24.png");
				auto arcana = picture(id, "A/high-arcana-24.png");
				currencyIcons.push_back({knowledge, arcana, rectangle(id).topLeft(), node["binding"].String() == "refundCurrency"});
				entries.push_back(knowledge);
				entries.push_back(arcana);
			}
			else entries.push_back(picture(id, node["asset"].String()));
		}
		else
			logGlobal->error("Realm Magic layout %s: invalid text or missing image; skipping", id);
	}

	const auto & cb = *GAME->interface()->cb;
	std::array<std::vector<std::pair<const CSpell *, RealmMagic::Version>>, 5> bands;
	std::vector<SpellID> allowedSpells;
	cb.getAllowedSpells(allowedSpells);
	for(const auto id : allowedSpells)
	{
		const auto * spell = id.toSpell();
		for(const auto & version : RealmMagic::versions(cb.getSettings(), spell->getJsonKey()))
			bands.at(version.level - 1).emplace_back(spell, version);
	}

	for(int level = 5; level >= 1; --level)
	{
		const auto & band = bands.at(level - 1);
		const int center = rowStyle["rows"].isVector() && rowStyle["rows"].Vector().size() == 5 ? rowStyle["rows"][5 - level].Float() : (wide ? 128 : 115) + (5 - level) * (wide ? 91 : 68);
		const int y = center - 32;
		const int levelX = rowStyle["levelX"].isNumber() ? rowStyle["levelX"].Float() : (wide ? 76 : 62);
		const auto & medallionRows = rowStyle["levelRows"];
		const int levelY = medallionRows.isVector() && medallionRows.Vector().size() == 5 ? medallionRows[5 - level].Integer() : center;
		const auto & boardSupport = rowStyle["levelSupport"];
		const auto supportPath = appearance.icon("level", rowStyle["levelSupportEmbedded"].Bool() ? "" :
			(boardSupport.isString() ? boardSupport.String() : "realmMagic/level-support.png"));
		if(!supportPath.empty())
		{
			auto support = std::make_shared<CPicture>(ImagePath::builtin(supportPath));
			support->moveTo(pos.topLeft() + Point(levelX - support->pos.w / 2, levelY - support->pos.h / 2));
			entries.push_back(support);
		}
		const auto ink = rowStyle["levelColor"].isString() ? Colors::parseColor(rowStyle["levelColor"].String()).value_or(Colors::YELLOW) : Colors::YELLOW;
		const std::string numeral = std::array{"I", "II", "III", "IV", "V"}.at(level - 1);
		const auto numeralPosition = Point(levelX, levelY) - textInkCenter({numeral}, FONT_MEDIUM);
		entries.push_back(std::make_shared<CLabel>(numeralPosition.x, numeralPosition.y, FONT_MEDIUM, ETextAlignment::TOPLEFT, ink, numeral));
		const int margin = wide ? 128 : 100;
		const bool arrows = rowStyle["arrowX"].isVector() && rowStyle["arrowX"].Vector().size() == 2;
		previousPage[level - 1] = std::make_shared<CButton>(Point(arrows ? rowStyle["arrowX"][0].Float() : margin, y + 16), control("page-left", "realmMagic/A/button-small"), CButton::tooltip(tr("previousSpells")), [this, level]() { --rowPages[level - 1]; layoutSpellRows(); });
		nextPage[level - 1] = std::make_shared<CButton>(Point(arrows ? rowStyle["arrowX"][1].Float() : width - (wide ? 72 : 60) - 32, y + 16), control("page-right", "realmMagic/A/button-small"), CButton::tooltip(tr("nextSpells")), [this, level]() { ++rowPages[level - 1]; layoutSpellRows(); });
		previousPage[level - 1]->setOverlay(std::make_shared<CPicture>(ImagePath::builtin(icon("previous", "realmMagic/A/glyph-left.png")), Point(8, 8)));
		nextPage[level - 1]->setOverlay(std::make_shared<CPicture>(ImagePath::builtin(icon("next", "realmMagic/A/glyph-right.png")), Point(8, 8)));
		for(size_t index = 0; index < band.size(); ++index)
		{
			const auto [spell, version] = band[index];
			const auto illustration = "realmMagic/observatory/" + spell->getModScope() + "/" + spell->identifier;
			const bool hasIllustration = CResourceHandler::get()->existsResource(ResourcePath("SPRITES/" + illustration, EResType::JSON));
			const int frame = hasIllustration ? 0 : spell->getIconIndex();
			auto button = std::make_shared<CRealmMagicSpellButton>(Point(0, y), AnimationPath::builtin(hasIllustration ? illustration : "SPELLS"), frame, spell->getNameTranslated(), [this, spell, level]() { select(spell, level); }, rowStyle);
			spellButtons.push_back({spell, level, button});
			entries.push_back(button);
		}
	}
	layoutSpellRows();

	for(const auto & band : bands)
		if(!band.empty())
		{
			select(band.front().first, band.front().second.level);
			break;
		}
	refresh();
}

void CRealmMagicWindow::select(const CSpell * spell, int level)
{
	selectedSpell = spell;
	selectedLevel = level;
	lastPurchasedLevel = -1;
	refresh();
}

void CRealmMagicWindow::layoutSpellRows()
{
	const int width = wide ? 1280 : 800;
	const int margin = wide ? 128 : 100;
	auto lane = [&](const std::string & id, int left, int right)
	{
		const auto & value = rowStyle[id];
		if(value.isVector() && value.Vector().size() == 2 && value[0].isNumber() && value[1].isNumber() && value[1].Float() - value[0].Float() >= 78)
		{
			const int inset = std::max<int>(value[0].Float(), width - value[1].Float());
			if(width - 2 * inset >= 78)
				return std::pair(inset, width - inset);
			return std::pair<int, int>(value[0].Float(), value[1].Float());
		}
		return std::pair(left, right);
	};
	const auto normal = lane("normalLane", margin, width - margin);
	const auto paged = lane("pagedLane", margin + 40, width - margin - 40);
	const int minimumPitch = rowStyle["minimumPitch"].isNumber() ? std::max(78, static_cast<int>(rowStyle["minimumPitch"].Float())) : 88;
	bool hideTitle = hiddenLayoutWidgets.contains(realmTitleWidget.get());
	for(auto & entry : spellButtons)
		entry.button->disable();
	for(int level = 1; level <= 5; ++level)
	{
		std::vector<SpellEntry *> visible;
		for(auto & entry : spellButtons)
			if(entry.level == level && TextOperations::isFuzzyMatch(searchQuery, entry.spell->getNameTranslated()))
				visible.push_back(&entry);
		const int count = static_cast<int>(visible.size());
		const bool overflow = count > 1 + (normal.second - normal.first - 78) / minimumPitch;
		const auto bounds = overflow ? paged : normal;
		const int capacity = overflow ? std::max(1, 1 + (bounds.second - bounds.first - 78) / minimumPitch) : std::max(1, count);
		const int pages = std::max(1, (count + capacity - 1) / capacity);
		auto & page = rowPages[level - 1];
		page = std::clamp(page, 0, pages - 1);
		previousPage[level - 1]->setEnabled(overflow);
		nextPage[level - 1]->setEnabled(overflow);
		previousPage[level - 1]->block(page == 0);
		nextPage[level - 1]->block(page == pages - 1);
		const int first = page * capacity;
		const int shown = std::min(capacity, count - first);
		const int room = bounds.second - bounds.first;
		const int preferred = rowStyle["pitch"].isNumber() ? std::max(78, static_cast<int>(rowStyle["pitch"].Float())) : std::clamp(width * 104 / 800, 104, 166);
		const int pitch = shown > 1 ? std::min(preferred, (room - 78) / (shown - 1)) : preferred;
		const int span = shown > 0 ? 78 + (shown - 1) * pitch : 0;
		const int y = rowStyle["rows"].isVector() && rowStyle["rows"].Vector().size() == 5 ? static_cast<int>(rowStyle["rows"][5 - level].Float()) - 32 : (wide ? 96 : 83) + (5 - level) * (wide ? 91 : 68);
		for(int index = 0; index < shown; ++index)
		{
			auto & button = visible[first + index]->button;
			button->moveTo(pos.topLeft() + Point((bounds.first + bounds.second - span) / 2 + index * pitch, y));
			button->enable();
			if(level == 5 && realmTitleWidget->pos.intersectionTest(button->pos)) hideTitle = true;
		}
		if(level == 5 && overflow && (realmTitleWidget->pos.intersectionTest(previousPage[4]->pos) || realmTitleWidget->pos.intersectionTest(nextPage[4]->pos))) hideTitle = true;
	}
	realmTitleWidget->setEnabled(!hideTitle);
	redraw();
}

void CRealmMagicWindow::refresh()
{
	refreshNative();
	for(const auto & copy : layoutTextCopies)
	{
		if(copy.target->getText() != copy.source->getText())
			copy.target->setText(copy.source->getText());
		const bool enabled = !hiddenLayoutWidgets.contains(copy.target.get()) && (!copy.refund || !researchValues[3]->getText().empty());
		if(copy.target->isDisabled() == enabled)
			copy.target->setEnabled(enabled);
	}
}

void CRealmMagicWindow::refreshNative()
{
	const auto & cb = *GAME->interface()->cb;
	const auto * player = cb.getPlayerState(GAME->interface()->playerID);
	if(!player)
		return;
	for(const auto & entry : spellButtons)
	{
		const auto found = player->realmMagicResearch.find(entry.spell->id);
		const int level = found == player->realmMagicResearch.end() ? 0 : found->second;
		const std::string state = level == entry.level ? tr("researched") : level > entry.level ? tr("included") : std::string();
		const auto versions = RealmMagic::versions(cb.getSettings(), entry.spell->getJsonKey());
		const RealmMagic::Version * previous = nullptr;
		const RealmMagic::Version * target = nullptr;
		for(const auto & version : versions)
		{
			if(version.level == level)
				previous = &version;
			if(version.level == entry.level)
				target = &version;
		}
		const bool affordable = target && cb.isAllowed(entry.spell->getId()) && RealmMagic::researchBalances(player->arcaneKnowledge, player->highArcana, *target, previous).has_value();
		entry.button->setResearchState(level >= entry.level, affordable, entry.spell == selectedSpell && entry.level == selectedLevel);
		std::string name = entry.spell->getNameTranslated();
		if(RealmMagic::versions(cb.getSettings(), entry.spell->getJsonKey()).size() > 1)
			name += " " + std::string(std::array{"I", "II", "III", "IV", "V"}.at(entry.level - 1));
		entry.button->setHelp(CButton::tooltip(name, name + (state.empty() ? std::string() : "\n" + state)));
	}

	int purchased = 0;
	if(selectedSpell)
		if(const auto found = player->realmMagicResearch.find(selectedSpell->id); found != player->realmMagicResearch.end())
			purchased = found->second;

	if(lastAK == player->arcaneKnowledge && lastHA == player->highArcana && lastPurchasedLevel == purchased)
		return;

	lastAK = player->arcaneKnowledge;
	lastHA = player->highArcana;
	lastPurchasedLevel = purchased;
	arcaneKnowledge->setText(std::to_string(lastAK));
	highArcana->setText(std::to_string(lastHA));
	research->block(true);
	researchText->setColor(ColorRGBA(157, 145, 118));
	for(auto & value : researchValues)
		value->clear();
	refundLabel->disable();
	refundOrigin->clear();
	if(!selectedSpell)
		return;

	const auto versions = RealmMagic::versions(cb.getSettings(), selectedSpell->getJsonKey());
	const RealmMagic::Version * previous = nullptr;
	const RealmMagic::Version * target = nullptr;
	for(const auto & version : versions)
	{
		if(version.level == purchased)
			previous = &version;
		if(version.level == selectedLevel)
			target = &version;
	}
	if(!target)
		return;

	title->setText(selectedSpell->getNameTranslated() + (versions.size() > 1
		? " " + std::string(std::array{"I", "II", "III", "IV", "V"}.at(selectedLevel - 1)) : std::string()));
	const auto & display = appearance.display(selectedSpell->identifier + "." + std::to_string(selectedLevel));
	const bool spanish = LIBRARY->generaltexth->getPreferredLanguage() == "spanish";
	const auto & summary = display["description"][spanish ? "es" : "en"];
	description->setText(summary.isString() ? summary.String() : tr(selectedSpell->identifier + "." + std::to_string(selectedLevel)));
	const std::array<std::string, 3> displayKeys = {"range", "maxRange", "useLimit"};
	for(size_t index = 0; index < displayValues.size(); ++index)
		if(displayValues[index])
		{
			const auto & value = display[displayKeys[index]];
			std::string text = value.isString() ? value.String() : "\xE2\x80\x94";
			if(spanish) boost::replace_all(text, "Personal", "Propio");
			else
			{
				boost::replace_all(text, "PH", "SP");
				boost::replace_all(text, "Personal", "Self");
				boost::replace_all(text, "días", "days");
				boost::replace_all(text, "día", "day");
			}
			if(index == 0 && ENGINE->renderHandler().loadFont(displayValues[index]->font)->getStringWidth(text) > displayValues[index]->pos.w)
			{
				boost::replace_all(text, " + ", "+");
				boost::replace_all(text, " × ", "×");
			}
			displayValues[index]->setText(text);
		}
	const std::string price = tr("price") + "  " + std::to_string(target->price) + " " + currency(*target);
	researchValues[0]->setText(std::to_string(target->mana));
	researchValues[1]->setText(std::to_string(target->heroLevel));
	researchValues[2]->setText(std::to_string(target->price) + " " + currency(*target));
	std::string tooltip = price;
	if(previous && previous->level < selectedLevel)
	{
		const std::string refund = "\n" + tr("refund") + "  " + std::to_string(previous->price) + " " + currency(*previous)
			+ " (" + selectedSpell->getNameTranslated() + " " + std::array{"I", "II", "III", "IV", "V"}.at(previous->level - 1) + ")";
		refundLabel->setEnabled(!hiddenLayoutWidgets.contains(refundLabel.get()));
		refundLabel->setText(tr("refund"));
		researchValues[3]->setText(std::to_string(previous->price) + " " + currency(*previous));
		refundOrigin->setText(tr("refundFrom") + " " + selectedSpell->getNameTranslated() + " " + std::array{"I", "II", "III", "IV", "V"}.at(previous->level - 1));
		tooltip += refund;
	}
	research->setHelp(CButton::tooltip(price, tooltip));
	const bool canResearch = cb.isAllowed(selectedSpell->getId()) && RealmMagic::researchBalances(lastAK, lastHA, *target, previous).has_value();
	research->block(!canResearch);
	if(canResearch)
		researchText->setColor(researchEnabledColor);
	for(const auto & icon : currencyIcons)
	{
		const auto * version = icon.refund ? previous : target;
		const bool visible = version && (!icon.refund || previous->level < selectedLevel);
		const auto & value = researchValues[icon.refund ? 3 : 2];
		const Point position(value->pos.x + value->getWidth() + 3, value->pos.y + (value->pos.h - icon.knowledge->pos.h) / 2);
		icon.knowledge->moveTo(position);
		icon.arcana->moveTo(position - Point(0, 2));
		icon.knowledge->setEnabled(visible && !version->usesHighArcana() && !hiddenLayoutWidgets.contains(icon.knowledge.get()));
		icon.arcana->setEnabled(visible && version->usesHighArcana() && !hiddenLayoutWidgets.contains(icon.arcana.get()));
	}
	redraw();
}

void CRealmMagicWindow::tick(uint32_t)
{
	refresh();
}

void CRealmMagicWindow::keyPressed(EShortcut key)
{
	if(key != EShortcut::GLOBAL_CANCEL)
		return;
	if(!search->isDisabled())
		toggleSearch();
	else
		close();
}

void CRealmMagicWindow::showAll(Canvas & to)
{
	CWindowObject::showAll(to);
	if(pos.dimensions() == ENGINE->screenDimensions())
		return;
	constexpr int padding = 4;
	const auto margin = ColorRGBA(25, 20, 13);
	to.drawColor(Rect(pos.x - padding, pos.y - padding, pos.w + 2 * padding, padding), margin);
	to.drawColor(Rect(pos.x - padding, pos.y + pos.h, pos.w + 2 * padding, padding), margin);
	to.drawColor(Rect(pos.x - padding, pos.y, padding, pos.h), margin);
	to.drawColor(Rect(pos.x + pos.w, pos.y, padding, pos.h), margin);
	CMessage::drawBorder(GAME->interface()->playerID, to, pos.w + 28 + 2 * padding, pos.h + 29 + 2 * padding, pos.x - 14 - padding, pos.y - 15 - padding);
}

std::shared_ptr<CIntObject> CRealmMagicWindow::townActiveSpellsIcon(const Point & position, const CGTownInstance * town)
{
	if(town->getBonusesOfType(BonusType::TOWN_HALL_INCOME_PERCENT)->empty())
		return nullptr;
	return std::make_shared<RealmTownEffectIcon>(position, town);
}

void CRealmMagicWindow::showActiveSpells(const CGTownInstance * selectedTown)
{
	const auto * player = GAME->interface()->cb->getPlayerState(GAME->interface()->playerID);
	std::vector<std::string> names;
	std::vector<std::string> details;
	for(const auto * town : player->getTowns())
		if(!selectedTown || selectedTown == town)
			for(const auto & bonus : *town->getBonusesOfType(BonusType::TOWN_HALL_INCOME_PERCENT))
			{
				auto text = MetaString::createFromTextID("vcmi.realmMagic.manaAlchemy.active");
				text.replaceTextID(town->getNameTextID());
				text.replaceNumber(bonus->val);
				text.replaceNumber(bonus->turnsRemain);
				const auto ink = bonus->val > 0 ? "#77dd88" : bonus->val < 0 ? "#f07b70" : "#e5d77b";
				names.push_back(std::string("{") + ink + "|" + GAME->translator().translate(town->getNameTextID()) + " — Mana Alchemy}");
				auto detail = text.toString(&GAME->translator());
				boost::replace_all(detail, "+-", "-");
				details.push_back(detail);
			}
	if(!selectedTown)
		for(const auto & bonus : *player->getBonusesOfType(BonusType::SPELL_CAST_COUNTER))
			if(bonus->source == BonusSource::SPELL_EFFECT && bonus->duration == BonusDuration::N_DAYS && SpellID(bonus->sid.getNum()).toSpell()->identifier == "manaAlchemy")
			{
				auto text = MetaString::createFromTextID("vcmi.realmMagic.manaAlchemy.cooldown");
				text.replaceNumber(bonus->turnsRemain);
				names.push_back("{#e5d77b|" + tr("manaAlchemy.kingdomCooldown") + "}");
				details.push_back(text.toString(&GAME->translator()));
			}
	if(names.empty())
		GAME->interface()->showInfoDialog(tr("noActiveSpells"));
	else
	{
		auto show = [details](int index) { GAME->interface()->showInfoDialog(details.at(index)); };
		auto list = std::make_shared<CObjectListWindow>(names, nullptr, tr("activeSpells"), std::string(), show);
		list->onClicked = show;
		ENGINE->windows().pushWindow(list);
	}
}
