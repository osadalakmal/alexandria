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
    here almost unmodified (see `koreader_client.h`/`.cpp`): the Kobo target doesn't have a
    libcurl to link against, so the one thing patched is `sendHTTPRequest`, redirected to a
    callback the Lua plugin registers. Digest, RSA, AES, RC4 and zip handling are all the
    *original, unmodified* reference-client code — not reimplemented, unlike the abandoned
    Android/desktop builds, which had to reimplement all of that against Kotlin/JVM crypto
    because neither Android nor a desktop JVM gave them a C library to link against directly.
  - `third_party/pugixml` (submodule, MIT) and `third_party/uPDFParser` (submodule, LGPLv3) —
    libgourou's own dependencies (the latter only to satisfy a compile-time `#include`; this
    plugin refuses PDF tickets before ever calling `download()` on one).
  - `adept_shim.{h,cpp}` — the small C API the Lua plugin actually calls (create/sign-in/
    activate/fulfil/destroy), plus the "is this EPUB still protected" check (via libzip,
    inspecting `META-INF/encryption.xml`) after a successful download.
- **`build/build-kobo.sh`** — cross-compiles zlib, OpenSSL and libzip (none of which
  `koreader-base` vendors for the Kobo target) and then `native/`, once `arm-kobo-linux-gnueabihf-gcc`
  is on `PATH`. That cross-compiler comes from [koxtoolchain](https://github.com/NiLuJe/koxtoolchain)'s
  own crosstool-ng scripts (`./gen-tc.sh kobo`), built from source — its prebuilt Docker image
  turned out to be restricted to the `koreader` org and not actually pullable. See
  `.github/workflows/ci.yml` for the exact build/cache steps.

## Status

| Piece | State |
|---|---|
| `native/` — ADEPT fulfilment via libgourou's own reference client | **Written, not yet run on a real device or against a real ACSM file.** See below |
| `build/build-kobo.sh` — cross-compile for Kobo | Written; **CI cross-compiles it for real**, so it's at least known to build |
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
- The cross-compile itself (OpenSSL's `Configure linux-generic32`, libzip's CMake invocation,
  and now also building the `arm-kobo-linux-gnueabihf` toolchain itself from source via
  crosstool-ng, after the prebuilt image turned out to be inaccessible) — CI either confirms
  or refutes this on every push; treat a red `build-native` run as expected iteration, not a
  surprise. The toolchain build itself is cached (`actions/cache`, keyed by a hand-bumped
  version string, not a commit — invalidate it manually if `gen-tc.sh kobo`'s build ever needs
  to change), since it's a real from-source GCC+glibc bootstrap and can take over an hour cold.

## Build

To reproduce the CI cross-compile locally, first build the Kobo cross-toolchain once (needs the
host packages listed in `.github/workflows/ci.yml`'s "Install crosstool-ng build dependencies"
step; this itself takes a while, see "What's confirmed vs. guessed" above):

```sh
git clone --depth 1 https://github.com/NiLuJe/koxtoolchain.git /tmp/koxtoolchain
cd /tmp/koxtoolchain && ./gen-tc.sh kobo
```

That installs to `~/x-tools/arm-kobo-linux-gnueabihf`. Then, from this repo:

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

1. Get a real cross-compile green in CI, iterating on `build/build-kobo.sh` the way the earlier
   Android/desktop native builds were iterated on via real CI runs.
2. Install the plugin on a real Kobo and see what actually happens when a `.acsm` file is tapped
   — this is the big unknown flagged above, and nothing further should be built on top of the
   file-manager integration until that's confirmed one way or another.
3. Fulfil a real ACSM file on-device and see what the live ADEPT handshake surfaces.
4. Wire up a real Adobe ID sign-in dialog (`MultiInputDialog`) if a distributor turns out to
   need one — right now the menu entry just says so isn't done yet, since most distributors
   allow anonymous activation.
