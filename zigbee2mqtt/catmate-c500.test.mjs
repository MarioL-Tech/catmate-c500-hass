import assert from "node:assert/strict";
import { test } from "node:test";
import {
  addExternalDefinition,
  findByDevice,
} from "zigbee-herdsman-converters";
import { access } from "zigbee-herdsman-converters/lib/exposes";
import definition from "./external_converters/catmate-c500.mjs";

class Endpoint {
  constructor(ID = 1, device = undefined) {
    this.ID = ID;
    this.calls = [];
    this.device = device;
    this.onOff = false;
  }

  getDevice() { return this.device; }
  supportsInputCluster(cluster) { return cluster === "genOnOff"; }

  async command(...args) {
    this.calls.push(["command", ...args]);
    if (args[1] === "on") this.onOff = true;
    if (args[1] === "off") this.onOff = false;
  }
  async read(...args) {
    this.calls.push(["read", ...args]);
    return { onOff: this.onOff };
  }
  async bind(...args) {
    this.calls.push(["bind", ...args]);
  }
  async configureReporting(...args) {
    this.calls.push(["configureReporting", ...args]);
  }
}

const turn = definition.toZigbee.find((converter) =>
  converter.key.includes("turn"),
);
const buzzer = definition.toZigbee.find((converter) =>
  converter.key.includes("buzzer"),
);

function deviceWithBuzzer() {
  const device = {
    modelID: "CatMateC500",
    manufacturerName: "CatMate DIY",
    type: "EndDevice",
    endpoints: [],
    getEndpoint(id) { return this.endpoints.find(ep => ep.ID === id); },
  };
  device.endpoints = [new Endpoint(1, device), new Endpoint(2, device)];
  return device;
}

test("registered converter matches the firmware and exposes only Turn and Buzzer", async () => {
  addExternalDefinition({
    ...definition,
    externalConverterName: "catmate-c500.mjs",
  });
  const device = deviceWithBuzzer();
  const resolved = await findByDevice(device);
  assert.equal(resolved.model, "CatMateC500");
  assert.equal(resolved.ota, true);
  assert.deepEqual(resolved.endpoint(device), { default: 1 });
  assert.equal(
    await findByDevice({ ...device, manufacturerName: "Other" }),
    undefined,
  );
  const exposes = resolved.exposes(device, {});
  assert.deepEqual(
    exposes.map(({ property, type, access }) => ({
      property,
      type,
      access,
    })),
    [
      { property: "turn", type: "enum", access: access.SET },
      { property: "buzzer", type: "binary", access: access.ALL },
    ],
  );
  assert.deepEqual(exposes[0].values, ["PRESS"]);
  assert.equal(exposes[1].value_on, "ON");
  assert.equal(exposes[1].value_off, "OFF");
  device.endpoints.pop();
  assert.deepEqual(resolved.exposes(device, {}).map(e => e.property), ["turn"]);
  await definition.configure(device, new Endpoint());
  assert.deepEqual(device.endpoints[0].calls, []);
});

test("each button press sends one immediate On command without publishing switch state", async () => {
  const endpoint = new Endpoint();
  assert.equal(await turn.convertSet(endpoint, "turn", "PRESS"), undefined);
  assert.equal(await turn.convertSet(endpoint, "turn", "PRESS"), undefined);
  const expected = [
    "command",
    "genOnOff",
    "on",
    {},
    { sendPolicy: "immediate", disableRecovery: true },
  ];
  assert.deepEqual(endpoint.calls, [expected, expected]);
  assert.equal(turn.convertGet, undefined);
});

test("invalid presses and non-device endpoints do not send commands", async () => {
  const endpoint = new Endpoint();
  for (const value of ["OFF", "ON", true, null]) {
    await assert.rejects(turn.convertSet(endpoint, "turn", value));
  }
  assert.deepEqual(endpoint.calls, []);
  const other = new Endpoint(2);
  await assert.rejects(turn.convertSet(other, "turn", "PRESS"));
  assert.deepEqual(other.calls, []);
  await assert.rejects(turn.convertSet({}, "turn", "PRESS"));
});

test("a failed turn is reported to the caller without a second command", async () => {
  const endpoint = new Endpoint();
  endpoint.command = async (...args) => {
    endpoint.calls.push(args);
    throw new Error("Timeout");
  };
  await assert.rejects(turn.convertSet(endpoint, "turn", "PRESS"), /Timeout/);
  assert.equal(endpoint.calls.length, 1);
});

test("buzzer reports and reads decode valid state only from endpoint 2", () => {
  const converter = definition.fromZigbee[0];
  assert.equal(converter.cluster, "genOnOff");
  assert.deepEqual(converter.type, ["attributeReport", "readResponse"]);
  const convert = (data, ID = 2) =>
    converter.convert(definition, { data, endpoint: { ID } });
  for (const value of [1, true])
    assert.deepEqual(convert({ onOff: value }), { buzzer: "ON" });
  for (const value of [0, false])
    assert.deepEqual(convert({ onOff: value }), { buzzer: "OFF" });
  for (const value of [2, 255, null, "1", undefined])
    assert.equal(convert({ onOff: value }), undefined);
  assert.equal(convert({ onOff: 1 }, 1), undefined);
  assert.equal(convert({}), undefined);
});

test("buzzer commands never actuate the motor endpoint and confirm the reported state", async () => {
  const device = deviceWithBuzzer();
  const [motor, endpoint] = device.endpoints;
  for (const value of ["ON", "OFF"]) {
    assert.deepEqual(await buzzer.convertSet(motor, "buzzer", value), { state: { buzzer: value } });
  }
  const options = { sendPolicy: "immediate", disableRecovery: true };
  assert.deepEqual(endpoint.calls, [
    ["command", "genOnOff", "on", {}, options],
    ["read", "genOnOff", ["onOff"]],
    ["command", "genOnOff", "off", {}, options],
    ["read", "genOnOff", ["onOff"]],
  ]);
  await assert.rejects(buzzer.convertSet(motor, "buzzer", "TOGGLE"));
  await assert.rejects(buzzer.convertSet({}, "buzzer", "ON"));
  device.endpoints.pop();
  await assert.rejects(buzzer.convertSet(motor, "buzzer", "ON"));
  assert.deepEqual(motor.calls, []);
});

test("buzzer configuration binds, enables reporting and reads its value", async () => {
  const device = deviceWithBuzzer();
  const [motor, endpoint] = device.endpoints;
  const coordinator = new Endpoint();
  await buzzer.convertGet(motor, "buzzer");
  await definition.configure(device, coordinator);
  assert.deepEqual(endpoint.calls, [
    ["read", "genOnOff", ["onOff"]],
    ["bind", "genOnOff", coordinator],
    [
      "configureReporting",
      "genOnOff",
      [
        {
          attribute: "onOff",
          minimumReportInterval: 0,
          maximumReportInterval: 300,
          reportableChange: 0,
        },
      ],
    ],
    ["read", "genOnOff", ["onOff"]],
  ]);
  assert.deepEqual(motor.calls, []);
});
