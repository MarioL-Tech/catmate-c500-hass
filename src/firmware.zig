extern fn puts(message: [*:0]const u8) c_int;
comptime {
    _ = @import("ota.zig");
}
extern fn catmate_zigbee_start() void;
extern fn catmate_zigbee_commission(mode: CommissioningMode, delay_ms: u32) void;
extern fn catmate_hw_init() void;
extern fn catmate_hw_request_turn() bool;
extern fn catmate_hw_aligned() bool;
extern fn catmate_hw_motor(on: bool) void;
extern fn catmate_hw_buzzer(on: bool) bool;
extern fn catmate_hw_now_ms() u64;
extern fn catmate_hw_wait_tick() void;

pub const CommissioningMode = enum(u8) {
    initialize = 0x01,
    steer = 0x04,
};

const retry_delay_ms = 5000;
const debounce_ms = 20;
const turn_timeout_ms = 10_000;

pub export fn app_main() void {
    _ = puts("Cat Mate C500");
    catmate_hw_init();
    catmate_zigbee_start();
}

pub export fn catmate_zigbee_ready() void {
    catmate_zigbee_commission(.initialize, 0);
}

pub export fn catmate_zigbee_initialized(success: bool, factory_new: bool) void {
    if (!success) {
        _ = puts("Zigbee initialization failed; retrying");
        catmate_zigbee_commission(.initialize, retry_delay_ms);
    } else if (factory_new) {
        _ = puts("Zigbee: looking for a network");
        catmate_zigbee_commission(.steer, 0);
    } else {
        _ = puts("Zigbee: restored network");
    }
}

pub export fn catmate_zigbee_steering(success: bool) void {
    if (success) {
        _ = puts("Zigbee: joined network");
    } else {
        _ = puts("Zigbee: join failed; retrying");
        catmate_zigbee_commission(.steer, retry_delay_ms);
    }
}

pub export fn catmate_turn() bool {
    if (!catmate_hw_aligned()) {
        _ = puts("Turn rejected: tray not aligned");
        return false;
    }
    if (!catmate_hw_request_turn()) {
        _ = puts("Turn rejected: motor busy");
        return false;
    }
    return true;
}

pub export fn catmate_buzzer(on: bool) bool {
    return catmate_hw_buzzer(on);
}

const Turn = struct {
    deadline: u64,
    phase: enum { departing, arriving } = .departing,
    stable_since: ?u64 = null,

    fn sample(self: *Turn, now: u64, aligned: bool) enum { moving, arrived, timed_out } {
        if (now >= self.deadline) return .timed_out;
        if (aligned != (self.phase == .arriving)) {
            self.stable_since = null;
            return .moving;
        }
        const since = self.stable_since orelse {
            self.stable_since = now;
            return .moving;
        };
        if (now - since < debounce_ms) return .moving;
        if (self.phase == .arriving) return .arrived;
        self.phase = .arriving;
        self.stable_since = null;
        return .moving;
    }
};

// Runs on the dedicated motor task, never on the Zigbee callback thread.
pub export fn catmate_motor_run() void {
    const initial = catmate_hw_now_ms();
    while (true) {
        if (!catmate_hw_aligned()) {
            _ = puts("Turn cancelled: unstable initial position");
            return;
        }
        if (catmate_hw_now_ms() - initial >= debounce_ms) break;
        catmate_hw_wait_tick();
    }

    var turn: Turn = .{ .deadline = catmate_hw_now_ms() + turn_timeout_ms };
    _ = puts("Turn: motor on, waiting for next slot");
    catmate_hw_motor(true);
    const arrived = while (true) {
        switch (turn.sample(catmate_hw_now_ms(), catmate_hw_aligned())) {
            .moving => catmate_hw_wait_tick(),
            .arrived => break true,
            .timed_out => break false,
        }
    };
    catmate_hw_motor(false);
    _ = puts(if (arrived) "Turn: next slot reached" else "Turn failed: position timeout");
}
