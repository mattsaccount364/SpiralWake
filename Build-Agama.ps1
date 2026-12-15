param([ValidateSet('Release','Debug')][string]$Configuration='Release',
      [string]$Packages="$PSScriptRoot\vcpkg_installed\x64-windows-static-md")
$ErrorActionPreference='Stop'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version '[18.0,19.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio 2026 C++ build tools required.' }
if (!(Test-Path "$Packages\include\gsl\gsl_math.h")) { throw "GSL missing in $Packages" }
$source="$PSScriptRoot\third_party\Agama"
$stage="$PSScriptRoot\out\$Configuration\Agama"
New-Item -ItemType Directory -Force "$stage\obj" | Out-Null
Copy-Item "$source\Makefile.msvc","$source\Makefile.list" -Destination $stage -Force
Copy-Item "$source\src" -Destination $stage -Recurse -Force
# The pinned cubature header includes POSIX alloca.h. MSVC supplies _alloca in malloc.h.
'#include <malloc.h>' | Set-Content -Encoding ascii "$stage\alloca.h"
$crt=if ($Configuration -eq 'Debug') {'/MDd /D_DEBUG'} else {'/MD /DNDEBUG'}
@"
CC = cl.exe
COMPILE_FLAGS_ALL = /O2 /openmp /EHsc /W2 /nologo /bigobj /utf-8 /D_CRT_SECURE_NO_WARNINGS $crt
COMPILE_FLAGS_LIB = /I"$stage" /I"$stage\src" /I"$Packages\include"
"@ | Set-Content -Encoding ascii "$stage\Makefile.local"
# Build the upstream source lists in parallel, then use AGAMA's own NMake library target.
@'
include Makefile.list
include Makefile.local
objects:
	cd src && $(CC) $(COMPILE_FLAGS_ALL) $(COMPILE_FLAGS_LIB) /MP8 /c /Fo../obj/ $(SOURCES)
	cd src\torus && $(CC) $(COMPILE_FLAGS_ALL) $(COMPILE_FLAGS_LIB) /MP8 /c /Fo../../obj/ $(TORUSSRC)
'@ | Set-Content -Encoding ascii "$stage\Parallel.mak"
Push-Location $stage
try {
    & cmd.exe /d /c "call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" && nmake /nologo /f Parallel.mak objects && nmake /nologo /f Makefile.msvc agama.lib"
    if ($LASTEXITCODE -ne 0) { throw 'AGAMA static build failed' }
} finally { Pop-Location }
