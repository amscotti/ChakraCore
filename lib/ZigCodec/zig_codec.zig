//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Unified Pattern A freestanding leaf Zig codec compilation unit (`zig_codec.o`).
// Zero heap allocators, zero Recycler pointers, zero exceptions, zero syscalls/I/O.
// Every C-ABI export uses `.visibility = .hidden` so libChakraCore and ch never
// leak internal Zig codec symbols.

const builtin = @import("builtin");
const std = @import("std");

// Keep non-test builds freestanding: Zig's default panic handler pulls in
// std.debug/std.Io.Threaded TLS symbols that emit R_X86_64_TPOFF32 relocations
// under -O Debug -fsanitize-thread, breaking libChakraCore.so linking on Linux.
fn trapPanic(_: []const u8, _: ?usize) noreturn {
    @branchHint(.cold);
    @trap();
}

pub const panic = if (builtin.is_test)
    std.debug.FullPanic(std.debug.defaultPanic)
else
    std.debug.FullPanic(trapPanic);

pub const u8a = @import("u8a_codec.zig");
pub const strtod = @import("strtod.zig");
pub const utf8 = @import("utf8_codec.zig");
pub const uri = @import("uri_codec.zig");

comptime {
    if (!builtin.is_test) {
        u8a.exportAll();
        strtod.exportAll();
        utf8.exportAll();
        uri.exportAll();
    }
}

test {
    _ = u8a;
    _ = strtod;
    _ = utf8;
    _ = uri;
}
