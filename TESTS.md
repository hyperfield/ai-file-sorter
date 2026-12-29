# Test Suite Guide

## Shared Windows and image validation regressions

Rebuild all native targets before assessing the current source. Focused checks:

```text
ai_file_sorter_tests "[llm-request],[embedded-env],[cloud-path],[windows-path],[validation-port],[tiff],[unicode-boundaries]"
ctest --test-dir <build-directory> -C Release --output-on-failure -R "windows_(build_options|msvc_runtime|runtime_deployment|runtime_build)"
```

- Local request budgets follow the loaded backend, including CPU fallback;
  explicit caller deadlines and environment overrides retain precedence.
- Embedded environment parsing accepts LF/CRLF blank lines and indented comments.
- Cloud markers identify directory components, not ordinary filenames. Unicode
  environment roots and proposed destinations under registered Cloud Files roots
  retain the provider; detection does not create or hydrate files.
- Native TIFF/BigTIFF decoding covers strips/tiles, compression, separate planes,
  all orientations, integer samples, CMYK16, legacy sample formats, ICC profiles,
  primary-page metadata and bounded rejection of malformed/oversized input.
- Content-based saved reviews in shared-decoder formats reject unreadable images and unavailable provider
  content. Filename-only sorting continues to allow opaque files.
- Move/rename and fresh undo-manager instances preserve exact source bytes,
  embedded metadata and filesystem modification times, including Unicode paths.
- Headless initialization failures publish terminal JSON to stdout and validated
  status destinations. Output aliases of selected files, review plans or settings override files
  are rejected before writes, including hard links.
- Runtime-builder tests retain required common/multimodal libraries, disable optional
  UI/server/tool assets and keep each backend under the selected dist root.
- Windows deployment tests check current x64 CRT/OpenMP closure, incomplete
  redistributable rejection, one vcpkg DLL source and replacement of stale z.dll.

The Windows Vulkan startup suite accepts diagnostics for both bundled and system
loaders. Run it against a rebuilt application with CPU/Vulkan payloads using
`tests/integration/test_windows_vulkan_startup.py`; it tests startup and fallback,
not model inference.

Opt-in updater network checks use the production HTTP downloader and checksum
verification, with a non-launching callback. They never execute an installer:

```text
AI_FILE_SORTER_TEST_EMPTY_UPDATE_FEED_URL=<HTTPS URL returning an empty update object>
AI_FILE_SORTER_TEST_INSTALLER_URL=<HTTPS installer URL>
AI_FILE_SORTER_TEST_INSTALLER_SHA256=<expected SHA-256>
ai_file_sorter_tests "[.updater-live]"
```

Set these environment variables using the syntax for your shell. The live cases
skip unless their inputs are supplied. Empty-feed parsing also has deterministic
coverage across supported platform streams. Platform trust checks and real GPU
inference remain separate from these downloader and startup regressions.


## Arch Linux packaging

Run `python3 -m unittest discover -s tests/packaging -v`. The six archive tests
in `tests/packaging/test_arch_package.py` require `bsdtar`, `patchelf`, a C
compiler, and `desktop-file-validate`; they skip when those tools are absent.
They build actual `.pkg.tar.zst` archives from isolated fixtures, checking
CPU-only and combined runtime contents, pacman metadata, the generated launcher,
desktop entry and icons, optional GPU dependencies, version/packager overrides,
and rejection of incomplete runtimes or invalid metadata.

The `verify-arch-package` CI job installs the built app in a separate
`archlinux:latest` container using only declared runtime dependencies and desktop
validation tools. It runs `pacman -Qkk`, `desktop-file-validate`, the system
loader against bundled CPU libraries, and installed-launcher `--self-test` and
`--headless-help` checks. It then removes the package and checks that the
launcher, executable, desktop entry and icon are removed. These checks do not
exercise GPU hardware or model inference.

## Unicode, locale and translation boundaries

After rebuilding all native targets, run the full CTest suite. For focused checks:

```text
./app/build-windows/tests/Release/ai_file_sorter_tests.exe "[unicode-boundaries],[geolocation],[inference-audit]"
ctest --test-dir app/build-windows -C Release --output-on-failure
```

Use the equivalent executable/build directory on POSIX. The maintained cases in
`tests/unit/test_unicode_boundaries.cpp` cover:

- `Translated taxonomy accepts wrapped JSON and collapsed pairs`: plain, fenced
  and prose-wrapped French JSON, plus collapsed category/subcategory fields.
- `Shared taxonomy response formats preserve multilingual labels`: English,
  French, Simplified Chinese, Hindi, and Russian values in JSON and plain-text
  responses, including the local model sanitizer.
- `Category length accepts fifty Unicode letters`: ASCII, accented Latin,
  Cyrillic and Japanese labels pass both public validators.
- `Retry After numbers use the protocol decimal separator in French`: actual
  Retry-After and benchmark threshold parsing under the French C runtime locale.
- `Wide Unicode configuration and learning database use exact native paths`:
  Windows wide environment setup, config save/reload and learning database creation.
- `Taxonomy JSON extraction validates types and bounded escaped objects`: typed
  fields, quoted braces/escapes, malformed/oversized JSON, abstention, symbols
  and invalid UTF-8.
- `Label limits count graphemes and retain native component limits`: 80/81
  grapheme boundaries, combining marks, supplementary letters and malformed UTF-8.
- `Legacy Russian byte locale cannot corrupt UTF-8 taxonomy text`: legacy
  Windows CRT CP1251 character classification without changing interface languages.
- `Unicode environment overrides survive config persistence and model discovery`:
  model-directory precedence, persisted storage, real artifact discovery and
  profile-prefix abbreviation.
- `Native Unicode log sink writes rotates and flushes exact filenames`: active
  and numbered log names and byte-exact Unicode contents.
- `Logger initialization write and cleanup preserve a wide Unicode profile`:
  production logger setup, writes, cleanup and continued logging with native paths.
- `Model downloader writes and reloads Unicode artifacts through loopback HTTP`:
  real HEAD/GET, native artifact/sidecar writes, completion and metadata reload.
- `Unicode databases locks and headless review apply undo share exact paths`:
  database filename override, cache inspection, runtime lock, review dry run,
  move, long Unicode category and persistent undo.
- `String EXIF coordinates use invariant parsing with a Unicode helper path`:
  synthetic HEIF/exiftool output under French, helper lookup and input paths,
  and captured three-decimal loopback requests.
- `Bundled startup progress and standard button translations change and reset`:
  actual first-run French LLM dialog, coordinator context, repeated initialization,
  French/German/English switching, translator removal and explicit Qt fallbacks.

Additional maintained cases:

- `Unicode geocoded places survive filename prefixes and cache reopen` in
  `test_image_rename_metadata_service.cpp`: München, 東京, Сан-Паулу and New York,
  duplicate-prefix handling and native SQLite reopen, with synthetic GPS/loopback HTTP.
- `Storage plugin installation and process execution preserve Unicode native paths`
  in `test_cache_interactions.cpp`: signed archive extraction, staging, manifest
  reload, executable/working directory and actual provider file mutation. The
  protocol stub also uses explicit native path conversions.
- `CategorizationService strips inline subcategory artifacts from translated category labels`
  now exercises wrapped JSON and collapsed pairs through production translation
  persistence, preserving canonical English labels.
- Existing Metal and visual GPU-headroom estimator fixtures use Unicode model
  and projector filenames; their expected memory estimates remain unchanged.
- `InferenceAudit fails clearly on invalid output locations` covers wide Unicode
  environment paths on Windows, alongside relative/file output rejection.
- `headless_stdout_contract` and `headless_launcher_stdout_contract` run all
  process fixtures beneath accented/Cyrillic/Japanese directories, including
  Unicode saved-plan renames and actual early log creation. Structured JSON and
  redirected stdout/stderr assertions remain in force. Their
  `test_french_progress_uses_catalogs_in_a_core_application` case checks French
  coordinator messages from the production QCoreApplication entry point.

Category limits use **80 extended grapheme clusters**, including combining marks
within their cluster, plus the native component limit: 255 UTF-16 code units on
Windows, 255 UTF-8 bytes on POSIX. Invalid UTF-8 is rejected. The parser, review
validator, mover and headless apply gate share this policy. Character, reserved-name
and destination safety checks still apply independently.

Qt catalogs are built into application/test resources by CMake and Make. The
application never loads Qt translations from a developer installation. Upstream
Qt catalogs cover eleven supported languages; application-owned Hindi, Icelandic
and Norwegian Bokmål catalogs explicitly cover all standard buttons, with other
Qt strings falling back to English. See `app/resources/i18n/qt/README.md`.

Windows environment fixtures use wide setters/readers and restore their previous
values. Locale fixtures restore the C locale; the French/Russian cases record the
ACP/CRT condition with Catch2 `--success`. Console code page changes are not used
as evidence of the process ANSI code page. Native platform runs remain necessary
for claims about platform-specific behavior.

## Photo location privacy

Rebuild `ai_file_sorter_tests` and run:

```text
./build-tests/ai_file_sorter_tests '[geolocation]'
```

The loopback cases use synthetic TIFF/PNG EXIF dates/GPS coordinates and never send
requests to an external geocoder. They cover:

- `Image metadata requires an explicit opt-in before any place lookup`: default
  and disabled services read dates without a connectivity check or HTTP request.
- `Image capture-date extraction never performs a place lookup`: date extraction
  stays offline even when the service's place permission is enabled.
- `Geocoding transmits the same rounded coordinates used by its cache`: captured
  requests and SQLite keys share three decimal places, covering both hemispheres,
  rounding boundaries, normalized negative zero, and a comma-decimal C++ locale.
- `Rounded geocoding cache avoids repeat disclosure and respects disabled lookup`:
  different photos in the same rounded cell share a result; disabling place
  lookup prevents even cached place enrichment.
- `Geocoding skips images without GPS and falls back to dates while offline`:
  absent GPS and failed connectivity preserve local date-only filenames.
- `Image date-only and disabled place settings never geocode or prefix filenames`:
  the real coordinator honors the existing place toggle with date-category
  enrichment on/off, renaming on/off, and cached successful/unavailable images.
  Date-category enrichment still works without adding date/place filename prefixes.

The online-place permission is separate from local date extraction internally;
the existing date/place checkbox remains the user-facing opt-in. No new setting
or consent dialog is added. Three-decimal rounding reduces precision and is not
an anonymity guarantee. Run these cases on native Windows/macOS when changing
platform-specific metadata or networking behavior.

## Platform TLS trust

Build `aifs_curl_tls_probe` and `ai_file_sorter_tests`, then run:

```text
ctest --test-dir build-tests -R '^curl_tls_trust$' --output-on-failure
./build-tests/ai_file_sorter_tests '[tls]'
./build-tests/aifilesorter --cuda=off --vulkan=off --self-test=tls
```

Make builds can run the same loopback checks with `make -C app test_tls`.
The Linux release CI matrix runs this target with each distribution's libcurl.

`tests/integration/test_curl_tls.py` uses temporary certificate authorities and
loopback HTTPS servers. It checks untrusted-certificate rejection, redirects to
untrusted HTTPS, ordinary HTTP, and platform runtime support. Linux also checks
successful validation with an administrator-specified CA and rejection of a
hostname mismatch signed by that same trusted CA. macOS and Windows instead check
that file overrides cannot add a test CA to native trust. They also check origin
and HTTPS-proxy rejection with file, hashed directory, and blob anchors, plus
`SSL_CERT_FILE`, `SSL_CERT_DIR`, `CURL_CA_BUNDLE` and backend-selection environment
overrides. An untrusted proxy must receive no
CONNECT request. No system trust store
is modified and no external server, account, or API key is required. OpenSSL's
command-line tool generates the temporary fixtures. The C++ `[tls]` cases cover
active Schannel/Secure Transport detection, rejection of inactive MultiSSL and additive AppleSecTrust/OpenSSL runtimes,
older libcurl runtime layouts, null handles,
the absence of the bundled CA resource on every platform, and the production self-test.

On Windows use the multi-config build's paths:

```powershell
cmake --build app/build-windows --config Release --parallel
ctest --test-dir app/build-windows -C Release -R 'curl_tls|windows_tls_layout' --output-on-failure
./app/build-windows/tests/Release/ai_file_sorter_tests.exe '[tls]'
./app/build-windows/Release/aifilesorter-bin.exe --cuda=off --vulkan=off --self-test=tls
```

`windows_curl_tls_revocation` uses ephemeral CA/leaf keys and a cryptographically
verified signed CRL. GET/HEAD and authenticated HTTPS CONNECT succeed; revoked,
unavailable-CRL and wrong-host certificates fail at both origin and proxy layers.
Redirects and pre-seeded `NO_REVOKE`/`REVOKE_BEST_EFFORT` flags cannot bypass the
production policy. A **test-only, never-installed probe** adds fixture anchors
after policy configuration to exercise the trusted-chain cases using Schannel's
memory stores. Independent native-policy tests prove file/blob overrides and old
adjacent/staged PEMs remain ineffective. No production anchor override is exposed.

Run the Windows TLS cases in both Debug and Release. CMake supplies the linked
curl DLL name to the layout check and the isolated revocation probe. The layout
gate rejects a missing expected DLL, mixed Debug and Release DLLs, and nested
copies, including copies in a test subdirectory. Standalone checks default to
`libcurl.dll`.

`windows_tls_layout` checks idempotent legacy-file cleanup, preservation of
unrelated files, removal of the three known obsolete backend curl copies,
competing curl DLL rejection, a real installation directory containing spaces and
non-ASCII characters, and the production executable's
TLS self-test/loaded DLL path. CMake post-build and `build_windows.ps1` run the
same runtime gate. Windows CI requires Python and
OpenSSL's fixture generator and runs these CTest cases. Public live incident
requests are separate manual validation, not required by the offline CI tests.
The Windows `headless_launcher_stdout_contract` runs the existing stdout contract
through the launcher too. Headless `--console-log --development` must preserve
redirected JSON rather than reopening the inherited streams onto `CONOUT$`.

The `tls` self-test performs no network request. It checks the production-linked
libcurl using the same policy as the HTTP clients. macOS CMake configuration and
Make builds reject unsupported TLS backends. macOS packaging runs the signed app's
self-test from `/` with all `DYLD_*` overrides removed, and separately audits
dyld's loaded images to reject developer runtimes outside the bundle. Native macOS execution is still needed to
validate Apple trust decisions; compiling the platform branch elsewhere is not
equivalent.

On native macOS, `ctest --test-dir build-tests -R '^macos_bundle_runtime$' --output-on-failure`
(or `python3 tests/test_macos_bundle_runtime.py -v`) compiles real Mach-O fixtures.
It covers recursive dependencies, preservation of a system curl reference beside
a different bundled library with the same basename, read-only source preservation,
relocation with spaces/non-ASCII paths and unavailable developer libraries,
architecture mismatch, missing dependencies, and escaping symlinks. The release
packager signs and audits the real application separately. Python 3.10 or newer
and the native Xcode toolchain are required.

## Windows Vulkan startup (#125)

With `AI_FILE_SORTER_BUILD_TESTS=ON`, build `aifilesorter`,
`aifs_incompatible_vulkan_loader`, and `StartAiFileSorter` (when the package uses
the bootstrapper), then run:

```text
ctest --test-dir app/build-windows -C Release -R "^(windows_vulkan_startup|headless_stdout_contract)$" --output-on-failure
```

`tests/integration/test_windows_vulkan_startup.py` runs the rebuilt production
executables in temporary layouts with isolated configuration and logs. It covers
a compatible validated Vulkan loader competing with an incompatible executable-
directory DLL, rejection and CPU fallback for an incompatible bundled loader
(including forced Vulkan), the CPU override, direct/Store-style startup with
compatible and incompatible root loaders, a missing validated loader, CPU runtime
selection despite a conflicting root GGML DLL, and a missing selected runtime
reported as a normal application failure. Successful startup must actually load
the selected GGML/llama libraries before printing clean headless help. The CMake
fixture exports `vkGetInstanceProcAddr` but lacks `vkGetPhysicalDeviceFeatures2`.
These Windows/MSVC precompiled-runtime tests require staged CPU and Vulkan
payloads; launcher cases skip for direct-executable packages. No model or GPU is
required. They do not test installation or application activation.

## Linux packaging compatibility

Run `python3 -m unittest discover -s tests/packaging -v`.
`tests/packaging/test_deb_dependencies.py` covers numeric ABI version ordering,
the separation of imported versions from exported definitions, rejection of
the published GLIBC 2.43 runtime requirements on Ubuntu 24.04, newer Qt/C++ ABI
rejection, compatible payloads, and optional CUDA toolkit/driver dependencies
without exempting ordinary system libraries.

`tests/packaging/test_rpm_dependencies.py` checks exact bundled SONAME matching,
versioned dependency forms, RPM spec escaping, retention of ordinary host-library
requirements, and ELF metadata inspection that ignores misleading filenames and
symlinks. The ELF inspection case requires GCC and `readelf`.

`tests/packaging/test_run_wrapper.py` generates and executes installed launchers
against temporary package layouts. It covers packaged CPU/CUDA/Vulkan directory
selection, CUDA priority when both GPU runtimes are available, shared-library
search paths, legacy CPU directory support, and CPU fallback using the Vulkan
payload. Incomplete GPU payloads (including older runtimes missing
`libllama-common`) fall back to a complete Vulkan or CPU runtime for automatic
selection and explicit GPU requests, without adding incomplete directories to
the library search path. Run `python3 tests/packaging/test_run_wrapper.py -v`.

The `verify-ubuntu-package` GitHub Actions job installs the Ubuntu artifact in
a fresh `ubuntu:24.04` container with runtime dependencies only, then runs the
system loader against every bundled CPU shared library and runs the installed
`aifilesorter --self-test` and `aifilesorter --headless-help` commands.
Both commands pass `--cuda=off --vulkan=off` to the installed launcher to force CPU mode.
This verifies installation, CPU library dependencies, the launcher, dynamic
linking, and deterministic startup. It does not test GPU hardware or model inference.

The `verify-fedora-package` job performs the equivalent clean installation and CPU
startup checks in `fedora:44`, using DNF without bypassing dependency checks.
This also rejects RPM metadata that requires private bundled libraries externally.

## Visual input context budgets

`tests/unit/test_visual_input_budget.cpp` covers the complete image/text prompt
plus reserved output, arithmetic overflow, M-RoPE positions versus token slots,
unchanged fitting images, native patch quantization during bounded resizing,
unfit fixed-size inputs, invalid budgets, and rejection of CPU fallback for a
context-capacity failure. Run `./build-tests/ai_file_sorter_tests '[visual-budget]'`.
Oversized images are resized only for inference; source files are unchanged.
The existing content-routing image-cache test also checks that legacy `image-v1`
evidence is rejected after the visual input policy advances to `image-v2`.

This document provides a detailed description of every test case in the project. It is organized by test file and mirrors the intent, setup, procedure, and expected outcomes for each case. All unit tests live under `tests/unit`. UI-centric tests use a headless Qt platform plugin so they can run without a visible display: `minimal` on Windows and `offscreen` on other platforms.

## How to run tests

Run `[document-budget]` for full-chat budget accounting, adaptive document
completion, memory-limited and provider-limit chunking, UTF-8 evidence coverage,
summary merging, cancellation, extractive fallback, and Office XML whose useful
text appears after large style definitions. The tests use injected LLMs and
temporary ZIP fixtures. Native verification uses the production analyzer and
client directly; no experimental prompt or character-budget copies are needed.
The analyzer delegates chunk fitting and merging to `DocumentSummaryService`;
the same cases exercise that component through its production caller.

Run `[pdf-ocr]` for real local Tesseract recognition of synthetic PDF fixtures
with English text. The same tests cover the PDFium and Poppler extraction profiles.

- `Scanned PDFs supply OCR text to document summaries and rename suggestions`
  checks an image-only invoice at a Unicode source path, the returned summary
  and filename extension, and byte-for-byte preservation of the PDF.
- `Mixed PDFs combine embedded text and scanned pages in order` includes a
  searchable cover, a blank raster page, a scanned invoice with only a digital
  page number, and a searchable appendix. It checks the extracted evidence order.
- `Searchable PDFs do not require an initialized OCR engine` verifies ordinary
  text extraction with deliberately unavailable OCR language data.
- `Blank scanned PDFs retain the unavailable-content outcome` verifies a blank
  raster scan produces no completion request.
- `PDF OCR respects document extraction limits and cancellation` checks the
  bounded excerpt and cancellation before a summary request.
- `Missing PDF OCR language data is retryable` distinguishes missing recognition
  models from permanent source-specific unavailable content.
- `Previously unreadable scanned PDFs are recategorized using OCR evidence`
  seeds an older failed PDF evidence record and verifies the real OCR summary,
  renewed categorization, name suggestion, and evidence reuse on a second run.

Run `[content-fallback]` for unavailable-content cache migration and cleanup,
unchanged-file reuse, category/route preservation on failed extraction, changed
source/settings retries, and retryable transient or cancelled requests.

`make_build_config` exercises incremental Makefile builds with controlled compiler
and Qt identities. It checks that compiler flags, compiler versions, Qt upgrades,
Qt package replacements and link settings rebuild affected objects, while an
identical invocation preserves the build stamp and avoids recompilation.
Run `python3 tests/test_make_build_config.py -v`, or the matching CTest target.

Run `[prompt-contract]` for completion-format, literal-whitelist, no-match,
translation, cache-policy and opaque consistency-ID regressions. API payload
tests serialize requests without sending network requests. Whitelist tests
cover filtered learned examples, unchanged valid model choices, legacy-cache
revalidation, literal aliases across reopen, and unassigned results without
cached destinations. Consistency tests distinguish same-named files in separate
directories without exposing source paths and preserve whitelist assignments.
Unrestricted category prompts, including empty whitelists, must not offer
`NO_MATCH`; nonempty whitelist prompts retain explicit abstention. Quoted rules
inside content evidence do not activate whitelist instructions.

Run `[sampling],[folder-response]` for the request-scoped greedy-selection
policy: existing-folder comparisons and reconsideration default to temperature
zero, proposals and ordinary classification retain the general temperature,
quoted proposal markers in evidence do not change the stage, and explicit
folder-temperature overrides do not leak into later requests. Invalid override
values are rejected before native model loading.

- Configure tests on Linux/macOS (once): `cmake -S app -B build-tests -DAI_FILE_SORTER_BUILD_TESTS=ON -DAI_FILE_SORTER_REQUIRE_MEDIAINFOLIB=ON`
- Build and run all tests on Linux/macOS: `cmake --build build-tests` then `ctest --test-dir build-tests --output-on-failure -j $(nproc)`
- On Windows, configure from a Visual Studio Developer PowerShell with the vcpkg toolchain and a Qt 6 MSVC kit, for example: `$env:VCPKG_ROOT="D:\path\to\vcpkg"; $qt="C:\Qt\6.6.3\msvc2019_64"; $toolchain=Join-Path $env:VCPKG_ROOT "scripts\buildsystems\vcpkg.cmake"; cmake -S app -B build-tests -G "Ninja" -DCMAKE_PREFIX_PATH=$qt "-DCMAKE_TOOLCHAIN_FILE=$toolchain" -DVCPKG_MANIFEST_DIR=app -DVCPKG_TARGET_TRIPLET=x64-windows -DAI_FILE_SORTER_BUILD_TESTS=ON -DAI_FILE_SORTER_REQUIRE_MEDIAINFOLIB=ON`
- On Windows, build and run all tests with: `cmake --build build-tests --config Release --target ai_file_sorter_tests aifs_storage_plugin_conformance ai_file_sorter_updater_notify_only_tests ai_file_sorter_updater_disabled_tests --parallel $env:NUMBER_OF_PROCESSORS` then `ctest --test-dir build-tests -C Release --output-on-failure -j $env:NUMBER_OF_PROCESSORS`
- Run a single test case by name: `./build-tests/ai_file_sorter_tests "<test case name or pattern>"`
- On Windows multi-config builds, the direct test executable lives under `./build-tests/tests/<Config>/`, for example: `./build-tests/tests/Release/ai_file_sorter_tests.exe "<test case name or pattern>"`
- Run storage-plugin conformance directly against a connector executable: `./build-tests/aifs_storage_plugin_conformance --connector <connector-path> --provider-id <provider-id> --plugin-id <plugin-id>`
- Run GUI test mode: `./build-tests/aifilesorter --test`
- Run production-binary self-tests: `./build-tests/aifilesorter --self-test` or `./build-tests/aifilesorter --self-test=whitelist`
- Register optional live LLM headless tests by adding `-DAI_FILE_SORTER_ENABLE_LIVE_LLM_TESTS=ON` when configuring tests, or on Windows by running `.\app\build_windows.ps1 -Configuration Release -Variants Standard -BuildTests -EnableLiveLlmTests` in PowerShell or `app\build_windows.cmd -Configuration Release -Variants Standard -BuildTests -EnableLiveLlmTests` in `cmd.exe`. Then either set `AI_FILE_SORTER_LIVE_LLM_MODEL` to a local text GGUF path or rely on the selected local/custom GGUF in AI File Sorter `config.ini`, optionally set `AI_FILE_SORTER_LIVE_BACKEND=cpu|cuda|vulkan|auto` (`cuda` validates CUDA explicitly; `cpu` is for deterministic CPU/OpenBLAS runs), and run `ctest --test-dir build-tests -L live-llm --output-on-failure` for manual CMake builds or `ctest --test-dir app\build-windows -C Release -L live-llm --output-on-failure` for the Windows helper build. Use `ctest -V` for live progress; otherwise tail the work dir from `%TEMP%\aifs-live-llm-latest.txt`. Image rename cases also require `AI_FILE_SORTER_LIVE_VISUAL_MODEL` and `AI_FILE_SORTER_LIVE_VISUAL_MMPROJ`, unless a custom visual model pair is selected in settings.
- If Windows CMake reports a missing Visual Studio instance from an existing `build-tests` directory, use `cmake --fresh` when supported, delete/recreate that build directory, or choose a new build directory; the Visual Studio path is stored in `CMakeCache.txt`.
- MediaInfo is expected from a package manager (`apt`/`dnf`/`pacman`/`brew`/`vcpkg`); vendored MediaInfo directories/binaries are intentionally rejected by the build.

## Unicode taxonomy matching

Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "Taxonomy*,DatabaseManager*"`.

`tests/unit/test_database_manager_rename_only.cpp` covers:

- `Taxonomy normalization preserves Unicode letters numbers and attached marks`:
  NFC composition, case folding, Unicode whitespace, Indic vowel marks, and
  letters outside the basic multilingual plane retain valid lookup keys.
- `Taxonomy fuzzy matching compares Unicode code points rather than UTF-8 bytes`:
  shared encoding bytes do not make distinct Chinese labels look like spelling variants.
- `DatabaseManager matches canonical Unicode forms without merging distinct short labels`:
  composed and decomposed spellings reuse an ID while distinct short labels remain separate.
- `DatabaseManager repairs stored Unicode taxonomy keys and preserves references on reopen`:
  damaged keys are rebuilt from display labels; equivalent duplicate rows merge while
  cached file references, valid aliases, frequencies, and translations are retained.
  Key swaps respect uniqueness, the latest translation wins a language collision,
  and reopening an already repaired database does not repeat the migration.
- `DatabaseManager rolls back Unicode key migration completely when a write fails`:
  a trigger interrupts a duplicate merge after writes have begun; all original rows
  and references survive, and a later open can retry the migration successfully.

## Sorting Rules And Filename Length

Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[sorting-rules],[content-routing]"`.

Prompt regressions in `test_local_llm_prompt_builder.cpp`,
`test_folder_tree_catalog.cpp`, and `test_folder_tree_llm_router.cpp` also run
with `[folder-response],[llm-routing]`. They cover separate selection/proposal
instructions, creation guidance omitted from selection, intact Johnny.Decimal
paths, whitelist precedence over default image labels, evidence containing a
proposal marker, and invalid-response retries. Routing-cache tests reject the
earlier prompt policy while preserving current entries.

`Production folder routing keeps the complete selection prompt contract` exercises
the production router, evidence wrapper and message builder with absent,
document and image evidence. It checks the complete expected messages directly,
including folder IDs and literal evidence, and
rejects leaked internal markers, allocation instructions and categorization
wrappers. The regression runs without external prompt files, model weights or
research tooling.

`tests/unit/test_sorting_rules.cpp` covers:
- `Filename word limits default independently and persist within bounds`: image and
  document limits default to three, persist separately, and clamp invalid values
  to the supported three-to-six range; malformed stored integers use the default.
- `Image filename prompts and cleanup honor three through six words`: both visual
  prompt policies request English descriptive words from a French description,
  preserve proper nouns and identifiers, allow numeric tokens, and request the
  selected maximum; production cleanup retains the corresponding words without
  discarding meaningful numeric tokens.
- `Document filename prompts and cleanup honor three through six words`: an
  injected client verifies English filename instructions and preservation of proper
  nouns and identifiers with a French excerpt and filename at every slider value,
  while cleaned filename limits and document summaries remain unaffected.
- `Sorting rules opens from both entry points and retains existing controls`:
  the first Settings action and main-window button open the same dialog; existing
  controls move out of the main panel, sliders persist independently on closing,
  reflect loaded or externally changed settings on opening, and the dialog entry
  points are disabled during analysis.
- `Main window actions retain space around translated captions`: all 19 interface
  languages retain room for complete button captions and icons at normal and
  enlarged fonts, including changes made after the window is already visible.
  Covers Sorting rules, both Browse buttons, Create folder structure, and Analyze.
  Sorting rules grows and shrinks again when switching between languages. The
  complete caption and icon retain font-scaled horizontal padding without a
  fixed minimum or maximum pixel width.
- `Content-sized buttons update their minimum for text fonts icons and styles`:
  every installed Qt style is checked with live text, font and icon changes,
  through base-class setters, and with a constrained parent layout. The minimum
  follows the full content, grows and shrinks again, and prevents compression.
- `Folder language selector fits long names and enlarged fonts`: the starter
  structure dialog sizes its language selector to the longest name at a larger
  accessibility font size, without a fixed pixel-width cap.
  Run these cases with `ai_file_sorter_tests "[translated-sizing]"`.

`tests/unit/test_content_context_routing.cpp` also verifies that complete cached
image evidence is not reused after changing the image filename word limit, while
the default three-word configuration retains its existing cache identity.
Existing checkbox-matrix, image-option, and translation tests continue to exercise
the controls now hosted in Sorting Rules.

## App Test Modes

The production executable supports two developer-oriented test modes:

- `--test` launches the normal GUI, implies development mode, and adds a Tests menu. The current GUI preset creates a larger sample whitelist and sample files, then runs the normal analysis flow with the selected real LLM for manual review in the Review dialog. It reuses the user's selected LLM settings, but test-mode whitelists, categorization cache, learned behavior, undo data, and sample files are stored under an isolated `test_mode_profile` directory inside the normal config directory.
- `--self-test` runs deterministic headless checks and exits with a pass/fail status. The `whitelist` suite builds large synthetic whitelists in a temporary config directory and verifies compact prompt candidate selection, learned-category preference, and Unicode whitelist labels. On every platform, the `tls` suite also checks the production-linked curl runtime and platform trust policy without contacting a server. `--self-test` runs all available suites; `--self-test=whitelist` and `--self-test=whitelists` select only the whitelist suite, and `--self-test=tls` selects only the platform TLS check.

## Optional live LLM headless tests

`tests/live_llm/headless_live_llm_tests.py` is an opt-in black-box integration suite. It runs the production `aifilesorter --headless` command against isolated copies of real/generated files, seeds a temporary app config with a custom local text model, writes a persisted test whitelist, and validates the emitted status/review JSON plus filesystem effects. The explicit `--model` / `AI_FILE_SORTER_LIVE_LLM_MODEL` value wins; if omitted, the runner reads AI File Sorter `config.ini` and uses the selected local/custom GGUF when it can resolve the file. On bundled Windows builds it uses the `aifilesorter.exe` launcher, or auto-promotes a supplied `aifilesorter-bin.exe` path to the sibling launcher, so llama.cpp backend DLL selection matches the non-Store app. The runner emits per-case progress, writes `progress.log`, and includes runtime backend fields from the headless status JSON. The suite exits with `77` when the required executable or usable text model path is missing so CTest reports it as skipped rather than failed.

Covered cases include categorization with and without subcategories, whitelist-restricted categorization, selected-file auto-apply boundaries, document renaming in English/French/Simplified Chinese/Hindi/Russian, optional image-content renaming in the same languages when visual artifacts are configured, a FLAC metadata rename capability probe, and categorize-and-rename review-plan generation. The `categorize_russian_unicode_paths` and `categorize_simplified_chinese_unicode_paths` cases verify generated category folders and actual moves from directories and filenames using Cyrillic and Han characters. Exact model labels are not treated as golden output; assertions focus on stable invariants such as non-empty categories, whitelist confinement, extension preservation, and review-plan creation. Non-English rename language/script signals are warning-only by default; set `AI_FILE_SORTER_LIVE_REQUIRE_LOCALIZED_RENAMES=1` for strict localized rename failures.

Run directly with: `python tests/live_llm/headless_live_llm_tests.py --app app\build-windows\Release\aifilesorter.exe --model C:\models\text-model.gguf --backend cpu --keep-work-dir --verbose`. See `tests/live_llm/README.md` for all environment variables and public fixture sources.

The model-free `live_llm_process_cleanup` CTest group runs
`tests/live_llm/test_headless_live_llm_processes.py`. It checks that normal
completion preserves output and exit status, then times out a real parent/child
job and verifies its descendant cannot write a delayed marker. Windows uses
`taskkill /T`; POSIX launches an isolated process group and kills that group.
Run directly with `python -m unittest discover -s tests/live_llm -p test_headless_live_llm_processes.py -v`.

Manual Windows GUI smoke validation for issue #95: launch a normal visible build, switch the UI/category language to French, scan a folder containing non-CP1252 filenames, open the Review dialog, sort columns, toggle subcategory visibility, change UI language while the dialog is open, apply `Logiciels / Navigateur`, and undo. Expected outcome: no `Qt6Widgets.dll` crash, no Windows code-page path exception, no literal `subcategory` folder, and the file is restored by undo.

## Local inference input audits

Set `AI_FILE_SORTER_INFERENCE_AUDIT_DIR` to an absolute output directory to opt in
for local text-LLM requests. Leave it unset/empty for normal operation. Captures
contain sensitive file paths and document/image evidence; keep them outside the
repository. POSIX request directories use mode `0700` and files `0600`; shared-
writable roots and root symlinks are rejected. On Windows use a directory with a
private current-user ACL; filesystem permission flags do not establish that ACL.

Each request gets a random directory and one JSON file per inference retry. It
records original system/user prompts, the selected model's chat template, every
fitting candidate, token IDs and detokenized text, actual context/input/output
limits, sampling seed/settings and thread counts, and the exact prompt slices
submitted to `llama_decode` with native return codes. Text fields include base64
bytes and SHA-256 hashes so UTF-8 conversion cannot hide byte differences.

`allPromptTokensAcceptedExactly` requires every fitted prompt token to be submitted
in order and accepted. It does not imply that the original evidence was unchanged,
that the model understood it, or that generation completed successfully. Check
`userPromptChanged`, the original/fitted text, and `generation.stopReason` as well.
Raw generated bytes are recorded separately from the returned/sanitized response.
Capture errors fail the request without triggering GPU-to-CPU fallback. An
unfinished checkpoint must not be treated as a successful inference audit.

Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[inference-audit]"`.
`tests/unit/test_inference_audit.cpp` covers explicit opt-in, complete/altered/
missing/failed decode chunks, fitting changes, generation limits, byte-exact
payloads, private POSIX permissions, invalid output locations, incomplete requests,
and separation of failed attempts from retries. Tests use injected tokens, not
live inference. A live audit validates the boundary at application calls to
`llama_decode`, not internal GPU kernels.

## Unit test catalog

### Content evidence and destination routing regressions

Build with `cmake --build build-tests --target ai_file_sorter_tests -j4`.
Run the focused group with `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[content-cache],[content-routing]"`.
These deterministic tests use temporary files and injected LLMs, not live inference.
The `[consistency]` group also verifies that harmonization preserves active category-folder whitelist assignments while ignoring the saved whitelist in existing-folder mode.

`tests/unit/test_content_analysis_cache.cpp` covers:
- `ContentAnalysisCache preserves full evidence across database reopen`: full multiline descriptions survive restart and remain scoped to the analyzer/model version.
- `ContentAnalysisCache rejects changed and incomplete evidence`: name-only entries are unusable, changed bytes invalidate a cache hit even with unchanged size/mtime, and results cannot be stored against a changed source.
- `ContentAnalysisCache follows directory and global cache cleanup`: nonrecursive and recursive clearing respect escaped directory names and include content-only rows in the cache-size estimate.
- `ContentAnalysisCache shares native Unicode identity across lookup upsert and clear`: equivalent macOS source paths share evidence and directory cleanup; literal filesystem names remain distinct on other platforms.

`tests/unit/test_content_context_routing.cpp` covers:
- `Existing-folder sorting ignores saved category whitelists`: fresh and cached general files, pictures, and documents ignore small and large saved whitelist constraints in classification, routing, and cache validation. Switching back to category-folder sorting restores the unchanged whitelist and rejects answers outside it. Run `[whitelist-mode]` for this regression.
- `AnalysisCoordinator suppresses cached renames when content analysis is off`: cached and fresh pictures/documents are sorted without rename suggestions when their content analysis is disabled, even with remembered rename-only preferences. Cached suggestions remain available for later reuse. Only the fresh file enters the categorization progress plan.
- `Content evidence reaches classification and routing independently of renaming`: image/document evidence survives a cache round trip and reaches both LLM stages separately from the path, including when preliminary labels differ from the model-selected destination.
- `Source directories do not affect classification or routing requests`: identical image/document evidence and filenames in unrelated source directories produce identical classification and routing requests. Source paths remain distinct in review/cache records, content evidence is preserved, and destination choices remain available.
- `Review plan reserves new numbers across batches and reuses proposed destinations`: deferred batches allocate distinct numbers for distinct labels, reuse an equivalent pending folder, preserve true on-disk existence flags, and do not create directories during analysis.
- `Automatic folder allocation checks occupied IDs beyond the routing catalog`: archives over 500 folders preserve unique category and item IDs for fresh and cached proposals, reserve numbers across batches, reuse pending destinations, and recognize physical targets omitted from the prompt catalog. Applying the proposed directories leaves the archive valid under the Johnny.Decimal validator.
- `Review plan matches pending labels only within the same literal parent`: equivalent code-prefixed labels reuse the first proposal with case, spacing, and Unicode normalization, without merging different roots, literal parents, or distinct labels.
- `Review plan preserves meaningful numbers in literal and human labels`: literal year names, bare numeric names, and years inside convention-prefixed labels remain distinct.
- `CategorizationService reuses weak Landscape proposals even when the range fills`: fresh and cached routes reuse the same pending child below the semantic-confidence threshold, including the range's last free number, persist corrected cache targets, and respect existing-only mode.
- `CategorizationService reuses literal proposals without overriding existing targets`: unnumbered fresh and cached proposals share one destination, while a selected on-disk folder is preserved even when a case-equivalent proposal is pending.
- `CategorizationService preserves model destinations over preliminary lexical matches`: fresh and cached model choices are not overridden by a closer word match to preliminary labels.
- `CategorizationService leaves failed model routing unresolved instead of guessing`: invalid replies exhaust bounded retries without a silently guessed destination.
- `Folder route cache excludes legacy lexical-policy decisions`: old unversioned decisions miss the new cache while current records retain the public tree fingerprint.
- `AnalysisCoordinator reuses complete image evidence without a visual backend`: the full workflow uses cached descriptions without loading a missing visual model, preserves them on a resumed cached review, and invalidates legacy name-only entries or changed source bytes rather than silently sorting by name.
- `Numbered folder allocation stays within exhausted ranges`: a full range remains recognized, no wider numeric range is invented, and an available gap can be reused.

`tests/unit/test_local_llm_prompt_builder.cpp` additionally covers:
- `LocalLLMPromptBuilder retains content boundaries and folder constraints on retries`: shortening analysis text must preserve candidate folders and the JSON response contract.
- `LocalLLMPromptBuilder recognizes evidence supplied separately from the path`: clean path fields still select the image/document prompts that prioritize content, with the full evidence retained in the user prompt.
- `LocalLLMPromptBuilder fits complete chat prompts beyond an unchanged shrink step`: retries continue past an unchanged evidence budget and count the complete system/template/user prompt.
- `LocalLLMPromptBuilder rejects budgets that would truncate required instructions`: mandatory restrictions and answer formats are never cut to fit.

`tests/unit/test_folder_tree_llm_router.cpp` covers model comparisons across every catalog entry, whole-list splitting on token-budget errors, bounded invalid-response retries, new-folder permissions, and structural allocation that preserves the model's parent and human labels, including decimal items.

Additional routing regressions cover explicit `createFolder:false` on nonexistent paths,
contradictory/non-boolean creation flags, corrective retries after structural rejection,
invalid preliminary categories that must not suppress destination selection, and exact
multiline evidence/URL preservation through both classification and routing.
Run: `./build-tests/ai_file_sorter_tests "[content-routing],[llm-routing],FolderTreeCatalog*"`.
The item-validation report count assertion uses the active translation, avoiding
an English-only failure when the complete suite previously loaded another locale.

Folder selection requests JSON containing `targetFolder` and `createFolder`.
The legacy catalog parser also accepts compatible plain-path replies for stored
paths and callers outside staged routing. The staged router requires strict JSON.
Local, OpenAI-compatible and Gemini routing system prompts share the JSON contract.
Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[plain-path],[folder-response]"`.
The response-format regressions cover:
- `FolderTreeCatalog plain paths retain validation and creation permissions`: existing paths resolve to catalog spelling, missing paths require permission, and traversal/absolute/reserved paths are rejected.
- `FolderTreeLLMRouter proposes only after explicit existing-folder abstention`: a null existing choice authorizes a separate JSON proposal only when creation is enabled.
- `FolderTreeLLMRouter retries keep the JSON response contract`: invalid paths trigger bounded retries that continue requesting JSON and preserving new-folder permissions.
- `LocalLLMPromptBuilder uses JSON answers for every folder-routing input`: document/image/generic/directory prompts use the shared JSON instructions.
- `LocalLLMPromptBuilder shortening preserves the folder-response footer`: fitting optional evidence cannot shorten the required response instructions.

Exact-path constrained routing coverage:
- `tests/unit/test_folder_tree_selection_contract.cpp`: schema enums contain only the offered literal paths plus null, strict field/type checks, no case/number repairs, safe proposals, and authoritative reuse of exact existing targets.
- `tests/unit/test_native_json_schema_grammar.cpp`: pinned llama.cpp JSON-schema conversion, required-field ordering matching prompt examples, preservation of optional properties, literal path escaping, null/proposal rules, explicit failure rather than unconstrained fallback.
- `tests/unit/test_folder_tree_llm_router.cpp`: bounded comparisons/retries, group abstentions, empty catalogs, malformed replies never authorizing proposals, and post-abstention structural validation.
- `tests/unit/test_content_context_routing.cpp`: the per-request schema and complete evidence reach the timed client; pending-folder reuse and physical flags survive stage separation.
- Existing whitelist/prompt and cache workflow fixtures now model explicit abstention before new-folder proposals; old lexical and combined-stage routing caches are excluded.
- `tests/unit/test_inference_audit.cpp`: optional byte-exact schema/grammar capture after native enforcement, including hashes.

Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[folder-constraint],[native-grammar],[llm-routing],[content-routing],[inference-audit]"`.
These offline tests do not measure semantic model accuracy; live decoding requires a separate opt-in model run.

Folder-purpose routing coverage:
- `tests/unit/test_folder_purpose_metadata.cpp`: version/UTF-8/size/path validation, all-or-nothing failures, optional files and symlink rejection, exact-path attachment and cache fingerprint invalidation, encoded untrusted data and ancestor/subset context.
- `tests/unit/test_file_scanner.cpp`: metadata control files stay out of sorting queues, including hidden recursive scans.
- `tests/unit/test_folder_tree_llm_router.cpp`: default description-preserving literal reuse with validation, metadata in tournament finalists, and all four combinations of the opt-in purpose-comparison and bounded reconsideration controls.
- `tests/unit/test_content_context_routing.cpp`: actual route-cache invalidation after metadata edits or policy changes, full evidence and schema preservation through existing-folder reuse after abstention, and prior pending-proposal/numbering safeguards.

Run `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[folder-purpose],[llm-routing],[content-routing],FolderTreeCatalog*"`.
See `docs/folder-purposes.md` for the versioned user-supplied metadata format.

`tests/unit/test_llm_request_runner.cpp` covers deadline cleanup on success/errors, joining noncooperative timed-out workers, and cooperative cancellation before reusing or destroying a client. These tests use injected clients and millisecond deadlines, without loading a model.

Run these additional focused checks with `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[llm-routing],[prompt-budget],[llm-request]"`.

Run just the deterministic proposal-deduplication regressions with `QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[folder-plan]"`.

### `tests/unit/test_app_test_runner.cpp`

#### Test case: AppTestRunner runs whitelist self-test suite
Purpose: Ensure the production self-test runner can execute the whitelist suite successfully.
Setup: Construct `AppTestRunner` with the `whitelist` suite selector.
Procedure: Run the suite and inspect aggregate and case-level results.
Expected outcome: Three whitelist self-test cases run and all pass.
Run: `./build-tests/ai_file_sorter_tests "AppTestRunner runs whitelist self-test suite"`

#### Test case: AppTestRunner rejects unknown self-test suite
Purpose: Verify unsupported self-test suite names fail clearly.
Setup: Construct `AppTestRunner` with an unknown suite selector.
Procedure: Run the suite and inspect the aggregate result.
Expected outcome: The runner returns an error, no cases are executed, and the aggregate result fails.
Run: `./build-tests/ai_file_sorter_tests "AppTestRunner rejects unknown self-test suite"`

### `tests/unit/test_app_theme.cpp`

#### Test case: AppTheme appends Windows dark-mode opt-in only when appropriate
Purpose: Ensure the Windows Qt platform string enables dark mode without clobbering unrelated or already-explicit platform settings.
Setup: Provide empty, Windows, Windows-with-options, Windows-with-existing-darkmode, and non-Windows platform strings.
Procedure: Call `AppTheme::windows_platform_dark_mode_spec()` for each input.
Expected outcome: Empty or plain Windows inputs gain `darkmode=2`, existing `darkmode=` values stay unchanged, and non-Windows platforms are preserved.
Run: `./build-tests/ai_file_sorter_tests "AppTheme appends Windows dark-mode opt-in only when appropriate"`

#### Test case: AppTheme review stylesheet follows the active palette
Purpose: Prevent the review dialog from hardcoding light-only colors when the app palette is dark.
Setup: Create a dark `QPalette` with explicit base, text, button, and highlight colors.
Procedure: Build the review-dialog stylesheet through `AppTheme::review_dialog_style_sheet()`.
Expected outcome: The stylesheet contains the dark palette colors and no longer includes the old light hardcoded tokens.
Run: `./build-tests/ai_file_sorter_tests "AppTheme review stylesheet follows the active palette"`

#### Test case: AppTheme ignores broken light-mode alternate row colors
Purpose: Prevent light-mode lists from inheriting pathological black alternate-row colors from the native Windows palette.
Setup: Create a light `QPalette` whose `AlternateBase` is black even though the main base color is white.
Procedure: Build the file-listing stylesheet through `AppTheme::file_listing_panel_style_sheet()`.
Expected outcome: The stylesheet uses a derived near-white alternate row color instead of the broken black `AlternateBase`.
Run: `./build-tests/ai_file_sorter_tests "AppTheme ignores broken light-mode alternate row colors"`

#### Test case: Progress dialog palette changes do not recursively rewrite styles
Purpose: Prevent Qt palette-change notifications from repeatedly reapplying the same progress-dialog stylesheet.
Setup: Create a headless Qt application context and construct a progress dialog.
Procedure: Send repeated `QEvent::PaletteChange` events to the dialog.
Expected outcome: The dialog keeps its initial stylesheet and does not recursively rewrite it.
Run: `./build-tests/ai_file_sorter_tests "Progress dialog palette changes do not recursively rewrite styles"`

### `tests/unit/test_category_date_suffix.cpp`

#### Test case: CategoryDateSuffix appends generated date suffixes once
Purpose: Ensure generated category date suffixes remain deterministic display overlays.
Setup: Provide base categories and existing suffixed categories for document and image date formats.
Procedure: Append generated date suffixes.
Expected outcome: Base categories receive one suffix, already suffixed categories are unchanged, and empty dates leave the category unchanged.
Run: `./build-tests/ai_file_sorter_tests "CategoryDateSuffix appends generated date suffixes once"`

#### Test case: CategoryDateSuffix strips exact generated date suffixes
Purpose: Verify exact generated date suffixes can be removed before canonical storage.
Setup: Provide category labels with document and image date suffixes.
Procedure: Strip matching and non-matching generated suffixes.
Expected outcome: Matching suffixes are removed and non-matching suffixes are preserved.
Run: `./build-tests/ai_file_sorter_tests "CategoryDateSuffix strips exact generated date suffixes"`

#### Test case: CategoryDateSuffix strips generated suffixes by kind
Purpose: Support legacy cache cleanup without needing to re-extract metadata first.
Setup: Provide document-style, image-style, and malformed suffixed category labels.
Procedure: Strip suffixes by expected file kind.
Expected outcome: Only valid suffixes for the requested kind are removed.
Run: `./build-tests/ai_file_sorter_tests "CategoryDateSuffix strips generated suffixes by kind"`

### `tests/unit/test_local_inference_options.cpp`

Run: `./build-tests/ai_file_sorter_tests "Local inference options*"`

Covers unchanged native defaults, injected/environment sampling, worker and batch controls,
and rejection of malformed, nonfinite, overflowing or contradictory overrides.

### `tests/unit/test_local_llm_backend.cpp` (skipped when `GGML_USE_METAL` is defined)

#### Test case: detect_preferred_backend reads environment
Purpose: Verify that the backend preference resolver honors the explicit environment override.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND` to `cuda` via an environment guard.
Procedure: Call `detect_preferred_backend()` through the test access layer.
Expected outcome: The detected preference is `Cuda`.
Run: `./build-tests/ai_file_sorter_tests "detect_preferred_backend reads environment"`

#### Test case: Document categorization uses a document-specific system prompt
Purpose: Ensure both analyzable and legacy Office document files use the document-oriented categorization instructions instead of the generic file prompt, including the new allowed-main-category restriction.
Setup: Provide representative `.pdf` and `.doc` paths to the local LLM test access layer.
Procedure: Build the categorization system prompt for each file.
Expected outcome: Both prompts reference filesystem-oriented document categorization guidance and omit the generic installer guidance.
Run: `./build-tests/ai_file_sorter_tests "Document categorization uses a document-specific system prompt"`

#### Test case: Document categorization uses a document-specific user prompt
Purpose: Ensure both summarized document files and legacy Office document files use the dedicated user prompt shape.
Setup: Provide a `.pdf` file name with a `Document summary:` payload, a legacy `.doc` file name without a summary, and a sample consistency context block.
Procedure: Build the categorization user prompt through the local LLM test access layer for both files.
Expected outcome: Both prompts start with the document-specific instruction text, include file name and path, keep the shared guidance, and omit the generic `Full path:` framing; only the summarized file includes a `Document summary:` line.
Run: `./build-tests/ai_file_sorter_tests "Document categorization uses a document-specific user prompt"`

#### Test case: Image categorization uses refined local prompts when refined mode is requested
Purpose: Ensure the local image prompt path relaxes the fixed `Images` bucket when `More refined` guidance is present.
Setup: Provide an image prompt path with an `Image description:` payload and a consistency context block starting with `Sorting style: More refined`.
Procedure: Build both the categorization system prompt and user prompt through the local LLM test access layer.
Expected outcome: The system prompt allows a content-specific main category, and the user prompt switches to the generic `<Main category> : <Subcategory>` answer format instead of forcing `Images : <Subcategory>`.
Run: `./build-tests/ai_file_sorter_tests "Image categorization uses refined local prompts when refined mode is requested"`

#### Test case: Generic file categorization user prompt includes explicit answer format
Purpose: Keep the generic file prompt short while still forcing the model back into the strict `<Main category> : <Subcategory>` response shape.
Setup: Provide a representative software-like file name and a sample allowed-main-category block.
Procedure: Build the generic categorization user prompt through the local LLM test access layer.
Expected outcome: The prompt includes the file name, allowed main categories, and an explicit one-line answer template, while omitting the parent path.
Run: `./build-tests/ai_file_sorter_tests "Generic file categorization user prompt includes explicit answer format"`

#### Test case: CPU backend is honored when forced
Purpose: Ensure the GPU layer count is forced to CPU when the backend is set to CPU.
Setup: Create a temporary GGUF model file and set `AI_FILE_SORTER_GPU_BACKEND=cpu`. Ensure no CUDA disable flag or layer override is set.
Procedure: Call `prepare_model_params_for_testing()` for the temporary model.
Expected outcome: `n_gpu_layers` is `0`.
Run: `./build-tests/ai_file_sorter_tests "CPU backend is honored when forced"`

#### Test case: CUDA backend can be forced off via GGML_DISABLE_CUDA
Purpose: Confirm that the global CUDA disable flag overrides a CUDA backend preference.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=cuda` and `GGML_DISABLE_CUDA=1`. Inject a backend-availability probe that reports CUDA available.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` is `0`, indicating CPU fallback.
Run: `./build-tests/ai_file_sorter_tests "CUDA backend can be forced off via GGML_DISABLE_CUDA"`

#### Test case: CUDA override is applied when backend is available
Purpose: Validate that an explicit layer override is used when the ggml CUDA backend is available, even if backend memory metrics are absent.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=cuda`, set `AI_FILE_SORTER_N_GPU_LAYERS=7`, inject a backend-availability probe for CUDA, and inject a backend-memory probe that returns no metrics.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` equals `7`.
Run: `./build-tests/ai_file_sorter_tests "CUDA override is applied when backend is available"`

#### Test case: LocalLLMClient builds a descending GPU-layer retry ladder from optimistic and conservative estimates
Purpose: Ensure GPU model-load retries probe a deterministic sequence before giving up on the backend.
Setup: Provide an optimistic layer count of `20` and a conservative layer count of `15`.
Procedure: Build the retry ladder through the LocalLLM test access helper.
Expected outcome: The ladder is exactly `20, 15, 11, 8, 6, 4, 3, 2, 1`, with each retry smaller than the last.
Run: `./build-tests/ai_file_sorter_tests "LocalLLMClient builds a descending GPU-layer retry ladder from optimistic and conservative estimates"`

#### Test case: LocalLLMClient deduplicates matching retry estimates before reducing GPU layers
Purpose: Avoid redundant GPU reload attempts when optimistic and conservative estimates are the same.
Setup: Provide matching optimistic and conservative layer counts of `15`.
Procedure: Build the retry ladder through the LocalLLM test access helper.
Expected outcome: The ladder starts at `15` once and then descends to `11, 8, 6, 4, 3, 2, 1` without duplicate entries.
Run: `./build-tests/ai_file_sorter_tests "LocalLLMClient deduplicates matching retry estimates before reducing GPU layers"`

#### Test case: Metal layer estimator honors constrained device memory metrics
Purpose: Ensure Metal layer estimation uses reported device memory headroom instead of assuming abundant system memory.
Setup: Create a temporary GGUF model and estimate layers once with tight Metal memory metrics and once with larger metrics.
Procedure: Call `estimate_metal_layers_for_testing()` for both memory snapshots.
Expected outcome: The constrained estimate is positive but lower than the abundant estimate, while the abundant estimate reaches all model layers.
Run: `./build-tests/ai_file_sorter_tests "Metal layer estimator honors constrained device memory metrics"`

#### Test case: CUDA backend reports low GPU memory before load
Purpose: Ensure CUDA preflight checks fall back to CPU before model load when the ggml CUDA backend reports too little available VRAM.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=cuda`, leave the layer override unset, inject a backend-availability probe for CUDA, and inject backend memory with extremely low free memory.
Procedure: Call `prepare_model_params_result_for_testing()` for a temporary model with enough layers to exceed the reported budget.
Expected outcome: `n_gpu_layers` is `0` and the captured status is `GpuLowMemoryFallbackToCpu`.
Run: `./build-tests/ai_file_sorter_tests "CUDA backend reports low GPU memory before load"`

#### Test case: CUDA backend falls back to CPU when backend memory metrics are unavailable
Purpose: Ensure CUDA preflight declines GPU offload instead of hanging or guessing when the ggml CUDA backend cannot report memory metrics and no explicit layer override is set.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=cuda`, leave the layer override unset, inject a backend-availability probe for CUDA, and inject a backend-memory probe that returns no data.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` is `0`, indicating a safe CPU fallback.
Run: `./build-tests/ai_file_sorter_tests "CUDA backend falls back to CPU when backend memory metrics are unavailable"`

#### Test case: Auto backend prefers CUDA when both backends are possible
Purpose: Verify that automatic backend selection uses CUDA before Vulkan.
Setup: Leave `AI_FILE_SORTER_GPU_BACKEND` unset, clear `GGML_DISABLE_CUDA`, set `AI_FILE_SORTER_N_GPU_LAYERS=7`, inject a backend-availability probe that reports CUDA available, and inject a backend-memory probe that returns no metrics.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` equals `7`, proving the auto path chose CUDA without consulting Vulkan first.
Run: `./build-tests/ai_file_sorter_tests "Auto backend prefers CUDA when both backends are possible"`

#### Test case: Auto backend falls back to Vulkan when CUDA is disabled
Purpose: Ensure automatic backend selection still reaches Vulkan when CUDA is globally disabled.
Setup: Leave `AI_FILE_SORTER_GPU_BACKEND` unset, set `GGML_DISABLE_CUDA=1`, set `AI_FILE_SORTER_N_GPU_LAYERS=12`, and inject a Vulkan-available probe.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` equals `12`, proving the auto path fell through to Vulkan instead of CPU.
Run: `./build-tests/ai_file_sorter_tests "Auto backend falls back to Vulkan when CUDA is disabled"`

#### Test case: CUDA fallback when no GPU is available
Purpose: Ensure CUDA preference falls back when no ggml CUDA backend is detected.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=cuda`, leave layer override unset, and inject a backend-availability probe that reports CUDA unavailable.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` is `0`.
Run: `./build-tests/ai_file_sorter_tests "CUDA fallback when no GPU is available"`

#### Test case: Vulkan backend honors explicit override
Purpose: Check that Vulkan backend respects a specific GPU layer override.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=vulkan`, set `AI_FILE_SORTER_N_GPU_LAYERS=12`, and provide a memory probe that returns no data.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` equals `12`.
Run: `./build-tests/ai_file_sorter_tests "Vulkan backend honors explicit override"`

#### Test case: Vulkan backend derives layer count from memory probe
Purpose: Verify that Vulkan backend derives a sensible layer count from reported GPU memory.
Setup: Use a model with 48 blocks, set `AI_FILE_SORTER_GPU_BACKEND=vulkan`, and inject a probe reporting a 3 GB discrete GPU.
Procedure: Call `prepare_model_params_for_testing()`.
Expected outcome: `n_gpu_layers` is greater than `0` and less than or equal to `48`.
Run: `./build-tests/ai_file_sorter_tests "Vulkan backend derives layer count from memory probe"`

#### Test case: Vulkan backend reports low GPU memory before load
Purpose: Ensure Vulkan preflight checks fall back to CPU before model load when available VRAM is too low.
Setup: Set `AI_FILE_SORTER_GPU_BACKEND=vulkan`, leave the layer override unset, inject a Vulkan-available probe, and inject backend memory with extremely low free memory.
Procedure: Call `prepare_model_params_result_for_testing()` for a temporary model with enough layers to exceed the reported budget.
Expected outcome: `n_gpu_layers` is `0` and the captured status is `GpuLowMemoryFallbackToCpu`.
Run: `./build-tests/ai_file_sorter_tests "Vulkan backend reports low GPU memory before load"`

### `tests/unit/test_local_llm_prompt_builder.cpp`

#### Test case: LocalLLMPromptBuilder preserves specialized prompt routing
Purpose: Verify the extracted prompt builder still selects image, document, directory, and folder-tree system prompts from the target context.
Setup: Provide representative image-description, document, directory, and folder-tree prompt contexts.
Procedure: Build system and user prompts through `LocalLLMPromptBuilder`.
Expected outcome: Each target gets its specialized prompt text, and folder-tree prompts request JSON with a relative path and creation flag while retaining existing/new-folder guidance.
Run: `./build-tests/ai_file_sorter_tests "LocalLLMPromptBuilder preserves specialized prompt routing"`

#### Test case: LocalLLMPromptBuilder strips image guidance from image prompts only
Purpose: Keep image categorization prompts concise by removing duplicated image-specific guidance while preserving whitelist context.
Setup: Provide an image prompt path with a visual description and consistency context containing image guidance plus allowed categories.
Procedure: Build the user prompt through `LocalLLMPromptBuilder`.
Expected outcome: The image guidance block is removed, while allowed categories and the image description remain.
Run: `./build-tests/ai_file_sorter_tests "LocalLLMPromptBuilder strips image guidance from image prompts only"`

#### Test case: LocalLLMPromptBuilder shrinks long analysis sections before truncating prompt
Purpose: Ensure context fallback retries trim long document or image analysis sections without losing category restrictions or answer-format instructions.
Setup: Build a document prompt containing a long `Document summary:` section.
Procedure: Shrink the prompt for a retry attempt.
Expected outcome: The summary is shortened with an ellipsis and the allowed-category and answer-format sections remain present.
Run: `./build-tests/ai_file_sorter_tests "LocalLLMPromptBuilder shrinks long analysis sections before truncating prompt"`

### `tests/unit/test_analysis_runtime_lock.cpp`

#### Test case: AnalysisRuntimeLock serializes active jobs and persists metadata
Purpose: Ensure the shared runtime lock allows only one analysis owner and writes status metadata for other entry points.
Setup: Create a writable temporary runtime directory and acquire the lock as the GUI owner.
Procedure: Read the persisted metadata, attempt a competing Explorer-worker lock, release the GUI lease, and retry the Explorer-worker acquisition.
Expected outcome: The competing acquisition is rejected while the GUI lease is active, metadata reflects the GUI job, and the Explorer-worker lease succeeds after release.
Run: `./build-tests/ai_file_sorter_tests "AnalysisRuntimeLock serializes active jobs and persists metadata"`

#### Test case: AnalysisRuntimeLock owner strings are stable
Purpose: Keep persisted lock owner values compatible across GUI, Explorer worker, and headless entry points.
Setup: Use each supported runtime-lock owner enum.
Procedure: Convert owners to strings and parse strings back to owners.
Expected outcome: `gui`, `explorerWorker`, and `headless` round-trip to the expected owners, while unknown strings parse as `Unknown`.
Run: `./build-tests/ai_file_sorter_tests "AnalysisRuntimeLock owner strings are stable"`

### `tests/integration/test_headless_stdout.py`

Run: `ctest --test-dir build-tests -C Release -R '^headless_stdout_contract$' --output-on-failure`
after rebuilding `ai_file_sorter_tests` with Python 3 available at configure time.
That target also builds the production executable used by these tests. For a direct
run: `python3 tests/integration/test_headless_stdout.py --app build-tests/aifilesorter -v`
(use the built configuration's executable path on Windows).

All cases launch the real app from a temporary working directory with isolated
settings, logs and fixtures; no model, network API or existing user files are
needed. On macOS, inherited `DYLD_*` overrides are removed. CMake automatically
adds `--check-macos-pdfium` for embedded-PDFium macOS builds; pass it on a direct
run to enable the relocation case below.

| Test case | Procedure and expected outcome |
| --- | --- |
| `test_review_only_stdout_is_json_and_diagnostics_use_stderr` | Analyze an empty folder in review-only mode, with and without development/console-log flags. Every nonempty stdout line is a versioned JSON object, the final record matches the status file, startup/runtime logs appear on stderr, and the source folder stays empty. |
| `test_analysis_failure_preserves_json_stdout` | Submit files from different source folders. The app rejects this unsupported selection and emits valid JSON status records ending in `failed`, with diagnostics on stderr. |
| `test_saved_plan_apply_stdout_is_json` | Apply a saved rename plan to a temporary fixture. Only JSON status records appear on stdout, the status file matches the final record, and the expected rename preserves the file contents. |
| `test_help_is_usage_text_without_log_lines` | Request `--headless-help`. Stdout starts with usage text and contains no startup logs; those appear on stderr. |
| `test_legacy_explorer_fallback_keeps_stdout_json` | Run an empty-folder analysis with a legacy Explorer sidecar, an explicit modern mode, an unrelated job ID, and no sidecar. Only the legacy sidecar produces the compatibility diagnostic on stderr; stdout stays JSON and config bytes stay unchanged. |
| `test_macos_embedded_pdfium_loads_beside_relocated_app` | Copy the executable and embedded PDFium runtime into a path containing spaces and Japanese text, then analyze an empty folder from a different working directory without loader search-path overrides. Status completes successfully and dyld confirms the relocated adjacent PDFium copy is loaded. Requires `--check-macos-pdfium`; skipped for other build profiles. |
| `test_invalid_arguments_use_stderr` | Supply an unsupported operation. Stdout is empty, stderr contains diagnostics/usage, and the exit code is the usage-error code. |

### `tests/unit/test_headless_analysis_command.cpp`

#### Test case: HeadlessAnalysisCommand parses operation paths and status file
Purpose: Verify the Explorer-facing command contract accepts operation, path, status-file, and job-id options.
Setup: Create a temporary input file and build an argv vector for `--headless`.
Procedure: Parse the arguments.
Expected outcome: The command is marked requested, consumes the headless arguments, resolves the operation, and preserves the supplied path, status file, and job id.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand parses operation paths and status file"`

#### Test case: HeadlessAnalysisCommand parses apply mode flags
Purpose: Verify headless callers can explicitly request review-only or auto-apply behavior.
Setup: Create a temporary input file and build argv vectors with `--review-only` and `--headless-auto-apply`.
Procedure: Parse both argument sets.
Expected outcome: The parsed options select `ReviewOnly` and `AutoApply` respectively without validation errors.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand parses apply mode flags"`

#### Test case: HeadlessAnalysisCommand parses include subdirectories override
Purpose: Verify headless callers can override recursive scanning for integration-specific settings.
Setup: Create a temporary input file and build argv vectors with `--include-subdirectories` and `--headless-no-include-subdirectories`.
Procedure: Parse both argument sets.
Expected outcome: The parsed options preserve the requested include-subdirectories override values without validation errors.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand parses include subdirectories override"`

#### Test case: HeadlessAnalysisCommand parses settings overrides file
Purpose: Verify Explorer and other integrations can provide a JSON settings overlay for a headless run.
Setup: Create a temporary input file and settings-overrides path, then build an argv vector with `--settings-overrides-file`.
Procedure: Parse the arguments.
Expected outcome: The parsed options preserve the supplied overrides file path without validation errors.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand parses settings overrides file"`

#### Test case: HeadlessAnalysisCommand parses saved review apply requests
Purpose: Verify the headless CLI accepts applying a previously saved review plan.
Setup: Create temporary review/status paths and build an argv vector with `--headless-apply`.
Procedure: Parse the arguments.
Expected outcome: The parsed options select `ApplyReview`, preserve the review file, status file, and job id, and produce no validation errors.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand parses saved review apply requests"`

#### Test case: HeadlessAnalysisCommand reports busy runtime lock
Purpose: Ensure the headless command reports an existing Explorer/GUI analysis lock instead of running concurrently.
Setup: Hold an `AnalysisRuntimeLock` as an Explorer worker and prepare a headless command with a status file.
Procedure: Run the command.
Expected outcome: The command exits with the busy code, writes `blocked` status JSON, and includes the lock owner metadata.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand reports busy runtime lock"`

#### Test case: HeadlessAnalysisCommand runs categorization for an empty folder
Purpose: Verify the headless command can execute the real analysis workflow for a folder target without invoking an LLM when no entries are pending.
Setup: Create a temporary empty target folder, isolate app settings under a temporary config root, and prepare a headless categorize command with a status file.
Procedure: Run the command and inspect the final status JSON and runtime lock.
Expected outcome: The command exits successfully, writes `completed` status JSON with zero review entries, and leaves no held runtime lock behind.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand runs categorization for an empty folder"`

#### Test case: HeadlessAnalysisCommand honors stop marker for headless jobs
Purpose: Verify Explorer can request cooperative cancellation of a headless analysis run through the status sidecar stop marker.
Setup: Create a temporary empty target folder, isolate app settings, prepare a status file path, and create the matching `.stop` marker before running the command.
Procedure: Run the command and inspect the final status JSON and runtime lock.
Expected outcome: The command exits with the user-cancellation failure code, writes `cancelled` status JSON, and leaves no held runtime lock behind.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand honors stop marker for headless jobs"`

#### Test case: HeadlessAnalysisCommand reports LLM setup action when categorization has no LLM
Purpose: Ensure Explorer/headless categorization reports a machine-readable setup action when first-run settings have no usable LLM.
Setup: Create a temporary target folder with one uncached file, isolate app settings under a temporary config root, and prepare a headless categorize command with a status file.
Procedure: Run the command and inspect the final status JSON and runtime lock.
Expected outcome: The command exits with failure, writes `blocked` status JSON with `actionRequired: select_llm`, includes the setup error, and leaves no held runtime lock behind.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand reports LLM setup action when categorization has no LLM"`

#### Test case: HeadlessAnalysisCommand applies cached categorization for a folder
Purpose: Verify the headless review/apply layer moves categorized files and emits machine-readable review/apply details.
Setup: Create a temporary target folder containing one file, disable headless review-before-apply in isolated settings, insert a cached `Documents / Reports` categorization for that file, and prepare a headless categorize command.
Procedure: Run the command, inspect the moved file, and read the final status JSON.
Expected outcome: The command exits successfully, moves the file into the category/subcategory folder, saves an undo plan, and writes review/apply counts with one moved entry.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand applies cached categorization for a folder"`

#### Test case: HeadlessAnalysisCommand prepares review before applying by default
Purpose: Ensure Explorer/headless jobs honor the review-before-apply default and do not move files silently.
Setup: Create a temporary target folder containing one cached `Documents / Reports` file with isolated settings.
Procedure: Run the headless categorize command without an auto-apply override, inspect the file locations, and read the final status JSON.
Expected outcome: The command exits successfully with `review_required`, leaves the source file in place, reports a review payload and review plan file, and reports zero moved/renamed/skipped apply counts.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand prepares review before applying by default"`

#### Test case: HeadlessAnalysisCommand preserves legacy Explorer sorting through review and apply
Purpose: Keep extension 1.0.x category previews and edits consistent with the app's actual destinations.
Setup: Cache a selected file beside an uncached sibling; configure an archive destination and existing-folder sorting, or remove the saved sorting-mode key to model an older config.
Procedure: Run an `explorer-` job with a legacy settings sidecar in review-only mode, edit the category in the saved plan as the old extension does, and apply the approved plan. Cover categorize and categorize-and-rename operations.
Expected outcome: The plan uses generated categories under the selected source folder, honors the reviewed filename and edited category, leaves the sibling untouched, and preserves every app config byte.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand preserves legacy Explorer sorting through review and apply"`

#### Test case: HeadlessAnalysisCommand preserves UTF-8 filenames in review status
Purpose: Prevent non-ASCII file names from being corrupted when headless jobs serialize review/status JSON.
Setup: Create a cached review-only categorization for a file name containing accented Latin, Chinese, and Hindi characters.
Procedure: Run the headless categorize command in review-only mode and inspect the emitted status JSON review entry.
Expected outcome: The file name and source/destination paths preserve the exact UTF-8 text and contain no Unicode replacement characters.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand preserves UTF-8 filenames in review status"`

#### Test case: HeadlessAnalysisCommand applies saved review plan
Purpose: Verify approval can apply the exact saved headless review plan without rerunning analysis.
Setup: Create a cached categorization, run the default review-required command, and read the generated review plan path.
Procedure: Run `HeadlessAnalysisCommand` in `ApplyReview` mode against the saved review plan.
Expected outcome: The command moves the file according to the saved plan, writes `completed` status JSON, preserves the review plan path in status, and records moved/undo counts.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand applies saved review plan"`

#### Test case: HeadlessAnalysisCommand categorizes only a selected file target
Purpose: Verify a single file target runs the parent-folder workflow but applies only the selected file.
Setup: Create a temporary target folder with one cached selected file and one uncached sibling, then pass the selected file path to the headless categorize command.
Procedure: Run the command, inspect the selected and sibling files, and read the final status JSON.
Expected outcome: Only the selected file is moved, the sibling remains in place, and the review/apply counts report one moved entry.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand categorizes only a selected file target"`

#### Test case: HeadlessAnalysisWorkflowHost enables analysis required by sorting renames

Purpose: Verify opted-in picture/document rename choices activate their own content analysis independently of main-app defaults and contradictory analysis-off overrides. Other groups retain their preferences; legacy combined and strict sort-only semantics remain unchanged.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost enables analysis required by sorting renames"`

#### Test case: HeadlessAnalysisCommand sorts and renames documents with main-app analysis disabled

Purpose: Verify Explorer's document rename choice produces a real review/apply result when main-app content analysis and ordinary sorting are disabled.

Setup: Create a fresh selected document and an unselected sibling; keep analysis and renaming off in persisted settings and use a loopback text API fixture.

Procedure: Request document-only renaming through opted-in combined-task overrides, with analysis omitted or explicitly false, using review-only and automatic apply.

Expected: Real document contents reach the local API and produce the selected file's new name in place. The unselected contents are never sent. Review mode changes nothing; the sibling and saved settings remain unchanged.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand sorts and renames documents with main-app analysis disabled"`

#### Test case: HeadlessAnalysisCommand honors file-type filters throughout sorting

Purpose: Verify sorting and combined sort/rename requests restrict analysis, review, and apply to supported picture/document groups, including when content analysis is off.

Setup: Cache picture, document, video, and binary files beside a child folder. Set persisted filters opposite to the per-task overrides.

Procedure: Exercise picture-only, document-only, and combined filters with folder/file selections and review-only/automatic apply.

Expected: Only the permitted picture/document entries appear or move; media, binary files, whole folders, and saved settings remain unchanged.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand honors file-type filters throughout sorting"`

#### Test case: HeadlessAnalysisWorkflowHost preserves sorting file-type filters

Purpose: Verify sorting preserves inherited and explicit processing filters for every filter combination, while explicit Rename clears them without changing saved settings or enabling content analysis during sorting.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost preserves sorting file-type filters"`

#### Test case: HeadlessAnalysisCommand sorts media with independent metadata naming

Purpose: Verify audio/video metadata naming works during sorting independently of picture/document rename settings, including cached categories with or without filename suggestions.

Setup: Create selected and unselected audio/video fixtures with embedded title metadata. Exercise fresh files, cached categorization, and cached naming with opposite persisted metadata preferences.

Procedure: Run opted-in combined sorting with metadata naming on/off through review-only and automatic apply. Fresh categorization uses a loopback API; cached cases require no model request.

Expected: Enabled naming retains a cached filename or derives one from metadata; disabled naming moves the file under its original name. Review changes nothing. Apply moves and optionally renames only the selected file. Saved preferences remain unchanged.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand sorts media with independent metadata naming"`

#### Test case: HeadlessAnalysisCommand explicitly renames selected media despite disabled file-type preferences

Purpose: Verify explicit rename handles uncached audio/video independently of disabled or partially enabled picture/document defaults, without moving files or changing saved settings.

Setup: Create selected MP4/M4A files with embedded title metadata and an unselected sibling; disable content analysis and media naming and exercise all picture/document rename checkbox combinations.

Procedure: Run the real headless command with automatic apply, review-only, and missing-metadata sections.

Expected: Metadata supplies the selected file's new name in place; the sibling and saved config stay unchanged. Review-only leaves files untouched, and missing metadata preserves the original name.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand explicitly renames selected media despite disabled file-type preferences"`

#### Test case: HeadlessAnalysisCommand applies cached rename for a folder
Purpose: Verify the headless rename operation applies cached suggested names without moving files into category folders.
Setup: Create a temporary target folder containing a document, enable document rename suggestions in isolated settings, and insert a cached category row with a suggested filename.
Procedure: Run the headless rename command, inspect the renamed file, and read the final status JSON.
Expected outcome: The command exits successfully, renames the file in place, saves an undo plan, and reports one renamed entry with zero moved entries.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand applies cached rename for a folder"`

#### Test case: HeadlessAnalysisCommand renames only a selected file target
Purpose: Verify a single file rename target applies only that file's cached suggested name.
Setup: Create a temporary target folder with one cached selected rename suggestion and one uncached sibling, then pass the selected file path to the headless rename command.
Procedure: Run the command and inspect both source/destination pairs and final status JSON.
Expected outcome: Only the selected file is renamed, the sibling remains in place, and the apply counts report one renamed entry.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand renames only a selected file target"`

#### Test case: HeadlessAnalysisCommand skips rename when no cached suggestion exists
Purpose: Verify rename-only headless apply skips files that have no suggested filename.
Setup: Create a temporary target folder containing a cached categorized file without a suggested name.
Procedure: Run the headless rename command and inspect the source file and final status JSON.
Expected outcome: The command exits successfully, leaves the source file in place, and reports one skipped entry with zero moved or renamed entries.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand skips rename when no cached suggestion exists"`

#### Test case: HeadlessAnalysisCommand applies cached categorize and rename for a folder
Purpose: Verify the combined headless operation moves categorized files while applying cached suggested names.
Setup: Create a temporary target folder containing a document, enable document rename suggestions, and insert a cached `Documents / Reports` categorization with a suggested filename.
Procedure: Run the headless categorize-and-rename command, inspect the destination file, and read the final status JSON. Cover omitted and explicitly false `respectRenamePreferences` values, independent per-type preferences, disabled document renaming, and rename-without-moving.
Expected outcome: Legacy combined requests retain cached renaming even with content analysis off. Opted-in requests follow their per-type choices, including keeping renamed documents in place. Apply counts and destinations match each case, and an undo plan is saved.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand applies cached categorize and rename for a folder"`

#### Test case: HeadlessAnalysisCommand applies same-folder multi-select only
Purpose: Verify same-folder multi-select file targets are applied without touching unselected siblings.
Setup: Create a temporary target folder with two cached selected files and one uncached sibling, then pass two file paths to the headless categorize command.
Procedure: Run the command, inspect selected and unselected files, and read the final status JSON.
Expected outcome: Only the two selected files are moved, the unselected file remains in place, and the review/apply counts report two moved entries.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand applies same-folder multi-select only"`

#### Test case: HeadlessReviewApplyService uses display folders and canonical storage
Purpose: Verify headless apply mirrors the review dialog by moving into display-label folders while storing canonical taxonomy labels.
Setup: Create a temporary file with a date-suffixed display category and canonical category metadata.
Procedure: Apply the headless review plan with recursive cache updates enabled, inspect the moved file, and read the updated cache row.
Expected outcome: The file is moved into the display category/subcategory path, an undo plan is saved, and the cache row stores the canonical category.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService uses display folders and canonical storage"`

#### Test case: HeadlessReviewApplyService moves folder-tree entries into existing targets
Purpose: Verify headless apply supports the existing-folder-structure sorting mode without creating new directories.
Setup: Create a target root with a pre-existing nested destination and one source file.
Procedure: Apply a folder-tree review entry whose target folder matches the existing destination.
Expected outcome: The file moves into the requested existing folder, no skip is reported, and compatibility category labels are derived from the folder path.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService moves folder-tree entries into existing targets"`

#### Test case: HeadlessReviewApplyService creates suggested folder-tree targets when allowed
Purpose: Ensure headless apply can create model-suggested folder-tree destinations only when that mode is explicitly allowed.
Setup: Create a target root with one source file and no matching destination folder.
Procedure: Apply a folder-tree review entry with new-folder creation enabled, then replay the saved undo plan.
Expected outcome: The missing destination folder is created, the file moves into it, the result marks the target folder as suggested/new, and undo removes the app-created folder chain.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService creates suggested folder-tree targets when allowed"`

#### Test case: HeadlessReviewApplyService records shared suggested target ownership
Purpose: Ensure every file moved into a folder created earlier in the same apply run carries the created-folder metadata.
Setup: Create two source files routed to the same non-existing suggested folder-tree target with new-folder creation enabled.
Procedure: Apply both entries and inspect the review-history rows.
Expected outcome: Both history rows record the same created destination folder chain, supporting selective undo in either order.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService records shared suggested target ownership"`

#### Test case: HeadlessReviewApplyService moves generated categories into custom destination root
Purpose: Verify generated-category apply can move files from an analyzed folder into a separate destination root.
Setup: Create separate source and destination folders, seed a cached source entry, and prepare a generated category/subcategory result.
Procedure: Apply the headless review plan with the destination root as `base_dir`.
Expected outcome: The file moves under the destination category/subcategory path, the old source cache row is removed, and the destination cache row is written.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService moves generated categories into custom destination root"`

#### Test case: HeadlessReviewApplyService deduplicates duplicate suggested filenames
Purpose: Ensure headless apply does not skip later files when several review entries suggest the same new filename.
Setup: Create two video files with the same suggested filename and the same destination category.
Procedure: Apply the headless review plan with suggested filenames enabled.
Expected outcome: Both files move successfully and receive `_1`/`_2` filename suffixes.
Run: `./build-tests/ai_file_sorter_tests "HeadlessReviewApplyService deduplicates duplicate suggested filenames"`

#### Test case: HeadlessAnalysisCommand rejects cross-folder file selections
Purpose: Ensure unsupported cross-folder file selections release the runtime lock.
Setup: Prepare a headless rename command with two file targets in different parent folders and a writable runtime directory.
Procedure: Run the command and then inspect the runtime lock.
Expected outcome: The command exits with the unsupported code, writes `failed` status JSON mentioning same-folder selections, and leaves no held runtime lock behind.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand rejects cross-folder file selections"`

### `tests/unit/test_headless_settings_overrides_json.cpp`

#### Test case: HeadlessSettingsOverridesJson scopes legacy Explorer defaults to missing sorting modes
Purpose: Limit generated-category compatibility to legacy Explorer sidecars without changing the generic JSON parser or other callers.
Procedure: Parse sidecars with Explorer and unrelated job IDs; cover omitted modes, both explicit modes, and explicit invalid values.
Expected outcome: Only an `explorer-` job whose object omits `sortingMode` receives the generated-category fallback. Other fields survive; explicit modes are honored, and invalid values retain normal inheritance behavior.
Run: `./build-tests/ai_file_sorter_tests "HeadlessSettingsOverridesJson scopes legacy Explorer defaults to missing sorting modes"`

#### Test case: HeadlessAnalysisWorkflowHost respects explicit per-type rename preferences
Purpose: Verify that combined sorting and renaming honors independent picture/document settings without changing saved configuration.
Setup: Use an isolated configuration directory and construct the production headless host with explicit overrides.
Procedure: Cover JSON opt-in, omitted overrides, legacy queued tasks, picture-only and document-only renaming, rename-without-moving options, disabled groups, and the strict sort-only and rename-only operations.
Expected outcome: Explicit combined-operation preferences remain effective, legacy defaults remain compatible, and configuration bytes are unchanged. The cached combined-operation integration case also checks disabled document renaming and rename-without-moving output paths and apply counters.
Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost respects explicit per-type rename preferences"`

#### Test case: HeadlessAnalysisWorkflowHost resets destination while inheriting sorting preferences

Loads saved existing-tree sorting, an archive destination, and new-folder permission.
Checks that omitted/empty destination overrides use the analyzed root, an explicit root
is honored, sorting preferences remain inherited unless overridden, and all config bytes
and reloaded preferences remain unchanged. No model is loaded.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost resets destination while inheriting sorting preferences"`

#### Test case: HeadlessSettingsOverridesJson parses bounded independent filename word limits

Checks both JSON keys for every supported value, independent image/document values, clamping
of out-of-range and very large integers, and inheritance for omitted or malformed values.

Run: `./build-tests/ai_file_sorter_tests "HeadlessSettingsOverridesJson parses bounded independent filename word limits"`

#### Test case: HeadlessAnalysisWorkflowHost isolates filename word overrides from persisted preferences

Constructs the real headless host with neither, either, or both word limits overridden. Verifies
the effective limits, clamping of direct API values, unchanged config bytes during and after
the host lifetime, and unchanged preferences when settings are reloaded. No model is loaded.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost isolates filename word overrides from persisted preferences"`

#### Test case: HeadlessSettingsOverridesJson parses direct whitelist lists
Purpose: Verify headless settings override JSON can carry explicit whitelist categories, subcategories, sorting-mode options, and destination roots for deterministic integrations and tests.
Setup: Build a JSON object with `useWhitelist`, `activeWhitelist`, `allowedCategories`, `allowedSubcategories`, `sortingMode`, `destinationFolder`, and `suggestNewFolders`, including whitespace, an empty string, and a non-string value.
Procedure: Parse the object through `HeadlessSettingsOverridesJson`.
Expected outcome: The parser preserves the whitelist activation/name, returns trimmed category/subcategory lists with empty and non-string entries ignored, maps existing-folder sorting fields, and trims the destination folder.
Run: `./build-tests/ai_file_sorter_tests "HeadlessSettingsOverridesJson parses direct whitelist lists"`

### `tests/unit/test_headless_status_json.cpp`

#### Test case: HeadlessStatusJson handles temporary Windows replacement locks
Purpose: Ensure status publication survives a reader temporarily denying atomic replacement on Windows.
Procedure: Hold a status file open without delete sharing, publish on a worker, then either release the reader or retain it through the bounded retry window.
Expected: A temporary lock permits a complete new status; a persistent lock reports failure and preserves the previous valid JSON.
Run: `./build-tests/ai_file_sorter_tests "[status-sharing]"`


#### Test case: HeadlessStatusJson exports authoritative review destinations and routing explanations

Uses the real apply service in dry-run mode for existing trees, proposed folders, generated
categories, rename-only entries, unresolved targets, and duplicate suggested names. Checks
that saved plans match app-calculated destinations and names, routing explanations reach
status JSON, and tampered display destinations cannot redirect apply. Mismatched preview
counts/sources are rejected, and no source files or destination folders are changed.

Run: `./build-tests/ai_file_sorter_tests "HeadlessStatusJson exports authoritative review destinations and routing explanations"`

#### Test case: HeadlessStatusJson round-trips UTF-8 review plans
Purpose: Verify the extracted headless status/review JSON serializer preserves non-ASCII paths, filenames, and folder-tree target metadata.
Setup: Build a review plan containing accented Latin, Chinese, and Hindi text in file names and paths.
Procedure: Write the review plan with `HeadlessStatusJson`, read it back, and compare operation, paths, apply options, and entries.
Expected outcome: UTF-8 file names, suggested names, paths, folder-tree target fields, and apply options round-trip exactly.
Run: `./build-tests/ai_file_sorter_tests "HeadlessStatusJson round-trips UTF-8 review plans"`

### `tests/unit/test_single_instance_coordinator.cpp`

#### Test case: SingleInstanceCoordinator notifies the primary instance on relaunch
Purpose: Verify that a second launch notifies the already running primary process instead of becoming a second app instance.
Setup: Create a writable temporary runtime directory, point `AI_FILE_SORTER_SINGLE_INSTANCE_RUNTIME_DIR` at it, start one coordinator as the primary instance, and install an activation callback on it.
Procedure: Verify local socket binding is available, then start a second coordinator with the same instance id and wait for the primary callback to fire.
Expected outcome: When local sockets are available, the second coordinator reports that it is not primary and the first coordinator receives exactly the relaunch activation request. If the sandbox cannot bind local sockets, the test records that the activation handoff is skipped.
Run: `./build-tests/ai_file_sorter_tests "SingleInstanceCoordinator notifies the primary instance on relaunch"`

#### Test case: SingleInstanceCoordinator forwards secondary launch command payload
Purpose: Verify that a second launch can send a startup command to the already running primary process.
Setup: Create a writable temporary runtime directory, point `AI_FILE_SORTER_SINGLE_INSTANCE_RUNTIME_DIR` at it, start one coordinator as the primary instance, and install an activation callback that records the received message.
Procedure: Start a second coordinator with the same instance id, set its activation message to `show-review-history`, and wait for the primary callback to receive it.
Expected outcome: When local sockets are available, the second coordinator exits as non-primary and the first coordinator receives the `show-review-history` payload. If the sandbox cannot bind local sockets, the test records that the payload handoff is skipped.
Run: `./build-tests/ai_file_sorter_tests "SingleInstanceCoordinator forwards secondary launch command payload"`

#### Test case: SingleInstanceCoordinator allows different instance ids to coexist
Purpose: Ensure the coordinator only deduplicates launches that share the same logical app id.
Setup: Create a writable temporary runtime directory, point `AI_FILE_SORTER_SINGLE_INSTANCE_RUNTIME_DIR` at it, and create two coordinators with different unique instance ids.
Procedure: Acquire the primary-instance lock for both coordinators.
Expected outcome: Both coordinators become primary because they represent different logical applications.
Run: `./build-tests/ai_file_sorter_tests "SingleInstanceCoordinator allows different instance ids to coexist"`

### `tests/unit/test_analysis_control_rules.cpp`

Run `./build-tests/ai_file_sorter_tests "[analysis-controls]"` to exercise the settings rules without constructing a window.

- `Inactive analysis ignores saved filters and rename choices` checks that disabled analysis leaves other file types available.
- `File type filters and rename choices determine categorization` covers single, combined and unrestricted filters with mixed rename-only settings.
- `Collapsing analysis options preserves enabled choices` checks panel visibility and the image filename metadata option.
- `Sorting mode and scan settings govern shared controls` checks whitelist selection, recursive scanning, folder suggestions and folder creation during analysis.

### `tests/unit/test_main_app_image_options.cpp`

#### Test case: Image analysis checkboxes enable and enforce rename-only behavior
Purpose: Ensure the image analysis options enable correctly and enforce the rename-only rule.
Setup: Create dummy LLaVA model files, configure settings with image analysis and rename options off, construct `MainApp` with offscreen Qt, and stub the visual-LLM availability probe.
Procedure: Toggle the "Analyze picture files" checkbox on, then toggle the "Rename pictures without moving" checkbox on and attempt to unset "Offer to rename picture files".
Expected outcome: The option group enables when analysis is checked; enabling rename-only forces offer-rename on; disabling offer-rename clears rename-only.
Run: `./build-tests/ai_file_sorter_tests "Image analysis checkboxes enable and enforce rename-only behavior"`

#### Test case: Top-level analysis rows share the same leading edge
Purpose: Verify that top-level analysis controls align consistently in the main window.
Setup: Build `MainApp` with offscreen Qt and show the window so widget geometry is calculated.
Procedure: Compare the x-coordinate of the document analysis, image analysis, and audio/video metadata controls.
Expected outcome: All top-level analysis rows share the same leading edge.
Run: `./build-tests/ai_file_sorter_tests "Top-level analysis rows share the same leading edge"`

#### Test case: Analysis toggles use disclosure indicators instead of toolbutton arrows
Purpose: Ensure the image and document option groups use the app's custom disclosure styling.
Setup: Build `MainApp` with offscreen Qt.
Procedure: Inspect the image and document option toggle buttons through the test access layer.
Expected outcome: Both toggles are checkable and use `Qt::NoArrow`, leaving the visible indicator to the styled label.
Run: `./build-tests/ai_file_sorter_tests "Analysis toggles use disclosure indicators instead of toolbutton arrows"`

#### Test case: Main window controls expose accessibility metadata
Purpose: Verify the primary controls expose accessible names and label associations needed by screen readers.
Setup: Build `MainApp` with offscreen Qt and show the window so translated labels and buddies are applied.
Procedure: Inspect the folder label, path entry, main action buttons, and disclosure toggles through the widget tree and test access layer.
Expected outcome: The folder label is linked to the path entry as its buddy, the path entry inherits that accessible name, and the primary buttons and disclosure toggles expose non-empty accessible names.
Run: `./build-tests/ai_file_sorter_tests "Main window controls expose accessibility metadata"`

#### Test case: Progress dialog takes focus and exposes accessibility metadata
Purpose: Ensure analysis startup moves focus into the progress dialog and exposes accessible metadata for its key controls.
Setup: Build `MainApp` with offscreen Qt, construct a `CategorizationProgressDialog`, and configure it with a simple image-analysis stage.
Procedure: Show the progress dialog, process Qt events, and inspect the stop button, dialog metadata, and activity log widget.
Expected outcome: The dialog becomes the active window, the stop button receives focus, and the dialog and log view expose non-empty accessible names or descriptions.
Run: `./build-tests/ai_file_sorter_tests "Progress dialog takes focus and exposes accessibility metadata"`

#### Test case: Image rename-only does not disable categorization unless processing images only
Purpose: Confirm that rename-only for images does not disable file categorization by itself.
Setup: Initialize settings with image analysis off, build `MainApp` with offscreen Qt, and stub the visual-LLM availability probe.
Procedure: Enable image analysis and rename-only, then check whether "Categorize files" remains enabled. Next, enable "Process picture files only".
Expected outcome: Categorization remains enabled with rename-only, but becomes disabled when processing images only.
Run: `./build-tests/ai_file_sorter_tests "Image rename-only does not disable categorization unless processing images only"`

#### Test case: Processing images only disables document analysis controls and audio-video metadata
Purpose: Confirm image-only processing temporarily disables controls that would analyze non-image content.
Setup: Enable image analysis, document analysis, and audio/video metadata in settings, then build `MainApp` with offscreen Qt.
Procedure: Enable "Process picture files only", inspect dependent controls, then disable it again.
Expected outcome: Document analysis controls and audio/video metadata are disabled while image-only mode is active, but the underlying saved settings are preserved and controls re-enable afterward.
Run: `./build-tests/ai_file_sorter_tests "Processing images only disables document analysis controls and audio-video metadata"`

#### Test case: Saved picture and document filters remain editable
Purpose: Prevent saved picture-only and document-only scope filters from locking both analysis groups.
Setup: Save both analysis switches and both scope filters enabled, then reload them into the real main window with offscreen Qt and a configured vision API.
Procedure: Clear either filter or either analysis switch first, then clear the remaining active filter and restore unrestricted scanning. Save and reload the resulting preferences.
Expected outcome: Both included groups and their disclosure controls are initially enabled, neither saved filter is discarded, and each path permits editing the selection without getting stuck. A single active filter still disables the excluded group. The final filter and analysis choices survive reload.
Run: `./build-tests/ai_file_sorter_tests "[file-type-controls]"`

#### Test case: Processing documents only disables image analysis controls
Purpose: Confirm document-only processing temporarily disables controls that would analyze picture content.
Setup: Enable image analysis, image rename options, and document analysis in settings, then build `MainApp` with the preferred Qt test platform.
Procedure: Enable "Process document files only", inspect dependent image controls, then disable it again.
Expected outcome: Image analysis controls are disabled while document-only mode is active, but the underlying saved settings are preserved and controls re-enable afterward.
Run: `./build-tests/ai_file_sorter_tests "Processing documents only disables image analysis controls"`

#### Test case: Existing folder mode places folder structure creator in destination row
Purpose: Verify the main window shows the starter-structure utility beside the destination Browse button in the sorting mode where it is most relevant.
Setup: Build `MainApp` with generated-category sorting mode selected.
Procedure: Switch to existing-folder mode, inspect the destination row, toggle analysis state, then switch back to generated-category mode.
Expected outcome: The old analyzed-folder destination checkbox is absent; the creator button is hidden in generated-category mode, visible beside destination Browse in existing-folder mode, and disabled while analysis is active.
Run: `./build-tests/ai_file_sorter_tests "Existing folder mode places folder structure creator in destination row"`

#### Test case: Existing folder mode recommends Qwen for less suitable local models
Purpose: Recommend Qwen when existing-folder sorting is selected with Gemma 4B, Mistral 7B, legacy LLaMa, or a custom local GGUF model.
Procedure: Select existing-folder mode for each LLM choice and dismiss any informational dialog, then return to generated categories.
Expected outcome: The advisory recommends Qwen and mentions Gemma 7B and API alternatives without changing the selected model or sorting mode. Qwen, Gemma 7B, every API choice, and an unset selection do not trigger it; generated-category sorting never triggers it.
Run: `./build-tests/ai_file_sorter_tests "Existing folder mode recommends Qwen for less suitable local models"`

#### Test case: Changing the LLM checks the recommendation when existing folder mode is active
Purpose: Cover choosing a less suitable local model after the sorting mode has already been selected.
Procedure: Open the LLM selection dialog from the main app, accept a custom local model, and dismiss the resulting advisory in existing-folder mode; repeat in generated-category mode.
Expected outcome: Only existing-folder mode shows the recommendation, and the newly selected custom model remains saved.
Run: `./build-tests/ai_file_sorter_tests "Changing the LLM checks the recommendation when existing folder mode is active"`

#### Test case: Johnny.Decimal plugin offer only triggers for existing-tree archives
Purpose: Verify the main window only offers the Johnny.Decimal plugin for likely Johnny.Decimal archives in existing-folder mode.
Setup: Build temporary Johnny.Decimal-like and plain folder trees, configure existing-folder sorting, and construct `MainApp`.
Procedure: Query the offer decision for the Johnny.Decimal-like tree, the plain tree, generated-category mode, and the persisted "not interested" suppression state.
Expected outcome: Only the Johnny.Decimal-like tree in existing-folder mode without suppression triggers the offer decision.
Run: `./build-tests/ai_file_sorter_tests "Johnny.Decimal plugin offer only triggers for existing-tree archives"`

#### Test case: Processing images only preserves recursive scanning when scan subfolders is enabled
Purpose: Ensure image-only processing does not accidentally clear recursive scanning.
Setup: Enable image analysis, image-only processing, and include-subdirectories in settings.
Procedure: Build `MainApp` and read the effective scan options through the test access layer.
Expected outcome: The effective options include both `Files` and `Recursive`.
Run: `./build-tests/ai_file_sorter_tests "Processing images only preserves recursive scanning when scan subfolders is enabled"`

#### Test case: Document rename-only does not disable categorization unless processing documents only
Purpose: Mirror the image-only behavior for documents.
Setup: Initialize settings with document analysis off and build `MainApp` with offscreen Qt.
Procedure: Enable document analysis and rename-only, then check whether "Categorize files" remains enabled. Next, enable "Process document files only".
Expected outcome: Categorization remains enabled with rename-only, but becomes disabled when processing documents only.
Run: `./build-tests/ai_file_sorter_tests "Document rename-only does not disable categorization unless processing documents only"`

#### Test case: Document analysis ignores other files when categorize files is off
Purpose: Verify the entry splitter respects the "categorize files" flag when only document analysis is active.
Setup: Prepare a mixed list of image, document, other file, and a directory entry. Set all flags to analyze documents only and categorize files off.
Procedure: Call `split_entries_for_analysis()` and inspect the output buckets.
Expected outcome: Document entries are analyzed, other non-document files are excluded, and directories are still included in the "other" bucket.
Run: `./build-tests/ai_file_sorter_tests "Document analysis ignores other files when categorize files is off"`

#### Test case: Image analysis toggle disables when dialog closes without downloads
Purpose: Ensure the analysis checkbox reverts if the required visual models are not available.
Setup: Configure settings with image analysis off and inject probes that simulate missing visual models and a prompt acceptance.
Procedure: Toggle the image analysis checkbox on.
Expected outcome: The checkbox reverts to unchecked and settings remain unchanged.
Run: `./build-tests/ai_file_sorter_tests "Image analysis toggle disables when dialog closes without downloads"`

#### Test case: Image analysis toggle cancels when user declines download
Purpose: Verify that declining the download prompt cancels enabling image analysis.
Setup: Configure settings with image analysis off and inject probes that simulate missing visual models and prompt rejection.
Procedure: Toggle the image analysis checkbox on.
Expected outcome: The checkbox remains unchecked, settings remain unchanged, and no download dialog is launched.
Run: `./build-tests/ai_file_sorter_tests "Image analysis toggle cancels when user declines download"`

#### Test case: Already-renamed images skip vision analysis
Purpose: Confirm that images already renamed are handled without re-analysis.
Setup: Provide image entries where one is already renamed and a rename-only flag can be toggled.
Procedure: Run `split_entries_for_analysis()` in two sections: (a) normal categorization and (b) rename-only enabled.
Expected outcome: In normal mode, the already-renamed image is routed to filename-based categorization ("other" bucket). In rename-only mode, the already-renamed image is excluded entirely.
Run: `./build-tests/ai_file_sorter_tests "Already-renamed images skip vision analysis"`

### `tests/unit/test_main_app_connection.cpp`

#### Test case: Custom API analysis does not require public internet
Purpose: Keep local, private-network, and custom hosted API connections independent of the general internet probe.
Setup: Save valid custom endpoints using IPv4/IPv6 loopback, localhost, a private address, and a hosted URL, with no API key.
Procedure: Run the GUI analysis connection validation with a probe that reports no internet.
Expected outcome: Validation succeeds without calling the internet probe for any custom endpoint.
Run: `./build-tests/ai_file_sorter_tests "Custom API analysis does not require public internet"`

#### Test case: Custom API analysis still validates endpoint settings without internet
Purpose: Preserve clear configuration errors when a custom API entry is missing.
Setup: Select a custom API with an active ID that has no matching endpoint.
Procedure: Run connection validation with an offline network probe.
Expected outcome: Validation returns the missing-endpoint settings error without probing public internet.
Run: `./build-tests/ai_file_sorter_tests "Custom API analysis still validates endpoint settings without internet"`

#### Test case: Built-in API analysis reports unavailable internet
Purpose: Preserve the existing internet requirement for the built-in OpenAI and Gemini connections.
Procedure: Validate each built-in provider with a probe that reports no internet.
Expected outcome: The probe runs once and validation returns the existing internet connection error.
Run: `./build-tests/ai_file_sorter_tests "Built-in API analysis reports unavailable internet"`

#### Test case: Remote analysis still requires credentials when internet is available
Purpose: Prevent the custom API connectivity fix from bypassing built-in API credential validation.
Procedure: Validate OpenAI and Gemini without API keys while the network probe reports internet access.
Expected outcome: The probe runs once and validation returns the missing API key error.
Run: `./build-tests/ai_file_sorter_tests "Remote analysis still requires credentials when internet is available"`

#### Test case: Local model analysis does not require internet
Purpose: Keep downloaded local models independent of network availability.
Procedure: Validate a local Qwen selection with an offline network probe.
Expected outcome: Validation succeeds without calling the network probe or loading a model.
Run: `./build-tests/ai_file_sorter_tests "Local model analysis does not require internet"`

### `tests/unit/test_main_app_visual_fallback.cpp`

#### Test case: Visual CPU fallback detection recognizes retryable GPU failures
Purpose: Ensure visual-analysis GPU failure messages that can be retried on CPU are recognized.
Setup: Provide representative llama context, mtmd, Vulkan, and CUDA memory failure messages.
Procedure: Pass each message through the visual CPU fallback classifier.
Expected outcome: Each retryable GPU failure returns true.
Run: `./build-tests/ai_file_sorter_tests "Visual CPU fallback detection recognizes retryable GPU failures"`

#### Test case: Visual CPU fallback detection ignores non-retryable startup failures
Purpose: Avoid offering CPU retry when the visual model files or projector capabilities are invalid.
Setup: Provide missing model, missing projector, and invalid projector messages.
Procedure: Pass each message through the visual CPU fallback classifier.
Expected outcome: Each non-retryable startup failure returns false.
Run: `./build-tests/ai_file_sorter_tests "Visual CPU fallback detection ignores non-retryable startup failures"`

#### Test case: Visual CPU fallback decline requests analysis cancellation
Purpose: Confirm cancelling the visual CPU retry prompt stops the whole analysis instead of continuing with filename-based categorization.
Setup: Build `MainApp` with an override that declines the visual CPU fallback prompt.
Procedure: Invoke the visual CPU fallback prompt path twice.
Expected outcome: The first decline sets the stop-analysis flag, and the cached decline is reused without prompting again.
Run: `./build-tests/ai_file_sorter_tests "Visual CPU fallback decline requests analysis cancellation"`

#### Test case: Visual CPU fallback acceptance keeps analysis running
Purpose: Confirm accepting visual CPU fallback does not request analysis cancellation.
Setup: Build `MainApp` with an override that accepts the visual CPU fallback prompt.
Procedure: Invoke the visual CPU fallback prompt path.
Expected outcome: The prompt returns true and the stop-analysis flag remains false.
Run: `./build-tests/ai_file_sorter_tests "Visual CPU fallback acceptance keeps analysis running"`

#### Test case: Continue-without-visual-analysis decline requests analysis cancellation
Purpose: Confirm declining filename-only fallback stops the analysis when visual understanding is unavailable.
Setup: Build `MainApp` with an override that declines the continue-without-visual-analysis prompt.
Procedure: Invoke the continue-without-visual-analysis prompt path twice.
Expected outcome: The first decline sets the stop-analysis flag, and the cached decline is reused without prompting again.
Run: `./build-tests/ai_file_sorter_tests "Continue-without-visual-analysis decline requests analysis cancellation"`

#### Test case: Continue-without-visual-analysis acceptance keeps analysis running
Purpose: Confirm accepting filename-only fallback keeps the analysis active when visual understanding is unavailable.
Setup: Build `MainApp` with an override that accepts the continue-without-visual-analysis prompt.
Procedure: Invoke the continue-without-visual-analysis prompt path.
Expected outcome: The prompt returns true and the stop-analysis flag remains false.
Run: `./build-tests/ai_file_sorter_tests "Continue-without-visual-analysis acceptance keeps analysis running"`

#### Test case: Vision diagnostics are only shown in the progress dialog for development or test mode
Purpose: Keep verbose visual runtime and timing diagnostics out of the normal progress dialog while preserving them for developer-oriented runs.
Setup: Build `MainApp` in normal, development, and test modes, then prepare representative `[VISION] Runtime`, `[VISION] Timing`, and ordinary vision progress messages.
Procedure: Query the progress-dialog visibility helper for each mode and message type.
Expected outcome: Normal mode hides the runtime and timing diagnostics but still shows ordinary vision progress, while development and test modes show the diagnostics.
Run: `./build-tests/ai_file_sorter_tests "Vision diagnostics are only shown in the progress dialog for development or test mode"`

### `tests/unit/test_image_analyzer_factory.cpp`

#### Test case: ImageAnalyzerFactory rejects invalid GGUF artifacts before analyzer startup
Purpose: Ensure corrupt or partial visual model artifacts fail before GPU preflight or analyzer construction masks the real issue.
Setup: Build a visual backend descriptor with one-byte `model.gguf` and `mmproj.gguf` files.
Procedure: Call `ImageAnalyzerFactory::create()` with GPU disabled.
Expected outcome: Creation throws a clear invalid/incomplete GGUF artifact error.
Run: `./build-tests/ai_file_sorter_tests "ImageAnalyzerFactory rejects invalid GGUF artifacts before analyzer startup"`

#### Test case: ImageAnalyzerFactory passes configured model storage to visual GPU preflight
Purpose: Ensure the Windows visual GPU preflight subprocess inherits the active model storage directory.
Setup: Set the process-local LLM storage override to a temporary custom model directory.
Procedure: Build the visual GPU preflight environment through the test access hook.
Expected outcome: The environment enables the GPU probe skip/use flags and includes `AI_FILE_SORTER_LLM_STORAGE_DIR` with the custom directory.
Run: `./build-tests/ai_file_sorter_tests "ImageAnalyzerFactory passes configured model storage to visual GPU preflight"`

### `tests/unit/test_filename_localization_service.cpp`

#### Test case: FilenameLocalizationService localizes filename stems and preserves extensions
Purpose: Ensure localized rename suggestions keep the original extension and derive a sensible translated word budget from the source filename.
Setup: Construct the filename-localization service with a fixed-response LLM stub that returns a translated stem.
Procedure: Localize a three-word English filename into French and inspect both the output filename and the captured prompt.
Expected outcome: The translated stem is returned with the original extension, and the prompt references the target language, the original stem, and the derived three-word limit.
Run: `./build-tests/ai_file_sorter_tests "FilenameLocalizationService localizes filename stems and preserves extensions"`

#### Test case: FilenameLocalizationService keeps the original suggestion when localization is unusable
Purpose: Avoid replacing a valid suggestion with an empty or malformed translation response.
Setup: Construct the filename-localization service with a fixed-response LLM stub that returns only punctuation.
Procedure: Attempt to localize an English filename into German.
Expected outcome: The original filename suggestion is returned unchanged.
Run: `./build-tests/ai_file_sorter_tests "FilenameLocalizationService keeps the original suggestion when localization is unusable"`

#### Test case: FilenameLocalizationService skips localization when English is selected
Purpose: Ensure English stays the no-op path and does not spend an extra LLM call on filename localization.
Setup: Construct the filename-localization service with a fixed-response LLM stub that records any prompt it receives.
Procedure: Attempt to localize an English filename while the selected language is English.
Expected outcome: The original filename suggestion is returned unchanged and no prompt is sent to the LLM.
Run: `./build-tests/ai_file_sorter_tests "FilenameLocalizationService skips localization when English is selected"`

### `tests/unit/test_media_rename_metadata_service.cpp`

#### Test case: MediaRenameMetadataService composes year-artist-album-title filenames
Purpose: Verify audio/video rename suggestions keep the intended metadata ordering.
Setup: Prepare metadata containing year, artist, album, and title.
Procedure: Compose a filename for a representative media path.
Expected outcome: The result is `year_artist_album_title.ext`.
Run: `./build-tests/ai_file_sorter_tests "MediaRenameMetadataService composes year-artist-album-title filenames"`

#### Test case: MediaRenameMetadataService falls back to source stem when title is missing
Purpose: Ensure metadata-based suggestions stay useful even when the title field is absent.
Setup: Prepare metadata with year and artist only.
Procedure: Compose a filename for a representative media path.
Expected outcome: The source stem is used in place of the missing title segment.
Run: `./build-tests/ai_file_sorter_tests "MediaRenameMetadataService falls back to source stem when title is missing"`

#### Test case: MediaRenameMetadataService keeps original filename when metadata is absent
Purpose: Confirm the service does not invent rename suggestions when there is no usable metadata.
Setup: Use an empty metadata payload.
Procedure: Compose a filename for a representative media path.
Expected outcome: The original filename is returned unchanged.
Run: `./build-tests/ai_file_sorter_tests "MediaRenameMetadataService keeps original filename when metadata is absent"`

#### Test case: MediaRenameMetadataService preserves UTF-8 metadata in composed filenames
Purpose: Ensure non-Latin artist/title metadata survives filename normalization instead of collapsing to ASCII-only output.
Setup: Prepare metadata containing Korean artist and title values plus a year.
Procedure: Compose a filename for a representative media path.
Expected outcome: The resulting filename preserves the UTF-8 metadata words and joins them with underscores.
Run: `./build-tests/ai_file_sorter_tests "MediaRenameMetadataService preserves UTF-8 metadata in composed filenames"`

### `tests/unit/test_main_app_cache_action.cpp`

The plugin-menu case runs on every platform; the other cases are non-Windows only.

#### Test case: Settings maintenance actions stay separate and follow analysis state
Purpose: Ensure learned-behavior reset and cache clearing are separate Settings actions and disabled while analysis is active.
Setup: Build `MainApp` with offscreen Qt using a temporary config directory.
Procedure: Read the Settings menu action order, then toggle the analysis-in-progress state through the test access layer.
Expected outcome: `Reset learned behavior…` appears before `Clear cache…`, both actions start enabled, both become disabled during analysis, and both re-enable afterward.
Run: `./build-tests/ai_file_sorter_tests "Settings maintenance actions stay separate and follow analysis state"`

#### Test case: Plugins menu opens both plugin managers through one public action
Purpose: Ensure the shared plugin manager is accessible in normal builds, including Light, without development mode.
Setup: Select English explicitly, then build one `MainApp` with development mode disabled and one with development mode enabled.
Procedure: Inspect the Plugins menu in each mode, trigger its only action, and switch between the manager tabs.
Expected outcome: Both modes expose exactly one visible, enabled `Manage plugins` action, opening a dialog with folder-structure and storage tabs.
Run: `./build-tests/ai_file_sorter_tests "[plugins-menu]"`

#### Test case: Tests menu is only available in test mode
Purpose: Ensure real-runtime test presets are hidden unless the app is launched in test mode.
Setup: Build one public `MainApp` and one test-mode `MainApp`.
Procedure: Inspect the Tests menu and large whitelist LLM test action through the test access layer, then simulate analysis in progress.
Expected outcome: Public mode exposes neither item; test mode exposes both, and the action is disabled while analysis is active.
Run: `./build-tests/ai_file_sorter_tests "Tests menu is only available in test mode"`

#### Test case: Test mode can use an isolated runtime data directory
Purpose: Ensure test-mode app-owned data can be redirected away from the normal config directory.
Setup: Build a test-mode `MainApp` with a dedicated test profile path.
Procedure: Let the window initialize whitelists and inspect the generated data files.
Expected outcome: `whitelists.ini` is created in the test profile and not in the normal config directory.
Run: `./build-tests/ai_file_sorter_tests "Test mode can use an isolated runtime data directory"`

### `tests/unit/test_main_app_progress_controller.cpp`

#### Test case: MainAppProgressController hides verbose vision diagnostics outside diagnostic modes
Purpose: Ensure normal users do not see noisy vision runtime/timing diagnostics in the progress dialog.
Setup: Construct the controller with immediate UI dispatchers and leave diagnostic visibility disabled.
Procedure: Evaluate verbose vision diagnostics plus ordinary progress messages.
Expected outcome: Runtime/timing diagnostics are hidden, while ordinary vision/document messages remain visible.
Run: `./build-tests/ai_file_sorter_tests "MainAppProgressController hides verbose vision diagnostics outside diagnostic modes"`

#### Test case: MainAppProgressController shows verbose vision diagnostics when enabled
Purpose: Verify development and test modes can expose low-level vision diagnostics.
Setup: Construct the controller with immediate UI dispatchers and enable diagnostic visibility.
Procedure: Evaluate verbose vision runtime and timing messages.
Expected outcome: Both diagnostic messages are visible.
Run: `./build-tests/ai_file_sorter_tests "MainAppProgressController shows verbose vision diagnostics when enabled"`

### `tests/unit/test_main_app_category_language_menu.cpp` (non-Windows only)

#### Test case: Gemma 3 category language menu exposes the full supported list
Purpose: Ensure the built-in Gemma 3 4B local model exposes the full expanded category-language catalog instead of leaving the long-tail languages hidden.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory and switch settings to `Local_4b_Gemma`.
Procedure: Refresh the category-language menu through the test access layer and collect the visible actions.
Expected outcome: The visible language list matches the full application category-language list exactly.
Run: `./build-tests/ai_file_sorter_tests "Gemma 3 category language menu exposes the full supported list"`

#### Test case: Category language menu follows Mistral 7B support
Purpose: Ensure the Settings -> Category language menu only exposes the conservative, supported translation subset for the built-in Mistral 7B local model.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory and switch settings to `Local_7b`.
Procedure: Refresh the category-language menu through the test access layer and collect the visible actions.
Expected outcome: The visible language list matches the supported Mistral subset exactly.
Run: `./build-tests/ai_file_sorter_tests "Category language menu follows Mistral 7B support"`

#### Test case: English-only local models force the category language menu back to English
Purpose: Ensure built-in local models treated as English-only cannot keep an unsupported non-English category-language selection.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory, preselect French as the category language, and switch to `Local_7b_Gemma`.
Procedure: Refresh the category-language menu through the test access layer.
Expected outcome: Settings fall back to English, only the English menu action remains visible, and that English action is checked.
Run: `./build-tests/ai_file_sorter_tests "English-only local models force the category language menu back to English"`

#### Test case: Custom local models expose the full category language menu
Purpose: Preserve the full Gemma-3-level category-language list for user-supplied local models where the app does not enforce the built-in restrictions.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory and switch settings to `Custom`.
Procedure: Refresh the category-language menu through the test access layer and collect the visible actions.
Expected outcome: The full category-language list remains visible for the custom local model choice.
Run: `./build-tests/ai_file_sorter_tests "Custom local models expose the full category language menu"`

#### Test case: Category language menu keeps visible entries alphabetized
Purpose: Ensure the Settings -> Category language menu stays alphabetized even when the long Gemma/custom language list is rebuilt from grouped submenus and translated labels are active.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory, switch the UI language to French, and set the LLM choice to `Local_4b_Gemma`.
Procedure: Retranslate the window through the test access layer, capture the visible category-language labels, and compare them to a locale-aware sorted copy.
Expected outcome: The translated visible labels are already alphabetized.
Run: `./build-tests/ai_file_sorter_tests "Category language menu keeps visible entries alphabetized"`

#### Test case: Category language labels strip postfix interface mnemonics
Purpose: Keep translated postfix accelerators out of category-language labels reused from the interface-language menu.
Setup: Install a synthetic Swedish translation and create `MainApp` with headless Qt and isolated settings explicitly set to English, so a host-language catalog cannot override the synthetic translator.
Procedure: Retranslate with `瑞典文(&W)` and `瑞典文 (&W)` and inspect the Swedish category-language action.
Expected outcome: Both category-language labels contain only `瑞典文`, without the postfix accelerator or its preceding whitespace.
Run: `./build-tests/ai_file_sorter_tests "Category language labels strip postfix interface mnemonics"`

#### Test case: Full Gemma 3 category language menus are compartmentalized into submenus
Purpose: Keep the much longer Gemma/custom category-language list usable on smaller screens by grouping it into alphabetic submenus instead of forcing one oversized flat menu.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory and switch settings to `Local_4b_Gemma`.
Procedure: Refresh the category-language menu through the test access layer and inspect the top-level menu actions.
Expected outcome: At least one top-level category-language menu entry is a submenu, confirming the expanded list is compartmentalized.
Run: `./build-tests/ai_file_sorter_tests "Full Gemma 3 category language menus are compartmentalized into submenus"`

#### Test case: Selecting a submenu-backed category language does not rebuild menus synchronously
Purpose: Prevent submenu-backed category-language selections from destroying the active Qt menu tree during the `triggered` signal, which previously caused Windows crashes inside `Qt6Widgets.dll`.
Setup: Build `MainApp` with offscreen Qt in a temporary config directory and switch settings to `Local_4b_Gemma` so the category-language menu is grouped into submenus.
Procedure: Refresh the category-language menu, locate the submenu that contains `French`, trigger that action directly, and process the queued Qt events.
Expected outcome: The selected category language changes to French, the original parent submenu remains alive for the duration of the trigger handler, and the rebuilt menu still exposes `French` as the checked choice after queued events run.
Run: `./build-tests/ai_file_sorter_tests "Selecting a submenu-backed category language does not rebuild menus synchronously"`

#### Test case: Repeated category language switching keeps submenu-backed menus stable
Purpose: Exercise the crash-prone Windows menu lifetime path by repeatedly opening/closing the grouped category-language menu and switching between English, French, and German.
Setup: Build `MainApp` with headless Qt in a temporary config directory and switch settings to `Local_4b_Gemma` so the category-language menu is grouped into submenus.
Procedure: Loop 20 times, show and hide the category-language menu, trigger the next language action, process queued menu refresh events, and locate the rebuilt checked action.
Expected outcome: No submenu pointer is destroyed during the trigger handler, settings track the selected language, and the rebuilt menu keeps the selected action checked after every iteration.
Run: `./build-tests/ai_file_sorter_tests "Repeated category language switching keeps submenu-backed menus stable"`

### `tests/unit/test_ui_translator.cpp`

#### Test case: UiTranslator updates menus, actions, and controls
Purpose: Validate that the UI translator updates all primary controls, menus, and stateful labels in a consistent pass, including category-language actions now generated from the expanded catalog.
Setup: Build a test harness with a `QMainWindow`, many UI controls, a full interface-language action group that now includes Hindi, Simplified Chinese, Swedish, Icelandic, Norwegian, Finnish, Danish, and Korean, plus a generated category-language action array covering the expanded catalog, and a translator state set to French in settings. Use a translation function that returns the input string to test label wiring rather than actual translation files.
Procedure: Call `retranslate_all()` and verify the text of buttons, checkboxes, top-level menus, language menus, representative category-language actions, status labels, and the file explorer dock title. Also verify the interface-language menu is re-sorted alphabetically and the language action group selection stays correct.
Expected outcome: All UI elements show the expected English strings, including File/Edit/View, the interface/category language menus, the `Reset learned behavior…` and `Clear cache…` Settings actions, representative category-language labels such as `Hindi`, `Japanese`, `Simplified Chinese`, and `Traditional Chinese`, the interface-language menu is alphabetized, and the French language action is marked checked, demonstrating the retranslate pipeline is correctly wired.
Run: `./build-tests/ai_file_sorter_tests "*UiTranslator updates menus*"`

#### Test case: MenuMnemonicController strips postfix mnemonics while preserving literal text
Purpose: Verify the shared mnemonic stripper removes postfix accelerators without damaging escaped ampersands or ordinary parentheses.
Setup: Provide translated labels, prefix/postfix accelerators, whitespace, escaped ampersands, short strings, and non-accelerator parentheses.
Procedure: Strip mnemonic markers from each label and compare the visible text with its expected value.
Expected outcome: Valid trailing `(&X)` suffixes and preceding whitespace disappear; escaped ampersands and ordinary parentheses remain visible.
Run: `./build-tests/ai_file_sorter_tests "MenuMnemonicController strips postfix mnemonics while preserving literal text"`

#### Test case: MenuMnemonicController hides top-level menu mnemonics until activated
Purpose: Verify that top-level menu access-key markers remain available for keyboard navigation without rendering underlines during normal pointer-driven use.
Setup: Build a headless Qt `QMainWindow` with File, Edit, and postfix-mnemonic Tools menus and attach `MenuMnemonicController` to its menu bar.
Procedure: Store mnemonic titles such as `&File`, `&Edit`, and `工具(&T)`, verify the visible menu titles are stripped by default, then send Alt press/release events and toggle mnemonic visibility on and off.
Expected outcome: Visible top-level titles omit prefix and postfix accelerators until mnemonics are activated, while the stored mnemonic titles remain intact for Alt-key access.
Run: `./build-tests/ai_file_sorter_tests "MenuMnemonicController hides top-level menu mnemonics until activated"`

### `tests/unit/test_cache_maintenance_service.cpp`

#### Test case: CacheMaintenanceService reports cache paths and sizes
Purpose: Verify the cache-maintenance service resolves the expected categorization, image-location, and log paths and estimates their reclaimable size.
Setup: Create temporary cache files and a temporary log directory, including a rotated log file and a custom categorization-cache filename override.
Procedure: Query each cache target through `target_info()`.
Expected outcome: Each target reports the expected path, existence state, and byte count.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceService reports cache paths and sizes"`

#### Test case: CacheMaintenanceService clears configured cache targets
Purpose: Ensure the default cleanup behavior removes file-backed caches and clears directory-backed log caches.
Setup: Create temporary categorization and image-location cache files plus current, rotated, and nested log files.
Procedure: Call `clear()` for each cache target in turn.
Expected outcome: The cache files are deleted, current log files are truncated, and rotated or nested log entries are removed.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceService clears configured cache targets"`

#### Test case: CacheMaintenanceService uses specialized clear callbacks when provided
Purpose: Confirm app-aware clear callbacks are honored for targets that should not be treated as raw filesystem deletes.
Setup: Construct the service with callback lambdas for the categorization and log targets.
Procedure: Clear those targets and observe the callback flags.
Expected outcome: The callbacks are invoked and the operations report success.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceService uses specialized clear callbacks when provided"`

#### Test case: CacheMaintenanceService reports zero size for an empty categorization database
Purpose: Prevent the categorization cache UI from showing the baseline SQLite schema size after the cache has already been cleared.
Setup: Create a real empty `file_categorization` SQLite database on disk and vacuum it so the file still has a non-zero on-disk size.
Procedure: Query the categorization target through `target_info()`.
Expected outcome: The target still exists on disk, but the reported reclaimable size is `0`, reflecting that no cached categorization rows remain.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceService reports zero size for an empty categorization database"`

### `tests/unit/test_review_history_store.cpp`

- `Undo reads file contents only when recorded and requested` covers size and timestamp conflicts, content-only changes, setting changes and legacy fingerprints. Run `./build-tests/ai_file_sorter_tests "[undo-runs]"`.

Run `./build-tests/ai_file_sorter_tests "[undo-runs]"` with an isolated SQLite history and temporary local files.

- `Historical undo verifies independent operations after restart` tests independent sessions, replacement files, same-size edits, later path reuse, weak records, unavailable providers and interrupted reservations.
- `Partial undo retries only blocked operations across entry points` verifies that the saved plan and history agree after a collision and retry.
- `Historical undo leaves whole folders untouched` verifies that newly added children stay in place.


#### Test case: ReviewHistoryStore persists, searches, and marks history entries undone
Purpose: Verify the user-visible review history database persists applied rename/categorization records.
Setup: Create an isolated config directory and record a combined rename/categorization history row with filename, category, description, and app-created directory data.
Procedure: Search the store by filename, category, and description, mark the row undone, then reopen the store.
Expected outcome: The row is found by each searchable field, undo state and created-directory metadata persist, and the history survives reopening the database.
Run: `./build-tests/ai_file_sorter_tests "ReviewHistoryStore persists, searches, and marks history entries undone"`

### `tests/unit/test_user_learning_store.cpp`

#### Test case: UserLearningStore records approved mappings in a separate database
Purpose: Verify user-approved categorization behavior is persisted outside disposable categorization caches.
Setup: Create a temporary config directory and open `UserLearningStore`.
Procedure: Record an approved mapping, then query the learned taxonomy entry and approved examples.
Expected outcome: The store creates a separate learning database, records the taxonomy entry, and links one approved example to it.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore records approved mappings in a separate database"`

#### Test case: UserLearningStore updates repeated approvals without duplicating examples
Purpose: Ensure repeated approval for the same file key updates the learned mapping instead of growing duplicate examples.
Setup: Create a learning store and record one approved mapping for a file.
Procedure: Record another mapping for the same file key with a different approved category/subcategory.
Expected outcome: The example count remains one, the old taxonomy entry count is refreshed, and the example points at the latest approved taxonomy entry.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore updates repeated approvals without duplicating examples"`

#### Test case: UserLearningStore imports whitelist taxonomy candidates without duplicating entries
Purpose: Seed the learning database from whitelist taxonomy labels without creating approved file examples.
Setup: Create a learning store and prepare repeated whitelist candidates, including a Unicode label.
Procedure: Import the candidates twice and inspect learned taxonomy entries.
Expected outcome: Duplicate candidates are collapsed, Unicode labels are preserved, and approved example count remains zero.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore imports whitelist taxonomy candidates without duplicating entries"`

#### Test case: UserLearningStore stores embeddings for imported taxonomy candidates
Purpose: Verify user taxonomy entries receive persisted embedding vectors immediately after import.
Setup: Import a taxonomy candidate into a fresh learning store.
Procedure: Load the taxonomy entry's embedding record.
Expected outcome: The embedding uses the active local model id, expected dimension, non-empty source hash, and is counted in the learning database.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore stores embeddings for imported taxonomy candidates"`

#### Test case: UserLearningStore preserves review-confirmed taxonomy source during whitelist import
Purpose: Ensure later whitelist imports do not downgrade a category that was explicitly confirmed by the user.
Setup: Import a whitelist candidate, then record an approved mapping for the same category.
Procedure: Import the same whitelist candidate again and inspect the learned taxonomy entry.
Expected outcome: The taxonomy entry keeps source `review_confirmed`, retains its approved example count, and is not duplicated.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore preserves review-confirmed taxonomy source during whitelist import"`

#### Test case: UserLearningStore removes imported whitelist taxonomy candidates without touching approved examples
Purpose: Allow whitelist refreshes to clear imported taxonomy rows without deleting user-approved learning data.
Setup: Import whitelist-sourced candidates, import a non-whitelist user taxonomy candidate, and record a review-confirmed example.
Procedure: Remove candidates whose source starts with `whitelist:` and inspect the remaining taxonomy rows.
Expected outcome: Whitelist-imported entries are removed, user-owned non-whitelist entries remain, and approved examples stay intact.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore removes imported whitelist taxonomy candidates without touching approved examples"`

#### Test case: UserLearningStore refreshes embeddings when approved examples change
Purpose: Ensure stored embeddings track the latest approved example context for a taxonomy entry.
Setup: Record an approved mapping with context text.
Procedure: Capture the stored embedding hash, update the same file approval with different context text, and reload the embedding.
Expected outcome: The embedding source hash changes while the vector shape remains stable.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore refreshes embeddings when approved examples change"`

#### Test case: UserLearningStore retrieves relevant taxonomy candidates from learned examples
Purpose: Verify learned examples can be ranked into candidate categories for future prompts.
Setup: Record an approved manual mapping with filename/context terms and import an unrelated spreadsheet candidate.
Procedure: Retrieve candidates for a camera manual query.
Expected outcome: The manual taxonomy entry is returned first with a positive score and its approved example count.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore retrieves relevant taxonomy candidates from learned examples"`

#### Test case: UserLearningStore uses stored embeddings during candidate retrieval
Purpose: Confirm retrieval can use persisted taxonomy embeddings, not only lexical scoring.
Setup: Record a camera-manual approval and import an unrelated spreadsheet candidate.
Procedure: Retrieve candidates for camera-related terms.
Expected outcome: The manual candidate is ranked first and reports that embedding similarity contributed.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore uses stored embeddings during candidate retrieval"`

#### Test case: UserLearningStore clears learned behavior while keeping the database reusable
Purpose: Verify explicit learned-behavior reset removes learning data without deleting or corrupting the learning database.
Setup: Record an approved mapping and import a whitelist taxonomy candidate.
Procedure: Clear the learning store, inspect counts, then import a taxonomy candidate again.
Expected outcome: Learned entries, examples, aliases, and embeddings are removed, the database file remains usable, and later imports succeed.
Run: `./build-tests/ai_file_sorter_tests "UserLearningStore clears learned behavior while keeping the database reusable"`

#### Test case: CacheMaintenanceService does not remove learned user behavior with categorization cache
Purpose: Protect user-owned learned behavior from the normal cache-clearing workflow.
Setup: Create both a categorization cache database and a separate user-learning database in a temporary config directory.
Procedure: Clear the categorization cache through `CacheMaintenanceService`.
Expected outcome: The categorization cache is removed or emptied, while `user_learning.db` remains present with the learned example intact.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceService does not remove learned user behavior with categorization cache"`

### `tests/unit/test_cache_maintenance_dialog.cpp` (non-Windows only)

#### Test case: CacheMaintenanceDialog exposes tooltips for each cache target
Purpose: Verify the dialog explains what each cache category means through button tooltips.
Setup: Build the dialog with offscreen Qt and a temporary cache/log location setup.
Procedure: Find each clear button by object name and inspect its tooltip text.
Expected outcome: The categorization, image-location, and log actions all expose a brief explanatory tooltip and remain enabled when the dialog is not busy.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceDialog exposes tooltips for each cache target"`

#### Test case: CacheMaintenanceDialog disables cache clearing controls while busy
Purpose: Ensure the dialog respects the disabled state requested while analysis is running.
Setup: Build the dialog with the busy flag set to true.
Procedure: Inspect the three clear buttons and the busy-state label.
Expected outcome: All clear buttons are disabled and the dialog shows the busy explanation text.
Run: `./build-tests/ai_file_sorter_tests "CacheMaintenanceDialog disables cache clearing controls while busy"`

### `tests/unit/test_suitability_benchmark_dialog.cpp`

#### Test case: Suitability benchmark discovers all installed visual models
Purpose: Benchmark every installed built-in and custom visual model independently of the selected visual model.
Setup: Install all built-in visual model/projector pairs, register two named custom visual models, a text-only model, and entries with missing or corrupt projectors.
Procedure: Run the CPU benchmark with an injected runner, then reopen the dialog from saved settings.
Expected outcome: Every complete visual pair is tested and persisted, incomplete pairs are excluded, custom result rows have distinct registered names, and the saved visual selection is unchanged.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark discovers all installed visual models"`

#### Test case: Suitability benchmark detects unselected visual models without text models
Purpose: Allow an installed visual model to make the check available even when the selected visual model and all text models are unavailable.
Procedure: Install only the LLaVA visual pair with Qwen selected, remove or corrupt its projector, restore it, and run the benchmark with an injected runner.
Expected outcome: The check is available only with both valid artifacts, and LLaVA image analysis runs without changing the selected Qwen model.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark detects unselected visual models without text models"`

#### Test case: Suitability benchmark tracks and persists model backend pairs independently
Purpose: Keep successful CPU results eligible even when CUDA and Vulkan fail, and restore the pair table after reopening.
Expected outcome: Each backend has its own result; only successful pairs are recommended and failed pairs remain retryable after settings reload.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark tracks and persists model backend pairs independently"`

#### Test case: Suitability benchmark retries only failed pairs and preserves successful backends
Purpose: Verify Retry failed targets failed pairs without discarding working backends.
Expected outcome: Only failed backend keys are executed; successful prior timings and timestamps remain unchanged.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark retries only failed pairs and preserves successful backends"`

#### Test case: Suitability benchmark can try a selected model on another backend
Purpose: Exercise Try chosen backend and Retry selected through the dialog controls.
Expected outcome: A new backend result is added for the selected model, failed attempts preserve other backends, and selected retries replace only the selected pair.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark can try a selected model on another backend"`

#### Test case: Suitability benchmark automatic CPU fallback records a separate backend result
Purpose: Keep automatic fallback from being misreported as successful GPU execution.
Expected outcome: GPU failure and CPU success occupy separate rows, and runtime environment overrides are restored afterward.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark automatic CPU fallback records a separate backend result"`

#### Test case: Suitability benchmark cancellation preserves existing pair measurements
Purpose: Avoid replacing a completed measurement with a cancelled retry.
Expected outcome: Existing success, timing, and timestamp remain intact after cancellation.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark cancellation preserves existing pair measurements"`

#### Test case: Suitability benchmark result storage validates data and replaces only matching pairs
Purpose: Round-trip structured model/backend results and reject malformed or unsupported data.
Expected outcome: Pair identities and successful results survive serialization; invalid backends, unsupported schema versions, and negative durations are rejected.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark result storage validates data and replaces only matching pairs"`

#### Test case: Suitability benchmark retries visual model backend pairs without rerunning text checks
Purpose: Keep image-analysis retries scoped to the selected visual model/backend pair.
Procedure: Benchmark two custom visual models on CPU and CUDA, switch the saved visual selection, then retry failed and selected pairs for the other model.
Expected outcome: Only the requested visual pair is repeated; successful text checks, other visual models, and other backends retain their measurements and timestamps. Changing the visual selection does not invalidate another model's results or retry.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark retries visual model backend pairs without rerunning text checks"`

#### Test case: Suitability benchmark invalidates measurements when model weights change
Purpose: Prevent measurements for old weights from being reused after a model file changes.
Expected outcome: A stale retry request is rejected without inference, its old row is removed, and the dialog explains that the models need to be rediscovered.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark invalidates measurements when model weights change"`

#### Test case: Suitability benchmark never recommends failed models
Purpose: Prevent quick failures from appearing as optimal speed results or recommended models.
Expected outcome: Recommendations require successful categorization and document checks; a feature with no successful checks is reported as failed.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark never recommends failed models"`

#### Test case: Suitability benchmark recommendations respect existing folder sorting
Purpose: Align compatibility recommendations with the model advice for existing folder structures.
Expected outcome: Existing-folder recommendations exclude Gemma 4B and custom models even when they are fast, while Qwen and Gemma 7B remain eligible. The report distinguishes speed testing from routing accuracy.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark recommendations respect existing folder sorting"`

#### Test case: Suitability benchmark detects custom text models and rejects invalid or duplicate files
Purpose: Allow a custom text GGUF model to make the benchmark available without built-in model downloads.
Expected outcome: Available custom GGUF files are included once; missing files, invalid headers, and alternate paths to the same file are excluded.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark detects custom text models and rejects invalid or duplicate files"`

#### Test case: Suitability benchmark gives Qwen explicit four billion parameter speed targets
Purpose: Apply explicit Qwen categorization and document budgets with validated environment overrides.
Expected outcome: Defaults match the existing Gemma 4B budgets, valid overrides are used, and non-finite, zero, negative, or malformed values fall back to defaults.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark gives Qwen explicit four billion parameter speed targets"`

#### Test case: Suitability benchmark only marks completed checks as completed
Purpose: Keep an interrupted first run from suppressing future automatic compatibility prompts.
Expected outcome: Incomplete runs do not set the completed flag; completed runs set and persist it, and a subsequent incomplete run preserves that previous completion.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark only marks completed checks as completed"`

#### Test case: Suitability benchmark Escape requests stop without hiding a running check
Purpose: Prevent Escape from bypassing the close guard and hiding a dialog whose worker is still running.
Expected outcome: Escape requests a stop and leaves the running dialog visible; it can be dismissed after running state ends.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark Escape requests stop without hiding a running check"`

#### Test case: Suitability benchmark respects the shared analysis runtime lock
Purpose: Protect runtime settings and hardware measurements from concurrent analysis.
Expected outcome: An active runtime lease prevents starting the benchmark. A no-model attempt releases its own lease and leaves analysis available.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark respects the shared analysis runtime lock"`

#### Test case: Suitability benchmark reports Vulkan GPU when CUDA is unavailable
Purpose: Ensure CUDA unavailability does not make the benchmark describe all GPU acceleration as unavailable when Vulkan is usable.
Setup: Build backend notes with CUDA unavailable and Vulkan available.
Procedure: Ask the suitability benchmark test access layer for text and image backend notes.
Expected outcome: Both notes report `GPU (target: Vulkan)`.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark reports Vulkan GPU when CUDA is unavailable"`

#### Test case: Suitability benchmark reports CPU only when no auto GPU backend is available
Purpose: Ensure auto backend reporting falls back to CPU only when no CUDA, Vulkan, or Metal accelerator is available.
Setup: Build an auto backend note with all accelerators unavailable.
Procedure: Ask the suitability benchmark test access layer for the backend note.
Expected outcome: The note starts with `CPU` and includes the GPU initialization failure reason.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark reports CPU only when no auto GPU backend is available"`

#### Test case: Suitability benchmark keeps explicit CUDA unavailability distinct from Vulkan
Purpose: Ensure an explicit CUDA fallback does not also claim Vulkan is unavailable when Vulkan was detected.
Setup: Build a CUDA backend fallback note with CUDA unavailable and Vulkan available.
Procedure: Ask the suitability benchmark test access layer for the backend note.
Expected outcome: The note reports CUDA unavailable, does not report Vulkan unavailable, and uses CPU because the requested backend fell back.
Run: `./build-tests/ai_file_sorter_tests "Suitability benchmark keeps explicit CUDA unavailability distinct from Vulkan"`

### `tests/unit/test_utils.cpp`

#### Test case: get_file_name_from_url extracts filename
Purpose: Ensure URL filename extraction returns the last path component.
Setup: Use a URL ending with a file name.
Procedure: Call `Utils::get_file_name_from_url()`.
Expected outcome: The returned string equals the file name (e.g., `mistral-7b.gguf`).
Run: `./build-tests/ai_file_sorter_tests "get_file_name_from_url extracts filename"`

#### Test case: get_file_name_from_url rejects malformed input
Purpose: Confirm invalid URLs are rejected.
Setup: Use a URL with no filename component.
Procedure: Call `Utils::get_file_name_from_url()` and expect an exception.
Expected outcome: A `std::runtime_error` is thrown.
Run: `./build-tests/ai_file_sorter_tests "get_file_name_from_url rejects malformed input"`

#### Test case: LLM storage override changes default download destination
Purpose: Ensure the configurable local LLM storage directory is used by URL-derived download paths.
Setup: Set a process-local LLM storage override to a temporary directory.
Procedure: Call `Utils::make_default_path_to_file_from_download_url()` for a GGUF URL.
Expected outcome: The resolved path points inside the override directory with the URL filename appended.
Run: `./build-tests/ai_file_sorter_tests "LLM storage override changes default download destination"`

#### Test case: is_cuda_available honors probe overrides
Purpose: Verify that CUDA availability probes are honored.
Setup: Install a test hook that returns `true`, then one that returns `false`.
Procedure: Call `Utils::is_cuda_available()` after each probe.
Expected outcome: The function returns `true` and then `false`, matching the probe.
Run: `./build-tests/ai_file_sorter_tests "is_cuda_available honors probe overrides"`

#### Test case: abbreviate_user_path strips home prefix
Purpose: Ensure user paths are shortened relative to `HOME`.
Setup: Create a temporary home directory, set `HOME`, and create a file inside `Documents/`.
Procedure: Call `Utils::abbreviate_user_path()` on the full path.
Expected outcome: The returned string omits the home prefix and begins with `Documents/`.
Run: `./build-tests/ai_file_sorter_tests "abbreviate_user_path strips home prefix"`

#### Test case: sanitize_path_label strips invalid UTF-8 bytes
Purpose: Ensure path labels remain valid UTF-8 even when upstream text contains malformed byte sequences.
Setup: Build a string containing an invalid UTF-8 byte between otherwise valid ASCII text.
Procedure: Call `Utils::sanitize_path_label()`.
Expected outcome: The invalid byte is removed and the returned label remains valid UTF-8 text.
Run: `./build-tests/ai_file_sorter_tests "sanitize_path_label strips invalid UTF-8 bytes"`

#### Test case: Windows Vulkan payload candidates prefer the BLAS runtime layout
Purpose: Ensure Windows runtime lookup prefers the packaged `vulkan-blas` payload before the legacy Vulkan layout.
Setup: Construct an executable path under a temporary install root using host-native filesystem joins. Only the payload layout is Windows-specific.
Procedure: Call `GgmlRuntimePaths::windows_vulkan_payload_candidate_dirs()`.
Expected outcome: The first candidate is `lib/precompiled/vulkan-blas/bin` and the second is `lib/precompiled/vulkan/bin`.
Run: `./build-tests/ai_file_sorter_tests "Windows Vulkan payload candidates prefer the BLAS runtime layout"`

#### Test case: Windows CPU runtime candidates fall back to the Vulkan runtime layout
Purpose: Ensure launcher-based Windows builds can reuse `wvulkan` when the dedicated CPU runtime directory is absent.
Setup: Construct an executable path under a temporary install root using host-native filesystem joins. Only the payload layout is Windows-specific.
Procedure: Call `GgmlRuntimePaths::windows_cpu_runtime_candidate_dirs()`.
Expected outcome: The candidate order starts with `wocuda` and then falls back to `wvulkan`.
Run: `./build-tests/ai_file_sorter_tests "Windows CPU runtime candidates fall back to the Vulkan runtime layout"`

#### Test case: Windows CPU runtime resolution falls back to the Vulkan runtime layout
Purpose: Ensure CPU launcher startup can reuse the Vulkan runtime directory when it already contains `ggml-cpu.dll`.
Setup: Create a temporary `lib/ggml/wvulkan` directory containing the required CPU runtime DLL names, without creating `wocuda`.
Procedure: Call `GgmlRuntimePaths::resolve_windows_cpu_runtime_dir()`.
Expected outcome: The resolved path points to `lib/ggml/wvulkan`.
Run: `./build-tests/ai_file_sorter_tests "Windows CPU runtime resolution falls back to the Vulkan runtime layout"`

#### Test case: Windows Vulkan payload resolution prefers the BLAS runtime layout
Purpose: Ensure Windows runtime lookup resolves the BLAS-enabled Vulkan payload when both layouts exist.
Setup: Create temporary `vulkan-blas/bin` and `vulkan/bin` directories containing the required runtime DLL names.
Procedure: Call `GgmlRuntimePaths::resolve_windows_vulkan_payload_dir()`.
Expected outcome: The resolved path points to `lib/precompiled/vulkan-blas/bin`.
Run: `./build-tests/ai_file_sorter_tests "Windows Vulkan payload resolution prefers the BLAS runtime layout"`

#### Test case: Linux Vulkan payload validation rejects stale runtime directories
Purpose: Ensure Linux launch/runtime checks refuse accelerator payloads that contain a backend plugin but omit the versioned core libraries and CPU backend module required by the ggml dynamic-backend layout.
Setup: Create a temporary Vulkan runtime directory with `libggml-vulkan.so` plus only unversioned core library names.
Procedure: Call `GgmlRuntimePaths::validate_linux_accelerator_payload()`.
Expected outcome: Validation fails with a reason that mentions missing Linux runtime dependencies.
Run: `./build-tests/ai_file_sorter_tests "Linux Vulkan payload validation rejects stale runtime directories"`

#### Test case: Linux Vulkan payload validation accepts compatible runtime directories
Purpose: Ensure Linux accelerator payloads remain usable when they contain both the Vulkan plugin and the mix of versioned core libraries and unversioned CPU backend module produced by `GGML_BACKEND_DL=ON`.
Setup: Create a temporary Vulkan runtime directory with `libggml-vulkan.so`, versioned core files such as `libggml.so.0` and `libllama.so.0`, and the CPU backend module `libggml-cpu.so`.
Procedure: Call `GgmlRuntimePaths::validate_linux_accelerator_payload()`.
Expected outcome: Validation succeeds with no rejection reason.
Run: `./build-tests/ai_file_sorter_tests "Linux Vulkan payload validation accepts compatible runtime directories"`

#### Test case: Linux backend environment sanitization demotes stale Vulkan payloads to CPU
Purpose: Ensure the runtime environment is rewritten to CPU when the configured Linux Vulkan payload is stale, preventing the app from advertising or attempting to use an incompatible GPU payload.
Setup: Point `AI_FILE_SORTER_GPU_BACKEND`, `LLAMA_ARG_DEVICE`, and `AI_FILE_SORTER_GGML_DIR` at a temporary stale Vulkan runtime directory.
Procedure: Call `GgmlRuntimePaths::sanitize_linux_backend_environment()`.
Expected outcome: The helper returns a rejection reason, sets `AI_FILE_SORTER_GPU_BACKEND=cpu`, sets `GGML_DISABLE_CUDA=1`, and clears the custom ggml directory/device overrides.
Run: `./build-tests/ai_file_sorter_tests "Linux backend environment sanitization demotes stale Vulkan payloads to CPU"`

#### Test case: sanitize_path_label preserves valid Unicode emoji labels
Purpose: Confirm valid Unicode labels are not stripped while sanitizing invalid path text.
Setup: Build a UTF-8 label containing a cloud emoji.
Procedure: Call `Utils::sanitize_path_label()`.
Expected outcome: The returned label exactly preserves the valid emoji-containing text.
Run: `./build-tests/ai_file_sorter_tests "sanitize_path_label preserves valid Unicode emoji labels"`

#### Test case: format_size keeps byte values in bytes below one kilobyte
Purpose: Ensure small file sizes remain reported in bytes instead of being divided by the kilobyte scale.
Setup: Use one value below 1024 bytes and one value at the kilobyte boundary.
Procedure: Call `Utils::format_size()` for both values.
Expected outcome: `999` formats as `999.00 B` and `1024` formats as `1.00 KB`.
Run: `./build-tests/ai_file_sorter_tests "format_size keeps byte values in bytes below one kilobyte"`

### `tests/unit/test_windows_cuda_probe.cpp`

The pure `WindowsCudaRuntimeSelection` policy runs on every host, including
Windows path strings with backslashes, forward slashes, and mixed separators.
Production Windows discovery and the test-access wrappers share that policy.
DLL discovery/loading and CUDA driver calls remain compiled only on Windows.

Issue #4 regressions:
- `WindowsCudaProbe resolves CUDA payload independently of the active backend`:
  CPU/Vulkan selection resolves the packaged CUDA sibling, custom CUDA overrides
  remain preferred, both Windows layouts work, and directories posing as DLLs are rejected.
- `Windows CUDA runtime selection prefers bundled dependencies over newer toolkits`:
  a matching bundled runtime wins over an unrelated, newer system toolkit.
- `WindowsCudaProbe discovers runtime DLLs bundled beside the CUDA backend` (Windows only):
  bundle discovery precedes installed toolkits and ignores backup files without loading a GPU.

`tests/test_windows_cuda_runtime.ps1` checks Windows CUDA packaging with temporary
toolkit fixtures and injected dependency lists. It covers CUDA 12 `bin` and CUDA 13
`bin/x64` layouts, exact imported DLL versions, the cuBLASLt companion, cudart for
device/memory probes, license copying, reuse without a toolkit, and rejection of
missing libraries/licenses or mismatched major versions before copying a partial set.
Run `powershell -NoProfile -ExecutionPolicy Bypass -File tests/test_windows_cuda_runtime.ps1`
or `ctest --test-dir build-tests-entitlement -R windows_cuda_runtime_staging --output-on-failure`.
The CTest case is registered only on Windows and needs neither a CUDA toolkit nor a GPU.

#### Additional selection-policy cases
- `Windows CUDA runtime selection validates DLL names without filesystem access`:
  checks suffix formats, malformed/overflowing input, and toolkit-version fallback.
- `Windows CUDA runtime selection handles Windows separators and case on every host`:
  checks case, dot segments, Unicode parent directories, and toolkit minor-version overrides.
- `Windows CUDA runtime selection preserves source and layout priorities`:
  checks explicit toolkit hints, x64/bin/root ordering, generic runtimes, and PhysX.
- `Windows CUDA runtime selection orders versions and breaks ties deterministically`:
  checks version preference, stable lexical tie-breaking, and invalid-candidate filtering.
- `Non-Windows CUDA probing reports no native runtime` (non-Windows only):
  verifies native probing stays inactive while pure policy tests remain available.

Run: `./build-tests/ai_file_sorter_tests "Windows CUDA runtime selection*,WindowsCudaProbe*,Non-Windows CUDA probing*"`

#### Test case: WindowsCudaProbe normalizes mixed-era runtime suffixes
Purpose: Ensure CUDA runtime DLL suffixes from legacy and modern CUDA versions are ranked by toolkit era rather than raw integer value.
Setup: Compare representative runtime names such as `cudart64_13.dll`, `cudart64_65.dll`, `cudart64_121.dll`, and `cudart64_110.dll`.
Procedure: Call the runtime-version rank helper for each runtime name.
Expected outcome: Modern CUDA 13 ranks above legacy CUDA 6.5, and CUDA 12.1 ranks above CUDA 11.0.
Run: `./build-tests/ai_file_sorter_tests "WindowsCudaProbe normalizes mixed-era runtime suffixes"`

#### Test case: WindowsCudaProbe prefers toolkit runtimes over legacy PhysX runtimes
Purpose: Avoid selecting obsolete CUDA runtime DLLs shipped with old NVIDIA PhysX installs when a real CUDA Toolkit runtime is available.
Setup: Provide one PhysX runtime path and one CUDA Toolkit runtime path.
Procedure: Rank both paths through the Windows CUDA probe test access layer.
Expected outcome: The CUDA Toolkit runtime is first and the PhysX runtime is last.
Run: `./build-tests/ai_file_sorter_tests "WindowsCudaProbe prefers toolkit runtimes over legacy PhysX runtimes"`

#### Test case: WindowsCudaProbe prefers x64 toolkit bin directories over generic toolkit copies
Purpose: Ensure the launcher prefers the architecture-specific CUDA Toolkit runtime directory when duplicate runtime versions exist.
Setup: Provide matching runtime DLL names under a toolkit root and under `bin/x64`.
Procedure: Rank both paths through the Windows CUDA probe test access layer.
Expected outcome: The `bin/x64` runtime path is selected before the generic toolkit-root copy.
Run: `./build-tests/ai_file_sorter_tests "WindowsCudaProbe prefers x64 toolkit bin directories over generic toolkit copies"`

#### Test case: WindowsCudaProbe requires the packaged CUDA backend to be loadable
Purpose: Prevent the Windows launcher from selecting CUDA when the driver/runtime exists but `ggml-cuda.dll` cannot load because a dependency such as cuBLAS is missing.
Setup: Build synthetic probe results with a usable CUDA driver/runtime and vary packaged-payload and backend-loadable flags.
Procedure: Call `WindowsCudaProbe::can_select_cuda_backend()`.
Expected outcome: CUDA is accepted only when the packaged payload is present and the backend load test passes.
Run: `./build-tests/ai_file_sorter_tests "WindowsCudaProbe requires the packaged CUDA backend to be loadable"`

### `tests/unit/test_native_chat_template.cpp`

Covers embedded-template rendering policy: system/user messages, assistant generation
framing, disabled thinking, long folder lists, media markers, and invalid inputs.
Run: `./build-tests/ai_file_sorter_tests "Native chat templates*"`

### `tests/unit/test_llm_selection_dialog_local.cpp`

#### Test case: LLM selection dialog hides retired models on fresh installations
Purpose: Keep retired Mistral and LLaMa models out of fresh categorization-model offerings.
Setup: Construct the dialog with clean settings and an empty isolated model directory.
Procedure: Collect the offered built-in local-model labels in dropdown order through test access.
Expected outcome: Only Qwen3.5 4B, Gemma 4B, and Gemma 7B appear, in that order, with Qwen marked Recommended.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog hides retired models on fresh installations"`

#### Test case: LLM selection dialog retains installed Mistral without changing the saved model
Purpose: Preserve access to an existing Mistral download even when another model is selected.
Setup: Save the Gemma choice and place Mistral weights in an isolated custom model directory.
Procedure: Inspect the offered choices and select Mistral.
Expected outcome: Mistral remains in the original model order and uses its existing artifact; opening or changing the dialog does not rewrite the saved selection.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog retains installed Mistral without changing the saved model"`

#### Test case: LLM selection dialog restores saved Mistral when its weights are missing
Purpose: Preserve older `Local_7b` selections and allow re-downloading missing weights.
Setup: Load the historical settings identifier and round-trip it through settings persistence with an empty custom model directory.
Procedure: Open the dialog, inspect the selection and downloader path, and switch away and back.
Expected outcome: Mistral remains offered and selected with its original download path, despite missing weights.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog restores saved Mistral when its weights are missing"`

#### Test case: LLM selection dialog hides unsaved Mistral after its weights are removed
Purpose: Refresh retired-model availability when the qualifying download disappears.
Setup: Keep Gemma as the saved choice, install Mistral, and select it temporarily in the dialog.
Procedure: Remove the test artifact and refresh local choices.
Expected outcome: Mistral disappears and the dialog falls back to Qwen 4B.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog hides unsaved Mistral after its weights are removed"`

#### Test case: LLM selection dialog restores Qwen and shares its visual text weights
Purpose: Round-trip the Qwen choice through settings without duplicating its text weights.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog restores Qwen and shares its visual text weights"`

#### Test case: LLM selection dialog defaults to the Qwen 4B local model
Purpose: Verify the built-in local categorization choice defaults to Qwen 4B when no prior selection is stored.
Setup: Construct the dialog with default settings on a clean config directory.
Procedure: Read the selected LLM choice from the dialog.
Expected outcome: The selected built-in choice is `Local_4b_Qwen35`.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog defaults to the Qwen 4B local model"`

#### Test case: LLM selection dialog switches between grouped model dropdowns
Purpose: Verify Local LLMs and API connections select the active model, update descriptions and credentials, and preserve each group's choice while switching tabs.
Expected outcome: Qwen is first and recommended, local descriptions follow the selected model, only the selected provider's inputs appear, and API acceptance requires a key and model. Changing the dialog does not overwrite saved settings.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog switches between grouped model dropdowns"`

#### Test case: LLM selection dialog keeps technical download details collapsed and compact
Purpose: Keep long URLs and local paths behind See details in the text-model and visual-file download sections.
Setup: Configure Qwen text and projector URLs containing a long path segment, open Downloads, and show the dialog.
Procedure: Expand and collapse each details panel, inspect the URL, local path, and metadata, then switch to Gemma with its URL unset.
Expected outcome: Details start hidden, show selectable technical information without the internal download URL setting in text-model and visual-file metadata, and do not significantly widen the dialog. Switching models updates metadata and clears the previous URL when the new model has no configured download.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog keeps technical download details collapsed and compact"`

#### Test case: LLM selection dialog restores saved API and custom dropdown selections
Purpose: Restore Gemini, OpenAI, custom API, and custom local choices into the correct tab and dropdown.
Expected outcome: The saved provider or model and custom entry ids are selected, including custom entries that are not first in their lists, and the corresponding management controls appear.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog restores saved API and custom dropdown selections"`

#### Test case: LLM selection dialog requires a custom entry when its dropdown is empty
Purpose: Keep empty custom local and API choices available for adding entries without accepting an incomplete selection.
Expected outcome: The selected custom controls appear, the selected id is empty, and OK is disabled until an entry is available.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog requires a custom entry when its dropdown is empty"`

#### Test case: LLM selection dialog emphasizes the visual model selector
Purpose: Keep the image-analysis visual model selector visually discoverable.
Setup: Construct the LLM selection dialog on a clean config directory.
Procedure: Inspect the visual model combo box through test access.
Expected outcome: The combo has the emphasized object name, larger minimum footprint, fixed vertical sizing, and accent border/background/font styling.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog emphasizes the visual model selector"`

#### Test case: LLM selection dialog keeps the legacy LLaMa choice when the previous Q4 artifact exists
Purpose: Ensure the legacy built-in LLaMa option still appears for users who only have the older pre-Gemma Q4 artifact on disk.
Setup: Write the historical `Llama-3.2-3B-Instruct-bf16-q4_k.gguf` file into the default local LLM cache and preselect `Local_3b_legacy`.
Procedure: Construct the dialog and read back the selected choice.
Expected outcome: The dialog keeps `Local_3b_legacy` selected instead of silently falling back to Gemma 4B.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog keeps the legacy LLaMa choice when the previous Q4 artifact exists"`

#### Test case: LLM selection dialog downloads Gemma 4B to the shared visual-model path
Purpose: Prevent duplicate Gemma 3 4B downloads when the categorization and visual Gemma model URLs point to the same GGUF artifact.
Setup: Configure matching Gemma 4B local/visual download URLs in a temporary runtime directory and select the Gemma 4B local categorization model.
Procedure: Construct the dialog and inspect the local downloader destination.
Expected outcome: The downloader targets the visual backend storage path (`gemma-3-4b-it/model.gguf`) instead of the legacy flat URL-derived filename.
Run: `./build-tests/ai_file_sorter_tests "LLM selection dialog downloads Gemma 4B to the shared visual-model path"`

### `tests/unit/test_llm_selection_visual_backend_model.cpp`

#### Test case: LLM selection visual backend model builds built-in and visual custom items
Purpose: Verify the extracted visual backend combo model lists built-in backends and only custom LLMs that have visual artifacts.
Setup: Create one text-only custom LLM and one custom visual LLM.
Procedure: Build visual backend combo items with fixed localized label strings.
Expected outcome: Qwen is listed first and marked recommended among the built-in backends, and only the visual custom LLM appears.
Run: `./build-tests/ai_file_sorter_tests "LLM selection visual backend model builds built-in and visual custom items"`

#### Test case: LLM selection visual backend model chooses requested default and fallback ids
Purpose: Ensure visual backend selection restoration prefers the requested id, then the default backend, then an empty result when no items exist.
Setup: Build combo items without custom visual LLMs.
Procedure: Resolve requested, missing, and empty selections through the helper.
Expected outcome: Existing ids are preserved, missing ids fall back to Gemma, and item indexes are reported deterministically.
Run: `./build-tests/ai_file_sorter_tests "LLM selection visual backend model chooses requested default and fallback ids"`

#### Test case: LLM selection visual backend model resolves canonical descriptors
Purpose: Verify selected visual model ids map to the descriptor used by dialog/runtime code.
Setup: Use a custom visual id and an unknown built-in id.
Procedure: Resolve descriptors and canonical ids through the helper.
Expected outcome: Custom ids use the custom descriptor and unknown ids fall back to the default Qwen descriptor.
Run: `./build-tests/ai_file_sorter_tests "LLM selection visual backend model resolves canonical descriptors"`

### `tests/unit/test_llm_selection_dialog_visual.cpp` (non-Windows only)

#### Test case: Visual model entry shows missing env var state
Purpose: Confirm UI indicates missing download URLs for the selected legacy LLaVA visual backend.
Setup: Select the legacy LLaVA backend, clear `LLAVA_MODEL_URL` and `LLAVA_MMPROJ_URL`, and construct the dialog.
Procedure: Fetch the active visual-model entry via test access.
Expected outcome: The status label reports the missing environment variable and the download button is disabled.
Run: `./build-tests/ai_file_sorter_tests "Visual model entry shows missing env var state"`

#### Test case: Visual model entry shows resume state for partial downloads
Purpose: Validate resume state for partial legacy LLaVA visual-model downloads.
Setup: Select the legacy LLaVA backend, create a fake source file and a smaller destination file, and inject metadata headers with an expected size.
Procedure: Update the active visual-model entry state.
Expected outcome: The status label indicates a partial download and the download button changes to "Resume download" and is enabled.
Run: `./build-tests/ai_file_sorter_tests "Visual model entry shows resume state for partial downloads"`

#### Test case: Visual model entry reports download errors
Purpose: Ensure download failures are surfaced in the UI.
Setup: Select the legacy LLaVA backend, inject a network-available override, and inject a download probe that returns a CURL connection error.
Procedure: Start the active visual-model download and wait for the label to update.
Expected outcome: The status label begins with "Download error:" indicating the failure is shown to the user.
Run: `./build-tests/ai_file_sorter_tests "Visual model entry reports download errors"`

#### Test case: Visual backend selection switches descriptor-driven download state
Purpose: Verify the visual download UI is driven by the selected backend descriptor rather than hardcoded LLaVA rows.
Setup: Clear both the Gemma and LLaVA env vars, initialize settings with the legacy LLaVA backend, and construct the dialog.
Procedure: Confirm the saved LLaVA backend id and missing-env state, switch the dialog to the Gemma backend through the test access layer, and inspect the active model entry again.
Expected outcome: The selected backend id changes to `gemma-3-4b-it`, and the visible model entry now reports the missing `GEMMA3_4B_MODEL_URL` variable instead of the LLaVA backend env var.
Run: `./build-tests/ai_file_sorter_tests "Visual backend selection switches descriptor-driven download state"`

#### Test case: Visual dialog defaults to recommended Qwen backend
Purpose: Verify the visual-model combo defaults to Qwen, lists it first, and marks it as recommended in the download dialog.
Setup: Construct the dialog with default settings on a clean config directory.
Procedure: Read the selected visual backend id and the current combo-box label through the test access layer.
Expected outcome: The selected backend id is `qwen3.5-4b`, and the first combo item is selected with the label `Qwen3.5 4B (Recommended)`.
Run: `./build-tests/ai_file_sorter_tests "Visual dialog defaults to recommended Qwen backend"`

#### Test case: Visual dialog does not mark another backend's legacy generic mmproj as downloaded
Purpose: Ensure generic legacy mmproj filenames are not attributed to the wrong visual backend.
Setup: Configure a non-LLaVA backend and place a legacy generic mmproj artifact that belongs to a different backend.
Procedure: Build the dialog and inspect the selected backend download state.
Expected outcome: The selected backend does not report complete just because another backend's generic mmproj file exists.
Run: `./build-tests/ai_file_sorter_tests "Visual dialog does not mark another backend's legacy generic mmproj as downloaded"`

#### Test case: Visual dialog accepts the legacy LLaVA generic mmproj without metadata
Purpose: Preserve compatibility with existing LLaVA downloads that predate sidecar metadata.
Setup: Select the legacy LLaVA backend and create the older generic mmproj file without metadata.
Procedure: Build the dialog and inspect the active visual-model entry.
Expected outcome: The LLaVA entry treats the legacy generic mmproj as available.
Run: `./build-tests/ai_file_sorter_tests "Visual dialog accepts the legacy LLaVA generic mmproj without metadata"`

#### Test case: Visual dialog does not mark invalid preferred artifacts as ready
Purpose: Ensure the visual download UI does not treat corrupt backend-specific GGUF files as ready just because they exist on disk.
Setup: Select the Gemma visual backend, create a valid mmproj artifact, and create an invalid model artifact at the preferred backend storage path.
Procedure: Build the dialog and inspect the selected backend entry for the invalid model artifact.
Expected outcome: The entry reports that the downloaded file is invalid or incomplete instead of showing `Model ready.`.
Run: `./build-tests/ai_file_sorter_tests "Visual dialog does not mark invalid preferred artifacts as ready"`

### `tests/unit/test_visual_llm_runtime.cpp`

#### Test case: VisualLlmRuntime resolves the Qwen model and matching projector
Purpose: Resolve the Qwen visual backend and its matching projector with Qwen as the default.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime resolves the Qwen model and matching projector"`

#### Test case: Qwen projector lookup rejects ambiguous legacy files without matching metadata
Purpose: Prevent a generic `mmproj-F16.gguf` belonging to another model from being
silently reused as Qwen's projector; require matching download provenance for legacy files.
Run: `./build-tests/ai_file_sorter_tests "Qwen projector lookup rejects ambiguous legacy files without matching metadata"`

#### Test case: Default visual model descriptor exposes the MTMD backend catalog
Purpose: Verify the built-in visual model catalog exposes the expected default backend descriptor and the alternate backend entries used by the selector UI.
Setup: Load the default visual model descriptor from the catalog.
Procedure: Inspect the backend id, display name, architecture, prompt policy, required artifact env vars, and the presence of the supported LLaVA Mistral and Gemma backend descriptors.
Expected outcome: The default backend resolves to the Qwen descriptor with separate model and mmproj artifact entries and the structured multimodal prompt policy, while the catalog also exposes `llava-v1.6-mistral-7b`; the disabled Vicuna backend is not registered.
Run: `./build-tests/ai_file_sorter_tests "Default visual model descriptor exposes the MTMD backend catalog"`

#### Test case: VisualLlmRuntime resolves the active backend through descriptor artifacts
Purpose: Ensure default runtime resolution goes through the descriptor catalog and resolves both model and mmproj artifacts.
Setup: Set `QWEN35_4B_MODEL_URL` and `QWEN35_4B_MMPROJ_URL`, then create the model and mmproj files at their preferred storage paths.
Procedure: Call `resolve_active_backend()` and `resolve_paths()`.
Expected outcome: The backend resolves successfully, returns the Qwen descriptor, and maps both artifacts to their preferred storage paths.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime resolves the active backend through descriptor artifacts"`

#### Test case: VisualLlmRuntime resolves built-in Gemma after Settings restores custom storage
Purpose: Prove persisted `LlmStorageDir` is restored before built-in visual backend artifact resolution.
Setup: Save `LlmStorageDir` to a temporary custom model directory, create Gemma visual artifacts there, and clear the process-local storage override.
Procedure: Reload `Settings`, then resolve the saved Gemma visual backend through `VisualLlmRuntime::resolve_active_backend()`.
Expected outcome: Resolution succeeds and returns the model and mmproj paths under the custom storage directory.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime resolves built-in Gemma after Settings restores custom storage"`

#### Test case: VisualLlmRuntime resolves custom visual LLM artifacts
Purpose: Ensure a user-provided local GGUF plus MMProj pair can be used as the visual model backend.
Setup: Create valid GGUF files for a custom model and matching MMProj, then build a custom LLM entry with both paths.
Procedure: Resolve `custom:<id>` through `VisualLlmRuntime::resolve_active_backend()`.
Expected outcome: The runtime returns the generic custom visual descriptor and resolves both configured paths.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime resolves custom visual LLM artifacts"`

#### Test case: VisualLlmRuntime reports missing artifacts in Unicode storage without throwing
Purpose: Keep missing-model diagnostics safe for storage paths containing Chinese and Devanagari characters, including on Windows code pages that cannot represent them.
Setup: Point isolated model storage at a Unicode temporary directory and configure fixture-only model/projector URLs.
Procedure: Resolve a missing model, a missing projector and an invalid model with and without an error-output pointer.
Expected outcome: Resolution returns no backend without throwing, and diagnostics preserve the complete UTF-8 path. No model is loaded or downloaded.
Run: `./build-tests/ai_file_sorter_tests "[unicode-model-paths]"`

#### Test case: Visual model dialog opens with missing artifacts in Unicode storage
Purpose: Prevent opening model selection from crashing when optional model files are absent under a non-Latin storage path.
Setup: Use isolated configuration and Unicode storage, with compatibility benchmarking suppressed.
Procedure: Construct the real model dialog with Qwen selected for no downloaded artifacts, a downloaded text model without its projector, and both artifacts downloaded; inspect status and local-path details.
Expected outcome: The dialog opens, retains the selected backend, shows a status and preserves the complete Unicode path rather than throwing a filesystem conversion exception. This test runs on Windows as well as other platforms.
Run: `./build-tests/ai_file_sorter_tests "[unicode-model-paths]"`

#### Test case: VisualLlmRuntime rejects custom visual LLMs without MMProj
Purpose: Ensure a custom text-only local LLM is not treated as usable for image analysis.
Setup: Create a valid custom model GGUF entry without an MMProj path.
Procedure: Resolve `custom:<id>` through `VisualLlmRuntime::resolve_active_backend()`.
Expected outcome: Resolution fails with guidance to edit the custom LLM and add an MMProj file.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime rejects custom visual LLMs without MMProj"`

#### Test case: VisualLlmRuntime reports missing backend URLs before resolving artifacts
Purpose: Confirm runtime resolution fails early when the configured visual backend is missing its required URL environment variables.
Setup: Clear `QWEN35_4B_MODEL_URL` and `QWEN35_4B_MMPROJ_URL`.
Procedure: Call `resolve_active_backend()` with an error string output.
Expected outcome: Resolution fails and reports the existing missing-URL guidance message.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime reports missing backend URLs before resolving artifacts"`

#### Test case: VisualLlmRuntime resolves a non-default backend by id
Purpose: Confirm the runtime abstraction can resolve a second visual backend without changing the calling code.
Setup: Set `GEMMA3_4B_MODEL_URL` and `GEMMA3_4B_MMPROJ_URL`, then create the corresponding model and mmproj files at their resolved download destinations.
Procedure: Call `resolve_active_backend("gemma-3-4b-it")`.
Expected outcome: The runtime returns the Gemma descriptor and resolves both artifact paths from the alternate backend env vars.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime resolves a non-default backend by id"`

#### Test case: VisualLlmRuntime rejects invalid preferred GGUF artifacts
Purpose: Ensure preferred backend artifact paths are only accepted when they contain a valid GGUF header.
Setup: Configure the default Qwen backend and create invalid placeholder files at the preferred model and mmproj storage paths.
Procedure: Call `resolve_active_backend()` with an error string output.
Expected outcome: Resolution fails and reports the preferred model artifact as missing, because invalid GGUF placeholders are ignored.
Run: `./build-tests/ai_file_sorter_tests "VisualLlmRuntime rejects invalid preferred GGUF artifacts"`

### `tests/unit/test_settings_image_options.cpp`

- `Settings defaults undo content verification off and persists both choices` checks the default, opt-in and opt-out after reload. Run `./build-tests/ai_file_sorter_tests "[undo-runs]"`.


#### Test case: Settings defaults image analysis off even when visual LLM files exist
Purpose: Verify that image analysis defaults remain off when no settings file exists, even if model files are present.
Setup: Create dummy LLaVA model files in the expected location and load settings from an empty config directory.
Procedure: Call `Settings::load()` and read the image analysis flags.
Expected outcome: `load()` returns false, and both analyze and offer-rename flags are false.
Run: `./build-tests/ai_file_sorter_tests "Settings defaults image analysis off even when visual LLM files exist"`

#### Test case: Settings defaults image analysis off when visual LLM files are missing
Purpose: Verify default settings are still off when model files are absent.
Setup: Use a fresh config directory with no LLaVA files.
Procedure: Call `Settings::load()` and read image analysis flags.
Expected outcome: `load()` returns false and analysis/offer-rename remain disabled.
Run: `./build-tests/ai_file_sorter_tests "Settings defaults image analysis off when visual LLM files are missing"`

#### Test case: Settings persists recent network locations
Purpose: Ensure recently used UNC network roots persist and duplicate entries are collapsed.
Setup: Use a temporary config directory and set repeated network locations.
Procedure: Save settings, reload into a new `Settings` instance, and read the recent network location list.
Expected outcome: The reloaded list keeps unique locations in saved order.
Run: `./build-tests/ai_file_sorter_tests "Settings persists recent network locations"`

#### Test case: Settings defaults use subcategories on when config key is missing
Purpose: Ensure the main-window subcategory toggle stays enabled by default when older or partial config files omit the `UseSubcategories` key.
Setup: Create a temporary config file with a `Settings` section that omits `UseSubcategories`.
Procedure: Reload settings from disk.
Expected outcome: `Settings::load()` succeeds and `get_use_subcategories()` returns `true`.
Run: `./build-tests/ai_file_sorter_tests "Settings defaults use subcategories on when config key is missing"`

#### Test case: Settings persists existing folder-tree sorting mode
Purpose: Ensure the selected sorting mode and new-folder suggestion toggle survive a settings round-trip.
Setup: Use a temporary config directory and enable existing-folder sorting plus suggested new folders.
Procedure: Save settings, reload into a new `Settings` instance, and read the sorting fields.
Expected outcome: The reloaded settings report `ExistingFolderTree` and keep new-folder suggestions enabled.
Run: `./build-tests/ai_file_sorter_tests "Settings persists existing folder-tree sorting mode"`

#### Test case: Settings persists Johnny.Decimal plugin suggestion suppression
Purpose: Ensure the permanent opt-out for the Johnny.Decimal plugin suggestion survives a settings round-trip.
Setup: Use a temporary config directory and enable the suppression setting.
Procedure: Save settings, reload into a new `Settings` instance, and read the suppression flag.
Expected outcome: The reloaded settings keep the Johnny.Decimal plugin suggestion hidden.
Run: `./build-tests/ai_file_sorter_tests "Settings persists Johnny.Decimal plugin suggestion suppression"`

#### Test case: Settings persists destination folder separately from analyzed folder
Purpose: Ensure users can store a category destination root independently from the folder being analyzed.
Setup: Use a temporary config directory and set different analyzed and destination folders.
Procedure: Save settings, reload them, and clear the destination override.
Expected outcome: The analyzed folder and destination folder persist separately, and the effective destination falls back to the analyzed folder when the override is empty.
Run: `./build-tests/ai_file_sorter_tests "Settings persists destination folder separately from analyzed folder"`

#### Test case: Settings enforces rename-only implies offer rename
Purpose: Ensure rename-only cannot be enabled without offer-rename.
Setup: Save settings with analyze on, offer-rename off, and rename-only on.
Procedure: Reload settings from disk.
Expected outcome: Offer-rename is forced on while rename-only and process-only settings persist.
Run: `./build-tests/ai_file_sorter_tests "Settings enforces rename-only implies offer rename"`

#### Test case: Settings persists options group expansion state
Purpose: Ensure the image/document option group expansion states persist across load/save.
Setup: Use a temporary config directory and set expanded flags for image and document groups.
Procedure: Save settings, reload into a new `Settings` instance, and read the flags.
Expected outcome: The expansion flags match the saved values.
Run: `./build-tests/ai_file_sorter_tests "Settings persists options group expansion state"`

#### Test case: Settings persists review auto-approve operation options
Purpose: Ensure the review-dialog filename and categorization auto-approve options survive a save/load round-trip.
Setup: Use a temporary config directory and enable both review auto-approval options.
Procedure: Save settings, reload into a new `Settings` instance, and read both flags.
Expected outcome: The reloaded settings keep filename and categorization auto-approval enabled.
Run: `./build-tests/ai_file_sorter_tests "Settings persists review auto-approve operation options"`

#### Test case: Settings persists What's New shown version independently of updater skip state
Purpose: Ensure the once-per-version What's New popup state does not reuse or corrupt updater skip-version state.
Setup: Use a temporary config directory, set both `SkippedVersion` and `WhatsNewVersionShown`, and save settings.
Procedure: Reload settings from disk and read both version fields.
Expected outcome: Both fields retain their independent saved values.
Run: `./build-tests/ai_file_sorter_tests "Settings persists What's New shown version independently of updater skip state"`

#### Test case: Settings persists selected visual model backend
Purpose: Ensure the chosen visual backend survives a save/load round-trip so the dialog and runtime stay aligned.
Setup: Use a temporary config directory and set the visual backend id to `gemma-3-4b-it`.
Procedure: Save settings, reload into a new `Settings` instance, and read the stored visual backend id.
Expected outcome: The reloaded settings still report `gemma-3-4b-it`.
Run: `./build-tests/ai_file_sorter_tests "Settings persists selected visual model backend"`

### `tests/unit/test_windows_network_locations.cpp`

#### Test case: WindowsNetworkLocations extracts UNC share roots
Purpose: Ensure Windows UNC paths are reduced to stable `\\server\share` roots for the File Explorer network section.
Setup: Use representative UNC, slash-normalized UNC, incomplete UNC, and local-drive paths.
Procedure: Call `WindowsNetworkLocations::unc_share_root()`.
Expected outcome: Complete UNC paths return the share root, while incomplete or local paths return empty.
Run: `./build-tests/ai_file_sorter_tests "WindowsNetworkLocations extracts UNC share roots"`

#### Test case: WindowsNetworkLocations identifies supported network paths
Purpose: Verify that UNC locations qualify as supported network locations and local drive roots do not.
Setup: Use one UNC share and one local drive root.
Procedure: Call `is_unc_path()` and `is_network_location_path()`.
Expected outcome: The UNC path is accepted and the local root is rejected.
Run: `./build-tests/ai_file_sorter_tests "WindowsNetworkLocations identifies supported network paths"`

### `tests/unit/test_llava_image_analyzer.cpp`

#### Test case: LlavaImageAnalyzer builds a descending visual GPU-layer retry ladder
Purpose: Ensure visual model-load retries probe smaller `n_gpu_layers` values before giving up on GPU execution.
Setup: Use the visual analyzer test access helper with an initial headroom-aware layer count of `20`.
Procedure: Build the visual retry ladder from the starting layer count.
Expected outcome: The ladder descends as `20, 15, 11, 8, 6, 4, 3, 2, 1`.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer builds a descending visual GPU-layer retry ladder"`

#### Test case: LlavaImageAnalyzer keeps a single visual GPU-layer retry candidate at one layer
Purpose: Avoid redundant retry work once the visual ladder reaches the minimum offload count.
Setup: Use the visual analyzer test access helper with an initial layer count of `1`.
Procedure: Build the visual retry ladder from the starting layer count.
Expected outcome: The ladder contains only `1`.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer keeps a single visual GPU-layer retry candidate at one layer"`

#### Test case: LlavaImageAnalyzer keeps guarded visual projectors on CPU when headroom is tight
Purpose: Verify CUDA and Vulkan visual projector GPU use is gated by available memory headroom.
Setup: Use the visual analyzer test access helper with a representative LLaVA mmproj size and two free-memory levels.
Procedure: Check CUDA and Vulkan with tight memory, CUDA with comfortable memory, and Metal as an unguarded backend.
Expected outcome: CUDA and Vulkan decline projector GPU use when headroom is tight; CUDA accepts it with enough headroom, and Metal remains unchanged.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer keeps guarded visual projectors on CPU when headroom is tight"`

#### Test case: LlavaImageAnalyzer exposes legacy LLaVA prompt policy
Purpose: Verify the legacy visual backends keep the older prompt wording expected by the LLaVA path.
Setup: Use the prompt-policy test access helpers with the legacy policy.
Procedure: Inspect the generated description and filename prompts.
Expected outcome: The description prompt keeps the `Image: <__media__>` / `Description:` shape, and the filename prompt still includes the legacy filename example and trailing `Filename:` cue.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer exposes legacy LLaVA prompt policy"`

#### Test case: LlavaImageAnalyzer exposes structured multimodal prompt policy
Purpose: Verify newer multimodal backends can use a stricter instruction-oriented prompt without changing the runtime abstraction.
Setup: Use the prompt-policy test access helpers with the structured multimodal policy.
Procedure: Inspect the generated description and filename prompts.
Expected outcome: The policy adds explicit system guidance, keeps the media marker in the user prompt, and uses structured filename rules aimed at instruction-tuned backends.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer exposes structured multimodal prompt policy"`

#### Test case: LlavaImageAnalyzer supports WebP files for visual routing
Purpose: Ensure `.webp` files enter the visual content-analysis pipeline instead of being treated as unsupported image inputs.
Setup: Provide representative lower-case, upper-case, and non-image paths.
Procedure: Call `LlavaImageAnalyzer::is_supported_image()` for each path.
Expected outcome: `.webp` and `.WEBP` return true, while a non-image extension returns false.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer supports WebP files for visual routing"`

#### Test case: LlavaImageAnalyzer decodes WebP through runtime fallback for visual analysis
Purpose: Verify WebP input can be decoded and converted to MTMD-compatible PNG bytes even when Qt's image reader needs the runtime libwebp fallback.
Setup: Write a tiny valid WebP fixture into a temporary directory.
Procedure: Decode and transcode the fixture through the visual analyzer test-access helper.
Expected outcome: The helper reports that the WebP can be decoded and encoded as non-empty PNG bytes.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer decodes WebP through runtime fallback for visual analysis"`

#### Test case: LlavaImageAnalyzer lowers visual ngl when reserving mmproj headroom
Purpose: Ensure the visual GPU layer estimate reserves enough VRAM for the projector and multimodal eval path instead of blindly offloading every text layer that fits.
Setup: Create sparse temporary model files that mirror the logged Gemma visual model and mmproj sizes, then feed the helper the observed 3.7 GiB CUDA memory snapshot.
Procedure: Ask the visual test helper for the mmproj-aware `n_gpu_layers` cap.
Expected outcome: The helper trims the visual GPU layer count down to `20`, leaving headroom for mmproj and MTMD evaluation.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer lowers visual ngl when reserving mmproj headroom"`

#### Test case: LlavaImageAnalyzer reconciles visual ngl to the GPU tier when the reserve-aware estimate is only slightly lower
Purpose: Avoid overly conservative visual caps when the headroom math lands only a few layers below the GPU's overall VRAM tier.
Setup: Create sparse temporary Gemma visual model and mmproj fixtures, then simulate a slightly lower free-memory snapshot on the same 3.7 GiB CUDA card class.
Procedure: Ask the visual test helper for the mmproj-aware `n_gpu_layers` cap with the reduced free-memory value.
Expected outcome: The helper reconciles the result back up to `20` instead of staying at an overly austere lower cap.
Run: `./build-tests/ai_file_sorter_tests "LlavaImageAnalyzer reconciles visual ngl to the GPU tier when the reserve-aware estimate is only slightly lower"`

### `tests/unit/test_checkbox_matrix.cpp`

#### Test case: Checkbox combinations route entries without renamed files
Purpose: Exhaustively validate the file-routing logic for every combination of checkbox flags.
Setup: Define a fixed sample set containing an image, a document, an other file, and a directory. Use an empty set of renamed files.
Procedure: Iterate all 128 combinations of analysis and filtering flags, call `split_entries_for_analysis()`, and compute the expected bucket for each entry.
Expected outcome: Each entry appears only in its expected bucket, image and document buckets contain only supported file types, and a detailed per-combination summary is printed.
Run: `./build-tests/ai_file_sorter_tests "Checkbox combinations route entries without renamed files"`

#### Test case: Checkbox combinations route entries with renamed files
Purpose: Validate routing when image and document entries have already been renamed.
Setup: Use the same sample set but mark the image and document names as already renamed.
Procedure: Repeat the 128-combination sweep and compare actual buckets to expected behavior for rename-only and categorization scenarios.
Expected outcome: Already-renamed items are either skipped or routed to filename-based categorization depending on the rename-only flags, with all entries matching the expected bucket.
Run: `./build-tests/ai_file_sorter_tests "Checkbox combinations route entries with renamed files"`

### `tests/unit/test_llm_downloader.cpp`

#### Test case: LLMDownloader retries full download after a range error
Purpose: Ensure a failed resume attempt triggers a full restart.
Setup: Create a partial destination file and configure the downloader with resume headers. Inject a download probe that returns `CURLE_HTTP_RANGE_ERROR` on the first call and succeeds on the second.
Procedure: Start the download and wait for completion.
Expected outcome: Two attempts are recorded, the second starts from offset 0, the final file size matches the expected size, and no error is reported.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader retries full download after a range error"`

#### Test case: LLMDownloader uses cached metadata for partial downloads
Purpose: Validate that cached metadata drives download status.
Setup: Create a partial local file and an `.aifs.meta` file with the expected content length.
Procedure: Construct the downloader and query its status.
Expected outcome: Both local and overall download status report `InProgress`, content length is read from metadata, and the downloader is not yet initialized.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader uses cached metadata for partial downloads"`

#### Test case: LLMDownloader resets to not started when local file is missing
Purpose: Ensure metadata alone does not imply a partial download.
Setup: Create metadata without the local file.
Procedure: Construct the downloader and query its status.
Expected outcome: The status is `NotStarted` for both local and overall views.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader resets to not started when local file is missing"`

#### Test case: LLMDownloader treats full local file as complete with cached metadata
Purpose: Confirm that a complete local file is recognized as complete.
Setup: Create a local file whose size matches the cached content length.
Procedure: Construct the downloader and query its status.
Expected outcome: Both local and overall download status report `Complete`.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader treats full local file as complete with cached metadata"`

#### Test case: LLMDownloader rejects short completed downloads before replacing the final file
Purpose: Ensure a truncated download cannot overwrite an existing completed model file during finalization.
Setup: Seed a valid final GGUF file, configure the downloader with an expected content length, and inject a probe that writes a one-byte partial file before returning success.
Procedure: Start the download and wait for the error callback.
Expected outcome: Finalization fails with a size-mismatch error, the original final file remains intact, and the short `.part` file is preserved for inspection.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader rejects short completed downloads before replacing the final file"`

#### Test case: LLMDownloader rejects invalid GGUF downloads before replacing the final file
Purpose: Ensure a completed transfer still fails if the resulting `.gguf` payload does not contain a GGUF header.
Setup: Seed a valid final GGUF file, configure the downloader with a matching expected size, and inject a probe that writes same-sized non-GGUF bytes to the partial file before returning success.
Procedure: Start the download and wait for the error callback.
Expected outcome: Finalization fails with an `expected GGUF header` error, the original final file remains intact, and the invalid `.part` file is left on disk.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader rejects invalid GGUF downloads before replacing the final file"`

#### Test case: LLMDownloader does not let callers retarget an active download
Purpose: Prevent live downloads from being rebound to a different model URL while the worker thread is still running.
Setup: Start a download with a blocking test probe so the worker thread remains active.
Procedure: Call `set_download_url()` with a different URL before releasing the probe.
Expected outcome: `set_download_url()` throws, the active download keeps its original URL, and the worker exits cleanly after cancellation.
Run: `./build-tests/ai_file_sorter_tests "LLMDownloader does not let callers retarget an active download"`

### `tests/unit/test_update_feed.cpp`

#### Test case: UpdateFeed selects the correct platform stream
Purpose: Ensure the updater resolves the correct platform-specific stream from the shared feed.
Setup: Build a feed JSON payload with distinct `windows`, `macos`, and `linux` entries.
Procedure: Parse the feed for each platform enum.
Expected outcome: Each platform receives its own version and URLs, and the Windows installer checksum is normalized.
Run: `./build-tests/ai_file_sorter_tests "UpdateFeed selects the correct platform stream"`

#### Test case: UpdateFeed keeps Windows Light editions on their own update streams
Purpose: Verify installed and portable Light builds select the download for their edition.
Procedure: Parse a feed containing all three Windows streams, then one containing only the Full stream.
Expected outcome: Light Installer receives its installer and checksum, Light Portable receives its ZIP, and neither uses the Full installer when its own stream is missing.
Run: `./build-tests/ai_file_sorter_tests "UpdateFeed keeps Windows Light editions on their own update streams"`

#### Test case: UpdateFeed falls back to the legacy single-stream schema
Purpose: Preserve compatibility with existing single-stream feeds.
Setup: Build a feed JSON payload with the original flat `update` object.
Procedure: Parse the feed for a platform.
Expected outcome: The legacy fields are still accepted and returned as update info.
Run: `./build-tests/ai_file_sorter_tests "UpdateFeed falls back to the legacy single-stream schema"`

#### Test case: UpdateFeed normalizes changelog items from text feeds
Purpose: Verify the feed parser accepts a single `changelog` text block and converts bullet-prefixed lines into clean list items.
Setup: Build a legacy single-stream feed whose `changelog` is a multi-line string using `-`, `*`, and `•`.
Procedure: Parse the feed for Linux.
Expected outcome: The changelog is normalized into clean items without the original bullet prefixes.
Run: `./build-tests/ai_file_sorter_tests "UpdateFeed normalizes changelog items from text feeds"`

#### Test case: UpdateInstaller safely resumes an interrupted HTTP download

Run: `./build-tests/ai_file_sorter_tests "[resume]"`

The loopback fixture disconnects after three bytes. Check the next request's offset,
a valid suffix, full-body replacement, and a single clean retry after a malformed
range or HTTP 416. The final installer must match the original bytes.

#### Test case: UpdateInstaller downloads, verifies, and reuses a cached installer
Purpose: Validate the Windows-style installer preparation flow without network access.
Setup: Inject a fake installer download callback and a fake launch callback.
Procedure: Prepare the installer twice and then launch it.
Expected outcome: The first prepare downloads and verifies the installer, the second reuses the cached artifact, and the launch callback receives the finalized path.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller downloads, verifies, and reuses a cached installer"`

#### Test case: UpdateInstaller rejects installers that fail SHA-256 verification
Purpose: Ensure invalid installer downloads are rejected before launch.
Setup: Inject a fake download callback that writes mismatched bytes.
Procedure: Prepare the installer with an expected SHA-256 that does not match.
Expected outcome: Preparation fails and no finalized installer path is returned.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller rejects installers that fail SHA-256 verification"`

#### Test case: UpdateInstaller redownloads cached installers that fail verification
Purpose: Ensure corrupted cached installers are not reused silently.
Setup: Prepare a valid cached installer, then overwrite it with different bytes.
Procedure: Prepare the installer a second time with the same expected SHA-256.
Expected outcome: The cached file is rejected, a new download occurs, and the finalized installer contents match the expected payload.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller redownloads cached installers that fail verification"`

#### Test case: UpdateInstaller reports canceled downloads and removes partial files
Purpose: Confirm cancelation produces a canceled result instead of a generic failure and cleans up partial output.
Setup: Inject a fake download callback that writes a partial file and then throws the installer cancelation exception when the cancel probe is true.
Procedure: Call `prepare()` with a cancel probe that always returns true.
Expected outcome: Preparation returns `Canceled`, no finalized installer path is returned, and the partial `.part` file is removed.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller reports canceled downloads and removes partial files"`

#### Test case: UpdateInstaller requires installer metadata before preparing
Purpose: Reject malformed update feeds that omit required direct-installer fields.
Setup: Create update info once without `installer_url` and once without `installer_sha256`.
Procedure: Call `prepare()` for both cases.
Expected outcome: Both calls fail with messages indicating the missing field.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller requires installer metadata before preparing"`

#### Test case: UpdateInstaller builds launch requests for EXE and MSI installers
Purpose: Verify the installer launch plan uses direct execution for `.exe` files and `msiexec /i` for `.msi` packages.
Setup: Build launch requests for representative `.exe` and `.MSI` paths.
Procedure: Query the test access helper for both inputs.
Expected outcome: The `.exe` request launches the installer directly with no extra arguments, while the `.msi` request targets `msiexec.exe` with `/i <path>`.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller builds launch requests for EXE and MSI installers"`

#### Test case: UpdateInstaller auto-install support remains Windows-only
Purpose: Confirm the direct-installer flow is currently gated to Windows builds.
Setup: Create update info with installer metadata.
Procedure: Query the updater installer support state.
Expected outcome: Windows builds report support; other platforms do not.
Run: `./build-tests/ai_file_sorter_tests "UpdateInstaller auto-install support remains Windows-only"`

### `tests/unit/test_updater.cpp`

#### Test case: Updater optional dialog shows changelog items from the update feed
Purpose: Confirm optional updates display the per-stream changelog list in the dialog before the user makes a choice.
Setup: Construct an updater, attach multiple changelog items to the update info, and auto-click `Cancel`.
Procedure: Open the optional update dialog through updater test access and capture the dialog text.
Expected outcome: The dialog shows the usual prompt plus a bullet list headed by `What's new in version ...`.
Run: `./build-tests/ai_file_sorter_tests "Updater optional dialog shows changelog items from the update feed"`

#### Test case: Updater required dialog shows changelog items before forcing quit
Purpose: Ensure required updates show the same changelog context before the user is forced to update or quit.
Setup: Construct an updater with a fake quit handler, attach changelog items to the update info, and auto-click `Quit`.
Procedure: Open the required update dialog through updater test access and capture the informative text.
Expected outcome: The dialog includes the bullet list for the version and still triggers the quit handler when `Quit` is selected.
Run: `./build-tests/ai_file_sorter_tests "Updater required dialog shows changelog items before forcing quit"`

#### Test case: Updater error dialog offers manual update fallback without quitting when not requested
Purpose: Verify installer-preparation failures still let the user open the normal download page manually for optional updates.
Setup: Construct an updater with test handlers for opening the download URL and quitting the app, and schedule the error dialog to click `Update manually`.
Procedure: Invoke the updater error handler with a `download_url` and `quit_after_open=false`.
Expected outcome: The dialog includes `Update manually`, the download URL handler is called, and the quit handler is not called.
Run: `./build-tests/ai_file_sorter_tests "Updater error dialog offers manual update fallback without quitting when not requested"`

#### Test case: Updater error dialog can request quit after manual fallback
Purpose: Ensure required-update failures can still fall back to the manual download link and then close the app.
Setup: Construct an updater with test handlers and schedule the error dialog to click `Update manually`.
Procedure: Invoke the updater error handler with a `download_url` and `quit_after_open=true`.
Expected outcome: The manual download handler is called and the quit handler is triggered.
Run: `./build-tests/ai_file_sorter_tests "Updater error dialog can request quit after manual fallback"`

#### Test case: Updater error dialog omits manual fallback when no download URL is available
Purpose: Confirm the fallback button is only offered when a manual download link exists.
Setup: Construct an updater with test handlers and invoke the error dialog without a `download_url`.
Procedure: Attempt to click `Update manually`; the helper falls back to `OK` when the button is absent.
Expected outcome: No manual fallback button is present, the error handler returns `false`, and neither the download nor quit handler runs.
Run: `./build-tests/ai_file_sorter_tests "Updater error dialog omits manual fallback when no download URL is available"`

### `tests/unit/test_review_dialog_rename_gate.cpp` (non-Windows only)

#### Test case: Review dialog rename-only toggles disabled when renames are not allowed
Purpose: Verify the review dialog respects the "Offer to rename" gating for images and documents.
Setup: Build a dialog with sample image and document entries and auto-close it using a timer.
Procedure: Show results once with image/document renames disallowed, then again with renames allowed.
Expected outcome: The rename-only checkboxes are disabled in the first case and enabled in the second.
Run: `./build-tests/ai_file_sorter_tests "Review dialog rename-only toggles disabled when renames are not allowed"`

### `tests/unit/test_custom_llm.cpp`

#### Test case: Built-in local model visibility preserves retired choices
Purpose: Verify catalog visibility policies without removing compatible model identifiers or artifact lookup.
Setup: Use an isolated empty model directory and create test artifacts as needed.
Procedure: Check current models, installed or saved Mistral, downloaded-only legacy LLaMa, and non-built-in choices.
Expected outcome: Current models are always offered; Mistral requires a download or saved selection; LLaMa retains its existing downloaded-only rule; non-built-in choices are excluded.
Run: `./build-tests/ai_file_sorter_tests "Built-in local model visibility preserves retired choices"`

#### Test case: Custom LLM entries persist across Settings load/save
Purpose: Ensure custom LLM definitions persist correctly, including optional visual MMProj metadata and the selected model storage directory.
Setup: Insert a custom LLM entry with a model path and MMProj path, set it as active and selected for visual analysis, set a custom model storage directory, then save settings.
Procedure: Reload settings and retrieve the custom LLM by ID.
Expected outcome: The reloaded entry matches the original fields, the active ID is preserved, the `custom:<id>` visual selection round-trips, and the model storage directory is restored.
Run: `./build-tests/ai_file_sorter_tests "Custom LLM entries persist across Settings load/save"`

#### Test case: Settings maps legacy Local_3b choices to Gemma 4B
Purpose: Preserve compatibility for older configs that still store the previous built-in 3B identifier.
Setup: Write a minimal config file with `LLMChoice=Local_3b`.
Procedure: Load settings from that config.
Expected outcome: The loaded LLM choice is `Local_4b_Gemma`.
Run: `./build-tests/ai_file_sorter_tests "Settings maps legacy Local_3b choices to Gemma 4B"`

#### Test case: Built-in Gemma 7B choice persists across Settings load/save
Purpose: Ensure the new built-in Gemma 7B choice round-trips through settings persistence.
Setup: Set the LLM choice to `Local_7b_Gemma` and save settings in a clean config directory.
Procedure: Reload settings from disk.
Expected outcome: The reloaded LLM choice remains `Local_7b_Gemma`.
Run: `./build-tests/ai_file_sorter_tests "Built-in Gemma 7B choice persists across Settings load/save"`

#### Test case: Legacy local LLaMa resolves the previous Q4 artifact without marking Gemma 4B ready
Purpose: Preserve compatibility for users who still have the old built-in LLaMa Q4 artifact while preventing that artifact from being mistaken for the new Gemma 4B slot.
Setup: Write the historical `Llama-3.2-3B-Instruct-bf16-q4_k.gguf` file into the default local LLM cache on a clean HOME/config directory.
Procedure: Resolve the downloaded path for `Local_3b_legacy` and query local availability for both the legacy LLaMa and Gemma 4B built-in choices.
Expected outcome: The legacy choice resolves to the old Q4 file, reports available, and the Gemma 4B choice still reports unavailable.
Run: `./build-tests/ai_file_sorter_tests "Legacy local LLaMa resolves the previous Q4 artifact without marking Gemma 4B ready"`

#### Test case: Built-in Gemma 4B resolves the shared visual-model artifact path
Purpose: Ensure the built-in local Gemma choice can reuse the already-downloaded visual Gemma text-model artifact instead of requiring a second copy.
Setup: Configure matching Gemma 4B local/visual download URLs and place only the visual backend's preferred model artifact under the backend-specific storage directory.
Procedure: Resolve the downloaded path for `Local_4b_Gemma` and query built-in availability.
Expected outcome: The built-in Gemma choice resolves to the visual backend artifact path and reports available.
Run: `./build-tests/ai_file_sorter_tests "Built-in Gemma 4B resolves the shared visual-model artifact path"`

#### Test case: Built-in Gemma 4B prefers the shared visual-model artifact path for new downloads
Purpose: Ensure fresh Gemma 4B local-categorization downloads use the same backend-specific text-model artifact path as visual Gemma.
Setup: Configure matching Gemma 4B local/visual download URLs without creating either artifact.
Procedure: Query the preferred built-in Gemma path and downloaded-artifact resolver.
Expected outcome: The preferred path is the visual backend storage path, and no downloaded artifact is reported before the file exists.
Run: `./build-tests/ai_file_sorter_tests "Built-in Gemma 4B prefers the shared visual-model artifact path for new downloads"`

### `tests/unit/test_category_language_support.cpp`

#### Test case: Qwen category language support exposes the full language list
Purpose: Keep Qwen available for the same category languages as Gemma 3.
Run: `./build-tests/ai_file_sorter_tests "Qwen category language support exposes the full language list"`

#### Test case: Gemma 3 category language support exposes the full language list
Purpose: Ensure the built-in Gemma 3 4B local model keeps the full expanded category-language catalog available.
Setup: Query the category-language support helper for `Local_4b_Gemma`.
Procedure: Compare the returned list against the app-wide category-language list and spot-check the alphabetical first/last entries.
Expected outcome: The Gemma 3 helper returns the full category-language set, starting at `Afrikaans` and ending at `Zulu`.
Run: `./build-tests/ai_file_sorter_tests "Gemma 3 category language support exposes the full language list"`

#### Test case: Custom local models keep the full category language list
Purpose: Ensure user-supplied local models are not restricted more aggressively than the built-in Gemma 3 baseline.
Setup: Query the category-language support helper for `Custom`.
Procedure: Compare the returned list against the app-wide category-language list.
Expected outcome: The custom-local helper returns the full category-language set.
Run: `./build-tests/ai_file_sorter_tests "Custom local models keep the full category language list"`

#### Test case: Mistral 7B category language support stays limited to the supported subset
Purpose: Keep the built-in Mistral 7B local model limited to the conservative translation-language subset discussed for the app.
Setup: Query the category-language support helper for `Local_7b`.
Procedure: Verify supported and unsupported languages individually and confirm the expected list length.
Expected outcome: English, Dutch, French, German, Italian, Swedish, Norwegian, Danish, and Spanish are supported; the rest of the app's category-language options are not.
Run: `./build-tests/ai_file_sorter_tests "Mistral 7B category language support stays limited to the supported subset"`

#### Test case: English-only built-in local models expose only English
Purpose: Ensure the legacy 3B local model and built-in Gemma 1.1 7B local model do not advertise unsupported non-English category-language translation.
Setup: Query the category-language support helper for `Local_3b_legacy` and `Local_7b_Gemma`.
Procedure: Inspect the returned lists.
Expected outcome: Both helpers return a one-entry list containing only English.
Run: `./build-tests/ai_file_sorter_tests "English-only built-in local models expose only English"`

### `tests/unit/test_database_manager_rename_only.cpp`

#### Storage cache path identity regressions
Run: `./build-tests/ai_file_sorter_tests "[storage-cache]"`

- `DatabaseManager keeps the original cache row when a rename insert fails`: a SQLite trigger rejects the replacement row and the original pending suggestion survives rollback.
- `DatabaseManager reuses cached Unicode paths for native filesystems`: flat and recursive reads, direct lookups, style checks, and deletion recognize equivalent macOS paths while retaining stored spellings. Recursive matching respects directory boundaries and literal `%`/`_` characters.
- `DatabaseManager upserts equivalent native filenames without duplicate cache rows`: updating an equivalent macOS path keeps one row, writes the supplied spelling, and preserves the recorded rename state. Other platforms keep literal identities distinct.
- `DatabaseManager follows provider comparison rules without rewriting legacy names`: external providers retain distinct Unicode names; switching comparison rules merges legacy duplicates only in returned results, preferring the newest labels while preserving rename state.
- `DatabaseManager cleans empty legacy duplicates without removing valid Unicode entries`: pruning an empty legacy spelling leaves its valid equivalent entry intact.
- `DatabaseManager matches and updates Unicode folder routing identities`: equivalent source and destination paths reuse a routing decision; upserts remove duplicate spellings while preserving decisions for other tree fingerprints, and deleting the source removes its routes.
- `DatabaseManager rolls back Unicode upserts if duplicate cleanup fails`: a database trigger forces cleanup to fail; the original row and labels remain unchanged.
- `DatabaseManager avoids per-row comparison work for indexed cache operations`: seeds 10,000 categorization, routing, and content-evidence rows, then checks that repeated lookups and updates use a bounded number of provider comparisons. This checks scaling without a wall-clock threshold.
- `DatabaseManager rolls back cache clearing when a dependent deletion fails`: forces routing, evidence, and taxonomy deletion errors during single-file, flat/recursive directory, and global clearing. Every failed clear preserves all original rows and reports failure; retrying after removing the fault succeeds.
- `DatabaseManager sees cache writes from other database connections`: warms the path lookup and verifies that external inserts, path updates, and deletes are visible on subsequent cache operations.
- `DatabaseManager reuses lookups without retaining bindings or read locks`: alternates filenames, directories, and file types across repeated lookups, verifies a separate connection can commit updates, and checks that cached statements recover after schema changes.
- `DatabaseManager rolls back empty-row pruning if a later deletion fails`: forces the second deletion in a pruning operation to fail and verifies that the first deletion is rolled back too.

#### Test case: DatabaseManager keeps rename-only entries with empty labels
Purpose: Ensure rename-only entries are not removed when categories are empty.
Setup: Insert one rename-only entry with a suggested name and one empty entry with no rename suggestion.
Procedure: Call `remove_empty_categorizations()` and then fetch categorized files.
Expected outcome: Only the truly empty entry is removed; the rename-only entry remains with empty category labels and the suggestion intact.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager keeps rename-only entries with empty labels"`

#### Test case: DatabaseManager keeps suggestion-only entries with empty labels
Purpose: Ensure entries that only contain a suggested filename are retained for later review.
Setup: Insert a suggestion-only entry with empty category labels and another truly empty entry.
Procedure: Call `remove_empty_categorizations()` and then fetch categorized files.
Expected outcome: The suggestion-only row remains, while the truly empty row is removed.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager keeps suggestion-only entries with empty labels"`

#### Test case: DatabaseManager sanitizes invalid UTF-8 in cached labels
Purpose: Ensure malformed UTF-8 in cached category labels or suggestions does not propagate into the review dialog pipeline.
Setup: Insert a cached entry whose category, subcategory, and suggested filename contain invalid UTF-8 bytes.
Procedure: Fetch categorized files from the database.
Expected outcome: The loaded category, subcategory, and suggested name are returned with invalid UTF-8 bytes removed.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager sanitizes invalid UTF-8 in cached labels"`

#### Test case: DatabaseManager normalizes subcategory stopword suffixes for taxonomy matching
Purpose: Verify taxonomy resolution normalizes stopword suffixes like "files".
Setup: Resolve categories with and without the "files" suffix (e.g., "Graphics" vs "Graphics files").
Procedure: Compare the resolved taxonomy IDs and labels.
Expected outcome: Both resolutions share the same taxonomy ID and normalized labels, while unrelated subcategories (e.g., "Photos") remain unchanged.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager normalizes subcategory stopword suffixes for taxonomy matching"`

#### Test case: DatabaseManager preserves the Backups family under archive-like labels
Purpose: Ensure archive-like labels resolve to a stable backups semantic family instead of being flattened into generic archives.
Setup: Resolve `Archives` and `backup files` with the same subcategory.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: Both labels map to the same taxonomy entry with canonical category `Backups`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager preserves the Backups family under archive-like labels"`

#### Test case: DatabaseManager normalizes image category synonyms and image media aliases
Purpose: Ensure image-related category variants collapse while non-image media remains distinct.
Setup: Resolve `Images`, `Graphics`, `Media + Photos`, and `Media + Audio`.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: `Images/Graphics/Media+Photos` share taxonomy and canonicalize to `Images`; `Media+Audio` remains `Media`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager normalizes image category synonyms and image media aliases"`

#### Test case: DatabaseManager canonicalizes legacy Music categories into Audio
Purpose: Ensure the legacy `Music` main category resolves to the newer `Audio` bucket without changing the leaf subcategory.
Setup: Resolve both `Audio + Podcast` and `Music + Podcast`.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: Both labels resolve to the same taxonomy entry and canonicalize to `Audio / Podcast`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager canonicalizes legacy Music categories into Audio"`

#### Test case: DatabaseManager canonicalizes Installer Builders subcategories into Installer Tools
Purpose: Ensure the ambiguous legacy installer-builder label resolves to the clearer `Installer Tools` subcategory.
Setup: Resolve both `Software + Installer Tools` and `Software + Installer Builders`.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: Both labels resolve to the same taxonomy entry and canonicalize to `Software / Installer Tools`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager canonicalizes Installer Builders subcategories into Installer Tools"`

#### Test case: DatabaseManager normalizes document category synonyms for taxonomy matching
Purpose: Ensure document-like category variants collapse to `Documents`.
Setup: Resolve `Documents`, `Texts`, `Papers`, and `Spreadsheets` with the same subcategory.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: All variants map to the same taxonomy entry with canonical category `Documents`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager normalizes document category synonyms for taxonomy matching"`

#### Test case: DatabaseManager normalizes generic Documents labels into preserved document families when the subcategory is explicit
Purpose: Keep specialized document-family labels consistent even when the model returns generic `Documents` as the category.
Setup: Resolve generic `Documents` labels with explicit subcategories such as manuals, spreadsheets, and presentations.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: The resolved category preserves the intended semantic family, such as `Manuals`, `Spreadsheets`, or `Presentations`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager normalizes generic Documents labels into preserved document families when the subcategory is explicit"`

#### Test case: DatabaseManager keeps specialized document-family categories and normalizes generic subcategories
Purpose: Preserve specialized document categories while cleaning generic or redundant subcategory labels.
Setup: Resolve specialized categories such as `Manuals` and `Spreadsheets` with generic subcategory text.
Procedure: Compare resolved taxonomy labels.
Expected outcome: Specialized categories remain specialized, and generic subcategory values are normalized to useful labels.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager keeps specialized document-family categories and normalizes generic subcategories"`

#### Test case: DatabaseManager structurally canonicalizes broad main labels without reclassifying software semantics
Purpose: Canonicalize broad family labels like `Installer` and `Operating System` without semantically reclassifying `Software / Installers` into a different main category.
Setup: Resolve broad family labels and a mixed `Software / Installers` pair.
Procedure: Compare taxonomy IDs and canonical labels.
Expected outcome: Broad family labels normalize to `Installers` or `Operating Systems` with `General` when repeated, while `Software / Installers` stays `Software / Installers`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager structurally canonicalizes broad main labels without reclassifying software semantics"`

#### Test case: DatabaseManager keeps non-family software semantics under Software
Purpose: Ensure software labels that are not installer/update semantics remain generic software.
Setup: Resolve non-installer software categories and subcategories.
Procedure: Compare resolved taxonomy labels.
Expected outcome: Non-family software semantics remain under canonical category `Software`.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager keeps non-family software semantics under Software"`

#### Test case: DatabaseManager can clear cached categorizations together with taxonomy state
Purpose: Ensure the categorization reset path can remove both cached file rows and taxonomy pollution.
Setup: Create a taxonomy entry, store a cached file categorization, and keep the temporary database path.
Procedure: Call `clear_all_categorizations(true)` and inspect the SQLite tables directly.
Expected outcome: `file_categorization`, `category_taxonomy`, `category_alias`, and `category_translation` are all empty afterward.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager can clear cached categorizations together with taxonomy state"`

#### Test case: DatabaseManager strips inline subcategory artifacts from stored translations
Purpose: Ensure malformed translated category labels cannot persist inline `subcategory` artifacts into the review dialog.
Setup: Resolve an English taxonomy entry and upsert a French translation whose category contains `, subcategory ...`.
Procedure: Read the translation back directly and through localized category lookup.
Expected outcome: The stored/displayed translated category is clean and the translated subcategory remains specific.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager strips inline subcategory artifacts from stored translations"`

#### Test case: DatabaseManager migrates legacy audio and installer-builder taxonomy labels on reopen
Purpose: Ensure old cached DB rows using `Music` or `Installer Builders` are upgraded automatically when the app reopens.
Setup: Seed a temporary SQLite cache with legacy taxonomy rows and cached file rows that still use those labels.
Procedure: Reopen `DatabaseManager`, fetch the cached files, and inspect the resulting taxonomy table.
Expected outcome: Cached files reload as `Audio / Podcast` and `Software / Installer Tools`, and no legacy `music` or `installer builders` taxonomy rows remain.
Run: `./build-tests/ai_file_sorter_tests "DatabaseManager migrates legacy audio and installer-builder taxonomy labels on reopen"`

### `tests/unit/test_file_scanner.cpp`

#### Test case: hidden files require explicit flag
Purpose: Ensure hidden files are filtered unless explicitly requested.
Setup: Create a hidden file in a temporary directory.
Procedure: Scan with only `Files`, then with `Files | HiddenFiles`.
Expected outcome: The hidden file is absent in the first scan and present in the second.
Run: `./build-tests/ai_file_sorter_tests "hidden files require explicit flag"`

#### Test case: junk files are skipped regardless of flags
Purpose: Confirm that known junk files are always excluded.
Setup: Create a `.DS_Store` file.
Procedure: Scan with `Files | HiddenFiles`.
Expected outcome: The junk file does not appear in the results.
Run: `./build-tests/ai_file_sorter_tests "junk files are skipped regardless of flags"`

#### Test case: application bundles are treated as files
Purpose: Ensure application bundles are treated as files rather than directories.
Setup: Create a `Sample.app` directory with a `Contents` subdirectory.
Procedure: Scan once for files and once for directories.
Expected outcome: The bundle appears only in the file scan and not in the directory scan.
Run: `./build-tests/ai_file_sorter_tests "application bundles are treated as files"`

#### Test case: recursive scans include nested files
Purpose: Ensure recursive scans still return files from nested subdirectories.
Setup: Create one file in the root and one file in a nested subdirectory.
Procedure: Scan with `Files | Recursive`.
Expected outcome: Both files appear in the results.
Run: `./build-tests/ai_file_sorter_tests "recursive scans include nested files"`

#### Test case: recursive scans skip protected project directories
Purpose: Ensure recursive scans do not traverse project roots whose layout can be broken by moving files independently.
Setup: Create a normal root file and a nested Unity project containing `Assets` and `ProjectSettings/ProjectVersion.txt`.
Procedure: Scan the parent directory with `Files | Recursive`.
Expected outcome: Only the normal root file is returned; files inside the Unity project are skipped.
Run: `./build-tests/ai_file_sorter_tests "recursive scans skip protected project directories"`

#### Test case: protected selected roots produce no scan entries
Purpose: Protect users who select a project root directly rather than selecting its parent directory.
Setup: Create a Godot project root with `project.godot` and a nested scene file.
Procedure: Scan the project root with `Files | Recursive`.
Expected outcome: No entries are returned because the selected root itself is protected.
Run: `./build-tests/ai_file_sorter_tests "protected selected roots produce no scan entries"`

#### Test case: project protection can be disabled for raw scanner traversal
Purpose: Keep the scanner behavior configurable for tests or specialized providers that need raw filesystem traversal.
Setup: Create a Rust project with `Cargo.toml` and `src/main.rs`, then disable `protect_project_directories` in `FileScannerBehavior`.
Procedure: Scan with `Files | Recursive`.
Expected outcome: Both project files are returned because protection was explicitly disabled.
Run: `./build-tests/ai_file_sorter_tests "project protection can be disabled for raw scanner traversal"`

#### Test case: recursive scans skip unreadable directories and continue
Purpose: Ensure one inaccessible subdirectory does not abort an otherwise valid recursive scan.
Setup: Create a readable subtree and a second subtree whose directory permissions are removed (non-Windows only).
Procedure: Scan with `Files | Recursive`.
Expected outcome: The readable file is returned, the scan does not throw, and the unreadable subtree is skipped.
Run: `./build-tests/ai_file_sorter_tests "recursive scans skip unreadable directories and continue"`

#### macOS dataless source scans

Run `./build-tests/ai_file_sorter_tests "[mac-dataless]~[.live]"` on macOS. The
default, compatibility, and native OneDrive and Dropbox providers must restore
the caller's materialization policy after flat or recursive scans, including
when enumeration fails or the caller already disabled downloads.

To exercise real placeholders, create a dedicated File Provider test folder
containing a downloaded `local.txt`, a dataless `online-only.txt`, and a dataless
`Online Folder`. Use Finder to evict the latter two and verify the `dataless`
flag with `ls -lO` on the test folder. Set `AI_FILE_SORTER_DATALESS_SCAN_FIXTURE`
to the test folder's path and run
`./build-tests/ai_file_sorter_tests "[mac-dataless][.live]"`. All four providers
must return only `local.txt`, yield no entries when the online-only folder is
selected directly, and leave the dataless flags set.

### `tests/unit/test_folder_tree_catalog.cpp`

#### Test case: FolderTreeCatalog scans relative destination folders
Purpose: Verify existing-folder sorting can enumerate safe relative destination folders under a selected root.
Setup: Create a temporary Johnny.Decimal-like folder tree.
Procedure: Scan the root and look up top-level and nested destination paths.
Expected outcome: Existing folders are returned with normalized forward-slash relative paths.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog scans relative destination folders"`

#### Test case: FolderTreeCatalog reads complete direct sibling inventories safely

Purpose: Keep number allocation independent of the prompt catalog's entry limit.
Setup: Create more than 500 direct child folders, a nested descendant, a hidden child, and invalid or unavailable parent paths.
Assertions: The inventory includes every routable direct child with its root-relative depth, excludes descendants and hidden folders, returns an empty catalog for an uncreated parent, and rejects unsafe or unreadable parents. Symlink escapes are checked when the host permits symlink creation.

Run: `./build-tests/ai_file_sorter_tests "[folder-allocation]"`

#### Test case: FolderStructurePattern inventories siblings of newly allocated parents

Purpose: Read the correct sibling inventory after an occupied area number changes a proposed parent's number.
Setup: A large numbered archive contains an occupied `30-39` area; a proposal requests a new area and category.
Assertions: Allocation uses `40-49 Research/41 Books`, inventories the newly allocated parent, creates no directories, and rejects an unavailable inventory.

Run: `./build-tests/ai_file_sorter_tests "[folder-allocation]"`

#### Test case: FolderTreeCatalog validates safe relative folder paths
Purpose: Ensure existing-folder targets cannot escape the selected root or contain unsafe path syntax.
Setup: Prepare valid and invalid relative folder path strings.
Procedure: Validate each path.
Expected outcome: Backslash separators normalize to `/`, while parent traversal, absolute drive paths, forbidden characters, and Windows reserved device names are rejected.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog validates safe relative folder paths"`

#### Test case: FolderTreeCatalog parses existing-only model responses
Purpose: Verify model responses are mapped back to existing folder names in strict mode.
Setup: Build a small in-memory folder catalog.
Procedure: Parse a JSON response with different casing and another response requesting a missing folder.
Expected outcome: The existing folder resolves to its catalog spelling, while the missing folder is rejected when new folders are disabled.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog parses existing-only model responses"`

#### Test case: FolderTreeCatalog accepts new folders only when enabled
Purpose: Ensure suggested folders are accepted only under the explicit new-folder mode.
Setup: Build a catalog that lacks the model-selected nested destination.
Procedure: Parse a plain-text target response with new-folder suggestions enabled.
Expected outcome: The relative path is accepted, marked as non-existing, and flagged as a suggested new folder.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog accepts new folders only when enabled"`

#### Test case: FolderTreeCatalog prompt guides new folders over weak fallbacks
Purpose: Ensure suggested-folder mode tells the model to propose a new semantic folder instead of forcing weak generic destinations.
Setup: Build a catalog with images, archives, and catch-all folders but no document folder.
Procedure: Build folder-tree prompt context for a PDF invoice with new-folder suggestions enabled.
Expected outcome: The prompt requests JSON with a literal relative path and creation flag, preserves new-folder permissions, and explicitly discourages weak fallback folders.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog prompt guides new folders over weak fallbacks"`

#### Test case: FolderTreeCatalog scores prefixed folders by human labels
Purpose: Ensure leading folder codes do not prevent semantic matching.
Setup: Provide Johnny.Decimal-like and custom-code folder paths.
Procedure: Score each path against semantic category/subcategory labels.
Expected outcome: Matching uses the human folder labels after prefixes, so coded paths still receive useful semantic scores.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog scores prefixed folders by human labels"`

#### Test case: FolderStructurePattern suggests missing child inside numbered parent
Purpose: Verify deterministic recognition can create coherent child suggestions inside a numbered range.
Setup: Build a catalog with a `20-29 Work` parent and numbered child folders with a gap.
Procedure: Ask for a `Work / Proposals` new-folder suggestion.
Expected outcome: The suggestion uses the matching parent and the first available child number in the range.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePattern suggests missing child inside numbered parent"`

#### Test case: FolderStructurePattern preserves range width when allocating the first child
Purpose: Preserve numeric padding from an empty parent range when no numbered siblings establish the child width.
Setup: Build catalogs with empty `00-09 System`, `000-009 System`, and `0-9 System` ranges.
Procedure: Suggest a `System / Notes` folder and allocate an explicit `System/Notes` child proposal.
Expected outcome: Both paths preserve the parent range's width, producing `01 Notes`, `001 Notes`, or `1 Notes` respectively.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePattern preserves range width when allocating the first child"`

#### Test case: FolderStructurePattern suggests new Johnny Decimal-like area
Purpose: Verify deterministic recognition can continue a Johnny.Decimal-like top-level range scheme.
Setup: Build a catalog with multiple numbered top-level ranges and child numeric folders.
Procedure: Ask for a `Finance / Invoices` new-folder suggestion.
Expected outcome: The suggestion creates the next top-level range and the first child number inside that range.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePattern suggests new Johnny Decimal-like area"`

#### Test case: JohnnyDecimalFolderSuggester previews the next child number
Purpose: Verify the manual Johnny.Decimal folder creator previews a safe next child number under an existing area.
Setup: Create a temporary Johnny.Decimal-like tree with a numbered gap under `20-29 Work`.
Procedure: Preview a `Work / Proposals` folder.
Expected outcome: The preview returns `20-29 Work/22 Proposals` and resolves the absolute target path without creating it.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester previews the next child number"`

#### Test case: JohnnyDecimalFolderSuggester preserves two-digit IDs in an empty System area
Purpose: Ensure the first category created inside an empty System area has a valid two-digit Johnny.Decimal ID.
Setup: Create an empty `00-09 System` area alongside populated `10-19 Admin` and `20-29 Work` areas.
Procedure: Preview and create `System / Notes`, validate the archive, then preview `System / Templates`.
Expected outcome: The first folder is `00-09 System/01 Notes`, validation reports no errors, and the next preview is `00-09 System/02 Templates`.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester preserves two-digit IDs in an empty System area"`

#### Test case: JohnnyDecimalFolderSuggester preserves occupied IDs in large archives
Purpose: Prevent the routing catalog's entry budget from hiding category IDs during manual folder allocation.
Setup: Create a Johnny.Decimal-like archive with `22 Existing` and more than 500 folders, covering both a large item subtree and many direct area children.
Procedure: Preview and create a `Work / Proposals` folder.
Expected outcome: Both operations select `23 Proposals`, preserve `22 Existing`, and never create a second category numbered `22`.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester preserves occupied IDs in large archives"`

#### Test case: JohnnyDecimalFolderSuggester creates a new area and first child folder
Purpose: Ensure the manual Johnny.Decimal folder creator can extend the top-level area range.
Setup: Create a temporary archive with `10-19`, `20-29`, and `30-39` areas.
Procedure: Create a `Finance / Invoices` folder.
Expected outcome: The operation creates `40-49 Finance/41 Invoices` and records both newly created directories.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester creates a new area and first child folder"`

#### Test case: JohnnyDecimalFolderSuggester rejects duplicate sibling labels
Purpose: Prevent the manual creator from assigning a fresh number to a label that already exists in the target area.
Setup: Create a temporary archive where `20-29 Work/22 Proposals` already exists, with and without an item subtree containing more than 500 folders.
Procedure: Preview another `Work / Proposals` folder.
Expected outcome: The preview is rejected with a message that names the existing duplicate path.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester rejects duplicate sibling labels"`

#### Test case: JohnnyDecimalFolderSuggester rejects occupied next-number file paths
Purpose: Ensure collision checking catches files that occupy the next numbered path.
Setup: Create a temporary archive where the next `Work / Proposals` path exists as a file rather than a directory.
Procedure: Preview a `Work / Proposals` folder.
Expected outcome: The preview is rejected before any directory creation.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester rejects occupied next-number file paths"`

#### Test case: JohnnyDecimalFolderSuggester requires a Johnny Decimal-like archive
Purpose: Keep the manual creator scoped to existing Johnny.Decimal-like archives.
Setup: Create a plain folder tree without numeric ranges.
Procedure: Preview a `Work / Proposals` folder.
Expected outcome: The preview is rejected because the destination does not look Johnny.Decimal-like.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalFolderSuggester requires a Johnny Decimal-like archive"`

#### Test case: JohnnyDecimalValidator accepts a clean Johnny Decimal archive
Purpose: Ensure the read-only validation report accepts a well-formed Johnny.Decimal area/category tree.
Setup: Create temporary `00-09`, `10-19`, and `20-29` areas with direct numbered category folders.
Procedure: Validate the archive root and format the report.
Expected outcome: The report is scanned, marks the tree as Johnny.Decimal-like, counts the areas/categories, and has no issues.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidator accepts a clean Johnny Decimal archive"`

#### Test case: JohnnyDecimalValidator reports duplicate malformed and outside-range folders
Purpose: Verify the validation report detects the main Johnny.Decimal structure mistakes.
Setup: Create duplicate area/category numbers, malformed area/category IDs, an outside-range category, and a root-level category-like folder.
Procedure: Validate the archive root and collect finding codes.
Expected outcome: The report contains stable codes for duplicate ranges, duplicate category numbers, malformed IDs, outside-range folders, missing category IDs, and category-like root folders.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidator reports duplicate malformed and outside-range folders"`

#### Test case: JohnnyDecimalValidator reports missing area structure
Purpose: Ensure plain folder trees are reported as missing Johnny.Decimal area structure.
Setup: Create a non-numbered folder tree such as `Work/Clients`.
Procedure: Validate the archive root.
Expected outcome: The report contains an error with code `missing_area_structure`.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidator reports missing area structure"`

#### Test case: JohnnyDecimalArchiveIndex maps areas categories and items
Purpose: Verify the read-only archive index builds a readable Johnny.Decimal map.
Setup: Create a temporary archive with valid areas, categories, nested item folders, an unnumbered area child, and a loose root folder.
Procedure: Build the archive index and format it as plain text.
Expected outcome: The index counts areas/categories/items and the formatted map includes recognized folders plus separate "other" sections.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalArchiveIndex maps areas categories and items"`

#### Test case: FolderStructurePattern nests under matching custom code folders
Purpose: Verify deterministic recognition can match custom prefix folders by their human labels.
Setup: Build a catalog with alphabetic-code folders such as `AC Documents` and `DG Office Apps`.
Procedure: Ask for document and program new-folder suggestions.
Expected outcome: Suggestions preserve the existing coded parent folder names and add semantic child folders beneath them.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePattern nests under matching custom code folders"`

#### Test case: FolderTreeCatalog prompt includes detected structure conventions
Purpose: Ensure LLM folder-routing prompts receive compact guidance about inferred tree conventions.
Setup: Build a Johnny.Decimal-like catalog and provide semantic labels.
Procedure: Build folder-tree prompt context with new-folder suggestions enabled.
Expected outcome: The prompt describes the detected convention and includes a convention-aware deterministic candidate for comparison.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog prompt includes detected structure conventions"`

#### Test case: FolderTreeCatalog derives compatibility labels from target path
Purpose: Preserve category/subcategory compatibility for cache, history, and status fields while using explicit target folders.
Setup: Provide a nested Johnny.Decimal-like target path.
Procedure: Derive display labels from the relative folder path.
Expected outcome: The top-level folder becomes the compatibility category and the deepest folder becomes the compatibility subcategory.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeCatalog derives compatibility labels from target path"`

#### Test case: FolderTreeRoutingExplanation describes Johnny Decimal destinations
Purpose: Verify folder-tree routing can explain why a Johnny.Decimal-like destination was selected.
Setup: Prepare a semantic category, a Johnny.Decimal-like target, and the closest existing folder match.
Procedure: Build the routing explanation text.
Expected outcome: The explanation includes the AI category, semantic target, Johnny.Decimal pattern, readable target, closest existing folder, and new-folder decision.
Run: `./build-tests/ai_file_sorter_tests "FolderTreeRoutingExplanation describes Johnny Decimal destinations"`

### Destination depth validation

- `FolderTreeCatalog validates destination depth relative to the selected root`:
  Eight directory levels pass, files add no directory level, the first ninth-level
  folder fails with its path, and selecting a more specific root resets depth zero.
- `FolderTreeCatalog depth validation ignores the routing entry budget`:
  A deep branch is detected in a destination with more than 500 shallow folders.
- `FolderTreeCatalog depth validation respects excluded folders and cancellation`:
  Hidden subtrees are excluded, missing roots fail, and cancellation interrupts
  both pending and in-progress checks.
- `AnalysisCoordinator revalidates destination depth before routing`:
  A destination made too deep after an earlier successful check fails before
  constructing an LLM client or producing review entries.
- `MainApp validates destination depth asynchronously and discards stale checks`:
  Analyze is disabled while validation runs, unsupported paths show an error,
  rapid edits publish only the current destination's result, and category-based
  sorting remains available.
- `HeadlessAnalysisCommand enforces destination depth only for existing-folder categorization`:
  Unsupported destinations produce a failed JSON status and release the runtime
  lock; generated-category and rename-only requests remain available.

Run these checks with `ai_file_sorter_tests "[destination-depth]"` after rebuilding.

`Folder proposals cannot exceed the supported destination depth` additionally
checks that proposal parsing and deterministic path allocation accept depth eight
and reject depth nine before reserving or creating a proposed destination.

### `tests/unit/test_johnny_decimal_tools.cpp`

#### Test case: JohnnyDecimalItemAnalysis parses standard IDs without truncating malformed numbers
Purpose: Validate standard AC.ID syntax without numeric overflow or truncated identifiers.
Setup: Use boundary IDs, malformed widths and separators, missing titles, and very long numeric strings.
Procedure: Parse each folder name.
Expected outcome: Valid IDs retain their full identifier/title; invalid and missing IDs are distinguished.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalItemAnalysis parses standard IDs without truncating malformed numbers"`

#### Test case: JohnnyDecimalValidator checks direct item IDs only when requested
Purpose: Keep basic structure validation stable while adding plugin-enabled item validation.
Setup: Build an archive with duplicate, malformed, missing, and wrong-category item IDs plus ordinary nested folders.
Procedure: Validate with the default scope and with item checks enabled.
Expected outcome: Basic results are unchanged; enhanced checks report every conflicting item without treating nested content folders as new IDs.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidator checks direct item IDs only when requested"`

#### Test case: JohnnyDecimalValidator accepts item boundary IDs and preserves scan warnings
Purpose: Accept standard .00/.99 identifiers and retain errors for incomplete or unavailable scans.
Setup: Build valid boundary items and use a small scan limit and an absent root.
Procedure: Run enhanced validation for each case.
Expected outcome: Valid boundary IDs pass; scan-limit and missing-root states remain explicit.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidator accepts item boundary IDs and preserves scan warnings"`

#### Test case: JohnnyDecimalValidationHighlighter styles severities and preserves report text
Purpose: Make validation reports readable without changing their selectable plain text.
Setup: Render error, warning, and info findings, including paths with markup characters.
Procedure: Inspect severity and field formatting, change the editor from a light to a dark palette, then clear it.
Expected outcome: Error labels are red, warning labels are yellow on a contrasting background, headings and field labels are bold, palette changes update colors, and report text is unchanged.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalValidationHighlighter styles severities and preserves report text"`

#### Test case: JohnnyDecimalArchiveIndex exports complete escaped local folder links
Purpose: Produce usable Markdown for paths containing punctuation and Unicode.
Setup: Create recognized items, nested content, and unrecognized folders.
Procedure: Export the index and inspect escaped labels and encoded local URLs.
Expected outcome: Every displayed subtree is represented and incomplete scans carry a warning.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalArchiveIndex exports complete escaped local folder links"`

#### Test case: JohnnyDecimalIndexExport saves complete Markdown and reports filesystem errors
Purpose: Verify complete UTF-8 exports and actionable file errors.
Setup: Use a temporary archive and an output directory.
Procedure: Save an index, compare its content, and attempt a save under a nonexistent parent.
Expected outcome: The full snapshot is committed and write failures return an error.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalIndexExport saves complete Markdown and reports filesystem errors"`

#### Test case: JohnnyDecimalIndexWidget filters conflicts and opens only existing archive folders
Purpose: Verify ID/name search, conflict markers, and folder-opening action states.
Setup: Populate the widget from an archive with duplicate and misplaced IDs using an injected folder-opening service.
Procedure: Filter by ID and name, open an item, remove it, and clear the snapshot.
Expected outcome: Matches preserve ancestors, conflicts remain visible, removed folders do not open, and empty snapshots disable actions.
Run: `./build-tests/ai_file_sorter_tests "JohnnyDecimalIndexWidget filters conflicts and opens only existing archive folders"`

#### Test case: FolderStructureInitializerDialog enhances tools only for Johnny Decimal profiles
Purpose: Expose enhanced indexing and item checks only for enabled Johnny.Decimal profiles.
Setup: Construct dialogs with no profiles, a Johnny.Decimal profile, and an unrelated profile.
Procedure: Inspect index controls and validation reports, then clear the destination.
Expected outcome: Only the Johnny.Decimal profile enables the enhanced view; clearing the destination removes stale results.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureInitializerDialog enhances tools only for Johnny Decimal profiles"`

### `tests/unit/test_folder_structure_plugins.cpp`

#### Test case: FolderStructurePluginCatalog parses Johnny Decimal catalog entries
Purpose: Ensure the app can parse the static website catalog shape used for folder-structure plugins.
Setup: Build an in-memory catalog JSON document with the Johnny.Decimal support entry and no staged package URL.
Procedure: Parse the catalog entries.
Expected outcome: The Johnny.Decimal entry is returned with license/product/purchase metadata and no remote package.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginCatalog parses Johnny Decimal catalog entries"`

#### Test case: FolderStructurePluginCatalogFetcher downloads catalog entries and packages
Purpose: Verify the app-side catalog fetcher downloads catalog JSON and SHA-256 verifies package archives.
Setup: Provide mock catalog and package URLs through an injected download function.
Procedure: Fetch the catalog, then fetch the listed package archive.
Expected outcome: The catalog entry is parsed, the package is cached under its plugin/version path, and its payload matches the expected SHA-256.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginCatalogFetcher downloads catalog entries and packages"`

#### Test case: FolderStructurePluginManager refreshes remote catalog entries
Purpose: Ensure the folder-structure plugin manager can retrieve and cache remote catalog metadata.
Setup: Point the manager at a mock catalog URL containing the Johnny.Decimal support entry.
Procedure: Refresh the remote catalog, inspect the available plugin, then create a new manager over the same config directory.
Expected outcome: The refreshed entry is available with product and purchase metadata, and a reloaded manager reads it from the cached catalog.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager refreshes remote catalog entries"`

#### Test case: FolderStructurePluginManager installs catalog plugins on demand
Purpose: Verify a catalog-listed signed folder-structure plugin can be downloaded, verified, and installed.
Setup: Build a signed Johnny.Decimal archive, publish it through a mock catalog entry with matching SHA-256, and inject a mock downloader.
Procedure: Refresh the catalog and install the Johnny.Decimal plugin by id.
Expected outcome: The package downloads from the catalog URL, signature/id/version checks pass, and the plugin profile becomes installed.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager installs catalog plugins on demand"`

#### Test case: PluginEntitlementService verifies signed device receipts
Purpose: Ensure a server-style signed receipt can unlock a licensed plugin product for the current device.
Setup: Create a temporary entitlement receipt signed by the trusted Ed25519 test key and bound to the test device id.
Procedure: Store the receipt and query matching and non-matching product entitlements.
Expected outcome: The matching Johnny.Decimal product is entitled, while unrelated products remain locked.
Run: `./build-tests/ai_file_sorter_tests "PluginEntitlementService verifies signed device receipts"`

#### Test case: PluginEntitlementService rejects invalid receipts
Purpose: Preserve signature, signer trust, active-entitlement, and device checks without periodic renewal.
Setup: Build receipts with an altered payload, an untrusted signer id, revoked/refunded/expired entitlement status, and a mismatched device id.
Procedure: Attempt to store each invalid receipt and query the Johnny.Decimal entitlement state.
Expected outcome: Every invalid receipt is rejected and no local entitlement is granted.
Run: `./build-tests/ai_file_sorter_tests "PluginEntitlementService rejects invalid receipts"`

#### Test case: PluginEntitlementService keeps cached activations after the legacy offline window
Purpose: Ensure upgrading the app restores existing activations without reentering a key or contacting the activation service.
Setup: Write a signed, device-bound legacy receipt with an elapsed offline window directly into an isolated receipt directory.
Procedure: Reopen the entitlement service and query matching and non-matching product/plugin IDs.
Expected outcome: The matching activation remains usable; unrelated products and plugins stay locked, and the receipt bytes are unchanged.
Run: `./build-tests/ai_file_sorter_tests "PluginEntitlementService keeps cached activations after the legacy offline window"`

#### Test case: PluginEntitlementService stores activations without a renewal deadline
Purpose: Ensure a signed activation can be stored and reopened without a recurring expiry requirement.
Setup: Sign device-bound active receipts whose legacy offline window has elapsed, is absent, or is null.
Procedure: Store each receipt, reopen the service, and query the licensed product.
Expected outcome: All three receipts grant the matching entitlement without a new activation.
Run: `./build-tests/ai_file_sorter_tests "PluginEntitlementService stores activations without a renewal deadline"`

#### Test case: FolderStructurePluginManager installs signed declarative plugins
Purpose: Verify signed `.aifsplugin` packages can contribute folder-structure templates and recognition guidance.
Setup: Build a temporary signed Johnny.Decimal profile archive with a trusted Ed25519 test key, testing both forward-slash paths and Windows backslash paths with explicit directory entries.
Procedure: Install the archive, load verified profiles, create plugin-provided folders, and infer conventions from a matching tree.
Expected outcome: The package installs, the signer id is recorded, the profile appears in template descriptors, and matched plugin guidance is added to routing prompts.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager installs signed declarative plugins"`

#### Test case: FolderStructurePluginManager persists disabled plugin profiles
Purpose: Ensure disabled folder-structure plugins remain installed but stop contributing templates and routing guidance.
Setup: Build and install a temporary signed Johnny.Decimal profile archive with a trusted Ed25519 test key.
Procedure: Disable the plugin, query installed plugins/profiles, reload the manager, then re-enable the plugin.
Expected outcome: Installed manifests remain available, disabled profiles are filtered out, and the disabled state persists until re-enabled.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager persists disabled plugin profiles"`

#### Test case: FolderStructurePluginManager requires entitlement for licensed plugins
Purpose: Ensure licensed folder-structure plugins cannot be imported with package signature alone.
Setup: Build a signed Johnny.Decimal archive whose manifest has `license_required: true` and no matching local receipt.
Procedure: Attempt to install the licensed archive.
Expected outcome: Installation fails with structured missing-entitlement details and no plugin is installed.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager requires entitlement for licensed plugins"`

#### Test case: FolderStructurePluginManager installs licensed plugins with entitlement receipts
Purpose: Ensure licensed folder-structure plugins install and load when a valid local entitlement receipt exists.
Setup: Store a signed Johnny.Decimal entitlement receipt with an elapsed legacy offline window, then build a signed licensed Johnny.Decimal archive.
Procedure: Install the archive and query installed plugins/profiles.
Expected outcome: Installation succeeds and the licensed profile enables the enhanced index; disabling the plugin or removing its receipt restores the basic view.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager installs licensed plugins with entitlement receipts"`

#### Test case: FolderStructurePluginDialog controls plugin enablement
Purpose: Ensure the folder-structure plugin manager dialog exposes per-plugin enable controls.
Setup: Install a signed Johnny.Decimal profile archive and create the dialog with the verified plugin manager.
Procedure: Inspect row selection, read the status details, and clear the plugin's Enabled checkbox.
Expected outcome: Selection is row-based, the installed plugin starts enabled, and clearing the checkbox persists a disabled state that removes plugin profiles from loading.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginDialog controls plugin enablement"`

#### Test case: FolderStructurePluginDialog lists remote catalog plugins
Purpose: Ensure the folder-structure plugin dialog can show server-catalog plugins that are not installed yet.
Setup: Refresh a manager from a mock catalog containing the legacy Johnny.Decimal Support entry, with and without an active entitlement receipt, and construct the dialog.
Procedure: Inspect the plugin list row and the selected plugin actions.
Expected outcome: The dialog lists Numbered Folder Tools with its Johnny.Decimal compatibility description and advertised version. It shows purchase and activation actions without a license, and an enabled `Read more` link with an active license.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginDialog lists remote catalog plugins"`

#### Test case: FolderStructurePluginDialog shows read-more action for installed activated plugins
Purpose: Ensure an existing licensed installation displays the new name without reinstalling or reactivating.
Setup: Store a signed entitlement receipt, install a signed plugin package with the legacy name, then reopen the manager and entitlement service using the same data.
Procedure: Inspect the signed metadata, entitlement, and selected plugin row and actions.
Expected outcome: The signed name stays unchanged, the license and enabled state carry over, and the dialog shows Numbered Folder Tools with an enabled `Read more` action instead of `Get It`.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginDialog shows read-more action for installed activated plugins"`

#### Test case: PluginArchiveExtractor rejects unsafe paths with either separator
Purpose: Ensure normalizing Windows ZIP paths cannot permit writes outside the extraction directory.
Setup: Build temporary archives with forward-slash, backslash, mixed-separator traversal, absolute paths, and Windows network paths.
Procedure: Extract each archive into a temporary destination.
Expected outcome: Extraction rejects each unsafe path and no file is written outside the destination.
Run: `./build-tests/ai_file_sorter_tests "PluginArchiveExtractor rejects unsafe paths with either separator"`

#### Test case: FolderStructurePluginManager rejects unsigned payload files
Purpose: Preserve signature coverage checks for payloads stored with Windows separators.
Setup: Add an unsigned backslash-path payload to a signed folder-structure archive.
Procedure: Attempt to install the archive.
Expected outcome: Installation fails with an unsigned-payload error and no plugin is installed.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager rejects unsigned payload files"`

#### Test case: FolderStructurePluginManager rejects tampered plugin payloads
Purpose: Ensure package payloads cannot be changed after signing.
Setup: Sign a profile hash manifest, then alter the archived profile payload.
Procedure: Attempt to install the tampered archive.
Expected outcome: Installation fails with a hash verification error and no plugin is installed.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager rejects tampered plugin payloads"`

#### Test case: FolderStructurePluginManager rejects executable payload files
Purpose: Keep folder-structure plugins declarative instead of executable.
Setup: Build a signed archive that also contains an `.exe` payload.
Procedure: Attempt to install the archive.
Expected outcome: Installation fails because executable payload files are forbidden.
Run: `./build-tests/ai_file_sorter_tests "FolderStructurePluginManager rejects executable payload files"`

### `tests/unit/test_folder_structure_localization.cpp`

Run `[folder-language]` for starter-language defaults, independent language
selection, translated-preview creation, numeric-prefix and parent preservation,
invalid/incomplete/colliding translation rejection, retry, cancellation that
holds the analysis runtime until the worker has finished, and localized display
of current and legacy Numbered Folder Tools metadata. These tests use
injected clients; they do not download models or contact API services.

### `tests/unit/test_folder_structure_templates.cpp`

#### Test case: FolderStructureTemplates exposes requested starter structures
Purpose: Ensure the built-in initializer lists every requested starter structure and marks future templates unavailable.
Setup: Read the static folder-structure descriptors.
Procedure: Look up every supported and planned template by identifier.
Expected outcome: All requested descriptors exist, available templates include folder paths, and the Chronological and Client/Project/Deliverable templates are disabled.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureTemplates exposes requested starter structures"`

#### Test case: FolderStructureTemplates creates starter structure without overwriting existing folders
Purpose: Verify the initializer can add a starter structure into a destination that already contains matching folders.
Setup: Create a temporary destination with an existing `Projects` folder.
Procedure: Create the PARA structure twice.
Expected outcome: Missing folders are created on the first run, existing folders are reported separately, and the second run creates nothing new.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureTemplates creates starter structure without overwriting existing folders"`

#### Test case: FolderStructureTemplates creates Johnny Decimal starter folders
Purpose: Confirm the Johnny.Decimal starter creates representative numbered area/category folders.
Setup: Use an empty temporary destination folder.
Procedure: Create the Johnny.Decimal starter structure.
Expected outcome: Representative Admin, Personal, Media, and Archive nested folders exist after creation.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureTemplates creates Johnny Decimal starter folders"`

#### Test case: FolderStructureTemplates rejects unavailable starter structures
Purpose: Prevent disabled future templates from creating partial folder trees.
Setup: Use an empty temporary destination folder.
Procedure: Attempt to create the Chronological template.
Expected outcome: Creation fails with an error, no folders are created, and the destination remains empty.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureTemplates rejects unavailable starter structures"`

#### Test case: FolderStructureTemplates rejects relative destination paths
Purpose: Prevent typed relative destinations from creating starter structures under the app working directory.
Setup: Provide a relative destination path.
Procedure: Attempt to create the media-type starter structure.
Expected outcome: Creation fails with an error and no folder paths are reported as created.
Run: `./build-tests/ai_file_sorter_tests "FolderStructureTemplates rejects relative destination paths"`

### `tests/unit/test_protected_project_detector.cpp`

#### Test case: ProtectedProjectDetector detects strong Unity roots
Purpose: Verify the built-in protected-project registry recognizes a high-confidence Unity project root.
Setup: Create `Assets` and `ProjectSettings/ProjectVersion.txt` under a temporary directory.
Procedure: Run `ProtectedProjectDetector::detect`.
Expected outcome: The match reports the `unity` rule with strong protection and scanner-skip behavior.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector detects strong Unity roots"`

#### Test case: ProtectedProjectDetector detects conservative Blender project folders
Purpose: Protect Blender folders only when a `.blend` file appears with companion asset/cache-style folders.
Setup: Create a `.blend` file and a `textures` directory in the same root.
Procedure: Run `ProtectedProjectDetector::detect`.
Expected outcome: The match reports the strong `blender` rule.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector detects conservative Blender project folders"`

#### Test case: ProtectedProjectDetector treats lone Blender files as weak signals
Purpose: Avoid skipping arbitrary folders just because they contain one loose `.blend` file.
Setup: Create a temporary directory containing only a `.blend` file.
Procedure: Run `ProtectedProjectDetector::detect`.
Expected outcome: The match reports the weak `blender-file` rule and is not eligible for automatic scan skipping.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector treats lone Blender files as weak signals"`

#### Test case: ProtectedProjectDetector detects common source project roots
Purpose: Verify the registry handles non-game project roots through declarative marker rules.
Setup: Create a Node.js-style root with `package.json` and a lockfile.
Procedure: Run `ProtectedProjectDetector::detect`.
Expected outcome: The match reports the strong `node` rule.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector detects common source project roots"`

#### Test case: ProtectedProjectDetector covers every built-in project rule
Purpose: Ensure every built-in protected-project rule has a working positive fixture.
Setup: Create minimal roots for Unity, Unreal, Godot, Git, Node.js, Python, Rust, Go, Gradle, .NET, Xcode, strong Blender, and weak Blender-file detection.
Procedure: Run `ProtectedProjectDetector::detect` for each fixture.
Expected outcome: Each fixture matches its expected rule id and strength; only strong matches are eligible for scanner skipping.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector covers every built-in project rule"`

#### Test case: ProtectedProjectDetector ignores Unicode loose files while checking suffix rules
Purpose: Ensure suffix-based protected-project checks do not convert filenames through the Windows ANSI code page.
Setup: Create a temporary directory containing a loose Unicode-named file such as `旅行.txt`.
Procedure: Run `ProtectedProjectDetector::detect`.
Expected outcome: Detection returns no match and does not throw a path-conversion exception.
Run: `./build-tests/ai_file_sorter_tests "ProtectedProjectDetector ignores Unicode loose files while checking suffix rules"`

### `tests/unit/test_support_prompt.cpp`

#### Test case: Support prompt thresholds advance based on response
Purpose: Verify support prompt scheduling logic under different user responses.
Setup: Create a fresh settings environment and define a callback that returns a simulated response (`NotSure`, `CannotDonate`, or `Support`).
Procedure: Increment the categorized file count to the current threshold, observe the prompt, then advance to the next threshold.
Expected outcome: The prompt fires exactly at thresholds, the total count increments correctly, and the next threshold increases for all response types.
Run: `./build-tests/ai_file_sorter_tests "Support prompt thresholds advance based on response"`

#### Test case: Zero categorized increments do not change totals or trigger prompts
Purpose: Ensure a zero increment is a no-op.
Setup: Fresh settings with a baseline threshold.
Procedure: Call the prompt simulation with an increment of `0`.
Expected outcome: Total counts and thresholds remain unchanged and the callback is not invoked.
Run: `./build-tests/ai_file_sorter_tests "Zero categorized increments do not change totals or trigger prompts"`

#### Test case: Paid Explorer extension entitlement suppresses future support prompts
Purpose: Ensure users who own the paid Explorer extension do not see support reminders.
Setup: Fresh settings with the test-only paid Explorer extension entitlement override enabled.
Procedure: Advance categorized files to the support prompt threshold.
Expected outcome: The support prompt callback is not invoked and the permanent suppression state is written.
Run: `./build-tests/ai_file_sorter_tests "Paid Explorer extension entitlement suppresses future support prompts"`

#### Test case: Installed Explorer extension suppresses support prompts
Purpose: Ensure users with the Explorer extension installed do not see support reminders.
Setup: Fresh settings with the test-only Explorer extension state override set to `installed`.
Procedure: Advance categorized files to the support prompt threshold.
Expected outcome: The support prompt callback is not invoked, the threshold is unchanged, and no donation-code suppression blob is written.
Run: `./build-tests/ai_file_sorter_tests "Installed Explorer extension suppresses support prompts"`

### API image analysis (`tests/unit/test_http_image_analyzer.cpp` and related regression cases)

Run: `./build-tests/ai_file_sorter_tests "[http-vision]"` after rebuilding
`ai_file_sorter_tests`. These tests use an ephemeral loopback HTTP server and
generated images; no live provider or downloaded GGUF/MMProj is needed.

| Test case | Coverage and expected outcome |
| --- | --- |
| HTTP vision uploads image pixels and requests a safe filename without local models | Inspect both HTTP requests. Base and full URLs normalize correctly; authentication, model selection, PNG pixels, bounded dimensions, word limits and original extensions are preserved. Only the first request contains image data. |
| HTTP vision derives a filename from its description when the filename request fails | Return a valid description followed by HTTP 503. Preserve the description and derive a safe filename using the configured six-word policy. Omit authentication when no key is configured. |
| HTTP vision rejects unusable responses and preserves server diagnostics | Reject HTTP 401/400, malformed JSON, empty choices and reasoning-only replies. Preserve provider errors without treating API failures as unreadable images. |
| HTTP vision cancels an in-flight request and never sends a filename request | Hold the HTTP reply, signal cancellation and verify cancellation without a second request. |
| HTTP vision fails unreadable images before contacting the server | Decode an invalid PNG and report a source-specific failure without an upload. |
| Text and vision clients share chat transport and accept typed text responses | Run the text client against the shared transport and concatenate typed assistant text parts. |
| Chat transport preserves Retry-After and obeys custom endpoint timeouts | Preserve a 429 retry delay and interrupt a stalled endpoint at the configured timeout. |
| Headless image renaming uses the persisted vision API and supports external cancellation | Load saved API visual settings through the production headless host. Generate review names without local models, or cancel a held request through the external stop probe. Source images remain untouched. |
| Existing API connections require explicit opt-in for image uploads | Load a legacy connection without the capability key and verify vision stays disabled for that connection. |
| Custom API dialog edits vision capability explicitly | Check default opt-out and loading/toggling of the capability checkbox. |
| Enabling API vision asks for upload confirmation and honors OK and Cancel | Click the vision capability checkbox and inspect the informational dialog's OK/Cancel buttons. OK leaves vision enabled; Cancel leaves it disabled. Disabling needs no confirmation, and enabling again shows the notice again. Loading a saved enabled connection is covered by the preceding case and requires no prompt. |
| Visual model selector includes only explicitly enabled valid API connections | Include valid vision connections, exclude text-only/invalid entries, and retain the selected connection id. |
| Visual runtime resolves API connections without artifacts and rejects missing or disabled connections | Require the vision capability and fail explicitly when the selected connection disappears. |
| API visual selection stays independent of the text model and hides local downloads | Restore API vision alongside Gemini text, switch between local/API visual models and verify local download controls are hidden for API selections. |
| A configured vision API enables image analysis without a model download prompt | Toggle the main-window image checkbox with a saved API visual backend and no availability stub. |
| Shared image workflow uploads through the selected API and refreshes changed endpoint models | Generate evidence and review names through the shared workflow for ASCII and Japanese/accented filenames, reuse evidence on rescan, and upload again after changing the endpoint's model. |

The existing **Custom API endpoints persist across Settings load/save** case also
round-trips the vision capability and independent visual backend id.

### `tests/unit/test_custom_api_endpoint.cpp`

#### Test case: Custom API endpoints persist across Settings load/save
Purpose: Ensure custom OpenAI-compatible endpoint definitions persist correctly.
Setup: Create a custom endpoint with name, description, base URL, API key, and model, then set it active and save.
Procedure: Reload settings and retrieve the endpoint by ID.
Expected outcome: All fields match the original, and the active endpoint ID is preserved.
Run: `./build-tests/ai_file_sorter_tests "Custom API endpoints persist across Settings load/save"`

### `tests/unit/test_remote_api_error.cpp`

#### Test case: RemoteApiError parses numeric Retry-After headers
Purpose: Verify retry-after parsing for provider rate-limit headers.
Setup: Provide integer, fractional, and unsupported HTTP-date header values.
Procedure: Parse each value through `RemoteApiError::parse_retry_after_seconds`.
Expected outcome: Numeric values are accepted and rounded up when fractional; unsupported HTTP-date values are ignored.
Run: `./build-tests/ai_file_sorter_tests "RemoteApiError parses numeric Retry-After headers"`

#### Test case: RemoteApiError turns non-JSON 429 responses into BackoffError
Purpose: Cover the issue #88 failure mode where a rate-limit response body is not JSON.
Setup: Provide a plain-text HTTP 429 body and a `Retry-After` header.
Procedure: Classify the HTTP error through `RemoteApiError::throw_for_http_error`.
Expected outcome: A retryable `BackoffError` is thrown with the provider message and retry delay instead of a JSON parse error.
Run: `./build-tests/ai_file_sorter_tests "RemoteApiError turns non-JSON 429 responses into BackoffError"`

#### Test case: RemoteApiError extracts Gemini quota retry delays from JSON
Purpose: Ensure Gemini quota responses remain retryable after moving HTTP error handling before success parsing.
Setup: Provide a Gemini `RESOURCE_EXHAUSTED` JSON error containing a textual retry delay.
Procedure: Classify the HTTP error through `RemoteApiError::throw_for_http_error`.
Expected outcome: A `BackoffError` is thrown and the retry delay is rounded up from the provider message.
Run: `./build-tests/ai_file_sorter_tests "RemoteApiError extracts Gemini quota retry delays from JSON"`

#### Test case: RemoteApiError reports non-JSON server errors without JSON parse failures
Purpose: Ensure non-retryable remote HTTP errors remain actionable when the body is HTML or plain text.
Setup: Provide an HTTP 503 response body that is not JSON.
Procedure: Classify the HTTP error through `RemoteApiError::throw_for_http_error`.
Expected outcome: A `runtime_error` mentions the provider HTTP error and body excerpt without mentioning JSON parsing.
Run: `./build-tests/ai_file_sorter_tests "RemoteApiError reports non-JSON server errors without JSON parse failures"`

### `tests/unit/test_review_name_validator.cpp`

#### Test case: ReviewNameValidator validates filenames
Purpose: Verify review-dialog filename validation rules outside the dialog/controller.
Setup: Prepare valid ASCII/non-ASCII names and invalid empty, reserved, forbidden-character, and trailing-dot names.
Procedure: Validate each name through `ReviewNameValidator::validate_filename`.
Expected outcome: Valid names pass and invalid names return the same human-readable errors used by the review dialog.
Run: `./build-tests/ai_file_sorter_tests "ReviewNameValidator validates filenames"`

#### Test case: ReviewNameValidator validates category labels
Purpose: Verify review-dialog category/subcategory folder validation in an isolated pure component.
Setup: Prepare valid labels plus duplicate labels, extension-like labels, and reserved Windows names.
Procedure: Validate each pair through `ReviewNameValidator::validate_labels`.
Expected outcome: Valid pairs pass, identical labels only pass when explicitly allowed, and invalid pairs return stable errors.
Run: `./build-tests/ai_file_sorter_tests "ReviewNameValidator validates category labels"`

#### Test case: ReviewNameValidator normalizes review labels
Purpose: Verify shared trimming, missing-label detection, and history-description prefix stripping.
Setup: Provide padded labels, `Uncategorized`, image/document description prefixes, and plain text.
Procedure: Call `trim_copy`, `is_missing_category_label`, and `strip_history_description_label`.
Expected outcome: Labels are normalized consistently with the review dialog.
Run: `./build-tests/ai_file_sorter_tests "ReviewNameValidator normalizes review labels"`

### `tests/unit/test_categorization_dialog.cpp`
- `CategorizationDialog keeps blocked rows available after partial undo` runs with `[undo-runs]`. Sort two files, occupy one original name, undo and select the pending session. Verify that only the blocked row is offered. Free the original name, click **Preview undo…** and cancel. Check that the file stays in place, then retry from the sorting dialog and verify that history and the last-run action reflect the restore.


#### Test case: Review rename-only guards and undo agree in the dialog and headless apply
Purpose: Exercise the same in-place rename through the Qt confirmation handler and headless review service.
Setup: Use an isolated source folder, cache, review history and undo directory with a counting local storage provider.
Procedure: Preview an extensionless suggestion, remove the source or occupy the resolved destination before approval, simulate a provider refusal, and apply and undo a successful rename.
Expected outcome: Preview and blocked requests send zero moves. Failed renames leave cache, history and undo storage unchanged. A successful rename retains the extension, updates the cache, records one history entry and restores the original file through each host's undo path.
Run: `./build-tests/ai_file_sorter_tests "[review-rename]"`

#### Test case: CategorizationDialog delegates preview requests to the preview service
Purpose: Verify that preview actions flow through the injected preview service abstraction.
Setup: Load a single categorized file into the dialog and replace the preview service with a recording test double.
Procedure: Trigger preview for the first row through the dialog test hook.
Expected outcome: The preview service is called once with the resolved file path and the dialog as parent.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog delegates preview requests to the preview service"`

#### Test case: BulkEditDialog enables OK only for meaningful edits
Purpose: Verify the extracted bulk edit dialog only allows confirmation when at least one edit field contains a value.
Setup: Create the dialog with category and subcategory editing enabled.
Procedure: Inspect the OK button state while entering and clearing trimmed category/subcategory values.
Expected outcome: The OK button starts disabled, enables for either category or subcategory text, and returned values are trimmed.
Run: `./build-tests/ai_file_sorter_tests "BulkEditDialog enables OK only for meaningful edits"`

#### Test case: BulkEditDialog omits subcategory edits when disabled
Purpose: Verify the extracted bulk edit dialog respects callers that only allow category edits.
Setup: Create the dialog with subcategory editing disabled.
Procedure: Inspect the created line edits and read the returned category/subcategory values.
Expected outcome: Only one line edit is present, category text is returned, and subcategory remains empty.
Run: `./build-tests/ai_file_sorter_tests "BulkEditDialog omits subcategory edits when disabled"`

#### Test case: CategorizationDialog uses subcategory toggle when moving files
Purpose: Ensure the dialog respects the subcategory visibility toggle during file moves.
Setup: Create a sample categorized file and attach a move probe.
Procedure: Toggle the subcategory column state and confirm the dialog.
Expected outcome: The move probe records the same subcategory setting that was applied.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog uses subcategory toggle when moving files"`

#### Test case: CategorizationDialog supports sorting by columns
Purpose: Verify that the table model sorts correctly by different columns.
Setup: Insert two entries with out-of-order file names and categories.
Procedure: Sort by the file name column ascending, then by category descending.
Expected outcome: The first sort yields alphabetical file names; the second yields categories in reverse alphabetical order.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog supports sorting by columns"`

#### Test case: CategorizationDialog edits cells on selected click
Purpose: Ensure editable review cells keep the one-click edit behavior.
Setup: Create a review dialog with one categorized file.
Procedure: Inspect the table edit trigger flags.
Expected outcome: Double-click, selected-click, and keyboard editing are enabled.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog edits cells on selected click"`

#### Test case: CategorizationDialog auto-approves rows by enabled operation
Purpose: Verify the review dialog preselects rows only when each row action is covered by enabled auto-approval options.
Setup: Load rename-only, categorization-only, combined rename+categorization, and incomplete rows into the dialog.
Procedure: Enable filename auto-approval, then categorization auto-approval, then disable filename auto-approval.
Expected outcome: Rename-only rows require filename auto-approval, categorization-only rows require categorization auto-approval, combined rows require both, and incomplete rows remain unchecked.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog auto-approves rows by enabled operation"`

#### Test case: CategorizationDialog undo restores moved files
Purpose: Confirm that undo reverses category moves.
Setup: Create a file on disk with a category and subcategory.
Procedure: Confirm the dialog to move the file, then trigger undo.
Expected outcome: The file moves to the category path, then returns to the original location; undo is enabled only when a move exists.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog undo restores moved files"`

#### Test case: CategorizationDialog records applied review history with descriptions
Purpose: Confirm that applied review decisions are persisted into the user-visible history log.
Setup: Create a categorized image entry with learning-context description text and attach an isolated review history store.
Procedure: Confirm the dialog, inspect the persisted history row, then trigger undo.
Expected outcome: The history row records the category operation, source/destination filenames, category, stripped file description, and is marked undone after undo.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog records applied review history with descriptions"`

#### Test case: CategorizationDialog keeps date category suffixes out of stored canonical categories
Purpose: Ensure generated date category folders remain reversible display/move-path overlays.
Setup: Create a temporary document with visible category `Records_2026-06` and canonical category `Records`.
Procedure: Confirm the review dialog move and inspect the categorization cache.
Expected outcome: The file moves into the dated visible folder, but the cache stores `Records / Monthly Statements` without the date suffix.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog keeps date category suffixes out of stored canonical categories"`

#### Test case: CategorizationDialog moves Unicode files into French nested subcategory folders
Purpose: Cover the issue #95 Windows regression path: non-CP1252 filenames, French category labels, review-dialog retranslation while open, subcategory toggling, nested folder creation, and undo.
Setup: Create a temporary Unicode-named file and load it into the review dialog as `Logiciels` / `Navigateur` with French category-language context.
Procedure: Verify the preview path, send a language-change event while the dialog is open, sort by file name, hide/show subcategories, confirm the move, inspect created paths for literal `subcategory`, and trigger undo.
Expected outcome: The file moves to `Logiciels/Navigateur/<unicode filename>`, no preview or created path contains the literal `subcategory`, and undo restores the original Unicode path.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog moves Unicode files into French nested subcategory folders"`

#### Test case: CategorizationDialog undo allows renaming again
Purpose: Ensure undo resets rename-only operations and allows reapplication.
Setup: Create a rename-only entry with a suggested name.
Procedure: Confirm the rename, undo it, and confirm again.
Expected outcome: Each confirm applies the rename, and undo restores the original filename for a second rename.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog undo allows renaming again"`

#### Test case: CategorizationDialog dry run logs preview completion without moved success
Purpose: Prevent dry-run sessions from reporting that files were actually moved.
Setup: Enable the dialog's dry-run checkbox for a categorized file while routing logs into an isolated cache directory.
Procedure: Confirm the dialog, auto-close the preview popup, and inspect `core.log`.
Expected outcome: The source file stays in place, no destination file is created, and the log contains the dry-run completion message without the real-move success message.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog dry run logs preview completion without moved success"`

#### Test case: CategorizationDialog does not create suggested folder-tree targets before confirm
Purpose: Ensure existing-folder-tree review suggestions do not mutate the destination tree while the review dialog is only being populated.
Setup: Create a source file and a folder-tree result pointing at a non-existing suggested target folder.
Procedure: Load the result into the review dialog without confirming.
Expected outcome: The source file remains in place and the suggested target folder is not created.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog does not create suggested folder-tree targets before confirm"`

#### Test case: CategorizationDialog shows folder-tree routing explanations on targets
Purpose: Ensure the review dialog exposes folder-tree routing reasons where users inspect the chosen destination.
Setup: Load a folder-tree result with a Johnny.Decimal routing explanation.
Procedure: Inspect the target-folder table item tooltip.
Expected outcome: The tooltip includes the AI category and detected Johnny.Decimal-like routing context.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog shows folder-tree routing explanations on targets"`

#### Test case: CategorizationDialog dry run does not create suggested folder-tree targets
Purpose: Ensure dry-run preview mode remains non-mutating for suggested folder-tree destinations.
Setup: Create a source file and a folder-tree result pointing at a non-existing suggested target folder with new-folder creation enabled.
Procedure: Enable dry run, confirm the dialog, and auto-close the preview popup.
Expected outcome: The source file remains in place and neither the suggested folder nor destination file is created.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog dry run does not create suggested folder-tree targets"`

#### Test case: CategorizationDialog does not create folder-tree targets when new folders are disabled
Purpose: Ensure unchecked new-folder creation prevents both folder creation and moves into non-existing folder-tree targets.
Setup: Create a source file and a folder-tree result pointing at a non-existing target folder with new-folder creation disabled.
Procedure: Confirm the dialog.
Expected outcome: The source file remains in place and neither the suggested folder nor destination file is created.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog does not create folder-tree targets when new folders are disabled"`

#### Test case: CategorizationDialog undo preserves pre-existing folder-tree targets
Purpose: Prevent undo in existing-folder-structure mode from deleting empty folders that existed before the app moved files into them.
Setup: Create a pre-existing nested target folder and a source file routed to that folder.
Procedure: Confirm the move, then trigger the dialog undo action.
Expected outcome: The file is restored to its original location, but the now-empty pre-existing target folder remains.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog undo preserves pre-existing folder-tree targets"`

#### Test case: CategorizationDialog undo removes suggested folder-tree targets it created
Purpose: Ensure undo still cleans up folder-tree targets that were explicitly created by the app for approved suggestions.
Setup: Create a source file routed to a non-existing suggested folder-tree target with new-folder creation enabled.
Procedure: Confirm the move, then trigger the dialog undo action.
Expected outcome: The file is restored and the app-created target folder chain is removed once empty.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog undo removes suggested folder-tree targets it created"`

#### Test case: CategorizationDialog preserves cached subcategories when the subcategory column is hidden
Purpose: Prevent review-only folder-layout toggles from overwriting cached taxonomy subcategories.
Setup: Seed the cache with a categorized file that has a non-General subcategory, then load the same file into the review dialog.
Procedure: Hide the subcategory column, close the dialog, and reload the cached categorization entry.
Expected outcome: The cached category and subcategory remain unchanged instead of being normalized to `General`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog preserves cached subcategories when the subcategory column is hidden"`

#### Local filesystem move regressions

Rebuild `ai_file_sorter_tests`, then run
`QT_QPA_PLATFORM=offscreen ./build-tests/ai_file_sorter_tests "[local-fs]"`
(use the executable in your configured build directory). Cross-filesystem tests
inject `std::errc::cross_device_link` at the initial rename and exercise real
destination-side staging, copying, exclusive publication, and source removal;
they do not require a mounted second volume or NAS.

- `LocalFsProvider moves and undoes entries on the same filesystem`: verifies
  the normal rename path and reverse move preserve file contents.
- `LocalFsProvider copies files and folders across filesystems and supports undo`:
  covers binary contents, Unicode paths, nested/empty/hidden entries, permissions,
  modification times, returned metadata, staging cleanup, and persisted
  `UndoManager` plans for both files and whole folders.
- `LocalFsProvider preserves symlinks during cross-filesystem moves`: covers
  dangling links, external targets, and directory-link cycles without following
  links, including reverse moves. Skips if symlink creation is unavailable.
- `LocalFsProvider only falls back for cross-device errors`: verifies permission
  errors do not trigger copying or remove the source.
- `LocalFsProvider preserves the source and cleans staging after an incomplete copy`:
  simulates a partial copy followed by an out-of-space failure; the source remains
  intact, the final destination is absent, and temporary data is removed.
- `LocalFsProvider never overwrites destinations during cross-filesystem transfer`:
  covers existing targets and files or empty directories appearing during copying.
- `LocalFsProvider retains the complete copy when source removal fails`: simulates
  a directory deletion failing partway through and verifies the full destination
  survives with an explicit recovery diagnostic.
- `LocalFsProvider rejects unsupported entries without deleting source data`:
  verifies a folder containing a FIFO fails safely without deleting original
  contents or leaving a partial final destination (POSIX only).

#### Test case: UndoManager restores saved plans through the active storage provider
Purpose: Verify persisted undo plans can be replayed through the storage provider abstraction.
Setup: Create a saved move plan and attach a storage provider that records undo calls.
Procedure: Load and execute the undo plan.
Expected outcome: The provider receives the expected restore request and the plan is consumed successfully.
Run: `./build-tests/ai_file_sorter_tests "UndoManager restores saved plans through the active storage provider"`

#### Test case: UndoManager removes only recorded app-created folders
Purpose: Verify persisted undo plans delete empty folders only when they are listed as app-created by the move.
Setup: Move a file into a newly created nested destination and save an undo plan with that directory chain.
Procedure: Replay the undo plan through the storage provider registry.
Expected outcome: The file is restored and only the recorded empty destination directories are removed.
Run: `./build-tests/ai_file_sorter_tests "UndoManager removes only recorded app-created folders"`

#### Test case: UndoManager relaxes timestamp validation for cloud providers
Purpose: Allow cloud-backed providers to restore moves when timestamp metadata is less reliable.
Setup: Create a saved cloud-provider move plan with timestamp differences that would fail strict local validation.
Procedure: Execute the undo flow through the active provider.
Expected outcome: The undo succeeds despite timestamp drift because provider identity metadata is trusted.
Run: `./build-tests/ai_file_sorter_tests "UndoManager relaxes timestamp validation for cloud providers"`

#### Test case: CategorizationDialog rename-only updates cached filename
Purpose: Verify database updates when a rename-only action occurs.
Setup: Use a dialog with a database manager and a rename-only file with a suggestion.
Procedure: Confirm the dialog and query the database.
Expected outcome: The old name is not cached; the new name is cached with rename-only metadata and the suggested name.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog rename-only updates cached filename"`

#### Test case: CategorizationDialog allows editing when rename-only checkbox is off
Purpose: Ensure category fields remain editable when rename-only mode is not enforced.
Setup: Populate the dialog with one rename-only entry and one categorized entry.
Procedure: Inspect the category column editability in the model.
Expected outcome: Both rows remain editable in the category column.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog allows editing when rename-only checkbox is off"`

#### Test case: CategorizationDialog deduplicates suggested names when rename-only is toggled
Purpose: Ensure duplicate suggestions are made unique when rename-only is turned on.
Setup: Provide two image entries with identical suggested names.
Procedure: Toggle the rename-only checkbox in the dialog.
Expected outcome: The suggestions are rewritten with numbered suffixes (e.g., `_1`, `_2`).
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog deduplicates suggested names when rename-only is toggled"`

#### Test case: CategorizationDialog avoids double suffixes for numbered suggestions
Purpose: Prevent double-numbering when suggestions already contain a suffix.
Setup: Use two rename-only entries with a suggestion ending in `_1`.
Procedure: Populate the dialog and read back the suggested names.
Expected outcome: The first remains `_1`, and the second becomes `_2` without duplicating the suffix.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog avoids double suffixes for numbered suggestions"`

#### Test case: CategorizationDialog hides suggested names for renamed entries
Purpose: Hide rename suggestions once the rename has already been applied.
Setup: Create an entry with `rename_applied=true` and a suggested name.
Procedure: Populate the dialog and inspect the suggested name cell.
Expected outcome: The suggested name cell is empty and not editable.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog hides suggested names for renamed entries"`

#### Test case: CategorizationDialog hides already renamed rows when rename-only is on
Purpose: Ensure completed renames are hidden when only renaming is requested.
Setup: Add one renamed entry and one pending entry, then enable the rename-only checkbox.
Procedure: Toggle rename-only and inspect row visibility.
Expected outcome: The already renamed row becomes hidden while the pending row remains visible.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog hides already renamed rows when rename-only is on"`

#### Test case: CategorizationDialog deduplicates suggested picture filenames
Purpose: Ensure image rename suggestions are unique across multiple rows.
Setup: Provide two rename-only image entries with identical suggested names.
Procedure: Populate the dialog and read the suggested names.
Expected outcome: Suggestions become `_1` and `_2` variants to avoid collisions.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog deduplicates suggested picture filenames"`

#### Test case: CategorizationDialog deduplicates suggested media filenames
Purpose: Ensure non-image review rows also receive unique suggested filenames before apply.
Setup: Provide two video entries with the same suggested filename and category destination.
Procedure: Populate the dialog and read the suggested names.
Expected outcome: Suggestions become `_1` and `_2` variants instead of leaving duplicate `.mp4` names.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog deduplicates suggested media filenames"`

#### Test case: CategorizationDialog avoids existing picture filename collisions
Purpose: Ensure suggested names do not collide with existing files on disk.
Setup: Create a file on disk that matches the suggested name and add a rename-only entry with that suggestion.
Procedure: Populate the dialog and inspect the suggestion.
Expected outcome: The suggestion is incremented (e.g., `_1`) to avoid the existing file.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog avoids existing picture filename collisions"`

#### Test case: CategorizationDialog rename-only preserves cached categories without renaming
Purpose: Ensure rename-only mode keeps existing category assignments even when no rename occurs.
Setup: Cache a categorization in the database, then run the dialog with a rename-only entry that has no suggested name.
Procedure: Confirm the dialog and query the cache.
Expected outcome: The cached category and subcategory are preserved and the entry remains marked rename-only.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog rename-only preserves cached categories without renaming"`

#### Test case: CategorizationDialog rename-only preserves cached categories when renaming
Purpose: Ensure rename-only mode keeps cached categories after a rename.
Setup: Cache a categorization, then run the dialog with a rename-only entry that includes a suggested name.
Procedure: Confirm the dialog and query the cache for the renamed file.
Expected outcome: The renamed entry retains the cached category and subcategory with rename-only metadata.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog rename-only preserves cached categories when renaming"`

#### Test case: CategorizationDialog records confirmed categories as learned behavior
Purpose: Ensure user-approved review decisions are copied into the dedicated learning store.
Setup: Create a dialog with a categorization cache, a user-learning store, and a confirmed categorized file.
Procedure: Trigger confirmation and inspect the learning database.
Expected outcome: The approved category/subcategory and analysis context are stored as learned behavior with the file example attached.
Run: `./build-tests/ai_file_sorter_tests "CategorizationDialog records confirmed categories as learned behavior"`

### `tests/unit/test_review_file_naming.cpp`

#### Test case: ReviewFileNaming deduplicates duplicate regular-file suggestions
Purpose: Verify the extracted review naming helper makes duplicate file suggestions unique, including non-image files.
Setup: Create two video entries with the same suggested filename.
Procedure: Run `ensure_unique_suggested_names`.
Expected outcome: Suggestions are rewritten with `_1` and `_2` suffixes.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming deduplicates duplicate regular-file suggestions"`

#### Test case: ReviewFileNaming deduplicates same-folder renames against the source directory
Purpose: Ensure rename-only/headless rename operations check collisions where the rename will actually happen.
Setup: Create a category-folder collision for a suggested video filename while leaving the source folder free.
Procedure: Run `ensure_unique_suggested_names` with category moves disabled.
Expected outcome: The suggestion is left unchanged because the category folder is not the active destination.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming deduplicates same-folder renames against the source directory"`

#### Test case: ReviewFileNaming avoids existing on-disk rename suggestions
Purpose: Ensure review rename suggestions do not collide with files that already exist.
Setup: Create a target directory containing a file with the desired suggested name.
Procedure: Build a unique suggested name for that directory.
Expected outcome: The helper returns an incremented underscore suffix.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming avoids existing on-disk rename suggestions"`

#### Test case: ReviewFileNaming uses parenthetical suffixes for move collisions
Purpose: Verify category-move destination collisions use Windows-style parenthetical numbering.
Setup: Create an existing destination file and reuse the same desired move filename twice.
Procedure: Build unique move names while carrying the allocated-name state forward.
Expected outcome: The helper returns `report (1).pdf` then `report (2).pdf`.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming uses parenthetical suffixes for move collisions"`

#### Test case: ReviewFileNaming uses explicit folder-tree target directories
Purpose: Ensure existing-folder sorting destinations override generated category/subcategory folder construction.
Setup: Create a nested target folder and a categorized file with folder-tree metadata.
Procedure: Build the suggested target directory for the review entry.
Expected outcome: The returned path uses the explicit target folder path under the selected root.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming uses explicit folder-tree target directories"`

#### Test case: ReviewFileNaming uses the destination root for generated category folders
Purpose: Ensure regular generated-category review paths honor a user-selected destination root.
Setup: Create a categorized file whose source folder differs from the destination root.
Procedure: Build the suggested target directory with subcategories enabled.
Expected outcome: The returned path is under the destination root rather than the source folder.
Run: `./build-tests/ai_file_sorter_tests "ReviewFileNaming uses the destination root for generated category folders"`

### `tests/unit/test_main_app_translation.cpp`

- `Settings menu reflects and toggles undo verification` checks the restored checkbox and both toggle directions in the Settings menu. Run `./build-tests/ai_file_sorter_tests "[undo-runs]"`.


#### Test case: Bundled network and Explorer translations preserve Unicode
Purpose: Catch replacement question marks and missing text in the compiled UI catalogs, including completely damaged non-Latin translations.
Setup: Load each shipped non-English QM resource directly through QTranslator, without English fallback.
Procedure: Translate network-location labels and Explorer-extension actions in both MainApp and UiTranslator contexts.
Expected outcome: Every inspected message exists for each locale, contains neither replacement question marks nor U+FFFD, and preserves Qt placeholders, accelerator markers, and the AI File Sorter product name.
Run: `./build-tests/ai_file_sorter_tests "[ui-translations]"`

#### Test case: MainApp loads default settings without registered application loggers
Purpose: Prevent a null logger crash when constructing the main window before application loggers have been registered.
Setup: Use a fresh isolated configuration directory and temporarily remove the named application loggers.
Procedure: Construct the main window with default settings and inspect its English analyze-button label and the logger registry.
Expected outcome: Construction succeeds using the default logger without registering replacement named loggers.
Run: `./build-tests/ai_file_sorter_tests "MainApp loads default settings without registered application loggers"`

#### Test case: MainApp retranslate reflects language changes
Purpose: Validate that main window labels update for all supported UI languages.
Setup: Construct `MainApp` with a settings object and a translation manager.
Procedure: Iterate through supported languages, set the language, trigger a retranslate, and read the analyze button and folder label text.
Expected outcome: Each language produces the exact expected translations for the two labels.
This now explicitly includes Hindi, Swedish, Icelandic, Norwegian, Finnish, Danish, and Simplified Chinese.
Run: `./build-tests/ai_file_sorter_tests "MainApp retranslate reflects language changes"`

#### Test case: Top-level menu titles are translated for all supported UI languages
Purpose: Verify the main menu-bar labels are covered by the translation catalogs for every shipped interface language.
Setup: Iterate all supported UI languages through the translation manager.
Procedure: Translate the `UiTranslator` menu titles for File, Edit, View, Settings, Plugins, Development, Tests, Interface language, and Category language through `QCoreApplication::translate(...)`.
Expected outcome: Each supported language returns the exact expected localized menu labels, including the Hindi entries, the newly added Nordic UI languages, and Simplified Chinese.
Run: `./build-tests/ai_file_sorter_tests "Top-level menu titles are translated for all supported UI languages"`

#### Test case: Settings menu actions are translated for all supported UI languages
Purpose: Verify the visible Settings-menu action labels are localized rather than falling back to English source text.
Setup: Iterate all supported UI languages through the translation manager.
Procedure: Translate `System compatibility check…`, `Select &LLM…`, `Manage category whitelists…`, `Interface &language`, `Category &language`, `Reset learned behavior…`, and `Clear cache…` through `QCoreApplication::translate(...)`.
Expected outcome: Each supported language returns the expected localized action labels, including the Hindi entries, the newly added Nordic UI languages, and Simplified Chinese shown in the Settings menu.
Run: `./build-tests/ai_file_sorter_tests "Settings menu actions are translated for all supported UI languages"`

#### Test case: Updater strings are translated for all supported UI languages
Purpose: Verify updater and installer UI text exists across supported languages.
Setup: Iterate the supported UI languages through the translation manager.
Procedure: Read translated updater labels, errors, progress strings, and changelog headings.
Expected outcome: Each supported language returns the expected localized updater strings.
This now explicitly includes Hindi, Swedish, Icelandic, Norwegian, Finnish, Danish, and Simplified Chinese.
Run: `./build-tests/ai_file_sorter_tests "Updater strings are translated for all supported UI languages"`

#### Test case: Quick Start guide content follows the selected app language
Purpose: Ensure the local Quick Start guide body follows the active app language and the English guide keeps the safe-first-run onboarding guidance.
Setup: Set the translation manager to English, French, Korean, Hindi, Swedish, Icelandic, Norwegian, Finnish, Danish, and Simplified Chinese.
Procedure: Resolve the Quick Start markdown for each selected language.
Expected outcome: Each language loads the matching localized markdown content instead of the English fallback when a translation exists, and the English guide includes the safe-first-run section.
Run: `./build-tests/ai_file_sorter_tests "Quick Start guide content follows the selected app language"`

#### Test case: What's New content is packaged for the current app version
Purpose: Ensure the first-run-per-version What's New popup has packaged Markdown content for the active `APP_VERSION`, and that localized What's New resources still load when a version ships them.
Setup: Initialize the Qt test app context with embedded resources.
Procedure: Load What's New Markdown for `APP_VERSION` across all interface languages. Check the Light and plugin highlights, the existing-folder sorting and Qwen3.5 highlights in the 2.0.0 notes, earlier localized notes, and invalid-version handling.
Expected outcome: Each locale returns the current release highlights in its own language. Versions 2.1.1 and 2.1.2 reuse the unchanged 2.1.0 Highlights, previous release notes remain packaged, and invalid version strings return no content.
Run: `./build-tests/ai_file_sorter_tests "What's New content is packaged for the current app version"`

#### Test case: Interface language action labels are translated for the newly added Nordic UI languages
Purpose: Verify the new interface-language menu entries (`&Swedish`, `&Icelandic`, `&Norwegian`, `&Finnish`, and `&Danish`) are present in the translation catalogs and render localized labels across every supported UI language.
Setup: Iterate all supported UI languages through the translation manager.
Procedure: Translate the five new interface-language action labels through the `UiTranslator` context.
Expected outcome: Every supported UI language returns the exact expected localized menu labels for all five new language actions.
Run: `./build-tests/ai_file_sorter_tests "Interface language action labels are translated for the newly added Nordic UI languages"`

#### Test case: Simplified Chinese interface language action label is translated for all supported UI languages
Purpose: Verify the `&Simplified Chinese` interface-language menu entry is present in every shipped translation catalog and does not fall back to English.
Setup: Iterate all supported UI languages through the translation manager.
Procedure: Translate `&Simplified Chinese` through the `UiTranslator` context.
Expected outcome: Every supported UI language returns the exact expected localized label for the Simplified Chinese menu action.
Run: `./build-tests/ai_file_sorter_tests "Simplified Chinese interface language action label is translated for all supported UI languages"`

#### Test case: Interface language labels keep localized capitalization style
Purpose: Prevent mixed-case language-name menus by checking the locales that intentionally use title case and the locales that intentionally use lowercase language names.
Setup: Iterate the affected supported UI languages through the translation manager.
Procedure: Translate the specific outlier language labels that previously mixed title case and lowercase in the same menu.
Expected outcome: Each checked locale returns the exact expected capitalization for those interface-language labels.
Run: `./build-tests/ai_file_sorter_tests "Interface language labels keep localized capitalization style"`

#### Test case: Quick Start and FAQ help labels are translated for all supported UI languages
Purpose: Verify Help menu labels and the Quick Start dialog title are covered by translation catalogs.
Setup: Iterate all supported UI languages.
Procedure: Translate `&Quick Start Guide`, `&FAQ`, and `Quick Start Guide` through Qt translation contexts.
Expected outcome: Each supported language returns the expected localized labels.
Run: `./build-tests/ai_file_sorter_tests "Quick Start and FAQ help labels are translated for all supported UI languages"`

### `tests/run_translation_tests.sh`

#### Translation catalog sync check
Purpose: Ensure the committed `.ts` catalogs do not miss any currently used GUI source strings.
Setup: Create temporary copies of all supported UI language catalogs, including European Portuguese, Polish, Russian, Ukrainian, Hindi, Swedish, Icelandic, Norwegian, Finnish, Danish, and Simplified Chinese, and locate Qt 6 `lupdate`/`lrelease`.
Procedure: Run `lupdate` against `app/startapp_windows.cpp`, `app/lib/*.cpp`, and `app/include/*.hpp`, then scan the temporary catalogs for newly introduced `unfinished` entries.
Expected outcome: No temporary catalog contains unfinished entries, which means the source tree and translation catalogs are in sync.
Run: `./tests/run_translation_tests.sh`

### `tests/unit/test_whitelist_and_prompt.cpp`

#### Test case: WhitelistStore seeds built-in presets when empty
Purpose: Ensure a new whitelist store starts with the built-in presets.
Setup: Create a temporary settings store without saved whitelists.
Procedure: Initialize `WhitelistStore` and read the available entries.
Expected outcome: Built-in presets are present and selectable, the default categories include `Audio` rather than the legacy `Music` label, and the Documents preset uses a branching `Documents -> document topics` layout.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore seeds built-in presets when empty"`

#### Test case: WhitelistStore migrates the Documents preset once for legacy stores
Purpose: Verify legacy saved whitelist data receives the updated Documents preset without repeated migration.
Setup: Create a legacy whitelist settings payload.
Procedure: Initialize the store twice and inspect the stored presets.
Expected outcome: The Documents preset is migrated once and remains stable on the second load.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore migrates the Documents preset once for legacy stores"`

#### Test case: WhitelistStore initializes from settings and persists defaults
Purpose: Ensure whitelist entries are loaded into settings and persisted.
Setup: Create a whitelist entry, save it, and initialize the store from settings with a selected whitelist name.
Procedure: Verify the settings fields and reload the whitelist store from disk.
Expected outcome: The whitelist name, categories, and subcategories remain consistent across initialization and reload.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore initializes from settings and persists defaults"`

#### Test case: WhitelistStore migrates legacy Music categories to Audio
Purpose: Ensure persisted whitelist entries upgrade the legacy `Music` category to the canonical `Audio` bucket.
Setup: Seed a temporary whitelist file with a semicolon-delimited default preset containing `Music`, `Videos`, and `Audio`.
Procedure: Load the whitelist store, then reload it from disk.
Expected outcome: The stored default categories become `Audio` and `Videos` without duplicate audio-family entries.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore migrates legacy Music categories to Audio"`

#### Test case: WhitelistStore migrates legacy Documents preset to branching form
Purpose: Upgrade the built-in Documents preset from old topic-as-main-category behavior to smart branching.
Setup: Seed a version-3 Documents preset whose main categories are document topics such as invoices and receipts.
Procedure: Load the whitelist store, then reload it from disk.
Expected outcome: The Documents preset becomes `Documents` as the only main category with those topics mapped as category-specific subcategories.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore migrates legacy Documents preset to branching form"`

#### Test case: WhitelistStore preserves Unicode labels through save and load
Purpose: Ensure valid Unicode whitelist labels, including emoji, survive persistence.
Setup: Save a whitelist entry containing Unicode category/subcategory labels.
Procedure: Reload the whitelist store from settings.
Expected outcome: The Unicode labels are unchanged after the round trip.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore preserves Unicode labels through save and load"`

#### Test case: WhitelistStore preserves branching subcategories through save and settings initialization
Purpose: Ensure smart branching whitelist mappings survive persistence and become the active settings constraints.
Setup: Save a whitelist entry with category-specific subcategories for `Documents` and `Images`.
Procedure: Reload the store, then initialize settings from the active whitelist.
Expected outcome: Categories, flat subcategories, and category-specific subcategory mappings round-trip correctly.
Run: `./build-tests/ai_file_sorter_tests "WhitelistStore preserves branching subcategories through save and settings initialization"`

#### Test case: CategorizationService builds numbered whitelist context
Purpose: Confirm the whitelist context includes numbered categories and an "any" subcategory fallback.
Setup: Set allowed categories in settings and build a service instance.
Procedure: Call the test access method to build the whitelist context string.
Expected outcome: The context includes numbered category lines and indicates that subcategories are unrestricted.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService builds numbered whitelist context"`

#### Test case: CategorizationService builds branching whitelist context
Purpose: Confirm category-specific subcategory mappings are included in the prompt instead of a flat subcategory list.
Setup: Configure a whitelist with `Documents -> Invoices, Receipts` and `Images -> Screenshots, Photos`.
Procedure: Build the whitelist context string.
Expected outcome: The prompt contains allowed main categories plus a category-specific subcategory block.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService builds branching whitelist context"`

#### Test case: CategorizationService preserves Unicode whitelist labels in combined context
Purpose: Ensure Unicode whitelist labels are forwarded into model prompt context.
Setup: Configure a whitelist containing Unicode labels and build a categorization service.
Procedure: Build the combined whitelist/category-language context.
Expected outcome: The generated context preserves the Unicode labels exactly.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves Unicode whitelist labels in combined context"`

#### Test case: CategorizationService corrects invalid branching whitelist subcategory pairs
Purpose: Enforce smart branching whitelist constraints after model output parsing.
Setup: Configure `Documents -> Invoices, Receipts` and `Images -> Screenshots, Photos`, then return `Documents : Screenshots` from a stub LLM.
Procedure: Categorize a single file with whitelist mode enabled.
Expected outcome: The result keeps `Documents` but falls back to the first valid `Documents` subcategory, `Invoices`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService corrects invalid branching whitelist subcategory pairs"`

#### Test case: CategorizationService keeps small whitelists fully injected
Purpose: Preserve existing predictable prompt behavior for small whitelists.
Setup: Configure a small whitelist with two categories and build a categorization service.
Procedure: Build the combined prompt context for a matching file.
Expected outcome: The full numbered whitelist is included and no large-whitelist candidate block is used.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService keeps small whitelists fully injected"`

#### Test case: CategorizationService retrieves large branching whitelist candidates
Purpose: Ensure large smart branching whitelists use compact prompt candidates with valid category/subcategory pair guidance.
Setup: Configure many categories with mapped subcategories and seed a relevant whitelist taxonomy candidate.
Procedure: Build combined prompt context for a receipt-like filename.
Expected outcome: The compact large-whitelist block includes the relevant pair and mapped subcategories for shown candidates without dumping unrelated categories.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService retrieves large branching whitelist candidates"`

#### Test case: CategorizationService retrieves candidates instead of injecting large whitelists
Purpose: Prevent large whitelists from being dumped into the LLM prompt.
Setup: Configure a large whitelist, seed matching whitelist candidates in the learning store, and attach the store to the service.
Procedure: Build the combined prompt context for a matching file.
Expected outcome: The context contains a compact large-whitelist candidate block with the relevant category, omits unrelated whitelist entries, and does not duplicate the generic learned-candidate block.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService retrieves candidates instead of injecting large whitelists"`

#### Test case: CategorizationService ranks large whitelist candidates without learning store
Purpose: Ensure large-whitelist prompt reduction still works when the learning database has not been seeded.
Setup: Configure a large whitelist with one lexically matching category and no learning store.
Procedure: Build the combined prompt context for a matching file.
Expected outcome: The context uses the large-whitelist candidate block and includes the lexically matched category without injecting unrelated entries.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService ranks large whitelist candidates without learning store"`

#### Test case: CategorizationService adds relevant learned taxonomy candidates to context
Purpose: Ensure learned behavior produces a small prompt candidate block before LLM categorization.
Setup: Record a review-confirmed manual mapping, import an unrelated spreadsheet candidate, and build a categorization service with the learning store attached.
Procedure: Build combined context for a camera manual file.
Expected outcome: In `More refined` mode, the context preserves the learned manual taxonomy as `Manuals : Camera Guides` instead of coercing it into the stable document family.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService adds relevant learned taxonomy candidates to context"`

#### Test case: CategorizationService prefers learned candidates over generic model categories
Purpose: Prefer a strong user-learned category when the model returns a generic category for a semantically matching file.
Setup: Record a review-confirmed manual mapping and use an LLM stub that returns `Documents : General`.
Procedure: Categorize a camera manual file through the service.
Expected outcome: In `More refined` mode, the final category/subcategory uses the learned `Manuals : Camera Guides` mapping instead of the generic model output.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService prefers learned candidates over generic model categories"`

#### Test case: CategorizationService ignores whitelist-imported candidates when the model already returns a specific document subcategory
Purpose: Prevent whitelist-derived taxonomy candidates from overriding an already specific model result for document-like files.
Setup: Import a whitelist-sourced taxonomy candidate that lexically matches a receipt file and use an LLM stub that returns `Documents : Receipts`.
Procedure: Categorize the receipt file through the service with the learning store attached.
Expected outcome: The final category/subcategory remains `Documents : Receipts` instead of being replaced by the whitelist-imported candidate.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService ignores whitelist-imported candidates when the model already returns a specific document subcategory"`

#### Test case: CategorizationService builds category language context when non-English selected
Purpose: Ensure the category language context is generated for non-English settings.
Setup: Set the category language to French.
Procedure: Build the category language context string.
Expected outcome: The context is non-empty and references "French".
Run: `./build-tests/ai_file_sorter_tests "CategorizationService builds category language context when non-English selected"`

#### Test case: CategorizationService builds category language context for Spanish
Purpose: Verify Spanish category language is handled explicitly.
Setup: Set the category language to Spanish.
Procedure: Build the category language context string.
Expected outcome: The context is non-empty and references "Spanish".
Run: `./build-tests/ai_file_sorter_tests "CategorizationService builds category language context for Spanish"`

#### Test case: CategorizationService retries remote categorization once after BackoffError
Purpose: Verify the higher-level remote categorization flow handles provider backoff without surfacing a transient rate-limit failure.
Setup: Use a remote-mode settings profile, a test LLM that throws `BackoffError` once and then returns `Documents : Reports`, and a test sleep hook that records requested retry delays.
Procedure: Categorize one file through `CategorizationService::categorize_entries`.
Expected outcome: The LLM is called twice, retry progress is emitted, two one-second retry waits are requested, and the final categorization succeeds.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService retries remote categorization once after BackoffError"`

#### Test case: CategorizationService resolves remote request pacing from settings and environment
Purpose: Ensure the configured remote request-per-minute pacing value is resolved consistently.
Setup: Configure `RemoteRequestsPerMinute` in settings and override it with `AI_FILE_SORTER_REMOTE_REQUESTS_PER_MINUTE`.
Procedure: Query the service's resolved remote request limit through test access.
Expected outcome: The settings value is used by default, the environment variable overrides it, and `0` disables pacing.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService resolves remote request pacing from settings and environment"`

#### Test case: LocalLLM sanitizer keeps labeled multi-line replies intact
Purpose: Preserve valid labeled category/subcategory responses while removing unrelated text.
Setup: Provide a multi-line response with category and subcategory labels.
Procedure: Run the local LLM response sanitizer.
Expected outcome: The labeled category/subcategory answer remains parseable.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer keeps labeled multi-line replies intact"`

#### Test case: LocalLLM sanitizer prefers the last inline pair
Purpose: Handle model responses that include multiple inline category pairs.
Setup: Provide a response with more than one candidate pair.
Procedure: Run the sanitizer.
Expected outcome: The last inline pair is retained for parsing.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer prefers the last inline pair"`

#### Test case: LocalLLM sanitizer strips rationale and natural language lead-ins
Purpose: Remove explanatory lead-in text before category labels.
Setup: Provide a response with natural-language rationale plus a valid pair.
Procedure: Run the sanitizer.
Expected outcome: The resulting text contains only the parseable category/subcategory answer.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer strips rationale and natural language lead-ins"`

#### Test case: LocalLLM sanitizer ignores trailing note lines
Purpose: Remove extra notes after a valid category response.
Setup: Provide a valid response followed by a note.
Procedure: Run the sanitizer.
Expected outcome: The trailing note is omitted.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer ignores trailing note lines"`

#### Test case: LocalLLM sanitizer strips translated parenthetical glosses
Purpose: Keep canonical labels clean when the model adds translated explanations in parentheses.
Setup: Provide category labels with parenthetical glosses.
Procedure: Run the sanitizer.
Expected outcome: Parenthetical glosses are removed from the parseable answer.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer strips translated parenthetical glosses"`

#### Test case: LocalLLM sanitizer strips inline subcategory label artifacts from category values
Purpose: Prevent duplicated label artifacts from contaminating category values.
Setup: Provide a response where `Subcategory:` appears inline after the category value.
Procedure: Run the sanitizer.
Expected outcome: The category value excludes the inline subcategory label artifact.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer strips inline subcategory label artifacts from category values"`

#### Test case: LocalLLM sanitizer strips spaced inline subcategory artifacts from category values
Purpose: Prevent whitespace variants such as `Documents , subcategory ...` from contaminating category values.
Setup: Provide a local-model response with a space before the comma and an inline `subcategory` label.
Procedure: Run the sanitizer.
Expected outcome: The category value is trimmed back to the clean main category.
Run: `./build-tests/ai_file_sorter_tests "LocalLLM sanitizer strips spaced inline subcategory artifacts from category values"`

#### Test case: CategorizationService parses category output without spaced colon delimiters
Purpose: Ensure category parsing accepts compact `Category:Subcategory` output.
Setup: Use a fixed LLM stub response `Documents:Invoices`.
Procedure: Run `categorize_entries` for one file entry.
Expected outcome: Parsed category is `Documents` and parsed subcategory is `Invoices`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService parses category output without spaced colon delimiters"`

#### Test case: CategorizationService parses labeled category and subcategory lines
Purpose: Ensure category parsing accepts labeled multiline output.
Setup: Use a fixed LLM stub response with `Category: ...` and `Subcategory: ...` lines.
Procedure: Run `categorize_entries` for one file entry.
Expected outcome: Parsed labels match the provided category and subcategory values.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService parses labeled category and subcategory lines"`

#### Test case: CategorizationService extracts the trailing pair from verbose responses
Purpose: Recover the final category/subcategory pair when the model includes verbose text first.
Setup: Provide a verbose response ending with a valid pair.
Procedure: Run categorization and parse the result.
Expected outcome: The trailing valid pair is used.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService extracts the trailing pair from verbose responses"`

#### Test case: CategorizationService prefers the final pair when the model echoes examples
Purpose: Ignore echoed examples before the model's final answer.
Setup: Provide a response containing example pairs followed by a final pair.
Procedure: Run categorization and parse the result.
Expected outcome: The final answer pair is selected.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService prefers the final pair when the model echoes examples"`

#### Test case: CategorizationService strips rationale from subcategory text
Purpose: Clean subcategory values when a model appends explanatory rationale.
Setup: Provide a subcategory answer followed by rationale text.
Procedure: Run categorization and parse the result.
Expected outcome: The parsed subcategory excludes the rationale.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService strips rationale from subcategory text"`

#### Test case: CategorizationService extracts a short category from natural language lead-ins
Purpose: Accept concise category answers buried in natural-language lead-ins.
Setup: Provide a response with prose followed by a short category/subcategory pair.
Procedure: Run categorization and parse the result.
Expected outcome: The short category/subcategory pair is extracted.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService extracts a short category from natural language lead-ins"`

#### Test case: CategorizationService ignores trailing note lines after a valid answer
Purpose: Avoid adding model notes to parsed labels.
Setup: Provide a valid category/subcategory answer followed by note lines.
Procedure: Run categorization and parse the result.
Expected outcome: The parsed labels exclude trailing notes.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService ignores trailing note lines after a valid answer"`

#### Test case: CategorizationService progress shows current and categorization paths
Purpose: Ensure progress messages identify both the original path and categorization target.
Setup: Run categorization with a progress callback.
Procedure: Capture progress messages emitted for a file.
Expected outcome: The messages include the current file path and categorization path context.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService progress shows current and categorization paths"`

#### Test case: CategorizationService routes into existing folder-tree targets
Purpose: Verify the service-level existing-folder sorting mode first resolves semantic labels, then attaches explicit target-folder metadata.
Setup: Create a target root with an existing nested destination folder and configure `ExistingFolderTree` mode.
Procedure: Categorize one file using an LLM stub that returns semantic labels followed by target-folder JSON.
Expected outcome: The categorized result preserves semantic category labels, records folder-tree mode, resolves the existing target path with catalog casing, and includes semantic labels plus folder candidates in the routing prompt context.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService routes into existing folder-tree targets"`

#### Test case: CategorizationService accepts suggested folder-tree targets when enabled
Purpose: Ensure the existing-folder sorting mode can accept a newly suggested semantic folder instead of forcing a generic fallback.
Setup: Create a target root with image, archive, and unsorted fallback folders but no document destination, then enable `SuggestNewFolders`.
Procedure: Categorize one document using an LLM stub that returns semantic labels followed by a JSON new-folder selection.
Expected outcome: The service records the model-selected `Documents/Invoices` as a suggested new folder. The target is marked as not existing yet and persisted separately from the semantic cache.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService accepts suggested folder-tree targets when enabled"`

#### Test case: CategorizationService uses deterministic structure pattern for new folder routes
Purpose: Ensure existing-folder sorting preserves coherent numbering after comparing suitable existing destinations.
Setup: Create a Johnny.Decimal-like tree with a numbered `20-29 Work` parent and enable new-folder suggestions.
Procedure: Categorize one file using an LLM stub that returns `Work / Proposals` labels followed by a new-folder path under `20-29 Work` with an occupied prefix.
Expected outcome: The service preserves the model's chosen parent and human label, allocating the first free numeric prefix without creating a directory.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService uses deterministic structure pattern for new folder routes"`

#### Test case: CategorizationService sends detected custom folder conventions to routing LLM
Purpose: Ensure weaker custom prefix conventions are passed to the LLM instead of blindly creating plain semantic folders.
Setup: Create a destination tree with alphabetic-code top-level folders and enable new-folder suggestions.
Procedure: Categorize one file using an LLM stub that returns semantic labels, then a convention-preserving target-folder JSON response.
Expected outcome: The service performs a routing LLM call, includes detected convention guidance in the routing prompt, and accepts the suggested coded target path.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService sends detected custom folder conventions to routing LLM"`

#### Test case: CategorizationService scans destination root for existing folder-tree targets
Purpose: Ensure existing-folder sorting catalogs are built from the selected destination root, not necessarily the analyzed folder.
Setup: Create separate source and destination folders, with the folder tree only under the destination root.
Procedure: Categorize one source file using an LLM stub that returns semantic labels followed by a folder from the destination tree.
Expected outcome: The categorized result preserves semantic labels, resolves the destination-tree folder, and the routing prompt context includes that destination folder candidate.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService scans destination root for existing folder-tree targets"`

#### Test case: Document prompt helpers use the suggested filename for categorization
Purpose: Ensure document prompts prefer the AI-suggested filename when present.
Setup: Provide an original filename and a suggested filename.
Procedure: Resolve the document prompt name through the helper.
Expected outcome: The suggested filename is used.
Run: `./build-tests/ai_file_sorter_tests "Document prompt helpers use the suggested filename for categorization"`

#### Test case: Document prompt path uses the suggested filename and preserves summaries
Purpose: Ensure document prompt paths combine suggested filenames with extracted summaries.
Setup: Provide a document path, suggested filename, and summary text.
Procedure: Build the document prompt path through the test access helper.
Expected outcome: The prompt path uses the suggested filename and retains the summary payload.
Run: `./build-tests/ai_file_sorter_tests "Document prompt path uses the suggested filename and preserves summaries"`

#### Test case: Image prompt path uses the suggested filename and preserves descriptions
Purpose: Ensure image categorization prompts use the suggested filename while preserving the visual description payload.
Setup: Create a temporary image path, a suggested filename, and a sample visual description.
Procedure: Build the image prompt path through the test access helper.
Expected outcome: The generated prompt path starts with the suggested filename path, includes the `Image description:` suffix, and omits the legacy filename.
Run: `./build-tests/ai_file_sorter_tests "Image prompt path uses the suggested filename and preserves descriptions"`

#### Test case: CategorizationService passes image descriptions through prompt overrides
Purpose: Verify that image prompt overrides forward the visual description payload to the categorization LLM.
Setup: Create a categorization service with a prompt-capturing LLM stub, then prepare an image entry with a suggested filename and generated image prompt path.
Procedure: Run `categorize_entries` with a prompt override and inspect both the captured path and context passed to the LLM.
Expected outcome: The path contains the suggested filename without embedded description lines; the separate primary-evidence context contains the complete `Image description:` section.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService passes image descriptions through prompt overrides"`

#### Test case: CategorizationService preserves analysis context for learned behavior capture
Purpose: Carry document summary or image description text through categorization so approved review mappings can store richer learning context.
Setup: Build a document prompt path containing a summary and categorize with a stub model.
Procedure: Inspect the resulting `CategorizedFile`.
Expected outcome: The categorized file exposes the extracted analysis context for later storage by the review dialog.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves analysis context for learned behavior capture"`

#### Test case: CategorizationService adds stable guidance for supported document prompts
Purpose: Ensure both analyzable and legacy Office document prompts receive shared document-specific guidance and the bounded document main-category candidate list before the LLM runs.
Setup: Enable `More consistent`, build a document prompt path for a representative `.pdf` file with a summary, and use a plain path for a representative legacy `.doc` file.
Procedure: Generate the combined prompt context through the categorization service test access layer for both files.
Expected outcome: Both contexts include document guidance that emphasizes stable main categories and subject-focused subcategories, plus the ordered `Documents`/`Presentations`/`Spreadsheets`/`Data Exports`/`Configs` main-category list.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService adds stable guidance for supported document prompts"`

#### Test case: CategorizationService relaxes document family guidance in more refined mode
Purpose: Ensure `More refined` document prompts stop injecting the fixed stable-document main-category list.
Setup: Build a summarized `.pdf` document prompt path with default `More refined` settings.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The context includes `Sorting style: More refined`, encourages the most semantically accurate document category, and omits the ordered stable document main-category list.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService relaxes document family guidance in more refined mode"`

#### Test case: CategorizationService normalizes supported document main categories to stable buckets
Purpose: Prevent supported document files from fragmenting across topical main categories such as `Security`, `Marketing`, or `Computing`.
Setup: Enable `More consistent`, then prepare representative `.pdf`, `.pptx`, `.xlsx`, `.csv`, `.conf`, `.doc`, `.xls`, and `.ppt` prompt overrides with stubbed LLM responses that use unstable topical main categories.
Procedure: Categorize each entry through the service and inspect the canonical result.
Expected outcome: The final main categories normalize to the bounded set `Documents`, `Presentations`, `Spreadsheets`, `Data Exports`, and `Configs` while preserving the subject matter in the subcategory.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService normalizes supported document main categories to stable buckets"`

#### Test case: CategorizationService preserves topic-specific document main categories in more refined mode
Purpose: Let `More refined` keep a semantically specific document main category when the model returns one.
Setup: Build a summarized `.pdf` prompt override with default `More refined` settings and use a stubbed response such as `Security : PCI DSS`.
Procedure: Categorize the entry through the service and inspect the canonical result.
Expected outcome: The final category remains `Security` with subcategory `PCI DSS` instead of being remapped into `Documents`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves topic-specific document main categories in more refined mode"`

#### Test case: CategorizationService preserves explicit whitelist document main categories
Purpose: Avoid breaking workflows where a document whitelist intentionally uses subject-specific main categories.
Setup: Enable a whitelist whose allowed main categories include `Contracts`, then prepare a summarized `.pdf` prompt override and a matching stub response.
Procedure: Categorize the entry through the service.
Expected outcome: The whitelist-approved `Contracts` main category is preserved instead of being normalized back to `Documents`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves explicit whitelist document main categories"`

#### Test case: CategorizationService adds stable guidance for supported image prompts
Purpose: Ensure supported image files receive shared image-specific guidance and an `Images`-only main-category candidate list before the LLM runs, even without a generated visual description payload.
Setup: Enable `More consistent` and build a plain prompt path for a representative `.jpg` file.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The context includes image guidance that keeps `Images` as the main category and pushes the depicted subject into the subcategory.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService adds stable guidance for supported image prompts"`

#### Test case: CategorizationService relaxes image family guidance in more refined mode
Purpose: Ensure `More refined` image prompts stop injecting the fixed `Images`-only main-category list.
Setup: Build a representative `.jpg` prompt path with default `More refined` settings.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The context includes `Sorting style: More refined`, allows a more semantically specific image main category when useful, and omits the `Images`-only main-category list.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService relaxes image family guidance in more refined mode"`

#### Test case: CategorizationService leaves generic software-like prompts unscaffolded without whitelist
Purpose: Keep non-document, non-image prompts close to the older minimal prompt style when no whitelist is active.
Setup: Build a prompt context for a representative `.exe` file with default settings.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The combined context is empty, meaning no extra software-family scaffolding was injected.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService leaves generic software-like prompts unscaffolded without whitelist"`

#### Test case: CategorizationService adds artifact guidance for software-like prompts only when whitelist mode is active
Purpose: Preserve targeted artifact guidance for installer/software files when whitelist mode is enabled.
Setup: Enable a whitelist with software-family categories and build a prompt context for a representative `.exe` file.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The context includes the software/archive artifact guidance plus whitelist-driven allowed main categories, and uses the clearer `Installer Tools` label.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService adds artifact guidance for software-like prompts only when whitelist mode is active"`

#### Test case: CategorizationService structurally canonicalizes artifact family labels without semantic remapping
Purpose: Keep only structural cleanup for artifact files, such as singular/plural main-category canonicalization and repeated-family fallback to `General`.
Setup: Prepare representative `.exe` files and stub LLM responses that use broad family labels like `Installer`, `Driver`, and `Operating Systems`.
Procedure: Categorize each entry through the service and inspect the canonical result.
Expected outcome: The service canonicalizes broad family labels structurally, but does not remap specific artifact semantics into different main categories.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService structurally canonicalizes artifact family labels without semantic remapping"`

#### Test case: CategorizationService preserves non-family artifact semantics from the model output
Purpose: Avoid post-processing that rewrites specific software/archive semantics into different categories after the model reply is parsed.
Setup: Prepare representative `.zip` files and stub LLM responses that use specific non-family categories such as `Database Management Tools`, `System Utilities`, and `Analytics`.
Procedure: Categorize each entry through the service and inspect the canonical result.
Expected outcome: The final categories preserve those non-family labels, while broad family labels like `Archive` are still canonicalized structurally.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves non-family artifact semantics from the model output"`

#### Test case: CategorizationService falls back to General when a broad family subcategory repeats the category
Purpose: Prefer a usable `Category / General` result over dropping the categorization when the model repeats a broad family label in both positions.
Setup: Prepare a representative audio file and use an LLM stub that returns `Audio : Audio`.
Procedure: Categorize the file through the service.
Expected outcome: The final category/subcategory becomes `Audio / General` instead of an uncategorized fallback.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService falls back to General when a broad family subcategory repeats the category"`

#### Test case: CategorizationService preserves explicit whitelist software-like main categories
Purpose: Avoid overriding user-curated whitelist mains for software-like or archive-like files.
Setup: Enable a whitelist with a non-family category such as `Utilities`, then prepare a representative software/archive file and matching stub response.
Procedure: Categorize the entry through the service.
Expected outcome: The whitelist-approved main category is preserved instead of being normalized back into the bounded software/archive family.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves explicit whitelist software-like main categories"`

#### Test case: CategorizationService leaves unknown generic prompts unscaffolded without whitelist
Purpose: Keep unknown-extension generic files on the minimal prompt path when no specialized image/document guidance applies.
Setup: Build a prompt context for a representative unknown-extension file.
Procedure: Generate the combined prompt context through the categorization service test access layer.
Expected outcome: The combined context is empty, meaning the service did not inject fallback category scaffolding.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService leaves unknown generic prompts unscaffolded without whitelist"`

#### Test case: CategorizationService uses one-shot categorization prompts for document files
Purpose: Keep document categorization on the simpler single-pass prompt path while preserving the newer main-category guidance and normalization afterward.
Setup: Enable `More consistent`, then prepare a summarized `.pdf` prompt override and a prompt-capturing LLM stub that returns `Documents : PCI DSS`.
Procedure: Categorize the file through the service and inspect the captured categorization path and combined context.
Expected outcome: The service performs one categorization call, the document summary is passed in the primary-evidence context rather than the path field, the combined context still includes document guidance plus allowed main categories, and no split-pass-only subcategory prompt text is present.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService uses one-shot categorization prompts for document files"`

#### Test case: CategorizationService normalizes supported image main categories to Images
Purpose: Prevent supported image files from fragmenting across topical main categories such as `Wildlife`, `Paris_Skyline`, or screenshot subject headings.
Setup: Enable `More consistent`, then prepare representative `.png` and `.jpg` prompt overrides, with and without generated image descriptions, and stub LLM responses that use unstable topical main categories.
Procedure: Categorize each entry through the service and inspect the canonical result.
Expected outcome: The final main category normalizes to `Images` while preserving the depicted subject in the subcategory.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService normalizes supported image main categories to Images"`

#### Test case: CategorizationService preserves content-specific image main categories in more refined mode
Purpose: Let `More refined` keep a semantically specific image main category when the model returns one.
Setup: Build a rich `.jpg` image prompt override with default `More refined` settings and use a stubbed response such as `Wildlife : Lions`.
Procedure: Categorize the entry through the service and inspect the canonical result.
Expected outcome: The final category remains `Wildlife` with subcategory `Lions` instead of being remapped into `Images`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves content-specific image main categories in more refined mode"`

#### Test case: CategorizationService preserves explicit whitelist image main categories when Images is disallowed
Purpose: Avoid breaking image whitelists that intentionally exclude `Images` as an allowed main category.
Setup: Enable a whitelist whose allowed main categories exclude `Images`, then prepare a rich image prompt override and a matching stub response.
Procedure: Categorize the entry through the service.
Expected outcome: The whitelist-approved non-`Images` main category is preserved instead of being normalized to `Images`.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService preserves explicit whitelist image main categories when Images is disallowed"`

#### Test case: CategorizationService adds subject-focused guidance for screenshot-like image prompts
Purpose: Improve categorization prompts for screenshots and UI-like image descriptions.
Setup: Build an image prompt path from a screenshot-like visual description.
Procedure: Generate the categorization prompt.
Expected outcome: The prompt includes stable `Images` main-category guidance and subject-focused guidance for screenshot-like content.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService adds subject-focused guidance for screenshot-like image prompts"`

#### Test case: CategorizationService skips extension-only consistency hints for rich image prompts
Purpose: Avoid weak extension-only hints when image descriptions already provide rich visual context.
Setup: Build a rich image prompt and consistency hints based only on extension.
Procedure: Generate categorization guidance.
Expected outcome: Extension-only hints are omitted for the rich image prompt.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService skips extension-only consistency hints for rich image prompts"`

#### Test case: CategorizationService stores canonical English labels and persists translated taxonomy labels
Purpose: Preserve canonical taxonomy storage while displaying translated labels.
Setup: Categorize with a non-English category language.
Procedure: Store and reload the categorization result.
Expected outcome: Canonical English labels are stored, and translated taxonomy labels are persisted for display.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService stores canonical English labels and persists translated taxonomy labels"`

#### Test case: CategorizationService strips inline subcategory artifacts from translated category labels
Purpose: Ensure translated category labels do not keep malformed inline `subcategory` artifacts returned by the LLM.
Setup: Categorize canonically in English, then return a French translation JSON object whose category value contains `, subcategory ...`.
Procedure: Categorize and inspect the persisted category translation.
Expected outcome: The displayed and persisted translated category is clean, while the translated subcategory remains specific.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService strips inline subcategory artifacts from translated category labels"`

#### Test case: CategorizationService strips inline subcategory label artifacts when parsing service output
Purpose: Ensure service-level parsing removes inline `Subcategory:` artifacts from category text.
Setup: Provide categorization output with inline label artifacts.
Procedure: Run service parsing.
Expected outcome: Parsed category and subcategory values are clean.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService strips inline subcategory label artifacts when parsing service output"`

### `tests/unit/test_cache_interactions.cpp`

#### Test case: CategorizationService uses cached categorization without calling LLM
Purpose: Ensure cached category/subcategory rows are returned without invoking the LLM.
Setup: Seed the database with a resolved category for a file entry and prepare a counting LLM stub.
Procedure: Call `categorize_entries` for that file.
Expected outcome: The cached category is returned and the LLM call counter stays at zero.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService uses cached categorization without calling LLM"`

#### Test case: CategorizationService reuses native Unicode cache entries without extra LLM calls
Purpose: Verify equivalent macOS folder and filename spellings reuse the cached categorization before model inference.
Setup: Seed a composed Unicode cache entry and create the corresponding decomposed filename, with a counting LLM stub.
Procedure: Categorize the scanned file and load its directory cache.
Expected outcome: On macOS the cached labels are reused with zero LLM calls and the scanned filename is preserved. Other platforms invoke the LLM for the distinct filename.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService reuses native Unicode cache entries without extra LLM calls"`

#### Test case: CategorizationService uses cached folder-tree target without calling LLM
Purpose: Ensure existing-folder sorting mode can reuse cached semantic labels and a cached routing decision without invoking the LLM.
Setup: Seed the database with semantic labels plus a matching `folder_tree_routing` row and create the corresponding destination folder.
Procedure: Call `categorize_entries` in `ExistingFolderTree` mode for that file.
Expected outcome: The cached target folder is returned with folder-tree metadata intact and the LLM call counter stays at zero.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService uses cached folder-tree target without calling LLM"`

#### Test case: CategorizationService honors model-selected new folders despite semantic cache
Purpose: Ensure cached preliminary labels do not replace the model's destination decision.
Setup: Seed semantic `Documents / Invoices` labels, configure existing-folder sorting with new-folder suggestions enabled, and create only unrelated fallback folders.
Procedure: Call `categorize_entries` for the cached file.
Expected outcome: The existing-folder selection LLM is called once and its `Documents/Invoices` proposal is preserved as a suggested new folder.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService honors model-selected new folders despite semantic cache"`

#### Test case: CategorizationService falls back to LLM when cache is empty
Purpose: Validate cache fallback to LLM and persistence of returned category values.
Setup: Seed an empty cache record for a file and prepare a counting LLM stub with a valid label response.
Procedure: Call `categorize_entries` for that file and then read the DB row.
Expected outcome: The LLM is called once and the resulting category/subcategory are written back to cache.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService falls back to LLM when cache is empty"`

#### Test case: CategorizationService loads cached entries recursively for analysis
Purpose: Confirm recursive cache loading obeys the `include_subdirectories` setting.
Setup: Seed one cached row at root level and one in a child path.
Procedure: Call `load_cached_entries` with recursion off, then on.
Expected outcome: Non-recursive mode returns only root rows; recursive mode returns both rows.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService loads cached entries recursively for analysis"`

#### Test case: ResultsCoordinator respects full-path cache keys for recursive scans
Purpose: Ensure recursive scans treat same-name files in different folders as distinct when using full-path cache keys.
Setup: Create duplicate filenames at root and nested paths, then seed cache keys by full path.
Procedure: Compute uncached entries via `find_files_to_categorize`.
Expected outcome: Only the truly uncached nested path remains in the result set.
Run: `./build-tests/ai_file_sorter_tests "ResultsCoordinator respects full-path cache keys for recursive scans"`

#### Test case: ResultsCoordinator matches Unicode cache names for cloud filesystem providers
Purpose: Ensure cloud-synced local folders use the native filesystem's Unicode comparison rules when matching cached names.
Setup: Create decomposed Unicode filenames at root and nested paths, cache the composed root filename, and use Dropbox, pCloud, a custom compatibility provider, and the OneDrive detector fallback.
Procedure: Match cached entries for both flat and recursive scans.
Expected outcome: On macOS the cached root file matches while the nested file remains uncached, and original scanned filenames are preserved. Other platforms retain literal filename comparison.
Run: `./build-tests/ai_file_sorter_tests "ResultsCoordinator matches Unicode cache names for cloud filesystem providers"`

#### Test case: ResultsCoordinator preserves literal Unicode identity for external providers
Purpose: Verify external providers retain their own filename identity when the active provider changes.
Setup: Prepare composed and decomposed Unicode cache entries and a coordinator initially bound to a cloud compatibility provider.
Procedure: Rebind to an external-process provider, extract filename and full-path keys, then switch back to the cloud provider.
Expected outcome: External keys remain distinct; switching back restores the platform's local comparison rules without launching an external process.
Run: `./build-tests/ai_file_sorter_tests "ResultsCoordinator preserves literal Unicode identity for external providers"`

#### Test case: CategorizationService invokes completion callback per entry
Purpose: Verify per-entry completion notifications fire for categorization progress tracking.
Setup: Prepare multiple file entries and callbacks that count queued/completed events.
Procedure: Run `categorize_entries` and capture callback counters.
Expected outcome: Queue and completion callbacks are each invoked once per processed entry.
Run: `./build-tests/ai_file_sorter_tests "CategorizationService invokes completion callback per entry"`

#### Test case: DocumentTextAnalyzer handles UTF-8 filenames
Purpose: Verify document-analysis prompts and rename suggestions preserve UTF-8 content.
Setup: Create a text document whose source filename contains mixed Japanese and Korean text, and use a prompt-capturing LLM stub that returns a Korean filename suggestion.
Procedure: Analyze the document and inspect both the captured prompt text and the suggested filename.
Expected outcome: The prompt includes the UTF-8 source filename intact, and the suggested filename preserves the UTF-8 rename result with its original extension.
Run: `./build-tests/ai_file_sorter_tests "DocumentTextAnalyzer handles UTF-8 filenames"`

#### Test case: StoragePluginManager keeps legacy compatibility installations manageable without advertising them
Purpose: Avoid offering the old compatibility bundle beside Cloud Folder Tools in commercial builds while retaining existing installs and repository-build behavior.
Setup: Use an isolated storage-plugin profile and the compiled plugin build policy.
Procedure: Inspect a fresh catalog, install the legacy bundle, reload its saved state, resolve its Dropbox/pCloud providers, and uninstall it.
Expected outcome: Commercial fresh profiles offer Cloud Folder Tools without the legacy row; installed compatibility bundles remain visible and functional until uninstalled. Repository builds continue to offer the compatibility bundle.
Run: `./build-tests/ai_file_sorter_tests "[storage-catalog]"`

#### Test case: StoragePluginManager installs .aifsplugin archives with manifest and assets
Purpose: Verify signed storage `.aifsplugin` archives can install an external-process connector and register its provider.
Setup: Build a signed mock storage package containing `manifest.json`, signature metadata, and the connector stub.
Procedure: Install the archive, load the installed manifest, and resolve a mock cloud folder through the plugin-backed provider.
Expected outcome: Install succeeds, the signer key id is persisted, the connector entry point is materialized under the managed package directory, and the provider handles the mock folder.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager installs .aifsplugin archives with manifest and assets"`

#### Test case: StoragePluginManager selects signed runtime-specific storage package paths and entitlement metadata
Purpose: Verify signed storage package manifests can carry runtime-specific connector paths and commercial metadata.
Setup: Build a signed mock storage package whose manifest uses a `runtimes` entry for the current platform/architecture and includes entitlement metadata.
Procedure: Install the archive and inspect the installed manifest.
Expected outcome: The current runtime entry point is selected, the package signer key id is preserved, and `license_required`, `product_id`, and `purchase_url` survive install.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager selects signed runtime-specific storage package paths and entitlement metadata"`

#### Test case: StoragePluginManager rejects unsigned and tampered storage plugin archives
Purpose: Ensure storage package trust depends on a valid signature and matching signed file hashes.
Setup: Create unsigned, manifest-tampered, payload-tampered, and unknown-key storage archives.
Procedure: Attempt to install each archive with only the test public key trusted.
Expected outcome: Every invalid archive is rejected with a signature, hash, or untrusted-key error.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager rejects unsigned and tampered storage plugin archives"`

#### Test case: StoragePluginManager rejects unsafe storage plugin archive paths
Purpose: Prevent signed manifests from materializing entry points or package assets outside the archive root.
Setup: Build a signed archive whose manifest uses a traversal entry point path.
Procedure: Attempt to install the archive.
Expected outcome: Install is rejected before any plugin is installed.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager rejects unsafe storage plugin archive paths"`

#### Test case: StoragePluginManager rejects signed storage plugin archives with missing entry points
Purpose: Verify a signed manifest cannot install if its connector executable is absent.
Setup: Build a signed storage package containing only the manifest and signature metadata.
Procedure: Attempt to install the archive.
Expected outcome: Install fails with a missing entry point error.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager rejects signed storage plugin archives with missing entry points"`

#### Test case: StoragePluginManager refreshes available plugins from a remote catalog
Purpose: Confirm remote catalog refresh merges plugin metadata for the current runtime.
Setup: Point the manager at a mock remote catalog URL with a runtime-matching plugin manifest.
Procedure: Call `refresh_remote_catalog` and inspect the available plugin list afterward.
Expected outcome: The refreshed catalog entry appears in the available plugin list and is eligible for install/update checks.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager refreshes available plugins from a remote catalog"`

#### Test case: StoragePluginManager reports when a remote catalog lacks a matching runtime
Purpose: Ensure remote update checks fail with a precise runtime-mismatch message instead of a generic fetch failure.
Setup: Point the manager at a mock remote catalog URL whose only plugin entry targets a different platform and architecture.
Procedure: Call `refresh_remote_catalog` and capture the returned error string.
Expected outcome: Refresh fails and reports that the catalog does not contain any entries for the current runtime.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager reports when a remote catalog lacks a matching runtime"`

#### Test case: StoragePluginManager installs catalog plugins on demand
Purpose: Verify remote catalog entries can be downloaded and installed when the user selects them.
Setup: Provide a mock catalog entry plus mock remote manifest and archive downloads.
Procedure: Call `install` for the catalog-delivered plugin id.
Expected outcome: The plugin installs successfully and its managed manifest/package artifacts are written to disk.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager installs catalog plugins on demand"`

#### Test case: UndoManager rejects external-process restores when revision metadata changed
Purpose: Verify host undo safety still works when metadata comes from an external-process storage connector.
Setup: Install a signed mock storage package and move a file through the external connector.
Procedure: Try undo after a same-length edit, with an unavailable revision, and with the recorded revision intact.
Expected outcome: Undo skips changed and unverifiable revisions and restores the file with the recorded revision.
Run: `./build-tests/ai_file_sorter_tests "UndoManager rejects external-process restores when revision metadata changed"`

#### Test case: External storage listings preserve project protection and scan errors
Purpose: Verify external listings respect built-in project protections and propagate enumeration failures.
Setup: Create a fixture with a nested Git repository, a Python project, and an empty directory.
Procedure: List the fixture recursively, scan the protected repository and empty root directly, and submit invalid roots.
Expected outcome: Project trees are excluded, the empty directory returns an empty list, and invalid roots report the connector error.
Run: `./build-tests/ai_file_sorter_tests "External storage listings preserve project protection and scan errors"`

#### Test case: External storage undo verifies contents after hydration changes metadata
Purpose: Verify that undo uses the content revision captured from a supporting connector.
Procedure: Save a move with a content revision and try undo after metadata changes, a same-length edit with the original timestamp, an unavailable file, or a switch to a legacy connector.
Expected outcome: Undo restores the unchanged contents after metadata changes and skips the edit and both unverifiable cases.
Run: `./build-tests/ai_file_sorter_tests "External storage undo verifies contents after hydration changes metadata"`

#### Provider selection regression tests

- `StorageProviderRegistry prefers available providers when confidence ties`
  checks both registration orders and agreement between detection and runtime
  resolution for an installed provider with the same confidence as its detector.
- `StorageProviderRegistry preserves confidence priority over availability`
  checks that higher-confidence matches win and unmatched providers are ignored.

Run the selection checks and legacy OneDrive connector case with the `[storage-registry]` Catch2 filter.

#### Test case: StorageProviderRegistry resolves installed OneDrive external connector
Purpose: Preserve compatibility with earlier signed OneDrive packages that used an external connector.
Setup: Install a signed test package for `onedrive_storage_support` that points at the generic external-process stub.
Procedure: Detect a OneDrive-root path, resolve the runtime provider, and request a preflight and move for a locked file.
Expected outcome: At equal confidence the installed external connector wins over the installation detector, agrees with runtime resolution, and reports the retryable lock for both requests.
Run: `./build-tests/ai_file_sorter_tests "StorageProviderRegistry resolves installed OneDrive external connector"`

#### Test case: StoragePluginDialog activates Cloud Folder Tools before installation
Purpose: Verify that users can enter a license for Cloud Folder Tools and install it from the app.
Setup: Serve test license responses on loopback and provide a signed test package through a mock catalog.
Procedure: Inspect `Get It`, submit an invalid key, retry with a valid key, and click `Install`.
Expected outcome: The purchase button is available before activation. Rejection leaves activation available and installation disabled. A valid signed receipt unlocks the selected plugin, enables installation, and changes the purchase button to `Read more` before and after installation.
Run: `./build-tests/ai_file_sorter_tests "[plugin-activation]"`

#### Test case: StoragePluginManager activates a signed declarative OneDrive package
Purpose: Verify signature and entitlement checks for the in-app OneDrive provider.
Procedure: Install a manifest-only package with a valid test receipt, reload it, and try extra payload files and a replacement archive without a signature.
Expected outcome: Only the valid package activates the in-app provider, and the installed files consist of the signed archive.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginManager activates a signed declarative OneDrive package"`

### `tests/unit/test_onedrive_storage_provider.cpp`

Purpose: Exercise the built-in OneDrive provider and its native platform helpers.
Coverage: Authoritative root detection, hydration and lock handling, scan filters, project protection, move and undo, and native file IDs and revision checks. macOS cases use File Provider metadata fixtures and native coordinated moves. Windows cases use sharing locks and a temporary Cloud Files sync root.
Run: `./build-tests/ai_file_sorter_tests "[onedrive]"`

#### Dropbox provider tests

The Dropbox tests cover verified root detection, the online-only move guard,
client metadata and conflicted copies, and content-based undo. The signed
archive test also checks that native Dropbox and the compatibility provider
can coexist. Run `./build-tests/ai_file_sorter_tests "[dropbox],[onedrive]"`.


Windows cross-drive cases use `AIFS_TEST_CROSS_VOLUME_DIR` to select a writable
directory on a different volume from the system temporary directory. They create
and remove isolated temporary folders on both volumes. With the variable unset,
these cases are skipped.

- `Dropbox Windows moves files and folders across drives and supports persisted undo`
  checks Unicode paths, nested, hidden and empty entries, preserved write times,
  destination metadata and content fingerprints, and undo through `UndoManager`.
- `Dropbox Windows cross-drive folders preserve blocked descendants` checks that
  online-only entries, client metadata, conflicted copies and sharing locks
  preserve the source tree and leave no published destination or staging files.
- `Dropbox Windows cross-drive folders retry temporary source removal locks`
  checks temporary source locks and preserves files added during the cleanup retry.
- `Dropbox Windows cross-drive folders retry temporary publication locks`
  checks publication locks and preserves source contents changed during the publication retry.
- `LocalFileTransfer preserves source when publication fails`
  checks source preservation and staging cleanup after a permanent publication error.
- `Dropbox Windows file copier preserves unavailable sources` checks that files
  dehydrated or locked after the initial preflight cannot be copied.
- `LocalFileTransfer validates every copied entry before publishing` checks nested
  policy rejection and staging cleanup.
- `LocalFileTransfer cleans staging when its file copier fails` checks partial
  file-copy cleanup while preserving the source.

Run these cases with the `[dropbox],[onedrive],[local-fs]` Catch2 filter.

### `tests/unit/test_dropbox_linux.cpp`

Linux fixtures exercise the native Dropbox provider without a running Dropbox
client or network access:

- `Dropbox Linux detects configured roots with case and symlink boundaries`
  checks personal/business roots from `info.json`, relocated Unicode paths,
  aliases, symlink escapes, case differences and similarly prefixed siblings.
- `Dropbox Linux rejects missing and invalid root configuration` checks invalid
  JSON, relative paths, missing roots, filesystem roots and non-directory roots.
- `Dropbox Linux resolves native plugin detection before and after installation`
  checks the default `~/.dropbox/info.json` lookup, installation detector,
  bundle registration, native provider selection and Linux capabilities/catalog.
- `Dropbox Linux moves preserve identity and guard undo against changed contents`
  checks device/inode identity, content fingerprints, edits with restored write
  times, expected-metadata binding and persisted `UndoManager` restoration.
- `Dropbox Linux rejects links special files and destinations created after preflight`
  checks symlinks, FIFOs, aliases into client metadata and exclusive publication.
- `Dropbox Linux folder undo tolerates sync extended attributes` applies Dropbox's
  sync attribute after a move and verifies persisted undo still restores the
  directory, while actual directory entry changes continue to block undo.
- `Dropbox Linux moves files and folders across filesystems with persisted undo`
  checks Unicode, nested/hidden/empty entries, preserved write times, destination
  identities, staging cleanup and persisted undo for files and folders.
- `Dropbox Linux cross-filesystem copies preserve blocked descendants` checks
  client metadata, conflicts, symlinks and FIFOs without publishing a destination.
- `Dropbox Linux retains a complete copy when the source changes during transfer`
  verifies that cleanup preserves same-size concurrent edits and the completed
  destination even when the native revision repeats.

Cross-filesystem cases create isolated fixtures in the system temporary directory
and `/dev/shm`. They skip if `/dev/shm` is unavailable, unwritable or on the same
filesystem. Rebuild `ai_file_sorter_tests`, then run
`./build-tests/ai_file_sorter_tests "[dropbox],[onedrive],[local-fs],[storage-registry]"`.
The signed declarative package case above also runs on Linux and checks signature,
entitlement, platform restrictions and native/compatibility provider coexistence.

### `tests/unit/test_storage_plugin_conformance.cpp`

#### Test case: Storage plugin conformance harness validates the mock connector protocol
Purpose: Verify the external-process storage-plugin JSON protocol is enforced by a reusable connector harness instead of app-private C++ provider headers.
Setup: Build the mock storage connector executable and create a temporary fixture tree.
Procedure: Launch the connector for each v1 fixture request, validate response shape for the corresponding action, and assert basic fixture semantics for detection, listing, preflight, path existence, directory creation, move, and undo.
Expected outcome: The mock connector exposes `mockcloud`, returns conforming responses for every v1 action, and completes the fixture filesystem operations successfully.
Run: `./build-tests/ai_file_sorter_tests "Storage plugin conformance harness validates the mock connector protocol"`

### `tests/unit/test_main_app_storage_support.cpp`

#### Test case: MainApp resolves installable storage support when plugin is not installed
Purpose: Ensure detected cloud folders map to the correct installable plugin when support exists but is not installed yet.
Setup: Build `MainApp` with a clean config directory and synthesize Dropbox detection metadata.
Procedure: Resolve the storage-support state and plugin id via the test-access helpers.
Expected outcome: The state is `detected_but_plugin_not_installed` and the plugin id resolves to `cloud_storage_compat`.
Run: `./build-tests/ai_file_sorter_tests "MainApp resolves installable storage support when plugin is not installed"`

#### Test case: MainApp resolves plugin-backed storage support when plugin is installed
Purpose: Confirm detected cloud folders resolve to the installed plugin-backed mode when support is already present.
Setup: Install `cloud_storage_compat`, then build `MainApp` with Dropbox detection metadata.
Procedure: Resolve the storage-support state and plugin id via the test-access helpers.
Expected outcome: The state is `detected_and_supported_via_plugin` and the plugin id resolves to `cloud_storage_compat`.
Run: `./build-tests/ai_file_sorter_tests "MainApp resolves plugin-backed storage support when plugin is installed"`

#### Test case: MainApp resolves unsupported storage support when no plugin exists
Purpose: Distinguish cloud providers that are detected heuristically but have no matching plugin support.
Setup: Build `MainApp` and synthesize detection metadata for an unsupported provider such as Google Drive.
Procedure: Resolve the storage-support state and plugin id via the test-access helpers.
Expected outcome: The state is `detected_but_no_plugin_exists` and no plugin id is returned.
Run: `./build-tests/ai_file_sorter_tests "MainApp resolves unsupported storage support when no plugin exists"`

### `tests/unit/test_storage_plugin_dialog.cpp`

#### Test case: Plugin purchase buttons follow selection license and busy state
Purpose: Keep purchase and information links consistent in both plugin managers.
Setup: Create the shared purchase button with an HTTPS handler that records requests without opening a browser.
Procedure: Open a purchase link, disable the action while busy, switch to another plugin's information link, then clear the link. Also inspect storage management without a selected plugin.
Expected outcome: `Get It` uses the existing download icon and opens the selected URL. `Read more` opens the current information URL without that icon. Busy or empty selections cannot open a link; builds without commercial plugin actions hide and disable the button.
Run: `./build-tests/ai_file_sorter_tests "[plugin-purchase]"`

#### Test case: PluginsDialog preserves both manager layouts and closes from either tab
Purpose: Preserve the existing manager controls when embedding them in the shared dialog.
Setup: Create `PluginsDialog` with offscreen Qt.
Procedure: Inspect both manager views and their lists, switch tabs, then close each tab using its Close button or Escape.
Expected outcome: Both views are embedded in the same window, folder-structure management opens first, the existing four-column and two-column lists remain, and each close action dismisses the whole dialog.
Run: `./build-tests/ai_file_sorter_tests "PluginsDialog preserves both manager layouts and closes from either tab"`

#### Test case: PluginsDialog translates its title and both tabs
Purpose: Verify the shared dialog uses its bundled translation context.
Setup: Select French and construct `PluginsDialog`.
Procedure: Inspect the window title and both tab labels.
Expected outcome: The title and tab labels are translated into French. Bundled-catalog coverage also checks the new menu action and all three dialog labels in every interface language.
Run: `./build-tests/ai_file_sorter_tests "PluginsDialog translates its title and both tabs"`

#### Test case: StoragePluginDialog refreshes plugin metadata on open and shows update actions
Purpose: Ensure opening the plugin dialog refreshes remote metadata in the background and exposes per-plugin update actions.
Setup: Install a mock external-process plugin locally and provide a mock remote catalog entry advertising a newer version.
Procedure: Construct the dialog, pump events until the background refresh completes, and inspect the plugin list row.
Expected outcome: The installed plugin becomes updateable and its row shows an `Update` action button.
Run: `./build-tests/ai_file_sorter_tests "StoragePluginDialog refreshes plugin metadata on open and shows update actions"`

### Test infrastructure: `tests/unit/test_cli_reporter.cpp`

This file registers a Catch2 event listener that prints a one-line "[TEST]" banner for each test case as it begins. It does not define test cases itself, but it makes CLI output easier to follow during long runs.

#### Test case: Settings makes whole-folder sorting nonrecursive

Purpose: Verify directory sorting disables recursive scanning regardless of setter order, and conflicting legacy settings preserve directory sorting on reload.

Run: `./build-tests/ai_file_sorter_tests "Settings makes whole-folder sorting nonrecursive"`

#### Test case: Whole-folder sorting clears and disables recursive scanning

Purpose: Exercise the main window's actual controls: choosing Sort folders clears and disables Scan subfolders; unchecking it makes recursion available again. Programmatic conflicting checks do not clear folder sorting.

Run: `./build-tests/ai_file_sorter_tests "Whole-folder sorting clears and disables recursive scanning"`

#### Test case: HeadlessAnalysisWorkflowHost gives folder sorting priority over recursion

Purpose: Verify sorting preserves whole-folder targets over inherited, CLI, and explicit recursive-scanning requests. Explicit Rename clears folder sorting and honors recursion, including explicit false overriding a CLI request.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisWorkflowHost gives folder sorting priority over recursion"`

#### Test case: HeadlessAnalysisCommand sorts whole folders without analyzing their contents

Purpose: Verify folder candidates remain whole items despite conflicting recursion requests. A loopback text server receives only direct candidates; nested filenames and document contents are not sent for analysis. Review leaves files unchanged; apply moves the whole folder with its contents unchanged.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand sorts whole folders without analyzing their contents"`

#### Test case: HeadlessAnalysisCommand recursive Rename changes files and leaves folder names intact

Purpose: Verify recursive Rename discovers supported files in subfolders, renames them in place, and leaves folder names intact.

Run: `./build-tests/ai_file_sorter_tests "HeadlessAnalysisCommand recursive Rename changes files and leaves folder names intact"`

### Localization text validation

`localization_validation` is registered when the private localization helper is
available in the workspace. It runs `tests/test_localization_validation.py`
without network access; direct execution skips cleanly when the helper is absent.
It accepts valid accented text while rejecting mojibake, broken placeholders,
unreviewed English UI copies, and unchanged English Markdown. It also covers
repairing invalid finished translations with `--skip-existing`, missing translation
elements and source messages, obsolete messages, invalid plural forms, automatic
source refresh, response-index integrity, retaining valid repairs while rejecting
invalid provider output, and read-only checks that never load credentials or build a provider.
Run `ctest --test-dir build-tests -C Release -R "^localization_validation$" --output-on-failure`.

The native `[localization-gaps]` cases require translated template, plugin,
activation, cache, storage, model, and history labels in every non-English catalog.
French widget checks cover template names/descriptions, language-selector labels,
Johnny.Decimal tabs/placeholders, cache and storage dialogs, and model-artifact titles. They also verify that
canonical folder paths, backend IDs, and external or signed metadata remain unchanged.
Rebuild, then run `ai_file_sorter_tests "[localization-gaps]"`.

The `[release-notes]` native test checks the current release and preserves
coverage for the bundled notes for 2.0.0, 1.9.2, and 1.9.1. It checks the
localized notes to catch unexpected English fallback. `[help]` checks bundled
Quick Start content in the selected interface language.

### Windows build test options

`windows_build_options` executes the build script's configure-argument function for
Ninja and Visual Studio. It checks enabled, disabled, and enabled-then-disabled
unit/live-test options, ensuring explicit OFF flags clear prior cached test builds.
It also verifies explicit Light ON/OFF flags so runtime packaging choices cannot
survive a switch back to a full build. Light is additive for Standard and
Standalone, preserves their packaging target, uses isolated build directories
and notification-only updates, and rejects incompatible variants.
Run `ctest --test-dir build-tests -C Release -R '^windows_build_options$' --output-on-failure`.

### Windows Light backend setup

`windows_backend_packs` creates CPU, CUDA and Vulkan pack fixtures, installs them
through the shipped script, checks reinstall cleanup, and rejects incomplete,
corrupt and unsafe archives, insecure download URLs and concurrent installers.
Rejected packs preserve the previously installed runtime.
Run `powershell -NoProfile -File tests/test_windows_backend_packs.ps1` or CTest's
`windows_backend_packs` after configuring the Windows test build.

`tests/integration/test_windows_light.py` exercises the compiled Light app and
launcher without local DLLs, checks the production TLS self-test, runs text and
image analysis through a loopback API, and verifies a blocked headless status
with `actionRequired: select_llm` when a local model is requested before backend
setup. The shared Linux and macOS checks require the same setup action and verify
that the source file remains unchanged. It also checks the output
folder for accidentally shipped inference DLLs and verifies that an active
backend installer blocks runtime startup. A portable-upgrade fixture leaves old
DLLs in place and verifies continued API analysis through both Windows entry points.
Run `python tests/integration/test_windows_light.py --directory app/build-windows-light/Release -v`.
Add `--cpu-pack <matching-cpu-pack.zip>` to exercise the bundled installer with
real backend DLLs and verify matching CPU fallback from an old GPU runtime.
Add `--per-user-backends` for the Installer Light build to verify loading from
the separate, manifest-keyed user directory after restart.

### Linux Light backend setup

`linux_backend_packs` (`tests/packaging/test_linux_backend_packs.py`) verifies
CPU fallback in both GPU archives, exact manifest-fingerprinted website paths,
installation and reinstall into a Unicode user directory, rejection of corrupt,
incomplete and unsafe archives, architecture mismatch and active runtime locks.
Repackaging after timestamp-only source changes preserves the immutable ZIP bytes.
Dependency staging includes runtime libraries and license notices while excluding
system GPU drivers; unresolved dependencies are rejected before publication.
Run `python3 tests/packaging/test_linux_backend_packs.py -v` on Linux.

`tests/integration/test_linux_light.py` runs real text/image API analysis, checks
the executable's ELF dependencies contain no llama/ggml libraries, and installs
a real CPU pack into user storage before restarting the production executable.
It also inherits the model-free headless stdout contract checks.
Both Light integration suites launch a real replacement process and verify that
startup waits until the previous process exits.
Run `python3 tests/integration/test_linux_light.py --app <light-executable>
--cpu-pack <matching-cpu-pack.zip> -v`.
The Arch packaging regression includes a Light archive that retains setup files
and Python runtime requirements while excluding all inference libraries.
The Makefile regression checks isolated Linux/macOS Light outputs and removal of
backend link dependencies.

### macOS Light backend setup

`tests/packaging/test_macos_backend_packs.py` (`macos_backend_packs` in CTest)
builds signed native Mach-O fixtures and verifies alias normalization, exact
signed-byte identities, CPU fallback inside Metal packs, immutable website paths,
Unicode/non-default install and reinstall, tampering, incomplete/unsafe/symlink
archives, architecture/family rejection, active locks and storage redirects.
The CLI case verifies custom artifact-root propagation through staging and pack output.
Release-wrapper cases exercise `package_macos_backend_release.py` with sealed
bundle and loose-build manifests, byte-level mismatches, CPU-only releases,
immutable output, signed-source changes, invalid inventories, and cleanup after
runtime or manifest changes during packaging. Complete releases appear together
under the exact manifest fingerprint; failed runs leave no staging or partial ZIPs.
`macos_bundle_runtime` also rejects inference payloads, imports and statically
linked inference code in Light bundles.
`make_build_config` checks independent Linux/macOS Light outputs, omitted
inference link flags and custom macOS artifact-root propagation to runtime
sources. Rebuild native targets before running their checks.
`macos_light_options` (or `python3 tests/test_macos_light_options.py -v`) checks `-Light`/`--light` parsing
on the bundle, DMG and verification scripts, including existing bundle variants.

`tests/unit/test_backend_archive_installer.cpp` (`[backend-archive]`, also included
in backend setup/management filters) checks native streamed verification, signed
byte tampering, extra/missing/unsafe/duplicate entries, symlink rejection,
architecture mismatch, cancellation, staging ownership and deferred Metal/CPU
maintenance. A bundle relocation case verifies manifest lookup in sealed Resources
and stable per-user release identity. macOS GUI tests use native preparation and
restart-time publication.
`tests/integration/test_macos_light_bundle.py --bundle <Light.app> --cpu-pack <zip>
--metal-pack <zip> -v` verifies signed bundles, Unicode/read-only relocation,
queued install/reinstall/removal, preserved settings/models, and text/image API
use after removal, followed by strict signature and inference-payload audits.
`[backend-live-management]` additionally uses actually loaded signed CPU dylibs
when `AIFS_TEST_BACKEND_APPLICATION` and `AIFS_TEST_CPU_PACK` are supplied with an
isolated profile. It drives native GUI reinstall, deferred removal, active-lock
exclusion and cancellation while verifying loaded files remain unchanged.

```sh
python3 tests/integration/test_macos_light.py --app <Light-executable> \
  --cpu-pack <matching-cpu.zip> --metal-pack <matching-metal.zip> -v
```

The production suite checks Mach-O imports and API-only startup, loopback text
and image analysis, missing-runtime guidance, JSON/status contracts, restart
handoff, queued installation/removal, preserved models, relocated/read-only app
directories, real CPU/Metal loading, explicit CPU fallback, tamper rejection and
active locks. Platform skips distinguish macOS coverage from Windows/Linux runs.
`AIFS_TEST_BACKEND_APPLICATION=<manifest-directory>` enables runtime-dependent
native chat/schema/context unit tests in Light with matching packs installed in
an isolated `AI_FILE_SORTER_CONFIG_DIR`. These tests skip without that fixture;
the full build continues using linked inference libraries.

### Guided GUI backend setup

`tests/unit/test_backend_setup_dialog.cpp` covers manifest-fingerprinted URLs,
CPU fallback size accounting, hardware-filtered recommendations and progress-bar
style equality with model downloads. It also checks that local-model confirmation
offers backend setup, cancellation leaves the choice unconfirmed, and API choices
can be confirmed directly. French labels verify translation catalog wiring.
Windows and Linux loopback tests transfer a throttled ZIP through
the actual model downloader, observe intermediate progress, install through the
platform helper into a Unicode path, and check restart guidance. A
stalled HEAD request verifies asynchronous cancellation without installing files.
Additional cases reject corrupted packs, retry a repaired download and install
a matching ZIP without contacting a download server.
The per-user installation case verifies the application directory receives no
runtime files when a separate destination is selected.
Completion presents "Restart AI File Sorter" and "Restart later". Tests verify
that deferral accepts setup without requesting restart, that restart stays hidden
before installation, and that the restart choice reaches the model-selection
settings owner. French labels cover the new buttons.

`tests/unit/test_application_restart.cpp` checks launcher selection, preserved
profile/development/style arguments, removal of consumed GUI actions and stale
backend bindings, graceful save/launch failures, and waiting for an actual old
process to exit before replacement startup. Run `[application-restart]` after
rebuilding `ai_file_sorter_tests`.

Rebuild `ai_file_sorter_tests`, then run `ai_file_sorter_tests "[backend-setup]"`.
Run website development checks separately with
`docker exec docker-web-1 python manage.py test website.tests_backend_downloads --noinput`.

### Optional backend management

`tests/unit/test_backend_maintenance.cpp` checks verified restart-time replacement,
CPU fallback dependencies, individual/all-backend removal, cancellation, rejection
of unsafe destinations and release mismatches, active runtime locks, retry after
staged-file corruption, and recovery after interrupted publication. Model files
and settings are preserved. Hardware policy tests cover API-only installations,
missing acceleration, obsolete GPU support, and one offer per capability change.

`tests/unit/test_backend_setup_dialog.cpp` also checks installed/unsupported rows,
disabled CPU removal while a GPU remains, queued removal and cancellation,
reinstall setup, translated manager labels, and verified deferred offline setup.
Explicit CPU setup records the supported hardware so the next startup does not
immediately propose overriding that choice.
Rebuild `ai_file_sorter_tests`, then run `[backend-management]` alongside
`[backend-setup],[application-restart]`.

The Windows and Linux Light integration suites stage a real CPU pack, queue it,
launch the production executable to apply/load it, then queue removal and launch
again to confirm API startup and retained model files. Windows also exercises
removal through the launcher before backend selection.
Linux additionally checks that a leftover GPU pack with matching file identities
is skipped when its driver is unavailable, loading the CPU fallback instead.
`tests/test_windows_backend_packs.ps1` also installs and reinstalls into a deep
per-user staging path beyond classic Windows MAX_PATH using native file APIs.

### Windows executable manifests

`windows_app_manifest` reads the embedded manifest resources of the freshly
built app and launcher without executing either binary or loading dependencies.
It requires a UTF-8 process code page, Per-Monitor V2, the older per-monitor fallback, and standard-user
`asInvoker` privileges without UI access. Rebuild the native targets, then run
`ctest --test-dir build-tests -C Release -R '^windows_app_manifest$' --output-on-failure`.

### New European interface locales

`[ui-locales]` covers European Portuguese, Polish, Russian, and Ukrainian settings
round-trips, locale aliases, compiled app and Qt catalogs, translated Help and
release notes, and language actions in the real main window. Rebuild the native
test target, then run `ai_file_sorter_tests "[ui-locales]"`.
