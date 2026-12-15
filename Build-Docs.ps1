[CmdletBinding()]
param([switch]$Clean)
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'docs/latex'
$build = Join-Path $PSScriptRoot 'out/manual'
$target = Join-Path $PSScriptRoot 'docs/SpiralWake.pdf'
foreach ($command in 'pdflatex','bibtex') {
    if (!(Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "Install MiKTeX and put $command on PATH."
    }
}
New-Item -ItemType Directory -Force -Path $build | Out-Null
if ($Clean) {
    foreach ($ext in 'aux','bbl','blg','log','out','toc','pdf') {
        $old = Join-Path $build "SpiralWake.$ext"
        if (Test-Path -LiteralPath $old -PathType Leaf) { Remove-Item -LiteralPath $old }
    }
}
function Invoke-ManualTypesetting {
    $options = @('-interaction=nonstopmode','-halt-on-error','-file-line-error',"-output-directory=$build")
    $messages = & pdflatex @options SpiralWake.tex 2>&1
    if ($LASTEXITCODE) {
        $messages | Select-Object -Last 32 | Out-Host
        throw "LaTeX failed. See $build/SpiralWake.log"
    }
}
Push-Location -LiteralPath $source
try {
    Invoke-ManualTypesetting
    Copy-Item -LiteralPath 'references.bib' -Destination $build
    Push-Location -LiteralPath $build
    try {
        & bibtex SpiralWake
        if ($LASTEXITCODE) { throw 'BibTeX failed.' }
    } finally { Pop-Location }
    for ($i = 0; $i -lt 4; $i++) {
        Invoke-ManualTypesetting
        $log = Get-Content -LiteralPath (Join-Path $build 'SpiralWake.log') -Raw
        if ($i -ge 1 -and $log -notmatch 'Rerun to|Rerun LaTeX|Label\(s\) may have changed') { break }
    }
    $problems = $log -split '\r?\n' | Where-Object {
        $_ -match 'Overfull \\[hv]box|Missing character:|undefined (references|citations)|multiply defined|Rerun to|Rerun LaTeX|Label\(s\) may have changed|destination with the same identifier'
    }
    if ($problems) {
        $problems | Out-Host
        throw 'Resolve the layout or reference problems before publishing.'
    }
    Copy-Item -LiteralPath (Join-Path $build 'SpiralWake.pdf') -Destination $target -Force
    Write-Output "Manual built at $target"
} finally { Pop-Location }
