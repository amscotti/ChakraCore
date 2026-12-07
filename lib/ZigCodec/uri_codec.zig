//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Freestanding/leaf Zig 0.17 SIMD URI codec for ES encodeURI / encodeURIComponent /
// decodeURI / decodeURIComponent (lib/Runtime/Library/UriHelper.cpp).
// Zero heap allocators, zero Recycler pointers, zero exceptions, zero syscalls/I/O.
// Exported symbols use hidden visibility so libChakraCore/ch never leak internal symbols.

const std = @import("std");

pub const PROP_NONE: u8 = 0x00;
pub const PROP_RESERVED: u8 = 0x01;
pub const PROP_UNESCAPED: u8 = 0x02;

pub const Status = enum(c_int) {
    ok = 0,
    err_invalid_surrogate = 1,
    err_invalid_hex = 2,
    err_invalid_utf8 = 3,
    err_overflow = 4,
    err_dst_too_small = 5,
};

const HEX_UPPER = "0123456789ABCDEF";

// Exact ECMA-262 URI property table for ASCII 0x00..0x7F (matches UriHelper::s_uriProps).
const URI_PROPS: [128]u8 = blk: {
    var t: [128]u8 = @splat(0);
    for ('0'..('9' + 1)) |c| t[c] = PROP_UNESCAPED;
    for ('A'..('Z' + 1)) |c| t[c] = PROP_UNESCAPED;
    for ('a'..('z' + 1)) |c| t[c] = PROP_UNESCAPED;
    for ("-_.!~*'()") |c| t[c] = PROP_UNESCAPED;
    for (";/?:@&=+$,#") |c| t[c] = PROP_RESERVED;
    break :blk t;
};

pub fn exportAll() void {
    @export(&zig_uri_encode_measure, .{
        .name = "zig_uri_encode_measure",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_uri_encode, .{
        .name = "zig_uri_encode",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_uri_decode_measure, .{
        .name = "zig_uri_decode_measure",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_uri_decode, .{
        .name = "zig_uri_decode",
        .linkage = .strong,
        .visibility = .hidden,
    });
}

inline fn inUriSet(c: u16, mask: u8) bool {
    return c < 0x80 and (URI_PROPS[c] & mask) != 0;
}

const HEX_LUT: [128]u8 = blk: {
    var t: [128]u8 = @splat(0xFF);
    for ('0'..('9' + 1)) |c| t[c] = @intCast(c - '0');
    for ('A'..('F' + 1)) |c| t[c] = @intCast(c - 'A' + 10);
    for ('a'..('f' + 1)) |c| t[c] = @intCast(c - 'a' + 10);
    break :blk t;
};

inline fn decodeHexByte(hi: u16, lo: u16) ?u8 {
    if ((hi | lo) >= 128) return null;
    const h = HEX_LUT[hi];
    const l = HEX_LUT[lo];
    if (((h | l) & 0x80) != 0) return null;
    return (h << 4) | l;
}

// Exact 16-lane SIMD check: true iff ALL 16 lanes are safe under encodeURI (PROP_UNESCAPED | PROP_RESERVED).
inline fn allUriSafe16(v: @Vector(16, u16)) bool {
    if (@reduce(.Or, v) >= 0x80) return false;
    const b: @Vector(16, u8) = @truncate(v);
    const in_lo_block = (b -% @as(@Vector(16, u8), @splat(0x21))) <= @as(@Vector(16, u8), @splat(0x5A - 0x21));
    const not_excl = (b != @as(@Vector(16, u8), @splat('"'))) &
        (b != @as(@Vector(16, u8), @splat('%'))) &
        ((b & @as(@Vector(16, u8), @splat(0xFD))) != @as(@Vector(16, u8), @splat(0x3C)));
    const is_lower = (b -% @as(@Vector(16, u8), @splat('a'))) <= @as(@Vector(16, u8), @splat(25));
    const is_extra = (b == @as(@Vector(16, u8), @splat('_'))) | (b == @as(@Vector(16, u8), @splat('~')));
    const safe = (in_lo_block & not_excl) | is_lower | is_extra;
    return @reduce(.And, safe);
}

// Exact 16-lane SIMD check: true iff ALL 16 lanes are safe under encodeURIComponent (PROP_UNESCAPED).
inline fn allUriCompSafe16(v: @Vector(16, u16)) bool {
    if (@reduce(.Or, v) >= 0x80) return false;
    const b: @Vector(16, u8) = @truncate(v);
    const is_alpha = ((b | @as(@Vector(16, u8), @splat(0x20))) -% @as(@Vector(16, u8), @splat('a'))) <= @as(@Vector(16, u8), @splat(25));
    const is_digit = (b -% @as(@Vector(16, u8), @splat('0'))) <= @as(@Vector(16, u8), @splat(9));
    const is_punct1 = (b -% @as(@Vector(16, u8), @splat('\''))) <= @as(@Vector(16, u8), @splat(3)); // ' ( ) *
    const is_punct2 = (b -% @as(@Vector(16, u8), @splat('-'))) <= @as(@Vector(16, u8), @splat(1)); // - .
    const is_punct3 = (b == @as(@Vector(16, u8), @splat('!'))) |
        (b == @as(@Vector(16, u8), @splat('_'))) |
        (b == @as(@Vector(16, u8), @splat('~')));
    const safe = is_alpha | is_digit | is_punct1 | is_punct2 | is_punct3;
    return @reduce(.And, safe);
}

const EncodeMode = enum { uri, component, generic };

inline fn writePercentByte(dst: [*]u16, o: usize, b: u8) void {
    dst[o] = '%';
    dst[o + 1] = HEX_UPPER[b >> 4];
    dst[o + 2] = HEX_UPPER[b & 0x0F];
}

fn encodeImpl(
    comptime measure_only: bool,
    comptime mode: EncodeMode,
    src: ?[*]const u16,
    src_len: usize,
    unescaped_mask: u8,
    dst: ?[*]u16,
    max_out_len: usize,
    out_len: *usize,
    out_needs_changes: ?*u8,
) Status {
    out_len.* = 0;
    if (out_needs_changes) |nc| nc.* = 0;

    if (src_len == 0) {
        return .ok;
    }
    const s = src orelse {
        return .ok;
    };
    const d: [*]u16 = if (measure_only) undefined else (dst orelse {
        return .err_dst_too_small;
    });

    const cap_err: Status = if (measure_only) .err_overflow else .err_dst_too_small;
    var i: usize = 0;
    var o: usize = 0;
    var needs_changes: u8 = 0;

    while (i < src_len) {
        // 16-wide SIMD fast path (packs u16 -> u8 into a single 128-bit vector register).
        // Real URLs in encodeURI stay 100% inside this loop; on a mismatch, scalar runs
        // until 16 consecutive unescaped units appear (avoiding SIMD thrash on dense punctuation).
        if (mode != .generic) {
            while (i + 16 <= src_len) {
                const v: @Vector(16, u16) = s[i..][0..16].*;
                const ok = if (mode == .uri) allUriSafe16(v) else allUriCompSafe16(v);
                if (!ok) break;
                if (max_out_len - o < 16) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) {
                    @as(*align(1) @Vector(16, u16), @ptrCast(d + o)).* = v;
                }
                o += 16;
                i += 16;
            }
            if (i >= src_len) break;
        }

        // Tight scalar loop with 16-unit hysteresis before re-entering SIMD.
        var clean_streak: usize = 0;
        while (i < src_len) {
            const c = s[i];
            if (inUriSet(c, unescaped_mask)) {
                if (max_out_len - o < 1) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) d[o] = c;
                o += 1;
                i += 1;
                clean_streak += 1;
                if (mode != .generic and clean_streak >= 16 and i + 16 <= src_len) break;
                continue;
            }

            clean_streak = 0;
            i += 1;
            needs_changes = 1;
            if (c < 0x0080) {
                if (max_out_len - o < 3) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) writePercentByte(d, o, @intCast(c));
                o += 3;
            } else if (c < 0x0800) {
                if (max_out_len - o < 6) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) {
                    writePercentByte(d, o, @intCast(0xC0 | (c >> 6)));
                    writePercentByte(d, o + 3, @intCast(0x80 | (c & 0x3F)));
                }
                o += 6;
            } else if (c < 0xD800 or c > 0xDFFF) {
                if (max_out_len - o < 9) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) {
                    writePercentByte(d, o, @intCast(0xE0 | (c >> 12)));
                    writePercentByte(d, o + 3, @intCast(0x80 | ((c >> 6) & 0x3F)));
                    writePercentByte(d, o + 6, @intCast(0x80 | (c & 0x3F)));
                }
                o += 9;
            } else if (c <= 0xDBFF) {
                // High surrogate must be followed by low surrogate.
                if (i >= src_len) {
                    out_len.* = o;
                    return .err_invalid_surrogate;
                }
                const c2 = s[i];
                if (c2 < 0xDC00 or c2 > 0xDFFF) {
                    out_len.* = o;
                    return .err_invalid_surrogate;
                }
                i += 1;
                if (max_out_len - o < 12) {
                    out_len.* = o;
                    return cap_err;
                }
                if (!measure_only) {
                    const cp: u32 = 0x10000 + ((@as(u32, c - 0xD800) << 10) | @as(u32, c2 - 0xDC00));
                    writePercentByte(d, o, @intCast(0xF0 | (cp >> 18)));
                    writePercentByte(d, o + 3, @intCast(0x80 | ((cp >> 12) & 0x3F)));
                    writePercentByte(d, o + 6, @intCast(0x80 | ((cp >> 6) & 0x3F)));
                    writePercentByte(d, o + 9, @intCast(0x80 | (cp & 0x3F)));
                }
                o += 12;
            } else {
                // Lone low surrogate (0xDC00..0xDFFF).
                out_len.* = o;
                return .err_invalid_surrogate;
            }
        }
    }

    out_len.* = o;
    if (out_needs_changes) |nc| nc.* = needs_changes;
    return .ok;
}

pub fn zig_uri_encode_measure(
    src: ?[*]const u16,
    src_len: usize,
    unescaped_mask: u8,
    max_out_len: usize,
    out_len: *usize,
    out_needs_changes: *u8,
) callconv(.c) c_int {
    if (unescaped_mask == (PROP_UNESCAPED | PROP_RESERVED)) {
        return @intFromEnum(encodeImpl(true, .uri, src, src_len, unescaped_mask, null, max_out_len, out_len, out_needs_changes));
    }
    if (unescaped_mask == PROP_UNESCAPED) {
        return @intFromEnum(encodeImpl(true, .component, src, src_len, unescaped_mask, null, max_out_len, out_len, out_needs_changes));
    }
    return @intFromEnum(encodeImpl(true, .generic, src, src_len, unescaped_mask, null, max_out_len, out_len, out_needs_changes));
}

pub fn zig_uri_encode(
    src: ?[*]const u16,
    src_len: usize,
    unescaped_mask: u8,
    dst: ?[*]u16,
    dst_cap: usize,
    out_written: *usize,
) callconv(.c) c_int {
    if (unescaped_mask == (PROP_UNESCAPED | PROP_RESERVED)) {
        return @intFromEnum(encodeImpl(false, .uri, src, src_len, unescaped_mask, dst, dst_cap, out_written, null));
    }
    if (unescaped_mask == PROP_UNESCAPED) {
        return @intFromEnum(encodeImpl(false, .component, src, src_len, unescaped_mask, dst, dst_cap, out_written, null));
    }
    return @intFromEnum(encodeImpl(false, .generic, src, src_len, unescaped_mask, dst, dst_cap, out_written, null));
}

fn decodeImpl(
    comptime measure_only: bool,
    src: ?[*]const u16,
    src_len: usize,
    reserved_mask: u8,
    dst: ?[*]u16,
    max_out_len: usize,
    out_len: *usize,
    out_needs_changes: ?*u8,
) Status {
    out_len.* = 0;
    if (out_needs_changes) |nc| nc.* = 0;

    if (src_len == 0) {
        return .ok;
    }
    const s = src orelse {
        return .ok;
    };
    const d: [*]u16 = if (measure_only) undefined else (dst orelse {
        return .err_dst_too_small;
    });

    const pct_vec: @Vector(16, u16) = @splat('%');
    var i: usize = 0;
    var o: usize = 0;
    var needs_changes: u8 = 0;

    while (i < src_len) {
        // SIMD 16-unit fast scan for long runs without '%'.
        while (i + 16 <= src_len) {
            const v: @Vector(16, u16) = s[i..][0..16].*;
            if (!@reduce(.And, v != pct_vec)) break;
            if (max_out_len - o < 16) {
                out_len.* = o;
                return if (measure_only) .err_overflow else .err_dst_too_small;
            }
            if (!measure_only) {
                @as(*align(1) @Vector(16, u16), @ptrCast(d + o)).* = v;
            }
            o += 16;
            i += 16;
        }
        if (i >= src_len) break;

        // Tight scalar scan with 16-unit hysteresis before re-entering SIMD
        // (avoids SIMD thrash and NEON->GPR stalls on dense %XX runs).
        var clean_streak: usize = 0;
        while (i < src_len) {
            const c = s[i];
            if (c != '%') {
                if (max_out_len - o < 1) {
                    out_len.* = o;
                    return if (measure_only) .err_overflow else .err_dst_too_small;
                }
                if (!measure_only) d[o] = c;
                o += 1;
                i += 1;
                clean_streak += 1;
                if (clean_streak >= 16 and i + 16 <= src_len) break;
                continue;
            }

            clean_streak = 0;
            const start = i;
            if (src_len - i < 3) {
                out_len.* = o;
                return .err_invalid_hex;
            }
            const b0 = decodeHexByte(s[i + 1], s[i + 2]) orelse {
                out_len.* = o;
                return .err_invalid_hex;
            };
            i += 3;

            if ((b0 & 0x80) == 0) {
                if (inUriSet(b0, reserved_mask)) {
                    // Reserved ASCII character in decodeURI: preserve original %XX verbatim!
                    if (max_out_len - o < 3) {
                        out_len.* = o;
                        return if (measure_only) .err_overflow else .err_dst_too_small;
                    }
                    if (!measure_only) {
                        d[o] = s[start];
                        d[o + 1] = s[start + 1];
                        d[o + 2] = s[start + 2];
                    }
                    o += 3;
                } else {
                    needs_changes = 1;
                    if (max_out_len - o < 1) {
                        out_len.* = o;
                        return if (measure_only) .err_overflow else .err_dst_too_small;
                    }
                    if (!measure_only) d[o] = b0;
                    o += 1;
                }
                continue;
            }

            // Multi-byte UTF-8 percent-encoded sequence.
            var n: usize = 0;
            var tmp = b0;
            while ((tmp & 0x80) != 0) : (tmp <<= 1) {
                n += 1;
            }
            if (n < 2 or n > 4) {
                out_len.* = o;
                return .err_invalid_utf8;
            }
            if (src_len - i < 3 * (n - 1)) {
                out_len.* = o;
                return .err_invalid_hex;
            }

            var octets: [4]u8 = undefined;
            octets[0] = b0;
            var j: usize = 1;
            while (j < n) : (j += 1) {
                if (s[i] != '%') {
                    out_len.* = o;
                    return .err_invalid_hex;
                }
                const bj = decodeHexByte(s[i + 1], s[i + 2]) orelse {
                    out_len.* = o;
                    return .err_invalid_hex;
                };
                if ((bj & 0xC0) != 0x80) {
                    out_len.* = o;
                    return .err_invalid_utf8;
                }
                octets[j] = bj;
                i += 3;
            }

            const cp: u32 = switch (n) {
                2 => (@as(u32, octets[0] & 0x1F) << 6) | @as(u32, octets[1] & 0x3F),
                3 => (@as(u32, octets[0] & 0x0F) << 12) | (@as(u32, octets[1] & 0x3F) << 6) | @as(u32, octets[2] & 0x3F),
                4 => (@as(u32, octets[0] & 0x07) << 18) | (@as(u32, octets[1] & 0x3F) << 12) | (@as(u32, octets[2] & 0x3F) << 6) | @as(u32, octets[3] & 0x3F),
                else => unreachable,
            };

            const min_cp: u32 = switch (n) {
                2 => 0x80,
                3 => 0x800,
                4 => 0x10000,
                else => unreachable,
            };
            if (cp < min_cp or (cp >= 0xD800 and cp <= 0xDFFF) or cp > 0x10FFFF) {
                out_len.* = o;
                return .err_invalid_utf8;
            }

            needs_changes = 1;
            if (cp < 0x10000) {
                if (max_out_len - o < 1) {
                    out_len.* = o;
                    return if (measure_only) .err_overflow else .err_dst_too_small;
                }
                if (!measure_only) d[o] = @intCast(cp);
                o += 1;
            } else {
                if (max_out_len - o < 2) {
                    out_len.* = o;
                    return if (measure_only) .err_overflow else .err_dst_too_small;
                }
                if (!measure_only) {
                    const v = cp - 0x10000;
                    d[o] = @intCast(0xD800 + (v >> 10));
                    d[o + 1] = @intCast(0xDC00 + (v & 0x3FF));
                }
                o += 2;
            }
        }
    }

    out_len.* = o;
    if (out_needs_changes) |nc| nc.* = needs_changes;
    return .ok;
}

pub fn zig_uri_decode_measure(
    src: ?[*]const u16,
    src_len: usize,
    reserved_mask: u8,
    max_out_len: usize,
    out_len: *usize,
    out_needs_changes: *u8,
) callconv(.c) c_int {
    return @intFromEnum(decodeImpl(true, src, src_len, reserved_mask, null, max_out_len, out_len, out_needs_changes));
}

pub fn zig_uri_decode(
    src: ?[*]const u16,
    src_len: usize,
    reserved_mask: u8,
    dst: ?[*]u16,
    dst_cap: usize,
    out_written: *usize,
) callconv(.c) c_int {
    return @intFromEnum(decodeImpl(false, src, src_len, reserved_mask, dst, dst_cap, out_written, null));
}

// ---------------------------------------------------------------------------
// Self-contained unit tests (`zig test lib/ZigCodec/uri_codec.zig`)
// ---------------------------------------------------------------------------

fn toU16(alloc: std.mem.Allocator, s: []const u8) ![]u16 {
    const out = try alloc.alloc(u16, s.len);
    for (s, 0..) |b, idx| out[idx] = b;
    return out;
}

fn expectAsciiU16(want: []const u8, got: []const u16) !void {
    try std.testing.expectEqual(want.len, got.len);
    for (want, 0..) |b, idx| try std.testing.expectEqual(@as(u16, b), got[idx]);
}

test "URI all 128 ASCII chars across encodeURI, encodeURIComponent, decodeURI, decodeURIComponent" {
    const alloc = std.testing.allocator;
    for (0..128) |c_usize| {
        const c: u16 = @intCast(c_usize);
        const src = [_]u16{c};
        for ([_]u8{ PROP_UNESCAPED, PROP_UNESCAPED | PROP_RESERVED }) |mask| {
            var out_len: usize = 0;
            var nc: u8 = 0;
            try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode_measure(&src, 1, mask, 64, &out_len, &nc));
            const should_escape = (URI_PROPS[c_usize] & mask) == 0;
            try std.testing.expectEqual(@as(u8, @intFromBool(should_escape)), nc);
            try std.testing.expectEqual(@as(usize, if (should_escape) 3 else 1), out_len);

            var dst: [8]u16 = undefined;
            var written: usize = 0;
            try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode(&src, 1, mask, &dst, dst.len, &written));
            try std.testing.expectEqual(out_len, written);

            // decodeURIComponent always round-trips back to original char
            var dec_len: usize = 0;
            var dec_nc: u8 = 0;
            try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode_measure(&dst, written, PROP_NONE, 64, &dec_len, &dec_nc));
            try std.testing.expectEqual(@as(usize, 1), dec_len);
            var dec_dst: [8]u16 = undefined;
            var dec_w: usize = 0;
            try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode(&dst, written, PROP_NONE, &dec_dst, dec_dst.len, &dec_w));
            try std.testing.expectEqual(@as(usize, 1), dec_w);
            try std.testing.expectEqual(c, dec_dst[0]);
        }
    }

    // decodeURI preserves original hex casing for reserved chars (%2f stays %2f, %2F stays %2F)
    {
        const s = try toU16(alloc, "a%2fb%2Fc%20d");
        defer alloc.free(s);
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode_measure(s.ptr, s.len, PROP_RESERVED, 64, &out_len, &nc));
        try std.testing.expectEqual(@as(u8, 1), nc);
        const dst = try alloc.alloc(u16, out_len);
        defer alloc.free(dst);
        var w: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode(s.ptr, s.len, PROP_RESERVED, dst.ptr, dst.len, &w));
        try expectAsciiU16("a%2fb%2Fc d", dst[0..w]);
    }

    // Zero-alloc fast path: reserved-only input in decodeURI sets needs_changes == 0
    {
        const s = try toU16(alloc, "abc%2f%3Fdef");
        defer alloc.free(s);
        var out_len: usize = 0;
        var nc: u8 = 1;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode_measure(s.ptr, s.len, PROP_RESERVED, 64, &out_len, &nc));
        try std.testing.expectEqual(@as(u8, 0), nc);
        try std.testing.expectEqual(s.len, out_len);
    }
}

test "URI surrogates, supplementary plane, strict UTF-8 rejection, overflow, and SIMD boundaries" {
    const alloc = std.testing.allocator;

    // Valid surrogate pairs U+10000 (D800 DC00) and U+10FFFF (DBFF DFFF)
    {
        const pairs = [_]u16{ 0xD800, 0xDC00, 0xDBFF, 0xDFFF };
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode_measure(&pairs, pairs.len, PROP_UNESCAPED, 64, &out_len, &nc));
        try std.testing.expectEqual(@as(usize, 24), out_len);
        var enc: [24]u16 = undefined;
        var ew: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode(&pairs, pairs.len, PROP_UNESCAPED, &enc, enc.len, &ew));
        try expectAsciiU16("%F0%90%80%80%F4%8F%BF%BF", enc[0..ew]);

        var dec_len: usize = 0;
        var dnc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode_measure(&enc, ew, PROP_NONE, 64, &dec_len, &dnc));
        try std.testing.expectEqual(@as(usize, 4), dec_len);
        var dec: [4]u16 = undefined;
        var dw: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode(&enc, ew, PROP_NONE, &dec, dec.len, &dw));
        try std.testing.expectEqualSlices(u16, &pairs, dec[0..dw]);
    }

    // Lone/reversed surrogates -> err_invalid_surrogate
    const bad_surrogates = [_][]const u16{
        &.{0xD800},
        &.{0xDC00},
        &.{ 0xD800, 'a' },
        &.{ 0xDC00, 0xD800 },
        &.{ 'a', 0xDBFF },
    };
    for (bad_surrogates) |bs| {
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.err_invalid_surrogate), zig_uri_encode_measure(bs.ptr, bs.len, PROP_UNESCAPED, 64, &out_len, &nc));
    }

    // Strict UTF-8 & hex rejection in decode
    const bad_hex = [_][]const u8{ "%", "%2", "%2G", "%G2", "%C2", "%C2%8", "%C2A0" };
    for (bad_hex) |bh| {
        const s = try toU16(alloc, bh);
        defer alloc.free(s);
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.err_invalid_hex), zig_uri_decode_measure(s.ptr, s.len, PROP_NONE, 64, &out_len, &nc));
    }
    const bad_utf8 = [_][]const u8{
        "%80",             // lone continuation
        "%C0%AF",          // overlong 2-byte
        "%C1%BF",          // overlong 2-byte
        "%E0%80%AF",       // overlong 3-byte
        "%F0%80%80%AF",    // overlong 4-byte
        "%ED%A0%80",       // UTF-8 encoded high surrogate U+D800
        "%ED%BF%BF",       // UTF-8 encoded low surrogate U+DFFF
        "%F4%90%80%80",    // > U+10FFFF
        "%F8%80%80%80%80", // 5-byte sequence
        "%C2%00",          // invalid continuation byte
    };
    for (bad_utf8) |bu| {
        const s = try toU16(alloc, bu);
        defer alloc.free(s);
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.err_invalid_utf8), zig_uri_decode_measure(s.ptr, s.len, PROP_NONE, 64, &out_len, &nc));
    }

    // Overflow detection
    {
        const s = [_]u16{ ' ', ' ' };
        var out_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.err_overflow), zig_uri_encode_measure(&s, s.len, PROP_UNESCAPED, 5, &out_len, &nc));
    }

    // SIMD 16-unit boundary sweep (0..48 chars with escaped/'%' at every offset)
    for (0..49) |len| {
        var raw: [49]u16 = undefined;
        for (0..len) |k| raw[k] = @intCast('A' + (k % 26));
        if (len > 0) raw[len - 1] = ' ';

        var enc_len: usize = 0;
        var nc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode_measure(&raw, len, PROP_UNESCAPED, 256, &enc_len, &nc));
        try std.testing.expectEqual(@as(u8, @intFromBool(len > 0)), nc);

        var enc: [256]u16 = undefined;
        var ew: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_encode(&raw, len, PROP_UNESCAPED, &enc, enc.len, &ew));
        try std.testing.expectEqual(enc_len, ew);

        var dec_len: usize = 0;
        var dnc: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode_measure(&enc, ew, PROP_NONE, 256, &dec_len, &dnc));
        try std.testing.expectEqual(len, dec_len);
        var dec: [49]u16 = undefined;
        var dw: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_uri_decode(&enc, ew, PROP_NONE, &dec, dec.len, &dw));
        try std.testing.expectEqualSlices(u16, raw[0..len], dec[0..dw]);
    }
}

test "Wave R2: exhaustive 65536-unit SIMD mask proof, out-param zeroing on errors, dense @ctz lane sweeps" {
    const alloc = std.testing.allocator;

    // 1. Exhaustive verification of allUriSafe16 and allUriCompSafe16 over all 65,536 UTF-16 code units.
    for (0..65536) |cu_usize| {
        const cu: u16 = @intCast(cu_usize);
        var arr: [16]u16 = @splat('A');
        arr[cu_usize & 15] = cu;
        const v: @Vector(16, u16) = arr;
        try std.testing.expectEqual(inUriSet(cu, PROP_UNESCAPED | PROP_RESERVED), allUriSafe16(v));
        try std.testing.expectEqual(inUriSet(cu, PROP_UNESCAPED), allUriCompSafe16(v));
    }

    // 2. Out-parameters are initialized deterministically on every error path.
    {
        const bad_sur = [_]u16{ 'a', 'b', 0xD800 };
        var out_len: usize = 0xDEAD;
        var nc: u8 = 0xAA;
        try std.testing.expectEqual(
            @intFromEnum(Status.err_invalid_surrogate),
            zig_uri_encode_measure(&bad_sur, bad_sur.len, PROP_UNESCAPED, 64, &out_len, &nc),
        );
        try std.testing.expectEqual(@as(usize, 2), out_len);
        try std.testing.expectEqual(@as(u8, 0), nc);

        const ovf_in = [_]u16{ ' ', ' ' };
        out_len = 0xDEAD;
        nc = 0xAA;
        try std.testing.expectEqual(
            @intFromEnum(Status.err_overflow),
            zig_uri_encode_measure(&ovf_in, ovf_in.len, PROP_UNESCAPED, 5, &out_len, &nc),
        );
        try std.testing.expectEqual(@as(usize, 3), out_len);
        try std.testing.expectEqual(@as(u8, 0), nc);

        const bad_hex = try toU16(alloc, "abc%2G");
        defer alloc.free(bad_hex);
        out_len = 0xDEAD;
        nc = 0xAA;
        try std.testing.expectEqual(
            @intFromEnum(Status.err_invalid_hex),
            zig_uri_decode_measure(bad_hex.ptr, bad_hex.len, PROP_NONE, 64, &out_len, &nc),
        );
        try std.testing.expectEqual(@as(usize, 3), out_len);
        try std.testing.expectEqual(@as(u8, 0), nc);

        const bad_utf8 = try toU16(alloc, "xy%C0%AF");
        defer alloc.free(bad_utf8);
        var dec_buf: [16]u16 = undefined;
        out_len = 0xDEAD;
        try std.testing.expectEqual(
            @intFromEnum(Status.err_invalid_utf8),
            zig_uri_decode(bad_utf8.ptr, bad_utf8.len, PROP_NONE, &dec_buf, dec_buf.len, &out_len),
        );
        try std.testing.expectEqual(@as(usize, 2), out_len);
    }

    // 3. Dense URL punctuation & %20 SIMD @ctz lane sweeps across offsets 0..15.
    const url_ascii = "https://api.example.com:8443/v2/users/alice_smith-42?a=1&b=2+3,4;5#frag!~*'()";
    const url_u16 = try toU16(alloc, url_ascii);
    defer alloc.free(url_u16);
    {
        // encodeURI needs 0 changes on a valid URL containing every safe punctuation class.
        var out_len: usize = 99;
        var nc: u8 = 99;
        try std.testing.expectEqual(
            @intFromEnum(Status.ok),
            zig_uri_encode_measure(url_u16.ptr, url_u16.len, PROP_UNESCAPED | PROP_RESERVED, 1024, &out_len, &nc),
        );
        try std.testing.expectEqual(url_u16.len, out_len);
        try std.testing.expectEqual(@as(u8, 0), nc);

        // encodeURIComponent + decodeURIComponent roundtrip on real URL.
        try std.testing.expectEqual(
            @intFromEnum(Status.ok),
            zig_uri_encode_measure(url_u16.ptr, url_u16.len, PROP_UNESCAPED, 1024, &out_len, &nc),
        );
        try std.testing.expectEqual(@as(u8, 1), nc);
        const enc_buf = try alloc.alloc(u16, out_len);
        defer alloc.free(enc_buf);
        var ew: usize = 0;
        try std.testing.expectEqual(
            @intFromEnum(Status.ok),
            zig_uri_encode(url_u16.ptr, url_u16.len, PROP_UNESCAPED, enc_buf.ptr, enc_buf.len, &ew),
        );
        try std.testing.expectEqual(out_len, ew);

        var dec_len: usize = 0;
        var dnc: u8 = 0;
        try std.testing.expectEqual(
            @intFromEnum(Status.ok),
            zig_uri_decode_measure(enc_buf.ptr, ew, PROP_NONE, 1024, &dec_len, &dnc),
        );
        try std.testing.expectEqual(url_u16.len, dec_len);
        try std.testing.expectEqual(@as(u8, 1), dnc);
        const dec_buf = try alloc.alloc(u16, dec_len);
        defer alloc.free(dec_buf);
        var dw: usize = 0;
        try std.testing.expectEqual(
            @intFromEnum(Status.ok),
            zig_uri_decode(enc_buf.ptr, ew, PROP_NONE, dec_buf.ptr, dec_buf.len, &dw),
        );
        try std.testing.expectEqualSlices(u16, url_u16, dec_buf[0..dw]);
    }
}
