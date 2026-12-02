# FLIPMATIK licensing (Producersources auth2 / v2 signed token)

How activation is wired into this plug-in, and how to build a shippable binary.

## Identity

| | |
|---|---|
| `kProductName` | `FLIPMATIK` |
| `kProductSlug` | `flipmatik` |
| Base URL | `https://license.producersources.com/api` (the client default) |
| Public key | the shared auth2 RSA public half, already in `LicenseConfig.h` |
| Licence file | `~/Library/Application Support/Producersources/FLIPMATIK/license.dat` |

The slug must match the admin product exactly, and the admin product's
**Auth engine** must be **Signed (auth2)**. The server resolves the licence by
serial first, so a wrong slug cannot be detected by probing the endpoint from
outside - it just looks like "License not found".

## What was added

- `Source/licensing/` - the shared Producersources licence client, taken from
  `Producersources/producersources-license` (the copy that carries `kAccountUrl`).
  **`LicenseConfig.h` is the only file in there to edit.**
- `CMakeLists.txt` - the three `.cpp` added to the target, `juce::juce_cryptography`
  linked (`RSAKey`, `SHA256`, `BlowFish`), and the `-D` forwarding block.
- `Source/RackProcessor.cpp` - a `LicenseManager licence` member,
  `licence.checkOnStartup()` in the constructor, and the audio gate at the very
  top of `processBlock`.
- `Source/RackEditor.h/.cpp` - the existing CRT `LoginOverlay`, which used to be
  cosmetic ("Sign in closes it and nothing is checked"), now drives the real
  manager: Sign in activates, the screen prints the server's own message, and
  the window stays up until the licence is active.

Nothing else in `Source/licensing/` was touched, by design - it is shared with
every other auth2 plug-in.

## Building

```bash
# shippable
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
  -DBUILD_TESTING=OFF -DPS_LICENSE_V2=1 -DPS_LICENSE_SECRET=<legacy secret>
cmake --build build/release --parallel $(sysctl -n hw.ncpu) \
  --target FLIPMATIK_Standalone FLIPMATIK_VST3
```

The configure log **must** print both of these or the build is wrong:

```
-- license: PS_LICENSE_V2=1
-- license: no test hook (BUILD_TESTING=OFF) - shippable
```

A `-D` on the cmake line only sets a CMake cache variable; it is not handed to
the compiler. The forwarding block in `CMakeLists.txt` is what actually defines
the macros, and without it the plug-in silently builds legacy-only while a v2
test appears to pass.

## The one bypass, and why BUILD_TESTING=OFF matters

The native tests drive the real processor through `processBlock`, so a licence
gate would make every audio test read silence. `rack::licenseGateBypassed`
(declared in `RackEditor.h`) exists for them, and `processBlock` only *reads* it
when `FLIPMATIK_LICENSE_TEST_HOOK` is defined - which happens only while
`BUILD_TESTING` is ON.

**A release build must be configured with `-DBUILD_TESTING=OFF`.** Then the
macro is undefined, the gate compiles down to `if (!licence.isUnlocked())`, and
there is no bypass in the binary at all. CMake prints which of the two you got;
read it.

To run the tests, configure a *separate* build directory with
`-DBUILD_TESTING=ON` and `ctest`. Do not ship that one.

## Signing and notarizing

```bash
ID="Developer ID Application: Amine Adel (AFMQ48GHDS)"
codesign --force --deep --options runtime --timestamp \
  --entitlements <entitlements> --sign "$ID" <bundle>

ditto -c -k --sequesterRsrc --keepParent <folder> submit.zip
xcrun notarytool submit submit.zip --keychain-profile verbgate --wait
# then staple the BUNDLES, never the zip:
xcrun stapler staple <bundle>
xcrun stapler validate <bundle>      # proves the offline ticket
spctl -a -vv -t install <bundle>     # expect: source=Notarized Developer ID
```

Rules that silently undo this:

- **Zip with `ditto -c -k --sequesterRsrc --keepParent`, never `zip -r`** -
  `zip -r` drops bundle symlinks and breaks the signature.
- **Never modify a bundle after stapling.** One byte invalidates both the
  signature and the ticket. Staple last.
- Notarizing and stapling are two separate steps. An unstapled bundle works
  while Apple is reachable and fails for an offline customer.

Entitlements used: `com.apple.security.cs.disable-library-validation` for both,
plus `com.apple.security.device.audio-input` for the standalone app.

## Known gaps

- The standalone `.app` has no `NSMicrophoneUsageDescription` in its
  `Info.plist` (JUCE adds it via `MICROPHONE_PERMISSION_ENABLED`), so under the
  hardened runtime macOS will not grant it live audio input. It is fine as the
  GUI preview the README describes it as; the VST3 is unaffected. Set
  `MICROPHONE_PERMISSION_ENABLED TRUE` in `juce_add_plugin` if the standalone
  is ever meant to process live input.
- `LicenseManager::computeMachineId()` salts with `"|pitchfiend"`. That is
  shared, deliberately unmodified client code - the salt only has to be stable
  for a product, and changing it would invalidate every activation already
  stored by this plug-in.

## Revert gates

1. Build with `-DPS_LICENSE_V2=0`, or omit it -> legacy-only.
2. Put the placeholder back in `kV2PublicKey` -> the client refuses v2 and uses
   legacy even with the flag on.
3. Take `/auth/v2` offline -> deployed v2 builds fall back to legacy.

## Notes for whoever builds this

- **The legacy secret is deliberately not in this repo.** `PS_LICENSE_SECRET` is
  only ever passed on the `cmake` line, and it is only used if the v2 path falls
  back to legacy. Ask the Producersources owner for the value for this product.
  Without it the v2 flow still works end to end.
- **Toolchain.** This tree is `cxx_std_20`. Two `std::lerp` calls in
  `Source/Dsp/SpatialEffects.h` carry an explicit `static_cast<double>` on the
  blend argument, marked `COMPAT (older Apple clang)`: Apple clang 13's libc++
  has no promoting `lerp` template, so the mixed `(double, double, float)` call
  is ambiguous there. The cast is exact and compiles on every toolchain, so it
  is safe to leave in. If this project wants to declare a minimum Xcode, say so
  in the README and the casts can go.
- There is currently no CI. A macOS job running the `BUILD_TESTING=ON`
  configure + `ctest` would catch both licence regressions and toolchain drift.
