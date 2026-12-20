param(
    [Parameter(Mandatory = $true)][string]$Fallout4,
    [string]$Sdk = (Join-Path $Fallout4 'src'),
    [string]$Ninja = 'ninja',
    [string]$SevenZip = 'C:/Program Files/7-Zip/7z.exe'
)

$ErrorActionPreference = 'Stop'
$workspace = Split-Path -Parent $PSScriptRoot
$build = Join-Path $workspace 'build/arousal-drips-native'
$stage = Join-Path $workspace ('build/arousal-drips-package-' + [guid]::NewGuid().ToString('N'))
$dist = Join-Path $workspace 'dist'
$data = Join-Path $stage 'mod'
$source = Join-Path $stage 'source'
$natives = Join-Path $data 'F4SE/Plugins'
$assets = Join-Path $source 'Inputs/Anatomy'

function Assert-Success([string]$operation) {
    if ($LASTEXITCODE -ne 0) {
        throw "$operation failed with exit code $LASTEXITCODE"
    }
}

Get-Command cl.exe, cmake, node, $Ninja, $SevenZip | Out-Null
$Ninja = (Get-Command $Ninja).Source
$Sdk = (Resolve-Path -LiteralPath $Sdk).Path
if (!(Test-Path -LiteralPath (Join-Path $Sdk 'f4se/f4se/PluginAPI.h'))) {
    throw 'Point -Sdk to the F4SE 0.6.23 src folder.'
}

$includedInputs = Join-Path $workspace 'Inputs/Anatomy'
New-Item -ItemType Directory -Force $dist, $natives, $assets | Out-Null
if (Test-Path -LiteralPath $includedInputs) {
    Copy-Item -Path (Join-Path $includedInputs '*') -Destination $assets -Recurse
    $copying = Join-Path $PSScriptRoot 'COPYING'
} else {
    $anatomy = @(Get-ChildItem -LiteralPath (Join-Path $workspace 'Corpos') -Filter 'Anatomy 109435 1.2.9*.7z')
    $engine = @(Get-ChildItem -LiteralPath (Join-Path $workspace 'Corpos') -Filter 'fo4-ocbpc-7d3978fc830d*.zip')
    if ($anatomy.Count -ne 1 -or $engine.Count -ne 1) {
        throw 'Expected the Anatomy 1.2.9 asset archive and fo4-ocbpc source for commit 7d3978fc830d in Corpos.'
    }
    & $SevenZip x $anatomy[0].FullName "-o$assets" -y 'Data\Meshes\Anatomy\Strand\*.nif' `
        'Data\Textures\Anatomy\Strand\*.dds' 'Data\Materials\Anatomy\Strand.bgsm' 'Anatomy - LICENSE.txt' | Out-Null
    Assert-Success 'Extract Anatomy assets'
    $engineLicense = Join-Path $stage 'license'
    & $SevenZip e $engine[0].FullName "-o$engineLicense" -y -ir'!COPYING' | Out-Null
    Assert-Success 'Extract engine licence'
    $copying = Join-Path $engineLicense 'COPYING'
}

& cmake -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$Ninja" `
    '-DCMAKE_BUILD_TYPE=Release' "-DF4SE_SDK=$Sdk" '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded'
Assert-Success 'Configure the DLL'
& cmake --build $build --parallel 4
Assert-Success 'Build the DLL'
& ctest --test-dir $build --output-on-failure
Assert-Success 'Run drip tests'

& node (Join-Path $PSScriptRoot 'make-assets.cjs') (Join-Path $assets 'Data') $data
Assert-Success 'Give assets a standalone namespace'
Copy-Item -LiteralPath (Join-Path $build 'ArousalDrips.dll') -Destination $natives
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'ArousalDrips.ini') -Destination $natives
# WetMesh (wet skin layer) stays out of the 0.9.0 package; it is still in the source.
Copy-Item -Path (Join-Path $PSScriptRoot 'StrandLook/*') -Destination $data -Recurse -Force   # see-through strand (0.5.4)
Copy-Item -LiteralPath $copying -Destination (Join-Path $data 'COPYING')
Copy-Item -LiteralPath (Join-Path $assets 'Anatomy - LICENSE.txt') -Destination (Join-Path $data 'Anatomy-LICENSE.txt')
foreach ($file in @('README.txt', 'LEIA-ME.txt', 'NOTICE.txt')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $data
}
Copy-Item -LiteralPath $PSScriptRoot -Destination $source -Recurse
Copy-Item -LiteralPath $copying -Destination (Join-Path $source 'ArousalDrips/COPYING') -Force

foreach ($package in @(
    @{ Name = 'ArousalDrips-0.9.0-beta-MO2.zip'; Directory = $data },
    @{ Name = 'ArousalDrips-0.9.0-beta-Source.zip'; Directory = $source }
)) {
    $tempZip = Join-Path $stage $package.Name
    Push-Location $package.Directory
    try {
        & $SevenZip a -tzip $tempZip '*' | Out-Null
        Assert-Success "Create $($package.Name)"
        & $SevenZip t $tempZip | Out-Null
        Assert-Success "Verify $($package.Name)"
    } finally {
        Pop-Location
    }
    Move-Item -LiteralPath $tempZip -Destination (Join-Path $dist $package.Name) -Force
}
