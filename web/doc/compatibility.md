# 兼容性情况

| [<img src="https://raw.githubusercontent.com/alrra/browser-logos/master/src/chrome/chrome_48x48.png" alt="Chrome" width="24px" height="24px" />](http://godban.github.io/browsers-support-badges/)<br/>Chrome | [<img src="https://raw.githubusercontent.com/alrra/browser-logos/master/src/safari/safari_48x48.png" alt="Safari" width="24px" height="24px" />](http://godban.github.io/browsers-support-badges/)<br/>Safari | [<img src="https://raw.githubusercontent.com/alrra/browser-logos/master/src/chrome/chrome_48x48.png" alt="Chrome" width="24px" height="24px" />](http://godban.github.io/browsers-support-badges/)<br/>Chrome for Android | [<img src="https://raw.githubusercontent.com/alrra/browser-logos/master/src/safari/safari_48x48.png" alt="Safari" width="24px" height="24px" />](http://godban.github.io/browsers-support-badges/)<br/>Safari on iOS |
| ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Chrome >= 85                                                                                                                                                                                                  | Safari >= 15                                                                                                                                                                                                  | Android >= 7.0                                                                                                                                                                                                            | iOS >= 15                                                                                                                                                                                                            |

libpag Web端是基于 WebAssembly + WebGL实现，并通过适配 Web 平台能力来支持 libpag 全能力，以上的兼容表仅代表可以运行的兼容性。

libpag 的渲染性能受以下条件影响：

- PAG 动效文件的复杂度
- libpag 调用方式
- Web 浏览器环境

本文主要讲解 libpag Web端在各个浏览器中的性能，以及一些兼容兜底方案。

> 注册软件解码器 ffavc 需要加载多一个 wasm 文件，会增加内存和 CPU 占用。

## 低版本系统与旧浏览器降级

当前 wasm 构建依赖 Safari 15（iOS 15）及以上版本才支持的 WebAssembly 特性（bulk memory、non-trapping float-to-int 等），iOS 15 以下的 Safari / WKWebView 无法运行。对于能够加载并解析 SDK JavaScript 的浏览器，`PAGInit` 会在下载 wasm 文件前进行能力检测，检测失败时直接 reject 并给出明确错误提示（包含 `iOS 15 / Safari 15` 信息）。

能力检测通过不代表 wasm 资源有效。错误路径返回 HTML、资源损坏或截断同样会产生 `CompileError`；此时错误会提示先检查 wasm 文件路径和内容，并保留原始错误详情，不会直接判定浏览器不兼容。确认资源有效后，再检查浏览器的 WebAssembly 特性支持；不提供 `validate()` 的微信小程序环境也需要在实例化失败后排查这两类原因。

更早的浏览器（例如 Safari 13.0 / iOS 13.3）无法解析当前 bundle 中的 optional chaining 等 JavaScript 语法，SDK 会在脚本解析阶段失败，`window.libpag` 不会建立。这种失败发生在调用 `PAGInit` 之前，不能仅靠 `PAGInit().catch(...)` 兜底。

接入方应默认显示不依赖 WebAssembly 的降级资源，只有在动效初始化和首帧渲染成功后才隐藏：

- 静态图：PNG / WebP 封面或首帧，兼容性最好；
- 动图：APNG / GIF / 动态 WebP，无需 WebAssembly；
- 视频：MP4 / WebM，使用 `<video autoplay muted loop playsinline>` 播放；iOS Safari 与微信内置浏览器需要同时设置 `muted` 和 `playsinline`，在省电模式或微信中可能还需要在用户交互后再调用 `play()`。

下面的加载代码本身使用 ES5 语法，覆盖脚本加载失败、SDK 未导出、初始化同步异常和 Promise reject。页面需预先提供 `id="pag-fallback"` 的降级资源节点，并按部署位置调整 `script.src`；使用此方式时，不要再通过另一个 `<script>` 标签提前加载 SDK。

```js
function showFallback(error) {
  document.getElementById('pag-fallback').style.display = 'block';
  if (window.console && typeof window.console.warn === 'function') {
    window.console.warn(error);
  }
}

function startPAG() {
  if (!window.libpag || typeof window.libpag.PAGInit !== 'function') {
    showFallback(new Error('libpag SDK failed to load or parse.'));
    return;
  }
  try {
    window.libpag.PAGInit().then(function (PAG) {
      // 在这里初始化播放；仅在首帧渲染成功后隐藏 pag-fallback。
    }).catch(showFallback);
  } catch (error) {
    showFallback(error);
  }
}

var script = document.createElement('script');
script.src = './lib/libpag.umd.js';
script.onload = startPAG;
script.onerror = showFallback;
document.head.appendChild(script);
```

## 桌面端

### Chrome (Win/Mac)

性能表现良好

### Safari (Mac)

性能表现良好

### Firefox (Win/Mac)

除带 BMP 序列帧的 PAG 动效文件外，性能表现良好。

因为 Firefox 的 Video 标签无法解析 PAG 动效文件中 BMP 序列帧转化而成的视频，所以需要注册软件解码器 ffavc 来解析。[示例Demo](https://github.com/libpag/pag-web/blob/main/pages/software-decoder.html)

## 移动端

###  Safari (iOS)

除带 BMP 序列帧的 PAG 动效文件外，性能表现良好。

libpag 解析带 BMP 序列帧的 PAG 动效文件调用了 Video 标签的 blobURL 属性解码视频，而在 iOS Safari 浏览器上当 blobURL 为 src 的 Video 时，会存在“播放到视频末尾掉帧”、“修改currentTime后currentTime属性不变化，而video画面渲染成功”等BUG。

而且当 iOS 设备处于省电模式或者在微信浏览器中，存在“用户与页面交互之后才可以使用 Video 标签进行视频播放”的规则限制，所以，使用播放动效的场景需要经过用户交互之后播放。

以上两个环境兼容性的影响，可以使用注册软件解码器 ffavc 解析视频来规避，也是当前推荐的方案。[示例Demo](https://github.com/libpag/pag-web/blob/main/pages/software-decoder.html)

### Chrome (Android)

除带 BMP 序列帧的 PAG 动效文件外，性能表现良好。

部分 Android 设备和在微信浏览器中，存在“用户与页面交互之后才可以使用 Video 标签进行视频播放”的规则限制，所以，使用播放动效的场景需要经过用户交互之后播放。

这里也使用注册软件解码器 ffavc 解析视频来规避，但是 ffavc 软解码在 Android 设备中的性能表现较差，所以我们并不推荐使用这个方案，后续我们会努力寻求更优秀的方案来覆盖这个场景。暂时需要接入方从业务场景中引导用户产生交互来规避“用户与页面交互之后才可以使用 Video 标签进行视频播放”的规则限制。

### Android 原生浏览器

因为各个厂商都有自己的自带浏览器，而自带浏览器的环境除了会收到厂商浏览器实现差异影响还会受到GPU芯片差异影响。所以，我们暂时没有计划对这部分机器进行兼容，我们首要的精力会放在主流的浏览器中。
