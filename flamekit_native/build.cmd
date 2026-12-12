@echo off
rem build.cmd: compiles FlameKit's native (C++) mod with Visual Studio's compiler into out\flamekit_native\.
rem Run it directly, or leave build_watch.cmd open and it runs whenever a build is asked for.
setlocal
cd /d "%~dp0"
set "ID=flamekit_native"
set "SDK=%~dp0..\EMF-0.6.6\sdk\include"
set "OUT=%~dp0out\%ID%"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novswhere
set "VSDIR="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :nocpp
echo Visual Studio: %VSDIR%
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :novars
if not exist "%SDK%\emf\emf.hpp" goto :nosdk

if not exist "%OUT%" mkdir "%OUT%"
if not exist "%~dp0obj" mkdir "%~dp0obj"
echo Compiling %ID% ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /LD /DMOD_ID=\"%ID%\" /I"%SDK%" /Fo"%~dp0obj/" /Fe"%OUT%\%ID%.dll" "%~dp0src\*.cpp" "%~dp0src\zstddeclib.c" /link /NOLOGO user32.lib gdi32.lib winhttp.lib
if errorlevel 1 goto :failed
copy /y "%~dp0mod.json" "%OUT%\mod.json" >nul
echo BUILD OK: %OUT%\%ID%.dll
rem (2026-12-02) the test of FlameKit's own Lua host (src\fk_lua_host.*, tests\lua_host_test.cpp), in obj\lua_host_test only;
rem it also loads a COPY of ..\flamekit (FlameKit's Lua writes files into its own folder) to list what the host lacks
if not exist "%~dp0tests\lua_host_test.cpp" goto :nohosttest
if exist "%~dp0obj\lua_host_test" rmdir /s /q "%~dp0obj\lua_host_test"
mkdir "%~dp0obj\lua_host_test\obj"
echo Compiling lua_host_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /I"%~dp0src" /Fo"%~dp0obj\lua_host_test\obj/" /Fe"%~dp0obj\lua_host_test.exe" /Fm"%~dp0obj\lua_host_test.map" "%~dp0tests\lua_host_test.cpp" "%~dp0src\fk_lua_host.cpp" "%~dp0src\fk_lua_json.cpp" "%~dp0src\fk_lua_game.cpp" "%~dp0src\fk_lua_data.cpp" "%~dp0src\fk_lua_world.cpp" "%~dp0src\fk_lua_space.cpp" "%~dp0src\game_types.cpp" "%~dp0src\fk_lua_all.cpp" /link /NOLOGO
if errorlevel 1 goto :hosttestfailed
if exist "%~dp0..\flamekit\main.lua" xcopy "%~dp0..\flamekit" "%~dp0obj\lua_host_test\flamekit_copy\" /E /I /Q /Y >nul
"%~dp0obj\lua_host_test.exe" "%~dp0obj\lua_host_test\scratch" "%~dp0obj\lua_host_test\flamekit_copy"
rem any exit code but 0 fails it: a crash gives a negative one, which "if errorlevel 1" does not see
if not "%errorlevel%"=="0" goto :hosttestfailed
echo TESTS OK: lua_host_test
:nohosttest
rem (2026-12-03) FlameKit's own updater at the start that installs a version: old parts removed, the player's files kept
if not exist "%~dp0obj\fut" mkdir "%~dp0obj\fut"
echo Compiling flamekit_update_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /Fo"%~dp0obj\fut/" /Fe"%~dp0obj\flamekit_update_test.exe" "%~dp0tests\flamekit_update_test.cpp" /link /NOLOGO winhttp.lib
if errorlevel 1 goto :futfailed
"%~dp0obj\flamekit_update_test.exe" "%~dp0obj\flamekit_update_test"
if not "%errorlevel%"=="0" goto :futfailed
echo TESTS OK: flamekit_update_test
rem (0.15.622-0.15.625) the game's quest table found by what it holds (src\quest_list.hpp), with data from the owner's game
if not exist "%~dp0obj\qlt" mkdir "%~dp0obj\qlt"
echo Compiling quest_list_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /I"%~dp0src" /Fo"%~dp0obj\qlt/" /Fe"%~dp0obj\quest_list_test.exe" "%~dp0tests\quest_list_test.cpp" /link /NOLOGO
if errorlevel 1 goto :qltfailed
"%~dp0obj\quest_list_test.exe" "%~dp0tests\data\quest_table_1313305.bin"
if not "%errorlevel%"=="0" goto :qltfailed
echo TESTS OK: quest_list_test
rem (0.15.630) the windowed minimap's ground cache gives exactly what working all of it out gives (src\ground_cache.hpp)
echo Compiling ground_cache_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /I"%~dp0src" /Fo"%~dp0obj\qlt/" /Fe"%~dp0obj\ground_cache_test.exe" "%~dp0tests\ground_cache_test.cpp" /link /NOLOGO
if errorlevel 1 goto :gctfailed
"%~dp0obj\ground_cache_test.exe"
if not "%errorlevel%"=="0" goto :gctfailed
echo TESTS OK: ground_cache_test
rem (0.15.674) the Music Orb radio's title reader and MP3 decoding (src\radio_stream.hpp)
echo Compiling radio_stream_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /wd4244 /wd4245 /wd4456 /wd4457 /wd4701 /I"%~dp0src" /Fo"%~dp0obj\qlt/" /Fe"%~dp0obj\radio_stream_test.exe" "%~dp0tests\radio_stream_test.cpp" /link /NOLOGO
if errorlevel 1 goto :rstfailed
"%~dp0obj\radio_stream_test.exe" "%~dp0tests\data\radio_test.mp3"
if not "%errorlevel%"=="0" goto :rstfailed
echo TESTS OK: radio_stream_test
rem (0.15.454) the test of EMF's own update (src\emf_update.hpp), in obj\emf_update_test only: needs both EMF packages
if not exist "%~dp0tests\emf_update_test.cpp" goto :notest
if not exist "%~dp0..\EMF-0.6.6\game\emf\emf_core.dll" goto :nopackages
if not exist "%~dp0..\EMF-0.6.19\game\emf\emf_core.dll" goto :nopackages
if not exist "%~dp0obj\test" mkdir "%~dp0obj\test"
echo Compiling emf_update_test ...
cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W3 /permissive- /Fo"%~dp0obj\test/" /Fe"%~dp0obj\emf_update_test.exe" "%~dp0tests\emf_update_test.cpp" /link /NOLOGO winhttp.lib
if errorlevel 1 goto :testfailed
"%~dp0obj\emf_update_test.exe" "%~dp0obj\emf_update_test" "%~dp0..\EMF-0.6.6\game" "%~dp0..\EMF-0.6.19\game"
if errorlevel 1 goto :testfailed
echo TESTS OK: emf_update_test
goto :notest
:nopackages
echo TESTS SKIPPED: emf_update_test needs ..\EMF-0.6.6 and ..\EMF-0.6.19 next to this folder
:notest
rem the client gets it through FlameKit's own updater (from GitHub), as a player's does: nothing is copied there
exit /b 0

:failed
echo BUILD FAILED
exit /b 1
:testfailed
echo BUILD OK, TESTS FAILED: emf_update_test (the DLL was built; see above)
exit /b 6
:futfailed
echo BUILD OK, TESTS FAILED: flamekit_update_test (the DLL was built; see above)
exit /b 8
:qltfailed
echo BUILD OK, TESTS FAILED: quest_list_test (the DLL was built; see above)
exit /b 9
:gctfailed
echo BUILD OK, TESTS FAILED: ground_cache_test (the DLL was built; see above)
exit /b 10
:rstfailed
echo BUILD OK, TESTS FAILED: radio_stream_test (the DLL was built; see above)
exit /b 11
:hosttestfailed
echo BUILD OK, TESTS FAILED: lua_host_test (the DLL was built; see above)
exit /b 7
:novswhere
echo ERROR: vswhere.exe not found. Is Visual Studio installed?
exit /b 2
:nocpp
echo ERROR: no Visual Studio with the C++ tools found. In the Visual Studio Installer, add the workload "Desktop development with C++".
exit /b 3
:novars
echo ERROR: vcvars64.bat failed.
exit /b 4
:nosdk
echo ERROR: EMF SDK not found: %SDK%\emf\emf.hpp
exit /b 5
