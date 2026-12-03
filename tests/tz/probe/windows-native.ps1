# Reports how a native Windows C runtime converts local time, for
# compare-windows.sh to check zeroperl's windows mode against.
#
# Usage: windows-native.ps1 -Strawberry DIR -Out FILE [-Quick]
#   -Strawberry  a Strawberry Perl directory. tzprobe is built with its gcc,
#                so that it links the same C runtime as that Perl: msvcrt
#                for Strawberry Perl 5.16.3 (gcc 4.6.3), UCRT for 5.42.3
#                (gcc 13.2.0).
#   -Out         the report to write.
#   -Quick       skip the hour-by-hour scan of each TZ value.
#
# Runs tzprobe over tests/tz/probe/corpus.txt with TZ unset first, so the
# system zone applies to "-" and the empty values. The report's header names
# the C runtime, which the binary's imports must confirm, and the system
# zone. Committed reports are in tests/tz/probe/windows, named
# CRT-ZONE.txt; the system zone of the reference tables is Central Standard
# Time.
param(
    [Parameter(Mandatory)] [string] $Strawberry,
    [Parameter(Mandatory)] [string] $Out,
    [switch] $Quick
)
$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
$work = Join-Path ([IO.Path]::GetTempPath()) ("tzprobe-" + [guid]::NewGuid())
New-Item -ItemType Directory $work | Out-Null
$exe = Join-Path $work 'tzprobe.exe'

$env:PATH = "$Strawberry\c\bin;$env:SystemRoot\system32;$env:SystemRoot"
& gcc -std=gnu99 -O2 -o $exe "$here\tzprobe.c"
if ($LASTEXITCODE) { throw "gcc failed" }

# The C runtime the binary imports.
$dlls = & objdump -p $exe | Select-String 'DLL Name: (.*)' | ForEach-Object { $_.Matches[0].Groups[1].Value.ToLower() }
$crt = if ($dlls -contains 'msvcrt.dll') { 'msvcrt' }
       elseif ($dlls | Where-Object { $_ -like 'api-ms-win-crt-*' -or $_ -eq 'ucrtbase.dll' }) { 'ucrt' }
       else { throw "no C runtime among the imports: $dlls" }

Remove-Item Env:TZ, Env:TZPROBE_ZONEDIR -ErrorAction SilentlyContinue
$probeArgs = @()
if ($Quick) { $probeArgs += '-q' }
$probeArgs += '-f', "$here\corpus.txt"
# Start-Process writes the bytes as tzprobe prints them.
$p = Start-Process -FilePath $exe -ArgumentList $probeArgs -NoNewWindow -Wait -PassThru `
    -RedirectStandardOutput $Out
if ($p.ExitCode) { throw "tzprobe failed: $($p.ExitCode)" }

$reported = (Get-Content $Out -TotalCount 1) -replace '^== crt ', ''
if ($reported -ne $crt) { throw "tzprobe reports $reported, but imports $crt" }
Remove-Item -Recurse $work
$lines = (Get-Content $Out | Measure-Object -Line).Lines
$tzs = (Select-String -Path $Out -Pattern '^== TZ ' | Measure-Object).Count
"$crt, $(tzutil /g): $tzs TZ values, $lines lines in $Out"
