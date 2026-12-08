param(
    [Parameter(Mandatory = $true)]
    [string]$NdkRoot,
    [ValidateSet('armeabi-v7a', 'arm64-v8a')]
    [string]$Abi = 'armeabi-v7a',
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$OutputDirectory = '',
    [string]$CMakeProgram = 'cmake',
    [string]$NinjaProgram = 'ninja'
)

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$sourceDirectory = Join-Path $repositoryRoot 'src\agent'
$ndkRevision = Split-Path -Leaf $NdkRoot
$buildDirectory = Join-Path $repositoryRoot "build\agent\android-$Abi-$Configuration-$ndkRevision"
$toolchain = Join-Path $NdkRoot 'build\cmake\android.toolchain.cmake'
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $repositoryRoot "build\windows\x64\$Configuration"
}
$applicationOutput = Join-Path $OutputDirectory "agents\android\$Abi"

if (-not (Test-Path -LiteralPath $toolchain -PathType Leaf)) {
    throw "Android NDK toolchain not found: $toolchain"
}

$sdkRoot = Split-Path -Parent (Split-Path -Parent $NdkRoot)
$javac = $null
$studio = (Get-ItemProperty -LiteralPath 'HKLM:/SOFTWARE/Android Studio' -ErrorAction SilentlyContinue).Path
$jdkRoots = @($env:JAVA_HOME, $env:STUDIO_JDK)
if ($studio) { $jdkRoots += Join-Path $studio 'jbr' }
foreach ($jdkRoot in $jdkRoots) {
    if ($jdkRoot -and (Test-Path -LiteralPath (Join-Path $jdkRoot 'bin/javac.exe'))) {
        $javac = Join-Path $jdkRoot 'bin/javac.exe'
        break
    }
}
if (-not $javac) { $javac = (Get-Command javac.exe -ErrorAction SilentlyContinue).Source }
if (-not $javac) { throw 'JDK not found for the Android Ethernet adapter. Set JAVA_HOME or install Android Studio.' }
$java = Join-Path (Split-Path -Parent $javac) 'java.exe'
$d8 = Get-ChildItem -Path "$sdkRoot/build-tools/*/lib/d8.jar" | Sort-Object FullName -Descending | Select-Object -First 1
$androidJar = Get-ChildItem -Path "$sdkRoot/platforms/*/android.jar" | Sort-Object FullName -Descending | Select-Object -First 1
if (-not $d8 -or -not $androidJar) { throw 'Android SDK platform and build-tools with D8 are required.' }

& $CMakeProgram -S $sourceDirectory -B $buildDirectory -G Ninja `
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain" `
    "-DCMAKE_MAKE_PROGRAM=$NinjaProgram" `
    "-DANDROID_ABI=$Abi" `
    '-DANDROID_PLATFORM=android-23' `
    '-DANDROID_STL=c++_static' `
    "-DCMAKE_BUILD_TYPE=$Configuration"
if ($LASTEXITCODE -ne 0) { throw 'Android Agent configure failed' }

& $CMakeProgram --build $buildDirectory --parallel
if ($LASTEXITCODE -ne 0) { throw 'Android Agent build failed' }

& $CMakeProgram -E make_directory $applicationOutput
& $CMakeProgram -E copy_if_different `
    (Join-Path $buildDirectory 'testtools-agent') `
    (Join-Path $applicationOutput 'testtools-agent')

Write-Host "Android Agent ready: $applicationOutput\testtools-agent"
& $CMakeProgram -E copy_if_different (Join-Path $buildDirectory 'iperf3') (Join-Path $applicationOutput 'iperf3')
if ($LASTEXITCODE -ne 0) { throw 'Android iperf3 Runner copy failed' }

# Compile the Android framework adapter from source and package its DEX beside the native Agent.
$classes = Join-Path $buildDirectory 'ethernet-java'
New-Item -ItemType Directory -Force -Path $classes | Out-Null
& $javac --release 8 -encoding UTF-8 -classpath $androidJar.FullName -d $classes (Join-Path $sourceDirectory 'android/EthernetSettings.java') (Join-Path $sourceDirectory 'android/WifiTools.java')
if ($LASTEXITCODE -ne 0) { throw 'Android Ethernet adapter compilation failed' }
$networkClasses = @(Get-ChildItem -LiteralPath (Join-Path $classes 'com/ohmydebug') -Filter '*.class' -File | ForEach-Object FullName)
& $java -cp $d8.FullName com.android.tools.r8.D8 --min-api 23 --lib $androidJar.FullName --output (Join-Path $applicationOutput 'ethernet-settings.jar') @networkClasses
if ($LASTEXITCODE -ne 0) { throw 'Android Ethernet adapter DEX packaging failed' }
