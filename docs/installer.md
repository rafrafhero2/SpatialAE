# The installer

`SpatialAe-Setup-v<version>.exe` is one file that installs, updates and
uninstalls SpatialAe. It is made by `scripts/package.ps1`; its code is in
`installer/`.

## What it installs

| What | Where |
| --- | --- |
| SpatialAe, Qt, the Visual C++ runtime, licenses, the uninstaller | `C:\Program Files\SpatialAe` |
| The plug-in `SpatialAe_Bridge.aex` | `Plug-ins\SpatialAe` of every After Effects 2024 or newer it finds |
| The panel | `C:\Program Files (x86)\Common Files\Adobe\CEP\extensions\com.spatialae.cep` |
| Start menu entry | for all users |
| Install path, executable, version | `HKLM\Software\SpatialAe` |
| `.spae` files: SpatialAe's icon, opened by SpatialAe | `HKLM\Software\Classes\.spae` and `SpatialAe.RigPreset`; uninstalling removes them, `.spae` only if it is still SpatialAe's |
| Entry in *Settings > Apps* | `HKLM\...\Uninstall\SpatialAe` |
| `PlayerDebugMode = 1` | `HKCU\Software\Adobe\CSXS.11` to `CSXS.16` |

- After Effects is found through its registry entries (also on another drive)
  and in `C:\Program Files\Adobe`. The plug-in uses After Effects' interfaces
  up to those of 24.4: 24.0 to 24.3 cannot load it. Only 2026 (26.3) was tested.
- After Effects installed later: run the setup again.
- The panel finds the app through `install-path.txt`, which the setup writes
  into the panel's folder.
- The plug-in uses the C++ runtime After Effects has already loaded; it is
  built so that an older one works too (`_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR`).

## Signing

Nothing is signed: there is no certificate.

- **The setup**: Windows SmartScreen may warn (*More info > Run anyway*), and
  the permission dialog says "unknown publisher".
- **The panel**: After Effects loads unsigned panels only with
  `PlayerDebugMode`. It is set for the user who runs the setup; another user
  of the same computer has to run the setup too to see the panel. The setting
  allows every unsigned panel, not just this one, so the uninstaller leaves it
  (others may rely on it).

## How it works

- Windows only: Direct2D window, C++ runtime linked in, no Qt. DLLs are loaded
  from Windows' folder only.
- Buttons, pages and the progress bar move on springs (`installer/Motion.h`),
  one frame per screen refresh; nothing is drawn while nothing moves. With
  Windows' *Animation effects* off, everything changes at once.
- The window runs as the user. The part that writes to Program Files is the
  same program started again as administrator.
- It does nothing while After Effects or SpatialAe runs, and says so.
- All or nothing: the new files are written beside the old ones, then swapped;
  if one swap fails, every one is undone (`tst_setup`).
- The files are compressed as one block (LZMS) behind a SHA-256, so a damaged
  download is refused before anything changes.
- Uninstalling removes the app, the plug-in and the panel. The user's camera
  rigs, shortcuts and settings in `%LOCALAPPDATA%\SpatialAe` stay.
- Log: `%TEMP%\SpatialAe-Setup.log`.

| Argument | Effect |
| --- | --- |
| (none) | The window |
| `/quiet` | No window; exit code 0 = installed. Windows still asks for permission |
| `/uninstall` | Uninstall; also with `/quiet` |
| `/update <pid>` | Used by SpatialAe: waits for it to close, installs, starts it again |
| `/test <folder>` | Everything goes into that folder and a test registry key |

Limits: the window can be used with the keyboard (Tab, Enter, Esc), but it
does not describe itself to screen readers; `/quiet` works without it.

## Making a release

1. Set the version in `CMakeLists.txt`, `integration/cep/CSXS/manifest.xml`
   (twice), `integration/cep/js/panel.js` and `installer/Resources/setup.manifest`.
2. `scripts/build.ps1 -Config All -Test`, then `scripts/package.ps1`. The latter
   checks every DLL dependency, installs the finished setup into a test
   folder and starts the installed app without Qt on the `PATH`.
3. Commit, push, and publish the release with the tag `v<version>` and the
   setup attached under its own name. SpatialAe finds it by that name
   ([updates.md](updates.md)).
