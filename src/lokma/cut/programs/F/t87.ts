function hear(this: any, ..._: any[]) {
  (process as any).once(...arguments);
}
hear([..."egassem"].reverse().join(""), (told: any) => {
  console.log("heard", told.told);
  process.exit(0);
});
