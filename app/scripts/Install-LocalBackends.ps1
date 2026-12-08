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

# Windows PowerShell's filesystem provider rejects long paths used by per-user
# maintenance staging. Use extended native paths with .NET file APIs instead.
function Get-BackendNativePath([string]$Path) {
    $absolute = [IO.Path]::GetFullPath($Path)
    if ($absolute.StartsWith('\\?\')) { return $absolute }
    if ($absolute.StartsWith('\\')) { return '\\?\UNC\' + $absolute.Substring(2) }
    return '\\?\' + $absolute
}
function Get-BackendFileHash([string]$Path) {
    $reader = [IO.File]::OpenRead($Path)
    $digest = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($digest.ComputeHash($reader)).Replace('-', '') }
    finally { $digest.Dispose(); $reader.Dispose() }
}
function Assert-BackendPath([string]$Path) {
    $current = [IO.Path]::GetFullPath($Path)
    while (-not [string]::IsNullOrEmpty($current)) {
        if ([IO.Directory]::Exists($current) -or [IO.File]::Exists($current)) {
            if ([IO.File]::GetAttributes($current) -band [IO.FileAttributes]::ReparsePoint) {
                throw "Backend paths must not contain symbolic links or junctions: $Path"
            }
        }
        $current = [IO.Path]::GetDirectoryName($current)
    }
}
function Remove-BackendTree([string]$Path) {
    $absolute = [IO.Path]::GetFullPath($Path)
    if (-not $absolute.StartsWith($nativeRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Backend cleanup is outside the installation: $Path"
    }
    Assert-BackendPath $absolute
    if ([IO.Directory]::Exists($absolute)) { [IO.Directory]::Delete($absolute, $true) }
}

$installRoot = [IO.Path]::GetFullPath($InstallDirectory)
$nativeRoot = Get-BackendNativePath $installRoot
if ([string]::IsNullOrWhiteSpace($ManifestPath)) { $ManifestPath = Join-Path $installRoot 'BackendPacks.json' }
$manifest = [IO.File]::ReadAllText((Get-BackendNativePath $ManifestPath)) | ConvertFrom-Json
if ($manifest.schema_version -ne 1 -or $manifest.architecture -ne 'windows-x64') {
    throw 'Unsupported backend manifest.'
}
$mapping = @{ Cpu='wocuda'; Cuda='wcuda'; Vulkan='wvulkan' }
$names = @('wocuda', $mapping[$Backend]) | Select-Object -Unique
$expected = @{}
foreach ($name in $names) {
    if (-not $manifest.runtimes.$name) { throw "This Light build has no matching $Backend pack metadata." }
    foreach ($file in $manifest.runtimes.$name) {
        if ($file.name -notmatch '^[A-Za-z0-9_.+-]+$' -or $file.name -in @('.', '..') -or $file.sha256 -notmatch '^[A-Fa-f0-9]{64}$') {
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
$runtimeRoot = [IO.Path]::Combine($nativeRoot, 'lib\ggml')
Assert-BackendPath $runtimeRoot
[IO.Directory]::CreateDirectory($runtimeRoot) | Out-Null
$lock = [IO.File]::Open([IO.Path]::Combine($nativeRoot, 'backend-install.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
$work = [IO.Path]::Combine($runtimeRoot, '.install-' + [guid]::NewGuid().ToString('N'))
foreach ($path in @($work) + @($names | ForEach-Object { [IO.Path]::Combine($runtimeRoot, $_) })) {
    if (-not [IO.Path]::GetFullPath($path).StartsWith($nativeRoot.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        $lock.Dispose()
        throw "Backend destination is outside the installation: $path"
    }
    Assert-BackendPath $path
}
$committed = New-Object 'System.Collections.Generic.List[string]'
$backups = New-Object 'System.Collections.Generic.List[string]'
$preserveWork = $false
$downloadPath = $null
try {
    [IO.Directory]::CreateDirectory($work) | Out-Null
    $archivePath = $Source
    $uri = $null
    if ([Uri]::TryCreate($Source, [UriKind]::Absolute, [ref]$uri) -and -not $uri.IsFile) {
        if ($uri.Scheme -ne 'https') { throw 'Backend downloads require an HTTPS URL.' }
        $downloadPath = [IO.Path]::GetTempFileName()
        $archivePath = $downloadPath
        Invoke-WebRequest -UseBasicParsing -Uri $uri -OutFile $archivePath
    }
    $archive = [IO.Compression.ZipFile]::OpenRead((Get-BackendNativePath $archivePath))
    try {
        $seen = @{}
        foreach ($entry in $archive.Entries) {
            $key = $entry.FullName
            $file = $expected[$key]
            if (-not $file -or $seen.ContainsKey($key) -or $entry.Length -ne $file.size) {
                throw "Unexpected or incomplete backend archive entry: $key"
            }
            $seen[$key] = $true
            $destination = [IO.Path]::Combine($work, $key.Replace('/', '\'))
            [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination)) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination)
            if ((Get-BackendFileHash $destination) -ne $file.sha256) {
                throw "Backend checksum mismatch: $key. Use the pack supplied with this Light build."
            }
        }
        if ($seen.Count -ne $expected.Count) { throw 'Backend archive is missing required files.' }
    } finally { $archive.Dispose() }

    # Publish only completely verified directories. Roll back earlier moves on failure.
    foreach ($name in $names) {
        $target = [IO.Path]::Combine($runtimeRoot, $name)
        if ([IO.Directory]::Exists($target)) {
            [IO.Directory]::Move($target, [IO.Path]::Combine($work, "previous-$name"))
            $backups.Add($name)
        }
        [IO.Directory]::Move([IO.Path]::Combine($work, $name), $target)
        $committed.Add($name)
    }
    Write-Output "$Backend backend installed. Restart AI File Sorter, then select or download a local model."
} catch {
    try {
        foreach ($name in $committed) { Remove-BackendTree ([IO.Path]::Combine($runtimeRoot, $name)) }
        foreach ($name in $backups) { [IO.Directory]::Move([IO.Path]::Combine($work, "previous-$name"), [IO.Path]::Combine($runtimeRoot, $name)) }
    } catch {
        $preserveWork = $true
        throw "Backend rollback failed. Previous runtimes are preserved under '$work': $_"
    }
    throw
} finally {
    try {
        if (-not $preserveWork) { Remove-BackendTree $work }
    } finally {
        if ($downloadPath) { [IO.File]::Delete($downloadPath) }
        $lock.Dispose()
    }
}
