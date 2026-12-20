$ErrorActionPreference = 'Stop'
$scriptPath = Join-Path $PSScriptRoot '../app/scripts/build_llama_windows.ps1'
$tokens = $null
$errors = $null
$tree = [Management.Automation.Language.Parser]::ParseFile($scriptPath, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Runtime build script could not be parsed.' }
foreach ($name in @('Get-LlamaBuildVariantId', 'Get-LlamaBuildDirectory', 'Get-LlamaRuntimeCMakeOptions')) {
    $function = $tree.Find({ param($node)
        $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $name
    }, $true)
    if (-not $function) { throw "Runtime build function is missing: $name" }
    Invoke-Expression $function.Extent.Text
}
$options = @(Get-LlamaRuntimeCMakeOptions)
foreach ($name in @('COMMON', 'MTMD')) {
    if ($options -notcontains "-DLLAMA_BUILD_$name=ON") { throw "The required runtime component $name is disabled." }
}
foreach ($name in @('TOOLS', 'TESTS', 'EXAMPLES', 'SERVER', 'APP', 'UI')) {
    if ($options -notcontains "-DLLAMA_BUILD_$name=OFF") { throw "Runtime builds still require optional $name assets." }
}
$previousDist = $env:AI_FILE_SORTER_DIST_DIR
try {
    $env:AI_FILE_SORTER_DIST_DIR = Join-Path ([IO.Path]::GetTempPath()) ('aifs-dist-' + [Guid]::NewGuid().ToString('N'))
    $paths = @()
    foreach ($variant in @('cpu', 'cpu-blas', 'vulkan', 'vulkan-blas', 'cuda')) {
        $useCuda = if ($variant -eq 'cuda') { 'ON' } else { 'OFF' }
        $useVulkan = if ($variant.StartsWith('vulkan')) { 'ON' } else { 'OFF' }
        $enableBlas = $variant.EndsWith('-blas')
        $path = [IO.Path]::GetFullPath((Get-LlamaBuildDirectory -LlamaRoot (Join-Path $env:AI_FILE_SORTER_DIST_DIR 'source/app/include/external/llama.cpp')))
        $root = [IO.Path]::GetFullPath($env:AI_FILE_SORTER_DIST_DIR).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
        if (-not $path.StartsWith($root, [StringComparison]::OrdinalIgnoreCase) -or $paths -contains $path) {
            throw "Runtime build directories escaped the dist root or collide: $variant"
        }
        $paths += $path
    }
} finally {
    $env:AI_FILE_SORTER_DIST_DIR = $previousDist
}
Write-Output 'Windows runtime build: model-free library configuration and isolated backend build directories passed.'
