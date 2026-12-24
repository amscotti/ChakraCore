//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//! Test root for the Linux gate unit tests, run by the Linux
//! `check-selftest` step (tools/build/linux.zig): the PAL-config
//! offline-render test in pal-config-linux/check.zig and the
//! gate-helper tests in build/linux.zig.
//!
//! This file lives directly under tools/ because Zig 0.17 roots a
//! module at its root file's directory and rejects imports outside
//! that directory: pal-config-linux/probes.zig imports
//! `../pal-config/probes.zig`, so a test root inside
//! pal-config-linux/ (or build/) cannot compile that graph (see
//! the header of pal-config-linux/probes.zig). Referencing the
//! files from a test block makes the test runner collect their
//! test declarations.

const std = @import("std");
const linux = @import("build/linux.zig");
const tables_linux = @import("build/tables_linux.zig");
const tables = @import("build/tables.zig");

test {
    _ = @import("pal-config-linux/check.zig");
    _ = linux;
}

fn expectStringSlicesEqual(expected: []const []const u8, actual: []const []const u8) !void {
    try std.testing.expectEqual(expected.len, actual.len);
    for (expected, actual) |exp, act| {
        try std.testing.expectEqualStrings(exp, act);
    }
}

fn containsStr(haystack: []const []const u8, needle: []const u8) bool {
    for (haystack) |item| {
        if (std.mem.eql(u8, item, needle)) return true;
    }
    return false;
}

test "linux defaults preserve x86_64-linux-gnu, glibc 2.39, ICU 74" {
    try std.testing.expectEqualStrings("x86_64-linux-gnu", linux.profile_target);
    try std.testing.expectEqualStrings("2.39", linux.default_glibc);
    try std.testing.expectEqualStrings("74", linux.default_icu_major);
    try std.testing.expectEqualStrings("test", linux.Profile.@"test".name());
    try std.testing.expectEqualStrings("debug-static", linux.Profile.debug_static.name());
    try std.testing.expectEqualStrings("release-shared", linux.Profile.release_shared.name());
}

test "linux parameterized profile, glibc, ICU, and no-jit contracts" {
    try std.testing.expect(linux.isStaticProfile(.debug_static));
    try std.testing.expect(!linux.isStaticProfile(.@"test"));
    try std.testing.expect(!linux.isStaticProfile(.release_shared));
    try std.testing.expect(linux.isReleaseProfile(.release_shared));
    try std.testing.expect(!linux.isReleaseProfile(.@"test"));

    try std.testing.expect(linux.glibcFirstLineMatches("ldd (GNU libc) 2.40", "2.40"));
    try std.testing.expect(!linux.glibcFirstLineMatches("ldd (GNU libc) 2.40", "2.39"));
    try std.testing.expect(linux.uvernumMatchesMajor("#define U_ICU_VERSION_SHORT \"72\"\n", "72"));
    try std.testing.expect(!linux.uvernumMatchesMajor("#define U_ICU_VERSION_SHORT \"72\"\n", "74"));

    try std.testing.expectEqual(@as(u32, 709), linux.expectedCompileCount(.@"test", true));
    try std.testing.expectEqual(@as(u32, 618), linux.expectedCompileCount(.@"test", false));
    try std.testing.expectEqual(@as(u32, 707), linux.expectedCompileCount(.debug_static, true));
    try std.testing.expectEqual(@as(u32, 672), linux.expectedCompileCount(.release_shared, true));
}

test "linux sanitizer options, install prefixes, and gate applicability" {
    try std.testing.expectEqual(linux.Sanitize.none, linux.parseSanitize("none").?);
    try std.testing.expectEqual(linux.Sanitize.address, linux.parseSanitize("address").?);
    try std.testing.expectEqual(linux.Sanitize.undefined, linux.parseSanitize("undefined").?);
    try std.testing.expectEqual(linux.Sanitize.thread, linux.parseSanitize("thread").?);
    try std.testing.expect(linux.parseSanitize("leak") == null);

    try std.testing.expect(linux.defaultJitForSanitize(.none));
    try std.testing.expect(!linux.defaultJitForSanitize(.address));
    try std.testing.expect(!linux.defaultJitForSanitize(.undefined));
    try std.testing.expect(!linux.defaultJitForSanitize(.thread));

    try std.testing.expectEqualStrings("-fsanitize=address", linux.sanitizeCompileFlag(.address).?);
    try std.testing.expectEqualStrings("-fsanitize=undefined", linux.sanitizeCompileFlag(.undefined).?);
    try std.testing.expectEqualStrings("-fsanitize=thread", linux.sanitizeCompileFlag(.thread).?);
    try std.testing.expect(linux.sanitizeCompileFlag(.none) == null);

    try std.testing.expect(linux.supportsWasmGate(.@"test", true));
    try std.testing.expect(linux.supportsWasmGate(.debug_static, true));
    try std.testing.expect(!linux.supportsWasmGate(.release_shared, true));
    try std.testing.expect(!linux.supportsWasmGate(.@"test", false));
    try std.testing.expect(linux.supportsFullJitGate(.@"test", true));
    try std.testing.expect(!linux.supportsFullJitGate(.release_shared, true));
    try std.testing.expect(!linux.supportsFullJitGate(.@"test", false));

    const arena = std.testing.allocator;
    try std.testing.expectEqualStrings("zig-out", linux.installPrefixForConfig(arena, .@"test", .none));
    const p_asan = linux.installPrefixForConfig(arena, .@"test", .address);
    defer arena.free(p_asan);
    try std.testing.expectEqualStrings("out/sanitize-address", p_asan);
    const p_tsan = linux.installPrefixForConfig(arena, .debug_static, .thread);
    defer arena.free(p_tsan);
    try std.testing.expectEqualStrings("out/debug-static-sanitize-thread", p_tsan);

    var args_arena_impl: std.heap.ArenaAllocator = .init(std.testing.allocator);
    defer args_arena_impl.deinit();
    const args_arena = args_arena_impl.allocator();

    // Metadata invocation must match side_name (.profile) and forward --sanitize.
    try std.testing.expectEqualStrings("test", linux.metadataProfileForConfig(args_arena, .@"test", .none));
    try std.testing.expectEqualStrings("debug-static", linux.metadataProfileForConfig(args_arena, .debug_static, .none));
    try std.testing.expectEqualStrings("release-shared", linux.metadataProfileForConfig(args_arena, .release_shared, .none));
    for ([_]linux.Sanitize{ .address, .undefined, .thread }) |san| {
        const sname = linux.sideNameForConfig(args_arena, .@"test", san).?;
        const mprof = linux.metadataProfileForConfig(args_arena, .@"test", san);
        try std.testing.expectEqualStrings(sname, mprof);
        try std.testing.expectEqualStrings("debug-static", linux.metadataProfileForConfig(args_arena, .debug_static, san));
    }

    const args_test = linux.metadataArgsForConfig(args_arena, .@"test", .none, "74", true);
    try expectStringSlicesEqual(&.{ "--profile", "test", "--icu-major", "74" }, args_test);

    const args_rel = linux.metadataArgsForConfig(args_arena, .release_shared, .none, "76", false);
    try expectStringSlicesEqual(&.{ "--profile", "release-shared", "--icu-major", "76", "--no-jit" }, args_rel);

    const args_asan = linux.metadataArgsForConfig(args_arena, .@"test", .address, "74", false);
    try expectStringSlicesEqual(&.{ "--profile", "sanitize-address", "--sanitize", "address", "--icu-major", "74", "--no-jit" }, args_asan);

    const args_ubsan = linux.metadataArgsForConfig(args_arena, .@"test", .undefined, "74", true);
    try expectStringSlicesEqual(&.{ "--profile", "sanitize-undefined", "--sanitize", "undefined", "--icu-major", "74" }, args_ubsan);

    const args_tsan_dbg = linux.metadataArgsForConfig(args_arena, .debug_static, .thread, "74", false);
    try expectStringSlicesEqual(&.{ "--profile", "debug-static", "--sanitize", "thread", "--icu-major", "74", "--no-jit" }, args_tsan_dbg);

    const linux_src = @embedFile("build/linux.zig");
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "metadataArgsForConfig(arena, profile, sanitize, icu.major, jit)") != null);
}

test "Phase-4 TUs present in tables_linux.zig / linux.zig with zero duplicates and on disk" {
    const allocator = std.testing.allocator;
    const io = std.testing.io;
    const cwd = std.Io.Dir.cwd();

    // Note: SuppressedError is implemented inside JavascriptError.cpp and
    // JavascriptDisposableStack.cpp (no separate JavascriptSuppressedError.cpp TU exists).
    const phase4_library_tus = [_][]const u8{
        "lib/Runtime/Library/IntlCollator.cpp",
        "lib/Runtime/Library/IntlPluralRules.cpp",
        "lib/Runtime/Library/IntlNumberFormat.cpp",
        "lib/Runtime/Library/IntlDateTimeFormat.cpp",
        "lib/Runtime/Library/IntlDisplayNames.cpp",
        "lib/Runtime/Library/IntlDurationFormat.cpp",
        "lib/Runtime/Library/IntlEngineInterfaceExtensionObject.cpp",
        "lib/Runtime/Library/IntlEnumeration.cpp",
        "lib/Runtime/Library/IntlListFormat.cpp",
        "lib/Runtime/Library/IntlLocale.cpp",
        "lib/Runtime/Library/IntlModernShared.cpp",
        "lib/Runtime/Library/IntlRelativeTimeFormat.cpp",
        "lib/Runtime/Library/IntlSegmenter.cpp",
        "lib/Runtime/Library/JavascriptDisposableStack.cpp",
        "lib/Runtime/Library/JavascriptError.cpp",
        "lib/Runtime/Library/JavascriptIteratorZip.cpp",
        "lib/Runtime/Library/JavascriptIteratorChunking.cpp",
        "lib/Runtime/Library/TemporalCalendar.cpp",
        "lib/Runtime/Library/TemporalDuration.cpp",
        "lib/Runtime/Library/TemporalInstant.cpp",
        "lib/Runtime/Library/TemporalPlainDate.cpp",
        "lib/Runtime/Library/TemporalPlainDateTime.cpp",
        "lib/Runtime/Library/TemporalZonedDateTime.cpp",
        "lib/Runtime/Library/TemporalPlainTime.cpp",
        "lib/Runtime/Library/TemporalShared.cpp",
    };

    for (phase4_library_tus) |tu| {
        try std.testing.expect(containsStr(tables_linux.rt_library_group.cxx, tu));
        try std.testing.expect(containsStr(tables_linux.static_order, tu));
        try cwd.access(io, tu, .{});
    }

    // Zero duplicates in static_order and every entry exists on disk.
    var seen_static: std.StringHashMap(void) = .init(allocator);
    defer seen_static.deinit();
    for (tables_linux.static_order) |tu| {
        try std.testing.expect(!seen_static.contains(tu));
        try seen_static.put(tu, {});
        try cwd.access(io, tu, .{});
    }

    // Zero duplicates across all_groups and every group TU exists on disk.
    var seen_groups: std.StringHashMap(void) = .init(allocator);
    defer seen_groups.deinit();
    for (linux.all_groups) |g| {
        for (g.cxx) |tu| {
            try std.testing.expect(!seen_groups.contains(tu));
            try seen_groups.put(tu, {});
            try cwd.access(io, tu, .{});
        }
        for (g.c) |tu| {
            try std.testing.expect(!seen_groups.contains(tu));
            try seen_groups.put(tu, {});
            try cwd.access(io, tu, .{});
        }
        for (g.asm_files) |tu| {
            try std.testing.expect(!seen_groups.contains(tu));
            try seen_groups.put(tu, {});
            try cwd.access(io, tu, .{});
        }
    }

    // Unified Pattern A leaf Zig codec exists on disk, stays freestanding
    // (trapPanic avoids std.Io.Threaded TLS R_X86_64_TPOFF32 under Debug+TSan),
    // and is wired in linux.zig.
    try cwd.access(io, "lib/ZigCodec/zig_codec.zig", .{});
    const zig_codec_src = try cwd.readFileAlloc(io, "lib/ZigCodec/zig_codec.zig", allocator, .limited(64 * 1024));
    defer allocator.free(zig_codec_src);
    try std.testing.expect(std.mem.indexOf(u8, zig_codec_src, "pub const panic =") != null);
    try std.testing.expect(std.mem.indexOf(u8, zig_codec_src, "trapPanic") != null);
    const linux_src = @embedFile("build/linux.zig");
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "\"lib/ZigCodec/zig_codec.zig\"") != null);

    // Node-API v10 provider TUs (used by linux.zig): zero duplicates and all exist on disk.
    var seen_nodeapi: std.StringHashMap(void) = .init(allocator);
    defer seen_nodeapi.deinit();
    try std.testing.expectEqual(@as(usize, 16), tables.nodeapi_provider_tus.len);
    for (tables.nodeapi_provider_tus) |tu| {
        try std.testing.expect(!seen_nodeapi.contains(tu));
        try seen_nodeapi.put(tu, {});
        try std.testing.expect(std.mem.startsWith(u8, tu, "lib/NodeApi/"));
        try cwd.access(io, tu, .{});
    }
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "mac_tables.nodeapi_provider_tus") != null);

    // RV-10 + Fedora/Linux x64 bring-up: zig_codec_obj propagates sanitize_c and .debug
    // when sanitized or debug, uses LLVM (preserving hidden visibility on @export), and
    // disables Zig stack probes so host clang++ sanitizer links do not reference __zig_probe_stack.
    const zig_idx = std.mem.indexOf(u8, linux_src, "const zig_codec_obj =") orelse return error.MissingZigCodec;
    const zig_end = std.mem.indexOfPos(u8, linux_src, zig_idx, "});") orelse return error.MissingZigCodecEnd;
    const zig_block = linux_src[zig_idx..zig_end];
    try std.testing.expect(std.mem.indexOf(u8, zig_block, ".use_llvm = true") != null);
    try std.testing.expect(std.mem.indexOf(u8, zig_block, ".stack_check = false") != null);
    try std.testing.expect(std.mem.indexOf(u8, zig_block, ".sanitize_c =") != null);
    try std.testing.expect(std.mem.indexOf(u8, zig_block, ".debug") != null);
    // Shared ch links zig_codec_obj directly (keeping Common.Codex.Singular at 1 member).
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "ch_link.addFileArg(zig_codec_obj.getEmittedBin())") != null);

    // Clang 17+ UBSan + JIT: C++ UBSan must exclude `function` so indirect calls into
    // mmap'd JIT code do not fault reading [callee - 8] for the 0xc105cafe sentinel.
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "-fno-sanitize=enum,alignment,vptr,pointer-overflow,function") != null);

    // RV-04d: ch-nodeapi host must NOT directly link prov_so or depend on prov_link (uses dlopen/dlsym).
    const host_idx = std.mem.indexOf(u8, linux_src, "const nodeapi_host_obj =") orelse return error.MissingNodeapiHost;
    const stub_idx = std.mem.indexOfPos(u8, linux_src, host_idx, "const nodeapi_stub_obj =") orelse return error.MissingNodeapiStub;
    const host_block = linux_src[host_idx..stub_idx];
    try std.testing.expect(std.mem.indexOf(u8, host_block, "so_bin") != null);
    try std.testing.expect(std.mem.indexOf(u8, host_block, "\"-ldl\"") != null);
    try std.testing.expect(std.mem.indexOf(u8, host_block, "\"-lpthread\"") != null);
    try std.testing.expect(std.mem.indexOf(u8, host_block, "prov_so") == null);
    try std.testing.expect(std.mem.indexOf(u8, host_block, "prov_link") == null);

    // RV-11: shared Node-API depfile helper covers provider, host, stub, and addon TUs.
    try std.testing.expect(std.mem.indexOf(u8, linux_src, "addDepFileOutputArg(dep_name)") != null);
    for ([_][]const u8{ "nodeapi-prov-", "\"nodeapi-host.d\"", "\"nodeapi-stub.d\"", "nodeapi-addon-" }) |needle| {
        try std.testing.expect(std.mem.indexOf(u8, linux_src, needle) != null);
    }

    // Wave H1-A/B SDK header & pkg-config/CMake metadata staging.
    for ([_][]const u8{
        "ChakraCommonWindows.h",
        "ChakraCoreWindows.h",
        "chakra_nodeapi_host.h",
        "lib/pkgconfig/chakracore.pc",
        "lib/pkgconfig/chakracore-nodeapi.pc",
        "lib/cmake/ChakraCore/ChakraCoreConfig.cmake",
    }) |item| {
        try std.testing.expect(std.mem.indexOf(u8, linux_src, item) != null);
    }
}
