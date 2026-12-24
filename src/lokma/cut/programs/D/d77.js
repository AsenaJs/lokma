const f = new Intl.DateTimeFormat("en-US", { timeZone: "UTC", era: "narrow", month: "long", hour: "numeric" });
console.log(f.formatRange(new Date("1500-02-03T00:00:00Z"), new Date("1500-02-03T02:00:00Z")));
