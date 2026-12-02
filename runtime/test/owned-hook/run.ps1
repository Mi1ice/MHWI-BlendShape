param([Parameter(Mandatory)][string]$Build,[Parameter(Mandatory)][string]$Output,
    [string]$Upstream=(Join-Path $PSScriptRoot '../../../../MHWI-VisualControllerExtended/third_party/safetyhook'))
$ErrorActionPreference='Stop'
$b=(Resolve-Path $Build).Path
$up=(Resolve-Path $Upstream).Path
$dep="$b/candidate-dependency"
$src=(Resolve-Path "$PSScriptRoot/../../src").Path
$lock=Get-Content "$src/candidate/dependency-lock.json" -Raw|ConvertFrom-Json
foreach($file in $lock.files){
    if((Get-FileHash "$up/$($file.name)").Hash -ne $file.sha256){throw 'Upstream identity'}
    $want=if($file.name -eq 'safetyhook.cpp'){$lock.candidate_patch.result_sha256}else{$file.sha256}
    if((Get-FileHash "$dep/$($file.name)").Hash -ne $want){throw 'Private dependency identity'}
}
function Run($exe,[string[]]$arguments){
    & $exe @arguments
    if($LASTEXITCODE){throw "$exe failed ($LASTEXITCODE)"}
}
$out=(New-Item -ItemType Directory -Force $Output).FullName
$flags=@('/nologo','/O2','/MT','/std:c++latest','/EHsc','/utf-8','/Zc:char8_t-','/DZYDIS_STATIC_BUILD','/DZYCORE_STATIC_BUILD',"/I$dep","/I$src","/I$env:ProgramFiles/RenderDoc")
$lib=@("$b/Zydis.obj",'bcrypt.lib','d3d12.lib')
Push-Location $out
try{
    Run cl.exe ($flags+@('/c',"$up/safetyhook.cpp",'/Fooriginal.obj'))
    $source=[IO.File]::ReadAllText("$dep/safetyhook.cpp")
    $anchor='std::expected<void, InlineHook::Error> InlineHook::e9_hook(const std::shared_ptr<Allocator>& allocator) {'
    if(([regex]::Matches($source,[regex]::Escape($anchor))).Count -ne 1){throw 'E9 fixture anchor'}
    [IO.File]::WriteAllText("$out/forced.cpp",$source.Replace($anchor,"$anchor`n    return std::unexpected{Error::bad_allocation(Allocator::Error::BAD_VIRTUAL_ALLOC)}; // fixture only"))
    Run cl.exe ($flags+@('/c','forced.cpp','/Foforced.obj'))
    Run cl.exe ($flags+@('/c','/DNOMINMAX','/DMHWI_RENDER_CANDIDATE',"$PSScriptRoot/host.cpp","$PSScriptRoot/owned_function.cpp"))
    foreach($mode in 'original','diagnostic','forced'){
        $obj=@{original='original.obj';diagnostic="$b/safetyhook.obj";forced='forced.obj'}[$mode]
        Run cl.exe (@('/nologo','/MT','host.obj','owned_function.obj',$obj)+$lib+@("/Fe:$mode.exe"))
        $state=if($mode -eq 'forced'){'forced'}else{'normal'}
        Run "./$mode.exe" @($state,"$mode.log")
        $log=Get-Content "$mode.log" -Raw
        if($log -match 'runtime_ready=1' -or $log -notmatch 'fixture_after_remove .*runtime_ready=0'){throw 'Runtime gate'}
        if($mode -eq 'original'){continue}
        $kind=if($mode -eq 'forced'){'FF'}else{'E9'}
        if($log -notmatch "hook prepared target=\w+ mode=$kind trampoline=(?!0+ )\w+ saved_bytes=\d+"){throw 'Preparation receipt'}
        if($mode -eq 'forced' -and $log -notmatch '(?s)attempt=E9 target=(\w+) inline=0 allocator=0.*attempt=FF target=\1 result=ok.*fixture_after_create.*fixture enabling'){throw 'FF control'}
    }
    foreach($forced in $false,$true){
        $opts=if($forced){@('/DINJECT_FIRST_ALLOCATION_ERROR','forced.obj')}else{@("$b/safetyhook.obj")}
        Run cl.exe ($flags+$opts+@("$PSScriptRoot/two_errors.cpp","$b/Zydis.obj",'/Fetwo_errors.exe'))
        Run ./two_errors.exe @()
    }
    Run cl.exe ($flags+@('/DCANDIDATE_VM_RECEIPTS',"$PSScriptRoot/../reservation_witness.cpp","$b/safetyhook.obj","$b/Zydis.obj",'onecore.lib','/Fewitness.exe'))
    Run ./witness.exe @()
}finally{Pop-Location}
