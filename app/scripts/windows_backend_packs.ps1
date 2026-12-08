# Shared metadata for the Light payload and its separately distributed backend packs.
function Get-WindowsBackendSources {
    param([string]$AppDirectory)
    $vulkan = Join-Path $AppDirectory 'lib/precompiled/vulkan-blas/bin'
    if (-not (Test-Path -LiteralPath $vulkan)) {
        $vulkan = Join-Path $AppDirectory 'lib/precompiled/vulkan/bin'
    }
    return [ordered]@{
        wocuda = (Join-Path $AppDirectory 'lib/precompiled/cpu/bin')
        wcuda = (Join-Path $AppDirectory 'lib/precompiled/cuda/bin')
        wvulkan = $vulkan
    }
}

function New-WindowsBackendManifest {
    param([string]$AppDirectory)
    $runtimes = [ordered]@{}
    foreach ($entry in (Get-WindowsBackendSources -AppDirectory $AppDirectory).GetEnumerator()) {
        if (-not (Test-Path -LiteralPath (Join-Path $entry.Value 'llama.dll'))) { continue }
        $files = @(Get-ChildItem -LiteralPath $entry.Value -File | Where-Object {
            ($_.Extension -eq '.dll' -and $_.Name -ine 'libcurl.dll') -or $_.Name -eq 'CUDA-EULA.txt'
        } | Sort-Object Name | ForEach-Object {
            [ordered]@{ name=$_.Name; size=$_.Length; sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
        })
        $runtimes[$entry.Key] = $files
    }
    if (-not $runtimes.Contains('wocuda')) { throw 'The CPU runtime is required to create backend packs.' }
    return [ordered]@{ schema_version=1; architecture='windows-x64'; runtimes=$runtimes }
}
