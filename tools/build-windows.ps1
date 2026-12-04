param(
 [Parameter(Mandatory=$true)][ValidateSet('15.1','17.0')][string]$NukeVersion,
 [Parameter(Mandatory=$true)][string]$NukeRoot,
 [Parameter(Mandatory=$true)][string]$OidnRoot
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$build = Join-Path $repo "build-windows-$NukeVersion"
# Run from the developer shell/toolchain required by the selected Foundry SDK.
cmake -G "Visual Studio 17 2022" -A x64 -S $repo -B $build "-DCMAKE_PREFIX_PATH=$OidnRoot" "-DNUKE_ROOT=$NukeRoot" -DION_BUILD_NUKE=ON
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build --config Release --parallel 4
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$env:PATH = "$OidnRoot\bin;" + $env:PATH
ctest --test-dir $build -C Release --output-on-failure
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Write-Host "Build passed. Run Nuke integration gates before packaging the DLL."
