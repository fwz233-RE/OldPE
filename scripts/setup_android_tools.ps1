# Ensures JDK 17 (in OldPE/.tools/android/jdk17) + shared Android SDK/NDK (default C:\Android\Sdk, no Gradle needed).
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
$root = Split-Path -Parent $PSScriptRoot
$tools = Join-Path $root ".tools\android"
New-Item -ItemType Directory -Force -Path $tools | Out-Null
$dl = Join-Path $tools "_dl"
New-Item -ItemType Directory -Force -Path $dl | Out-Null

function Fetch($url, $out) {
    if (Test-Path $out) { Write-Host "cached $out"; return }
    Write-Host "GET $url"
    Invoke-WebRequest -Uri $url -OutFile "$out.part" -UseBasicParsing
    Move-Item "$out.part" $out
}

# JDK 17 (reuse JAVA_HOME if valid, else install portable JDK 17)
$jdkDir = @($env:JAVA_HOME, (Join-Path $tools "jdk17")) |
    Where-Object { $_ -and (Test-Path (Join-Path $_ "bin\java.exe")) } | Select-Object -First 1
if (-not $jdkDir) {
    $jdkDir = Join-Path $tools "jdk17"
    $z = Join-Path $dl "jdk17.zip"
    Fetch "https://api.adoptium.net/v3/binary/latest/17/ga/windows/x64/jdk/hotspot/normal/eclipse" $z
    $tmp = Join-Path $dl "jdk_x"
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    Expand-Archive $z $tmp
    $inner = Get-ChildItem $tmp -Directory | Select-Object -First 1
    Move-Item $inner.FullName $jdkDir
}
$env:JAVA_HOME = $jdkDir
$env:PATH = "$jdkDir\bin;$env:PATH"

# Shared Android SDK (ANDROID_HOME / ANDROID_SDK_ROOT / C:\Android\Sdk)
$sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "C:\Android\Sdk") |
    Where-Object { $_ } | Select-Object -First 1
$clt = Join-Path $sdk "cmdline-tools\latest"
if (-not (Test-Path "$clt\bin\sdkmanager.bat")) {
    $z = Join-Path $dl "clt.zip"
    Fetch "https://dl.google.com/android/repository/commandlinetools-win-11076708_latest.zip" $z
    $tmp = Join-Path $dl "clt_x"
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    Expand-Archive $z $tmp
    New-Item -ItemType Directory -Force -Path (Split-Path $clt) | Out-Null
    Move-Item (Join-Path $tmp "cmdline-tools") $clt
}

$hasNdk = Get-ChildItem (Join-Path $sdk "ndk") -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
$hasBt = Get-ChildItem (Join-Path $sdk "build-tools") -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
$hasPlat = Get-ChildItem (Join-Path $sdk "platforms") -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not ($hasNdk -and $hasBt -and $hasPlat)) {
    $sm = "$clt\bin\sdkmanager.bat"
    $yes = ("y`n" * 30)
    $yes | & $sm --sdk_root=$sdk --licenses | Out-Null
    & $sm --sdk_root=$sdk "platforms;android-33" "build-tools;36.1.0" "ndk;28.2.13676358" "platform-tools"
}
if (Test-Path $dl) { Remove-Item -Recurse -Force $dl }
Write-Host "DONE sdk=$sdk jdk=$jdkDir"
