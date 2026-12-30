try {
  await import("file://bücher.example/x");
} catch (error) {
  console.log(error.name);
}
