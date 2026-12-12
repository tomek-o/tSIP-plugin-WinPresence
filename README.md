# tSIP WinPresence plugin

Wwitches tSIP to DND (auto answer / DND, as the AUTO_ANSWER_DND button)
while you are away from the PC, and switches it back when you return.

Triggers (any one of them turns DND on):

- **idle**: no keyboard or mouse input for `idleSeconds` (GetLastInputInfo);
- **locked**: Windows session is locked. Detected by the input desktop being unavailable
  (the lock screen is the secure desktop); checked every `pollSeconds`;
- **microphone**: another application has an active capture session on the default communications
  microphone (Core Audio `IAudioSessionManager2`), e.g. Zoom or Teams in a call. The sessions of tSIP
  itself are ignored, so tSIP's own calls do not turn DND on.

When no trigger is active, the previous DND setting is restored. If the user changed the DND setting
in the meantime, the plugin leaves it as set. The DND response is `sipCode` (486 Busy Here by default;
use 603 Decline if preferred) and `reason`.

## Settings window

See tSIP Settings / Plugins. Changes are saved and applied at once (the plugin restarts).

![WinPresence settings](docs/settings.png)

`WinPresence.cfg` is created in the tSIP profile directory, with defaults on first start, example: `WinPresence.cfg.example`.

| key | default | meaning |
|---|---|---|
| `idleSeconds` | `600` | seconds without input before DND (30 is handy for testing); `0` turns the idle trigger off (0..86400). The older `idleMinutes` key is still read |
| `lockTrigger` | `true` | DND while the Windows session is locked |
| `micTrigger` | `true` | DND while another application uses the microphone |
| `micIgnore` | `[]` | executable names whose microphone use does not count (JSON only) |
| `pollSeconds` | `3` | check interval, 1..60 |
| `sipCode` | `486` | SIP code of the DND response, 400..699 |
| `reason` | `"Busy Here"` | SIP reason phrase, no line breaks |

Plugin is not enabled automatically; enable it in tSIP's plugin settings.

