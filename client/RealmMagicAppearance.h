#pragma once

#include "../lib/json/JsonNode.h"

class RealmMagicAppearance
{
	JsonNode config;

public:
	RealmMagicAppearance();
	JsonNode board;
	std::string icon(const std::string & name, const std::string & fallback) const;
	const JsonNode & display(const std::string & version) const;
};
