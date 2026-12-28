# Bookend

Android app. Takes an Adobe ACSM download ticket, fetches the book, and sends it over Wi-Fi to a
Kobo running KOReader, with nothing to tap on the Kobo.

Scope: DRM-free books, EPUB only. An ACSM file is a download ticket for Adobe Content Server:
even a book that isn't DRM-locked still needs the ADEPT activation/fulfilment handshake to
download it. The app does that handshake (via libgourou, see below), then checks the result and
refuses to send anything still copy-protected, or any PDF ticket.

## Status

| Piece | State |
|---|---|
| Gradle project, Compose UI, ACSM share/open handlers | Written, not yet compiled |
| LocalSend v2 sender (scan, prepare-upload, upload) | Written, not yet tested against a Kobo |
| ACSM fulfilment via libgourou (native, JNI) | **Written, not yet built or tested.** See below |

"Send an EPUB (test)" in the app skips the ACSM step, so the transfer can be tested on its own.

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
`android_client.cpp`/`AdeptClient.kt` implement it by calling back into Android's own
`javax.crypto`, `java.security`, OkHttp and `java.util.zip` — all the actual ADEPT protocol logic
(signing, nonces, XML envelopes) stays inside the real, unmodified libgourou, not reimplemented
here. Because libgourou is LGPLv3, this app only *links* it (dynamically, via JNI); if Bookend is
ever distributed, check that linking stays dynamic and that the submodule's source stays
available, to keep that compliant.

Device activation defaults to anonymous (no real Adobe ID). If a distributor's server demands a
real sign-in, the app's "Sign in" fields call `signIn()`/`activateDevice()` with those
credentials instead.

**Unverified**: none of this has been built (no NDK/SDK in the environment that wrote it) or run
against a real ACSM file or Adobe server. Likely first-build issues: NDK/CMake version mismatches,
and the RSA key and PKCS12 byte formats `AdeptClient.kt` produces not matching exactly what
libgourou's C++ side expects (see its `extractRSAPublicKey`/`extractRSAPrivateKey` docs in
`drmprocessorclient.h` — `AdeptClient` assumes "big number" means fixed-length big-endian bytes).
`AdeptClientTest.kt` covers the pure-JVM crypto/zip pieces in isolation; the actual ADEPT
handshake can only be checked end-to-end, with a real ACSM file.

## Build

Needs Android Studio (or JDK 17 + Android SDK 35 + NDK 27). Open the folder in Android Studio,
let it sync, and run. Android Studio creates the Gradle wrapper on first sync.

## Kobo setup (Clara BW)

1. Install KOReader on the Kobo.
2. Install the [LocalSend plugin](https://github.com/CookieCaptainD/localsend.koplugin) into
   KOReader's `plugins` folder.
3. In the plugin settings, turn on auto-accept for incoming files.
4. Keep KOReader open with the receiver running and Wi-Fi sleep off.

Open questions to test on the device: whether the receiver auto-starts with KOReader, whether it
survives the Kobo sleeping, and whether auto-accept is available in the plugin.

## Next

1. Build in Android Studio and fix whatever the NDK/CMake build surfaces first.
2. Fulfil a real ACSM file and fix whatever the ADEPT handshake surfaces: most likely the RSA/
   PKCS12 byte-format mismatches noted above, and possibly needing a real Adobe ID if the
   distributor doesn't allow anonymous fulfilment. Activation itself persists across restarts
   (device.xml/activation.xml, under the app's private storage) — only the Adobe ID/password
   text isn't kept anywhere, by design, since they're only needed once per sign-in.
