import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  setOtaConfiguration,
  getOtaIndex,
  getOtaFirmware,
  parseOtaImage,
} from "zigbee-herdsman/dist/controller/helpers/ota.js";

const build = new URL("../firmware/build/", import.meta.url);
setOtaConfiguration(fileURLToPath(new URL("ota/", build)), undefined);
const [meta] = await getOtaIndex({ url: "index.json" });
const raw = await getOtaFirmware(meta.url, meta.sha512);
const { header, elements } = parseOtaImage(raw);
const application = readFileSync(new URL("catmate.bin", build));

assert.equal(header.fileVersion, meta.fileVersion);
assert.equal(header.manufacturerCode, 0xfff1);
assert.equal(header.manufacturerCode, meta.manufacturerCode);
assert.equal(header.imageType, 0xc500);
assert.equal(header.imageType, meta.imageType);
assert.equal(header.totalImageSize, raw.length);
assert.equal(raw.length, meta.fileSize);
assert.equal(elements.length, 1);
assert.equal(elements[0].tagId, 0);
assert.deepEqual(elements[0].data, application);
assert.equal(
  application.toString("utf8", 48, 80).split("\0", 1)[0],
  `catmate-${header.fileVersion}`,
);
console.log(`Verified OTA version ${header.fileVersion}: ${raw.length} bytes`);
