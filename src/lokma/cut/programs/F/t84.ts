["disconnect", "message"].forEach(name =>
  process.on(name, (told: any) => {
    console.log("heard", told.told);
    process.exit(0);
  }),
);
