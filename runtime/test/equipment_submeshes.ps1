param(
    [Parameter(Mandatory)] [string] $Chunk,
    [Parameter(Mandatory)] [string] $Exports,
    [Parameter(Mandatory)] [string] $Output
)
$ErrorActionPreference = 'Stop'
$chunkPath = (Resolve-Path -LiteralPath $Chunk).Path
$exportPath = (Resolve-Path -LiteralPath $Exports).Path
$out = (New-Item -ItemType Directory -Force -Path $Output).FullName
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$flags = @('/nologo','/std:c++17','/EHsc','/utf-8','/W4','/WX','/O2','/MT')
Push-Location $out
try {
    $packedIndex = Join-Path $repo "runtime/data/packed-equipment.txt"
    Set-Content -LiteralPath host.rc -Encoding ascii -Value ('105 RCDATA "{0}"' -f $packedIndex.Replace('\','/'))
    & rc.exe /nologo /fo host.res host.rc
    if ($LASTEXITCODE) { throw 'Offline host resource build failed' }
    & cl.exe @flags /LD "$PSScriptRoot/equipment_submeshes.cpp" host.res /link /OUT:equipment-host.dll /IMPLIB:equipment-host.lib bcrypt.lib
    if ($LASTEXITCODE) { throw 'Offline host build failed' }
    & cl.exe @flags "$PSScriptRoot/equipment_submesh_reader.cpp" equipment-host.lib /Fe:reader.exe
    if ($LASTEXITCODE) { throw 'Independent reader build failed' }
} finally { Pop-Location }
Push-Location $repo
try {
    $fixture = Join-Path $out ("installation-" + [Guid]::NewGuid().ToString('N'))
    & "$out/reader.exe" $chunkPath $exportPath "$repo/runtime/data/packed-equipment.txt" $fixture
    if ($LASTEXITCODE) { throw 'Equipment submesh regression failed' }
    Write-Output "Installation evidence: $fixture"
} finally { Pop-Location }
