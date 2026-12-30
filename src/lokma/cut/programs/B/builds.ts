export async function ask() {
  try {
    const { success } = await Bun.build({ entrypoints: [import.meta.dir + "/mac.ts"] });
    return success;
  } catch (error: any) {
    return error.message;
  }
}
