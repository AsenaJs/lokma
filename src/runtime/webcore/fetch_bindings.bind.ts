import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::webcore::fetch_bindings" });

const classes = { returns: b.any, capability: "heap", throws: true } as const;

/** `[Response, Request, Blob, Headers, FormData, File]`, for `node-fetch`. */
export const nodeFetch = b.fn(classes);

/**
 * `[Response, Request, Headers, FormData, File, URL, AbortSignal, URLSearchParams, WebSocket,
 * CloseEvent, ErrorEvent, MessageEvent]`, for `undici`.
 */
export const undici = b.fn(classes);
