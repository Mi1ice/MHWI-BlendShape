param([Parameter(Mandatory)][int]$ProcessId,[Parameter(Mandatory)][ValidateSet('capture','status','finish')][string]$Command)
$ErrorActionPreference='Stop'
$event=[Threading.EventWaitHandle]::OpenExisting("Local\MHWI-Candidate-$ProcessId-$Command")
try {if(!$event.Set()){throw 'Request could not be delivered'}} finally {$event.Dispose()}
Write-Output "Requested $Command for candidate PID $ProcessId. Check MHWI_OBSERVER_LOG for the receipt."
