import { codeCoverageForFile } from "bun:jsc";
try { console.log(codeCoverageForFile("/_nowhere.js")); } catch (error) { console.log(error.name, error.message); }
