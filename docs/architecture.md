# Architecture

AI File Sorter is a cross-platform Qt/C++ desktop application with one shared
analysis workflow and two main entry styles: the normal GUI flow and a
UI-neutral headless flow used by integrations.

## Main layers

- **UI layer**: `MainApp`, dialogs, menus, translations, preview widgets, and
  other user-facing Qt code.
- **Workflow/orchestration**: `AnalysisCoordinator` and
  `AnalysisWorkflowContext` coordinate scanning, categorization, review data,
  rename suggestions, and apply preparation without hard-coding a GUI-only host.
- **Categorization and naming**: `CategorizationService`,
  `LocalLLMPromptBuilder`, LLM client implementations, whitelist handling, and
  file-type policy code decide categories, subcategories, and supported rename
  suggestions. `DocumentTextAnalyzer` extracts useful text and normalizes document
  names; `DocumentSummaryService` handles budget fitting, chunking, and summary
  merging independently of extraction and filename cleanup. `PdfTextExtractor`
  reads searchable or scanned PDF pages using PDFium or Poppler. `PdfPageOcr`
  lazily initializes a local Tesseract session for pages with missing or sparse
  text layers. The bounded recognized text enters the same document summary
  and naming path in the desktop and headless workflows.
- **Image decoding**: `ImageDecodeUtils` shares Qt/WebP and native bounded
  TIFF/BigTIFF decoding with API and local visual backends. `TiffImageDecoder`
  supplies first-full-size-page previews, orientation/profile handling and local
  metadata; source pixels, pages, profiles and metadata are never rewritten.
- **Visual backends**: `VisualLlmRuntime` resolves either local model/projector
  artifacts or an explicitly enabled custom API connection. `ImageAnalyzerFactory`
  selects `LlavaImageAnalyzer` or `HttpImageAnalyzer`; both use
  `ImageFilenamePolicy`. `ChatCompletionTransport` owns HTTP authentication,
  timeouts, cancellation, HTTP errors and assistant-text parsing for compatible
  text and vision clients. The workflow caches API image evidence by connection,
  URL, model and filename word limit, without including credentials.
- **Persistence and settings**: `Settings`, `DatabaseManager`, cache
  maintenance, learned behavior, and undo-plan storage persist local state.
- **Headless/integration contract**: `HeadlessAnalysisCommand`,
  `AnalysisRuntimeLock`, `HeadlessAnalysisWorkflowHost`, and
  `HeadlessReviewApplyService` expose a stable non-GUI contract for Explorer and
  future integrations.
- **Update and packaging surfaces**: updater/feed parsing, launcher behavior,
  build scripts, and platform-specific packaging support release flows.
- **TLS trust**: `CurlTls` configures certificate and hostname
  verification for HTTP clients and HTTPS proxies. Linux retains libcurl's
  distribution-configured CA locations; runtime packages require
  `ca-certificates`. macOS requires active Secure Transport, clears
  file/blob trust overrides, and validates through Apple's trust service.
  Startup selects Secure Transport before curl initialization when available;
  capability checks inspect the active backend, excluding parenthesized inactive
  entries reported by MultiSSL builds. Startup logs the platform trust policy
  and linked curl backend; macOS initialization failures reach the core log.
  Windows requires active Schannel, uses native Windows roots and distrust policy,
  clears origin/proxy file/blob anchors, and enforces strict revocation at both
  TLS layers. All eight HTTP implementations apply the shared policy, including
  HTTP-to-HTTPS redirects, HEAD requests and retries. Windows startup checks
  initialization and logs the loaded curl DLL path; Windows build checks run the
  production TLS self-test and reject competing curl DLLs. Reused staging layouts
  remove the obsolete adjacent CA file. Old user-data CA caches are inert.
  No platform embeds, stages or installs an application CA snapshot.
  CMake, Make, and macOS packaging check the selected runtime. AppleSecTrust alone does
  not establish exclusive native trust: OpenSSL can accept additional anchors
  from its default paths or environment. Those alternate runtimes fail closed.

- Photo date extraction stays local. The existing date/place filename preference
  gates both coordinator enrichment and the metadata service's online-place
  permission, which defaults off. A date-only category preference cannot enable
  geocoding. Requests and cache keys share coordinates rounded to three decimal
  places using the classic numeric locale; no raw EXIF coordinates enter the
  request URL. Rounding reduces precision but does not guarantee anonymity.

## Architectural boundaries

- GUI code should remain optional. Headless callers should not need to
  instantiate dialogs or other UI classes.
- Filesystem-facing APIs use native paths; string interfaces carry UTF-8.
  Windows environment and command-line arguments are decoded from their wide
  representations before parsing, including before Qt startup. Log file streams
  use native filenames without changing the linked spdlog filename ABI.
- ASCII protocol operations and numeric parsing are locale-independent.
  `TextEncoding` owns Unicode letter, grapheme-length and place-prefix policies.
  Category labels allow 80 grapheme clusters subject to native component limits.
- `TranslationManager` accepts `QCoreApplication`, allowing headless display
  messages to use saved/overridden language preferences. GUI startup installs
  translations before its first dialog. Qt standard catalogs are embedded;
  `AnalysisProgressTranslation` resolves coordinator and shared-label contexts.
- Workflow orchestration, settings/persistence, LLM prompting, and file-mutation
  logic should stay in separate modules with clear responsibilities.
- Explorer extension code belongs in the sibling repository
  `D:\projects\ai-file-sorter-explorer-extension`. This repository should expose
  only the app-side runtime and status behavior that the extension depends on.
- Windows-specific integration behavior must be guarded so macOS and Linux
  builds do not regress.
- MSVC/precompiled Windows builds delay the main executable's GGML/llama imports
  until Vulkan validation and CPU fallback complete, then preload the libraries
  explicitly from the selected runtime directory. This also protects the direct
  Store executable from Vulkan import failures before `main`.
- The Light profile omits local runtime payloads while retaining delayed
  imports and local inference code. Missing runtimes permit API startup. Local
  inference rejects use before DLL calls with backend setup guidance. Separately
  distributed backend packs are checked against the Light build's file hashes
  and installed into the existing launcher runtime layout before restarting.
  Startup checks core DLL identities against that manifest, using matching CPU
  fallback or API mode when older portable installations leave incompatible DLLs.
  Windows uses the additional `-Light` switch for Installer and portable builds.
  Linux and macOS use `LIGHT=1` or the independent `make light` target. Their optional API
  dispatch resolves symbols from verified shared libraries instead of creating
  startup inference dependencies. `NativeChatTemplate` uses a matching optional chat
  bridge, including native JSON schema compilation, so common-library C++ symbols
  also remain outside the Light executable.
  Installer, Linux and macOS builds keep optional runtimes in per-user storage keyed by
  the bundled manifest hash; portable Windows keeps its existing runtime layout.
- Local-model confirmation in the Light GUI opens `BackendSetupDialog` when
  runtimes are missing. `BackendPackCatalog` binds endpoint URLs to the exact
  bundled manifest, and driver-only CUDA/Vulkan probing filters offered packs.
  The dialog reuses `LLMDownloader`, `DownloadProgressStyle` and the verified
  platform-specific installation transaction. It releases its shared installation lock
  only while local DLLs are unloaded, restores it after installation, and shows
  restart actions. `ApplicationRestart` preserves the profile and original GUI
  options, clears stale backend bindings, and starts a replacement that waits
  for its parent process to exit before single-instance acquisition. Settings
  owners persist the selected model before requesting restart; save or launch
  failures leave the current app open. Linux uses a Python ZIP verifier with
  file locking and rollback.
  macOS uses a native libzip archive preparer on a cancellable worker thread;
  initial installations also enter the maintenance transaction. `UnixGgmlRuntime`
  shares verified optional loading with Linux and selects `.dylib` names on macOS.
  The macOS catalog exposes CPU/Metal, and an Objective-C++ probe checks Metal
  availability without loading inference libraries. Downloaded signed libraries
  remain outside the bundle. Dependency-closure audits reject inference payloads
  in Light packaging; pack hashes are generated after signing.
  `BackendManagementDialog` exposes inventory, hardware rechecks and maintenance
  from Settings and model selection, including unsupported installed backends.
  `BackendMaintenance` queues verified replacements and removals without touching
  loaded libraries. Before backend selection/loading, the next process applies
  them under an exclusive runtime lock, retaining CPU fallback for GPU installs.
  Atomic queue records and a recovery journal protect interrupted publication;
  model storage and settings are outside the mutation targets. Windows launcher
  restart handoff completes before maintenance and GPU probing.
  `BackendHardwarePolicy` shares recommendations; `BackendHardwareMonitor` probes
  asynchronously and records supported capabilities in backend storage to offer
  useful changes once when hardware support changes. Fresh API-only installations
  do not receive unsolicited setup offers. Failed startup maintenance offers the
  management dialog so queued changes can be reviewed or cancelled.
  Linux runtime selection also filters installed GPU packs by detected driver
  support before choosing a GPU library directory or its CPU fallback.
  The website development endpoint supports Windows, Linux and macOS immutable packs,
  HEAD requests and resumable byte ranges under the manifest fingerprint.
- New registry/settings/integration paths should use `HFStudio`. Compatibility
  code may still need to read or clean legacy `Quicknode` locations.

## Practical entry points

- **Normal app flow**: `MainApp` builds the UI, constructs services, and runs
  the shared analysis workflow through `AnalysisCoordinator`.
- **Headless analysis**: `HeadlessAnalysisCommand` parses CLI arguments, applies
  runtime locking, runs `HeadlessAnalysisWorkflowHost`, and emits machine-
  readable status JSON.
- **Headless apply**: `HeadlessReviewApplyService` replays saved review plans
  without rerunning the full analysis.
- **Prompt and taxonomy work**: `CategorizationService`,
  `LocalLLMPromptBuilder`, whitelist logic, and the related unit tests are the
  main surfaces to touch.

## Change guidelines

- Prefer small focused classes over adding unrelated responsibilities to large
  existing ones.
- Keep the headless contract stable when changing integration-adjacent code.
- Add or update focused tests when behavior changes, especially for prompt
  construction, settings persistence, cache behavior, estimators, and headless
  workflows.
