import * as b from "../../codegen/bindgen-lib.ts";
import { EventTarget } from "../../jsc/webcore/EventTarget.bind.ts";

/** A method of an open view. Its body checks `this`, for the error that Bun throws. */
const method = { returns: b.any, capability: "js", throws: true, invalidThis: "accept" } as const;
const state = { getter: b.any, capability: "heap", throws: true, invalidThis: "undefined" } as const;
const eventHandler = {
  getter: b.any,
  capability: "heap",
  throws: true,
  passThis: true,
  setter: { capability: "js" },
} as const;
const close = { ...method, rustName: "close" } as const;

export const WebView = b.class({
  rustPath: "crate::webview::web_view::WebViewRef",
  rustTarget: "crate::webview::web_view::WebView",
  extends: EventTarget,
  webIDL: true,
  removable: "WebView",
  thisValue: "this_value",
  construct: {
    args: { options: b.any },
    length: 1,
    passStructure: "onDemand",
    capability: "js",
    throws: true,
  },
  internalFields: {
    pendingNavigate: b.any,
    pendingEval: b.any,
    pendingScreenshot: b.any,
    pendingMisc: b.any,
    pendingCdp: b.any,
    onNavigated: b.any,
    onNavigationFailed: b.any,
    onConsole: b.any,
  },
  proto: {
    navigate: { args: { url: b.any }, ...method },
    evaluate: { args: { script: b.any }, ...method },
    screenshot: { args: { options: b.any }, length: 0, ...method },
    cdp: { args: { method: b.any, params: b.any }, length: 1, ...method },
    click: { args: { first: b.any, second: b.any, third: b.any }, length: 2, ...method },
    type: { args: { text: b.any }, ...method },
    press: { args: { key: b.any, options: b.any }, length: 1, ...method },
    scroll: { args: { dx: b.any, dy: b.any }, ...method },
    scrollTo: { args: { selector: b.any, options: b.any }, length: 1, ...method },
    resize: { args: { width: b.any, height: b.any }, ...method },
    goBack: method,
    goForward: method,
    reload: method,
    close: close,
    url: state,
    title: state,
    loading: state,
    onNavigated: eventHandler,
    onNavigationFailed: eventHandler,
    "@@dispose": { ...close, name: "close" },
  },
  static: {
    closeAll: { args: {}, enumerable: false },
  },
});
