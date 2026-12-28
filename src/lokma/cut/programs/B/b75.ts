try {
  Bun.resolveSync("./_nothing", "/");
} catch (error: any) {
  console.log(error.name);
}
