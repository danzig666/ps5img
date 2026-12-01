@echo off
rem Builds build\ps5img.exe with MSVC (Visual Studio 2022 or its Build Tools, C++ workload).
rem The format code comes from the far-ps5pkg submodule: git submodule update --init
setlocal
set "ROOT=%~dp0"
set "CORE=%ROOT%external\far-ps5pkg\"
if not exist "%CORE%src\handler.cpp" (echo far-ps5pkg submodule missing: run git submodule update --init & exit /b 1)
if defined VSCMD_VER goto :have_vs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -products * -latest -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio C++ build tools not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
:have_vs
if not exist "%ROOT%build\obj" mkdir "%ROOT%build\obj"
cd /d "%ROOT%build\obj"
set CFLAGS=/nologo /O2 /MT /EHsc /std:c++17 /W3 /utf-8 /DNDEBUG /DUNICODE /D_UNICODE /DNOMINMAX /I"%CORE%src" /I"%CORE%third_party\7zip-src\CPP" /I"%CORE%third_party\miniz" /wd4996 /wd4244 /wd4267
set SRC="%CORE%src\common.cpp" "%CORE%src\crypto.cpp" "%CORE%src\pfs.cpp" "%CORE%src\pfs_write.cpp" "%CORE%src\exfat.cpp" "%CORE%src\exfat_write.cpp" "%CORE%src\ufs2.cpp" "%CORE%src\ufs2_write.cpp" "%CORE%src\pkg.cpp" "%CORE%src\naps.cpp" "%CORE%src\kraken.cpp" "%CORE%src\handler.cpp" "%CORE%src\guids.cpp"
cl %CFLAGS% /c %SRC% "%ROOT%src\ps5img.cpp" "%ROOT%src\pkgmake.cpp" || exit /b 1
cl %CFLAGS% /c /TC /wd4146 "%CORE%third_party\miniz\miniz.c" || exit /b 1
link /nologo /OUT:"%ROOT%build\ps5img.exe" common.obj crypto.obj pfs.obj pfs_write.obj exfat.obj exfat_write.obj ufs2.obj ufs2_write.obj pkg.obj naps.obj kraken.obj handler.obj guids.obj miniz.obj ps5img.obj pkgmake.obj oleaut32.lib ole32.lib bcrypt.lib user32.lib || exit /b 1
echo built %ROOT%build\ps5img.exe
