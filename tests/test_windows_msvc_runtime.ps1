$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../app/scripts/stage_windows_msvc_runtime.ps1')
$fixtureRoot = Join-Path ([IO.Path]::GetTempPath()) ('aifs-msvc-' + [Guid]::NewGuid().ToString('N'))
try {
    foreach ($version in @('14.10.1', '14.20.1')) {
        foreach ($kind in @('CRT', 'OpenMP')) {
            $directory = Join-Path $fixtureRoot "VC/Redist/MSVC/$version/x64/Microsoft.VC145.$kind"
            New-Item -ItemType Directory -Path $directory -Force | Out-Null
            $name = if ($kind -eq 'CRT') { 'vcruntime140.dll' } else { 'vcomp140.dll' }
            Set-Content -LiteralPath (Join-Path $directory $name) -Value $version
            if ($kind -eq 'CRT') { Set-Content -LiteralPath (Join-Path $directory 'msvcp140.dll') -Value $version }
        }
    }
    $output = Join-Path $fixtureRoot 'output'
    Copy-WindowsMsvcRuntime -RuntimeDirectory $output -VisualStudioRoot $fixtureRoot
    foreach ($name in @('vcruntime140.dll', 'msvcp140.dll', 'vcomp140.dll')) {
        if ((Get-Content -LiteralPath (Join-Path $output $name)) -ne '14.20.1') {
            throw "MSVC staging selected an older or incomplete redistributable: $name"
        }
    }
    $empty = Join-Path $fixtureRoot 'VC/Redist/MSVC/14.20.1/x64/Microsoft.VC145.OpenMP/vcomp140.dll'
    Remove-Item -LiteralPath $empty -Force
    $failed = $false
    try { Copy-WindowsMsvcRuntime -RuntimeDirectory $output -VisualStudioRoot $fixtureRoot }
    catch { $failed = $true }
    if (-not $failed) { throw 'MSVC staging accepted incomplete OpenMP redistributables.' }
} finally {
    $resolved = [IO.Path]::GetFullPath($fixtureRoot)
    $temporaryRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
    if (-not $resolved.StartsWith($temporaryRoot, [StringComparison]::OrdinalIgnoreCase)) { throw 'Fixture cleanup escaped its temporary directory.' }
    Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Output 'Windows MSVC staging: current x64 CRT/OpenMP selection and incomplete-payload rejection passed.'
