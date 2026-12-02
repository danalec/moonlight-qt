# Installing and building

The installer is a chain of steps, each one assuming the previous one ran.
The order below is the same on every platform.

## Order of operations

| # | Step | Command | Notes |
|---|---|---|---|
| 1 | Fetch submodules | `git submodule update --init --recursive` | `moonlight-common-c`, `qmdnsengine`, `SDL_GameControllerDB` (+ `enet`, `nanors`). |
| 2 | Fetch prebuilt dependencies | see [below](#dependencies) | Required on Windows and macOS; Linux uses the system packages. |
| 3 | Configure | `qmake6 moonlight-qt.pro` (Qt 6) / `qmake` (Qt 5) | The `.pro` file builds the sub-projects in order: `moonlight-common-c`, `qmdnsengine`, `h264bitstream`, then `app`. |
| 4 | Compile | `make release` (Linux/macOS), `msbuild` (Windows) | `make debug` for a debug build. |
| 5 | Package | `scripts/build-appimage.sh`, `scripts/generate-dmg.sh`, `scripts/generate-bundle.bat` | Produces the distributable artifact. |

The binary lands in `app/moonlight` (Linux/macOS) or `app/release/Moonlight.exe`
(Windows).

## Prerequisites

| Platform | Requirements |
|---|---|
| Windows | Qt 6.11+ SDK (MSVC build only — MinGW is not supported), Visual Studio 2022+, 7-Zip for the installer, [Graphics Tools](https://learn.microsoft.com/windows-hardware/drivers/install/graphics-tools/) for debug builds. |
| macOS | Qt 6.11+ SDK, Xcode 15+, `create-dmg`. |
| Linux | Qt 6 (Qt 5.12+ works), GCC/Clang, FFmpeg 4.0+, SDL2, SDL2_ttf, OpenSSL, Opus, PulseAudio/ALSA, libdrm; `libplacebo` 7.349.0+ for the Vulkan renderer. |

Run the Windows scripts from a **Qt command prompt** with the working directory
set to the repository root; they locate `qmake` and `msbuild` themselves.

## Dependencies

| Platform | Command | Result |
|---|---|---|
| Windows | `powershell .\setup-deps.ps1` | `libs/windows/` — prebuilt SDL2, FFmpeg, Opus and friends for x64 and ARM64. |
| macOS | `python3 setup-deps.py` | `libs/mac/` — universal build for both architectures. |
| Linux (Steam Link) | `python3 setup-deps.py` | `libs/steamlink/` — prebuilt libraries for the ARM targets. |

The scripts re-download from the `moonlight-qt-deps` releases (`v22` tag) and
clean the target directory first, so re-running them is safe.

## What the Windows installer installs

`scripts/build-arch.bat <release|debug|signed-release>` builds one MSI per
architecture with `msbuild` on `wix/Moonlight/Moonlight.wixproj`, and
`scripts/generate-bundle.bat <config>` builds the x86 bootstrapper
(`wix/MoonlightSetup/MoonlightSetup.wixproj`) that installs it. The bundle:

| Directive | Effect |
|---|---|
| `VersionNT >= v10.0`, 64-bit | Refuses Windows 7/8 and 32-bit systems. |
| `NativeMachine = 34404` / `43620` | Intel/AMD machines get the x64 MSI, ARM64 machines get the arm64 MSI. |
| `VCREDIST_14_x64` / `_ARM64` | Installs the matching Visual C++ 2015-2022 redistributable first. |
| `InstallFolder` | `[ProgramFiles6432Folder]Moonlight Game Streaming`. |
| `AddDesktopShortcutCheckbox` | Optional desktop shortcut; remembered in `HKCU\Software\Moonlight Game Streaming Project\DesktopShortcutInstallState`. |

## Rules and gotchas

- **The architecture follows the Qt kit**, not a script argument: building with
  an x64 Qt produces `build/build-x64-<config>/Moonlight.msi`, an ARM64 Qt
  produces `build/build-arm64-<config>/Moonlight.msi`. The bundle needs
  **both**, so build twice with the two Qt kits before running
  `generate-bundle.bat`.
- **Signed releases**: `signed-release` refuses to run with unstaged changes
  and requires `SIGNTOOL_PARAMS` to be set.
- **Version**: `app/version.txt` is the source of truth; CI overrides it with
  the `CI_VERSION` environment variable.
- The bundle output is renamed to `MoonlightSetup-<version>.exe`.
