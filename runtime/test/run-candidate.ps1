param([Parameter(Mandatory)][string]$Chunk,[Parameter(Mandatory)][string]$Build,
      [Parameter(Mandatory)][string]$Output,[string]$PrivateManifest,[string]$Python='python3.12',
      [string]$Dependency=(Join-Path $PSScriptRoot '../../../MHWI-VisualControllerExtended/third_party/safetyhook'))
$ErrorActionPreference='Stop'
$buildDir=(Resolve-Path $Build).Path
$out=(New-Item -ItemType Directory -Force $Output).FullName
$dep=(Resolve-Path $Dependency).Path
Push-Location $out
try {
    & $Python "$PSScriptRoot/install_v3_fixtures.py" $Chunk "$out/fixtures"
    if($LASTEXITCODE){throw 'stock fixture staging'}
    & cl.exe /nologo /std:c++latest /utf-8 /EHsc /MT /O2 /fp:precise /DNOMINMAX /Zc:char8_t- "/I$dep" "/I$PSScriptRoot/../src" "/I$env:ProgramFiles/RenderDoc" "$PSScriptRoot/candidate_draws.cpp" "$buildDir/safetyhook.obj" "$buildDir/Zydis.obj" bcrypt.lib dxgi.lib d3d12.lib d3dcompiler.lib /Fe:candidate_draws.exe
    if($LASTEXITCODE){throw 'candidate host compilation'}
    function Check($name,$root,$files){
        if(!$files.Count){throw "Missing $name fixtures"}
        & ./candidate_draws.exe $root @files *> "$out/$name.log"
        $code=$LASTEXITCODE;Get-Content "$out/$name.log";if($code){throw "$name failed ($code)"}
    }
    $fixtures="$out/fixtures"
    Check chainmail "$fixtures/chainmail" @(Get-ChildItem "$fixtures/chainmail" -Recurse -Filter '*.mhwishape'|Select-Object -ExpandProperty FullName)
    $previous=$env:MHWI_WARP_MISSING
    try {$env:MHWI_WARP_MISSING='1';Check missing "$fixtures/chainmail" @(Get-ChildItem "$fixtures/chainmail" -Recurse -Filter '*.mhwishape'|Select-Object -ExpandProperty FullName)}
    finally {$env:MHWI_WARP_MISSING=$previous}
    $previous=$env:MHWI_WARP_REENTRY
    try {$env:MHWI_WARP_REENTRY='1';Check reentry "$fixtures/chainmail" @(Get-ChildItem "$fixtures/chainmail" -Recurse -Filter '*.mhwishape'|Select-Object -ExpandProperty FullName)}
    finally {$env:MHWI_WARP_REENTRY=$previous}
    Check head "$fixtures/ten" @(Get-ChildItem "$fixtures/ten" -Recurse -Filter 'm-helm.mhwishape'|Select-Object -ExpandProperty FullName)
    foreach($sex in 'm','f'){Check "five-$sex" "$fixtures/ten" @(Get-ChildItem "$fixtures/ten" -Recurse -Filter "$sex-*.mhwishape"|Select-Object -ExpandProperty FullName)}
    Check six "$fixtures/new" @(Get-ChildItem "$fixtures/new" -Recurse -Filter '*.mhwishape'|Where-Object Name -ne 'f_wst-2.mhwishape'|Select-Object -ExpandProperty FullName)
    Check waist2 "$fixtures/new" @(Get-ChildItem "$fixtures/new" -Recurse -Filter 'f_wst-2.mhwishape'|Select-Object -ExpandProperty FullName)
    if($PrivateManifest){
        & $Python -X utf8 "$PSScriptRoot/stage_candidate_author.py" $PrivateManifest "$fixtures/author004"
        if($LASTEXITCODE){throw 'private fixture integrity'}
        Check author004 "$fixtures/author004" @(Get-ChildItem "$fixtures/author004" -Recurse -Filter '*.active-key'|ForEach-Object {[IO.Path]::ChangeExtension($_.FullName,'mhwishape')})
    }
} finally {Pop-Location}
