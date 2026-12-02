param([Parameter(Mandatory)][string]$HostExe,[Parameter(Mandatory)][string]$Stub,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$failures=@()
foreach($case in 'both','delayed','overlap','timeout-one','timeout-zero'){
    $dir=(New-Item -ItemType Directory (Join-Path $Output ("capture-$case-"+[Guid]::NewGuid().ToString('N')))).FullName
    $log=Join-Path $dir 'control.log'
    $process=Start-Process -FilePath $HostExe -ArgumentList ('"'+$log+'" "'+$Stub+'"') -WorkingDirectory $dir -WindowStyle Hidden -PassThru
    function Send-Event($cmd){
        $limit=[DateTime]::UtcNow.AddSeconds(5)
        do{
            try{$event=[Threading.EventWaitHandle]::OpenExisting("Local\MHWI-Candidate-$($process.Id)-$cmd");break}
            catch{if([DateTime]::UtcNow -ge $limit){throw};Start-Sleep -Milliseconds 25}
        }while($true)
        try{if(!$event.Set()){throw "failed $cmd"}}finally{$event.Dispose()}
    }
    function Await-Log($pattern,$seconds=5){
        $limit=[DateTime]::UtcNow.AddSeconds($seconds)
        while(!(Select-String -LiteralPath $log -Quiet -Pattern $pattern)){
            if($process.HasExited -or [DateTime]::UtcNow -ge $limit){throw "missing $pattern"}
            Start-Sleep -Milliseconds 30
        }
    }
    try{
        if($case -ne 'timeout-zero'){[IO.File]::WriteAllText("$dir/frame-3.rdc",'stub')}
        if($case -eq 'both'){[IO.File]::WriteAllText("$dir/frame-4.rdc",'stub')}
        Send-Event capture
        Await-Log 'capture requested=1 frames=2'
        if($case -ne 'timeout-zero'){Await-Log 'capture saved index=3 '}
        if($case -in 'delayed','overlap'){
            if($case -eq 'overlap'){
                Send-Event capture
                Await-Log 'capture requested=0 .*reason=in_flight'
            }
            Send-Event status
            Await-Log 'candidate status requested'
            Await-Log 'capture pending .*received=1/2'
            Send-Event finish
            Await-Log 'finishing=1'
            if(Select-String -LiteralPath $log -Quiet -Pattern 'capture complete'){throw 'early completion'}
            [IO.File]::WriteAllText("$dir/frame-4.rdc",'stub')
        }
        if($case -like 'timeout-*'){
            $expected=if($case -eq 'timeout-zero'){'0/2 missing_indices=3,4'}else{'1/2 missing_indices=4'}
            Await-Log "capture timeout .*received=$expected$" 35
            if(Select-String -LiteralPath $log -Quiet -Pattern 'capture complete'){throw 'timeout completed'}
        }else{
            Await-Log 'capture complete .*received=2/2'
            foreach($index in 3,4){
                $path=[regex]::Escape((Join-Path $dir "frame-$index.rdc"))
                if(@(Select-String -LiteralPath $log -Pattern "capture saved index=$index .*path=$path$").Count -ne 1){throw "bad receipt $index"}
            }
        }
        $triggers=@(Get-Content -LiteralPath "$dir/triggers.log")
        if($triggers.Count -ne 1 -or $triggers[0] -ne '2'){throw 'unexpected capture trigger'}
        Write-Output "PASS capture $case log=$log"
    }catch{$failures+="$case $_";Write-Output "FAIL capture $case $_ log=$log"}
    finally{
        [IO.File]::WriteAllText("$dir/test.done",'done')
        if(!$process.WaitForExit(5000) -or $process.ExitCode -ne 0){throw 'control host did not exit cleanly'}
    }
}
if($failures.Count){throw ($failures -join ', ')}
