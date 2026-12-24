try {
  process.emitWarning("one", { detail: { a: 1 } } as any);
} catch (error: any) {
  console.log(error.name, error.code, error.message);
}
