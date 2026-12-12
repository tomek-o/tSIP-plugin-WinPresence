/** \file
	\brief tSIP WinPresence plugin - plugin interface v2 entry point

	Switches tSIP to DND (auto answer / DND with SIP code, default 486) while the user is away:
	no keyboard/mouse input for a set time, Windows session locked, or another application
	(Zoom, Teams, ...) using the microphone. DND is restored when no trigger is active any more,
	unless the user changed the DND setting in the meantime. See README.md.
*/

#include "Config.h"
#include "Host.h"
#include "Presence.h"
#include "SettingsDialog.h"
#include "tSIP_plugin_v2.h"

#include <json/json.h>
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{

const struct TSIP_HOST_API *host = NULL;

std::string ToUtf8(const wchar_t *w)
{
	int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
	if (len <= 1)
		return std::string();
	std::string a(len, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w, -1, &a[0], len, NULL, NULL);
	a.resize(len - 1);
	return a;
}

/** \brief Generic host call from any thread; result (if wanted) is parsed into result */
int HostInvoke(const char *method, const Json::Value &params, Json::Value *result)
{
	const struct TSIP_HOST_API *h = host;
	if (!h || !TSIP_HOST_HAS(h, Invoke) || !h->Invoke)
		return TSIP_ERR_NOT_AVAILABLE;
	Json::FastWriter writer;
	const std::string json = writer.write(params);
	char *res = NULL;
	const int status = h->Invoke(h->cookie, method, json.c_str(), &res);
	if (res)
	{
		if (result)
		{
			Json::Reader reader;
			if (!reader.parse(res, *result, false))
				*result = Json::Value();
		}
		if (TSIP_HOST_HAS(h, Free) && h->Free)
			h->Free(h->cookie, res);
	}
	return status;
}

/** \brief Config file location: tSIP profile directory (as reported by host), else next to the DLL */
std::string DetermineConfigPath(void)
{
	const struct TSIP_HOST_API *h = host;
	if (h && TSIP_HOST_HAS(h, Invoke) && h->Invoke)
	{
		Json::Value info;
		if (HostInvoke("GetAppInfo", Json::Value(Json::objectValue), &info) == TSIP_OK && info["profileDir"].isString())
		{
			const std::string dir = info["profileDir"].asString();	// UTF-8, used with wide file APIs
			if (!dir.empty())
				return dir + "\\WinPresence.cfg";
		}
	}
	wchar_t path[MAX_PATH] = {0};
	HMODULE self = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&DetermineConfigPath), &self);
	GetModuleFileNameW(self, path, MAX_PATH - 5);
	std::wstring p = path;
	size_t dot = p.find_last_of(L'.');
	if (dot != std::wstring::npos)
		p.erase(dot);
	return ToUtf8((p + L".cfg").c_str());
}

DWORD WINAPI ThreadProc(LPVOID param);

class Plugin
{
public:
	Plugin(void): started(false), lockedPolls(0), thread(NULL), stopEvent(NULL), dndActive(false), savedEnabled(false), savedSipCode(0)
	{
		InitializeCriticalSection(&cs);
	}
	~Plugin(void)
	{
		DeleteCriticalSection(&cs);
	}

	/** \brief Current state for the settings window (any thread) */
	std::string Status(void)
	{
		if (!started)
			return "Not running (enable the plugin to start watching).";
		EnterCriticalSection(&cs);
		const std::string text = dndActive ? "DND ON: " + lastWhy : "Watching - user present, DND off.";
		LeaveCriticalSection(&cs);
		return text;
	}

	void ShowSettings(HWND parent)
	{
		if (configPath.empty())
			configPath = DetermineConfigPath();
		Config cfg;
		if (cfg.Load(configPath) == Config::LOAD_INVALID)
		{
			if (MessageBoxA(parent, ("Config file " + configPath + " is invalid.\n\nEdit default settings and overwrite it?").c_str(),
				"WinPresence settings", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
				return;
			cfg = Config();
		}
		if (!SettingsDialog::Show(parent, cfg, Status()))
			return;
		if (cfg.Save(configPath) != 0)
		{
			MessageBoxA(parent, ("Failed to save " + configPath).c_str(), "WinPresence settings", MB_ICONERROR);
			return;
		}
		HostLog("settings saved to %s", configPath.c_str());
		if (started && HostInvoke("RestartPlugin", Json::Value(Json::objectValue), NULL) != TSIP_OK)
			MessageBoxA(parent, "Settings saved. Disable and enable the plugin to apply them.", "WinPresence settings", MB_ICONINFORMATION);
	}

	int Start(void)
	{
		configPath = DetermineConfigPath();
		config = Config();
		const int loadStatus = config.Load(configPath);
		if (loadStatus == Config::LOAD_INVALID)
		{
			HostLog("config file %s is invalid (not a JSON object?) - fix or delete it", configPath.c_str());
			return -1;
		}
		if (loadStatus == Config::LOAD_NOT_FOUND)
		{
			if (config.Save(configPath) != 0)
				HostLog("failed to save config to %s", configPath.c_str());
			else
				HostLog("created %s with default settings", configPath.c_str());
		}
		if (!config.HasTriggers())
		{
			HostLog("all triggers disabled in %s - plugin idle", configPath.c_str());
			return 0;
		}

		stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
		thread = stopEvent ? CreateThread(NULL, 0, ThreadProc, this, 0, NULL) : NULL;
		if (!thread)
		{
			HostLog("failed to start worker thread");
			if (stopEvent)
				CloseHandle(stopEvent);
			stopEvent = NULL;
			return -1;
		}
		started = true;
		lockedPolls = 0;
		HostLog("watching: idle %u s, locked %s, microphone %s; DND SIP code %d",
			config.idleSeconds, config.lockTrigger ? "on" : "off", config.micTrigger ? "on" : "off", config.sipCode);
		return 0;
	}

	int Stop(void)
	{
		started = false;
		if (thread)
		{
			SetEvent(stopEvent);
			// worker's host calls are refused while Stop runs, so it can finish quickly
			if (WaitForSingleObject(thread, 10000) != WAIT_OBJECT_0)
			{
				// worker still alive: do not touch its state or handles; make it end on its own
				HostLog("worker thread did not stop in time - leaving DND as it is");
				CloseHandle(thread);
				thread = NULL;
				stopEvent = NULL;	// intentionally leaked: the worker still waits on it
				return 0;
			}
			CloseHandle(thread);
			thread = NULL;
		}
		if (stopEvent)
		{
			CloseHandle(stopEvent);
			stopEvent = NULL;
		}
		// main thread: restore the user's DND setting if we still hold it
		ReleaseDnd();
		return 0;
	}

	/** \brief Worker thread: check triggers every pollSeconds and switch DND on / off */
	void Run(void)
	{
		for (;;)
		{
			const std::string why = Evaluate();
			if (!why.empty() && !dndActive)
				ApplyDnd(why);
			else if (why.empty() && dndActive)
				ReleaseDnd();

			if (WaitForSingleObject(stopEvent, config.pollSeconds * 1000) != WAIT_TIMEOUT)
				break;
		}
	}

private:
	/** \brief First active trigger as text, empty if the user is present */
	std::string Evaluate(void)
	{
		if (config.idleSeconds > 0 && IdleSeconds() >= config.idleSeconds)
			return "no input for " + std::to_string(config.idleSeconds) + " s";
		if (config.lockTrigger)
		{
			// OpenInputDesktop also fails for a moment while a UAC prompt is shown: require two polls in a row
			lockedPolls = SessionLocked() ? lockedPolls + 1 : 0;
			if (lockedPolls >= 2)
				return "Windows session locked";
		}
		else
			lockedPolls = 0;
		if (config.micTrigger)
		{
			unsigned long pid = 0;
			if (MicInUseByOtherApp(pid, config.micIgnore))
				return "microphone in use by another application (pid " + std::to_string(pid) + ")";
		}
		return std::string();
	}

	/** \brief Remember the current global DND setting and replace it with ours (worker thread) */
	void ApplyDnd(const std::string &why)
	{
		Json::Value cur;
		if (HostInvoke("GetAutoAnswer", Json::Value(Json::objectValue), &cur) != TSIP_OK || !cur["enabled"].isBool())
		{
			HostLog("cannot read auto answer / DND setting - retry later");
			return;
		}
		Json::Value params(Json::objectValue);
		params["enabled"] = true;
		params["sipCode"] = config.sipCode;
		params["reason"] = config.reason;
		if (HostInvoke("SetAutoAnswer", params, NULL) != TSIP_OK)
		{
			HostLog("failed to set DND - retry later");
			return;
		}
		savedEnabled = cur["enabled"].asBool();
		savedSipCode = cur.get("sipCode", 200).asInt();
		savedReason = cur.get("reason", "OK").asString();
		EnterCriticalSection(&cs);
		dndActive = true;
		lastWhy = why;
		LeaveCriticalSection(&cs);
		HostLog("DND on: %s", why.c_str());
	}

	/** \brief Restore the DND setting saved by ApplyDnd, unless the user has changed it since */
	void ReleaseDnd(void)
	{
		if (!dndActive)
			return;
		Json::Value cur;
		if (HostInvoke("GetAutoAnswer", Json::Value(Json::objectValue), &cur) != TSIP_OK)
			return;		// keep dndActive, try again later
		const bool ours = cur["enabled"].asBool() && cur.get("sipCode", 0).asInt() == config.sipCode &&
			cur.get("reason", "").asString() == config.reason;
		if (ours)
		{
			Json::Value params(Json::objectValue);
			params["enabled"] = savedEnabled;
			params["sipCode"] = savedSipCode;
			params["reason"] = savedReason;
			if (HostInvoke("SetAutoAnswer", params, NULL) != TSIP_OK)
				return;	// keep dndActive, try again later
			HostLog("DND off: user is present again, previous setting restored");
		}
		else
			HostLog("DND changed by the user meanwhile - leaving it as set");
		EnterCriticalSection(&cs);
		dndActive = false;
		LeaveCriticalSection(&cs);
	}

	volatile bool started;
	int lockedPolls;		///< consecutive polls that saw the session locked (worker thread only)
	Config config;
	std::string configPath;
	HANDLE thread;
	HANDLE stopEvent;
	bool dndActive;			///< DND was switched on by us (touched only by worker thread, then by Stop after join)
	bool savedEnabled;
	int savedSipCode;
	std::string savedReason;
	CRITICAL_SECTION cs;	///< protects dndActive and lastWhy against Status() from the main thread
	std::string lastWhy;

	friend DWORD WINAPI ThreadProc(LPVOID param);
};

Plugin plugin;

DWORD WINAPI ThreadProc(LPVOID param)
{
	static_cast<Plugin*>(param)->Run();
	return 0;
}

const char* TSIP_V2_CALL GetMetadata(void)
{
	return "{\"name\":\"WinPresence\",\"version\":\"0.1\","
		"\"description\":\"Sets DND while the PC is idle, locked or the microphone is used by another application\"}";
}

int TSIP_V2_CALL Start(void)
{
	return plugin.Start();
}

int TSIP_V2_CALL Stop(void)
{
	return plugin.Stop();
}

void TSIP_V2_CALL Shutdown(void)
{
	host = NULL;
}

void TSIP_V2_CALL ShowSettings(void *parentHwnd)
{
	plugin.ShowSettings(static_cast<HWND>(parentHwnd));
}

}	// namespace


void HostLog(const char *fmt, ...)
{
	const struct TSIP_HOST_API *h = host;
	if (!h || !TSIP_HOST_HAS(h, Log) || !h->Log)
		return;
	char buf[2048] = "WinPresence: ";
	const size_t prefix = strlen(buf);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf + prefix, sizeof(buf) - prefix - 2, fmt, ap);
	va_end(ap);
	buf[sizeof(buf) - 2] = '\0';
	strcat(buf, "\n");
	h->Log(h->cookie, buf);
}

extern "C" __declspec(dllexport) int TSIP_V2_CALL tSipPluginAutoload(void)
{
	return 0;		// not enabled automatically: user decides
}

extern "C" __declspec(dllexport) int TSIP_V2_CALL tSipPluginInit(const struct TSIP_HOST_API *hostApi, struct TSIP_PLUGIN_API *plugin)
{
	if (hostApi == NULL || plugin == NULL)
		return -1;
	if (!TSIP_HOST_HAS(hostApi, Log) || !TSIP_HOST_HAS(hostApi, Invoke) || !TSIP_HOST_HAS(hostApi, Free))
		return -2;
	host = hostApi;

	if (TSIP_PLUGIN_HAS(plugin, GetMetadata))
		plugin->GetMetadata = GetMetadata;
	if (TSIP_PLUGIN_HAS(plugin, Start))
		plugin->Start = Start;
	if (TSIP_PLUGIN_HAS(plugin, Stop))
		plugin->Stop = Stop;
	if (TSIP_PLUGIN_HAS(plugin, Shutdown))
		plugin->Shutdown = Shutdown;
	if (TSIP_PLUGIN_HAS(plugin, ShowSettings))
		plugin->ShowSettings = ShowSettings;
	return 0;
}
