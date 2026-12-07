# macOS Light builds

Light starts with text/image API support and no local inference libraries. Local
models use separately distributed CPU and Metal packs. Apple Silicon offers Metal
when a usable device and matching release pack are available. Intel builds retain
CPU-only operation. CUDA and Vulkan are not offered on macOS.

## Build

Install the normal macOS dependencies described in the README. Build the optional
runtimes first so the app includes their final signed-file identities:

```sh
bash app/scripts/build_macos_light_backends.sh --arch arm64
make -C app LIGHT=1 -j4
# Equivalent Make entry point:
make -C app light
```

Make outputs are `app/bin/light/arm64` and `app/obj/arm64/light/arm64` on Apple
Silicon. `MACOS_ARCH=x86_64` selects independent Intel outputs. Use `--arch x86_64`
for Intel runtime packs; the runtime builder defaults to CPU-only on Intel.
Runtime compilation disables native CPU specialization, embeds Metal kernel
sources, normalizes dylib aliases, removes external loader paths and signs the
final bytes. Existing full-build runtime directories are preserved.

For CMake, use a separate build directory:

```sh
cmake -S app -B "$HOME/projects/dist/ai-file-sorter/macos-light-build/arm64" \
  -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DAI_FILE_SORTER_LIGHT=ON -DAI_FILE_SORTER_BUILD_TESTS=ON
cmake --build "$HOME/projects/dist/ai-file-sorter/macos-light-build/arm64" --parallel 4
```

Runtime builds/staging default to `~/projects/dist/ai-file-sorter/macos-backend-build`
and `macos-backend-runtime/<arch>`. `AI_FILE_SORTER_DIST_DIR` overrides the runtime
builder's and pack CLI's root. For a custom source, pass `LIGHT_BACKEND_SOURCE_DIR=<path>` to
Make or `-DAIFS_LIGHT_BACKEND_SOURCE_DIR=<path>` to CMake. Sources contain `cpu/bin`
and optionally `metal/bin`. Separate `macos-arm64` and `macos-x64` releases are
supported; universal Light packs are not exposed.

After a runtime-only rebuild, restage the matching manifest with
`macos_backend_packs.py --stage --arch <arch> --source <runtime-source>
--light-directory <executable-directory>` before packaging. CMake stages metadata
after linking the app; Make also stages it on an ordinary `all` build.

## Package

```sh
python3 app/scripts/macos_backend_packs.py --light-directory app/bin/light/arm64 \
  --arch arm64 --backends cpu metal
bash app/scripts/create_macos_bundle.sh -Light
bash app/scripts/create_dmg.sh --light --default
```

Both packaging scripts accept `-Light`, `--light` and `LIGHT=1`. For CMake outputs,
set `EXECUTABLE_SRC` to the built `aifilesorter`. `make -C app MACOS_RELEASE_LIGHT`
builds and packages the Make Light output. Existing full release targets retain
full builds.

The separate bundle is `macos-bundles/light/AIFileSorter-Light.app`; DMGs use
`macos-dmg/light/AIFileSorter-Light-<arch>.dmg`. These and backend ZIPs are under
`~/projects/dist/ai-file-sorter` by default. `BUNDLE_OUTPUT_DIR` and `DMG_OUTPUT_DIR`
override destinations. Full bundles/DMGs use separate `full` directories.
Packaging audits the complete dependency closure and rejects inference libraries
and Metal kernels anywhere in a Light bundle. `BackendPacks.json` is in
`Contents/Resources` for signed bundles; loose builds keep it beside the
executable. Updates remain notification-only by platform default.

`--website-directory <root>` on the pack command stages immutable downloads under
`<root>/<architecture>/<sha256-of-manifest>/`. Metal ZIPs include a separate CPU
runtime. Hashes describe signed bytes. Set `AI_FILE_SORTER_BACKEND_PACK_BASE_URL`
to use a development endpoint.

For an existing Light release, create its complete immutable download directory
without regenerating the manifest or re-signing any runtime:

```sh
python3 app/scripts/package_macos_backend_release.py \
  --light-bundle "$HOME/projects/dist/ai-file-sorter/macos-bundles/light/AIFileSorter-Light.app" \
  --light-directory "$HOME/projects/dist/ai-file-sorter/macos-light-build/arm64"
```

Repeat `--light-directory` or `--light-bundle` to require byte-identical manifests
across matching builds. The runtime source defaults to the release architecture's
`macos-backend-runtime/<arch>` directory; `--source` overrides it. The script audits
signatures, architecture, libraries, licenses and exact manifest hashes, then
publishes all advertised CPU/Metal ZIPs together under
`backend-packs/<architecture>/<manifest-sha256>/`. `--output-directory` overrides
that release root. CPU-only manifests produce a CPU-only release. Existing
release directories are never replaced, and failures leave no partial release.
Upload the entire fingerprint directory beneath the website's configured
`BACKEND_PACKS_ROOT/<architecture>/`. The application requests `cpu.zip` or
`metal.zip`; Django maps those URLs to the archive filenames inside that directory.

Ad-hoc signing is the default development flow. Set `AIFS_CODESIGN_IDENTITY` and
`AIFS_HARDENED_RUNTIME=1` consistently on the runtime builder and bundle packager
for Developer ID distribution. Downloaded libraries must satisfy the app's
library-validation policy, including a compatible Team ID. The scripts do not
disable library validation. Validate loading with the actual distribution
identity before release; ad-hoc tests do not establish Developer ID/notarization
compatibility.
See Apple's [library-validation policy](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation).

## Setup and management

Selecting a local model opens guided setup when backends are absent. Downloads
reuse the model progress style; offline ZIP installation is available. macOS
streams, hashes and extracts ZIPs natively using libzip on a cancellable worker
thread. End users do not need Python or Xcode tools.

Settings → Manage local backends and the model-selection entry expose inventory,
hardware rechecks, reinstall, removal and cancellation of pending changes. CPU
fallback remains installed while Metal remains installed. Changes are verified
and queued; the next process waits for the previous process to exit and applies
them before runtime loading. Choose **Restart AI File Sorter** or **Restart later**.
Models, settings and API use survive removal of all backends. Fresh API-only
profiles do not receive setup nags; useful hardware changes are offered once,
respecting an explicit CPU setup choice.

Runtime storage is writable per-user data keyed by the manifest hash, outside the
signed `.app`. `AI_FILE_SORTER_CONFIG_DIR` also redirects backend storage.
Relocated/read-only bundles need no modification or re-signing. The bundled
Python installer remains an optional developer CLI with the app closed:

```sh
python3 install_local_backends.py --backend cpu --source <cpu-pack.zip> \
  --manifest <manifest-path> --install-directory <runtime-root>
```

In signed bundles the optional Python script lives in `Contents/Resources`;
loose Make/CMake outputs keep it beside the executable. Native GUI setup does
not invoke that script.

## Validation

After rebuilding targets, run `[backend-setup],[backend-management],
[application-restart]` and CTest's `macos_backend_packs`, `macos_bundle_runtime`,
`make_build_config` and `headless_stdout_contract`. Production integration adds
loopback text/image APIs, CPU/Metal loading, relocation, fallback, tampering and
restart-time maintenance:

```sh
python3 tests/integration/test_macos_light.py --app <Light-executable> \
  --cpu-pack <matching-cpu.zip> --metal-pack <matching-metal.zip> -v
```

Runtime-dependent unit tests load installed optional backends when
`AIFS_TEST_BACKEND_APPLICATION=<executable-directory>` is set with an isolated
`AI_FILE_SORTER_CONFIG_DIR` containing matching packs. Without that explicit
fixture, these checks skip in Light. See `TESTS.md` for individual cases.
