$ErrorActionPreference = 'Stop'
$scripts = Join-Path $PSScriptRoot '../app/scripts'
. (Join-Path $scripts 'windows_backend_packs.ps1')
$fixtureRoot = Join-Path ([IO.Path]::GetTempPath()) ('aifs-backend-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixtureRoot | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
function Assert-InstallRejected {
    param([string]$Source, [string]$Backend = 'Cpu')
    $rejected = $false
    try { & (Join-Path $scripts 'Install-LocalBackends.ps1') -Backend $Backend -Source $Source -InstallDirectory $install }
    catch { $rejected = $true }
    if (-not $rejected) { throw "Invalid pack accepted: $Source" }
    if ((Get-Content -LiteralPath (Join-Path $install 'lib/ggml/wocuda/llama.dll') -Raw).Trim() -ne 'cpu') {
        throw 'A rejected install damaged the previous runtime.'
    }
}
try {
    $app = Join-Path $fixtureRoot 'app'
    $install = Join-Path $fixtureRoot 'installation with spaces'
    $packs = Join-Path $fixtureRoot 'packs'
    New-Item -ItemType Directory -Path $install | Out-Null
    foreach ($backend in @('cpu', 'cuda', 'vulkan')) {
        $bin = Join-Path $app "lib/precompiled/$backend/bin"
        New-Item -ItemType Directory -Path $bin -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $bin 'llama.dll') -Value $backend
        Set-Content -LiteralPath (Join-Path $bin 'ggml.dll') -Value "ggml-$backend"
        foreach ($name in @('llama-common.dll', 'ggml-base.dll', 'ggml-cpu.dll')) {
            Set-Content -LiteralPath (Join-Path $bin $name) -Value $backend
        }
        if ($backend -eq 'cuda') {
            foreach ($name in @('ggml-cuda.dll', 'CUDA-EULA.txt', 'cudart64_13.dll', 'cublas64_13.dll', 'cublasLt64_13.dll')) {
                Set-Content -LiteralPath (Join-Path $bin $name) -Value $backend
            }
        }
        if ($backend -eq 'vulkan') {
            foreach ($name in @('ggml-vulkan.dll', 'vulkan-1.dll')) {
                Set-Content -LiteralPath (Join-Path $bin $name) -Value $backend
            }
        }
    }
    New-WindowsBackendManifest -AppDirectory $app | ConvertTo-Json -Depth 8 |
        Set-Content -LiteralPath (Join-Path $install 'BackendPacks.json') -Encoding UTF8
    $website = Join-Path $fixtureRoot 'website'
    & (Join-Path $scripts 'package_windows_backends.ps1') -LightDirectory $install -AppDirectory $app -OutputDirectory $packs -WebsiteDirectory $website -Backends Cpu,Cuda,Vulkan
    $buildId = (Get-FileHash -LiteralPath (Join-Path $install 'BackendPacks.json')).Hash.ToLowerInvariant()
    if (-not (Test-Path -LiteralPath (Join-Path $website "windows-x64/$buildId/aifilesorter-backends-windows-x64-cuda.zip"))) {
        throw 'Website staging must use the exact manifest fingerprint used by the app.'
    }
    $cpu = Join-Path $packs 'aifilesorter-backends-windows-x64-cpu.zip'
    & (Join-Path $scripts 'Install-LocalBackends.ps1') -Backend Cpu -Source $cpu -InstallDirectory $install
    # A reinstall replaces a whole directory, removing obsolete DLLs.
    Set-Content -LiteralPath (Join-Path $install 'lib/ggml/wocuda/stale.dll') -Value 'obsolete'
    & (Join-Path $scripts 'Install-LocalBackends.ps1') -Backend Cpu -Source $cpu -InstallDirectory $install
    if (Test-Path -LiteralPath (Join-Path $install 'lib/ggml/wocuda/stale.dll')) { throw 'Stale DLL retained.' }
    foreach ($backend in @('Cuda', 'Vulkan')) {
        $pack = Join-Path $packs "aifilesorter-backends-windows-x64-$($backend.ToLowerInvariant()).zip"
        & (Join-Path $scripts 'Install-LocalBackends.ps1') -Backend $backend -Source $pack -InstallDirectory $install
    }
    # Per-user release keys and maintenance staging exceed the classic MAX_PATH.
    $longInstall = Join-Path $fixtureRoot ('long-profile-' + ('x' * 80) + '\backends\' + $buildId + '\.backend-maintenance\staging\' + [guid]::NewGuid().ToString('N'))
    foreach ($attempt in @(1, 2)) {
        & (Join-Path $scripts 'Install-LocalBackends.ps1') -Backend Cpu -Source $cpu -InstallDirectory $longInstall -ManifestPath (Join-Path $install 'BackendPacks.json')
    }
    $longRuntime = '\\?\' + [IO.Path]::Combine([IO.Path]::GetFullPath($longInstall), 'lib\ggml\wocuda\llama.dll')
    if ([IO.File]::ReadAllText($longRuntime).Trim() -ne 'cpu') { throw 'Deep per-user staging failed.' }
    Assert-InstallRejected -Source $cpu -Backend Cuda
    Assert-InstallRejected -Source 'http://example.invalid/backend.zip'
    $lock = [IO.File]::Open((Join-Path $install 'backend-install.lock'), 'Open', 'ReadWrite', 'None')
    try { Assert-InstallRejected -Source $cpu } finally { $lock.Dispose() }
    $badChecksum = Join-Path $fixtureRoot 'bad-checksum.zip'
    Copy-Item -LiteralPath $cpu -Destination $badChecksum
    $archive = [IO.Compression.ZipFile]::Open($badChecksum, 'Update')
    try {
        $archive.GetEntry('wocuda/llama.dll').Delete()
        $writer = New-Object IO.StreamWriter($archive.CreateEntry('wocuda/llama.dll').Open())
        try { $writer.Write("bad`r`n") } finally { $writer.Dispose() }
    } finally { $archive.Dispose() }
    Assert-InstallRejected -Source $badChecksum
    foreach ($badEntry in @('wocuda/llama.dll', '../escaped.dll')) {
        $badPack = Join-Path $fixtureRoot 'bad.zip'
        $archive = [IO.Compression.ZipFile]::Open($badPack, 'Create')
        try {
            $writer = New-Object IO.StreamWriter($archive.CreateEntry($badEntry).Open())
            try { $writer.Write('bad') } finally { $writer.Dispose() }
        } finally { $archive.Dispose() }
        Assert-InstallRejected -Source $badPack
        Remove-Item -LiteralPath $badPack
    }
    if (Test-Path -LiteralPath (Join-Path $fixtureRoot 'escaped.dll')) { throw 'Archive escaped its destination.' }
    Write-Output 'Backend packs: CPU/GPU setup, reinstall, missing/corrupt/unsafe packs, HTTPS and installer locking passed.'
} finally {
    $resolvedFixture = [IO.Path]::GetFullPath($fixtureRoot)
    if (-not $resolvedFixture.StartsWith([IO.Path]::GetTempPath(), [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Cleanup target is outside the temporary directory.'
    }
    [IO.Directory]::Delete(('\\?\' + $resolvedFixture), $true)
}
