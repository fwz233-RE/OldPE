$ErrorActionPreference = 'Stop'
$oldpeDir = Split-Path -Parent $PSScriptRoot
$tools = Join-Path $oldpeDir ".tools"
$emsdk = Join-Path $tools "emsdk"

$env:EMSDK = $emsdk
$env:EMSDK_NODE = "$emsdk\node\24.19.0_64bit\node.exe"
$env:EMSDK_PYTHON = "$emsdk\python\3.13.3_64bit\python.exe"
$env:PATH = "$emsdk;$emsdk\upstream\emscripten;$emsdk\upstream\bin;$tools\cmake\bin;$tools\ninja;$emsdk\python\3.13.3_64bit;$emsdk\node\24.19.0_64bit;$env:PATH"

$buildDir = Join-Path $oldpeDir "build\wasm"
$toolchain = "$emsdk\upstream\emscripten\cmake\Modules\Platform\Emscripten.cmake"

if (!(Test-Path "$buildDir\build.ninja")) {
    New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
    & "$tools\cmake\bin\cmake.exe" -S (Join-Path $oldpeDir "engine-patches") -B $buildDir -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$toolchain" -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& "$tools\ninja\ninja.exe" -C $buildDir
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$pubDir = Join-Path $oldpeDir "web\public"
New-Item -ItemType Directory -Force -Path $pubDir | Out-Null
$outputs = @("$buildDir\oldpe.js", "$buildDir\oldpe.wasm")
if (Test-Path "$buildDir\oldpe.data") { $outputs += "$buildDir\oldpe.data" }
Copy-Item $outputs $pubDir -Force
Write-Host "Built and copied Wasm artifacts to $pubDir"
Get-Item "$pubDir\oldpe.*" | Select-Object Name, @{N='MB';E={[math]::Round($_.Length/1MB, 2)}}
