extern fn puts(message: [*:0]const u8) c_int;

export fn app_main() void {
    _ = puts("Hello from Zig on ESP32-H2!");
}
