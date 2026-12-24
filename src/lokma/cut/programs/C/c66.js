import { Worker, isMainThread, setEnvironmentData, getEnvironmentData, workerData } from "node:worker_threads";
if (isMainThread) {
  setEnvironmentData("a", "b");
  console.log(getEnvironmentData("a"));
  new Worker(new URL(import.meta.url), { workerData: "c" });
} else console.log(workerData, getEnvironmentData("a"));
