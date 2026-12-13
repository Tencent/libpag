# PAGX SDK integration

libpag ships the PAGX runtime inside the existing `libpag` artifact and adds one UI artifact per
mobile platform: an Android View module, a Jetpack Compose module, and a SwiftUI module. This
document lists the artifacts, how to add them to an app, and how much they add to the package size.

## Artifacts

| Platform | Artifact | Contents | Language and dependencies | Minimum system version |
|---|---|---|---|---|
| Android | `com.tencent.tav:libpag` | The PAG runtime, the PAGX runtime, and the Java bindings in `org.libpag.pagx` (`PAGXFonts`, `PAGXScene`, `PAGXViewModel`, `PAGXImage`, `PAGXRoleLayer`, `PAGXRenderTarget`) with their JNI code | Java and C++; `androidx.annotation` | Android 5.0 (API 21) |
| Android | `com.tencent.tav:libpag-pagx-ui` | `PAGXView` for Android View and XML, the public types that are not Compose, and `PAGXTheme` | Kotlin; built against `libpag` of the same version and `androidx.customview:customview:1.0.0` | Android 7.0 (API 24) |
| Android | `com.tencent.tav:libpag-pagx-compose` | The Compose `PAGXView`, `LocalPAGXTheme`, `PAGXValues`, `PAGXSlotScope` and `PAGXPlaybackState` | Kotlin and Compose; built against `libpag-pagx-ui` and `androidx.compose.ui:ui` and `androidx.compose.foundation:foundation` 1.9.5 | Android 7.0 (API 24) |
| iOS | `libpag` (framework, CocoaPods pod, xcframework) | The PAG runtime, the PAGX runtime, and every public `PAGX*` header | Objective-C and C++ | iOS 13 |
| iOS | `PAGXSwiftUI` (CocoaPods pod and Swift Package) | The SwiftUI `PAGXView` and the Swift types; re-exports `libpag` | Swift 5.9 and later; depends on `libpag` of the same version | iOS 13 |

The artifacts are split this way so that:

- the core AAR stays free of Kotlin and Compose, and apps that only use Android View do not have to
  depend on Compose;
- Swift sources stay out of the prebuilt `libpag` pod, because a pod and its subspecs compile into
  one module;
- the UIKit `PAGXView` stays inside `libpag`, where it can use the internal render target types,
  while the Android View lives in its own AAR.

## Versions

All artifacts carry the libpag version number and are released together. `libpag-pagx-ui`,
`libpag-pagx-compose` and `PAGXSwiftUI` are built against exactly that version of `libpag`.

Which features an asset may use is decided by the `requires` list of the asset against
`PAGXView.supportedFeatures`, not by comparing version numbers. `supportedFeatures` currently
contains `viewModel`, `animation`, `stateMachine`, `slot`, `hotspot`, `textEllipsis` and
`backdrop`.

## Adding the dependency

The published POMs of the three Android artifacts do not declare dependencies, so declare every
artifact and library you use:

```kotlin
// Compose
implementation("com.tencent.tav:libpag-pagx-compose:<version>")
implementation("com.tencent.tav:libpag-pagx-ui:<version>")
implementation("com.tencent.tav:libpag:<version>")
implementation("androidx.compose.ui:ui:1.9.5")
implementation("androidx.compose.foundation:foundation:1.9.5")

// Android View / XML only
implementation("com.tencent.tav:libpag-pagx-ui:<version>")
implementation("com.tencent.tav:libpag:<version>")
```

Both Android UI modules read `androidx.customview.widget.ExploreByTouchHelper` at runtime to expose
hotspots to accessibility services, so add `androidx.customview:customview:1.0.0` as well.

On iOS the podspec of `PAGXSwiftUI` declares `libpag` of the same version, so one pod brings both:

```ruby
pod 'PAGXSwiftUI', '<version>'
```

Apps that only use UIKit need `libpag` alone. The Swift Package can also be added in Xcode; while
developing, `ios/PAGXSwiftUI/Package.swift` points its binary target at the `libpag.xcframework`
that `ios/PAGXSwiftUI/build_xcframework.sh` builds next to it, and a release replaces it with a URL
and a checksum.

## Package size

Sizes of release artifacts built from the same source tree with the same toolchain (Android: NDK
28.0.13004108, AGP 8.13.2, Gradle 8.13; iOS: Xcode 16.4). Turning `PAG_BUILD_PAGX` off also leaves
out HarfBuzz, which the option turns on. The Android `.so` files are stripped.

| Artifact | `PAG_BUILD_PAGX=OFF` | `PAG_BUILD_PAGX=ON` | Difference |
|---|---|---|---|
| `libpag` AAR (arm64-v8a, armeabi, armeabi-v7a, x86_64) | 7.66 MiB | 11.80 MiB | +4.14 MiB |
| `libpag` AAR, `jni/arm64-v8a/libpag.so` | 3.88 MiB | 6.76 MiB | +2.88 MiB |
| `libpag` AAR, `jni/armeabi-v7a/libpag.so` | 2.65 MiB | 4.67 MiB | +2.02 MiB |
| `libpag` AAR, `jni/x86_64/libpag.so` | 3.94 MiB | 6.86 MiB | +2.92 MiB |
| `libpag.framework/libpag` (arm64) | 11.41 MiB | 15.15 MiB | +3.73 MiB |
| `libpag-pagx-ui` AAR | — | 82.3 KiB | — |
| `libpag-pagx-compose` AAR | — | 63.8 KiB | — |
| `PAGXSwiftUI` object file (arm64) | — | 250.8 KiB | — |

## Performance baseline

The SDK records four numbers in its own test suites and enforces no threshold on them. Run the
suites on the device you want to measure.

| Metric | Where it is recorded |
|---|---|
| First frame of one 375×667 scene | `PAGXBindingTest.perf_first_frame` (Android) and `PAGXBindingTests.testPerfFirstFrame` (iOS): the time from creating the render target and attaching its window to the first-frame callback, with the asset already loaded. Five runs are logged with their median, and the first run includes creating the shared GPU device. |
| Steady frame time | `perf_steady_frame` / `testPerfSteadyFrame`: the frames drawn into the window during two seconds after a half-second warm-up, and the average time per frame. |
| Memory added per window | `shared_device_many_views` / `testSharedDeviceManyViews`: the growth of the process footprint (iOS) or PSS (Android) on a page with 50 small and 5 wide windows, divided by the window count. |
| First frame of that page | the same case: the time from creating the first window to the last first-frame callback. |

## Building from source

- Android: `cd android && ./gradlew :libpag:assembleRelease` builds the core AAR, and
  `./gradlew publishToMavenLocal` writes the three coordinates into the local Maven repository.
  Pass `-PtgfxDir=<tgfx checkout>` to link a local tgfx that provides APIs that are not released
  yet; without the property the bundled `third_party/tgfx` is used. Inside the Gradle build the
  modules depend on each other with `api`, so a source build resolves them transitively.
- iOS: `ios/gen_ios` generates the Xcode project and passes every `-D` argument on to CMake, for
  example `-DTGFX_DIR=<tgfx checkout>`; `ios/PAGXSwiftUI/build_xcframework.sh` builds the
  `libpag.xcframework` that the Swift Package uses while developing.
