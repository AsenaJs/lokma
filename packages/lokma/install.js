"use strict";

const { spawnSync } = require("child_process");
const { linkSync, renameSync, unlinkSync } = require("fs");
const { basename, dirname, join } = require("path");
const { find } = require("./lib/find");

function install() {
  const above = dirname(__dirname);
  const holder = basename(above).startsWith("@") ? dirname(above) : above;
  if (process.platform === "win32" || basename(holder) !== "node_modules") return;
  if (!/^(npm|bun)[/]/.test(process.env.npm_config_user_agent || "")) return;
  const { path } = find();
  if (!path || spawnSync(path, ["--version"], { stdio: "ignore" }).status !== 0) return;
  const start = join(__dirname, "bin", "lokma");
  const next = `${start}.${process.pid}`;
  try {
    linkSync(path, next);
    renameSync(next, start);
  } catch {
  } finally {
    try {
      unlinkSync(next);
    } catch {}
  }
}

install();
