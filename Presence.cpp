#include "Presence.h"
#define INITGUID	// defines IID / CLSID constants of the audio interfaces here (not in libuuid)

#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>

unsigned long IdleSeconds(void)
{
	LASTINPUTINFO lii;
	lii.cbSize = sizeof(lii);
	if (!GetLastInputInfo(&lii))
		return 0;
	// tick count wraps every ~49.7 days: unsigned subtraction handles that
	const DWORD now = GetTickCount();
	return static_cast<unsigned long>((now - lii.dwTime) / 1000);
}

bool SessionLocked(void)
{
	// the input desktop is the Winlogon secure desktop while the lock screen is shown,
	// and it cannot be opened by an ordinary process
	HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
	if (!desktop)
		return true;
	CloseDesktop(desktop);
	return false;
}

std::string ProcessExeName(unsigned long pid)
{
	HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!h)
		return std::string();
	wchar_t path[MAX_PATH * 2] = {0};
	DWORD len = MAX_PATH * 2;
	std::string name;
	if (QueryFullProcessImageNameW(h, 0, path, &len) && len > 0)
	{
		const wchar_t *base = path;
		for (const wchar_t *p = path; *p; p++)
			if (*p == L'\\' || *p == L'/')
				base = p + 1;
		char utf8[MAX_PATH * 4] = {0};
		if (WideCharToMultiByte(CP_UTF8, 0, base, -1, utf8, sizeof(utf8), NULL, NULL) > 0)
			name = utf8;
		for (size_t i = 0; i < name.size(); i++)
			if (name[i] >= 'A' && name[i] <= 'Z')
				name[i] = static_cast<char>(name[i] - 'A' + 'a');
	}
	CloseHandle(h);
	return name;
}

bool MicInUseByOtherApp(unsigned long &who, const std::vector<std::string> &ignoreExe)
{
	who = 0;
	const HRESULT coHr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	const bool uninit = SUCCEEDED(coHr);
	bool busy = false;

	IMMDeviceEnumerator *enumerator = NULL;
	if (SUCCEEDED(CoCreateInstance(CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
		IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator))) && enumerator)
	{
		IMMDevice *device = NULL;
		// communications device: the one Zoom / Teams / softphones use for calls
		if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &device)) && device)
		{
			IAudioSessionManager2 *manager = NULL;
			if (SUCCEEDED(device->Activate(IID_IAudioSessionManager2, CLSCTX_ALL, NULL,
				reinterpret_cast<void**>(&manager))) && manager)
			{
				IAudioSessionEnumerator *sessions = NULL;
				if (SUCCEEDED(manager->GetSessionEnumerator(&sessions)) && sessions)
				{
					int count = 0;
					sessions->GetCount(&count);
					for (int i = 0; i < count && !busy; i++)
					{
						IAudioSessionControl *control = NULL;
						if (FAILED(sessions->GetSession(i, &control)) || !control)
							continue;
						IAudioSessionControl2 *control2 = NULL;
						if (SUCCEEDED(control->QueryInterface(IID_IAudioSessionControl2,
							reinterpret_cast<void**>(&control2))) && control2)
						{
							AudioSessionState state = AudioSessionStateInactive;
							DWORD pid = 0;
							control->GetState(&state);
							control2->GetProcessId(&pid);
							const bool systemSounds = control2->IsSystemSoundsSession() == S_OK;
							if (state == AudioSessionStateActive && pid != 0 && !systemSounds &&
								pid != GetCurrentProcessId())
							{
								bool ignored = false;
								if (!ignoreExe.empty())
								{
									const std::string exe = ProcessExeName(pid);
									for (size_t k = 0; k < ignoreExe.size() && !ignored; k++)
										ignored = (exe == ignoreExe[k]);
								}
								if (!ignored)
								{
									busy = true;
									who = pid;
								}
							}
							control2->Release();
						}
						control->Release();
					}
					sessions->Release();
				}
				manager->Release();
			}
			device->Release();
		}
		enumerator->Release();
	}

	if (uninit)
		CoUninitialize();
	return busy;
}
