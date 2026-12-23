import { spawnSync } from "node:child_process";
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const local = path.join(repo, ".local", "esp32");
const build = path.join(local, "build-manual");
const sketchRelative =
  "7.0inch_ESP32-8048S070/1-Demo/Demo_Arduino/3_3-4_TFT-LVGL-Widgets/LvglWidgets";
const board =
  "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app";
const sourceFiles = [
  "firmware/esp32/src/ring_ping.cpp",
  "firmware/esp32/src/coordinator_ota.cpp",
  "firmware/esp32/src/coordinator_ota.h",
  "firmware/esp32/src/partitions.csv",
  "firmware/esp32/src/game_screen.cpp",
  "firmware/esp32/src/game_screen.h",
  "firmware/esp32/src/starwars_1_artwork.c",
  "firmware/esp32/src/wifi_setup.cpp",
  "firmware/esp32/src/wifi_setup.h",
  "firmware/esp32/src/wifi_settings.h",
  "firmware/esp32/src/web_assets.cpp",
  "firmware/esp32/src/web_assets.h",
  "firmware/esp32/src/game_program.cpp",
  "firmware/esp32/src/game_program.h",
  "firmware/esp32/src/game_colors.h",
  "firmware/esp32/src/game_runtime.cpp",
  "firmware/esp32/src/game_runtime.h",
  "firmware/esp32/src/game_storage.cpp",
  "firmware/esp32/src/game_storage.h",
  "shared/protocol/ring_frame.h",
  "shared/protocol/firmware_update.h",
  "tools/prepare-esp32-demo.ps1",
  "tools/esp32.cmake",
];
const binaries = [
  "LvglWidgets.ino.bin",
  "LvglWidgets.ino.bootloader.bin",
  "LvglWidgets.ino.partitions.bin",
];
const hash = (filename) =>
  createHash("sha256").update(readFileSync(filename)).digest("hex");

export function parseArgs(args) {
  const options = {
    action: args.shift() || "help",
    speed: "460800",
    dryRun: false,
  };
  if (options.action === "--help" || options.action === "-h")
    options.action = "help";
  while (args.length) {
    const value = args.shift();
    if (value === "--dry-run") options.dryRun = true;
    else if (value === "--help" || value === "-h") options.action = "help";
    else if (["--port", "--py32-build", "--baud", "--drive"].includes(value)) {
      if (!args.length || args[0].startsWith("--"))
        throw new Error("Missing value for " + value);
      options[
        {
          "--port": "port",
          "--py32-build": "py32Build",
          "--baud": "speed",
          "--drive": "drive",
        }[value]
      ] = args.shift();
    } else if (/^COM[1-9][0-9]*$/i.test(value) && !options.port)
      options.port = value;
    else throw new Error("Unknown argument: " + value);
  }
  if (
    !["help", "build", "flash", "upload", "ports", "monitor"].includes(
      options.action,
    )
  )
    throw new Error("Unknown action: " + options.action);
  if (options.port && !/^COM[1-9][0-9]*$/i.test(options.port))
    throw new Error("Port must be a Windows COM port, for example COM8.");
  if (!["115200", "230400", "460800", "921600"].includes(options.speed))
    throw new Error("Unsupported upload baud rate.");
  if (options.drive && !/^[A-Z]:$/i.test(options.drive))
    throw new Error("Drive must be a drive letter such as X:.");
  return options;
}

export function selectPort(result) {
  const candidates = (result.detected_ports || [])
    .filter((item) => {
      const p = item.port || {};
      return (
        /^COM[1-9][0-9]*$/i.test(p.address || "") &&
        p.protocol === "serial" &&
        (p.properties?.vid ||
          (item.matching_boards || []).some((b) =>
            b.fqbn?.startsWith("esp32:"),
          ))
      );
    })
    .map((item) => item.port.address);
  const unique = [...new Set(candidates)];
  if (unique.length !== 1)
    throw new Error(
      unique.length
        ? "Multiple USB serial boards found (" +
            unique.join(", ") +
            "). Specify a port: npm run esp32:flash -- COM8"
        : "No USB serial board found. Connect the ESP32 with a data USB cable, then run npm run esp32:ports.",
    );
  return unique[0];
}

// Arduino's huge_app profile supplies the size limit. The sketch must override
// its single-slot table and retain the original machine's data partitions.
export function verifyOtaBuild(output = build) {
  const table = readFileSync(path.join(output, binaries[2]));
  const layout = [
    ["nvs", 1, 2, 0x9000, 0x5000],
    ["otadata", 1, 0, 0xe000, 0x2000],
    ["app0", 0, 16, 0x10000, 0x300000],
    ["spiffs", 1, 130, 0x310000, 0xe0000],
    ["coredump", 1, 3, 0x3f0000, 0x10000],
    ["app1", 0, 17, 0x400000, 0x300000],
  ];
  layout.forEach(([name, type, subtype, offset, size], index) => {
    const i = index * 32;
    if (table.readUInt16LE(i) !== 0x50aa || table[i+2] !== type ||
        table[i+3] !== subtype || table.readUInt32LE(i+4) !== offset ||
        table.readUInt32LE(i+8) !== size ||
        table.toString("ascii", i+12, i+28).split("\0")[0] !== name)
      throw new Error("Unexpected ESP32 partition layout at " + name);
  });
  const app = readFileSync(path.join(output, binaries[0]));
  if (app.length > 0x300000 || app[0] !== 0xe9 || app[23] !== 1 ||
      app.toString("ascii", 288, 312).split("\0")[0] !== "PinballDriver-S3-OTA1" ||
      !createHash("sha256").update(app.subarray(0, -32)).digest().equals(app.subarray(-32)))
    throw new Error("Invalid Pinball Driver OTA application or digest");
  return app.toString("ascii", 312, 320).split("\0")[0];
}

export function verifyManifest(manifest, directory = repo, output = build) {
  for (const [filename, digest] of Object.entries(manifest.sources || {})) {
    if (hash(path.join(directory, filename)) !== digest)
      throw new Error(
        "Source changed since the last build: " +
          filename +
          ". Use npm run esp32:flash to rebuild and upload.",
      );
  }
  for (const filename of binaries) {
    if (
      !manifest.binaries?.[filename] ||
      hash(path.join(output, filename)) !== manifest.binaries[filename]
    )
      throw new Error(
        "Build image missing or changed: " +
          filename +
          ". Run npm run esp32:build.",
      );
  }
}

export function main(args = process.argv.slice(2)) {
  const options = parseArgs([...args]);
  options.dryRun ||= process.env.npm_config_dry_run === "true";
  if (options.action === "help") {
    console.log(
      "ESP32 tools (Windows, Node.js and existing Arduino CLI setup)\n" +
        "npm run esp32:build                     Build current sources\n" +
        "npm run esp32:flash                     Build, find one USB board, upload\n" +
        "npm run esp32:flash -- COM8             Build and upload to a chosen port\n" +
        "npm run esp32:upload -- COM8            Upload last verified build only\n" +
        "npm run esp32:ports                     List serial ports\n" +
        "npm run esp32:monitor -- COM8           Serial monitor at 115200 baud\n" +
        "Optional: --py32-build build/py32-hall-v1.5, --baud 115200, --drive X:, --dry-run",
    );
    return;
  }
  if (process.platform !== "win32")
    throw new Error(
      "This wrapper uses the existing Windows Arduino/CMake tool setup. See docs/esp32-build.md.",
    );
  const cli = path.join(local, "cli", "arduino-cli.exe");
  if (!existsSync(cli))
    throw new Error(
      "Arduino CLI missing at " + cli + ". Follow docs/esp32-build.md first.",
    );
  const env = {
    ...process.env,
    ARDUINO_DIRECTORIES_DATA: path.join(local, "data"),
  };
  function execute(command, parameters, capture = false) {
    if (options.dryRun) {
      console.log("[dry run] " + JSON.stringify([command, ...parameters]));
      return "";
    }
    const result = spawnSync(command, parameters, {
      cwd: repo,
      env,
      stdio: capture ? ["ignore", "pipe", "pipe"] : "inherit",
      encoding: "utf8",
      windowsHide: true,
    });
    if (result.error) throw new Error(result.error.message);
    if (result.status !== 0)
      throw new Error(
        (result.stderr || "") +
          "Command failed (" +
          (result.status ?? result.signal) +
          "). Close any serial monitor before uploading.",
      );
    return result.stdout || "";
  }
  const findPort = () =>
    options.port ||
    (options.dryRun
      ? "<auto-detected USB port>"
      : selectPort(
          JSON.parse(execute(cli, ["board", "list", "--format", "json"], true)),
        ));
  if (options.action === "ports") {
    const text = execute(cli, ["board", "list"]);
    if (text) console.log(text);
    return;
  }
  const port = options.action === "build" ? null : findPort();
  if (options.action === "monitor") {
    execute(cli, ["monitor", "--port", port, "--config", "baudrate=115200"]);
    return;
  }
  const drive =
    options.drive ||
    ["X:", "Y:", "Z:", "W:", "V:"].find(
      (candidate) => !existsSync(candidate + "\\"),
    );
  if (!drive || existsSync(drive + "\\"))
    throw new Error(
      "Temporary drive is in use; choose an unused drive with --drive Y:.",
    );
  if (options.action !== "upload") {
    const parameters = ["-DDRIVE=" + drive, "-DPRESERVE_UPDATE_IMAGE=ON"];
    if (options.py32Build)
      parameters.push("-DPY32_BUILD=" + path.resolve(repo, options.py32Build));
    parameters.push("-P", "tools/esp32.cmake");
    execute("cmake.exe", parameters);
    if (!options.dryRun) {
      const copied = path.join(local, sketchRelative, "ring_ping.cpp");
      if (hash(copied) !== hash(path.join(repo, sourceFiles[0])))
        throw new Error(
          "Prepared sketch does not match current coordinator source.",
        );
      const header = path.join(local, sketchRelative, "py32_update_image.h");
      const manifest = {
        version: verifyOtaBuild(),
        builtAt: new Date().toISOString(),
        board,
        sources: Object.fromEntries(
          sourceFiles.map((filename) => [
            filename,
            hash(path.join(repo, filename)),
          ]),
        ),
        binaries: Object.fromEntries(
          binaries.map((filename) => [
            filename,
            hash(path.join(build, filename)),
          ]),
        ),
        updateHeader: hash(header),
      };
      writeFileSync(
        path.join(build, "pinball-build.json"),
        JSON.stringify(manifest, null, 2) + "\n",
      );
      console.log("Build ready: " + path.join(build, binaries[0]));
    }
  }
  if (options.action === "build") return;
  if (!options.dryRun) {
    const filename = path.join(build, "pinball-build.json");
    if (!existsSync(filename))
      throw new Error(
        "No verified build record. Run npm run esp32:build first.",
      );
    verifyManifest(JSON.parse(readFileSync(filename, "utf8")));
    verifyOtaBuild();
  }
  // Map only an unused drive and always remove the mapping owned by this run.
  execute("subst.exe", [drive, local]);
  try {
    execute(cli, [
      "upload",
      "--fqbn",
      board,
      "--port",
      port,
      "--input-dir",
      drive + "/build-manual",
      "--upload-property",
      "upload.speed=" + options.speed,
      drive + "/" + sketchRelative,
    ]);
  } finally {
    execute("subst.exe", [drive, "/D"]);
  }
}

if (
  process.argv[1] &&
  import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href
) {
  try {
    main();
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
