import { access, presets } from "zigbee-herdsman-converters/lib/exposes";
import { assertEndpoint } from "zigbee-herdsman-converters/lib/utils";

function feederEndpoint(entity) {
  assertEndpoint(entity);
  if (entity.ID !== 1) throw new Error("Cat Mate C500 requires endpoint 1");
  return entity;
}

function buzzerEndpoint(device) {
  const endpoint = device?.getEndpoint?.(2);
  return endpoint?.supportsInputCluster("genOnOff") ? endpoint : undefined;
}

function requireBuzzer(entity) {
  assertEndpoint(entity);
  if (entity.ID !== 1 && entity.ID !== 2) throw new Error("Invalid Cat Mate C500 endpoint");
  const endpoint = buzzerEndpoint(entity.getDevice());
  if (!endpoint) throw new Error("Buzzer requires the updated feeder firmware and interview");
  return endpoint;
}

function buzzerState(value) {
  if (value === true || value === 1) return "ON";
  if (value === false || value === 0) return "OFF";
}

export default {
  fingerprint: [{ modelID: "CatMateC500", manufacturerName: "CatMate DIY" }],
  model: "CatMateC500",
  vendor: "CatMate DIY",
  description: "Cat Mate C500 feeder",
  ota: true,
  endpoint: () => ({ default: 1 }),
  exposes: (device) => {
    const result = [presets.enum("turn", access.SET, ["PRESS"]).withDescription("Turn the feeder once")];
    // During OTA migration, the old firmware has no buzzer endpoint yet.
    if (!device || buzzerEndpoint(device)) {
      result.push(presets.binary("buzzer", access.ALL, "ON", "OFF").withDescription("Buzzer"));
    }
    return result;
  },
  fromZigbee: [
    {
      cluster: "genOnOff",
      type: ["attributeReport", "readResponse"],
      convert: (model, message) => {
        if (message.endpoint.ID !== 2) return;
        const buzzer = buzzerState(message.data.onOff);
        if (buzzer !== undefined) return { buzzer };
      },
    },
  ],
  toZigbee: [
    {
      key: ["turn"],
      convertSet: async (entity, key, value) => {
        if (value !== "PRESS") throw new Error("Turn expects PRESS");
        // Request immediate delivery without adapter recovery for this non-idempotent command.
        await feederEndpoint(entity).command(
          "genOnOff",
          "on",
          {},
          {
            sendPolicy: "immediate",
            disableRecovery: true,
          },
        );
      },
    },
    {
      key: ["buzzer"],
      convertSet: async (entity, key, value) => {
        if (value !== "ON" && value !== "OFF") throw new Error("Buzzer expects ON or OFF");
        const endpoint = requireBuzzer(entity);
        await endpoint.command("genOnOff", value === "ON" ? "on" : "off", {}, {
          sendPolicy: "immediate",
          disableRecovery: true,
        });
        const buzzer = buzzerState((await endpoint.read("genOnOff", ["onOff"])).onOff);
        if (buzzer === undefined) throw new Error("Invalid buzzer state received");
        return { state: { buzzer } };
      },
      convertGet: async (entity) => {
        await requireBuzzer(entity).read("genOnOff", ["onOff"]);
      },
    },
  ],
  configure: async (device, coordinatorEndpoint) => {
    const endpoint = buzzerEndpoint(device);
    if (!endpoint) return;
    await endpoint.bind("genOnOff", coordinatorEndpoint);
    await endpoint.configureReporting("genOnOff", [
      {
        attribute: "onOff",
        minimumReportInterval: 0,
        maximumReportInterval: 300,
        reportableChange: 0,
      },
    ]);
    await endpoint.read("genOnOff", ["onOff"]);
  },
};
