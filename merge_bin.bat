@echo off
setlocal EnableExtensions

set "PROJECT_DIR=%~dp0"
set "BUILD_DIR=%PROJECT_DIR%build"
set "FLASHER_ARGS=%BUILD_DIR%\flasher_args.json"

if "%~1"=="" (
    set "OUTPUT_FILE=%PROJECT_DIR%bin\merged-binary.bin"
) else (
    set "OUTPUT_FILE=%~f1"
)

if not exist "%FLASHER_ARGS%" (
    echo [ERROR] Build metadata not found: "%FLASHER_ARGS%"
    echo         Run the ESP-IDF build before merging binaries.
    exit /b 1
)

set "MERGE_BUILD_DIR=%BUILD_DIR%"
set "MERGE_FLASHER_ARGS=%FLASHER_ARGS%"
set "MERGE_OUTPUT_FILE=%OUTPUT_FILE%"

powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -Command ^
    "$ErrorActionPreference = 'Stop';" ^
    "$tool = $null;" ^
    "$command = Get-Command esptool.exe -ErrorAction SilentlyContinue;" ^
    "if ($command) { $tool = $command.Source };" ^
    "if (-not $tool -and $env:IDF_PYTHON_ENV_PATH) { $candidate = Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts\esptool.exe'; if (Test-Path -LiteralPath $candidate) { $tool = $candidate } };" ^
    "$roots = @($env:IDF_TOOLS_PATH, (Join-Path $env:USERPROFILE '.espressif')) | Where-Object { $_ -and (Test-Path -LiteralPath $_) };" ^
    "if (-not $tool) { $tool = $roots | ForEach-Object { Get-ChildItem -LiteralPath (Join-Path $_ 'python_env') -Filter esptool.exe -File -Recurse -ErrorAction SilentlyContinue } | Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName };" ^
    "if (-not $tool) { throw 'esptool.exe was not found. Export the ESP-IDF environment first.' };" ^
    "$config = Get-Content -Raw -LiteralPath $env:MERGE_FLASHER_ARGS | ConvertFrom-Json;" ^
    "$outputDir = Split-Path -Parent $env:MERGE_OUTPUT_FILE;" ^
    "if (-not (Test-Path -LiteralPath $outputDir)) { New-Item -ItemType Directory -Path $outputDir -Force | Out-Null };" ^
    "$helpText = & $tool --help 2>&1 | Out-String;" ^
    "$mergeCommand = if ($helpText -match '\bmerge_bin\b') { 'merge_bin' } else { 'merge-bin' };" ^
    "$arguments = @('--chip', [string]$config.extra_esptool_args.chip, $mergeCommand, '--output', $env:MERGE_OUTPUT_FILE);" ^
    "$arguments += @($config.write_flash_args | ForEach-Object { [string]$_ });" ^
    "$files = $config.flash_files.PSObject.Properties | Sort-Object { [Convert]::ToInt64($_.Name.Substring(2), 16) };" ^
    "foreach ($file in $files) { $path = Join-Path $env:MERGE_BUILD_DIR ([string]$file.Value); if (-not (Test-Path -LiteralPath $path)) { throw ('Required binary not found: ' + $path) }; $arguments += @([string]$file.Name, $path) };" ^
    "Write-Host ('[INFO] Using: ' + $tool);" ^
    "Write-Host ('[INFO] Output: ' + $env:MERGE_OUTPUT_FILE);" ^
    "& $tool @arguments;" ^
    "if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE };" ^
    "$result = Get-Item -LiteralPath $env:MERGE_OUTPUT_FILE;" ^
    "Write-Host ('[OK] Merged binary created: {0} bytes' -f $result.Length)"

if errorlevel 1 (
    echo [ERROR] Binary merge failed.
    exit /b 1
)

echo [OK] Done.
exit /b 0
