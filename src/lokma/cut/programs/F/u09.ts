for (const options of JSON.parse(atob("W3sibnVtYmVyaW5nU3lzdGVtIjoiYXJhYiJ9LHsiY2FsZW5kYXIiOiJqYXBhbmVzZSJ9XQ==")))
  try {
    console.log((1.5).toLocaleString("en", options), new Date(0).toLocaleDateString("en", { ...options, timeZone: "UTC" }));
  } catch (error: any) {
    console.log(error.name, error.message);
  }
