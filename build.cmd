@echo off
setlocal
cd /d "%~dp0"
set "ECLIPSE_CL=cl.exe"
set "ECLIPSE_RC=rc.exe"
if defined ECLIPSE_VC set "ECLIPSE_CL=%ECLIPSE_VC%\bin\Hostx64\x64\cl.exe"
if defined ECLIPSE_SDK set "ECLIPSE_RC=%ECLIPSE_SDK%\bin\10.0.26100.0\x64\rc.exe"
if not defined ECLIPSE_VC where cl.exe >nul 2>nul
if not defined ECLIPSE_VC if errorlevel 1 (
    echo Open an x64 Native Tools Command Prompt with the Windows SDK and run build.cmd again.
    exit /b 1
)
if not exist build mkdir build
pushd build
if exist "projection\include\winrt\Windows.Media.Control.h" set "ECLIPSE_PROJECTION=/Iprojection\include"
"%ECLIPSE_CL%" %ECLIPSE_PROJECTION% /nologo /std:c++20 /utf-8 /W4 /WX /permissive- /O2 /MT /EHsc /LD /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
    ..\src\taskbar_tap.cpp ..\src\control_audio.cpp ..\src\control_system.cpp /Fe:..\EclipseTaskbarTapV22.dll /link /EXPORT:DllGetClassObject,PRIVATE windowsapp.lib ole32.lib oleaut32.lib user32.lib shell32.lib comctl32.lib wlanapi.lib bthprops.lib iphlpapi.lib pdh.lib dxgi.lib dxva2.lib uuid.lib
if errorlevel 1 goto failed
"%ECLIPSE_RC%" /nologo /fo Eclipse.res ..\src\Eclipse.rc
if errorlevel 1 goto failed
"%ECLIPSE_CL%" %ECLIPSE_PROJECTION% /nologo /std:c++20 /utf-8 /W4 /WX /permissive- /O2 /MT /EHsc /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
    /MP4 ..\src\main.cpp ..\src\graphics.cpp ..\src\settings.cpp ..\src\modules.cpp ^
    ..\src\island.cpp ..\src\island_render.cpp ..\src\island_library.cpp ..\src\library.cpp ..\src\quick_controls.cpp ^
    ..\src\media.cpp ..\src\audio.cpp ..\src\notifications.cpp ..\src\lyrics.cpp ..\src\lyrics_overlay.cpp ..\src\lyrics_styles.cpp ..\src\atmosphere.cpp ..\src\atmosphere_art.cpp ..\src\shell.cpp ..\src\shell_search.cpp ..\src\taskbar_effect.cpp ^
    ..\src\widgets.cpp ..\src\widget_document.cpp ..\src\widget_skins.cpp ..\src\widget_weather.cpp control_system.obj Eclipse.res /Fe:..\Eclipse.exe ^
    /link /SUBSYSTEM:WINDOWS /MACHINE:X64 /INCREMENTAL:NO /MANIFEST:NO ^
    user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib urlmon.lib uuid.lib ^
    d2d1.lib dwrite.lib dwmapi.lib comctl32.lib comdlg32.lib windowscodecs.lib windowsapp.lib shcore.lib wbemuuid.lib wtsapi32.lib ^
    d3d11.lib dcomp.lib mfplat.lib mfreadwrite.lib mfuuid.lib dxgi.lib d3dcompiler.lib powrprof.lib shlwapi.lib bcrypt.lib wlanapi.lib bthprops.lib iphlpapi.lib pdh.lib dxva2.lib winhttp.lib
if errorlevel 1 goto failed
popd
exit /b 0
:failed
popd
exit /b 1
