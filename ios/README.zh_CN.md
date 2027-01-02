[English](./README.md) | 简体中文

# pag-ios

这是一个用于演示将 libpag 库集成到 iOS 项目中的最小化的项目。

## 前置条件

在开始构建演示项目之前，请确保仔细阅读位于根目录中的 [README.md](../README.md) 文件中的说明。该文档将指导您完成配置
开发环境的必要步骤。

## 构建和运行

在 ios/ 目录中运行以下命令，或者直接双击它：

```
./gen_ios
```

这个命令会生成一个可以运行在 iPhone 真机上的 XCode 工程。如果您希望生成一个运行在模拟器上的项目，可以用以下命令：

```
./gen_simulator
``` 

这个命令会默认生成运行在本机架构上的模拟器项目，例如在 Apple Silicon 设备上是 `arm64`，而在 Intel 设备上是 `x64`。
如果您想要指定生成项目的架构，可以使用 `-a` 参数：

```
./gen_simulator -a x64
```

此外，您也可以使用 `-D` 选项传递 cmake 选项。例如，想生成一个带有 webp 编码支持的项目，可以运行以下命令：

```
./gen_ios -DPAG_USE_WEBP_ENCODE=ON
```

### 选择 Metal 后端

默认情况下生成的项目使用 OpenGL 后端。如需改用 Metal 后端，传入 `-DPAG_USE_METAL=ON`：

```
./gen_ios -DPAG_USE_METAL=ON
./gen_simulator -DPAG_USE_METAL=ON
```

Metal 后端要求 iOS 15 及以上版本，且仅支持 arm64 架构。选择 Metal 时部署目标会自动提升到 15.0，
无需额外参数。因此模拟器构建仅支持 Apple Silicon 设备。注意 PAGViewer demo target 仍保持其默认
部署目标——如果需要在低于 iOS 15 的设备上用 Metal 运行该 demo，请在 Xcode 里手动将其提升到 15.0。

### 构建 Mac Catalyst 版本

使用以下命令生成 Mac Catalyst 工程：

```
./gen_maccatalyst
```

Mac Catalyst 没有 OpenGL ES，因此该工程始终使用 Metal 后端，并忽略 `-DPAG_USE_OPENGL=ON`。它要求
Mac Catalyst 15.0（macOS 12）及以上版本。运行 demo 前请在 XCode 中选择 "My Mac (Mac Catalyst)"。
工程默认使用本机架构，可以通过 `-a x64` 或 `-a arm64` 指定其他架构。

如需打包同时包含 iOS、模拟器和 Mac Catalyst 的 `xcframework`，请在根目录运行：

```
node build_pag -p ios --xcframework --maccatalyst
```

即使 iOS 部分使用 OpenGL 构建，Mac Catalyst 部分也会使用 Metal，因此它的 `[PAGSurface FromLayer:]`
接收 `CAMetalLayer`，iOS 部分则接收 `CAEAGLLayer`。

运行 Mac Catalyst 测试：

```
cmake -G Ninja -B cmake-build-catalyst -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
      -DPLATFORM=MAC_CATALYST_ARM64 \
      -DCMAKE_TOOLCHAIN_FILE=third_party/vendor_tools/ios.toolchain.cmake
cmake --build cmake-build-catalyst --target PAGCatalystTest
./cmake-build-catalyst/PAGCatalystTest.app/Contents/MacOS/PAGCatalystTest
```

最后，启动 XCode 并打开 ios/PAGViewer.xcworkspace 即可。
