try {
  await Bun.file(atob("czM6Ly9iL2s=")).text();
} catch (error: any) {
  console.log(error.code);
}
