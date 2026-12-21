const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const { test } = require("node:test");

for (const browser of ["chromium", "firefox"]) {
  test(browser, () => {
    const dir = path.join(__dirname, "..", "browser", browser);
    const manifest = require(path.join(dir, "manifest.json"));
    assert.match(manifest.name, /etherMPV/);
    for (const [size, file] of Object.entries(manifest.icons)) {
      const data = fs.readFileSync(path.join(dir, file));
      assert.equal(data.readUInt32BE(16), Number(size));
      assert.equal(data.readUInt32BE(20), Number(size));
    }
    require(path.join(dir, "supported.js"));
    const { normalize, handlerUrl } = globalThis.mediaHandoff;
    for (const url of [
      "https://www.bilibili.com/video/BV1234?p=2",
      "https://live.bilibili.com/1234",
      "https://www.douyu.com/1234",
      "https://b23.tv/abc",
    ]) {
      assert.equal(normalize(url + "#section"), url);
      const target = new URL(handlerUrl(url));
      assert.equal(target.protocol, "mpvdesktop:");
      assert.equal(target.hostname, "open");
      assert.equal(target.searchParams.get("url"), url);
    }
    for (const url of [
      "file:///video.mp4",
      "https://www.bilibili.com.example.org/video/BV1234",
      "https://www.douyu.com/directory",
      "https://name@live.bilibili.com/1234",
    ]) assert.equal(normalize(url), null);
  });
}
