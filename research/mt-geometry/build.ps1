$ErrorActionPreference = 'Stop'
$out = (New-Item -Force -ItemType Directory -Path "$PSScriptRoot/../../build/mt-geometry").FullName
Push-Location $out
try {
    $index = (Resolve-Path "$PSScriptRoot/../../runtime/data/packed-equipment.txt").Path.Replace('\','/')
    "105 RCDATA `"$index`"" | Set-Content index.rc -Encoding ascii
    & rc.exe /nologo /fo index.res index.rc
    if ($LASTEXITCODE) { throw 'Index compilation failed' }
    foreach ($tool in 'verify','observe') {
        & cl.exe /nologo /std:c++17 /EHsc /utf-8 /O2 /W4 /WX /MT "$PSScriptRoot/$tool.cpp" index.res /link bcrypt.lib
        if ($LASTEXITCODE) { throw "$tool compilation failed" }
    }
    & ./verify.exe
    if ($LASTEXITCODE) { throw 'Offline verification failed' }
} finally {
    Pop-Location
}
