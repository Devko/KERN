# SPIKE (M0): runs force-probe.sh on the Force over SSH and stores its output under docs\concept\probe\.
# The probe is read-only (see force-probe.sh). Usage:
#   .\spikes\probe\run-probe.ps1 -Target root@192.168.1.50
#   .\spikes\probe\run-probe.ps1 -Target root@192.168.1.50 -Pads
param(
    [Parameter(Mandatory = $true)][string]$Target,
    [switch]$Pads
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$script = Join-Path $here 'force-probe.sh'
$outDir = Join-Path $here '..\..\docs\concept\probe'
New-Item -ItemType Directory -Force $outDir | Out-Null
$outDir = (Resolve-Path $outDir).Path
$out = Join-Path $outDir ("probe-{0}.txt" -f (Get-Date -Format 'yyyy-MM-dd_HHmm'))

$remote = 'sh -s'
if ($Pads) { $remote = 'sh -s -- --pads' }

# cmd.exe does the redirection: PowerShell 5.1 would re-encode the script on the way in (and could
# add CR) and write the output as UTF-16. ssh's stderr (progress, the pad instructions) stays on screen.
cmd /c "ssh $Target $remote < `"$script`" > `"$out`""
if ($LASTEXITCODE -ne 0) { Write-Warning "ssh exited with $LASTEXITCODE; the output may be incomplete" }

$lines = (Get-Content $out | Measure-Object -Line).Lines
Write-Host "Wrote $out ($lines lines). Private values were replaced on the device (see redact() in force-probe.sh); skim it before sharing."
