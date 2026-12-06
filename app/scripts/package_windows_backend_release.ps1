param(
    [Parameter(Mandatory)][string]$InstallerLightDirectory,
    [Parameter(Mandatory)][string]$PortableLightDirectory,
    [string]$AppDirectory,
    [string]$OutputDirectory
)

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $PSScriptRoot '../../../dist/ai-file-sorter/backend-packs'
}

$installerManifest = Join-Path $InstallerLightDirectory 'BackendPacks.json'
$portableManifest = Join-Path $PortableLightDirectory 'BackendPacks.json'
$buildId = (Get-FileHash -LiteralPath $installerManifest -Algorithm SHA256).Hash.ToLowerInvariant()
if ((Get-FileHash -LiteralPath $portableManifest -Algorithm SHA256).Hash -ne $buildId) {
    throw 'The Windows Light installer and portable builds have different backend manifests.'
}
$manifest = Get-Content -LiteralPath $installerManifest -Raw | ConvertFrom-Json
if ($manifest.schema_version -ne 1 -or $manifest.architecture -ne 'windows-x64') {
    throw 'The Light builds need a Windows x64 backend manifest.'
}

$architectureDirectory = (New-Item -ItemType Directory -Path (Join-Path $OutputDirectory 'windows-x64') -Force).FullName
$releaseDirectory = Join-Path $architectureDirectory $buildId
if (Test-Path -LiteralPath $releaseDirectory) {
    throw "Backend packs already exist for this build: $releaseDirectory"
}

$stagingDirectory = Join-Path $architectureDirectory ('.staging-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stagingDirectory | Out-Null
$backends = @('Cpu', 'Cuda', 'Vulkan')
try {
    & (Join-Path $PSScriptRoot 'package_windows_backends.ps1') `
        -LightDirectory $InstallerLightDirectory -AppDirectory $AppDirectory `
        -OutputDirectory $stagingDirectory -Backends $backends
    Rename-Item -LiteralPath $stagingDirectory -NewName $buildId
} finally {
    if (Test-Path -LiteralPath $stagingDirectory) {
        foreach ($backend in $backends) {
            $archive = Join-Path $stagingDirectory "aifilesorter-backends-windows-x64-$($backend.ToLowerInvariant()).zip"
            if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive }
        }
        [IO.Directory]::Delete($stagingDirectory)
    }
}
Write-Output "Created the Windows Light release packs in $releaseDirectory"
