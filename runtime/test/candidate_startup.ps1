param([Parameter(Mandatory)][string]$HostExe,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($case in 'ok','direct_submit','swapchain_submit','route_accepting','copy_queue','copy_submit','create_queue_hook','lineage_signature','lineage_hook','weight_data',
    'control_thread','control_event_status','control_event_capture','control_event_finish','copy_and_control'){
    $log="$Output/startup-$case.log"
    $receipt=(& $HostExe $log --startup $case | Out-String).Trim()
    $exitCode=$LASTEXITCODE
    $ready=[int]($case -eq 'ok')
    $control=[int](!($case.StartsWith('control_') -or $case -eq 'copy_and_control'))
    $sources=[int]($case.StartsWith('control_') -or $case -in 'ok','weight_data')
    $first=if($ready){'none'}elseif($case -eq 'copy_and_control'){'copy_queue'}else{$case}
    $lines=Get-Content -LiteralPath $log
    function Expect($pattern){if(!($lines -match $pattern)){throw "$case missing $pattern"}}
    $summary="equipment_ready=1 sources=$sources control_ready=$control runtime_ready=$ready first_failed=$first$"
    if($exitCode -ne (1-$ready) -or $receipt -notmatch "worker_exit=$(1-$ready) "){throw "$case exit $exitCode $receipt"}
    Expect "candidate startup_terminal $summary"
    Expect "candidate startup worker_exit=$(1-$ready)$"
    if($control){Expect "candidate startup_status $summary"}
    Expect 'candidate validation reuse=\d trace=0'
    Expect 'candidate control_service entered=1'
    if($case -in 'copy_queue','copy_and_control'){Expect 'step=copy_queue hr=0x8007000e';Expect 'step=copy_submit result=skipped'}
    if($case -in 'copy_queue','copy_submit','copy_and_control'){Expect 'step=create_queue_hook result=skipped'}
    if($case -in 'copy_queue','copy_submit','create_queue_hook','copy_and_control'){Expect 'step=route_install result=skipped'}
    if($case -eq 'lineage_signature'){Expect 'unsupported site=23c9e48 step=lineage_signature expected=488b5c243033ca81 actual=498b5c243033ca81'}
    if($case -eq 'lineage_hook'){Expect 'unavailable site=23c9e48 step=lineage_hook safetyhook_mid=1';Expect 'safetyhook_inline=1'}
    if($case -eq 'control_thread'){Expect 'operation=CreateThread.control win32=8';Expect 'step=control_thread result=failed'}
    if($case.StartsWith('control_event_') -or $case -eq 'copy_and_control'){
        Expect 'step=control_thread result=ok'
        Expect 'operation=control_event_\w+ win32=6'
        Expect 'step=control_events result=failed'
    }
    $calls=switch($case){
        {$_ -in 'copy_queue','copy_and_control'}{'0 queue_hook_called=0 signatures=0 hooks=0';break}
        {$_ -in 'direct_submit','swapchain_submit','route_accepting','copy_submit'}{'1 queue_hook_called=0 signatures=0 hooks=0'}
        'create_queue_hook'{'1 queue_hook_called=1 signatures=0 hooks=0'}
        'lineage_signature'{'1 queue_hook_called=1 signatures=9 hooks=0'}
        'lineage_hook'{'1 queue_hook_called=1 signatures=29 hooks=2'}
        default{'1 queue_hook_called=1 signatures=29 hooks=29'}
    }
    if($receipt -notmatch "copy_submit_called=$calls$"){throw "$case unexpected calls $receipt"}
    Write-Output "PASS startup $case $receipt"
}
