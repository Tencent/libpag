import './utils/polyfills';
import { PAGBind } from './binding';
import * as types from './types';
import createPAG from './wasm/libpag';
import { createPAGInitError, isWasmFeatureSupported, UNSUPPORTED_WASM_MESSAGE } from './utils/wasm-compat';
import { WebAssemblyQueue } from './utils/queue';
import { isModuleWebGPUBackend } from './core/backend-context';

export interface ModuleOption {
  /**
   * Link to wasm file.
   */
  locateFile?: (file: 'libpag.wasm') => string;
  /**
   * WebGPU build only. Provide a host-created GPUDevice so that libpag shares it with the host
   * engine. This is required when wrapping host textures via PAGSurface.fromTexture /
   * PAGImage.fromTexture, because WGPUTexture carries no device back-reference. If omitted,
   * libpag requests a device via navigator.gpu on its own.
   */
  webGPUDevice?: types.WebGPUDeviceLike;
}

// Minimal WebGPU typings. lib.dom of TypeScript ~5.0 does not ship WebGPU declarations.
interface WebGPUAdapterLike {
  requestDevice: () => Promise<types.WebGPUDeviceLike>;
}

interface NavigatorWithGPU extends Navigator {
  gpu?: {
    requestAdapter: () => Promise<WebGPUAdapterLike | null>;
  };
}

const initWebGPUDevice = async (module: types.PAG, webGPUDevice?: types.WebGPUDeviceLike): Promise<void> => {
  if (webGPUDevice) {
    module.preinitializedWebGPUDevice = webGPUDevice;
    return;
  }
  if (typeof navigator === 'undefined') {
    throw new Error('WebGPU is not supported in this browser. Please use the WebGL build of libpag.');
  }
  const nav = navigator as NavigatorWithGPU;
  if (!nav.gpu) {
    throw new Error('WebGPU is not supported in this browser. Please use the WebGL build of libpag.');
  }
  const adapter = await nav.gpu.requestAdapter();
  if (!adapter) {
    throw new Error('WebGPU adapter request failed. Please use the WebGL build of libpag.');
  }
  module.preinitializedWebGPUDevice = await adapter.requestDevice();
};

/**
 * Initialize pag webassembly module.
 */
const PAGInit = (moduleOption: ModuleOption = {}): Promise<types.PAG> => {
  if (!isWasmFeatureSupported()) {
    return Promise.reject(new Error(UNSUPPORTED_WASM_MESSAGE));
  }
  return createPAG(moduleOption)
    .catch((error: any) => {
      console.error(error);
      throw createPAGInitError(error);
    })
    .then(async (module: types.PAG) => {
      if (isModuleWebGPUBackend(module) === true) {
        // The GPUDevice must be preinitialized on the JS side before any rendering call,
        // because tgfx picks it up synchronously via emscripten_webgpu_get_device().
        await initWebGPUDevice(module, moduleOption.webGPUDevice);
      }
      PAGBind(module);
      module.webAssemblyQueue = new WebAssemblyQueue();
      module.globalCanvas = new module.GlobalCanvas();
      module.PAGFont.registerFallbackFontNames();
      return module;
    });
};

export { PAGInit, types };
