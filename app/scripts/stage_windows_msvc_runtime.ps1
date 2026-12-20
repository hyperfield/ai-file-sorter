function Copy-WindowsMsvcRuntime {
    param(
        [Parameter(Mandatory = $true)][string]$RuntimeDirectory,
        [Parameter(Mandatory = $true)][string]$VisualStudioRoot
    )

    $redistRoot = Join-Path $VisualStudioRoot 'VC/Redist/MSVC'
    $version = Get-ChildItem -LiteralPath $redistRoot -Directory -ErrorAction Stop |
        Where-Object { $_.Name -match '^\d+(\.\d+)+$' } |
        Sort-Object -Property @{ Expression = { [version]$_.Name }; Descending = $true } |
        Select-Object -First 1
    if (-not $version) { throw "No MSVC redistributables found under '$redistRoot'." }

    $architectureRoot = Join-Path $version.FullName 'x64'
    $crt = Get-ChildItem -LiteralPath $architectureRoot -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
    $openmp = Get-ChildItem -LiteralPath $architectureRoot -Directory -Filter 'Microsoft.VC*.OpenMP' | Select-Object -First 1
    if (-not $crt -or -not $openmp) { throw "Incomplete x64 CRT/OpenMP redistributables under '$architectureRoot'." }

    $crtDlls = @(Get-ChildItem -LiteralPath $crt.FullName -File -Filter '*.dll')
    $openmpDlls = @(Get-ChildItem -LiteralPath $openmp.FullName -File -Filter 'vcomp*.dll')
    if (-not ($crtDlls.Name -like 'vcruntime*.dll') -or -not ($crtDlls.Name -like 'msvcp*.dll') -or $openmpDlls.Count -eq 0) {
        throw "Incomplete x64 CRT/OpenMP DLLs under '$architectureRoot'."
    }
    New-Item -ItemType Directory -Path $RuntimeDirectory -Force | Out-Null
    foreach ($dll in @($crtDlls) + @($openmpDlls)) {
        Copy-Item -LiteralPath $dll.FullName -Destination $RuntimeDirectory -Force
    }
}
