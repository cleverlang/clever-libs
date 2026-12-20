const std = @import("std");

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
    c_mod.addIncludePath(b.path("dist"));
    c_mod.addIncludePath(b.path("bindings/c"));
    c_mod.addCSourceFile(.{
        .file = b.path("dist/clever_pq.c"),
        .flags = &.{ "-O3", "-DNDEBUG", "-w" },
    });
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

    // Install static library and C headers under zig-out/lib and zig-out/include.
    b.installArtifact(static_lib);
    const install_h = b.addInstallFileWithDir(b.path("dist/clever_pq.h"), .header, "clever_pq.h");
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
