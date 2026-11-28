<#
.SYNOPSIS
Adds a matching local inference pack to an AI File Sorter Light installation.
.EXAMPLE
.\Install-LocalBackends.ps1 -Backend Cpu -Source C:\Downloads\aifilesorter-backends-windows-x64-cpu.zip
.EXAMPLE
.\Install-LocalBackends.ps1 -Backend Cuda -Source https://example.com/backend-pack.zip
#>
param(
    [Parameter(Mandatory)][ValidateSet('Cpu', 'Cuda', 'Vulkan')][string]$Backend,
    [Parameter(Mandatory)][string]$Source,
    [string]$InstallDirectory,
    [string]$ManifestPath,
    [int]$AllowRunningProcessId = 0
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($InstallDirectory)) { $InstallDirectory = $PSScriptRoot }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$installRoot = [IO.Path]::GetFullPath($InstallDirectory)
if ([string]::IsNullOrWhiteSpace($ManifestPath)) { $ManifestPath = Join-Path $installRoot 'BackendPacks.json' }
$manifest = Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json
if ($manifest.schema_version -ne 1 -or $manifest.architecture -ne 'windows-x64') {
    throw 'Unsupported backend manifest.'
}
$mapping = @{ Cpu='wocuda'; Cuda='wcuda'; Vulkan='wvulkan' }
$names = @('wocuda', $mapping[$Backend]) | Select-Object -Unique
$expected = @{}
foreach ($name in $names) {
    if (-not $manifest.runtimes.$name) { throw "This Light build has no matching $Backend pack metadata." }
    foreach ($file in $manifest.runtimes.$name) {
        if ($file.name -notmatch '^[A-Za-z0-9_.+-]+$' -or $file.sha256 -notmatch '^[A-Fa-f0-9]{64}$') {
            throw 'Invalid backend manifest entry.'
        }
        $expected["$name/$($file.name)"] = $file
    }
}
foreach ($process in Get-Process -Name 'aifilesorter*' -ErrorAction SilentlyContinue) {
    if ($process.Id -ne $AllowRunningProcessId -and $process.Path -and [IO.Path]::GetDirectoryName($process.Path) -eq $installRoot) {
        throw 'Close AI File Sorter before installing backends.'
    }
}
$runtimeRoot = Join-Path $installRoot 'lib/ggml'
New-Item -ItemType Directory -Path $runtimeRoot -Force | Out-Null
$lock = [IO.File]::Open((Join-Path $installRoot 'backend-install.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
$work = Join-Path $runtimeRoot ('.install-' + [guid]::NewGuid().ToString('N'))
foreach ($path in @($work) + @($names | ForEach-Object { Join-Path $runtimeRoot $_ })) {
    if (-not [IO.Path]::GetFullPath($path).StartsWith($installRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        $lock.Dispose()
        throw "Backend destination is outside the installation: $path"
    }
}
$committed = New-Object 'System.Collections.Generic.List[string]'
$backups = New-Object 'System.Collections.Generic.List[string]'
$preserveWork = $false
try {
    New-Item -ItemType Directory -Path $work | Out-Null
    $archivePath = $Source
    $uri = $null
    if ([Uri]::TryCreate($Source, [UriKind]::Absolute, [ref]$uri) -and -not $uri.IsFile) {
        if ($uri.Scheme -ne 'https') { throw 'Backend downloads require an HTTPS URL.' }
        $archivePath = Join-Path $work 'download.zip'
        Invoke-WebRequest -UseBasicParsing -Uri $uri -OutFile $archivePath
    }
    $archive = [IO.Compression.ZipFile]::OpenRead([IO.Path]::GetFullPath($archivePath))
    try {
        $seen = @{}
        foreach ($entry in $archive.Entries) {
            $key = $entry.FullName
            $file = $expected[$key]
            if (-not $file -or $seen.ContainsKey($key) -or $entry.Length -ne $file.size) {
                throw "Unexpected or incomplete backend archive entry: $key"
            }
            $seen[$key] = $true
            $destination = Join-Path $work $key
            New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination)
            if ((Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $file.sha256) {
                throw "Backend checksum mismatch: $key. Use the pack supplied with this Light build."
            }
        }
        if ($seen.Count -ne $expected.Count) { throw 'Backend archive is missing required files.' }
    } finally { $archive.Dispose() }

    # Publish only completely verified directories. Roll back earlier moves on failure.
    foreach ($name in $names) {
        $target = Join-Path $runtimeRoot $name
        if (Test-Path -LiteralPath $target) {
            Move-Item -LiteralPath $target -Destination (Join-Path $work "previous-$name")
            $backups.Add($name)
        }
        Move-Item -LiteralPath (Join-Path $work $name) -Destination $target
        $committed.Add($name)
    }
    Write-Output "$Backend backend installed. Restart AI File Sorter, then select or download a local model."
} catch {
    try {
        foreach ($name in $committed) { Remove-Item -LiteralPath (Join-Path $runtimeRoot $name) -Recurse -Force }
        foreach ($name in $backups) { Move-Item -LiteralPath (Join-Path $work "previous-$name") -Destination (Join-Path $runtimeRoot $name) }
    } catch {
        $preserveWork = $true
        throw "Backend rollback failed. Previous runtimes are preserved under '$work': $_"
    }
    throw
} finally {
    try {
        if (-not $preserveWork -and (Test-Path -LiteralPath $work)) { Remove-Item -LiteralPath $work -Recurse -Force }
    } finally { $lock.Dispose() }
}
