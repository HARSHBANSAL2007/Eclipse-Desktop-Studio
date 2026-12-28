# Eclipse Desktop Studio

Eclipse is a native Windows 11 desktop customization app. Build a desktop with live wallpapers, widgets, synced lyrics, an Island media hub and optional Windows shell styling. The x64 app uses Windows graphics and media APIs and runs from the notification area.

## What’s included

| Module | Features |
| --- | --- |
| Island | Compact expandable hub, media transport, per-display placement, app shortcuts, file shelf and optional notification cards |
| Lyrics | Playback-synced local LRC, SRT and WebVTT, word highlighting, overlays, themes and timing offsets |
| Atmosphere | Local MP4, GIF and still images, per-display playback, a thumbnail library, procedural and audio-reactive presets |
| Widgets | Native visual editor, built-in desktop skins, clocks, system meters, media widgets and compatible Rainmeter INI imports |
| Shell | Optional launcher, Windows auto-hide controls and experimental styling of compatible native taskbar, Start and Windows Panels surfaces |

## Install on Windows 11 x64

1. Download the Windows x64 installer ZIP or portable ZIP from Releases. Compare its SHA-256 with the matching entry in `SHA256SUMS.txt`. PowerShell can compute the hash with `Get-FileHash -Algorithm SHA256 .\Eclipse-0.10.5-windows-x64.zip`.
2. Extract the entire ZIP. For the installer ZIP, open PowerShell in the extracted folder and run `.\Install.ps1` for a per-user install and Start menu shortcut. For the portable ZIP, open `Eclipse.exe` directly and keep its helper DLL beside it.
3. To uninstall the per-user version, exit Eclipse from its tray menu, then run `Uninstall.ps1` in the installed version folder printed by the installer. Your settings and imported files are kept.

The first release is unsigned. Windows or an administrator’s execution policy can block it. Verify the download and follow your organization’s policy. The per-user installer needs no administrator access. Windows may require package identity and user consent for Island notification integration. Developers can build an MSIX separately with the packaging script.

## Compatibility and privacy

- Native taskbar, Start, Phone Link and Windows Panels styling is experimental and opt-in. Availability depends on the Windows build and the native visual elements Windows exposes. Search styling targets the outer frame. Avoid using a second shell styler on the same surface.
- Run `Eclipse.exe --safe-mode` if a desktop module causes trouble. Safe Mode suspends desktop modules while preserving saved preferences.
- Media playback controls depend on the player’s Windows media session. Lyrics require timed local content you’re allowed to use. When only line timestamps are available, word highlighting uses an estimate.
- Atmosphere depends on the codecs and display drivers available to Windows. Some virtual displays and fullscreen transitions behave differently. Rainmeter import supports a defined subset of local meters and assets. [Widget format](WIDGET_FORMAT.md)
- Settings and imported file references are local. Weather is optional and sends configured coordinates to Open-Meteo. Opening external bookmarks launches the corresponding site or app. [Third-party notices](THIRD_PARTY_NOTICES.md)

## Build from source

Install Visual Studio 2022 or newer with the C++ desktop workload, the Windows SDK and PowerShell 7. Open an **x64 Native Tools Command Prompt** at the repository root:

```bat
pwsh -NoProfile -File packaging\Restore-BuildDependencies.ps1
build.cmd
tests\run.cmd
pwsh -NoProfile -File packaging\New-PortableRelease.ps1
```

The dependency restore verifies the pinned Microsoft C++/WinRT archive before extracting its headers. Build outputs stay local. The MSIX script is intended for developers with a signing setup or controlled testing. [Microsoft MSIX signing guidance](https://learn.microsoft.com/windows/msix/package/signing-package-overview)

## Performance measurement

On one Windows 11 x64 PC, the installed v0.10.5 candidate averaged **18.82 MiB working set** and **3.51 MiB private committed memory** over 18.41 seconds and 36 samples. Eclipse was idle in the tray with the dashboard closed and optional desktop modules off. There was no measurable process CPU time increase in that interval. These numbers describe the idle process under those conditions. Live wallpaper, widgets and other active modules use additional resources.

## Contributing

Use a branch from `main` and keep pull requests focused. Include steps to reproduce a bug, your Windows build, and any relevant display or feature settings. Attach synthetic or shareable fixtures and redact credentials, notification contents and personal paths. Build with `build.cmd` and run `tests\run.cmd` before opening a pull request. Confirm that any submitted code or assets can be distributed under this repository’s license and include required third-party notices.

## License

Original Eclipse contributions are available under the [MIT License](LICENSE). See [third-party notices](THIRD_PARTY_NOTICES.md) for dependencies, service terms and references.
