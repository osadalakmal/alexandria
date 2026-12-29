# Bookend

Takes an Adobe ACSM download ticket, fetches the book, and sends it over Wi-Fi to a Kobo running
KOReader, with nothing to tap on the Kobo. The primary target is the **Linux desktop app**
(`:desktop`), for a laptop running Linux; there's also an Android app (`:app`) from an earlier
iteration, before the actual target device turned out to run Linux, not Android. Both share the
same ACSM-fulfilment and LocalSend logic (`:shared`) and only duplicate their small UI layer.

Scope: DRM-free books, EPUB only. An ACSM file is a download ticket for Adobe Content Server:
even a book that isn't DRM-locked still needs the ADEPT activation/fulfilment handshake to
download it. The app does that handshake (via libgourou, see below), then checks the result and
refuses to send anything still copy-protected, or any PDF ticket.

## Project layout

- `:shared` — plain Kotlin/JVM: ACSM fulfilment (`acsm/`), the LocalSend v2 sender
  (`transfer/`), and `BookendCore`, which orchestrates scan → fulfil → send behind a
  `StateFlow<UiState>`, independent of any UI toolkit or how the host obtains files.
- `:app` — the Android app: Compose UI, ACSM share/open intent handlers, a thin
  `BookendViewModel` wrapping `BookendCore`.
- `:desktop` — the Linux desktop app: Compose Multiplatform (desktop) UI, a thin
  `DesktopBookendViewModel` wrapping the same `BookendCore`, `java.awt.FileDialog` for picking
  files instead of Android's content-Uri pickers.
- `app/src/main/cpp` — the native JNI bridge into libgourou (see below). Compiled two ways:
  via CMake/NDK for Android, and directly with `g++` (no CMake) for desktop — same C++ source
  either way, see `desktop/build.gradle.kts`'s `buildNativeLib` task.

## Status

| Piece | State |
|---|---|
| `:shared` — ACSM fulfilment via libgourou (native, JNI) | **Written, not yet run against a real ACSM file.** See below |
| `:shared` — LocalSend v2 sender (scan, prepare-upload, upload) | Written, not yet tested against a Kobo |
| `:desktop` — Compose UI, native build task | Written, not yet run (no display in the environment that wrote it) |
| `:app` — Android Compose UI, ACSM share/open handlers | Written, builds and passes CI; not the current target device |

"Send an EPUB (test)" in both apps skips the ACSM step, so the transfer can be tested on its own.

## ACSM fulfilment via libgourou

`app/src/main/cpp` vendors three small LGPLv3 libraries as git submodules and builds them with
CMake/NDK: [libgourou](https://github.com/SamuelMarks/libgourou) (the ADEPT protocol itself),
[pugixml](https://github.com/zeux/pugixml) (its XML dependency, MIT), and
[uPDFParser](https://forge.soutade.fr/soutade/uPDFParser) (needed to compile libgourou's PDF
branch, even though this app never takes it — PDF tickets are refused before `download()` is
called). Clone with `git clone --recurse-submodules`, or run `git submodule update --init` in an
existing checkout.

None of libgourou's own crypto/network/zip dependencies (OpenSSL, libcurl, zlib) are vendored.
Its `DRMProcessorClient` interface is a pluggable strategy for exactly those operations, so
`android_client.cpp`/`AdeptClient.kt` (in `:shared`) implement it by calling back into plain-JVM
`javax.crypto`, `java.security`, OkHttp and `java.util.zip` — the same code path on Android and
desktop. All the actual ADEPT protocol logic (signing, nonces, XML envelopes) stays inside the
real, unmodified libgourou, not reimplemented here. The one piece that differs by platform
(writing a large download straight to a file descriptor instead of buffering it) is handled in
C++ with plain POSIX `write()`, which is identical on Android and desktop Linux — so neither
`AdeptClient.kt` nor the JNI bridge needs any platform-specific branch at all. Because libgourou
is LGPLv3, this app only *links* it (dynamically, via JNI); if Bookend is ever distributed, check
that linking stays dynamic and that the submodule's source stays available, to keep that
compliant.

Device activation defaults to anonymous (no real Adobe ID). If a distributor's server demands a
real sign-in, the app's "Sign in" fields call `signIn()`/`activateDevice()` with those
credentials instead.

**Unverified**: none of this has been run against a real ACSM file or Adobe server. The desktop
native build (`g++` directly, no CMake) and the Android native build (CMake/NDK) both compile
the same C++ sources in CI, which is real evidence they at least compile for both targets — but
not that the handshake with Adobe's servers actually works. The most likely first real snag is
the RSA key and PKCS12 byte formats `AdeptClient.kt` produces not matching exactly what
libgourou's C++ side expects (see its `extractRSAPublicKey`/`extractRSAPrivateKey` docs in
`drmprocessorclient.h` — `AdeptClient` assumes "big number" means fixed-length big-endian bytes).
`AdeptClientTest.kt` covers the pure-JVM crypto/zip pieces in isolation; the actual ADEPT
handshake can only be checked end-to-end, with a real ACSM file.

## Build

**Desktop**: needs a JDK 17+ and `g++` (no CMake, no NDK). `./gradlew :desktop:run` compiles the
native library and launches the app. `./gradlew :desktop:packageDeb` (or `packageAppImage`,
`packageDistributionForCurrentOS`) builds an installable package — **untested**, since the
environment that wrote this has no display to actually run or click through a packaged build.

**Android**: needs Android Studio (or JDK 17 + Android SDK 35 + NDK 27). Open the folder in
Android Studio, let it sync, and run.

## Kobo setup (Clara BW)

1. Install KOReader on the Kobo.
2. Install the [LocalSend plugin](https://github.com/CookieCaptainD/localsend.koplugin) into
   KOReader's `plugins` folder.
3. In the plugin settings, turn on auto-accept for incoming files.
4. Keep KOReader open with the receiver running and Wi-Fi sleep off.

Open questions to test on the device: whether the receiver auto-starts with KOReader, whether it
survives the Kobo sleeping, and whether auto-accept is available in the plugin.

## Next

1. Run `:desktop:run` on the actual laptop and fix whatever the first real launch surfaces
   (Compose window, file pickers, the native library actually loading via `java.library.path`).
2. Fulfil a real ACSM file and fix whatever the ADEPT handshake surfaces: most likely the RSA/
   PKCS12 byte-format mismatches noted above, and possibly needing a real Adobe ID if the
   distributor doesn't allow anonymous fulfilment. Activation itself persists across restarts
   (device.xml/activation.xml, under `~/.bookend/adept` on desktop) — only the Adobe ID/password
   text isn't kept anywhere, by design, since they're only needed once per sign-in.
3. No "Open With" file-association for `.acsm` is set up yet on desktop — for now, download
   the ticket then pick it via the app's own "Open ACSM file…" button. A `.desktop` file plus a
   MIME association would remove that one manual step later.
4. Kobo-side questions (does the LocalSend KOReader plugin auto-start, auto-accept, survive
   sleep) still need the physical device.
