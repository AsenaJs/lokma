"use strict";

const { accessSync, chmodSync, constants } = require("fs");
const { dirname, join } = require("path");
const { version, optionalDependencies } = require("../package.json");

const systems = {
  "linux x64": "linux-x64",
  "linux arm64": "linux-arm64",
  "darwin arm64": "darwin-arm64",
};

const present = `Lokma ${version} is there for Linux x64 and arm64 (glibc) and for macOS on Apple chips.`;

function usesMusl() {
  if (process.platform !== "linux" || !process.report) return false;
  process.report.excludeNetwork = true;
  return !process.report.getReport().header.glibcVersionRuntime;
}

function musl() {
  return `lokma: there is no build for musl (Alpine Linux, for example) yet.\n${present}`;
}

function unsupported() {
  if (process.platform === "win32") {
    return `lokma: there is no build for Windows yet.\n${present}\nWSL should work as Linux, but that has not been tried.`;
  }
  if (process.platform === "darwin" && process.arch === "x64") {
    return (
      `lokma: there is no build for Intel Macs yet.\n${present}\n` +
      `On a Mac with an Apple chip this means that Node is the x64 build, running under Rosetta: install the arm64 build of Node.`
    );
  }
  return `lokma: there is no build for ${process.platform} ${process.arch} yet.\n${present}`;
}

function missing(name) {
  if (usesMusl()) return musl();
  return (
    `lokma: the package with the program, ${name}@${version}, is not installed.\n` +
    `It is an optional dependency of "@asenajs/lokma". An install with --omit=optional or --no-optional leaves it out,\n` +
    `and so does a node_modules folder that was copied from another system.\n` +
    `Install @asenajs/lokma again on this system, without that option.`
  );
}

function mismatch(name, found) {
  return (
    `lokma: ${name} is version ${found}, but lokma is version ${version}.\n` +
    `Install @asenajs/lokma again, so that both have the same version.`
  );
}

function damaged(name) {
  return (
    `lokma: this copy of lokma is damaged, its package.json does not name ${name}@${version}.\n` +
    `Install @asenajs/lokma again.`
  );
}

function find() {
  const system = systems[`${process.platform} ${process.arch}`];
  if (!system) return { problem: unsupported() };
  const name = `@asenajs/lokma-${system}`;
  if (optionalDependencies?.[name] !== version) return { problem: damaged(name) };
  let manifest, found;
  try {
    manifest = require.resolve(`${name}/package.json`);
    found = require(manifest).version;
  } catch {
    return { problem: missing(name) };
  }
  if (found !== version) return { problem: mismatch(name, found) };
  const path = join(dirname(manifest), "bin", "lokma");
  try {
    accessSync(path, constants.X_OK);
  } catch {
    try {
      chmodSync(path, 0o755);
    } catch {}
  }
  return { path };
}

function cannotStart(path, error) {
  if (usesMusl()) return musl();
  return `lokma: cannot start ${path}: ${error.message}`;
}

module.exports = { find, cannotStart };
