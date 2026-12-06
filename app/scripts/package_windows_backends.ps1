param(
    [Parameter(Mandatory)][string]$LightDirectory,
    [string]$AppDirectory,
    [string]$OutputDirectory,
    [string]$WebsiteDirectory,
    [ValidateSet('Cpu', 'Cuda', 'Vulkan')][string[]]$Backends = @('Cpu')
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($AppDirectory)) { $AppDirectory = Split-Path -Parent $PSScriptRoot }
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) { $OutputDirectory = Join-Path $PSScriptRoot '../../../dist/ai-file-sorter/backend-packs' }
. (Join-Path $PSScriptRoot 'windows_backend_packs.ps1')
. (Join-Path $PSScriptRoot 'stage_windows_cuda_runtime.ps1')
$manifestPath = Join-Path $LightDirectory 'BackendPacks.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
$buildId = (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash.ToLowerInvariant()
$sources = Get-WindowsBackendSources -AppDirectory $AppDirectory
$mapping = @{ Cpu='wocuda'; Cuda='wcuda'; Vulkan='wvulkan' }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
foreach ($backend in $Backends | Select-Object -Unique) {
    $names = @('wocuda', $mapping[$backend]) | Select-Object -Unique
    $archivePath = Join-Path $OutputDirectory "aifilesorter-backends-windows-x64-$($backend.ToLowerInvariant()).zip"
    if (Test-Path -LiteralPath $archivePath) { throw "Output already exists: $archivePath" }
    $archive = [IO.Compression.ZipFile]::Open($archivePath, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($name in $names) {
            $files = $manifest.runtimes.$name
            if (-not $files) { throw "The Light build has no matching $name runtime metadata." }
            $required = @('llama.dll', 'llama-common.dll', 'ggml.dll', 'ggml-base.dll', 'ggml-cpu.dll')
            if ($name -eq 'wvulkan') { $required += @('ggml-vulkan.dll', 'vulkan-1.dll') }
            if ($name -eq 'wcuda') {
                $required += @('ggml-cuda.dll', 'CUDA-EULA.txt')
                $blasImports = @($files.name | Where-Object { $_ -match '^cublas64_\d+\.dll$' })
                if ($blasImports.Count -ne 1 -or -not (Get-WindowsCudaRuntimeSet -Directory $sources[$name] -Imports $blasImports)) {
                    throw 'CUDA packs require matching cudart, cuBLAS and cuBLASLt redistributables.'
                }
            }
            foreach ($fileName in $required) {
                if ($files.name -notcontains $fileName) { throw "Incomplete $name pack: missing $fileName" }
            }
            foreach ($file in $files) {
                $source = Join-Path $sources[$name] $file.name
                if ((Get-Item -LiteralPath $source).Length -ne $file.size -or
                    (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $file.sha256) {
                    throw "Runtime changed since the Light build was staged: $source"
                }
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $source, "$name/$($file.name)") | Out-Null
            }
        }
    } catch {
        $archive.Dispose()
        Remove-Item -LiteralPath $archivePath -Force
        throw
    } finally { $archive.Dispose() }
    Write-Output "Created $archivePath"
    if (-not [string]::IsNullOrWhiteSpace($WebsiteDirectory)) {
        $webRoot = Join-Path $WebsiteDirectory "windows-x64/$buildId"
        New-Item -ItemType Directory -Path $webRoot -Force | Out-Null
        $webArchive = Join-Path $webRoot ([IO.Path]::GetFileName($archivePath))
        if (Test-Path -LiteralPath $webArchive) {
            if ((Get-FileHash -LiteralPath $webArchive).Hash -ne (Get-FileHash -LiteralPath $archivePath).Hash) {
                throw "A different immutable backend archive already exists: $webArchive"
            }
        } else {
            Copy-Item -LiteralPath $archivePath -Destination $webArchive
        }
        Write-Output "Website path: windows-x64/$buildId/$($backend.ToLowerInvariant()).zip"
    }
}
