# Run from a clean source checkout after build.cmd, with WiX 3.14.1 binaries.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$WixBin,
    [string]$Exe = (Join-Path $PSScriptRoot '..\QiDock.exe'),
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '1.0.0',
    [string]$OutputDir = (Join-Path $PSScriptRoot '..\build\dist')
)
$ErrorActionPreference = 'Stop'
$Exe = (Get-Item -LiteralPath $Exe -ErrorAction Stop).FullName
if ([IO.Path]::GetFileName($Exe) -ne 'QiDock.exe') { throw 'Expected QiDock.exe' }
$WixBin = (Get-Item -LiteralPath $WixBin).FullName
if (Test-Path -LiteralPath $OutputDir) {
    if (Get-ChildItem -LiteralPath $OutputDir -Force) { throw 'Use an empty output folder' }
}
$out = (New-Item -ItemType Directory -Force -Path $OutputDir).FullName
$intermediate = (New-Item -ItemType Directory -Path (Join-Path (Split-Path $out -Parent) ([guid]::NewGuid().ToString()))).FullName
$name = "QiDock-$Version-windows-x64"
$obj = Join-Path $intermediate 'QiDock.wixobj'
$msi = Join-Path $out "$name.msi"
$zip = Join-Path $out "$name.zip"
$source = Join-Path $PSScriptRoot 'QiDock.wxs'

& "$WixBin\candle.exe" -nologo -arch x64 "-dVersion=$Version" "-dExe=$Exe" -out $obj $source
if ($LASTEXITCODE) { throw 'WiX compile failed' }
& "$WixBin\light.exe" -nologo -spdb -ext WixUIExtension -cultures:zh-cn -out $msi $obj
if ($LASTEXITCODE) { throw 'WiX link failed' }

# Never collect a directory, including for portable distributions.
Compress-Archive -LiteralPath $Exe -DestinationPath $zip -CompressionLevel Optimal
$checksums = @($msi, $zip) | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLowerInvariant(), [IO.Path]::GetFileName($_)
}
[IO.File]::WriteAllLines((Join-Path $out 'SHA256SUMS.txt'), [string[]]$checksums, [Text.Encoding]::ASCII)
$checksums
