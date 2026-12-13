# Run from a foreground desktop PowerShell. Uses real mouse activation and TSF
# notifications; never synthesizes observer callbacks or waives a test.
[CmdletBinding()]
param(
    [string]$RepoRoot = '',
    [string]$PythonExe = '',
    [switch]$PreflightOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

function Get-M1ExecutablePath([string]$Path) {
    if (-not $Path -or $Path -match '[\\/]WindowsApps[\\/]') {
        throw "Application execution aliases are not accepted: $Path"
    }
    $item = Get-Item -LiteralPath $Path -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Extension -ine '.exe') {
        throw "Expected an executable file: $Path"
    }
    return [string]$item.FullName
}

function Test-M1Python([string]$Path) {
    $exe = Get-M1ExecutablePath $Path
    $global:LASTEXITCODE = $null
    $output = @(& $exe -I -B -c 'import json, sys; print(json.dumps(dict(version=list(sys.version_info[:3]), executable=sys.executable)))')
    $code = $LASTEXITCODE
    if ($code -isnot [int] -or $code -ne 0 -or $output.Count -ne 1) {
        throw "Python probe failed (exit $code): $exe"
    }
    $probe = $output[0] | ConvertFrom-Json
    # The Windows CI toolchain is pinned to Python 3.14 in windows-ci.yml.
    if (@($probe.version).Count -ne 3 -or $probe.version[0] -ne 3 -or $probe.version[1] -lt 14 -or
            $probe.executable -ine $exe) {
        throw "Expected Python 3.14 or newer in the Python 3 series at: $exe"
    }
    return [pscustomobject]@{ path = $exe; version = ($probe.version -join '.'); exit_code = $code }
}

function Resolve-M1Python([string]$ExplicitPath) {
    if ($ExplicitPath) { return Test-M1Python $ExplicitPath }
    $commands = @(Get-Command python.exe -CommandType Application -All -ErrorAction SilentlyContinue)
    $paths = @($commands | ForEach-Object { $_.Source } | Select-Object -Unique)
    foreach ($path in $paths) {
        if (-not $path -or $path -match '[\\/]WindowsApps[\\/]') { continue }
        try { return Test-M1Python ([string]$path) }
        catch { Write-Verbose "Skipping Python candidate: $path ($($_.Exception.Message))" }
    }
    throw 'No runnable Python 3.14+ executable on PATH; WindowsApps aliases are excluded. Use -PythonExe.'
}

function Resolve-M1PowerShell {
    $commands = @(Get-Command powershell.exe -CommandType Application -All -ErrorAction SilentlyContinue)
    $paths = @($commands | ForEach-Object { $_.Source } | Select-Object -Unique)
    foreach ($path in $paths) {
        try {
            $exe = Get-M1ExecutablePath ([string]$path)
            $global:LASTEXITCODE = $null
            $output = @(& $exe -NoProfile -ExecutionPolicy Bypass -Command '$PSVersionTable.PSVersion.ToString()')
            $code = $LASTEXITCODE
            if ($code -is [int] -and $code -eq 0 -and $output.Count -eq 1 -and
                    ([version]$output[0]).Major -eq 5 -and ([version]$output[0]).Minor -eq 1) {
                return [pscustomobject]@{ path = $exe; version = [string]$output[0]; exit_code = $code }
            }
        } catch { Write-Verbose "Skipping PowerShell candidate: $path ($($_.Exception.Message))" }
    }
    throw 'No runnable Windows PowerShell 5.1 executable on PATH.'
}

try {
    if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }
    $root = Get-Item -LiteralPath $RepoRoot
    if (-not $root.PSIsContainer) { throw 'RepoRoot must be a directory.' }
    $RepoRoot = $root.FullName
    $build = Join-Path $RepoRoot 'build\m1-product'
    $transport = Join-Path $RepoRoot 'tools\ci\preserve_git_environment.py'
    foreach ($relative in @('tools\ci\preserve_git_environment.py', 'tools\product\verify_m1_desktop.ps1',
            'tools\product\build_product.ps1', 'tools\product\build_identity.ps1',
            'tools\product\evidence_contract.ps1', 'tools\product\test_inventory_contract.ps1')) {
        $path = Join-Path $RepoRoot $relative
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Required script not found: $path" }
        if ($path.EndsWith('.ps1')) {
            $tokens = $null
            $errors = $null
            $null = [System.Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors)
            if (@($errors).Count -ne 0) { throw "PowerShell parse failed: $path ($errors)" }
        }
    }
    $pythonProbe = Resolve-M1Python $PythonExe
    $shellProbe = Resolve-M1PowerShell
    $python = [string]$pythonProbe.path
    $shell = [string]$shellProbe.path
    Write-Host "Python executable: $python"
    Write-Host "Python version: $($pythonProbe.version); probe exit: $($pythonProbe.exit_code)"
    Write-Host "PowerShell executable: $shell"
    Write-Host "PowerShell version: $($shellProbe.version); probe exit: $($shellProbe.exit_code)"
    $global:LASTEXITCODE = $null
    $probeCommand = "[Console]::WriteLine('EPOCANVA_M1_TRANSPORT_READY'); exit 0"
    $output = @(& $python -B $transport -- $shell -NoProfile -ExecutionPolicy Bypass -Command $probeCommand)
    $code = $LASTEXITCODE
    if ($code -isnot [int] -or $code -ne 0 -or $output.Count -ne 1 -or
            $output[0] -cne 'EPOCANVA_M1_TRANSPORT_READY') {
        throw "Python transport child-process probe failed (exit $code)."
    }
    $global:LASTEXITCODE = $null
    $null = & $python -B $transport -- $shell -NoProfile -ExecutionPolicy Bypass -Command 'exit 23'
    $failureCode = $LASTEXITCODE
    if ($failureCode -isnot [int] -or $failureCode -ne 23) {
        throw "Python transport did not preserve the child exit code (expected 23, got $failureCode)."
    }
    Write-Host 'Python transport: child exit 0 and expected child exit 23 verified.'
    if ($PreflightOnly) {
        Write-Host 'Preflight only: build, CTest, focus verification and product receipt issuance were not started.'
        Write-Host 'DESKTOP PREFLIGHT PASS'
        exit 0
    }
} catch {
    Write-Error $_ -ErrorAction Continue
    exit 1
}

$previous = $env:EPOCANVA_TSF_FOCUS_WAIT_FOR_USER
$result = 1
Push-Location -LiteralPath $RepoRoot
try {
    $env:EPOCANVA_TSF_FOCUS_WAIT_FOR_USER = '1'
    Write-Host 'When EpoCanva TSF focus test appears, activate its title bar and click Start focus verification.'
    Write-Host 'Keep this desktop unlocked. The full product suite runs first, followed by nine additional focus runs.'
    & $python -B $transport -- $shell -NoProfile -ExecutionPolicy Bypass -File `
        (Join-Path $RepoRoot 'tools\product\build_product.ps1') -RepoRoot $RepoRoot -BuildDir $build
    $result = $LASTEXITCODE
    if ($result -ne 0) { throw "Product build/test failed with exit $result; packaging is still blocked." }
    $receipt = Get-Content -LiteralPath (Join-Path $build 'product-build-receipt.json') -Raw | ConvertFrom-Json
    if ($receipt.status -cne 'verified') { throw 'The product receipt is not verified.' }
    $line = @(Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt') |
        Where-Object { $_.StartsWith('CMAKE_CTEST_COMMAND:INTERNAL=') })
    if ($line.Count -ne 1) { throw 'Configured CTest executable is unavailable.' }
    $ctest = $line[0].Substring($line[0].IndexOf('=') + 1)
    & $python -B $transport -- $ctest --test-dir $build -C Release `
        -R '^windows.tsf_context_observer.real_focus$' --no-tests=error `
        --repeat until-fail:9 -V --output-log (Join-Path $build 'desktop-focus-nine.log')
    $result = $LASTEXITCODE
    if ($result -ne 0) { throw "Additional genuine focus tests failed with exit $result." }
    Write-Host 'Verified product receipt and 10 genuine focus runs: one in the full suite plus nine repeats.'
    Write-Host "Receipt: $(Join-Path $build 'product-build-receipt.json')"
} catch {
    Write-Error $_ -ErrorAction Continue
    if ($result -eq 0) { $result = 1 }
} finally {
    $env:EPOCANVA_TSF_FOCUS_WAIT_FOR_USER = $previous
    Pop-Location
}
exit $result
