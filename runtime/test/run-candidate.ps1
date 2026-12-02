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
    & cl.exe /nologo /std:c++latest /utf-8 /EHsc /MT /O2 /DNOMINMAX /Zc:char8_t- "/I$dep" "/I$PSScriptRoot/../src" "/I$env:ProgramFiles/RenderDoc" "$PSScriptRoot/candidate_control.cpp" "$buildDir/safetyhook.obj" "$buildDir/Zydis.obj" bcrypt.lib dxgi.lib d3d12.lib /Fe:candidate_control.exe
    if($LASTEXITCODE){throw 'validation control host compilation'}
    & "$PSScriptRoot/candidate_startup.ps1" -HostExe "$out/candidate_control.exe" -Output $out
    $shell=(Get-Process -Id $PID).Path
    & $shell -NoProfile -File "$PSScriptRoot/candidate_dll_preflight.ps1" -Dll "$buildDir/MHWI-BlendShape.dll" -Log "$out/dll-startup.log"
    if($LASTEXITCODE){throw 'delivered DLL startup'}
    $log="$out/control.log"
    $process=Start-Process "$out/candidate_control.exe" -ArgumentList ('"'+$log+'"') -PassThru -WindowStyle Hidden
    $limit=[DateTime]::UtcNow.AddSeconds(10)
    do {
        try {$ev=[Threading.EventWaitHandle]::OpenExisting("Local\MHWI-Candidate-$($process.Id)-status");$ev.Dispose();break}
        catch {if([DateTime]::UtcNow -gt $limit){throw 'status event unavailable'};Start-Sleep -Milliseconds 25}
    } while($true)
    foreach($cmd in 'status','capture','finish'){
        & "$PSScriptRoot/../../tools/candidate-control.ps1" -ProcessId $process.Id -Command $cmd
        $pattern=@{status='candidate status gen=';capture='capture requested=0';finish='finishing=1 observed_resources_complete=1'}[$cmd]
        while(!(Select-String -Quiet -LiteralPath $log -Pattern $pattern)){
            if([DateTime]::UtcNow -gt $limit){throw "missing $cmd receipt"};Start-Sleep -Milliseconds 25
        }
    }
    if(!$process.WaitForExit(5000) -or $process.ExitCode -ne 0){throw 'control host did not finish'}
    $stub=(New-Item -ItemType Directory -Force "$out/capture-stub").FullName
    & cl.exe /nologo /std:c++17 /utf-8 /EHsc /MT /LD "/I$env:ProgramFiles/RenderDoc" "$PSScriptRoot/renderdoc_stub.cpp" "/Fe:$stub/renderdoc.dll"
    if($LASTEXITCODE){throw 'RenderDoc test stub compilation'}
    & "$PSScriptRoot/candidate_capture.ps1" -HostExe "$out/candidate_control.exe" -Stub "$stub/renderdoc.dll" -Output $out
    function Check($name,$root,$files){
        if(!$files.Count){throw "Missing $name fixtures"}
        & ./candidate_draws.exe $root @files *> "$out/$name.log"
        $code=$LASTEXITCODE;Get-Content "$out/$name.log";if($code){throw "$name failed ($code)"}
    }
    $fixtures="$out/fixtures"
    & $Python "$PSScriptRoot/candidate_reload.py" "$out/candidate_draws.exe" "$fixtures/chainmail" $out
    if($LASTEXITCODE){throw 'candidate public reload'}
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
