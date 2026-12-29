# Opens the package of the sandbox in a new folder and starts it on each API (ADR-0028, section 2). It must draw for a second, stop
# when its window is closed, return 0, and write no error in its log.
param(
	[Parameter(Mandatory)][string]$Package,
	[string[]]$Apis = @("d3d12", "vulkan"),
	[int]$TimeoutSeconds = 180	# the software drivers of the CI are slow
)
$ErrorActionPreference = "Stop"

$folder = Join-Path ([IO.Path]::GetTempPath()) "lattice-package-$([Guid]::NewGuid())"
Expand-Archive $Package $folder
try {
	$program = Get-ChildItem $folder -Recurse -Filter lattice_app.exe | Select-Object -First 1
	if ($null -eq $program) { throw "lattice_app.exe is not in the package" }
	# A machine with Visual Studio has them anyway: only this says that they were forgotten.
	foreach ($dll in "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll") {
		if (-not (Test-Path (Join-Path $program.DirectoryName $dll))) { throw "$dll is not in the package" }
	}

	foreach ($api in $Apis) {
		$log = Join-Path $folder "$api.log"
		# From another folder than its own: it must find its files by itself.
		$process = Start-Process $program.FullName -ArgumentList "-$api" -WorkingDirectory $folder -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
		$null = $process.Handle	# without it, ExitCode stays empty
		$problem = $null
		try {
			# The title has the number of images per second once it has drawn for a second.
			$clock = [Diagnostics.Stopwatch]::StartNew()
			while (-not $process.HasExited -and $process.MainWindowTitle -notmatch "FPS" -and $clock.Elapsed.TotalSeconds -lt $TimeoutSeconds) {
				Start-Sleep -Milliseconds 250
				$process.Refresh()
			}
			$title = $process.MainWindowTitle
			if ($process.HasExited) { $problem = "it stopped by itself with code $($process.ExitCode)" }
			elseif ($title -notmatch "FPS") { $problem = "it drew nothing in $TimeoutSeconds seconds" }
			elseif (-not $process.CloseMainWindow() -or -not $process.WaitForExit(60000)) { $problem = "it does not stop when its window is closed" }
			elseif ($process.ExitCode -ne 0) { $problem = "it returned $($process.ExitCode)" }
			elseif (Select-String $log -Pattern "[ERROR]" -SimpleMatch -Quiet) { $problem = "it wrote an error in its log" }
		}
		finally {
			if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
		}
		if ($problem) {
			Get-Content $log, "$log.err"
			throw "The sandbox does not work with ${api}: $problem"
		}
		Write-Output "${api}: OK in $([int]$clock.Elapsed.TotalSeconds) s ($title)"
	}
}
finally {
	Remove-Item $folder -Recurse -Force
}
