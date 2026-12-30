# Prints a backtrace of all threads from each crash dump in a folder. Their names are <program>.<pid>.dmp, as Windows
# Error Reporting writes them.
# usage: backtraces.ps1 FOLDER
param([Parameter(Mandatory)][string]$Folder)
$ErrorActionPreference = 'Stop'

$dumps = @(Get-ChildItem $Folder -Filter *.dmp -ErrorAction SilentlyContinue)
if (-not $dumps) {
    Write-Host 'No test has left a crash dump: none crashed.'
    exit 0
}

$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$cdb = "$kits\Debuggers\$(if ($env:RUNNER_ARCH -eq 'ARM64') { 'arm64' } else { 'x64' })\cdb.exe"
if (-not (Test-Path $cdb)) {
    # The debugger is a part of the Windows SDK, whose setup stays on the machine and can add it.
    $setup = Get-ChildItem "$env:ProgramData\Package Cache\*\winsdksetup.exe" -Force -ErrorAction SilentlyContinue |
        Sort-Object { $_.VersionInfo.FileVersionRaw } | Select-Object -Last 1
    if ($setup) {
        Start-Process $setup.FullName '/features', 'OptionId.WindowsDesktopDebuggers', '/q', '/norestart' -Wait
    }
    if (-not (Test-Path $cdb)) {
        Write-Host "::warning::No backtraces of $($dumps.Name -join ', '): there is no $cdb."
        exit 0
    }
}

# The symbols of our code are where the build left them, and those of Windows are Microsoft's.
$env:_NT_SYMBOL_PATH = "srv*$env:RUNNER_TEMP\symbols*https://msdl.microsoft.com/download/symbols"
# What went wrong, the thread that crashed with its variables, and then every thread.
$commands = "$env:RUNNER_TEMP\backtraces.txt"
Set-Content $commands '.exr -1', '.ecxr', 'kn 100', '!for_each_frame dv /t', '~*kn 100', 'q'
foreach ($dump in $dumps) {
    Write-Host "::group::Backtrace of $($dump.Name)"
    & $cdb -lines -z $dump.FullName -cf $commands 2>&1 | Out-Host
    Write-Host '::endgroup::'
}
exit 0
