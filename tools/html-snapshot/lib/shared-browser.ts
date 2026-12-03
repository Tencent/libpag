// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { newPage, type Browser, type EngineWrapper, type NewPageOptions } from './browser-engine';
import type { ConversionTask, OwnedResource } from './conversion-task';

/** A server or batch owns the process. Each input owns its context and page. */
export class SharedBrowser {
  private current?: EngineWrapper;
  private starting?: Promise<EngineWrapper>;
  private closing?: Promise<void>;
  private closed = false;
  private readonly lost = new WeakSet<Browser>();

  constructor(private launch: () => Promise<EngineWrapper>) {}

  private connected(browser: Browser): boolean {
    return !this.lost.has(browser) && (browser.isConnected?.() ?? browser.connected ?? true);
  }

  async get(): Promise<EngineWrapper> {
    if (this.closed) throw new Error('Shared browser is closed');
    if (this.current && this.connected(this.current.browser)) return this.current;
    if (!this.starting) {
      this.starting = this.launch().then(async handle => {
        if (this.closed) {
          await handle.browser.close();
          throw new Error('Shared browser is closed');
        }
        this.current = handle;
        handle.browser.once?.('disconnected', () => {
          this.lost.add(handle.browser);
          if (this.current === handle) this.current = undefined;
        });
        return handle;
      }).finally(() => { this.starting = undefined; });
    }
    return this.starting;
  }

  async context(task: ConversionTask): Promise<OwnedResource<EngineWrapper>> {
    task.checkpoint();
    let handle = await this.get();
    let retried = false;
    let owned: OwnedResource<Browser>;
    const create = () => {
      const { engine, browser } = handle;
      return task.own<Browser>(() => engine === 'playwright' ? browser.newContext() : browser.createBrowserContext(),
        async context => {
          try { await context.close(); }
          catch (error) { if (this.connected(browser)) throw error; }
        });
    };
    const recover = async (error: unknown) => {
      task.checkpoint();
      if (retried || this.connected(handle.browser)) throw error;
      retried = true;
      handle = await this.get();
    };
    try { owned = await create(); }
    catch (error) { await recover(error); owned = await create(); }
    const wrapper: EngineWrapper = { engine: handle.engine, browser: owned.value, openPage: async (options?: NewPageOptions) => {
      const open = () => newPage({ engine: handle.engine, browser: owned.value }, options);
      try { return await open(); }
      catch (error) {
        await recover(error);
        await owned.close();
        owned = await create();
        wrapper.browser = owned.value;
        return open();
      }
    } };
    return { value: wrapper, close: () => owned.close() };
  }

  close(): Promise<void> {
    this.closed = true;
    return this.closing ??= Promise.all([
      this.current?.browser.close(), this.starting?.catch(() => {}),
    ]).then(() => {});
  }
}
