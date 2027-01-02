English | [简体中文](./README.zh_CN.md)

# pag-ios

A minimal project that demonstrates how to integrate the libpag library into your iOS project.

## Prerequisites

Before you begin building the demo project, please make sure to carefully follow the instructions
provided in the [README.md](../README.md) file located in the root directory. That documentation
will guide you through the necessary steps to configure your development environment.

## Build & Run

Run the following command in the ios/ directory or simply double-click on it:

```
./gen_ios
```

This will generate an XCode project for iPhone devices. If you prefer to generate a project for the
simulator, use the following command instead:

```
./gen_simulator
```

This will generate a simulator project for the native architecture, for example, `arm64` for
Apple Silicon Macs and `x64` for Intel Macs. If you want to generate a project for the specific
architecture, you can use the `-a` option, for example:

```
./gen_simulator -a x64
```

Additionally, you can pass cmake options using the `-D` option. For example, if you want to generate
a project with webp encoding support, please run the following command:

```
./gen_ios -DPAG_USE_WEBP_ENCODE=ON
```

### Selecting the Metal backend

By default the generated project uses the OpenGL backend. To build with the Metal backend instead,
pass `-DPAG_USE_METAL=ON`:

```
./gen_ios -DPAG_USE_METAL=ON
./gen_simulator -DPAG_USE_METAL=ON
```

The Metal backend requires iOS 15 or later and is arm64-only. The deployment target of the
generated libpag project is raised to 15.0 automatically when Metal is selected, so no extra
flags are needed. The simulator build therefore only works on Apple Silicon Macs. Note that the
PAGViewer demo target keeps its default deployment target — bump it to 15.0 in Xcode if you plan
to run the demo with Metal on devices older than iOS 15.

### Building for Mac Catalyst

Use the following command to generate a Mac Catalyst project:

```
./gen_maccatalyst
```

Mac Catalyst has no OpenGL ES, so this project always uses the Metal backend and ignores
`-DPAG_USE_OPENGL=ON`. It requires Mac Catalyst 15.0 (macOS 12) or later. Select the
"My Mac (Mac Catalyst)" destination in XCode before running the demo. The project targets the native
architecture by default. Pass `-a x64` or `-a arm64` to choose another one.

To package an `xcframework` that contains the iOS, simulator and Mac Catalyst slices, run the
following command in the root directory:

```
node build_pag -p ios --xcframework --maccatalyst
```

The Mac Catalyst slice uses Metal even if the iOS slices are built with OpenGL, so it exposes
`[PAGSurface FromLayer:]` with a `CAMetalLayer` instead of a `CAEAGLLayer`.

To run the Mac Catalyst tests:

```
cmake -G Ninja -B cmake-build-catalyst -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
      -DPLATFORM=MAC_CATALYST_ARM64 \
      -DCMAKE_TOOLCHAIN_FILE=third_party/vendor_tools/ios.toolchain.cmake
cmake --build cmake-build-catalyst --target PAGCatalystTest
./cmake-build-catalyst/PAGCatalystTest.app/Contents/MacOS/PAGCatalystTest
```

At last, launch XCode and open the ios/PAGViewer.xcworkspace. You'll be ready to go!
