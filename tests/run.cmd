@echo off
setlocal
cd /d "%~dp0.."
set "ECLIPSE_TEST_CL=cl.exe"
if defined ECLIPSE_VC set "ECLIPSE_TEST_CL=%ECLIPSE_VC%\bin\Hostx64\x64\cl.exe"
if not exist "build\test-results" mkdir "build\test-results"
set "COMMON=/nologo /std:c++20 /utf-8 /W4 /WX /EHsc /MT /O2 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo:build\test-results\"
"%ECLIPSE_TEST_CL%" %COMMON% tests\verify-lyrics-parser.cpp build\lyrics.obj /Fe:build\test-results\verify-lyrics-parser.exe /link user32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib windowsapp.lib comdlg32.lib uuid.lib || exit /b 1
"%ECLIPSE_TEST_CL%" %COMMON% tests\verify-library.cpp build\library.obj build\quick_controls.obj /Fe:build\test-results\verify-library.exe /link user32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib windowsapp.lib comdlg32.lib uuid.lib urlmon.lib powrprof.lib winmm.lib wbemuuid.lib || exit /b 1
"%ECLIPSE_TEST_CL%" %COMMON% tests\verify-desktop-skins.cpp build\widget_skins.obj build\widget_document.obj /Fe:build\test-results\verify-desktop-skins.exe /link user32.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib windowsapp.lib windowscodecs.lib uuid.lib gdi32.lib || exit /b 1
pwsh -NoProfile -File tests\Run-TestPrograms.ps1 || exit /b 1
exit /b 0
