param([Parameter(Mandatory)][string]$SessionDir,[ValidateRange(100,30000)][int]$TimeoutMs=4000)
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $SessionDir).Path
$log=Join-Path $root 'runtime.log'
function Read-Json($f){Get-Content -LiteralPath $f -Raw | ConvertFrom-Json}
function UtcTicks($stamp){
    if($stamp -is [datetimeoffset]){return $stamp.UtcDateTime.Ticks}
    if($stamp -is [datetime] -and $stamp.Kind -ne [DateTimeKind]::Unspecified){return $stamp.ToUniversalTime().Ticks}
    if($stamp -isnot [string] -or $stamp -notmatch '(?:Z|[+-]\d\d:\d\d)$'){throw 'Missing timestamp offset'}
    ([datetimeoffset]::Parse($stamp,[cultureinfo]::InvariantCulture)).UtcDateTime.Ticks
}
$info=Read-Json (Join-Path $root 'process.json')
$image=[IO.Path]::GetFullPath((Read-Json (Join-Path $root 'session.json')).exe)
$ticks=UtcTicks $info.started
function Check-Identity{
    $p=Get-Process -Id $info.pid -ErrorAction Stop
    try{
        if($p.HasExited -or $image -ine $info.image -or $image -ine $p.Path -or $ticks -ne $p.StartTime.ToUniversalTime().Ticks){
            throw 'PID, image or creation time differs'
        }
    }finally{$p.Dispose()}
}
function Store($path,$record){
    $tmp=$path+'.new'
    $bytes=[Text.Encoding]::UTF8.GetBytes(($record | ConvertTo-Json -Depth 5))
    $f=[IO.File]::Open($tmp,'Create','Write','None')
    try{$f.Write($bytes,0,$bytes.Length);$f.Flush($true)}finally{$f.Dispose()}
    if([IO.File]::Exists($path)){[IO.File]::Replace($tmp,$path,[Management.Automation.Language.NullString]::Value)}else{[IO.File]::Move($tmp,$path)}
}
function Request($action){
    Check-Identity
    $path=Join-Path $root "close-$action.json"
    if(Test-Path -LiteralPath $path){
        $r=Read-Json $path
        if($r.pid -ne $info.pid -or [long]$r.utc_ticks -ne $ticks -or $r.image -ine $image -or $r.action -ne $action){throw 'Receipt identity mismatch'}
        if($r.handled){return $true}
    }else{
        $r=[pscustomobject]@{pid=$info.pid;image=$image;utc_ticks="$ticks";action=$action;delivery='not_sent';handled=$false;
            offset=0;lines=@();error=$null}
    }
    if($r.delivery -eq 'not_sent'){
        # Opening the event cannot deliver it. Persist the uncertainty BEFORE Set:
        # if this process is interrupted around Set, a later invocation only observes.
        try{$ev=[Threading.EventWaitHandle]::OpenExisting("Local\MHWI-Candidate-$($info.pid)-$action")}
        catch{$r.error=$_.Exception.GetBaseException().Message;Store $path $r;throw}
        try{
            Check-Identity
            $r.offset=(Get-Item -LiteralPath $log).Length
            $r.delivery='unknown';$r.error=$null;Store $path $r
            if($ev.Set()){$r.delivery='sent'}else{$r.delivery='not_sent';$r.error='Set returned false'}
            Store $path $r
        }finally{$ev.Dispose()}
    }
    if($r.delivery -notin 'sent','unknown'){throw "Not sent: $action"}
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do{
        $f=[IO.File]::Open($log,'Open','Read','ReadWrite')
        try{
            if($f.Length -lt $r.offset){throw 'Log truncated after request'}
            $null=$f.Seek($r.offset,'Begin')
            $text=[IO.StreamReader]::new($f).ReadToEnd()
        }finally{$f.Dispose()}
        # Do not acknowledge a partially written line.
        $lines=@($text -split '\r?\n' | Select-Object -SkipLast 1)
        if($action -eq 'status'){
            $i=[array]::IndexOf($lines,'candidate status requested')
            if($i -lt 0){$lines=@()}else{$lines=@($lines | Select-Object -Skip $i)}
        }
        $reply=@($lines | Where-Object {$_ -match '^candidate (status requested$|startup_status |session=|status gen=)'})
        if(($reply -match '^candidate startup_status ') -and ($reply -match '^candidate status gen=.* finishing=1(?: |$)')){
            $r.lines=$reply;$r.handled=$true;Store $path $r;return $true
        }
        if($timer.ElapsedMilliseconds -ge $TimeoutMs){break}
        Start-Sleep -Milliseconds 25
    }while($true)
    $r.lines=$reply;Store $path $r
    return $false
}
Check-Identity
$guard=[IO.File]::Open((Join-Path $root 'close.lock'),'OpenOrCreate','ReadWrite','None')
try{
    foreach($action in 'finish','status'){
        if(!(Request $action)){throw "$action receipt pending; resume with the same session directory"}
    }
}finally{$guard.Dispose()}
