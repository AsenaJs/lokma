const names = ["SIGINT"];
names.push("SIGTERM", "message");
names.forEach(name =>
  process.on(name, (told: any) => {
    console.log("heard", told.told);
    process.exit(0);
  }),
);
