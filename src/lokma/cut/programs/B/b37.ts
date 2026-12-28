console.log(new Bun.S3Client({ accessKeyId: "a", secretAccessKey: "b", bucket: "c" }).presign("k").startsWith("http"));
try {
  await Bun.file("s3://b/k").text();
} catch (error) {
  console.log(error.code);
}
