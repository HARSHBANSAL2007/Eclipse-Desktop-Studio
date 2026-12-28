# Third-party notices

## Windows build and runtime components

Eclipse builds against the Windows SDK and uses Windows components already present on the target system. The release artifacts contain no SDK, media codecs, fonts, or Microsoft installer. Visual C++ is linked with the static runtime. C++/WinRT projection code is provided by Microsoft under the MIT License. The full upstream notice is included in [LICENSE-CPPWINRT.txt](LICENSE-CPPWINRT.txt). [C++/WinRT](https://github.com/microsoft/cppwinrt) · [Microsoft redistribution guidance](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files)

## Format and platform compatibility

- **Rainmeter.** The local importer reads a subset of Rainmeter’s documented skin format. Eclipse does not ship or load Rainmeter’s GPL-2.0 runtime, plugins, configuration presets, or third-party skins. An imported skin and its images retain their own terms. The four built-in Eclipse presets are defined in C++ and reference installed fonts by name. [Rainmeter project and license](https://github.com/rainmeter/rainmeter) · [Skin documentation](https://docs.rainmeter.net/manual/getting-started/skin-anatomy/)
- **Weather.** The optional weather widget requests forecast data from Open-Meteo over HTTPS when configured with coordinates. The widget credits Open-Meteo. The public endpoint is for non-commercial use and the data is provided under CC BY 4.0. Any use of the hosted service is subject to its terms independently of Eclipse’s source license. [Open-Meteo terms and attribution](https://open-meteo.com/en/terms)
- **Media.** Eclipse uses Windows system media sessions for compatible apps such as Spotify and browsers. Media controls and metadata come from Windows. Timed lyrics come from local user-provided files or a locally linked compatible cache. The release contains no music, lyrics, recordings, platform SDKs, or service credentials. Provider and app names identify compatibility.
- **Shell research.** TranslucentTB, Windhawk mods and the Windows 11 Start menu styling guide were technical references for identifying Windows surfaces and related APIs. This release includes Eclipse’s own native helper and no upstream shell-customizer executable, theme presets or source files. [TranslucentTB](https://github.com/TranslucentTB/TranslucentTB) · [Windhawk mods](https://github.com/ramensoftware/windhawk-mods) · [Start menu styling guide](https://github.com/ramensoftware/windows-11-start-menu-styling-guide)

Brim and Lyric Overlay influenced Eclipse’s native implementation. Their applications, dependencies, settings, files and project history are outside this distribution.
