const timer = setTimeout(() => console.log("late"), -1);
console.log(typeof timer.ref);
