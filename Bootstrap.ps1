param([ValidateSet('Release','Debug','Both')][string]$Configuration='Both')
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version '[18.0,19.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install Visual Studio 2026 with Desktop development with C++.' }
    $revision='f302756b8af2b763db58e278e30478517dc8eea3'
    if (!(Test-Path third_party/Agama)) {
        git clone https://github.com/GalacticDynamics-Oxford/Agama.git third_party/Agama
        if ($LASTEXITCODE) { throw 'AGAMA checkout failed' }
        git -C third_party/Agama checkout --detach $revision
    }
    if ((git -C third_party/Agama rev-parse HEAD) -ne $revision) {
        throw "AGAMA must be at $revision. Existing checkout left unchanged."
    }
    & "$vs\VC\vcpkg\vcpkg.exe" install --triplet x64-windows-static-md
    if ($LASTEXITCODE) { throw 'vcpkg restore failed' }
    foreach ($cfg in 'Release','Debug') {
        if ($Configuration -ne 'Both' -and $Configuration -ne $cfg) {continue}
        & "$PSScriptRoot\Build-Agama.ps1" -Configuration $cfg
        & "$vs\MSBuild\Current\Bin\amd64\MSBuild.exe" SpiralWake.slnx /m /v:m /p:Platform=x64 /p:Configuration=$cfg
        if ($LASTEXITCODE) {throw "$cfg build failed"}
    }
} finally {Pop-Location}
