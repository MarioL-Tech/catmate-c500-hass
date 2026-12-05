const std = @import("std");
const firmware = @import("firmware.zig");

const Request = struct {
    mode: firmware.CommissioningMode,
    delay_ms: u32,
};

var request: ?Request = null;
var hardware_initialized = false;
var zigbee_started = false;
var motor_pending = false;
var motor_on = false;
var buzzer_on = false;
var now_ms: u64 = 0;
var start_ms: ?u64 = null;
var stop_ms: ?u64 = null;
const Position = struct { at: u64, aligned: bool };
var positions: []const Position = &.{.{ .at = 0, .aligned = true }};

export fn catmate_zigbee_start() void {
    std.debug.assert(hardware_initialized);
    zigbee_started = true;
}

export fn catmate_zigbee_commission(mode: firmware.CommissioningMode, delay_ms: u32) void {
    std.debug.assert(request == null);
    request = .{ .mode = mode, .delay_ms = delay_ms };
}

export fn puts(message: [*:0]const u8) c_int {
    const line = std.mem.span(message);
    if (std.mem.eql(u8, line, "Turn: next slot reached") or std.mem.eql(u8, line, "Turn failed: position timeout")) {
        std.debug.assert(!motor_on);
    }
    return 0;
}

export fn catmate_hw_init() void {
    hardware_initialized = true;
    motor_on = false;
    buzzer_on = false;
}

export fn catmate_hw_request_turn() bool {
    if (motor_pending) return false;
    motor_pending = true;
    return true;
}

export fn catmate_hw_aligned() bool {
    var aligned = positions[0].aligned;
    for (positions) |position| {
        if (now_ms < position.at) break;
        aligned = position.aligned;
    }
    return aligned;
}

export fn catmate_hw_motor(on: bool) void {
    std.debug.assert(motor_on != on);
    motor_on = on;
    if (on) start_ms = now_ms else stop_ms = now_ms;
}

export fn catmate_hw_buzzer(on: bool) bool {
    buzzer_on = on;
    return true;
}

export fn catmate_hw_now_ms() u64 {
    return now_ms;
}

export fn catmate_hw_wait_tick() void {
    now_ms += 10;
}

fn resetMotion(timeline: []const Position) void {
    positions = timeline;
    now_ms = 0;
    motor_pending = false;
    motor_on = false;
    start_ms = null;
    stop_ms = null;
}

fn expectRequest(expected: Request) !void {
    try std.testing.expectEqual(@as(?Request, expected), request);
    request = null;
}

test "initialization, joining, retry and restored network" {
    firmware.catmate_zigbee_ready();
    try expectRequest(.{ .mode = .initialize, .delay_ms = 0 });

    firmware.catmate_zigbee_initialized(false, true);
    try expectRequest(.{ .mode = .initialize, .delay_ms = 5000 });

    firmware.catmate_zigbee_initialized(true, true);
    try expectRequest(.{ .mode = .steer, .delay_ms = 0 });

    firmware.catmate_zigbee_steering(false);
    try expectRequest(.{ .mode = .steer, .delay_ms = 5000 });

    firmware.catmate_zigbee_steering(true);
    try std.testing.expectEqual(null, request);

    firmware.catmate_zigbee_initialized(true, false);
    try std.testing.expectEqual(null, request);
}

test "hardware starts with both outputs off before Zigbee" {
    motor_on = true;
    buzzer_on = true;
    firmware.app_main();
    try std.testing.expect(hardware_initialized and zigbee_started);
    try std.testing.expect(!motor_on and !buzzer_on);
    try std.testing.expectEqual(null, request);
    try std.testing.expect(firmware.catmate_buzzer(true));
    try std.testing.expect(buzzer_on and !motor_on);
    try std.testing.expect(firmware.catmate_buzzer(false));
    try std.testing.expect(!buzzer_on and !motor_on);
}

test "one press skips current slot and stops at next stable slot; busy presses do not queue" {
    resetMotion(&.{
        .{ .at = 0, .aligned = true },
        .{ .at = 60, .aligned = false },
        .{ .at = 70, .aligned = true },
        .{ .at = 100, .aligned = false },
        .{ .at = 200, .aligned = true },
        .{ .at = 210, .aligned = false },
        .{ .at = 300, .aligned = true },
    });
    try std.testing.expect(firmware.catmate_turn());
    try std.testing.expect(!firmware.catmate_turn());
    firmware.catmate_motor_run();
    motor_pending = false;
    try std.testing.expectEqual(@as(?u64, 20), start_ms);
    try std.testing.expectEqual(@as(?u64, 320), stop_ms);
    try std.testing.expect(!motor_on and !buzzer_on);
}

test "sensor stuck at either level stops at deadline or refuses unaligned start" {
    for ([_][]const Position{
        &.{.{ .at = 0, .aligned = true }},
        &.{ .{ .at = 0, .aligned = true }, .{ .at = 100, .aligned = false } },
    }) |timeline| {
        resetMotion(timeline);
        try std.testing.expect(firmware.catmate_turn());
        firmware.catmate_motor_run();
        try std.testing.expectEqual(@as(?u64, 20), start_ms);
        try std.testing.expectEqual(@as(?u64, 10020), stop_ms);
        try std.testing.expect(!motor_on);
    }
    resetMotion(&.{.{ .at = 0, .aligned = false }});
    try std.testing.expect(!firmware.catmate_turn());
    firmware.catmate_motor_run();
    try std.testing.expectEqual(@as(?u64, null), start_ms);
    try std.testing.expect(!motor_on);
}

test "position changes before worker begins do not energize motor" {
    resetMotion(&.{ .{ .at = 0, .aligned = true }, .{ .at = 10, .aligned = false } });
    try std.testing.expect(firmware.catmate_turn());
    firmware.catmate_motor_run();
    try std.testing.expectEqual(@as(?u64, null), start_ms);
    try std.testing.expect(!motor_on);
}
