param(
    [Parameter(Mandatory)] [string] $Dependencies,
    [string] $Output = "$PSScriptRoot/../build/panel"
)
$ErrorActionPreference = 'Stop'
$deps = (Resolve-Path -LiteralPath $Dependencies).Path
$imgui = Join-Path $deps 'imgui-v1.93.0'
$hooks = Join-Path $deps 'safetyhook-local-v0.7.0'
$json = Join-Path $deps 'json-3.12.0'
if ((Get-FileHash "$json/json.hpp").Hash -ne 'AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63' -or
    (Get-FileHash "$json/LICENSE.MIT").Hash -ne '46A65CFFD1EA955132D95A8DD921640714A8D6B537D2E4E482D31145AE95B603') {
    throw 'Expected nlohmann/json v3.12.0 single header and MIT license'
}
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
    Invoke-Compiler ($flags + @('/W4','/WX',"/I$json",'/c',"$PSScriptRoot/ConfigFiles.cpp"))
    Invoke-Compiler ($flags + @('/W4','/WX','/LD',"$PSScriptRoot/overlay.cpp",'ConfigFiles.obj') + $objects +
        @('/link','/OUT:MHWI-BlendShape-Panel.dll','/Brepro','user32.lib','gdi32.lib','imm32.lib','d3d12.lib',
          'dxgi.lib','dxguid.lib','dinput8.lib','d3dcompiler.lib','ole32.lib','dwmapi.lib','bcrypt.lib'))
    Copy-Item -LiteralPath "$json/LICENSE.MIT" -Destination "$out/LICENSE.nlohmann-json.txt" -Force
    Copy-Item -LiteralPath "$imgui/LICENSE.txt" -Destination "$out/LICENSE.ImGui.txt" -Force
    Copy-Item -LiteralPath "$hooks/LICENSE.SafetyHook","$hooks/LICENSE.Zydis" -Destination $out -Force
    Invoke-Compiler @('/nologo','/utf-8','/std:c++latest','/Zc:char8_t-','/O2','/EHsc','/MT','/W4','/WX','/DNOMINMAX',"/I$imgui",
                      "$PSScriptRoot/test/preview.cpp",'ConfigFiles.obj','imgui.obj','imgui_draw.obj','imgui_tables.obj','imgui_widgets.obj',
                      '/Fopreview-test.obj','/Fepreview-test.exe','/link','bcrypt.lib','user32.lib','ole32.lib')
    & "$out/preview-test.exe" "$repo/runtime/data/packed-equipment.txt" "$out/test-$([guid]::NewGuid())"
    if ($LASTEXITCODE) { throw "Panel preview regression exited with $LASTEXITCODE" }
    Invoke-Compiler ($flags + @('/W4','/WX',"$PSScriptRoot/test/configuration.cpp",'ConfigFiles.obj',
                                '/Feconfiguration-test.exe','/link','ole32.lib'))
    & "$out/configuration-test.exe" "$out/config-$([guid]::NewGuid())"
    if ($LASTEXITCODE) { throw "Panel configuration regression exited with $LASTEXITCODE" }
    Invoke-Compiler @('/nologo','/utf-8','/std:c++latest','/O2','/EHsc','/MT','/W4','/WX','/DNOMINMAX',
                      "$PSScriptRoot/test/input_release.cpp",'/Feinput-release-test.exe','/link','user32.lib')
    & "$out/input-release-test.exe"
    if ($LASTEXITCODE) { throw "Panel input regression exited with $LASTEXITCODE" }
} finally { Pop-Location }
