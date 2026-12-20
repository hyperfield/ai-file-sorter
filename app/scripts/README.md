# Diagnostic Collection Scripts

This folder includes cross-platform scripts for collecting AI File Sorter diagnostics,
automatically redacting common sensitive data, and creating a zipped bundle to share.

## Scripts

- `collect_macos_diagnostics.sh` (macOS)
- `collect_linux_diagnostics.sh` (Linux)
- `collect_windows_diagnostics.ps1` (Windows PowerShell)
- `build_plugins_linux.sh` (Build Linux plugin targets)
- `build_plugins_macos.sh` (Build macOS plugin targets)
- `build_plugins_windows.ps1` (Build Windows plugin targets)
- `upload_plugins.py` (Upload prepared plugin payloads and merge the remote catalog)
- `package_deb.sh` (Build a Debian package that bundles the staged Linux runtime payloads)
- `create_rpm.sh` (Build an RPM package that bundles the staged Linux runtime payloads)
- `package_arch.sh` (Build a native Arch package with staged Linux runtimes and desktop integration)
- `stage_windows_msvc_runtime.ps1` (Internal helper for app-local x64 CRT/OpenMP deployment)
- `stage_vcpkg_runtime.cmake` (Internal CMake helper used by Windows test targets to copy config-specific vcpkg runtime DLLs beside the test executables)

## What they do

Each script:

1. Collects relevant app logs and platform crash/system logs.
2. Redacts common secrets and user-identifying paths from text-based files.
3. Produces a `*-redacted.zip` bundle for sharing.

## Collection window behavior

- Default: **latest-run mode**
  - Uses the newest app log file timestamp and collects around that window.
- Optional: **time-period mode**
  - You specify a duration such as `30m`, `1h`, `2h30m`, `1d`.

If no relevant app logs are found, scripts fall back to a recent window (typically 1 hour).

## macOS

Run from repo root:

```bash
./app/scripts/collect_macos_diagnostics.sh
./app/scripts/collect_macos_diagnostics.sh --time-period=1h
./app/scripts/collect_macos_diagnostics.sh --time-period=1h --open-output
```

Options:

- `--time-period=<duration>`
- `--output-dir=<path>`
- `--keep-raw`
- `--open-output`
- `-h`, `--help`

Main sources collected:

- `~/.cache/AIFileSorter/logs` (and `$XDG_CACHE_HOME/AIFileSorter/my_app/logs` if set)
- `~/Library/Logs/DiagnosticReports/*aifilesorter*`
- macOS unified logs (`log show`) filtered for AI File Sorter process/messages

## Linux

Run from repo root:

```bash
./app/scripts/collect_linux_diagnostics.sh
./app/scripts/collect_linux_diagnostics.sh --time-period=1h
./app/scripts/collect_linux_diagnostics.sh --time-period=1h --open-output
```

Options:

- `--time-period=<duration>`
- `--output-dir=<path>`
- `--keep-raw`
- `--open-output`
- `-h`, `--help`

Main sources collected:

- `~/.cache/AIFileSorter/logs` (and `$XDG_CACHE_HOME/AIFileSorter/my_app/logs` if set)
- `/var/crash` entries related to AI File Sorter (when available)
- `coredumpctl` output for `aifilesorter` (when available)
- `journalctl` entries for `aifilesorter` / `aifilesorter-bin` (when available)

## Windows (PowerShell)

Run from repo root in PowerShell:

```powershell
.\app\scripts\collect_windows_diagnostics.ps1
.\app\scripts\collect_windows_diagnostics.ps1 -TimePeriod 1h
.\app\scripts\collect_windows_diagnostics.ps1 -TimePeriod 1h -OpenOutput
```

Options:

- `-TimePeriod <duration>`
- `-OutputDir <path>`
- `-KeepRaw`
- `-OpenOutput`
- `-ShowHelp`

Main sources collected:

- `%APPDATA%\AIFileSorter\logs`
- `%LOCALAPPDATA%\CrashDumps`
- `%LOCALAPPDATA%\Microsoft\Windows\WER\ReportArchive` and `ReportQueue`
- Windows Application/System event entries matching AI File Sorter

## Output structure

Scripts write to your output directory (default desktop/home), with names like:

- `aifs-macos-diagnostics-YYYYMMDD_HHMMSS-redacted.zip`
- `aifs-linux-diagnostics-YYYYMMDD_HHMMSS-redacted.zip`
- `aifs-windows-diagnostics-YYYYMMDD_HHMMSS-redacted.zip`

Inside, the archive contains a `redacted/` folder with sanitized artifacts.

## Storage Plugin Payload

Storage plugin packages are produced by their own plugin repositories with the
shared SDK in `D:\projects\aifs-plugin-sdk`. This public app repository keeps
the host install/update/upload tooling, but it does not build commercial
connector packages.

Prepared payloads should still use the upload layout expected by
`upload_plugins.py`:

- `plugins/storage/catalog.json`
- `plugins/storage/<plugin>/<runtime>/manifest.json`
- `plugins/storage/<plugin>/<runtime>/*.aifsplugin`
- `plugins/storage/SHA256SUMS`

Each `.aifsplugin` archive must contain `plugin-signature.json` and
`plugin-signature.sig`; private signing keys must stay outside this repository.

## Plugin Build Scripts

The plugin build scripts read their target list from:

- `app/scripts/plugin_build_targets.tsv`

Each plugin entry includes:

- internal plugin ID
- display name
- CMake target name
- output stem
- supported OS list

Examples:

```bash
./app/scripts/build_plugins_linux.sh --list
./app/scripts/build_plugins_linux.sh
./app/scripts/build_plugins_linux.sh --plugins=plugin_id
./app/scripts/build_plugins_linux.sh --interactive

./app/scripts/build_plugins_macos.sh --list
./app/scripts/build_plugins_macos.sh --interactive
```

```powershell
.\app\scripts\build_plugins_windows.ps1 -List
.\app\scripts\build_plugins_windows.ps1
.\app\scripts\build_plugins_windows.ps1 -Plugins plugin_id
.\app\scripts\build_plugins_windows.ps1 -Interactive
```

Behavior:

- default: build all plugin targets supported on the current OS
- `--list` / `-List`: list available plugin IDs for that OS
- `--plugins=...` / `-Plugins ...`: build only the requested plugin IDs
- `--interactive` / `-Interactive`: choose plugins interactively; all are selected by default

## Plugin Upload Script

To upload prepared plugin payloads from the local `plugins/` root to a remote static server tree:

```bash
python3 ./app/scripts/upload_plugins.py \
  --base-url=https://downloads.example.com/aifilesorter/plugins \
  --remote-dir=user@host:/var/www/downloads/aifilesorter/plugins
```

The uploader now treats `plugins/` as the root and handles category subtrees such as:

- `plugins/storage/...`
- `plugins/other-category/...`

Each category is expected to contain its own:

- `catalog.json`
- `SHA256SUMS`
- per-plugin runtime subdirectories containing `manifest.json`
- `.aifsplugin` archives inside those runtime subdirectories

For example, if your local payload is generated under `plugins/storage`, you can upload with:

```bash
python3 ./app/scripts/upload_plugins.py \
  --base-url=https://filesorter.app/download/plugins \
  --remote-dir=user@filesorter.app:/home/webforce/filesorter_web/download/plugins \
  --dry-run
```

Useful options:

- `--list` to show prepared plugin IDs in the local payload
- `--plugins=...` to upload only selected plugin IDs
- plugin selection accepts:
  - `plugin_id` to upload all prepared runtime variants for that plugin
  - `category/plugin_id` to upload all prepared runtime variants in that category
  - `category/plugin_id/runtime` to upload one specific runtime variant
- `--interactive` to choose which prepared plugins to upload
- `--assume-empty-remote` for first-time publication
- `--dry-run` to preview the `rsync` upload
- `--allow-downgrade` to permit uploading an older version over a newer remote one
- `--force-same-version` to republish the same version when the package hash differs

What it verifies before upload:

- local manifest/package presence
- archive SHA-256 matches the manifest
- archive contains `manifest.json`, `plugin-signature.json`, `plugin-signature.sig`,
  the plugin entry point, and package paths
- signed file-list hashes match every non-signature payload file
- local build artifact exists for matching current-runtime plugin packages
- remote public catalog/manifest version and package hash, when available

What it updates on the remote:

- selected plugin `manifest.json`
- selected plugin `.aifsplugin` archives
- merged per-category `catalog.json`
- merged per-category `SHA256SUMS`

## Redaction notes

Redaction is best-effort and targets common sensitive patterns:

- User home paths and usernames in paths
- Authorization bearer tokens
- URL query secrets such as `key`, `api_key`, `token`, etc.
- Common API key patterns (`sk-...`, `AIza...`)

You can keep raw files with `--keep-raw` / `-KeepRaw` for local inspection,
but only share the redacted zip by default.

Windows local-runtime builds use `AI_FILE_SORTER_DIST_DIR/windows/runtimes/<backend>`
when that environment variable is set, otherwise `../dist/ai-file-sorter/windows/runtimes`
relative to the repository. CPU, CPU/BLAS, Vulkan, Vulkan/BLAS and CUDA have distinct
build directories. These builds require common/multimodal libraries and disable
optional server, UI, tools, examples and tests.
