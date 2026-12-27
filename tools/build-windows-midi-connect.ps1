param()
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$build = Join-Path $repo 'build/windows-midi-connect'
$cmake = (Get-Command cmake.exe -CommandType Application -TotalCount 1).Source

& $cmake -S $repo -B $build -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release `
    -DBROTRACKER_BUILD_WINDOWS_MIDI_CONNECT=ON
if ($LASTEXITCODE -ne 0) { throw 'Windows MIDI Connect configure failed.' }

& $cmake --build $build --target BroTrackerMidiConnect test_windows_midi_connect --parallel
if ($LASTEXITCODE -ne 0) { throw 'Windows MIDI Connect build failed.' }

$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
& $ctest --test-dir $build -R '^windows_midi_connect$' --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'Windows MIDI Connect tests failed.' }

$built = Join-Path $build 'BroTrackerMidiConnect.exe'
$deployed = Join-Path $repo 'deploy/windows/BroTrackerMidiConnect.exe'
Copy-Item -LiteralPath $built -Destination $deployed -Force
$hash = (Get-FileHash -LiteralPath $deployed).Hash
if ($hash -ne (Get-FileHash -LiteralPath $built).Hash) { throw 'Build and deployed hashes differ.' }
Write-Host "Deployed $deployed"
Write-Host "SHA-256 $hash"
