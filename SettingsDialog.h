/** \file
	\brief Settings window of the plugin (opened by tSIP: Settings / Plugins / Settings)
*/
#ifndef SettingsDialogH
#define SettingsDialogH

#include "Config.h"

#include <windows.h>
#include <string>

namespace SettingsDialog
{

/** \brief Show modal dialog
	\param status text shown at the top (current state of the plugin), UTF-8
	\return true if OK was pressed and the values were accepted (cfg changed)
*/
bool Show(HWND parent, Config &cfg, const std::string &status);

}

#endif
