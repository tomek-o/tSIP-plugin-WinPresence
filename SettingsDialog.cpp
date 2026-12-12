#include "SettingsDialog.h"

#include <commctrl.h>
#include <vector>

namespace
{

enum
{
	IDC_STATUS = 1001,
	IDC_IDLE,
	IDC_LOCK,
	IDC_MIC,
	IDC_POLL,
	IDC_CODE,
	IDC_REASON
};

// predefined window class atoms for dialog templates
enum
{
	CLS_BUTTON = 0x0080,
	CLS_EDIT = 0x0081,
	CLS_STATIC = 0x0082
};

/** \brief In-memory DLGTEMPLATE builder (same approach as the MQTT plugin: no resource compiler needed) */
class DialogTemplate
{
public:
	DialogTemplate(const wchar_t *title, short cx, short cy)
	{
		AddDword(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER);
		AddDword(0);
		countPos = data.size();
		AddWord(0);
		AddWord(0);
		AddWord(0);
		AddWord(cx);
		AddWord(cy);
		AddWord(0);
		AddWord(0);
		AddString(title);
		AddWord(8);
		AddString(L"MS Shell Dlg");
	}

	void AddItem(WORD cls, DWORD style, short x, short y, short cx, short cy, WORD id, const wchar_t *text)
	{
		AddItemHeader(style, x, y, cx, cy, id);
		AddWord(0xFFFF);
		AddWord(cls);
		AddString(text);
		AddWord(0);
	}

	void AddItemNamed(const wchar_t *cls, DWORD style, short x, short y, short cx, short cy, WORD id)
	{
		AddItemHeader(style, x, y, cx, cy, id);
		AddString(cls);
		AddWord(0);
		AddWord(0);
	}

	LPCDLGTEMPLATEW Get(void) const
	{
		return reinterpret_cast<LPCDLGTEMPLATEW>(&data[0]);
	}

private:
	std::vector<WORD> data;
	size_t countPos;

	void AddItemHeader(DWORD style, short x, short y, short cx, short cy, WORD id)
	{
		if (data.size() % 2)
			AddWord(0);
		AddDword(style | WS_CHILD | WS_VISIBLE);
		AddDword(0);
		AddWord(x);
		AddWord(y);
		AddWord(cx);
		AddWord(cy);
		AddWord(id);
		data[countPos]++;
	}
	void AddWord(WORD w)
	{
		data.push_back(w);
	}
	void AddDword(DWORD d)
	{
		AddWord(LOWORD(d));
		AddWord(HIWORD(d));
	}
	void AddString(const wchar_t *s)
	{
		while (*s)
			AddWord(*s++);
		AddWord(0);
	}
};

/** \brief Presets offered in the combo boxes; any other value can be typed in */
const wchar_t *const idlePresets[] = {L"0", L"30", L"60", L"120", L"300", L"600", L"900", L"1800", L"3600"};
const wchar_t *const pollPresets[] = {L"1", L"2", L"3", L"5", L"10", L"15", L"30", L"60"};
const wchar_t *const codePresets[] = {L"486", L"603", L"480"};

void FillCombo(HWND dlg, int id, const wchar_t *const *items, size_t count, unsigned int value)
{
	HWND combo = GetDlgItem(dlg, id);
	for (size_t i = 0; i < count; i++)
		SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(items[i]));
	SetDlgItemInt(dlg, id, value, FALSE);
}

struct Context
{
	Config *cfg;
	std::string status;
	int closedHeight;	///< pixel height of the combo boxes while closed (0: not measured yet)
};

/** \brief Combo boxes are one line high while closed, so they do not cover the controls below;
	the list is made room for only while it is open (CBN_DROPDOWN / CBN_CLOSEUP) */
void ResizeCombo(HWND dlg, HWND combo, bool open)
{
	Context *ctx = reinterpret_cast<Context*>(GetWindowLongPtrW(dlg, DWLP_USER));
	RECT r;
	GetWindowRect(combo, &r);
	if (ctx->closedHeight == 0)
		ctx->closedHeight = r.bottom - r.top;
	const int itemHeight = static_cast<int>(SendMessageW(combo, CB_GETITEMHEIGHT, 0, 0));
	const int height = open ? ctx->closedHeight + 8 * itemHeight + 4 : ctx->closedHeight;
	SetWindowPos(combo, NULL, 0, 0, r.right - r.left, height, SWP_NOMOVE | SWP_NOZORDER);
}

std::wstring ToWide(const std::string &utf8)
{
	int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, NULL, 0);
	if (len <= 1)
		return std::wstring();
	std::wstring w(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], len);
	w.resize(len - 1);
	return w;
}

std::string GetTextUtf8(HWND dlg, int id)
{
	HWND wnd = GetDlgItem(dlg, id);
	int len = GetWindowTextLengthW(wnd);
	std::wstring w(len + 1, L'\0');
	GetWindowTextW(wnd, &w[0], len + 1);
	w.resize(len);
	if (w.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
	s.resize(n - 1);
	return s;
}

/** \brief Read an unsigned number from an edit box; false if empty, not a number or outside min..max */
bool ReadNumber(HWND dlg, int id, unsigned int min, unsigned int max, unsigned int &value)
{
	const std::string text = GetTextUtf8(dlg, id);
	if (text.empty() || text.size() > 6)
		return false;
	unsigned int v = 0;
	for (size_t i = 0; i < text.size(); i++)
	{
		if (text[i] < '0' || text[i] > '9')
			return false;
		v = v * 10 + static_cast<unsigned int>(text[i] - '0');
	}
	if (v < min || v > max)
		return false;
	value = v;
	return true;
}

void Fail(HWND dlg, const wchar_t *text, int id)
{
	MessageBoxW(dlg, text, L"WinPresence settings", MB_ICONWARNING);
	SetFocus(GetDlgItem(dlg, id));
}

INT_PTR CALLBACK DlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_INITDIALOG:
	{
		Context *ctx = reinterpret_cast<Context*>(lParam);
		ctx->closedHeight = 0;
		SetWindowLongPtrW(dlg, DWLP_USER, lParam);
		SetDlgItemTextW(dlg, IDC_STATUS, ToWide(ctx->status).c_str());
		FillCombo(dlg, IDC_IDLE, idlePresets, sizeof(idlePresets) / sizeof(idlePresets[0]), ctx->cfg->idleSeconds);
		CheckDlgButton(dlg, IDC_LOCK, ctx->cfg->lockTrigger ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(dlg, IDC_MIC, ctx->cfg->micTrigger ? BST_CHECKED : BST_UNCHECKED);
		FillCombo(dlg, IDC_POLL, pollPresets, sizeof(pollPresets) / sizeof(pollPresets[0]), ctx->cfg->pollSeconds);
		FillCombo(dlg, IDC_CODE, codePresets, sizeof(codePresets) / sizeof(codePresets[0]), ctx->cfg->sipCode);
		SetDlgItemTextW(dlg, IDC_REASON, ToWide(ctx->cfg->reason).c_str());
		SetFocus(GetDlgItem(dlg, IDC_IDLE));
		return FALSE;
	}
	case WM_COMMAND:
		if (HIWORD(wParam) == CBN_DROPDOWN || HIWORD(wParam) == CBN_CLOSEUP)
		{
			ResizeCombo(dlg, reinterpret_cast<HWND>(lParam), HIWORD(wParam) == CBN_DROPDOWN);
			return TRUE;
		}
		if (LOWORD(wParam) == IDOK)
		{
			Context *ctx = reinterpret_cast<Context*>(GetWindowLongPtrW(dlg, DWLP_USER));
			Config cfg = *ctx->cfg;
			if (!ReadNumber(dlg, IDC_IDLE, 0, 86400, cfg.idleSeconds))
			{
				Fail(dlg, L"Idle time: enter a number of seconds from 0 to 86400 (0 turns the idle trigger off).", IDC_IDLE);
				return TRUE;
			}
			if (!ReadNumber(dlg, IDC_POLL, 1, 60, cfg.pollSeconds))
			{
				Fail(dlg, L"Check interval: enter a number of seconds from 1 to 60.", IDC_POLL);
				return TRUE;
			}
			unsigned int code = 0;
			if (!ReadNumber(dlg, IDC_CODE, 400, 699, code))
			{
				Fail(dlg, L"SIP code: enter a number from 400 to 699 (486 Busy Here, 603 Decline).", IDC_CODE);
				return TRUE;
			}
			cfg.sipCode = static_cast<int>(code);
			cfg.lockTrigger = IsDlgButtonChecked(dlg, IDC_LOCK) == BST_CHECKED;
			cfg.micTrigger = IsDlgButtonChecked(dlg, IDC_MIC) == BST_CHECKED;
			cfg.reason = GetTextUtf8(dlg, IDC_REASON);
			if (cfg.reason.empty() || cfg.reason.find_first_of("\r\n") != std::string::npos)
			{
				Fail(dlg, L"Reason: enter one line of text.", IDC_REASON);
				return TRUE;
			}
			*ctx->cfg = cfg;
			EndDialog(dlg, IDOK);
			return TRUE;
		}
		if (LOWORD(wParam) == IDCANCEL)
		{
			EndDialog(dlg, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

}	// namespace


namespace SettingsDialog
{

bool Show(HWND parent, Config &cfg, const std::string &status)
{
	Context ctx;
	ctx.cfg = &cfg;
	ctx.status = status;

	DialogTemplate tpl(L"WinPresence settings", 228, 178);
	tpl.AddItem(CLS_STATIC, SS_LEFT, 8, 8, 40, 10, 0, L"Status:");
	tpl.AddItem(CLS_STATIC, SS_LEFT, 50, 8, 170, 10, IDC_STATUS, L"");

	tpl.AddItem(CLS_STATIC, SS_LEFT, 8, 30, 140, 10, 0, L"Idle time, seconds (0 = off):");
	tpl.AddItemNamed(L"ComboBox", WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL, 170, 28, 50, 14, IDC_IDLE);

	tpl.AddItem(CLS_BUTTON, WS_TABSTOP | BS_AUTOCHECKBOX, 8, 48, 212, 12, IDC_LOCK, L"Windows session locked");
	tpl.AddItem(CLS_BUTTON, WS_TABSTOP | BS_AUTOCHECKBOX, 8, 62, 212, 12, IDC_MIC, L"Microphone used by another application (Zoom, Teams)");

	tpl.AddItem(CLS_STATIC, SS_LEFT, 8, 84, 140, 10, 0, L"Check every (seconds):");
	tpl.AddItemNamed(L"ComboBox", WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL, 170, 82, 50, 14, IDC_POLL);

	tpl.AddItem(CLS_STATIC, SS_LEFT, 8, 104, 140, 10, 0, L"DND SIP code (400-699):");
	tpl.AddItemNamed(L"ComboBox", WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL, 170, 102, 50, 14, IDC_CODE);

	tpl.AddItem(CLS_STATIC, SS_LEFT, 8, 124, 140, 10, 0, L"DND reason text:");
	tpl.AddItem(CLS_EDIT, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 8, 136, 212, 14, IDC_REASON, L"");

	tpl.AddItem(CLS_BUTTON, WS_TABSTOP | BS_DEFPUSHBUTTON, 112, 158, 50, 14, IDOK, L"OK");
	tpl.AddItem(CLS_BUTTON, WS_TABSTOP | BS_PUSHBUTTON, 170, 158, 50, 14, IDCANCEL, L"Cancel");

	return DialogBoxIndirectParamW(GetModuleHandleW(NULL), tpl.Get(), parent, DlgProc,
		reinterpret_cast<LPARAM>(&ctx)) == IDOK;
}

}
