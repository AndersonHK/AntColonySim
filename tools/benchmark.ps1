[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BaselineRoot,
    [Parameter(Mandatory)][string]$BaselineCore,
    [Parameter(Mandatory)][string]$BaselineData,
    [Parameter(Mandatory)][string]$CandidateCore,
    [Parameter(Mandatory)][string]$CandidateData,
    [string]$SavePath,
    [ValidateSet('MD','MT')][string]$BaselineRuntime = 'MT',
    [ValidateSet('MD','MT')][string]$CandidateRuntime = 'MT',
    [ValidatePattern('^\d+\.\d+(\.\d+)?$')][string]$Toolset = '14.44',
    [ValidateRange(1,100)][int]$Samples = 5,
    [ValidateRange(1,100000)][int]$Turns = 1100,
    [ValidateRange(1,100000)][int]$FixtureRepetitions = 1000
)

$ErrorActionPreference = 'Stop'
$candidate = Split-Path $PSScriptRoot -Parent
$baseline = (Resolve-Path -LiteralPath $BaselineRoot).Path
$fromCore = (Resolve-Path -LiteralPath $BaselineCore).Path
$toCore = (Resolve-Path -LiteralPath $CandidateCore).Path
$fromData = (Resolve-Path -LiteralPath $BaselineData).Path
$toData = (Resolve-Path -LiteralPath $CandidateData).Path
$save = if ($SavePath) { (Resolve-Path -LiteralPath $SavePath).Path }
$locator = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$visualStudio = & $locator -products '*' -version '[17.0,18.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
    Select-Object -First 1
if (!$visualStudio) { throw 'Visual Studio 2022 with the C++ toolchain is required.' }
$vcvars = Join-Path $visualStudio 'VC/Auxiliary/Build/vcvars64.bat'

$temporaryRoot = [IO.Path]::TrimEndingDirectorySeparator(
    (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path)
$temporary = New-Item -Path (Join-Path $temporaryRoot "antcolonysim-bench-$([guid]::NewGuid().ToString('N'))") `
    -ItemType Directory

function New-Benchmark([string]$SourceRoot, [string]$Core, [string]$Runtime,
                       [string]$Name, [switch]$Architecture) {
    $buildArguments = @('/nologo', '/std:c++20', '/Zc:__cplusplus', '/W4', '/WX', '/permissive-',
        '/fp:strict', '/EHsc', '/O2', "/$Runtime", '/utf-8', '/DUNICODE', '/D_UNICODE',
        "/I$SourceRoot", "/I$(Join-Path $SourceRoot 'foundation')", "/I$(Join-Path $SourceRoot 'native')")
    if ($Architecture) {
        $buildArguments += '/DANTCOLONYSIM_ARCH_BENCHMARK'
    }
    # A baseline's own driver uses that checkout's native namespace and headers.
    $driver = Join-Path $SourceRoot 'tools/benchmark_simulation.cpp'
    if (!(Test-Path -LiteralPath $driver -PathType Leaf)) {
        $driver = Join-Path $PSScriptRoot 'benchmark_simulation.cpp'
    }
    $buildArguments += $driver
    if ($Architecture) {
        $buildArguments += (Join-Path $SourceRoot 'tests/SimulationArchitectureCheck.cpp')
    }
    $buildArguments += $Core, "/Fe:$Name.exe", '/link', '/MANIFEST:EMBED',
        '/MANIFESTUAC:level=''asInvoker''', 'shell32.lib', 'ole32.lib'
    & $compiler @buildArguments
    if ($LASTEXITCODE -ne 0) { throw "Building $Name failed with exit code $LASTEXITCODE." }
}

function Invoke-Benchmark([string]$Executable, [string[]]$RunArguments) {
    $lines = & $Executable @RunArguments
    if ($LASTEXITCODE -ne 0) { throw "$Executable failed with exit code $LASTEXITCODE." }
    $lines
}

Push-Location -LiteralPath $temporary.FullName
$previousEnvironment = @{}
try {
    @'
@echo off
call "%~1" -vcvars_ver=%~2 >nul
if errorlevel 1 exit /b 1
set INCLUDE
set LIB
set PATH
'@ | Set-Content -LiteralPath './msvc-env.cmd' -Encoding ascii
    $compilerEnvironment = & './msvc-env.cmd' $vcvars $Toolset
    if ($LASTEXITCODE -ne 0) { throw 'The requested x64 MSVC toolset could not be loaded.' }
    foreach ($line in $compilerEnvironment) {
        if ($line -match '^(INCLUDE|LIB|LIBPATH|PATH)=(.*)$') {
            $name, $value = $Matches[1], $Matches[2]
            $previousEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
            [Environment]::SetEnvironmentVariable($name, $value, 'Process')
        }
    }
    $compiler = (Get-Command cl.exe -ErrorAction Stop).Source
    New-Benchmark $baseline $fromCore $BaselineRuntime 'baseline'
    New-Benchmark $candidate $toCore $CandidateRuntime 'candidate' -Architecture
    if (!$save) {
        $save = Join-Path $temporary.FullName 'benchmark.ant'
        Invoke-Benchmark './baseline.exe' @('prepare', $fromData, $save, '2200')
    }

    $cpu = (Get-ItemProperty 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0' `
        -ErrorAction SilentlyContinue).ProcessorNameString
    "CPU $cpu with $([Environment]::ProcessorCount) logical processors"
    "OS $([Environment]::OSVersion.VersionString)"
    "Compiler $((Get-Item -LiteralPath $compiler).VersionInfo.FileVersion)"
    "Fixture SHA-256 $((Get-FileHash -LiteralPath $save).Hash.ToLowerInvariant())"
    "Baseline core SHA-256 $((Get-FileHash -LiteralPath $fromCore).Hash.ToLowerInvariant())"
    "Candidate core SHA-256 $((Get-FileHash -LiteralPath $toCore).Hash.ToLowerInvariant())"
    'Legacy baseline'
    $before = Invoke-Benchmark './baseline.exe' @('measure', $fromData, $save, $Samples, $Turns)
    $before
    'Refactor candidate'
    $after = Invoke-Benchmark './candidate.exe' @('measure', $toData, $save, $Samples, $Turns)
    $after
    if (($before | Where-Object { $_ -like 'committed_ant_fnv64=*' }) -cne `
        ($after | Where-Object { $_ -like 'committed_ant_fnv64=*' })) {
        throw 'Baseline and candidate produced different committed DOS saves.'
    }
    'Synthetic four-patch transfer fixture'
    Invoke-Benchmark './candidate.exe' @('architecture', $Samples, $FixtureRepetitions)
} finally {
    Pop-Location
    foreach ($entry in $previousEnvironment.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value, 'Process')
    }
    $directory = Get-Item -LiteralPath $temporary.FullName
    if ($directory.Parent.FullName -ne $temporaryRoot -or
        ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Unexpected benchmark scratch directory.'
    }
    Get-ChildItem -LiteralPath $directory.FullName -File -Force | Remove-Item -Force
    [IO.Directory]::Delete($directory.FullName)
}
