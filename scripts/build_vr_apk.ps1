# Builds the OldPE VR / Android APK (arm64-v8a): native lib -> assets -> aapt2 -> zipalign -> apksigner.
# Usage: powershell -ExecutionPolicy Bypass -File OldPE/scripts/build_vr_apk.ps1 [-VersionName 1.0.0] [-SkipNative]
param(
    [string]$VersionName = "1.0.0",
    [string]$Abi = "arm64-v8a",   # x86_64 only for emulator testing
    [string]$ServerHost = "",
    [int]$ServerPort = 0,
    [int]$ServerTls = -1,         # -1 = auto (1 if https:// or port 443, else 0)
    [switch]$SkipNative
)
$ErrorActionPreference = "Continue"   # native tools write warnings to stderr; failures are checked via $LASTEXITCODE
$root = Split-Path -Parent $PSScriptRoot          # OldPE
$tools = Join-Path $root ".tools"
$sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "C:\Android\Sdk", (Join-Path $tools "android\sdk")) |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $sdk) { throw "Android SDK missing: install to C:\Android\Sdk or run scripts/setup_android_tools.ps1" }

$ndk = Get-ChildItem (Join-Path $sdk "ndk") -Directory -ErrorAction SilentlyContinue |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
$bt = Get-ChildItem (Join-Path $sdk "build-tools") -Directory -ErrorAction SilentlyContinue |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
$androidJar = @("android-32", "android-33") | ForEach-Object { Join-Path $sdk "platforms\$_\android.jar" } |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $androidJar) {
    $androidJar = Get-ChildItem (Join-Path $sdk "platforms") -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { Join-Path $_.FullName "android.jar" } |
        Where-Object { Test-Path $_ } | Select-Object -First 1
}
$jdk = @($env:JAVA_HOME, (Join-Path $tools "android\jdk17")) |
    Where-Object { $_ -and (Test-Path (Join-Path $_ "bin\java.exe")) } | Select-Object -First 1
if (-not $ndk -or -not $bt -or -not $androidJar -or -not $jdk) {
    throw "Android toolchain incomplete under sdk=$sdk (ndk=$ndk, bt=$bt, jar=$androidJar, jdk=$jdk)"
}
Write-Host "Using SDK=$sdk NDK=$(Split-Path -Leaf $ndk) BT=$(Split-Path -Leaf $bt) JAR=$(Split-Path -Leaf (Split-Path -Parent $androidJar))"
$py = Join-Path $tools "python\python.exe"
$cmake = Join-Path $tools "cmake\bin\cmake.exe"
$ninja = Join-Path $tools "ninja\ninja.exe"
$src = Join-Path $root "vr-android"
$build = if ($Abi -eq "arm64-v8a") { Join-Path $root "build\vr-android" } else { Join-Path $root "build\vr-android-$Abi" }
$stage = Join-Path $build "apk"
$env:JAVA_HOME = $jdk
$env:PATH = "$jdk\bin;$env:PATH"

if (-not (Test-Path $androidJar)) { throw "Android SDK missing: run scripts/setup_android_tools.ps1 first" }

# Resolve default server host from parameter, env var, or local gitignored file (vr-android/local_server.txt)
$rawSrv = $ServerHost
if (-not $rawSrv) { $rawSrv = $env:OLDPE_SERVER_HOST }
$localServerFile = Join-Path $src "local_server.txt"
if (-not $rawSrv -and (Test-Path $localServerFile)) {
    $rawSrv = (Get-Content $localServerFile -Raw).Trim()
}
if ($rawSrv) {
    $s = $rawSrv.Trim().TrimEnd('/')
    $hasScheme = $false
    $schemeTls = $false
    if ($s -match '^(https|wss)://(.+)$') {
        $hasScheme = $true
        $schemeTls = $true
        $s = $Matches[2]
    } elseif ($s -match '^(http|ws)://(.+)$') {
        $hasScheme = $true
        $schemeTls = $false
        $s = $Matches[2]
    }
    $slashIdx = $s.IndexOf('/')
    if ($slashIdx -ge 0) { $s = $s.Substring(0, $slashIdx) }
    if ($s -match '^([^:]+):(\d+)$') {
        $ServerHost = $Matches[1].Trim()
        if ($ServerPort -le 0) { $ServerPort = [int]$Matches[2] }
        if ($ServerTls -lt 0) { $ServerTls = if ($hasScheme) { if ($schemeTls) { 1 } else { 0 } } elseif ($ServerPort -eq 443) { 1 } else { 0 } }
    } else {
        $ServerHost = $s.Trim()
        if ($ServerTls -lt 0) { $ServerTls = if ($hasScheme -and $schemeTls) { 1 } elseif ($ServerPort -eq 443) { 1 } else { 0 } }
        if ($ServerPort -le 0) { $ServerPort = if ($ServerTls -eq 1) { 443 } else { 80 } }
    }
}
if (-not $ServerHost) { $ServerHost = "127.0.0.1" }
if ($ServerTls -lt 0) { $ServerTls = if ($ServerPort -eq 443) { 1 } else { 0 } }
if ($ServerPort -le 0) { $ServerPort = if ($ServerTls -eq 1) { 443 } else { 80 } }
Write-Host ("Default server: {0}://{1}:{2}" -f ($(if ($ServerTls -eq 1) { "https" } else { "http" }), $ServerHost, $ServerPort))

# 1. native library
if (-not $SkipNative) {
    $needConfigure = -not (Test-Path (Join-Path $build "build.ninja"))
    if (-not $needConfigure) {
        $cacheFile = Join-Path $build "CMakeCache.txt"
        if (-not (Test-Path $cacheFile) -or
            -not (Select-String -Path $cacheFile -SimpleMatch "OLDPE_VR_VERSION:STRING=$VersionName" -Quiet) -or
            -not (Select-String -Path $cacheFile -SimpleMatch "OLDPE_DEFAULT_SERVER_HOST:STRING=$ServerHost" -Quiet) -or
            -not (Select-String -Path $cacheFile -SimpleMatch "OLDPE_DEFAULT_SERVER_PORT:STRING=$ServerPort" -Quiet) -or
            -not (Select-String -Path $cacheFile -SimpleMatch "OLDPE_DEFAULT_SERVER_TLS:STRING=$ServerTls" -Quiet)) {
            $needConfigure = $true
        }
    }
    if ($needConfigure) {
        & $cmake -S $src -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_TOOLCHAIN_FILE=$ndk\build\cmake\android.toolchain.cmake" `
            "-DANDROID_ABI=$Abi" -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release `
            "-DOLDPE_VR_VERSION=$VersionName" "-DOLDPE_DEFAULT_SERVER_HOST=$ServerHost" "-DOLDPE_DEFAULT_SERVER_PORT=$ServerPort" "-DOLDPE_DEFAULT_SERVER_TLS=$ServerTls"
        if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
    }
    & $ninja -C $build oldpe_vr
    if ($LASTEXITCODE -ne 0) { throw "native build failed" }
}
$so = Join-Path $build "out\liboldpe_vr.so"
if (-not (Test-Path $so)) { throw "missing $so" }

# 2. stage: stripped libs, assets, icon, Java updater DEX
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage\libs", "$stage\assets", "$stage\res", "$stage\compiled", "$stage\classes", "$stage\dex" | Out-Null
$strip = Join-Path $ndk "toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe"
& $strip --strip-unneeded -o "$stage\libs\liboldpe_vr.so" $so
Copy-Item (Join-Path $src "third_party\openxr-lib\$Abi\libopenxr_loader.so") "$stage\libs\"
& $py (Join-Path $PSScriptRoot "vr_apk_pack.py") assets (Join-Path $root "web\public") "$stage\assets"
& $py (Join-Path $PSScriptRoot "vr_apk_pack.py") icon "$stage\res"

$javaFiles = @(Get-ChildItem (Join-Path $src "java") -Recurse -Filter *.java -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
$dexArgs = @()
if ($javaFiles.Count -gt 0) {
    $javac = Join-Path $jdk "bin\javac.exe"
    $d8 = Join-Path $bt "d8.bat"
    & $javac -source 8 -target 8 -encoding UTF-8 -classpath $androidJar -d "$stage\classes" $javaFiles
    if ($LASTEXITCODE -ne 0) { throw "javac failed" }
    $classFiles = @(Get-ChildItem "$stage\classes" -Recurse -Filter *.class | ForEach-Object { $_.FullName })
    & $d8 --min-api 29 --lib $androidJar --output "$stage\dex" $classFiles
    if ($LASTEXITCODE -ne 0) { throw "d8 dexing failed" }
    $dexFile = Join-Path $stage "dex\classes.dex"
    if (-not (Test-Path $dexFile)) { throw "missing classes.dex" }
    $dexArgs = @("--dex", $dexFile)
}

# 3. resources + manifest
$aapt2 = Join-Path $bt "aapt2.exe"
Get-ChildItem "$stage\res" -Recurse -File | ForEach-Object {
    & $aapt2 compile -o "$stage\compiled" $_.FullName
    if ($LASTEXITCODE -ne 0) { throw "aapt2 compile failed" }
}
$now = Get-Date
$versionCode = [int]$now.ToString("yyMMddHH") * 10 + [int][math]::Floor($now.Minute / 6)
$unsigned = Join-Path $build "oldpe-vr-unsigned.apk"
$flats = (Get-ChildItem "$stage\compiled" -Filter *.flat).FullName
& $aapt2 link -o $unsigned -I $androidJar --manifest (Join-Path $src "AndroidManifest.xml") -A "$stage\assets" `
    --min-sdk-version 29 --target-sdk-version 32 --version-code $versionCode --version-name $VersionName `
    -0 wav $flats
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }
& $py (Join-Path $PSScriptRoot "vr_apk_pack.py") libs $unsigned $Abi @dexArgs "$stage\libs\liboldpe_vr.so" "$stage\libs\libopenxr_loader.so"

# 4. align + sign (release keystore lives outside the repo; keep a backup of it!)
$aligned = Join-Path $build "oldpe-vr-aligned.apk"
& (Join-Path $bt "zipalign.exe") -f -p 4 $unsigned $aligned
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }
$keyDir = Join-Path $env:USERPROFILE ".oldpe-vr"
$ks = Join-Path $keyDir "oldpe-vr-release.jks"
$ksProps = Join-Path $keyDir "keystore.txt"
if (-not (Test-Path $ks)) {
    New-Item -ItemType Directory -Force $keyDir | Out-Null
    $pw = -join ((48..57) + (65..90) + (97..122) | Get-Random -Count 24 | ForEach-Object { [char]$_ })
    & (Join-Path $jdk "bin\keytool.exe") -genkeypair -keystore $ks -storepass $pw -keypass $pw -alias oldpevr `
        -keyalg RSA -keysize 2048 -validity 36500 -dname "CN=OldPE VR, O=fwz233, C=CN"
    if ($LASTEXITCODE -ne 0) { throw "keytool failed" }
    Set-Content -Path $ksProps -Value $pw -Encoding ascii
}
$pw = (Get-Content $ksProps -Raw).Trim()
$outApk = if ($Abi -eq "arm64-v8a") { Join-Path $root "build\oldpe-vr-$VersionName.apk" } else { Join-Path $root "build\oldpe-vr-$VersionName-$Abi-test.apk" }
& (Join-Path $bt "apksigner.bat") sign --v2-signing-enabled true --v3-signing-enabled true --ks $ks --ks-pass "pass:$pw" --ks-key-alias oldpevr --out $outApk $aligned
if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }
& (Join-Path $bt "apksigner.bat") verify $outApk
if ($LASTEXITCODE -ne 0) { throw "apk verify failed" }
Write-Host ("APK ready: {0} ({1:N1} MB, versionCode {2})" -f $outApk, ((Get-Item $outApk).Length / 1MB), $versionCode)
