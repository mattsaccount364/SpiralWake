param([ValidateSet('Release','Debug')][string]$Configuration='Release',
      [switch]$Benchmark,[switch]$Graphics,[switch]$Experiments,[switch]$Pilot)
$ErrorActionPreference='Stop'
$bin="$PSScriptRoot\out\$Configuration"
Push-Location $bin
try {
    & .\SpiralWakeTests.exe
    if ($LASTEXITCODE) { throw "SpiralWakeTests failed ($LASTEXITCODE)" }
    $isa = & "$env:CUDA_PATH\bin\cuobjdump.exe" --dump-sass SpiralWakeCuda/gravity.cu.obj
    if ($LASTEXITCODE -or !($isa -match 'FFMA|FMUL')) {throw 'Missing CUDA device code'}
    $fp64=$isa | Select-String '\b(DADD|DMUL|DFMA|DSETP|DSET|DMNMX|D2F|F2D|[A-Z0-9_]+\.F64)'
    if ($fp64) { throw "FP64 instruction in SpiralWakeCuda: $($fp64[0])" }
    Write-Output 'Verified FP32 CUDA instructions.'
    foreach ($definition in Get-ChildItem -LiteralPath "$PSScriptRoot\experiments" -Filter *.json) {
        $estimate = & .\SpiralWakeRunner.exe plan $definition.FullName
        if ($LASTEXITCODE) { throw "Invalid experiment $($definition.Name)" }
        if ($definition.BaseName -eq 'migration' -and $estimate -notmatch '^105 jobs,') {
            throw 'Unexpected migration campaign size'
        }
    }
    if ($Pilot) {
        $folder = Join-Path $bin ('pilot-' + (Get-Date -Format yyyyMMdd-HHmmss))
        & .\SpiralWakeRunner.exe sweep "$PSScriptRoot\experiments\pilot.json" $folder --duty 75
        if ($LASTEXITCODE) { throw "Pilot failed. See $folder" }
        $rows = Import-Csv -LiteralPath (Join-Path $folder 'summary.csv')
        if ($rows.Count -ne 3 -or [double]$rows[1].peak_A2 -lt 1.5 * [double]$rows[2].peak_A2) {
            throw 'Expected a stronger two-arm response for the prograde flyby.'
        }
        $control = Import-Csv -LiteralPath (Join-Path $folder 'run-0000/conservation.csv')
        $meta = Get-Content -Raw (Join-Path $folder 'run-0000/manifest.json') | ConvertFrom-Json
        foreach ($sample in $control) {
            if ([math]::Abs([double]$sample.relative_dE) -gt .001 -or
                [math]::Abs([double]$sample.dLz / $meta.angular) -gt .001) { throw 'Isolated conservation regression' }
        }
        Write-Output "Pilot report in $folder"
    }
    if ($Benchmark) {
        & .\SpiralWakeTests.exe --benchmark | Tee-Object benchmark.csv
        if ($LASTEXITCODE) { throw 'Benchmark failed' }
    }
    if ($Graphics) {
        $proc=Start-Process -FilePath "$bin\SpiralWake.exe" -ArgumentList '--smoke' -WindowStyle Hidden -Wait -PassThru
        if ($proc.ExitCode) {throw 'OpenGL test failed. See error.log.'}
        Get-Content render.log
    }
    if ($Experiments) {
        & .\SpiralWakeInitialConditions.exe 0 cache
        if ($LASTEXITCODE) {throw 'Galaxy generation failed'}
        foreach ($id in 0,1,2) {
            $steps=if ($id -eq 0) {3200} else {2000}
            & .\SpiralWakeTests.exe --experiment cache $id $steps > "run$id.csv"
            if ($LASTEXITCODE) {throw "Experiment $id failed"}
        }
        & .\SpiralWakeTests.exe --experiment cache 0 6400 half > runhalf.csv
        if ($LASTEXITCODE) {throw 'Half-step experiment failed'}
        $pro=(Import-Csv run1.csv | Measure-Object -Property outer_A2 -Maximum).Maximum
        $retro=(Import-Csv run2.csv | Measure-Object -Property outer_A2 -Maximum).Maximum
        if ($pro -lt 1.5*$retro) {throw 'Weak tidal response relative to the retrograde control'}
        $coarse=Import-Csv run0.csv | Select-Object -Last 1
        $fine=Import-Csv runhalf.csv | Select-Object -Last 1
        foreach ($name in 'rms_z_kpc','sigma_R_kms') {
            if ([math]::Abs([float]$coarse.$name/[float]$fine.$name-1) -gt .05) {
                throw "Timestep sensitivity of $name exceeds 5%"
            }
        }
        Write-Output "Peak prograde and retrograde outer A2 were $pro and $retro."
    }
} finally { Pop-Location }
