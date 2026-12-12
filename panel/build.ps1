param(
    [Parameter(Mandatory)] [string] $Dependencies,
    [string] $Output = "$PSScriptRoot/../build/panel"
)
$ErrorActionPreference = 'Stop'
$deps = (Resolve-Path -LiteralPath $Dependencies).Path
$imgui = Join-Path $deps 'imgui-v1.93.0'
$hooks = Join-Path $deps 'safetyhook-local-v0.7.0'
$out = (New-Item -Force -ItemType Directory -Path $Output).FullName
$repo = (Resolve-Path "$PSScriptRoot/..").Path

function Invoke-Compiler([string[]] $Arguments) {
    & cl.exe @Arguments
    if ($LASTEXITCODE) { throw "cl.exe exited with $LASTEXITCODE" }
}

Push-Location -LiteralPath $out
try {
    $flags = @('/nologo','/utf-8','/MT','/O2','/EHsc','/std:c++latest','/DUNICODE','/D_UNICODE',
               '/DZYDIS_STATIC_BUILD','/DZYCORE_STATIC_BUILD',"/I$imgui","/I$hooks")
    Invoke-Compiler (@('/nologo','/TC','/MT','/O2','/DZYDIS_STATIC_BUILD','/DZYCORE_STATIC_BUILD',
                       "/I$hooks",'/c',"$hooks/Zydis.c"))
    $vendor = @("$hooks/safetyhook.cpp","$imgui/imgui.cpp","$imgui/imgui_draw.cpp","$imgui/imgui_tables.cpp",
                "$imgui/imgui_widgets.cpp","$imgui/backends/imgui_impl_dx12.cpp","$imgui/backends/imgui_impl_win32.cpp")
    Invoke-Compiler ($flags + @('/MP','/c') + $vendor)
    $objects = @('Zydis.obj') + @($vendor | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension($_) + '.obj' })
    Invoke-Compiler ($flags + @('/W4','/WX','/LD',"$PSScriptRoot/overlay.cpp") + $objects +
        @('/link','/OUT:MHWI-BlendShape-Panel.dll','/Brepro','user32.lib','gdi32.lib','imm32.lib','d3d12.lib',
          'dxgi.lib','dxguid.lib','dinput8.lib','d3dcompiler.lib','ole32.lib','dwmapi.lib','bcrypt.lib'))
    Copy-Item -LiteralPath "$imgui/LICENSE.txt" -Destination "$out/LICENSE.ImGui.txt" -Force
    Copy-Item -LiteralPath "$hooks/LICENSE.SafetyHook","$hooks/LICENSE.Zydis" -Destination $out -Force
    Invoke-Compiler @('/nologo','/utf-8','/std:c++latest','/Zc:char8_t-','/EHsc','/MT','/W4','/WX','/DNOMINMAX',"/I$imgui",
                      "$PSScriptRoot/test/preview.cpp",'imgui.obj','imgui_draw.obj','imgui_tables.obj','imgui_widgets.obj',
                      '/Fopreview-test.obj','/Fepreview-test.exe','/link','bcrypt.lib','user32.lib')
    & "$out/preview-test.exe" "$repo/runtime/data/packed-equipment.txt" "$out/test-$([guid]::NewGuid())"
    if ($LASTEXITCODE) { throw "Panel preview regression exited with $LASTEXITCODE" }
} finally { Pop-Location }
