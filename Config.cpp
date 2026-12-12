#include "Config.h"

#include <json/json.h>

#include <windows.h>
#include <cstdio>
#include <vector>

namespace
{

std::wstring Widen(const std::string &utf8)
{
	int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (len <= 1)
		return std::wstring();
	std::wstring w(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], len);
	w.resize(len - 1);
	return w;
}

/** \brief Integer in min..max, else def. Checks the JSON type first: jsoncpp asInt/asUInt throw on out-of-range values */
unsigned int GetUInt(const Json::Value &root, const char *key, unsigned int min, unsigned int max, unsigned int def)
{
	const Json::Value &v = root[key];
	if (v.isInt())
	{
		const int i = v.asInt();
		return (i >= 0 && static_cast<unsigned int>(i) >= min && static_cast<unsigned int>(i) <= max) ? static_cast<unsigned int>(i) : def;
	}
	if (v.isUInt())
	{
		const unsigned int u = v.asUInt();
		return (u >= min && u <= max) ? u : def;
	}
	return def;
}

}

Config::Config(void):
	idleSeconds(600),
	lockTrigger(true),
	micTrigger(true),
	pollSeconds(3),
	sipCode(486),
	reason("Busy Here")
{}

int Config::Load(const std::string &path)
{
	FILE *f = _wfopen(Widen(path).c_str(), L"rb");
	if (!f)
		return LOAD_NOT_FOUND;
	std::string text;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		text.append(buf, n);
	fclose(f);

	Json::Value root;
	Json::Reader reader;
	if (!reader.parse(text, root, false) || !root.isObject())
		return LOAD_INVALID;

	// tolerant reader: unknown keys ignored, wrong types keep the default
	Config def;
	// "idleMinutes" is the older form of the same setting
	if (root.isMember("idleSeconds"))
		idleSeconds = GetUInt(root, "idleSeconds", 0, 86400, def.idleSeconds);
	else
		idleSeconds = GetUInt(root, "idleMinutes", 0, 1440, def.idleSeconds / 60) * 60;

	const Json::Value lock = root.get("lockTrigger", def.lockTrigger);
	lockTrigger = lock.isBool() ? lock.asBool() : def.lockTrigger;
	const Json::Value mic = root.get("micTrigger", def.micTrigger);
	micTrigger = mic.isBool() ? mic.asBool() : def.micTrigger;

	pollSeconds = GetUInt(root, "pollSeconds", 1, 60, def.pollSeconds);
	sipCode = static_cast<int>(GetUInt(root, "sipCode", 400, 699, static_cast<unsigned int>(def.sipCode)));

	const Json::Value r = root.get("reason", def.reason);
	reason = r.isString() ? r.asString() : def.reason;
	micIgnore.clear();
	const Json::Value &ign = root["micIgnore"];
	if (ign.isArray())
	{
		for (unsigned int i = 0; i < ign.size(); i++)
		{
			if (!ign[i].isString() || ign[i].asString().empty())
				continue;
			std::string n = ign[i].asString();
			for (size_t k = 0; k < n.size(); k++)
				if (n[k] >= 'A' && n[k] <= 'Z')
					n[k] = static_cast<char>(n[k] - 'A' + 'a');
			micIgnore.push_back(n);
		}
	}

	// SIP reason phrase: no line breaks
	if (reason.find_first_of("\r\n") != std::string::npos || reason.empty())
		reason = def.reason;

	return LOAD_OK;
}

int Config::Save(const std::string &path) const
{
	Json::Value root(Json::objectValue);
	root["idleSeconds"] = idleSeconds;
	root["lockTrigger"] = lockTrigger;
	root["micTrigger"] = micTrigger;
	root["pollSeconds"] = pollSeconds;
	root["sipCode"] = sipCode;
	root["reason"] = reason;
	Json::Value ign(Json::arrayValue);
	for (size_t i = 0; i < micIgnore.size(); i++)
		ign.append(micIgnore[i]);
	root["micIgnore"] = ign;

	Json::StyledWriter writer;
	const std::string text = writer.write(root);
	// write a temporary file and replace the config atomically: a crash cannot leave half a file
	const std::wstring target = Widen(path);
	const std::wstring tmp = target + L".tmp";
	FILE *f = _wfopen(tmp.c_str(), L"wb");
	if (!f)
		return -1;
	const size_t written = fwrite(text.data(), 1, text.size(), f);
	const bool closed = fclose(f) == 0;
	if (written != text.size() || !closed ||
		!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		DeleteFileW(tmp.c_str());
		return -1;
	}
	return 0;
}

bool Config::HasTriggers(void) const
{
	return idleSeconds > 0 || lockTrigger || micTrigger;
}
