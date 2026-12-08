param(
    [Parameter(Mandatory)][string]$AppDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'windows_backend_packs.ps1')
$outputRoot = [IO.Path]::GetFullPath($OutputDirectory)
if (-not (Test-Path -LiteralPath (Join-Path $outputRoot 'aifilesorter-bin.exe'))) {
    throw "Light staging requires a build output directory containing aifilesorter-bin.exe."
}

# Remove payloads from previous builds, including DLLs copied by dependency deployment.
foreach ($variant in @('wocuda', 'wcuda', 'wvulkan')) {
    $target = [IO.Path]::GetFullPath((Join-Path $outputRoot "lib/ggml/$variant"))
    if (-not $target.StartsWith($outputRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Backend cleanup target is outside the build output: $target"
    }
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
}
$runtimePatterns = @('llama*.dll', 'ggml*.dll', 'mtmd.dll', 'vulkan-1.dll',
    'cudart64*.dll', 'cublas*.dll', 'libopenblas*.dll', 'libgomp-1.dll',
    'libgcc_s_seh-1.dll', 'libgfortran-5.dll', 'libwinpthread-1.dll', 'libquadmath-0.dll', 'CUDA-EULA.txt')
foreach ($pattern in $runtimePatterns) {
    Get-ChildItem -LiteralPath $outputRoot -Filter $pattern -File | Remove-Item -Force
}
$manifest = New-WindowsBackendManifest -AppDirectory $AppDirectory
$manifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $outputRoot 'BackendPacks.json') -Encoding UTF8
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Install-LocalBackends.ps1') -Destination $outputRoot -Force
$lockPath = Join-Path $outputRoot 'backend-install.lock'
if (-not (Test-Path -LiteralPath $lockPath)) { [IO.File]::WriteAllBytes($lockPath, [byte[]]@()) }
