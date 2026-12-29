const calls: Record<string, () => unknown> = {
  array: () => Bun.readableStreamToArray({} as any),
  buffer: () => Bun.readableStreamToArrayBuffer(1 as any),
  bytes: () => Bun.readableStreamToBytes(undefined as any),
  blob: () => Bun.readableStreamToBlob(null as any),
  json: () => Bun.readableStreamToJSON("x" as any),
  form: () => Bun.readableStreamToFormData({} as any),
};
for (const name in calls)
  try {
    console.log(name, String(await calls[name]()));
  } catch (error: any) {
    console.log(name, error.name, error.message);
  }
