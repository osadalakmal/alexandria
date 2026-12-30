# Bookend

A KOReader plugin for Kobo e-readers. Fulfils an Adobe ACSM download ticket entirely on-device
and opens the resulting EPUB — no phone, laptop or separate app needed to get the actual book
onto the Kobo. (Earlier iterations of this project built a separate Android app and a Linux
desktop app that fetched the book and pushed it over Wi-Fi via LocalSend; both were abandoned in
favour of this, once it became clear KOReader's own Lua/FFI plugin system could do the whole job
on the device itself. See git history on this branch if any of that old code is useful later.)

Scope: DRM-free books, EPUB only. An ACSM file is a download ticket for Adobe Content Server:
even a book that isn't DRM-locked still needs the ADEPT activation/fulfilment handshake to
download it. The plugin does that handshake (via libgourou, see below), then checks the result
and refuses to keep anything still copy-protected, or any PDF ticket.

## How it fits together

- **`koplugin/bookend.koplugin`** — the actual KOReader plugin (Lua). Registers `.acsm` with
  KOReader's `DocumentRegistry` so the file shows up and is tappable in the file manager, loads
  `libbookend_adept.so` via LuaJIT FFI, and bridges that library's HTTP requests to KOReader's
  own `luasocket`/`luasec` HTTPS stack (see below for why).
- **`native/`** — the C/C++ side, built into one `libbookend_adept.so`:
  - `third_party/libgourou` (git submodule, LGPLv3) — the real ADEPT protocol implementation.
    Its own `utils/drmprocessorclientimpl.cpp` — libgourou's *reference* `DRMProcessorClient`,
    normally skipped by embedders because it pulls in OpenSSL + libcurl + libzip — is reused
    here almost unmodified (see `koreader_client.h`/`.cpp`): the one thing patched is
    `sendHTTPRequest`, overridden to call a callback the Lua plugin registers instead. The base
    class's own `sendHTTPRequest` (real libcurl calls) never runs, but the file still has to
    compile and link as one translation unit, so `build/build-kobo.sh` cross-compiles a minimal
    static libcurl purely to satisfy that — it's never actually called. Digest, RSA, AES, RC4
    and zip handling are all the *original, unmodified* reference-client code — not
    reimplemented, unlike the abandoned Android/desktop builds, which had to reimplement all of
    that against Kotlin/JVM crypto because neither Android nor a desktop JVM gave them a C
    library to link against directly.
  - `third_party/pugixml` (submodule, MIT) and `third_party/uPDFParser` (submodule, LGPLv3) —
    libgourou's own dependencies (the latter only to satisfy a compile-time `#include`; this
    plugin refuses PDF tickets before ever calling `download()` on one).
  - `adept_shim.{h,cpp}` — the small C API the Lua plugin actually calls (create/sign-in/
    activate/fulfil/destroy), plus the "is this EPUB still protected" check (via libzip,
    inspecting `META-INF/encryption.xml`) after a successful download.
- **`build/build-kobo.sh`** — cross-compiles zlib, OpenSSL, libzip and curl (none of which
  `koreader-base` vendors for the Kobo target) and then `native/`, once `arm-kobo-linux-gnueabihf-gcc`
  is on `PATH`. Confirmed end-to-end: produces a real ARM/EABI5 `libbookend_adept.so` depending
  on nothing but `libc`/`libstdc++`/`libdl`/`libpthread`/`libm`/`libgcc_s`.
- **`.github/workflows/toolchain.yml`** — builds the `arm-kobo-linux-gnueabihf` cross-compiler
  itself from source, via [koxtoolchain](https://github.com/NiLuJe/koxtoolchain)'s own
  crosstool-ng scripts (`./gen-tc.sh kobo`) — its prebuilt Docker image turned out to be
  restricted to the `koreader` org, not actually pullable — and publishes the result as a
  GitHub Release asset (`kobo-toolchain-v1`). This is a real GCC+glibc bootstrap from source; on
  a GitHub-hosted runner's 2-vCPU box it took over 3 hours in testing (`timeout-minutes: 360`),
  versus under 30 minutes on an 8-core machine, so it's run by hand (Actions tab -> "Build Kobo
  toolchain" -> Run workflow) only when the toolchain itself needs to change, not on every push.
  The currently-published `kobo-toolchain-v1` asset was built and published locally (same
  `gen-tc.sh kobo` steps, same `build/toolchain-bootstrap` shims) rather than through this
  workflow's own CI run, which hasn't been re-verified since the last fix to
  `build/toolchain-bootstrap/shim-bin/makeinfo` — worth doing once, to confirm the workflow
  itself still reproduces it.
- **`.github/workflows/ci.yml`**'s `build-native` job just downloads that release asset and
  runs `build/build-kobo.sh` against it — the thing that actually needs testing on every
  push is our own code, not crosstool-ng's.

## Status

| Piece | State |
|---|---|
| `native/` — ADEPT fulfilment via libgourou's own reference client | **Compiles and links for real** (see below); not yet run on a real device or against a real ACSM file |
| `build/build-kobo.sh` — cross-compile for Kobo | **Confirmed end-to-end, both locally and in CI**: produces a real ARM/EABI5 `libbookend_adept.so` |
| `koplugin/bookend.koplugin` — the Lua plugin itself | Written; syntax-checked in CI, **never loaded inside real KOReader** |

## What's confirmed vs. guessed

This was written without a Kobo, without KOReader's source checked out, and without a working
cross-compiler locally — everything below was checked against real upstream source or real CI
runs, but "compiles" and "actually works on a Kobo" are different claims. Being specific about
which parts rest on which kind of evidence:

**Checked against real, current KOReader source** (via `archiveviewer.koplugin` and
`hello.koplugin`, both in the main `koreader/koreader` repo): the `WidgetContainer:extend{...}`
plugin shape, `init()` calling `self.ui.menu:registerToMainMenu(self)`, `addToMainMenu`,
`DocumentRegistry:addAuxProvider{...}`, `isFileTypeSupported`/`util.getFileNameSuffix`, and
`self.ui:onRefresh()`.

**Not confirmed, and the most likely first real snags**:
- Whether a plain `DocumentRegistry:addProvider("acsm", ...)` (as opposed to only the aux
  provider used for "Open with") is really needed, or sufficient, to make `.acsm` files show up
  in the file manager's list at all — `file_chooser`'s filter checks `DocumentRegistry:hasProvider`,
  and the one real example of an aux-only provider (`archiveviewer.koplugin`) handles extensions
  (`epub`, `zip`) that already have some other provider, so it doesn't prove aux-only
  registration is enough for an extension with no provider at all.
- Whether `provider.new()` returning `nil` (this plugin never produces a real `Document`, since
  an ACSM ticket isn't one) is handled gracefully by KOReader's open flow, or shows a confusing
  "could not open" message on top of this plugin's own status message.
- The RSA/PKCS12 byte formats, digest names, etc. are **not** a concern here the way they were
  on Android/desktop — this reuses libgourou's actual reference client against real OpenSSL, not
  a reimplementation — so this specific risk class from the earlier builds doesn't apply anymore.
- Whether `require("socket.http")` / `require("ssl.https")` are the right require paths inside
  KOReader's own module namespace (fairly likely, since `koreader-base` vendors upstream
  `luasocket`/`luasec` under their normal module names, but unverified).
- The cross-compile itself (OpenSSL's `Configure linux-generic32`, libzip's and curl's builds,
  the final link into a shared object) — confirmed working, both run locally against a real
  cross-toolchain and green in CI (`build-native`), producing a real ARM/EABI5 shared object.
  The toolchain build (`toolchain.yml`) is separate and not something every push re-verifies —
  see "How it fits together" above, including the one piece of that *not* yet re-confirmed: the
  workflow's own CI run with the latest `makeinfo` shim fix.
- `git.savannah.gnu.org` (where crosstool-ng normally fetches a fresh `config.sub`/`config.guess`
  at build time) was down (502) when `toolchain.yml` was first written, so `build/toolchain-
  bootstrap/` vendors a known-good copy of both and shims `wget`/`curl` to serve them instead
  of hitting the network for just those two files — confirmed working directly (fetched a
  current pair from a GitHub mirror, verified `config.sub` resolves `arm-kobo-linux-gnueabihf`
  correctly, and shimmed both the request-URL-parsing and the pass-through-everything-else
  behavior by hand before relying on it in CI). The same directory also shims `makeinfo`: a
  modern host `makeinfo` can't process glibc's bundled (old) manual source, but crosstool-ng's
  own `./configure` hard-requires `makeinfo` to merely exist on `PATH` — so the shim is a no-op
  that writes a small non-empty placeholder for whatever output file was requested (truly empty
  placeholders made a *later* `install-info` step fail outright; confirmed directly) and exits 0.

## Build

To reproduce the CI cross-compile locally, first get the Kobo cross-toolchain — either download
the asset `toolchain.yml` already published (`gh release download kobo-toolchain-v1 -p '*.tar.gz'
-O - | tar -C ~/x-tools -xzf -`), or build it yourself the same way that workflow does (needs the
host packages listed in its "Install crosstool-ng build dependencies" step; this itself takes
30-90+ minutes, see "What's confirmed vs. guessed" above):

```sh
export PATH="$PWD/build/toolchain-bootstrap/shim-bin:$PATH"   # works around a flaky upstream fetch, see above
git clone --depth 1 https://github.com/NiLuJe/koxtoolchain.git /tmp/koxtoolchain
cd /tmp/koxtoolchain && ./gen-tc.sh kobo
```

Either way, it ends up at `~/x-tools/arm-kobo-linux-gnueabihf`. Then, from this repo:

```sh
export PATH="$HOME/x-tools/arm-kobo-linux-gnueabihf/bin:$PATH"
export CC=arm-kobo-linux-gnueabihf-gcc CXX=arm-kobo-linux-gnueabihf-g++
./build/build-kobo.sh
```

This writes `native/build/libbookend_adept.so`. To install on the Kobo: copy
`koplugin/bookend.koplugin/` (the whole folder) to KOReader's `plugins/` directory, and put
`libbookend_adept.so` inside that copied folder alongside `main.lua`.

## Kobo setup (Clara BW)

1. Install KOReader on the Kobo.
2. Copy `koplugin/bookend.koplugin/` (with `libbookend_adept.so` inside it, see Build) into
   KOReader's `plugins/` folder.
3. Restart KOReader.

How the ACSM ticket itself gets onto the Kobo's filesystem in the first place is up to you —
USB, KOReader's own cloud-storage plugin, Syncthing, whatever's easiest; this plugin only takes
over once the `.acsm` file is already there and gets tapped.

## Next

1. Install the plugin on a real Kobo and see what actually happens when a `.acsm` file is tapped
   — this is the big unknown flagged above, and nothing further should be built on top of the
   file-manager integration until that's confirmed one way or another.
2. Fulfil a real ACSM file on-device and see what the live ADEPT handshake surfaces.
3. Wire up a real Adobe ID sign-in dialog (`MultiInputDialog`) if a distributor turns out to
   need one — right now the menu entry just says so isn't done yet, since most distributors
   allow anonymous activation.
4. Re-run `toolchain.yml` itself in CI (not just locally) to confirm it still reproduces
   `kobo-toolchain-v1` with the current `build/toolchain-bootstrap` fixes.
