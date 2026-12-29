for (const name of JSON.parse(atob("WyJtYWNybzp4IiwibWFjcm86IiwibWFjcm86L2EvYi5qcyJd")))
  try {
    await import(name);
    console.log("loaded");
  } catch (error) {
    console.log(typeof error.message, error.message.length > 0);
  }
