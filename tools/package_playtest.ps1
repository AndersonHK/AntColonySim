[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Original,
    [string]$Binaries,
    [string]$Output
)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if (!$Binaries) {$Binaries=Join-Path $root 'build/x64/Release'}
if (!$Output) {$Output=Join-Path $root 'build/packages'}
$originalPath=(Resolve-Path -LiteralPath $Original).Path
$version=(Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
$private=Join-Path $root 'build/verification-data'
# The pack belongs to this importer build. Earlier versions can coexist.
$importer=Join-Path $Binaries 'antcolonysim-import.exe'
$importHash=(Get-FileHash -LiteralPath $importer).Hash.ToLowerInvariant()
$data=Join-Path $private $importHash
& $importer $originalPath $data | Out-Host
if ($LASTEXITCODE) {throw 'Import verification failed.'}
& py -3 -B (Join-Path $PSScriptRoot 'package_windows.py') --binaries $Binaries --prepared-data $data --output $Output
if ($LASTEXITCODE) {throw 'ZIP assembly or binary content review failed.'}
$stem="antcolonysim-$version-windows-x64-playtest"
$msi=Join-Path $Output "$stem.msi"
& py -3 -B (Join-Path $PSScriptRoot 'build_msi.py') --payload (Join-Path $Output 'payload') --version $version --output $msi
if ($LASTEXITCODE) {throw 'MSI assembly or inventory check failed.'}
$zip=Join-Path $Output "$stem.zip"
& py -3 -B (Join-Path $PSScriptRoot 'verify_windows_package.py') $zip $originalPath --work (Join-Path $root 'build/package-tests')
if ($LASTEXITCODE) {throw 'Clean ZIP installation or silent playtest failed.'}
$checksums=foreach($path in @($zip,$msi)){
    $digest=(Get-FileHash -LiteralPath $path).Hash.ToLowerInvariant()
    "$digest  $([IO.Path]::GetFileName($path))"
}
$checksums | Set-Content -Encoding ascii -LiteralPath (Join-Path $Output 'SHA256SUMS.txt')
$checksums
