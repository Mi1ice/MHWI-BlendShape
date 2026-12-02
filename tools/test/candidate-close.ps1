param([Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$dir=(New-Item -Type Directory -Path $Output -ErrorAction Stop).FullName
$tool=Join-Path $PSScriptRoot '../candidate-close.ps1'
$p=Get-Process -Id $PID
$started=$p.StartTime.ToString('o')
$processFile=Join-Path $dir 'process.json'
function Identity($image,$time){@{pid=$PID;image=$image;started=$time}|ConvertTo-Json|Set-Content $processFile}
@{exe=$p.Path}|ConvertTo-Json|Set-Content (Join-Path $dir 'session.json')
$log=Join-Path $dir 'runtime.log';[IO.File]::WriteAllText($log,'')
function Invoke-Close([string]$message){
    try{& $tool -SessionDir $dir -TimeoutMs 100}catch{
        if($message -and $_.Exception.Message.Contains($message)){return}
        throw
    }
    if($message){throw "Expected error $message"}
}
function Read-State($act){Get-Content -Raw -LiteralPath (Join-Path $dir "close-$act.json")|ConvertFrom-Json}
function Check($ok,$message){if(!$ok){throw $message}}
$finish=[Threading.EventWaitHandle]::new($false,'AutoReset',"Local\MHWI-Candidate-$PID-finish")
try{
    # The archived timestamp is offset-bearing and has seven fraction digits.
    $arch='2026-12-03T01:05:07.8719435+08:00'
    $parsed=('{ "started": "'+$arch+'" }' | ConvertFrom-Json).started
    Check (([datetimeoffset]$parsed).UtcDateTime.Ticks -eq ([datetimeoffset]::Parse($arch)).UtcDateTime.Ticks) 'archive timestamp'
    if($parsed -is [datetime]){
        Check ($arch -ne $parsed) 'old string/object false rejection not reproduced'
        'PASS archived offset timestamp reproduced the old string/object rejection'
    }
    Identity $p.Path $p.StartTime.AddTicks(-1).ToString('o'); Invoke-Close 'PID, image or creation time differs'
    Identity ($p.Path+'.wrong') $started; Invoke-Close 'PID, image or creation time differs'
    Check (!($finish.WaitOne(0)) -and !(Test-Path (Join-Path $dir 'close-finish.json'))) 'rejected identity signalled'
    Identity $p.Path $started;Invoke-Close 'finish receipt pending'
    Check ($finish.WaitOne(0) -and (Read-State finish).delivery -eq 'sent' -and !(Read-State finish).handled) 'missing sent state'
    Invoke-Close 'finish receipt pending';Check (!$finish.WaitOne(0)) 'duplicate finish'
    $response="candidate startup_status equipment_ready=1 sources=0 control_ready=1 runtime_ready=0 first_failed=lineage_hook`ncandidate status gen=0 sessions=0 finishing=1 observed_resources_complete=1`n"
    [IO.File]::AppendAllText($log,$response)
    try{& $tool -SessionDir $dir -TimeoutMs 100}catch{if(!(Test-Path (Join-Path $dir 'close-status.json'))){throw}}
    Check ((Read-State finish).handled -and (Read-State status).delivery -eq 'not_sent') 'late finish or unavailable status'
    $status=[Threading.EventWaitHandle]::new($false,'AutoReset',"Local\MHWI-Candidate-$PID-status")
    try{
        Invoke-Close 'status receipt pending'
        Check ($status.WaitOne(0) -and !(Read-State status).handled) 'missing status event'
        [IO.File]::AppendAllText($log,$response);Invoke-Close 'status receipt pending'
        Check (!$status.WaitOne(0)) 'periodic output treated as request'
        [IO.File]::AppendAllText($log,"candidate status requested`n"+$response)
        Invoke-Close '';Invoke-Close ''
        Check ((Read-State status).handled -and !$status.WaitOne(0) -and !$finish.WaitOne(0)) 'duplicate close'
        # Simulate interruption after durable intent and before delivery can be known.
        $r=Read-State finish;$r.delivery='unknown';$r.handled=$false;$r.offset=(Get-Item $log).Length
        $r|ConvertTo-Json|Set-Content (Join-Path $dir 'close-finish.json')
        Invoke-Close 'finish receipt pending';Check (!$finish.WaitOne(0)) 'ambiguous delivery repeated'
    }finally{$status.Dispose()}
}finally{$finish.Dispose();$p.Dispose()}
'PASS PID/image/start ticks, real events, not_sent/sent/unknown, late finish, status marker, idempotent close'
