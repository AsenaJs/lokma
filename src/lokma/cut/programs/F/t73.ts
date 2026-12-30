setTimeout(() => {}, 2 ** 31).unref();
setTimeout(() => {}, -5);
setTimeout(() => {}, NaN);
