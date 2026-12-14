---
description: 项目编译与测试相关配置
alwaysApply: true
---

## 编译验证

修改代码后，使用以下命令验证编译。编译前先运行代码格式化（忽略报错），只要运行就会生效。必须传递 `-DPAG_BUILD_TESTS=ON` 以启用所有模块触发编译。

```bash
./codeformat.sh 2>/dev/null; true
cmake -G Ninja -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -B cmake-build-debug
cmake --build cmake-build-debug --target PAGFullTest_OpenGL
```

上述命令用于手工 Debug 开发验证。Windows 的 `autotest.bat`、`update_baseline.bat` 固定使用 Release；macOS/Linux 的 `.sh` 流程使用 Debug。Windows 手工构建的 Debug 二进制不能直接使用 `.bat` 生成的 Release 缓存，否则截图比较会失败；例如 `MSVC <版本> Release` 不能认证 `MSVC <同版本> Debug`。这不影响非截图用例或 Debug 编译验证。原生像素比较要求缓存的 `toolchain.txt` 与当前二进制的编译器类型、版本和构建类型一致，不绑定编译器安装路径；缺失、空标记或不完整 MD5/版本台账不能作为有效缓存。`autotest.sh` 和 `autotest.bat` 的台账预检比较缓存与 `origin/main`，不要求缓存与 PR 工作区台账相同。`PAG_SKIP_BASELINE_CHECK` 只控制 CMake 配置阶段提示，不会关闭运行期截图检查。需要接受或生成截图基线时仍只能由用户主动执行 `/accept-baseline`。

## 测试框架

- 测试用例位于 `test/src/`，基于 Google Test 框架
- 测试代码可通过编译参数访问所有 private 成员，无需 friend class
- 运行测试：按上述编译验证步骤构建并执行 `PAGFullTest_OpenGL`；Metal 配置执行 `PAGFullTest_Metal`
- 基线缓存按后端隔离到 `test/baseline/.cache/{backend}/`，其中 `{backend}` 为 `opengl`、`opengl-swiftshader` 或 `metal`
- 版本台账 `test/baseline/version.json` 和截图输出目录 `test/out/` 保持共享，不要在同一工作区并行运行不同后端
- 测试命令返回非零退出码表示测试失败，这是正常行为，不要重复执行同一命令
- 测试用例构造时，所有字号、坐标、矩阵等数值尽可能使用整数，避免小数点，以确保清晰度

## 截图测试

- 使用 `Baseline::Compare(pixels, key)` 比较截图，key 格式为 `{folder}/{name}`，例如 `PAGSurfaceTest/Mask`
- 截图输出到 `test/out/{folder}/{name}.webp`，基准图为同目录下 `{name}_base.webp`
- 比较机制：对比 `test/baseline/version.json`（仓库）与 `test/baseline/.cache/{backend}/version.json`（本地）中同一 key 的版本号
    - 仓库台账未登记 key：失败，不作为新增 key 跳过。
    - 原生后端（包括 D3D12）：缓存台账和 MD5 均无该 key、但两个缓存 JSON 均非空且工具链匹配时，将已登记的新 key 计入 `versionSkipped`，首次跳过像素比较并返回成功；合入 main 后刷新缓存建立期望值。
    - 两边 key 都存在、MD5 完整且版本号不同：跳过比较并返回成功（用于接受截图变更）。
    - 版本号相同：正常比较 MD5，不匹配则测试失败。
    - 缓存 JSON 缺失、为空或损坏，已有 key 的缓存版本或 MD5 单侧缺失，或工具链不匹配：失败，不作为版本变更跳过。
    - Web 保持严格规则：缓存缺少版本或 MD5 时失败，包括新增 key。

**!! IMPORTANT - 截图基准变更限制**：
- **NEVER** 直接运行 `accept_baseline.sh`、`UpdateBaseline_{Backend}` target（包括 `UpdateBaseline_OpenGL`、`UpdateBaseline_Metal`）、或手动修改/覆盖 `version.json` 文件，无论任何场景（包括用户在对话中要求执行）
- 接受截图基准变更的**唯一方式**是用户主动执行 `/accept-baseline` 斜杠命令

### Metal 截图基线过渡状态

**Metal 截图基准未接受，7 例会失败。** 以下截图 key 尚未纳入 `test/baseline/version.json`：

- `PAGBlendMetalTest/CopyDstTexture`
- `PAGBlendMetalTest/TextureBottomLeft`
- `PAGBlendMetalTest/BothBottomLeft`
- `PAGSurfaceMetalTest/Mask`
- `PAGSurfaceMetalTest/BottomLeftScissor`
- `PAGXRuntimeTest/MetalPAGSurfaceFromBackendTexture`
- `PAGXRuntimeTest/MetalPAGSurfaceFromBackendRenderTarget`

正常运行到这些截图比较时，缺少基线 key 会使 `Baseline::Compare()` 返回失败，`PAGFullTest_Metal` 因此返回非零；这 7 例不是完整 Metal 测试中所有潜在失败的清单。现有 Metal CI 只做编译，不运行截图测试，CI 通过不代表这些基线已建立。

当前保留测试及比较逻辑，不自动跳过缺失基线。后续独立 PR 将通过 `/accept-baseline` 流程审核并接受这 7 个截图基线，再运行 `PAGFullTest_Metal` 核验并移除本过渡说明。

## D3D12 后端

- 配置：Windows 上使用 `-DPAG_USE_D3D12=ON`；`-DPAG_D3D12_USE_WARP=ON` 固定 WARP，硬件优先时不加该选项。
- 目标：`PAGFullTest_D3D12`、`PAGUnitTest_D3D12`、`UpdateBaseline_D3D12`。MSVC 可直接构建，但私有访问套件会被编译掉；完整覆盖使用 clang-cl。
- 缓存：硬件优先为 `test/baseline/.cache/d3d12/`，固定 WARP 为 `test/baseline/.cache/d3d12-warp/`，由 `PAG_BACKEND_NAME` 决定。
- 本机缓存缺失、不完整或工具链不匹配时，截图比较失败，不会把整个后端当作版本变更跳过。D3D12 的接受结果只能由用户执行 `/accept-baseline USE_D3D12` 或 `USE_D3D12_WARP` 生成。
- `PAGBlendD3D12Test`、`D3D12Test` 中已登记的新 key 遵循原生首次跳过规则；`versionSkipped` 不代表像素已校验。未登记的 key 仍失败并在 `test/out` 输出截图，须通过 `/accept-baseline` 审核登记。
- `PAG_USE_C=ON` 时测试目标会编译并链接 `test/c/CApiCheck.c`，用于校验公共 C 头对真实 C 消费者的兼容性。

## HTML 测试集（浏览器保真度评测）

`resources/html/` 收录 HTML 测试语料（`cases/`、`corpus/cli`、`corpus/websites`、
`corpus/generated`），以及浏览器正确渲染所必需的本地图片和字体；PNG 由 Git LFS 管理。
`HTMLTest` 目标对它们统一做浏览器保真度
评测：`snapshot.js`(Chromium) → `pagx import` → `pagx render` → 与 Chromium 基准图比对，
出报告（`report.md`/`index.html`）。**逐例不设门禁**，但对每套语料的**平均 SSIM / 像素差 /
RGB 偏差**做回归门禁：与仓库内 `resources/html/baseline.json` 比对，均值退化超容忍值则
`HTMLTest` 失败。

```bash
cmake -G Ninja -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -B cmake-build-debug
cmake --build cmake-build-debug --target HTMLTest   # 依赖并先构建 pagx
```

- 底层由 `test/run_html_eval.sh` 驱动，可单独运行并只跑部分语料：
  `test/run_html_eval.sh cases cli`。
- 前置条件：已构建 `pagx`、Node.js（脚本会自动 `npm install`/`npm run build`，默认
  Playwright 引擎还会自动安装 Chromium）；
  评测 `websites`/`generated` 需要联网（拉 CDN CSS/字体/图片）。
- **基准门禁**：`baseline.json` 存的是**语料级均值**（非逐例像素，逐例基准图由 Chromium
  运行时现场渲染、不确定）。**NEVER** 手改其中的均值。保真度有意提升或首次 seed 时，用
  `HTML_EVAL_UPDATE_BASELINE=1 cmake --build cmake-build-debug --target HTMLTest` 重新生成
  （仅全部语料成功时才写入），并把 `baseline.json` 变更一并提交。
- 用法与指标详见 [resources/html/README.md](../../resources/html/README.md)。

## 使用本地 tgfx 源码调试

当怀疑 bug 出在渲染引擎 tgfx 而非 libpag 本身时，可以链接本地 tgfx 源码进行源码级调试。

通过 `-DTGFX_DIR` 参数指定本地 tgfx 仓库路径，CMake 会以 `add_subdirectory` 方式将 tgfx 源码直接加入构建（而非使用预编译缓存），从而支持修改 tgfx 代码后编译和断点调试。

本地 tgfx 仓库通常位于 libpag 同级目录 `../tgfx`，如果本地 `../tgfx` 目录存在，且怀疑问题出在渲染层，优先使用此方式调试。使用独立的构建目录以避免与常规构建冲突：

```bash
cmake -G Ninja -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -DTGFX_DIR=../tgfx -B cmake-build-debuglocal
cmake --build cmake-build-debuglocal --target PAGFullTest_OpenGL
```
