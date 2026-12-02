param([string]$Output=(Join-Path $PSScriptRoot '../build/render-candidate'),
      [string]$Dependency=(Join-Path $PSScriptRoot '../../MHWI-VisualControllerExtended/third_party/safetyhook'),
      [string]$RenderDocInclude="$env:ProgramFiles/RenderDoc")
$ErrorActionPreference='Stop'
$src=(Resolve-Path "$PSScriptRoot/src").Path
if ((Get-FileHash "$RenderDocInclude/renderdoc_app.h").Hash -ne 'B7005E7DC34C3635046868BBD76D81B9B055AEDE0F56DAA0BD39FEDEE0639FFB') {throw 'Candidate validation requires the recorded RenderDoc application header'}
$out=[IO.Path]::GetFullPath($Output)
if ($out -eq [IO.Path]::GetFullPath("$PSScriptRoot/../build/equipment")) {throw 'Choose a separate candidate directory'}
$null=New-Item -ItemType Directory -Force $out
$dep=& "$PSScriptRoot/dependencies/prepare.ps1" -Dependency $Dependency -Output $out
Push-Location $out
try {
    # MSVC includes the TU path in anonymous namespace names; map both trees.
    $repro=@('/experimental:deterministic',"/pathmap:$out=build","/pathmap:$PSScriptRoot=runtime")
    Copy-Item "$PSScriptRoot/data/packed-equipment.txt" .
    '105 RCDATA "packed-equipment.txt"' | Set-Content candidate.rc -Encoding ascii
    & rc.exe /nologo /fo equipment.res candidate.rc
    if($LASTEXITCODE){throw 'resource compiler'}
    & cl.exe @repro /nologo /c /O2 /MT /TC /utf-8 /DZYCORE_STATIC_BUILD /DZYDIS_STATIC_BUILD /Icandidate-dependency candidate-dependency/Zydis.c /FoZydis.obj
    if($LASTEXITCODE){throw 'Zydis'}
    $flags=$repro+@('/nologo','/std:c++latest','/utf-8','/EHsc','/MT','/O2','/fp:precise','/DZYDIS_STATIC_BUILD','/DZYCORE_STATIC_BUILD','/Zc:char8_t-','/Icandidate-dependency',"/I$src","/I$RenderDocInclude")
    & cl.exe @flags /c candidate-dependency/safetyhook.cpp /Fosafetyhook.obj
    if($LASTEXITCODE){throw 'SafetyHook'}
    & cl.exe @flags /DNOMINMAX /DMHWI_RENDER_CANDIDATE /LD "$src/equipment_runtime.cpp" equipment.res safetyhook.obj Zydis.obj bcrypt.lib d3d12.lib /link /Brepro "/DEF:$PSScriptRoot/equipment.def" /OUT:MHWI-BlendShape.dll
    if($LASTEXITCODE){throw 'candidate runtime'}
    Copy-Item -LiteralPath "$dep/LICENSE.SafetyHook","$dep/LICENSE.Zydis" -Destination . -Force
    Get-FileHash MHWI-BlendShape.dll
} finally {Pop-Location}
