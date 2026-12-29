# Changelog

## [Unreleased]

- Undo an earlier sort from **Edit → Rename and categorization history…**. Pick a run, select the files you want to put back and choose **Preview undo…** to see which moves are ready and what's blocking the others. This works for individual local files and renames recorded with this update.
- Retry a partial undo after freeing an occupied filename. The app remembers which files it already restored, even after a restart.
- Undo now checks file identity, size and modification time by default, so it can skip reading the full contents of local files. For extra protection, turn on **Settings → Verify file contents for undo (slow)** before sorting.
- Sort scanned PDFs and get filename suggestions with **Analyze document files by content**. The app automatically reads scanned pages with local text recognition and uses embedded text where available.
- Preview and analyze TIFF and BigTIFF images directly. For multipage files, picture analysis uses the first full-size page and preserves all pages.
- If an update download is interrupted, retry it in the app. The download can resume where it stopped if the server supports it.
- Fixed a problem where a rename could go ahead after another file took the suggested name. The app now skips that rename and keeps both files.

## [2.1.2] - 2026-12-07

- Find and manage all plugins from **Plugins → Manage plugins**, with separate tabs for folder structure and storage plugins.
- Use **Get It** to open a plugin's purchase page, then activate your **Cloud Folder Tools** license and install the plugin from the app.
- Fixed plugin license activation and installation in macOS packages.

## [2.1.1] - 2026-12-07

- Activate your **Cloud Folder Tools** license from the app before installing the plugin.
- Install future updates directly from the Windows **Light Installer** edition. Light Portable links to its own download.
- Improved File Explorer tasks on Windows. Fixed progress getting stuck and made it clearer when Light needs local model setup.

## [2.1.0] - 2026-12-06

- Get started with the smaller **Light** edition on Windows, macOS, and Linux. Connect to an AI service or use guided setup to run AI models on your computer.
- Sort files in locally synced Dropbox folders on Windows, macOS, and Linux with **Cloud Folder Tools**, which also supports OneDrive.
- Move files between drives more reliably. Undo offers better protection for files edited after a move in a synced folder.
- Keep using activated plugins on the same computer without periodic online license checks.
- Improved handling of non-English filenames on Windows.

## [2.0.0] - 2026-11-19

- Sort files into your existing folder structure by default, or choose to create category folders. Choose a separate destination, see why a folder was suggested, and decide whether new folders may be added.
- Improved folder choices and filename suggestions, including more consistent results when reusing earlier suggestions or limiting categories with a whitelist.
- Keep numbered folders in order when adding new ones, including the first folder in an empty range and new folders in large Johnny.Decimal-style archives.
- Get a clear warning when a destination contains folders more than eight levels deep, with guidance on choosing a more specific destination.
- Clearer sorting and renaming options, with more consistent file-type filters, subfolder scanning, and saved preferences.
- Create starter folder layouts, including a broader Downloads layout, and choose the language of new folder names separately from your category language.
- Add optional Johnny.Decimal plugins for numbered folders, archive indexes, and checks for problems in an archive's structure. Some plugins require a separate license.
- Use **Qwen3.5 4B** by default for local text and image analysis, with simpler model lists. Gemma models remain available. Existing Mistral 7B setups still work, although new Mistral downloads are no longer offered.
- Fixed custom AI connections, including local LM Studio and Ollama servers, being blocked by an unrelated internet connection check.
- Analyze images through OpenAI-compatible connections, including local servers, without downloading a separate image model. You are asked to confirm image uploads when enabling this option.
- Choose separate filename lengths for images and documents, from 3 to 6 words, in **Sorting rules...**.
- Analyze larger and complex documents more reliably, and keep completed sorting suggestions when content analysis is unavailable.
- Compare downloaded AI models in the system compatibility check, keep the results, and retry individual tests without starting over.
- Added European Portuguese, Polish, Russian, and Ukrainian interface translations, including Help and release notes, bringing the total to 19 interface languages.
- Work with the new sorting settings and destination previews in **AI File Sorter for File Explorer 1.1.0**, with clearer progress and error reporting for Explorer tasks and automated runs.
- Storage integrations, including OneDrive support, now use separately installed, verified plugins.
- Improved cancellation, handling of non-English filenames, editing suggested changes, and undo reliability. Rename suggestions now follow the active content-analysis settings more consistently.
- More reliable Windows startup when the available Vulkan runtime is incompatible, with CPU fallback. Improved Linux installation and startup for CPU and graphics-card builds.
- Improved macOS menu icons, graphics-card detection, and image-analysis stability. **macOS 26.0 or later is now required.**

## [1.9.2] - 2026-08-14

- Fixed a Windows startup crash in Qt GUI theme refresh handling by preventing recursive palette-triggered stylesheet updates.

## [1.9.1] - 2026-08-06

- Fixed bundled Windows local-LLM runtime builds so the packaged GGML libraries run on generic SSE4.2-capable x64 CPUs instead of requiring AVX2.
- Fixed embedded CA bundle staging for packaged and Microsoft Store builds by writing the certificate bundle under writable app data instead of the read-only install directory.

## [1.9.0] - 2026-08-05

- Added smart branching category whitelists: each main category can now define its own allowed subcategories, large/smart whitelists are reduced to relevant prompt candidates when needed, and invalid category/subcategory pairs are corrected after parsing.
- Improved the whitelist editor with clearer top-level category, global subcategory, and category-specific subcategory sections. Global and category-specific subcategory modes are mutually exclusive so a whitelist has one clear constraint style.
- Added file preview support to the Categorization Review dialog.
- Added headless Explorer review gating so context-menu jobs can prepare saved review plans without moving or renaming files until explicitly approved.
- The More Refined categorization mode is now less tied to broad fixed categories like Documents or Images, so it can choose a more specific top-level category when that fits the file better.
- Added structured project-folder protection for recursive scans. The scanner now skips recognized Unity, Unreal, Godot, Blender, Git, and common source-code project roots to avoid moving files that depend on project-relative paths or metadata.
- Improved accessibility by adding screen-reader labels for main-window controls and progress announcements during analysis.
- Added custom visual model support and configurable model storage in the LLM selection flow. Custom local GGUF entries can now supply a matching MMProj file for image analysis, and built-in local/visual downloads can share the configured model storage location.
- Improved local backend/runtime handling.
- Improved source-build and release packaging flows.
- Miscellaneous bug fixes and improvements.

## [1.8.0] - 2026-05-10

- Added backend status indicator to the status bar.
- The app now runs as a single instance - opening it again brings the existing window to the front instead of starting a second copy.
- Restored the app launcher for the non-Microsoft Store versions of the app and improved GPU selection, now preferring CUDA over Vulkan when both are available.
- Improved local GPU startup and local visual model handling for better reliability and compatibility.
- Added Gemma 3 4B IT and set it as the default visual model.
- Added Gemma 3 4B IT and Gemma 1.1 7B as built-in local categorization model choices, replacing LLaMa 3B.
- Improved image categorization quality and consistency by preserving image descriptions, using richer prompt context, adding special handling for screenshots and UI captures, and reducing drift between category labels.
- Improved image analysis stability, fallback behavior, and model-download validation.
- Added options to clear categorization and app caches, including a deeper reset of stored categorization state.
- Added local learning from your review decisions to improve future suggestions.
- Added localized Quick Start help, an FAQ link, and additional interface languages including Hindi, Swedish, Icelandic, Norwegian, Finnish, Danish, and Simplified Chinese.
- Expanded category-language support and made the **Settings → Category language** menu model-aware: Gemma 3 4B and custom local models expose the full app-supported list, while smaller built-in local models now show only their supported languages.
- Local Gemma 3 4B text categorization now reuses the already-downloaded visual Gemma 3 text model when applicable.

## [1.7.3] - 2026-03-22

- Non-English categorization is now more reliable: files are categorized canonically in English first, then translated into the selected category language, with localized labels persisted separately from the canonical taxonomy/cache.
- App updates now support separate update streams for Windows, macOS, and Linux, while still accepting the legacy single-stream manifest format for newer clients.
- Windows feeds can now provide a direct installer URL plus SHA-256 checksum so the app can download the installer, show download progress, verify its integrity, and launch it after confirmation.
- The UI translation system was migrated fully to Qt `.ts` / `.qm` catalogs.
- Local categorization with local LLMs is now more robust: prompt budgeting, output sanitization, and category/subcategory parsing were hardened so verbose or oddly formatted replies no longer cause widespread invalid categorization failures.
- Recursive scans now tolerate unreadable subfolders and other filesystem errors instead of aborting the overall run.
- Cached category labels are sanitized more aggressively to avoid malformed UTF-8 data breaking later categorization or display.
- macOS local-LLM packaging/runtime handling was hardened: bundled llama/ggml dylibs are now relocatable, and the app no longer falls back to conflicting system/Homebrew ggml libraries during backend loading.
- Linux/macOS build and packaging flows were improved, including staged PDFium runtime files, better Debian package dependencies, CPU/CUDA/Vulkan Debian package variants, and improved Homebrew MediaInfo detection on macOS source builds.
- Added cross-platform diagnostics collection scripts for Linux, macOS, and Windows.
- Misc improvements.
- Misc bug fixes.

## [1.7.0] - 2026-03-08

- Progress dialog redesigned into a stage-based table view with explicit stages for Image analysis, Document analysis, and Categorization.
- Added an image analysis option to append image creation dates (if available) to category names.
- Added optional audio/video metadata-based filename suggestions for supported media files. When enabled, AI File Sorter can use embedded tags (such as ID3, Vorbis comments, and MP4-style metadata) to propose normalized names like `year_artist_album_title.ext` during review.
- Bug fixes.

## [1.6.1] - 2026-02-06

- Local text LLM now prompts to switch to CPU when GPU initialization or inference fails.

## [1.6.0] - 2026-02-04

- Added document content analysis (text LLM) with rename-only/document-only options and optional creation-date suffixes for categories. Supported document formats include PDF, DOCX, XLSX, PPTX, ODT, ODS, and ODP (plus common text formats).
- Local 3B model download now defaults to Q4 for better GPU compatibility. The legacy Local 3B Q8 is still selectable when an existing download is found.
- Improved the LLM selection dialog latency.
- Added custom API endpoints to the Select LLM dialog. Custom endpoints accept base URLs or full /chat/completions endpoints, with optional API keys for local servers.
- LLM-derived categorizations and rename suggestions are now saved as you go, so progress isn't lost if the app closes unexpectedly.
- Image analysis now falls back (with a user prompt) to CPU if the GPU has insufficient available memory.
- Review dialog now lets you select highlighted rows and bulk edit their categories.
- Review dialog is now scrollable on smaller screens so action buttons stay visible.
- Improved subcategory consistency by merging labels that only differ by generic suffixes (e.g., “files”).
- Added a system compatibility check (benchmarking) to determine the most suitable LLM for your system.
- Added Korean as an interface language.
- macOS builds now include variant `make` targets for Apple Silicon (M1 / M2-M5) and Intel outputs, plus improved arch-aware llama.cpp builds.
- UI, stability, persistence, and usability improvements.

## [1.5.0] - 2026-01-11

- Added content analysis for picture files via LLaVA (visual LLM), with separate model + mmproj downloads in the Select LLM dialog.
- Added image analysis options in the main window (analyze images, offer rename suggestions, rename-only mode).
- Added an image-only processing toggle to focus runs on supported picture files and disable standard categorization controls.
- Added document content analysis (text LLM) with rename-only/document-only modes and optional creation-date suffixes for categories.
- Added support for document formats including PDF, DOCX, XLSX, PPTX, ODT, ODS, and ODP (plus common text formats).
- Document analysis now uses embedded PDFium/libzip/pugixml in bundled builds (no pdftotext/unzip requirement).
- Review dialog now supports rename-only flows, suggested filename edits, and status labels for Renamed / Renamed & Moved.
- Track applied picture renames so already-renamed files are not reprocessed; rename-only review hides them while categorization review keeps them visible for folder moves.
- Added Dutch as a selectable interface language.
- Analysis progress dialog output is now fully localized (status tags, scan/process lines, and file/directory labels) to match the selected UI language.
- Build/test updates: mtmd progress callback auto-detection, mtmd-cli build fix, and new Catch2 tests for rename-only caching.

## [1.4.5] - 2025-12-05

- Added support for Gemini (a remote LLM) - with your own Gemini API key.
- Fixed compile under Arch Linux.

## [1.4.0] - 2025-12-05

- Added dry run / preview-only mode with From/To table, no moves performed until you uncheck.
- Persistent Undo: the latest sort saves a plan file; use Edit -> "Undo last run" even after closing dialogs.
- UI tweaks: Name column auto-resizes, new translations for dry run/undo strings, Undo moved to top of Edit menu.
- A few more guard rails added.
- Remote LLM flow now uses your own OpenAI API key (any ChatGPT model supported); the bundled remote key and obfuscation step were removed.

## [1.3.0] - 2025-11-21

- You can now switch between two categorization modes: More Refined and More Consistent. Choose depending on your folder and use case.
- Added optional Whitelists - limit the number and names of categories when needed.
- Added sorting by file names, categories, subcategories in the Categorization Review dialog.
- You can now add a custom Local LLM in the Select LLM dialog.
- Multilingual categorization: the file categorization labels can now be assigned in Dutch, French, German, Italian, Polish, Portuguese, Spanish, and Turkish.
- New interface languages: Dutch, German, Italian, Polish, Portugese, Spanish, and Turkish.

## [1.1.0] - 2025-11-08

- New feature: Support for Vulkan. This means that many non-Nvidia graphics cards (GPUs) are now supported for compute acceleration during local LLM inference.
- New feature: Toggle subcategories in the categorization review dialog.
- New feature: Undo the recent file sort (move) action.
- Fixes: Bug fixes and stability improvements.
- Added a CTest-integrated test suite. Expanded test coverage.
- Code optimization refactors.

## [1.0.0] - 2025-10-30

- Migrated the entire desktop UI from GTK/Glade to a native Qt6 interface.
- Added selection boxes for files in the categorization review dialog.
- Added internatioinalization framework and the French translation for the user interface.
- Added refreshed menu icons, mnemonic behaviour, and persistent File Explorer settings.
- Simplified cross-platform builds (Linux/macOS) around Qt6; retired the MSYS2/GTK toolchain.
- Optimized and cleaned up the code. Fixed error-prone areas.
- Modernized the build pipeline. Introduced CMake for compilation on Windows.

## [0.9.7] - 2025-10-19

- Added paths to files in LLM requests for more context.
- Added taxonomy for more consistent assignment of categories across categorizations.
  (Narrowing down the number of categories and subcategories).
- Improved the readability of the categorization progress dialog box.
- Improved the stability of CUDA detection and interaction.
- Added more logging coverage throughout the code base.

## [0.9.3] - 2025-09-22

- Added compatibility with CUDA 13.

## [0.9.2] - 2025-08-06

- Bug fixes.
- Increased code coverage with logging.

## [0.9.1] - 2025-08-01

- Bug fixes.
- Minor improvements for stability.
- Removed the deprecated GPU backend from the runtime build.

## [0.9.0] - 2025-07-18

- Local LLM support with `llama.cpp`.
- LLM selection and download dialog.
- Improved `Makefile` for a more hassle-free build and installation.
- Minor bug fixes and improvements.
