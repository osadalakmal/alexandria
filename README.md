# Bookend

Android app. Takes an Adobe ACSM download ticket, fetches the book, and sends it over Wi-Fi to a
Kobo running KOReader, with nothing to tap on the Kobo.

Scope: DRM-free books only. The ACSM file is used as a download ticket. The app refuses files
that are still copy-protected.

## Status

| Piece | State |
|---|---|
| Gradle project, Compose UI, ACSM share/open handlers | Written, not yet compiled |
| LocalSend v2 sender (scan, prepare-upload, upload) | Written, not yet tested against a Kobo |
| ACSM download via libgourou | **Not done.** `UnavailableFulfiller` is a placeholder |

"Send an EPUB (test)" in the app skips the ACSM step, so the transfer can be tested on its own.

## Build

Needs Android Studio (or JDK 17 + Android SDK 35). Open the folder in Android Studio, let it
sync, and run. Android Studio creates the Gradle wrapper on first sync.

## Kobo setup (Clara BW)

1. Install KOReader on the Kobo.
2. Install the [LocalSend plugin](https://github.com/CookieCaptainD/localsend.koplugin) into
   KOReader's `plugins` folder.
3. In the plugin settings, turn on auto-accept for incoming files.
4. Keep KOReader open with the receiver running and Wi-Fi sleep off.

Open questions to test on the device: whether the receiver auto-starts with KOReader, whether it
survives the Kobo sleeping, and whether auto-accept is available in the plugin.

## Next: ACSM fulfilment

1. Vendor [libgourou](https://indefero.soutade.fr/p/libgourou) (LGPL) under `app/src/main/cpp`.
2. Build it with the NDK and CMake, with its dependencies (pugixml, OpenSSL, libcurl, zlib).
3. Write a JNI wrapper and a `LibgourouFulfiller : AcsmFulfiller` that calls `fulfill()` and
   `download()`, and returns `AcsmException.Protected` when the result is still encrypted.
4. Add an Adobe ID sign-in screen and keep the credentials in the Android keystore.
