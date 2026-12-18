import test from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, mkdirSync, writeFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { createHash } from "node:crypto";
import { parseArgs, selectPort, verifyManifest } from "./esp32.mjs";

test("port detection ignores onboard COM1 and refuses ambiguous USB boards", () => {
  const internal = {
    port: { address: "COM1", protocol: "serial", properties: {} },
  };
  const usb = (name) => ({
    port: { address: name, protocol: "serial", properties: { vid: "0x1A86" } },
  });
  assert.equal(selectPort({ detected_ports: [internal, usb("COM8")] }), "COM8");
  assert.throws(() => selectPort({ detected_ports: [internal] }), /No USB/);
  assert.throws(
    () => selectPort({ detected_ports: [usb("COM8"), usb("COM9")] }),
    /Multiple USB/,
  );
});

test("explicit port, dry run and update-image options are parsed without shell interpolation", () => {
  assert.equal(parseArgs(["--help"]).action, "help");
  assert.deepEqual(parseArgs(["flash", "COM8", "--dry-run"]), {
    action: "flash",
    speed: "460800",
    dryRun: true,
    port: "COM8",
  });
  assert.equal(
    parseArgs(["build", "--py32-build", "build/py32-hall-v1.5"]).py32Build,
    "build/py32-hall-v1.5",
  );
  assert.throws(() => parseArgs(["flash", "--port"]), /Missing/);
  assert.throws(() => parseArgs(["flash", "--port", "COM8;evil"]), /COM port/);
});

test("upload refuses firmware whose source or compiled binary changed since build", () => {
  const dir = mkdtempSync(path.join(tmpdir(), "pinball-esp32-"));
  const digest = (text) => createHash("sha256").update(text).digest("hex");
  try {
    mkdirSync(path.join(dir, "source"));
    writeFileSync(path.join(dir, "source/main.cpp"), "current");
    const manifest = {
      sources: { "source/main.cpp": digest("current") },
      binaries: {},
    };
    for (const file of [
      "LvglWidgets.ino.bin",
      "LvglWidgets.ino.bootloader.bin",
      "LvglWidgets.ino.partitions.bin",
    ]) {
      writeFileSync(path.join(dir, file), "compiled");
      manifest.binaries[file] = digest("compiled");
    }
    assert.doesNotThrow(() => verifyManifest(manifest, dir, dir));
    writeFileSync(path.join(dir, "source/main.cpp"), "changed");
    assert.throws(() => verifyManifest(manifest, dir, dir), /Source changed/);
    writeFileSync(path.join(dir, "source/main.cpp"), "current");
    writeFileSync(path.join(dir, "LvglWidgets.ino.bin"), "changed");
    assert.throws(
      () => verifyManifest(manifest, dir, dir),
      /image missing or changed/,
    );
  } finally {
    assert.equal(path.dirname(path.resolve(dir)), path.resolve(tmpdir()));
    rmSync(dir, { recursive: true, force: true });
  }
});
