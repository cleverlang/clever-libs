const std = @import("std");

/// The target names of tools/ffi/ship.py.
fn ffiTarget(t: std.Target) []const u8 {
    return switch (t.os.tag) {
        .macos => if (t.cpu.arch == .aarch64) "darwin-arm64" else "unsupported",
        .linux => switch (t.cpu.arch) {
            .x86_64 => "linux-x86_64",
            .aarch64 => "linux-arm64",
            else => "unsupported",
        },
        else => "unsupported",
    };
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const enable_signer = b.option(
        bool,
        "signer",
        "Build the POSIX pthread multi-threaded cached SLH-DSA Signer (default: true on POSIX)",
    ) orelse (target.result.os.tag != .windows and !target.result.cpu.arch.isWasm());

    const c_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .pic = true,
        .link_libc = if (target.result.cpu.arch.isWasm()) null else true,
    });
    c_mod.addIncludePath(b.path("include"));
    c_mod.addIncludePath(b.path("bindings/c"));
    // The core, compiled straight from LLVM IR by tools/ffi.sh (or -Dcore-lib=/path/to/libclv_pq.a).
    const core_lib = b.option([]const u8, "core-lib", "Prebuilt libclv_pq.a (default: out/ffi/pq/lib/<target>, from tools/ffi.sh)");
    const core: std.Build.LazyPath = if (core_lib) |p| .{ .cwd_relative = p } else b.path(b.fmt(
        "out/ffi/pq/lib/{s}/libclv_pq.a",
        .{ffiTarget(target.result)},
    ));
    if (enable_signer) {
        c_mod.addCSourceFile(.{
            .file = b.path("bindings/c/clever_pq_signer.c"),
            .flags = &.{ "-O3", "-DNDEBUG", "-std=c11" },
        });
    }

    const static_lib = b.addLibrary(.{
        .name = "clever_pq",
        .root_module = c_mod,
        .linkage = .static,
    });

    const opts = b.addOptions();
    opts.addOption(bool, "has_signer", enable_signer);

    const zig_mod = b.addModule("clever_pq", .{
        .root_source_file = b.path("bindings/zig/clever_pq.zig"),
        .target = target,
        .optimize = optimize,
        .link_libc = if (target.result.cpu.arch.isWasm()) null else true,
    });
    zig_mod.addOptions("build_options", opts);
    zig_mod.linkLibrary(static_lib);
    zig_mod.addObjectFile(core);

    // Install static library and C headers under zig-out/lib and zig-out/include.
    b.installArtifact(static_lib);
    const install_h = b.addInstallFileWithDir(b.path("include/clever_pq.h"), .header, "clever_pq.h");
    b.getInstallStep().dependOn(&install_h.step);
    if (enable_signer) {
        const install_signer_h = b.addInstallFileWithDir(
            b.path("bindings/c/clever_pq_signer.h"),
            .header,
            "clever_pq_signer.h",
        );
        b.getInstallStep().dependOn(&install_signer_h.step);
    }

    // `zig build lib` alias matching fastslhdsa ergonomics.
    const lib_step = b.step("lib", "Build static libclever_pq and install C headers");
    lib_step.dependOn(b.getInstallStep());

    // `zig build test`
    const tests = b.addTest(.{
        .name = "clever-pq-zig-tests",
        .root_module = zig_mod,
    });
    const run_tests = b.addRunArtifact(tests);
    const test_step = b.step("test", "Run clever-pq Zig binding tests");
    test_step.dependOn(&run_tests.step);
}
