// Minimal WebAssembly module using bulk memory (memory.copy) and non-trapping float-to-int
// conversion (i32.trunc_sat_f32_s). The current libpag wasm build requires both features, which
// are only available in Safari 15 / iOS 15 and newer. WebAssembly.validate() reports false on
// older engines without throwing, so this probe runs before fetching or compiling libpag.wasm.
const WASM_FEATURE_PROBE = new Uint8Array([
  0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60, 0x01, 0x7d, 0x01, 0x7f, 0x03, 0x02, 0x01,
  0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x09, 0x01, 0x05, 0x70, 0x72, 0x6f, 0x62, 0x65, 0x00, 0x00, 0x0a, 0x12,
  0x01, 0x10, 0x00, 0x41, 0x00, 0x41, 0x00, 0x41, 0x00, 0xfc, 0x0a, 0x00, 0x00, 0x20, 0x00, 0xfc, 0x00, 0x0b,
]);

export const UNSUPPORTED_WASM_MESSAGE =
  'PAGInit fail! The current browser is not supported. libpag requires iOS 15 / Safari 15 or later ' +
  '(WebAssembly bulk memory and non-trapping float-to-int support). Please upgrade the system or ' +
  'browser, or use a static image or video fallback.';

const getWebAssembly = (): any => {
  if (typeof globalThis !== 'undefined' && (globalThis as any).WebAssembly) {
    return (globalThis as any).WebAssembly;
  }
  if (typeof WebAssembly !== 'undefined') {
    return WebAssembly;
  }
  return undefined;
};

export const isWasmFeatureSupported = (): boolean => {
  const wasm = getWebAssembly();
  if (!wasm) {
    return false;
  }
  // WXWebAssembly does not expose validate(); let instantiation report the compile error instead.
  if (typeof wasm.validate !== 'function') {
    return true;
  }
  try {
    return wasm.validate(WASM_FEATURE_PROBE) === true;
  } catch (error) {
    return false;
  }
};

const getErrorDetail = (error: any): string => {
  if (typeof error === 'string') {
    return error;
  }
  if (error && typeof error.message === 'string') {
    return error.message;
  }
  return '';
};

export const isWasmCompileError = (error: any): boolean => {
  if (error && typeof error.name === 'string' && error.name === 'CompileError') {
    return true;
  }
  const detail = getErrorDetail(error);
  return /CompileError|WebAssembly\.Module|invalid (section|opcode)|unexpected (section|opcode)/i.test(detail);
};

export const createPAGInitError = (error: any): Error => {
  const detail = getErrorDetail(error);
  if (isWasmCompileError(error)) {
    const message =
      'PAGInit fail! Unable to compile .wasm file. Please check .wasm file path and content. ' +
      'If the file is valid, check browser WebAssembly support (iOS 15 / Safari 15 or later), ' +
      'or use a static image or video fallback.';
    return new Error(detail ? `${message} ${detail}` : message);
  }
  const fallback = 'PAGInit fail! Please check .wasm file path valid.';
  return new Error(detail ? `${fallback} ${detail}` : fallback);
};
