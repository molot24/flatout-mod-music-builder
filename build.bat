@echo off
setlocal enabledelayedexpansion
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo Failed to initialize MSVC environment.
  exit /b 1
)

set VORBIS_SRCS=
for %%f in (third_party\vorbis\lib\*.c) do (
  set "name=%%~nxf"
  if /I not "!name!"=="barkmel.c" if /I not "!name!"=="psytune.c" if /I not "!name!"=="tone.c" if /I not "!name!"=="misc.c" (
    set "VORBIS_SRCS=!VORBIS_SRCS! "%%f""
  )
)

rc.exe /nologo app.rc
if errorlevel 1 exit /b 1

cl.exe /nologo /O1 /Os /GL /EHsc /std:c++20 /utf-8 /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS ^
  /Ithird_party\ogg\include /Ithird_party\vorbis\include /Ithird_party\vorbis\lib ^
  main.cpp bed_builder.cpp audio_convert.cpp bfs_packer.cpp donate_dialog.cpp ^
  third_party\ogg\src\bitwise.c third_party\ogg\src\framing.c ^
  %VORBIS_SRCS% app.res ^
  /Fe:flatout_music_builder_cpp.exe ^
  /link /LTCG /SUBSYSTEM:WINDOWS ^
  user32.lib gdi32.lib comctl32.lib dwmapi.lib uxtheme.lib gdiplus.lib ole32.lib shell32.lib comdlg32.lib
if errorlevel 1 exit /b 1
del *.obj *.res 2>nul
echo Build succeeded: flatout_music_builder_cpp.exe
