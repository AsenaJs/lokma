for (const name of ["Array", "ArrayBuffer", "Bytes", "Blob", "FormData", "JSON", "Text"]) {
  try {
    console.log(name, await (Bun as any)["readableStreamTo" + name](5));
  } catch (error: any) {
    console.log(name, error.name);
  }
}
