param(
    [Parameter(Mandatory)] [string] $Chunk,
    [Parameter(Mandatory)] [string] $Runtime,
    [Parameter(Mandatory)] [string] $Output,
    [string] $Python = 'python',
    [switch] $Hardware,
    [string] $ShaderFixtures
)
$ErrorActionPreference = 'Stop'
$stock = (Resolve-Path -LiteralPath $Chunk).Path
$runtimeDir = (Resolve-Path -LiteralPath $Runtime).Path
if ($ShaderFixtures) { $ShaderFixtures = (Resolve-Path -LiteralPath $ShaderFixtures).Path }
$pythonExe = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
$mod = (Resolve-Path "$PSScriptRoot/../..").Path
$fixtures = "$PSScriptRoot/fixtures"
$packed = "$mod/runtime/data/packed-equipment.txt"
$chainModel = "$stock/pl/f_equip/pl014_0000/body/mod/f_body014_0000.mod3"
$out = (New-Item -ItemType Directory -Force -Path (Join-Path $Output ("run-" + [Guid]::NewGuid().ToString('N')))).FullName
$chain = "$out/chainmail/pl/f_equip/pl014_0000/body/mod/f_body014_0000.mhwishape"
function Invoke-Checked([string] $Program, [string[]] $Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE) { throw "$Program exited with $LASTEXITCODE ($Arguments)" }
}

Write-Output "Offline evidence: $out"
Push-Location -LiteralPath $out
try {
    Invoke-Checked $pythonExe @("$PSScriptRoot/install_v4_fixtures.py", $stock, $out)

    $flags = @('/nologo','/std:c++17','/EHsc','/W4','/WX','/utf-8','/O2','/MT')
    foreach ($test in 'shape_file','character_selection','equipment_abi','mesh_upload','equipment_api','chainmail_keys','equipment_shape_file','equipment_draws','cbmodel_draws','draw_allocation','hook_readiness','author_capacity') {
        $libs = @('bcrypt.lib')
        if ($test -eq 'mesh_upload') { $libs += 'd3d12.lib' }
        if ($test -in 'equipment_draws','cbmodel_draws','draw_allocation','hook_readiness') { $libs += 'd3d12.lib','dxgi.lib','d3dcompiler.lib' }
        Invoke-Checked cl.exe ($flags + @("$PSScriptRoot/$test.cpp","/Fe:$test.exe",'/link') + $libs)
    }
    Invoke-Checked cl.exe ($flags + @("$mod/tools/index_packed_equipment.cpp",'/Fe:index_packed_equipment.exe','/link','bcrypt.lib'))
    Invoke-Checked cl.exe ($flags + @("$mod/tools/check_equipment_shapes.cpp","$runtimeDir/equipment.res",'/Fe:check_equipment_shapes.exe','/link','bcrypt.lib'))
    Invoke-Checked cl.exe ($flags + @("$PSScriptRoot/equipment_pairing_host.cpp","$runtimeDir/equipment.res",'/Fe:equipment_pairing_host.exe','/link','bcrypt.lib'))
    Invoke-Checked $pythonExe @('-X','utf8',"$PSScriptRoot/equipment_pairing.py","$out/pairing","$out/check_equipment_shapes.exe",
        $packed,"$out/equipment_pairing_host.exe",$stock)
    Invoke-Checked cl.exe ($flags + @('/LD',"$mod/examples/equipment_client.cpp",'/Fe:equipment_client.dll'))
    Invoke-Checked cl.exe ($flags + @('/LD','/DMHWI_SECOND_CLIENT',"$mod/examples/equipment_client.cpp",'/Fe:equipment_reader.dll'))

    Invoke-Checked cl.exe ($flags + @("$PSScriptRoot/installed_files.cpp","$runtimeDir/equipment.res",'/Fe:installed_files.exe','/link','d3d12.lib','bcrypt.lib'))
    $plugins = (New-Item -ItemType Directory "$out/nativePC/plugins").FullName
    Copy-Item "$runtimeDir/MHWI-BlendShape.dll" $plugins
    $legacy = (New-Item -ItemType Directory "$plugins/MHWI-BlendShape").FullName
    $armFolder = 'pl/f_equip/pl014_0000/arm/mod'
    $arm = "$out/api-fixtures/$armFolder/f_arm014_0000.mhwishape"
    $installed = (New-Item -ItemType Directory "$out/nativePC/$armFolder").FullName
    Invoke-Checked ./installed_files.exe @('unconfigured')
    Copy-Item $arm $installed
    Invoke-Checked ./installed_files.exe @('loaded')
    Move-Item -LiteralPath "$installed/f_arm014_0000.mhwishape" -Destination $legacy
    Invoke-Checked ./installed_files.exe @('unconfigured')
    Copy-Item "$legacy/f_arm014_0000.mhwishape" $installed
    Set-Content "$legacy/broken.mhwishape" 'broken'
    Invoke-Checked ./installed_files.exe @('loaded')
    Invoke-Checked ./equipment_abi.exe @("$runtimeDir/MHWI-BlendShape.dll")
    # Include a valid first record and a truncated model header in a real resource module.
    $sample = @(Get-Content -LiteralPath $packed -TotalCount 2)
    $sample[0] = $sample[0] -replace ' [0-9]+$', ' 1'
    Set-Content -LiteralPath partial-index.txt -Encoding ascii -Value ($sample + 'truncated-header')
    Set-Content -LiteralPath partial-index.rc -Encoding ascii -Value '105 RCDATA "partial-index.txt"'
    Invoke-Checked rc.exe @('/nologo','/fo','partial-index.res','partial-index.rc')
    Invoke-Checked link.exe @('/nologo','/dll','/noentry','/machine:x64','/out:partial-index.dll','partial-index.res')
    Invoke-Checked ./author_capacity.exe @('--unusable-index',"$out/partial-index.dll")
    foreach ($logMode in 'off','on') {
        Invoke-Checked ./author_capacity.exe @($packed,"$out/ten/pl/f_equip/pl001_0000/body/mod/f_body001_0000.mhwishape","$out/capacity-$logMode",$stock,$logMode)
    }
    Invoke-Checked ./character_selection.exe
    Invoke-Checked ./shape_file.exe
    foreach ($folder in 'new','ten') {
        $shapes = @(Get-ChildItem -LiteralPath "$out/$folder" -Recurse -Filter '*.mhwishape' | Sort-Object Name | ForEach-Object FullName)
        Invoke-Checked ./equipment_shape_file.exe (@("$out/$folder") + $shapes)
    }
    Invoke-Checked ./equipment_shape_file.exe @("$out/chainmail",$chain)
    Invoke-Checked $pythonExe @('-X','utf8',"$mod/tools/test/check_equipment_shapes.py","$out/check_equipment_shapes.exe","$out/new")
    & "$PSScriptRoot/equipment_submeshes.ps1" -Chunk $stock -Exports "$out/new" -Output "$out/state"
    Invoke-Checked cl.exe ($flags + @("$PSScriptRoot/replacement_v3_client.cpp","$out/state/equipment-host.lib",'/Fe:state/replacement_v3_client.exe'))
    Invoke-Checked $pythonExe @('-X','utf8',"$PSScriptRoot/replacement_v3.py","$out/state","$out/check_equipment_shapes.exe",
        "$out/equipment_shape_file.exe","$out/state/replacement_v3_client.exe","$out/equipment_draws.exe")
    Invoke-Checked ./chainmail_keys.exe @($chain,$packed,$fixtures)
    Invoke-Checked ./equipment_api.exe @("$out/api-fixtures",$packed,"$stock/pl/f_equip/pl024_0000/body/mod/f_body024_0000.mod3")
    Invoke-Checked ./mesh_upload.exe @($chainModel)
    foreach ($route in 'direct','copied') {
        Invoke-Checked ./cbmodel_draws.exe @($route,'warp')
        if ($Hardware) { Invoke-Checked ./cbmodel_draws.exe @($route,'hardware') }
    }
    Invoke-Checked ./equipment_draws.exe @("$out/new","$out/ten")
    if ($Hardware) { Invoke-Checked ./equipment_draws.exe @("$out/new","$out/ten",'--hardware') }
    Invoke-Checked ./equipment_draws.exe @('--body',"$out/chainmail",$chain)
    foreach ($mode in 'success','copy','bind','draw','publication','late','prerequisite') {
        Invoke-Checked ./hook_readiness.exe @($mode,"$out/chainmail",$chain)
    }
    foreach ($mode in 'write-first','disable-first') {
        Invoke-Checked ./hook_readiness.exe @($mode,"$out/new","$out/new/pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mhwishape")
    }
    Invoke-Checked ./draw_allocation.exe @("$out/chainmail",$chain,"$out/new","$out/new/pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mhwishape")
    if ($ShaderFixtures) {
        Invoke-Checked cl.exe ($flags + @("$PSScriptRoot/equipment_pipeline.cpp",'/Fe:equipment_pipeline.exe','/link','bcrypt.lib','d3dcompiler.lib'))
        Invoke-Checked ./equipment_pipeline.exe @($ShaderFixtures)
        Invoke-Checked ./equipment_draws.exe @('--shader-draws',$ShaderFixtures,"$out/new",
            "$out/new/pl/m_equip/pl001_0000/arm/mod/m_arm001_0000-lod0-0.f32")
    } else { Write-Output 'SKIP captured VS classifier and tagged draw tests (supply -ShaderFixtures)' }
    Write-Output "PASS offline regression: hardware=$($Hardware.IsPresent) evidence=$out"
} finally { Pop-Location }
