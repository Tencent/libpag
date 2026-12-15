// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { newPage, type Browser, type EngineWrapper, type NewPageOptions, type Page } from './browser-engine';
import type { ConversionTask, OwnedResource } from './conversion-task';

// Closing a context between target creation and attachment can leave Puppeteer's
// newPage() waiting for a target that no longer exists. Leave time for close()
// within the task's cleanup grace even if the driver stops responding.
const PAGE_CREATION_GRACE_MS = 2000;

export async function ownBrowserContext(task: ConversionTask, { engine, browser }: EngineWrapper,
    connected: (browser: Browser) => boolean = () => true): Promise<OwnedResource<EngineWrapper>> {
  const opening = new Set<Promise<Page>>();
  const owned = await task.own<Browser>(
    () => engine === 'playwright' ? browser.newContext() : browser.createBrowserContext(),
    async context => {
      if (opening.size) {
        let timer: ReturnType<typeof setTimeout> | undefined;
        try {
          await Promise.race([
            Promise.allSettled(opening),
            new Promise<void>(resolve => { timer = setTimeout(resolve, PAGE_CREATION_GRACE_MS); }),
          ]);
        } finally { clearTimeout(timer); }
      }
      try { await context.close(); }
      catch (error) { if (connected(browser)) throw error; }
    });
  const handle = { engine, browser: owned.value };
  const openPage = async (options?: NewPageOptions) => {
    task.checkpoint();
    const pending = newPage(handle, options);
    opening.add(pending);
    try { return await pending; }
    finally { opening.delete(pending); }
  };
  return { value: { ...handle, openPage }, close: owned.close };
}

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
    let owned: OwnedResource<EngineWrapper>;
    const create = () => ownBrowserContext(task, handle, browser => this.connected(browser));
    const recover = async (error: unknown) => {
      task.checkpoint();
      if (retried || this.connected(handle.browser)) throw error;
      retried = true;
      handle = await this.get();
    };
    try { owned = await create(); }
    catch (error) { await recover(error); owned = await create(); }
    const wrapper: EngineWrapper = { ...owned.value, openPage: async options => {
      try { return await newPage(owned.value, options); }
      catch (error) {
        await recover(error);
        await owned.close();
        owned = await create();
        wrapper.browser = owned.value.browser;
        return newPage(owned.value, options);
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
