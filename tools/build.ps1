[CmdletBinding()]
param([ValidateSet('Debug','Release')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$locator = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$msbuild = & $locator -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\Current\Bin\MSBuild.exe' | Select-Object -First 1
if (!$msbuild) { throw 'Install Visual Studio 2022 with Desktop development with C++ and a Windows 10 or 11 SDK.' }
$previousEndpoint = $env:_MSPDBSRV_ENDPOINT_
try {
    # Keep the symbols writer in the same build context as this compiler/linker invocation.
    $env:_MSPDBSRV_ENDPOINT_ = 'AntColonySim-' + [guid]::NewGuid().ToString('N')
    & $msbuild (Join-Path $root 'AntColonySim.sln') /m:1 /nr:false /nologo /verbosity:minimal "/p:Configuration=$Configuration" /p:Platform=x64
    $buildResult = $LASTEXITCODE
} finally {
    $env:_MSPDBSRV_ENDPOINT_ = $previousEndpoint
}
if ($buildResult -eq 0) {
    $outputFolder = Join-Path $root "build\x64\$Configuration"
    $candidate = Get-Item -LiteralPath (Join-Path $outputFolder 'AntColonySim.exe')
    $digest = (Get-FileHash -LiteralPath $candidate.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $receipt = @("Executable: $($candidate.FullName)", "Configuration: $Configuration | x64",
        "Linked (UTC): $($candidate.LastWriteTimeUtc.ToString('o'))", "SHA-256: $digest")
    $receipt | Set-Content -LiteralPath (Join-Path $outputFolder 'build-info.txt') -Encoding utf8
    Write-Output "AntColonySim $Configuration x64 ($($digest.Substring(0,12))) at $($candidate.FullName)"
}
exit $buildResult

