const std = @import("std");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const mod = b.addModule("catmate", .{
        .root_source_file = b.path("src/root.zig"),
        .target = target,
    });

    const exe = b.addExecutable(.{
        .name = "catmate",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
            .imports = &.{
                .{ .name = "catmate", .module = mod },
            },
        }),
    });
    b.installArtifact(exe);

    const run_step = b.step("run", "Run the app");
    {
        const run_cmd = b.addRunArtifact(exe);
        run_cmd.addPassthruArgs();
        run_step.dependOn(&run_cmd.step);
        run_cmd.step.dependOn(b.getInstallStep());
    }

    const test_step = b.step("test", "Run tests");
    {
        const mod_tests = b.addTest(.{ .root_module = mod });
        const run_mod_tests = b.addRunArtifact(mod_tests);

        const exe_tests = b.addTest(.{ .root_module = exe.root_module });
        const run_exe_tests = b.addRunArtifact(exe_tests);

        const firmware_tests = b.addTest(.{
            .root_module = b.createModule(.{
                .root_source_file = b.path("src/firmware_test.zig"),
                .target = target,
                .optimize = optimize,
            }),
        });
        const run_firmware_tests = b.addRunArtifact(firmware_tests);
        const ota_tests = b.addTest(.{
            .root_module = b.createModule(.{
                .root_source_file = b.path("src/ota.zig"),
                .target = target,
                .optimize = optimize,
            }),
        });

        test_step.dependOn(&run_mod_tests.step);
        test_step.dependOn(&run_exe_tests.step);
        test_step.dependOn(&run_firmware_tests.step);
        test_step.dependOn(&b.addRunArtifact(ota_tests).step);
    }

    const firmware_target = b.resolveTargetQuery(.{
        .cpu_arch = .riscv32,
        .os_tag = .freestanding,
        .abi = .none,
        .cpu_model = .{ .explicit = &std.Target.riscv.cpu.generic_rv32 },
        .cpu_features_add = std.Target.riscv.featureSet(&.{ .m, .c, .zicsr, .zifencei }),
    });
    const firmware_lib = b.addLibrary(.{
        .name = "catmate_firmware",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/firmware.zig"),
            .target = firmware_target,
            .optimize = optimize,
        }),
    });

    const port = b.option([]const u8, "port", "Serial port for flashing and monitoring");
    const ota_version = b.option(u32, "ota-version", "Monotonically increasing Zigbee OTA file version") orelse 7;
    if (ota_version == 0 or ota_version == 0xffffffff) @panic("Invalid OTA version");
    const position_active_low = b.option(bool, "position-active-low", "Position sensor is active at logic low") orelse false;

    const firmware_step = b.step("firmware", "Build ESP32-H2 firmware");
    {
        const cmd = idfCommand(b, firmware_lib, ota_version, position_active_low, null, "build");
        firmware_step.dependOn(&cmd.step);
    }

    const ota_step = b.step("ota", "Build and package a Zigbee OTA image");
    {
        const cmd = b.addSystemCommand(&.{ "python3", "scripts/pack_ota.py", "firmware/build/catmate.bin" });
        cmd.setCwd(b.path("."));
        cmd.step.dependOn(firmware_step);
        ota_step.dependOn(&cmd.step);
    }

    const flash_step = b.step("flash", "Build and flash ESP32-H2 firmware");
    {
        const cmd = idfCommand(b, firmware_lib, ota_version, position_active_low, port, "flash");
        flash_step.dependOn(&cmd.step);
    }

    const monitor_step = b.step("monitor", "Monitor the ESP32-H2 serial console");
    {
        const cmd = idfCommand(b, firmware_lib, ota_version, position_active_low, port, "monitor");
        cmd.step.dependOn(firmware_step);
        monitor_step.dependOn(&cmd.step);
    }
}

fn idfCommand(
    b: *std.Build,
    firmware_lib: *std.Build.Step.Compile,
    ota_version: u32,
    position_active_low: bool,
    port: ?[]const u8,
    action: []const u8,
) *std.Build.Step.Run {
    const cmd = b.addSystemCommand(&.{ "idf.py", "-C", "firmware" });
    cmd.setCwd(b.path("."));
    cmd.setEnvironmentVariable("IDF_TARGET", "esp32h2");
    cmd.addArg(b.fmt("-DCATMATE_OTA_VERSION={d}", .{ota_version}));
    cmd.addArg(b.fmt("-DCATMATE_POSITION_ACTIVE_LOW={d}", .{@intFromBool(position_active_low)}));
    cmd.addFileArg2(firmware_lib.getEmittedBin(), .{
        .prefix = "-DCATMATE_ZIG_LIBRARY=",
        .make_absolute = true,
    });
    if (port) |device| cmd.addArgs(&.{ "-p", device });
    cmd.addArg(action);
    return cmd;
}
