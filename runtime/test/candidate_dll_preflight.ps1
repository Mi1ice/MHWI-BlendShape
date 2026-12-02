# Run in a fresh PowerShell process. The host image must fail the production EXE hash check.
param([Parameter(Mandatory)][string]$Dll,[Parameter(Mandatory)][string]$Log)
$ErrorActionPreference='Stop'
$env:MHWI_OBSERVER_LOG=$Log
$env:MHWI_CANDIDATE_TRACE='0'
Add-Type 'using System; using System.Runtime.InteropServices; public static class StartupLoader {
    [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern IntPtr LoadLibraryW(string path);
}'
if([StartupLoader]::LoadLibraryW((Resolve-Path $Dll).Path) -eq [IntPtr]::Zero){throw 'LoadLibraryW failed'}
$limit=[DateTime]::UtcNow.AddSeconds(6)
do{
    try{$event=[Threading.EventWaitHandle]::OpenExisting("Local\MHWI-Candidate-$PID-status");break}
    catch{if([DateTime]::UtcNow -gt $limit){throw 'no status service after executable rejection'};Start-Sleep -Milliseconds 25}
}while($true)
try{if(!$event.Set()){throw 'status signal failed'}}finally{$event.Dispose()}
do{
    if(Select-String -Quiet -LiteralPath $Log -Pattern 'startup_status equipment_ready=0 sources=0 control_ready=1 runtime_ready=0 first_failed=executable_hash'){break}
    if([DateTime]::UtcNow -gt $limit){throw 'no terminal failure receipt'}
    Start-Sleep -Milliseconds 25
}while($true)
Write-Output 'PASS delivered DLL startup worker reports the executable rejection over status'
