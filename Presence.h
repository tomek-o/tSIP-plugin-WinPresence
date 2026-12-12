/** \file
	\brief Windows state probes used by the plugin: keyboard/mouse idle time, session lock,
	microphone use by other applications. Plain Win32 / COM, no polling loop here.
*/
#ifndef PresenceH
#define PresenceH

#include <string>
#include <vector>

/** \brief Seconds since the last keyboard or mouse input of the user (GetLastInputInfo) */
unsigned long IdleSeconds(void);

/** \brief Windows session is locked: the input desktop cannot be opened (lock screen = secure desktop) */
bool SessionLocked(void);

/** \brief Some other process has an active capture session on the default communications
	microphone (Zoom, Teams, browser call, ...). Sessions of this process (tSIP's own calls) are ignored.
	Call from a thread that may initialize COM (it calls CoInitializeEx itself).
	\param ignoreExe lower-case executable names whose sessions do not count (voice assistants, ...)
	\param who receives the process id of the first matching session (for the log)
*/
bool MicInUseByOtherApp(unsigned long &who, const std::vector<std::string> &ignoreExe);
/** \brief Executable file name (lower case, ASCII/UTF-8) of a process, empty if it cannot be queried */
std::string ProcessExeName(unsigned long pid);

#endif
