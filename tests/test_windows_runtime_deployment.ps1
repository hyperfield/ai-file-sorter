$ErrorActionPreference = 'Stop'
$scriptPath = Join-Path $PSScriptRoot '../app/build_windows.ps1'
$tokens = $null
$errors = $null
$tree = [Management.Automation.Language.Parser]::ParseFile($scriptPath, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Windows build script could not be parsed.' }
foreach ($name in @('Copy-VcpkgRuntimeDlls', 'Ensure-ZlibCompatibilityAlias')) {
    $definition = $tree.Find({ param($node)
        $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $name
    }, $true)
    if (-not $definition) { throw "Deployment helper is missing: $name" }
    Invoke-Expression $definition.Extent.Text
}
$fixture = Join-Path ([IO.Path]::GetTempPath()) ('aifs-deployment-' + [Guid]::NewGuid().ToString('N'))
try {
    $selected = Join-Path $fixture 'selected'
    $fallback = Join-Path $fixture 'fallback'
    $output = Join-Path $fixture 'output'
    New-Item -ItemType Directory -Path $selected,$fallback,$output -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $selected 'curl.dll') -Value 'selected'
    Set-Content -LiteralPath (Join-Path $fallback 'curl.dll') -Value 'wrong fallback'
    Set-Content -LiteralPath (Join-Path $fallback 'foreign.dll') -Value 'wrong root'
    $copied = @(Copy-VcpkgRuntimeDlls -SourceDirectories @((Join-Path $fixture 'missing'),$selected,$fallback) -Destination $output)
    if ($copied.Count -ne 1 -or (Get-Content -LiteralPath (Join-Path $output 'curl.dll')) -ne 'selected' -or
        (Test-Path -LiteralPath (Join-Path $output 'foreign.dll'))) { throw 'Deployment mixed DLLs from competing dependency roots.' }
    Set-Content -LiteralPath (Join-Path $output 'zlib1.dll') -Value 'selected zlib'
    Set-Content -LiteralPath (Join-Path $output 'z.dll') -Value 'stale zlib'
    Ensure-ZlibCompatibilityAlias -Directory $output
    if ((Get-Content -LiteralPath (Join-Path $output 'z.dll')) -ne 'selected zlib') { throw 'Stale z.dll was retained.' }
} finally {
    $resolved = [IO.Path]::GetFullPath($fixture)
    $temporaryRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
    if (-not $resolved.StartsWith($temporaryRoot,[StringComparison]::OrdinalIgnoreCase)) { throw 'Fixture cleanup escaped its temporary directory.' }
    Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Output 'Windows runtime deployment: one dependency source and refreshed zlib compatibility alias passed.'
