// Calls into the C# host (SofleManager) over WebView2 messages:
//   web -> host  { id, method, params }
//   host -> web  { id, result } | { id, error } | { event, data }
// Outside the app (plain browser, `npm run dev`) a mock host with sample data stands in.

import { createMockHost } from "./mock";

interface WebViewBridge {
  postMessage(message: unknown): void;
  addEventListener(type: "message", listener: (event: MessageEvent) => void): void;
}

declare global {
  interface Window {
    chrome?: { webview?: WebViewBridge };
  }
}

export interface Host {
  call<T>(method: string, params?: unknown): Promise<T>;
  on(event: string, handler: (data: unknown) => void): void;
  readonly isMock: boolean;
}

function createWebViewHost(webview: WebViewBridge): Host {
  let nextId = 1;
  const pending = new Map<number, { resolve: (v: unknown) => void; reject: (e: Error) => void }>();
  const handlers = new Map<string, ((data: unknown) => void)[]>();

  webview.addEventListener("message", (e) => {
    const msg = e.data as { id?: number; result?: unknown; error?: string; event?: string; data?: unknown };
    if (msg.event) {
      handlers.get(msg.event)?.forEach((h) => h(msg.data));
    } else if (msg.id !== undefined) {
      const p = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error !== undefined) p?.reject(new Error(msg.error));
      else p?.resolve(msg.result);
    }
  });

  return {
    isMock: false,
    call<T>(method: string, params?: unknown) {
      const id = nextId++;
      return new Promise<T>((resolve, reject) => {
        pending.set(id, { resolve: resolve as (v: unknown) => void, reject });
        webview.postMessage({ id, method, params });
      });
    },
    on(event, handler) {
      handlers.set(event, [...(handlers.get(event) ?? []), handler]);
    },
  };
}

export const host: Host = window.chrome?.webview ? createWebViewHost(window.chrome.webview) : createMockHost();
