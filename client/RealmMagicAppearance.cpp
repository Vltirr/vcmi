#include "StdInc.h"
#include "RealmMagicAppearance.h"

#include "../lib/filesystem/Filesystem.h"
#include "../lib/logging/CLogger.h"

RealmMagicAppearance::RealmMagicAppearance()
{
	const auto path = JsonPath::builtin("config/widgets/realmMagicAppearance.json");
	if(!CResourceHandler::get()->existsResource(ResourcePath(path.getName(), EResType::JSON)))
		return;
	config = JsonNode(path);
	std::string selected = config["board"].isString() ? config["board"].String() : "atlas-indigo-clara";
	if(!config["boards"][selected].isString())
	{
		logGlobal->error("Realm Magic appearance.board: unknown board %s; using atlas-indigo-clara", selected);
		selected = "atlas-indigo-clara";
	}
	const auto & source = config["boards"][selected];
	if(source.isString() && CResourceHandler::get()->existsResource(ResourcePath(source.String(), EResType::JSON)))
		board = JsonNode(JsonPath::builtin(source.String()));
	else
		logGlobal->error("Realm Magic appearance.boards.%s: missing profile; using legacy layout", selected);
}

std::string RealmMagicAppearance::icon(const std::string & name, const std::string & fallback) const
{
	std::string set = config["iconSet"].isString() ? config["iconSet"].String() : "A";
	if(!config["iconSets"][set].isStruct())
	{
		if(!config.isNull())
			logGlobal->error("Realm Magic appearance.iconSet: unknown set %s; using A", set);
		set = "A";
	}
	const bool animation = name == "schoolBookmark" || name == "adventure";
	const auto valid = [animation](const JsonNode & node)
	{
		return node.isString() && !node.String().empty() && node.String().find("..") == std::string::npos
			&& (animation != node.String().ends_with(".png"))
			&& CResourceHandler::get()->existsResource(ResourcePath("SPRITES/" + node.String(), animation ? EResType::JSON : EResType::IMAGE));
	};
	const auto & override = config["iconOverrides"][name];
	if(valid(override))
		return override.String();
	if(!override.isNull())
		logGlobal->error("Realm Magic appearance.iconOverrides.%s: missing or invalid resource; using set %s", name, set);
	const auto & value = config["iconSets"][set][name];
	if(valid(value))
		return value.String();
	if(!value.isNull())
		logGlobal->error("Realm Magic appearance.iconSets.%s.%s: missing or invalid resource; using default", set, name);
	return fallback;
}

const JsonNode & RealmMagicAppearance::display(const std::string & version) const
{
	return config["display"][version];
}
