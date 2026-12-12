/** \file
	\brief Plugin configuration, stored as JSON (WinPresence.cfg) in tSIP profile directory
*/
#ifndef ConfigH
#define ConfigH

#include <string>
#include <vector>

struct Config
{
	unsigned int idleSeconds;	///< DND after this many seconds without keyboard/mouse input; 0: trigger off (0..86400)
	bool lockTrigger;			///< DND while the Windows session is locked
	bool micTrigger;			///< DND while another application uses the microphone (Zoom, Teams, ...)
	unsigned int pollSeconds;	///< how often the triggers are checked, 1..60
	int sipCode;				///< SIP code of the DND response: 400..699 (486 Busy Here, 603 Decline)
	std::vector<std::string> micIgnore;	///< executable names (lower case, e.g. "cortana.exe") whose microphone use is not a call
	std::string reason;			///< SIP reason phrase of the DND response

	Config(void);

	enum LoadStatus {
		LOAD_OK = 0,
		LOAD_NOT_FOUND = -1,
		LOAD_INVALID = -2
	};
	int Load(const std::string &path);
	int Save(const std::string &path) const;
	/** \brief At least one trigger is enabled */
	bool HasTriggers(void) const;
};

#endif
