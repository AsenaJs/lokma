const { at } = Bun.TOML.parse("at = 1979-05-27T07:32:00Z");
console.log(String(at.toZonedDateTimeISO(process.env.PLACE)));
