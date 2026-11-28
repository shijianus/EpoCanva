# Run from a foreground desktop PowerShell. Uses real mouse activation and TSF
# notifications; never synthesizes observer callbacks or waives a test.
[CmdletBinding()]
param([string]$RepoRoot = '')
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
if (-not $RepoRoot) { $RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }
$RepoRoot = (Get-Item -LiteralPath $RepoRoot).FullName
$build = Join-Path $RepoRoot 'build\m1-product'
$python = (Get-Command python.exe -CommandType Application -ErrorAction Stop).Source
$shell = (Get-Command powershell.exe -CommandType Application -ErrorAction Stop).Source
$transport = Join-Path $RepoRoot 'tools\ci\preserve_git_environment.py'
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
