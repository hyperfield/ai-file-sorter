$ErrorActionPreference = 'Stop'
$buildScript = Join-Path $PSScriptRoot '../app/build_windows.ps1'
$tokens = $null
$parseErrors = $null
$tree = [Management.Automation.Language.Parser]::ParseFile($buildScript, [ref]$tokens, [ref]$parseErrors)
if ($parseErrors.Count) { throw 'Windows build script could not be parsed.' }
$definition = $tree.Find({ param($node)
    $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-ConfigureArguments'
}, $true)
if (-not $definition) { throw 'Windows build configure function is missing.' }
Invoke-Expression $definition.Extent.Text
$resolver = $tree.Find({ param($node)
    $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Resolve-WindowsBuildVariants'
}, $true)
if (-not $resolver) { throw 'Windows build variant resolver is missing.' }
Invoke-Expression $resolver.Extent.Text

$appDir = Join-Path ([IO.Path]::GetTempPath()) 'aifs-build-options'
$sharedVcpkgInstalledDir = Join-Path $appDir 'dependencies'
$Configuration = 'Release'
$FolderStructurePluginPublicKeys = ''
$StoragePluginPublicKeys = ''
$PluginEntitlementPublicKeys = ''
$EnablePluginEntitlementDevBypass = $false
$variantAssignment = $tree.Find({ param($node)
    $node -is [Management.Automation.Language.AssignmentStatementAst] -and
    $node.Left.Extent.Text -eq '$variantDefinitions'
}, $true)
if (-not $variantAssignment) { throw 'Windows build variants are missing.' }
Invoke-Expression $variantAssignment.Extent.Text
$variant = $variantDefinitions.Standard
$cases = @(
    @{ Tests=$true; Live=$true },
    @{ Tests=$true; Live=$false },
    @{ Tests=$false; Live=$false }
)
foreach ($Generator in @('Ninja', 'Visual Studio 18 2026')) {
    foreach ($case in $cases) {
        $enableTests = [bool]$case.Tests
        $enableLive = [bool]$case.Live
        $arguments = Get-ConfigureArguments -Variant $variant -ToolchainFile 'toolchain.cmake' `
            -EnableTests:$enableTests -EnableLiveLlmTests:$enableLive -CMakeMajor 4 -CMakeMinor 3
        $tests = if ($case.Tests) { 'ON' } else { 'OFF' }
        $live = if ($case.Live) { 'ON' } else { 'OFF' }
        if ($arguments -notcontains "-DAI_FILE_SORTER_BUILD_TESTS=$tests") {
            throw "Missing explicit test state $tests for $Generator. Cached test settings could survive."
        }
        if ($arguments -notcontains "-DAI_FILE_SORTER_ENABLE_LIVE_LLM_TESTS=$live") {
            throw "Missing explicit live-test state $live for $Generator."
        }
        if ($arguments -notcontains '-DAI_FILE_SORTER_LIGHT=OFF') {
            throw 'Normal builds must explicitly clear the Light setting.'
        }
    }
    $profiles = @(Resolve-WindowsBuildVariants -Names @('Standard', 'Standalone'))
    $profiles += @(Resolve-WindowsBuildVariants -Names @('Standard', 'Standalone') -Light)
    $profiles += @(Resolve-WindowsBuildVariants -Names @('MsStore'))
    foreach ($buildVariant in $profiles) {
        $arguments = Get-ConfigureArguments -Variant $buildVariant -ToolchainFile 'toolchain.cmake' -CMakeMajor 4 -CMakeMinor 3
        $light = if ($buildVariant.Light) { 'ON' } else { 'OFF' }
        if ($arguments -notcontains "-DAI_FILE_SORTER_LIGHT=$light") {
            throw "Incorrect Light runtime packaging for $($buildVariant.Name)."
        }
        if ($arguments -notcontains "-DAI_FILE_SORTER_WINDOWS_PACKAGE_KIND=$($buildVariant.PackageKind)") {
            throw "Incorrect packaging target for $($buildVariant.Name)."
        }
        $original = $variantDefinitions[$buildVariant.Name]
        if ($buildVariant.PackageKind -ne $original.PackageKind) {
            throw 'Light must preserve the selected packaging target.'
        }
        $expectedUpdateMode = if ($buildVariant.Light) { 'NOTIFY_ONLY' } else { $original.UpdateMode }
        if ($buildVariant.UpdateMode -ne $expectedUpdateMode) {
            throw 'Light must retain notification-only updates until dedicated release installers are available.'
        }
        $expectedDirectory = $original.BuildDir + $(if ($buildVariant.Light) { '-light' } else { '' })
        if ($buildVariant.BuildDir -ne $expectedDirectory) { throw 'Light builds must use isolated output directories.' }
    }
    $rejected = $false
    try { Resolve-WindowsBuildVariants -Names @('MsStore') -Light | Out-Null }
    catch { $rejected = $true }
    if (-not $rejected) {
        throw 'Light must reject incompatible Windows variants.'
    }
}
Write-Output 'Windows build options: explicit test ON/OFF states passed for Ninja and Visual Studio.'
