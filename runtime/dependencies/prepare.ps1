param([Parameter(Mandatory)][string]$Dependency,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$dep=(Resolve-Path -LiteralPath $Dependency).Path
$out=[IO.Path]::GetFullPath($Output)
if($out.TrimEnd('\') -ieq $dep -or $out.StartsWith($dep+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be outside shared dependency'}
# Only create a private subdirectory inside a build output. Never patch an
# existing source tree or follow a junction into another project's dependency.
$lock=Get-Content "$PSScriptRoot/../src/candidate/dependency-lock.json" -Raw|ConvertFrom-Json
$patch=Join-Path $PSScriptRoot $lock.candidate_patch.file
if((Get-FileHash -LiteralPath $patch).Hash -ne $lock.candidate_patch.sha256){throw 'Dependency patch digest'}
foreach($entry in $lock.files){
    if((Get-FileHash -LiteralPath (Join-Path $dep $entry.name)).Hash -ne $entry.sha256){throw "Upstream dependency mismatch $($entry.name)"}
}
$private=Join-Path $out 'candidate-dependency'
if(Test-Path -LiteralPath $private){
    if((Get-Item -LiteralPath $private).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Private dependency is a reparse point'}
}else{
    $staging=Join-Path $out ("dep-"+[guid]::NewGuid().ToString('N'))
    $null=New-Item -Type Directory -Path $staging
    foreach($entry in $lock.files){[IO.File]::Copy((Join-Path $dep $entry.name),(Join-Path $staging $entry.name),$false)}
    $ceiling=$env:GIT_CEILING_DIRECTORIES
    Push-Location -LiteralPath $staging
    try{
        $env:GIT_CEILING_DIRECTORIES=$out
        $source=Join-Path $staging $lock.candidate_patch.source
        [IO.File]::WriteAllText($source,([IO.File]::ReadAllText($source)).Replace("`r`n","`n"),[Text.UTF8Encoding]::new($false))
        & git -c core.autocrlf=false apply --no-index --whitespace=nowarn $patch
        if($LASTEXITCODE){throw 'Cannot apply fixed diagnostic diff'}
        if((Get-FileHash -LiteralPath $source).Hash -ne $lock.candidate_patch.result_sha256){throw 'Patched source differs'}
    }finally{$env:GIT_CEILING_DIRECTORIES=$ceiling;Pop-Location}
    [IO.Directory]::Move($staging,$private)
}
foreach($entry in $lock.files){
    $expected=if($entry.name -eq $lock.candidate_patch.source){$lock.candidate_patch.result_sha256}else{$entry.sha256}
    if((Get-FileHash -LiteralPath (Join-Path $private $entry.name)).Hash -ne $expected){throw "Private dependency mismatch $($entry.name)"}
}
$private
