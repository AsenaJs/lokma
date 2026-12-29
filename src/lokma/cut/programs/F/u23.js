const cookie = new Bun.Cookie("a", "b", JSON.parse(process.env.GIVEN));
for (const value of Object.values(cookie.toJSON())) if (value && typeof value === "object") console.log(String(value));
