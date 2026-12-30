process.on("unhandledRejection", reason => console.log("seen", reason));
Promise.reject({ a: 1 });
