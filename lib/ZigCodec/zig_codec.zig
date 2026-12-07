//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Unified Pattern A freestanding leaf Zig codec compilation unit (`zig_codec.o`).
// Zero heap allocators, zero Recycler pointers, zero exceptions, zero syscalls/I/O.
// Every C-ABI export uses `.visibility = .hidden` so libChakraCore and ch never
// leak internal Zig codec symbols.

const builtin = @import("builtin");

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
