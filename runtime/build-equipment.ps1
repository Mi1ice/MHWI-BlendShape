param(
    [string] $Output = (Join-Path $PSScriptRoot '../build/equipment')
)

$ErrorActionPreference = 'Stop'
$outputFolder = (New-Item -ItemType Directory -Path $Output -Force).FullName
Push-Location -LiteralPath $outputFolder
try {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'data/packed-equipment.txt') -Destination packed-equipment.txt
    '105 RCDATA "packed-equipment.txt"' | Set-Content equipment.rc -Encoding ascii
    & rc.exe /nologo /fo equipment.res equipment.rc
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    & cl.exe /nologo /EHsc /std:c++17 /W4 /WX /O2 /MT /LD "$PSScriptRoot/src/equipment_runtime.cpp" equipment.res bcrypt.lib d3d12.lib /link "/DEF:$PSScriptRoot/equipment.def" /OUT:MHWI-BlendShape.dll
    if ($LASTEXITCODE) { throw 'Runtime compilation failed' }
} finally {
    Pop-Location
}
Get-FileHash -LiteralPath (Join-Path $outputFolder 'MHWI-BlendShape.dll')
