import test from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, mkdirSync, writeFileSync, rmSync, readFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { gunzipSync } from "node:zlib";
import { collectAssets, bundleSource } from "./prepare-editor-assets.mjs";

test("firmware assets preserve binary data and remove the external font dependency", () => {
  const directory = mkdtempSync(path.join(tmpdir(), "pinball-assets-"));
  try {
    mkdirSync(path.join(directory, "assets"));
    writeFileSync(path.join(directory, "index.html"), '<script src="/assets/app.js"></script>');
    writeFileSync(path.join(directory, "assets/app.js"), 'console.log("editor");');
    writeFileSync(path.join(directory, "assets/app.css"), '@import"https://fonts.googleapis.com/css2?family=DM+Sans:wght@400;500;600;700&family=IBM+Plex+Mono:wght@400;500&display=swap";body{color:red}');
    const assets = collectAssets(directory);
    const css = assets.find((asset) => asset.path.endsWith(".css"));
    assert.equal(gunzipSync(css.data).toString(), "body{color:red}");
    assert.equal(css.mime, "text/css");
    writeFileSync(path.join(directory, "assets/app.css"), "@import url('https://fonts.googleapis.com/css2?family=DM+Sans:wght@400;500');body{color:red}");
    assert.equal(gunzipSync(collectAssets(directory).find((asset) => asset.path.endsWith(".css")).data).toString(), "body{color:red}");
    writeFileSync(path.join(directory, "assets/app.css"), "body{color:red}");
    const source = bundleSource(assets);
    assert.equal(source, bundleSource(collectAssets(directory)));
    assert.match(source, /const WebAsset web_assets/);
    assert.throws(() => bundleSource([]), /index.html missing/);
    writeFileSync(path.join(directory, "unexpected.exe"), "bad");
    assert.throws(() => collectAssets(directory), /Unsupported web asset/);
  } finally {
    rmSync(directory, { recursive: true });
  }
});

test("the checked-in editor bundle contains local Blockly media and every entry-point asset", () => {
  const assets = collectAssets(fileURLToPath(new URL("../../PinballEditor/dist/", import.meta.url)));
  for (const css of assets.filter((asset) => asset.path.endsWith(".css"))) {
    const text = gunzipSync(css.data).toString();
    assert.ok(text.startsWith(":root{"), "The production stylesheet must start with its intact root rule");
    assert.doesNotMatch(text, /fonts\.googleapis|display=swap/);
  }
  const html = gunzipSync(assets.find((asset) => asset.path === "/index.html").data).toString();
  for (const match of html.matchAll(/(?:src|href)="(\/assets\/[^\"]+)"/g))
    assert.ok(assets.some((asset) => asset.path === match[1]), "Missing " + match[1]);
  assert.ok(assets.some((asset) => asset.path === "/red-baron.game.json"));
  assert.ok(assets.some((asset) => asset.path === "/media/dropdown-arrow.svg"));
  const js = assets.filter((asset) => asset.path.endsWith(".js"))
    .map((asset) => gunzipSync(asset.data).toString()).join("");
  assert.match(js, /media:"\/media\/"/);
  const root = new URL("../", import.meta.url);
  assert.equal(bundleSource(assets), readFileSync(new URL("firmware/esp32/src/web_assets.cpp", root), "utf8"));
});
