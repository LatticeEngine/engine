# Runs the tests, several sections at the same time, and shows one line per section:
#
#     ./tests/RunTests.ps1                          all of them, in Debug
#     ./tests/RunTests.ps1 -Section Math,UI         two sections: the names of the folders of tests/
#     ./tests/RunTests.ps1 -Config Release -Jobs 2
#
# Build them first: cmake --build build --config Debug --target lattice_tests
# What each section wrote is in build/tests/results/<Config>. Returns 1 if something failed.
param(
    [string]$Config = "Debug",
    [string[]]$Section = @(),
    [string]$Build = (Join-Path $PSScriptRoot "../build"),
    [int]$Jobs = 6,
    [int]$TimeoutSeconds = 900
)
$ErrorActionPreference = "Stop"
$Build = (Resolve-Path $Build).Path

# The long ones, cut in parts that run at the same time.
$parts = @{ Renderer = 4; Editor = 4; RHI = 2; D3D12RHI = 2; VulkanRHI = 2 }

# From the CMakeLists.txt, so that a section that was not built is seen.
$known = @(Select-String -Path (Join-Path $PSScriptRoot "CMakeLists.txt") -Pattern "^\s*lattice_add_tests\((\w+)" | ForEach-Object { $_.Matches[0].Groups[1].Value })
$known += "Dll", "Tools"
if (-not (Test-Path "$Build/src/Runtime/VulkanRHI")) { $known = $known | Where-Object { $_ -ne "VulkanRHI" } }
$unknown = $Section | Where-Object { $known -notcontains $_ }
if ($unknown) { throw "No section $($unknown -join ', '). There are: $($known -join ', ')" }
$chosen = if ($Section) { $known | Where-Object { $Section -contains $_ } } else { $known }

$results = "$Build/tests/results/$Config"
New-Item -ItemType Directory -Force $results | Out-Null

$waiting = New-Object System.Collections.Queue
# The longest first: they would end alone.
foreach ($name in ($chosen | Sort-Object { -[int]$parts[$_] })) {
    $folder = if ($name -eq "Dll") { "$Build/tests/Dll/$Config" } else { "$Build/tests/$Config" }
    $program = "$folder/lattice_$($name.ToLower())_tests.exe"
    $arguments = "--gtest_color=no"
    if ($name -eq "Tools") {
        $program = (Get-Command ctest).Source
        $arguments = "--test-dir `"$Build`" -C $Config -L ^Tools$ --output-on-failure"
    }
    $count = if ($parts[$name]) { $parts[$name] } else { 1 }
    for ($i = 0; $i -lt $count; $i++) {
        $waiting.Enqueue([pscustomobject]@{ Section = $name; Program = $program; Arguments = $arguments; Part = $i; Parts = $count
            Log = "$results/$name$(if ($count -gt 1) { ".$($i + 1)" }).txt"; Process = $null; Start = $null; Seconds = 0; Problem = "" })
    }
}

$expected = $waiting.Count
$running = @()
$done = @()
try {
    while ($waiting.Count -gt 0 -or $running.Count -gt 0) {
        while ($waiting.Count -gt 0 -and $running.Count -lt $Jobs) {
            $job = $waiting.Dequeue()
            if (-not (Test-Path $job.Program)) {
                $job.Problem = "not built"
                Set-Content $job.Log "$($job.Program) does not exist"
                $done += $job
                continue
            }
            # Its own temporary folder: two parts of a section use the same names.
            $temporary = "$results/tmp/$($job.Section).$($job.Part)"
            New-Item -ItemType Directory -Force $temporary | Out-Null
            $env:TEST_TMPDIR = $temporary
            $env:GTEST_TOTAL_SHARDS = $job.Parts
            $env:GTEST_SHARD_INDEX = $job.Part
            $job.Process = Start-Process $job.Program $job.Arguments -NoNewWindow -PassThru -WorkingDirectory (Split-Path $job.Program) `
                -RedirectStandardOutput $job.Log -RedirectStandardError "$($job.Log).errors"
            $null = $job.Process.Handle     # or its exit code is lost
            $job.Start = Get-Date
            $running += $job
        }
        Start-Sleep -Milliseconds 100
        foreach ($job in $running) {
            $job.Seconds = ((Get-Date) - $job.Start).TotalSeconds
            if (-not $job.Process.HasExited -and $job.Seconds -gt $TimeoutSeconds) {
                $job.Process.Kill()
                $job.Problem = "too long"
                $job.Process.WaitForExit()
            }
        }
        # Asked once for each: one that ended between two questions would be in neither list.
        $still = @()
        foreach ($job in $running) { if ($job.Process.HasExited) { $done += $job } else { $still += $job } }
        $running = $still
    }
}
finally {
    foreach ($job in $running) { if (-not $job.Process.HasExited) { $job.Process.Kill() } }     # Ctrl+C
    Remove-Item Env:TEST_TMPDIR, Env:GTEST_TOTAL_SHARDS, Env:GTEST_SHARD_INDEX -ErrorAction SilentlyContinue
}

if ($done.Count -ne $expected) { throw "$expected programs were started, but only $($done.Count) have a result" }

function Get-Count([string]$text, [string]$pattern) {
    $sum = 0
    foreach ($match in [regex]::Matches($text, $pattern)) { $sum += [int]$match.Groups[1].Value }
    return $sum
}

$failures = @()
$totals = @{ Passed = 0; Failed = 0; Skipped = 0 }
Write-Host ("`n{0,-12} {1,7} {2,7} {3,8} {4,6}" -f "Section", "Passed", "Failed", "Skipped", "Time")
foreach ($name in $chosen) {
    $jobsOfSection = @($done | Where-Object { $_.Section -eq $name })
    $passed = 0; $failed = 0; $skipped = 0; $problems = @()
    foreach ($job in $jobsOfSection) {
        $text = [string](Get-Content $job.Log -Raw)
        if ($name -eq "Tools") {
            $failed += Get-Count $text "(\d+) tests? failed out of"
            $passed += (Get-Count $text "out of (\d+)") - (Get-Count $text "(\d+) tests? failed out of")
        }
        else {
            $passed += Get-Count $text "(?m)^\[  PASSED  \] (\d+) test"
            $failed += Get-Count $text "(?m)^\[  FAILED  \] (\d+) test"
            $skipped += Get-Count $text "(?m)^\[  SKIPPED \] (\d+) test"
            $failures += [regex]::Matches($text, "(?m)^\[  FAILED  \] ([A-Za-z]\S*?),? .*\(\d+ ms\)") | ForEach-Object { "$name  $($_.Groups[1].Value)" }
            # The program stopped before its last line: the test that was running did it.
            if (-not $job.Problem -and $text -notmatch "(?m)^\[==========\] \d+ tests? from .* ran") {
                $last = [regex]::Matches($text, "(?m)^\[ RUN      \] (\S+)") | Select-Object -Last 1
                $job.Problem = "crash in $(if ($last) { $last.Groups[1].Value } else { 'the start' }) (exit code 0x$('{0:X8}' -f $job.Process.ExitCode))"
            }
        }
        if (-not $job.Problem -and $job.Process.ExitCode -ne 0 -and $failed -eq 0) { $job.Problem = "exit code $($job.Process.ExitCode)" }
        if ($job.Problem) { $problems += $job.Problem; $failures += "$name  $($job.Problem)" }
    }
    $seconds = ($jobsOfSection | Measure-Object Seconds -Maximum).Maximum
    $color = if ($failed -gt 0 -or $problems) { "Red" } else { "Green" }
    Write-Host ("{0,-12} {1,7} {2,7} {3,8} {4,5:0}s  {5}" -f $name, $passed, $failed, $skipped, $seconds, ($problems -join ", ")) -ForegroundColor $color
    $totals.Passed += $passed; $totals.Failed += $failed; $totals.Skipped += $skipped
}
Write-Host ("{0,-12} {1,7} {2,7} {3,8}" -f "Total", $totals.Passed, $totals.Failed, $totals.Skipped)
Remove-Item "$results/tmp" -Recurse -Force -ErrorAction SilentlyContinue

if ($failures) {
    Write-Host "`nWhat failed (the details are in $results):" -ForegroundColor Red
    $failures | Sort-Object -Unique | ForEach-Object { Write-Host "  $_" }
    exit 1
}
exit 0
