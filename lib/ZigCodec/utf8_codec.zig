//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// Freestanding/leaf Zig 0.17 SIMD UTF-8 / CESU-8 / UTF-16 codec for Utf8Codex.cpp.
// Zero heap allocators, zero Recycler pointers, zero exceptions, zero syscalls/I/O.
// Preserves ChakraCore's exact OS 1713952 + GR-EN1 byte-advancement, IsValidWideChar,
// doChunkedEncoding truncation rewind, and doThrowOnInvalidWCHARs status-code contracts.
// Exported symbols use hidden visibility so libChakraCore/ch never leak internal symbols.

const std = @import("std");

pub const OPT_DEFAULT: u32 = 0x00;
pub const OPT_ALLOW_THREE_BYTE_SURROGATES: u32 = 0x01;
pub const OPT_CHUNKED_ENCODING: u32 = 0x02;
pub const OPT_SECOND_SURROGATE_PAIR: u32 = 0x04;
pub const OPT_ALLOW_INVALID_WCHARS: u32 = 0x08;
pub const OPT_THROW_ON_INVALID_WCHARS: u32 = 0x10;

pub const KIND_CESU8: u8 = 0;
pub const KIND_TRUE_UTF8: u8 = 1;

pub const Status = enum(c_int) {
    ok = 0,
    err_invalid = 1,
    err_dst_too_small = 2,
};

const REPLACEMENT_CHAR: u16 = 0xFFFD;

pub fn exportAll() void {
    @export(&zig_utf8_decode_tail, .{
        .name = "zig_utf8_decode_tail",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_decode_units, .{
        .name = "zig_utf8_decode_units",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_calculate_length, .{
        .name = "zig_utf8_calculate_length",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_char_index_to_byte_index, .{
        .name = "zig_utf8_char_index_to_byte_index",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_byte_index_to_char_index, .{
        .name = "zig_utf8_byte_index_to_char_index",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_encode_measure, .{
        .name = "zig_utf8_encode_measure",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_encode, .{
        .name = "zig_utf8_encode",
        .linkage = .strong,
        .visibility = .hidden,
    });
    @export(&zig_utf8_chars_are_equal, .{
        .name = "zig_utf8_chars_are_equal",
        .linkage = .strong,
        .visibility = .hidden,
    });
}

// Exact match for utf8::IsValidWideChar (Utf8Codex.cpp:82-85).
pub inline fn isValidWideChar(ch: u16) bool {
    return (ch < 0xFDD0) or ((ch > 0xFDEF) and (ch <= 0xFFEF)) or ((ch >= 0xFFF9) and (ch <= 0xFFFD));
}

inline fn inRange(b: u8, lo: u8, hi: u8) bool {
    return b >= lo and b <= hi;
}

inline fn encodedBytes(prefix: u8) usize {
    if (prefix < 0xC0) return 1;
    if (prefix < 0xE0) return 2;
    if (prefix < 0xF0) return 3;
    return 4;
}

const TailResult = struct {
    status: Status,
    ch: u16,
    advance: isize,
    truncated: bool,
};

inline fn unknownResult(options: u32, advance: isize, truncated: bool) TailResult {
    if ((options & OPT_THROW_ON_INVALID_WCHARS) != 0) {
        return .{ .status = .err_invalid, .ch = REPLACEMENT_CHAR, .advance = advance, .truncated = truncated };
    }
    return .{ .status = .ok, .ch = REPLACEMENT_CHAR, .advance = advance, .truncated = truncated };
}

// Exact port of utf8::DecodeTail (Utf8Codex.cpp:88-314).
// `ptr` points to byte AFTER lead byte `c1`, with `remaining` bytes left.
fn decodeTailCore(ptr: ?[*]const u8, remaining: usize, c1: u8, options: *u32) TailResult {
    const eff_rem: usize = if (ptr == null) 0 else remaining;
    switch (encodedBytes(c1)) {
        1 => {
            if (c1 < 0x80) {
                return .{ .status = .ok, .ch = c1, .advance = 0, .truncated = false };
            }
            if ((options.* & OPT_SECOND_SURROGATE_PAIR) != 0) {
                // High surrogate was already returned with ptr left on c2 (byte 1).
                // Caller then consumed c2 as `c1`, so `ptr[0]` is c3 and `ptr[1]` is c4.
                if (eff_rem >= 2) {
                    const p = ptr.?;
                    const c3 = p[0];
                    const c4 = p[1];
                    const ch: u16 = ((@as(u16, c3 & 0x0F) << 6) | @as(u16, c4 & 0x3F)) + 0xDC00;
                    options.* &= ~OPT_SECOND_SURROGATE_PAIR;
                    return .{ .status = .ok, .ch = ch, .advance = 2, .truncated = false };
                }
                options.* &= ~OPT_SECOND_SURROGATE_PAIR;
                return unknownResult(options.*, 0, false);
            }
            // Standalone 10xxxxxx trail byte in lead position.
            return unknownResult(options.*, 0, false);
        },
        2 => {
            if (eff_rem < 1) {
                if ((options.* & OPT_CHUNKED_ENCODING) != 0) {
                    return unknownResult(options.*, -1, true);
                }
                return unknownResult(options.*, 0, false);
            }
            const c2 = ptr.?[0];
            if (inRange(c1, 0xC2, 0xDF) and inRange(c2, 0x80, 0xBF)) {
                const ch: u16 = (@as(u16, c1 & 0x1F) << 6) | @as(u16, c2 & 0x3F);
                if (!isValidWideChar(ch) and (options.* & OPT_ALLOW_INVALID_WCHARS) == 0) {
                    return unknownResult(options.*, 1, false);
                }
                return .{ .status = .ok, .ch = ch, .advance = 1, .truncated = false };
            }
            return unknownResult(options.*, 0, false);
        },
        3 => {
            if (eff_rem < 2) {
                if ((options.* & OPT_CHUNKED_ENCODING) != 0) {
                    return unknownResult(options.*, -1, true);
                }
                // GR-EN1 / OS 1713952 parity: only drop lead byte when not chunked.
                return unknownResult(options.*, 0, false);
            }
            const p = ptr.?;
            const c2 = p[0];
            const c3 = p[1];
            const valid_c3 = inRange(c3, 0x80, 0xBF);
            const valid = valid_c3 and (
                (c1 == 0xE0 and inRange(c2, 0xA0, 0xBF)) or
                (inRange(c1, 0xE1, 0xEC) and inRange(c2, 0x80, 0xBF)) or
                (c1 == 0xED and inRange(c2, 0x80, 0x9F)) or
                (inRange(c1, 0xEE, 0xEF) and inRange(c2, 0x80, 0xBF)) or
                ((options.* & OPT_ALLOW_THREE_BYTE_SURROGATES) != 0 and c1 == 0xED and inRange(c2, 0x80, 0xBF))
            );
            if (valid) {
                const ch: u16 = (@as(u16, c1 & 0x0F) << 12) | (@as(u16, c2 & 0x3F) << 6) | @as(u16, c3 & 0x3F);
                if (!isValidWideChar(ch) and (options.* & (OPT_ALLOW_THREE_BYTE_SURROGATES | OPT_ALLOW_INVALID_WCHARS)) == 0) {
                    return unknownResult(options.*, 2, false);
                }
                return .{ .status = .ok, .ch = ch, .advance = 2, .truncated = false };
            }
            // OS 1713952: only drop illegal lead byte; retry next byte.
            return unknownResult(options.*, 0, false);
        },
        else => {
            if (eff_rem < 3) {
                if ((options.* & OPT_CHUNKED_ENCODING) != 0) {
                    return unknownResult(options.*, -1, true);
                }
                return unknownResult(options.*, 0, false);
            }
            const p = ptr.?;
            const c2 = p[0];
            const c3 = p[1];
            const c4 = p[2];
            const valid = inRange(c3, 0x80, 0xBF) and inRange(c4, 0x80, 0xBF) and (
                (c1 == 0xF0 and inRange(c2, 0x90, 0xBF)) or
                (inRange(c1, 0xF1, 0xF3) and inRange(c2, 0x80, 0xBF)) or
                (c1 == 0xF4 and inRange(c2, 0x80, 0x8F))
            );
            if (!valid) {
                // OS 1713952: only drop illegal lead byte; retry next byte.
                return unknownResult(options.*, 0, false);
            }
            var hi: u16 = (@as(u16, c1 & 0x07) << 2) | (@as(u16, c2 & 0x30) >> 4);
            hi = (hi - 1) << 6;
            hi |= (@as(u16, c2 & 0x0F) << 2);
            hi |= (@as(u16, c3 & 0x30) >> 4);
            hi += 0xD800;
            options.* |= OPT_SECOND_SURROGATE_PAIR;
            return .{ .status = .ok, .ch = hi, .advance = 0, .truncated = false };
        },
    }
}

pub fn zig_utf8_decode_tail(
    ptr: ?[*]const u8,
    remaining: usize,
    c1: u8,
    inout_options: *u32,
    out_advance: *isize,
    out_ch: *u16,
    out_truncated: ?*u8,
) callconv(.c) c_int {
    const res = decodeTailCore(ptr, remaining, c1, inout_options);
    out_advance.* = res.advance;
    out_ch.* = res.ch;
    if (out_truncated) |t| {
        t.* = @intFromBool(res.truncated);
    }
    return @intFromEnum(res.status);
}

// Helper: decode one UTF-16 code unit from src[pos..src_len], advancing pos.
// Returns status, emitted char, and whether pos advanced (false on chunked truncation).
inline fn decodeOne(
    src: [*]const u8,
    src_len: usize,
    pos: *usize,
    options: *u32,
    truncated: *bool,
) struct { status: Status, ch: u16, progressed: bool } {
    const start = pos.*;
    const c1 = src[start];
    pos.* = start + 1;
    if (c1 < 0x80) {
        return .{ .status = .ok, .ch = c1, .progressed = true };
    }
    const rem = src_len - pos.*;
    const res = decodeTailCore(if (rem == 0) null else src + pos.*, rem, c1, options);
    if (res.truncated) truncated.* = true;
    if (res.advance < 0) {
        pos.* -= @intCast(-res.advance);
    } else {
        pos.* += @intCast(res.advance);
    }
    return .{ .status = res.status, .ch = res.ch, .progressed = pos.* > start };
}

pub fn zig_utf8_decode_units(
    dst: ?[*]u16,
    dst_cap: usize,
    src: ?[*]const u8,
    src_len: usize,
    options: u32,
    out_src_consumed: *usize,
    out_dst_written: *usize,
    out_truncated: ?*u8,
) callconv(.c) c_int {
    if (out_truncated) |t| t.* = 0;
    if (src_len == 0 or dst_cap == 0) {
        out_src_consumed.* = 0;
        out_dst_written.* = 0;
        return @intFromEnum(Status.ok);
    }
    const s = src orelse {
        out_src_consumed.* = 0;
        out_dst_written.* = 0;
        return @intFromEnum(Status.ok);
    };
    const d = dst orelse {
        out_src_consumed.* = 0;
        out_dst_written.* = 0;
        return @intFromEnum(Status.err_dst_too_small);
    };

    var local_opts = options;
    var i: usize = 0;
    var o: usize = 0;
    var trunc = false;

    while (i < src_len and o < dst_cap) {
        // SIMD 16-byte ASCII fast path (only when not mid-surrogate-pair).
        if ((local_opts & OPT_SECOND_SURROGATE_PAIR) == 0) {
            while (i + 16 <= src_len and o + 16 <= dst_cap) {
                const v8: @Vector(16, u8) = s[i..][0..16].*;
                const non_ascii: u16 = @bitCast(v8 >= @as(@Vector(16, u8), @splat(0x80)));
                if (non_ascii == 0) {
                    const v16: @Vector(16, u16) = v8;
                    d[o..][0..16].* = v16;
                    i += 16;
                    o += 16;
                    continue;
                }
                const k: usize = @ctz(non_ascii);
                for (0..k) |lane| {
                    d[o + lane] = s[i + lane];
                }
                i += k;
                o += k;
                break;
            }
            if (i >= src_len or o >= dst_cap) break;
        }

        const prev_i = i;
        const prev_opts = local_opts;
        const step = decodeOne(s, src_len, &i, &local_opts, &trunc);
        if (step.status != .ok) {
            out_src_consumed.* = i;
            out_dst_written.* = o;
            if (out_truncated) |t| t.* = @intFromBool(trunc);
            return @intFromEnum(step.status);
        }
        if (!step.progressed) break;
        // Do not split a 4-byte surrogate pair across dst_cap boundaries:
        // options is passed by value, so leaving OPT_SECOND_SURROGATE_PAIR set on exit
        // would corrupt the remaining 3 bytes on caller resume.
        if ((prev_opts & OPT_SECOND_SURROGATE_PAIR) == 0 and
            (local_opts & OPT_SECOND_SURROGATE_PAIR) != 0 and
            dst_cap - o < 2)
        {
            i = prev_i;
            local_opts = prev_opts;
            if (o == 0) {
                out_src_consumed.* = 0;
                out_dst_written.* = 0;
                if (out_truncated) |t| t.* = @intFromBool(trunc);
                return @intFromEnum(Status.err_dst_too_small);
            }
            break;
        }
        d[o] = step.ch;
        o += 1;
    }

    out_src_consumed.* = i;
    out_dst_written.* = o;
    if (out_truncated) |t| t.* = @intFromBool(trunc);
    return @intFromEnum(Status.ok);
}

pub fn zig_utf8_calculate_length(
    src: ?[*]const u8,
    src_len: usize,
    options: u32,
    out_cch: *usize,
) callconv(.c) c_int {
    return zig_utf8_byte_index_to_char_index(src, src_len, options, out_cch);
}

pub fn zig_utf8_char_index_to_byte_index(
    src: ?[*]const u8,
    src_len: usize,
    char_index: usize,
    options: u32,
    out_byte_index: *usize,
) callconv(.c) c_int {
    if (char_index == 0 or src_len == 0) {
        out_byte_index.* = if (char_index > 0) src_len else 0;
        return @intFromEnum(Status.ok);
    }
    const s = src orelse {
        out_byte_index.* = src_len;
        return @intFromEnum(Status.ok);
    };

    var local_opts = options;
    var i: usize = 0;
    var rem_chars = char_index;
    var trunc = false;

    while (i < src_len and rem_chars > 0) {
        if ((local_opts & OPT_SECOND_SURROGATE_PAIR) == 0) {
            while (i + 16 <= src_len and rem_chars >= 16) {
                const v8: @Vector(16, u8) = s[i..][0..16].*;
                const non_ascii: u16 = @bitCast(v8 >= @as(@Vector(16, u8), @splat(0x80)));
                if (non_ascii == 0) {
                    i += 16;
                    rem_chars -= 16;
                    continue;
                }
                const k: usize = @ctz(non_ascii);
                i += k;
                rem_chars -= k;
                break;
            }
            if (i >= src_len or rem_chars == 0) break;
        }
        const step = decodeOne(s, src_len, &i, &local_opts, &trunc);
        if (step.status != .ok) {
            out_byte_index.* = i;
            return @intFromEnum(step.status);
        }
        if (!step.progressed) break;
        rem_chars -= 1;
    }

    out_byte_index.* = if (rem_chars > 0 and !trunc) src_len else i;
    return @intFromEnum(Status.ok);
}

pub fn zig_utf8_byte_index_to_char_index(
    src: ?[*]const u8,
    byte_index: usize,
    options: u32,
    out_char_index: *usize,
) callconv(.c) c_int {
    if (byte_index == 0) {
        out_char_index.* = 0;
        return @intFromEnum(Status.ok);
    }
    const s = src orelse {
        out_char_index.* = 0;
        return @intFromEnum(Status.ok);
    };

    var local_opts = options;
    var i: usize = 0;
    var chars: usize = 0;
    var trunc = false;

    while (i < byte_index) {
        if ((local_opts & OPT_SECOND_SURROGATE_PAIR) == 0) {
            while (i + 16 <= byte_index) {
                const v8: @Vector(16, u8) = s[i..][0..16].*;
                const non_ascii: u16 = @bitCast(v8 >= @as(@Vector(16, u8), @splat(0x80)));
                if (non_ascii == 0) {
                    i += 16;
                    chars += 16;
                    continue;
                }
                const k: usize = @ctz(non_ascii);
                i += k;
                chars += k;
                break;
            }
            if (i >= byte_index) break;
        }
        const step = decodeOne(s, byte_index, &i, &local_opts, &trunc);
        if (step.status != .ok) {
            out_char_index.* = chars;
            return @intFromEnum(step.status);
        }
        if (!step.progressed) break;
        chars += 1;
    }

    out_char_index.* = chars;
    return @intFromEnum(Status.ok);
}

fn encodeImpl(
    comptime count_only: bool,
    dst: ?[*]u8,
    dst_cap: usize,
    src: ?[*]const u16,
    src_len: usize,
    encoding_kind: u8,
    out_written: *usize,
) Status {
    if (src_len == 0) {
        out_written.* = 0;
        return .ok;
    }
    const s = src orelse {
        out_written.* = 0;
        return .ok;
    };
    const d: [*]u8 = if (count_only) undefined else (dst orelse {
        out_written.* = 0;
        return .err_dst_too_small;
    });

    const is_true_utf8 = (encoding_kind == KIND_TRUE_UTF8);
    var i: usize = 0;
    var o: usize = 0;

    while (i < src_len) {
        // SIMD 16-unit ASCII fast path: @Vector(16, u16) -> @Vector(16, u8).
        while (i + 16 <= src_len) {
            const v16: @Vector(16, u16) = s[i..][0..16].*;
            const non_ascii: u16 = @bitCast(v16 >= @as(@Vector(16, u16), @splat(0x80)));
            if (non_ascii == 0) {
                if (!count_only) {
                    if (dst_cap - o < 16) {
                        out_written.* = o;
                        return .err_dst_too_small;
                    }
                    const v8: @Vector(16, u8) = @truncate(v16);
                    d[o..][0..16].* = v8;
                }
                i += 16;
                o += 16;
                continue;
            }
            const k: usize = @ctz(non_ascii);
            if (k > 0) {
                if (!count_only) {
                    if (dst_cap - o < k) {
                        out_written.* = o;
                        return .err_dst_too_small;
                    }
                    for (0..k) |lane| {
                        d[o + lane] = @intCast(s[i + lane]);
                    }
                }
                i += k;
                o += k;
            }
            break;
        }
        if (i >= src_len) break;

        const ch = s[i];
        i += 1;

        if (ch < 0x0080) {
            if (!count_only) {
                if (dst_cap - o < 1) {
                    out_written.* = o;
                    return .err_dst_too_small;
                }
                d[o] = @intCast(ch);
            }
            o += 1;
        } else if (ch < 0x0800) {
            if (!count_only) {
                if (dst_cap - o < 2) {
                    out_written.* = o;
                    return .err_dst_too_small;
                }
                d[o] = @intCast((ch >> 6) | 0xC0);
                d[o + 1] = @intCast((ch & 0x3F) | 0x80);
            }
            o += 2;
        } else if (!is_true_utf8 or ch < 0xD800 or ch >= 0xE000) {
            if (!count_only) {
                if (dst_cap - o < 3) {
                    out_written.* = o;
                    return .err_dst_too_small;
                }
                d[o] = @intCast((ch >> 12) | 0xE0);
                d[o + 1] = @intCast(((ch >> 6) & 0x3F) | 0x80);
                d[o + 2] = @intCast((ch & 0x3F) | 0x80);
            }
            o += 3;
        } else {
            // TrueUtf8 surrogate range 0xD800..0xDFFF.
            if (ch <= 0xDBFF and i < src_len) {
                const lo = s[i];
                if (lo >= 0xDC00 and lo <= 0xDFFF) {
                    i += 1;
                    const cp: u32 = 0x10000 + ((@as(u32, ch - 0xD800) << 10) | @as(u32, lo - 0xDC00));
                    if (!count_only) {
                        if (dst_cap - o < 4) {
                            out_written.* = o;
                            return .err_dst_too_small;
                        }
                        d[o] = @intCast((cp >> 18) | 0xF0);
                        d[o + 1] = @intCast(((cp >> 12) & 0x3F) | 0x80);
                        d[o + 2] = @intCast(((cp >> 6) & 0x3F) | 0x80);
                        d[o + 3] = @intCast((cp & 0x3F) | 0x80);
                    }
                    o += 4;
                    continue;
                }
            }
            // Lone surrogate -> UTF-8 encoding of U+FFFD (EF BF BD).
            if (!count_only) {
                if (dst_cap - o < 3) {
                    out_written.* = o;
                    return .err_dst_too_small;
                }
                d[o] = 0xEF;
                d[o + 1] = 0xBF;
                d[o + 2] = 0xBD;
            }
            o += 3;
        }
    }

    out_written.* = o;
    return .ok;
}

pub fn zig_utf8_encode_measure(
    src: ?[*]const u16,
    src_len: usize,
    encoding_kind: u8,
) callconv(.c) usize {
    var written: usize = 0;
    _ = encodeImpl(true, null, 0, src, src_len, encoding_kind, &written);
    return written;
}

pub fn zig_utf8_encode(
    dst: ?[*]u8,
    dst_cap: usize,
    src: ?[*]const u16,
    src_len: usize,
    encoding_kind: u8,
    out_written: *usize,
) callconv(.c) c_int {
    return @intFromEnum(encodeImpl(false, dst, dst_cap, src, src_len, encoding_kind, out_written));
}

pub fn zig_utf8_chars_are_equal(
    utf16: ?[*]const u16,
    utf16_len: usize,
    utf8: ?[*]const u8,
    cb: usize,
    options: u32,
    out_equal: *u8,
) callconv(.c) c_int {
    if (cb == 0) {
        out_equal.* = if (utf16_len == 0) 1 else 0;
        return @intFromEnum(Status.ok);
    }
    const u16p = utf16 orelse {
        out_equal.* = 0;
        return @intFromEnum(Status.ok);
    };
    const u8p = utf8 orelse {
        out_equal.* = 0;
        return @intFromEnum(Status.ok);
    };

    var local_opts = options;
    var i: usize = 0;
    var j: usize = 0;
    var trunc = false;

    while (i < cb) {
        if ((local_opts & OPT_SECOND_SURROGATE_PAIR) == 0) {
            while (i + 16 <= cb and j + 16 <= utf16_len) {
                const v8: @Vector(16, u8) = u8p[i..][0..16].*;
                const non_ascii: u16 = @bitCast(v8 >= @as(@Vector(16, u8), @splat(0x80)));
                const v16: @Vector(16, u16) = u16p[j..][0..16].*;
                const widened: @Vector(16, u16) = v8;
                if (non_ascii == 0) {
                    if (!@reduce(.And, widened == v16)) {
                        out_equal.* = 0;
                        return @intFromEnum(Status.ok);
                    }
                    i += 16;
                    j += 16;
                    continue;
                }
                const k: u4 = @intCast(@ctz(non_ascii));
                if (k > 0) {
                    const diff_mask: u16 = @bitCast(widened != v16);
                    const low_mask: u16 = (@as(u16, 1) << k) - 1;
                    if ((diff_mask & low_mask) != 0) {
                        out_equal.* = 0;
                        return @intFromEnum(Status.ok);
                    }
                    i += k;
                    j += k;
                }
                break;
            }
            if (i >= cb) break;
        }
        const step = decodeOne(u8p, cb, &i, &local_opts, &trunc);
        if (step.status != .ok) {
            out_equal.* = 0;
            return @intFromEnum(step.status);
        }
        if (!step.progressed) {
            out_equal.* = 0;
            return @intFromEnum(Status.ok);
        }
        if (j >= utf16_len or u16p[j] != step.ch) {
            out_equal.* = 0;
            return @intFromEnum(Status.ok);
        }
        j += 1;
    }

    out_equal.* = if (j == utf16_len) 1 else 0;
    return @intFromEnum(Status.ok);
}

// ---------------------------------------------------------------------------
// Self-contained unit tests (`zig test lib/ZigCodec/utf8_codec.zig`)
// ---------------------------------------------------------------------------

test "CodexTests.cpp exact 29 chunked truncation & OS 1713952 recovery vectors" {
    const Case = struct {
        bytes: []const u8,
        want: []const u16,
        trunc: bool,
    };
    const cases = [_]Case{
        .{ .bytes = &.{ 0xc3, 0x81 }, .want = &.{0x00c1}, .trunc = false },
        .{ .bytes = &.{0xc3}, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xc3, 0x79 }, .want = &.{ 0xfffd, 0x0079 }, .trunc = false },
        .{ .bytes = &.{ 0xe3, 0x81, 0x82 }, .want = &.{0x3042}, .trunc = false },
        .{ .bytes = &.{0xe3}, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xe3, 0x81 }, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xe3, 0x79, 0x82 }, .want = &.{ 0xfffd, 0x0079, 0xfffd }, .trunc = false },
        .{ .bytes = &.{ 0xe3, 0x79 }, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xe3, 0x81, 0x79 }, .want = &.{ 0xfffd, 0xfffd, 0x0079 }, .trunc = false },
        .{ .bytes = &.{ 0xf2, 0x81, 0x82, 0x83 }, .want = &.{ 0xd9c4, 0xdc83 }, .trunc = false },
        .{ .bytes = &.{0xf2}, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xf2, 0x81 }, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xf2, 0x81, 0x82 }, .want = &.{}, .trunc = true },
        .{ .bytes = &.{ 0xf2, 0x79, 0x82, 0x83 }, .want = &.{ 0xfffd, 0x0079, 0xfffd, 0xfffd }, .trunc = false },
        .{ .bytes = &.{ 0xf2, 0x81, 0x79, 0x83 }, .want = &.{ 0xfffd, 0xfffd, 0x0079, 0xfffd }, .trunc = false },
        .{ .bytes = &.{ 0xf2, 0x81, 0x82, 0x79 }, .want = &.{ 0xfffd, 0xfffd, 0xfffd, 0x0079 }, .trunc = false },
    };
    for (cases) |c| {
        var dst: [16]u16 = @splat(0);
        var consumed: usize = 0;
        var written: usize = 0;
        var trunc: u8 = 0;
        const st = zig_utf8_decode_units(&dst, dst.len, c.bytes.ptr, c.bytes.len, OPT_CHUNKED_ENCODING, &consumed, &written, &trunc);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(c.trunc, trunc != 0);
        try std.testing.expectEqualSlices(u16, c.want, dst[0..written]);
        if (c.trunc) {
            try std.testing.expectEqual(@as(usize, 0), consumed);
        } else {
            try std.testing.expectEqual(c.bytes.len, consumed);
        }
    }
}

test "invalidutf8.js, CESU-8 surrogates, IsValidWideChar, and doThrowOnInvalidWCHARs" {
    // "\xc0 " -> U+FFFD, ' '
    {
        const s = [_]u8{ 0xc0, ' ' };
        var dst: [4]u16 = undefined;
        var c: usize = 0;
        var w: usize = 0;
        _ = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_DEFAULT, &c, &w, null);
        try std.testing.expectEqualSlices(u16, &.{ 0xfffd, ' ' }, dst[0..w]);
    }
    // CESU-8 surrogate bytes: rejected by default (6x U+FFFD), accepted with ALLOW_THREE_BYTE_SURROGATES
    {
        const s = [_]u8{ 0xed, 0xa0, 0x81, 0xed, 0xb0, 0x80 };
        var dst: [8]u16 = undefined;
        var c: usize = 0;
        var w: usize = 0;
        _ = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_DEFAULT, &c, &w, null);
        try std.testing.expectEqualSlices(u16, &.{ 0xfffd, 0xfffd, 0xfffd, 0xfffd, 0xfffd, 0xfffd }, dst[0..w]);

        _ = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_ALLOW_THREE_BYTE_SURROGATES, &c, &w, null);
        try std.testing.expectEqualSlices(u16, &.{ 0xd801, 0xdc00 }, dst[0..w]);
    }
    // Non-character U+FFFF (EF BF BF): U+FFFD by default, U+FFFF with ALLOW_INVALID_WCHARS, error with THROW
    {
        const s = [_]u8{ 0xef, 0xbf, 0xbf };
        var dst: [4]u16 = undefined;
        var c: usize = 0;
        var w: usize = 0;
        _ = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_DEFAULT, &c, &w, null);
        try std.testing.expectEqualSlices(u16, &.{0xfffd}, dst[0..w]);

        _ = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_ALLOW_INVALID_WCHARS, &c, &w, null);
        try std.testing.expectEqualSlices(u16, &.{0xffff}, dst[0..w]);

        const st_throw = zig_utf8_decode_units(&dst, dst.len, &s, s.len, OPT_THROW_ON_INVALID_WCHARS, &c, &w, null);
        try std.testing.expectEqual(@intFromEnum(Status.err_invalid), st_throw);
    }
    // IsValidWideChar exact boundaries (0xFDCF, 0xFDD0..0xFDEF, 0xFFF0..0xFFF8, 0xFFF9..0xFFFD, 0xFFFE, 0xFFFF)
    try std.testing.expect(isValidWideChar(0xFDCF));
    try std.testing.expect(!isValidWideChar(0xFDD0));
    try std.testing.expect(!isValidWideChar(0xFDEF));
    try std.testing.expect(isValidWideChar(0xFDF0));
    try std.testing.expect(isValidWideChar(0xFFEF));
    try std.testing.expect(!isValidWideChar(0xFFF0));
    try std.testing.expect(!isValidWideChar(0xFFF8));
    try std.testing.expect(isValidWideChar(0xFFF9));
    try std.testing.expect(isValidWideChar(0xFFFD));
    try std.testing.expect(!isValidWideChar(0xFFFE));
    try std.testing.expect(!isValidWideChar(0xFFFF));
}

test "TrueUtf8 vs Cesu8 encode, SIMD boundaries, index conversions, and CharsAreEqual" {
    // Surrogate pair + lone high surrogate + lone low surrogate + U+FFFF
    const src16 = [_]u16{ 'A', 0xD83D, 0xDE00, 0xD800, 'B', 0xDC00, 0xFFFF };
    var out_true: [32]u8 = undefined;
    var w_true: usize = 0;
    try std.testing.expectEqual(@as(usize, 1 + 4 + 3 + 1 + 3 + 3), zig_utf8_encode_measure(&src16, src16.len, KIND_TRUE_UTF8));
    try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_encode(&out_true, out_true.len, &src16, src16.len, KIND_TRUE_UTF8, &w_true));
    try std.testing.expectEqualSlices(u8, &.{
        'A',
        0xF0, 0x9F, 0x98, 0x80,
        0xEF, 0xBF, 0xBD,
        'B',
        0xEF, 0xBF, 0xBD,
        0xEF, 0xBF, 0xBF,
    }, out_true[0..w_true]);

    var out_cesu: [32]u8 = undefined;
    var w_cesu: usize = 0;
    try std.testing.expectEqual(@as(usize, 1 + 3 + 3 + 3 + 1 + 3 + 3), zig_utf8_encode_measure(&src16, src16.len, KIND_CESU8));
    try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_encode(&out_cesu, out_cesu.len, &src16, src16.len, KIND_CESU8, &w_cesu));
    try std.testing.expectEqual(@as(usize, 17), w_cesu);

    // Destination too small returns err_dst_too_small
    var tiny: [4]u8 = undefined;
    var wt: usize = 0;
    try std.testing.expectEqual(@intFromEnum(Status.err_dst_too_small), zig_utf8_encode(&tiny, tiny.len, &src16, src16.len, KIND_TRUE_UTF8, &wt));

    // SIMD boundary sweep 0..64 with non-ASCII at every offset
    for (0..65) |len| {
        var buf16: [65]u16 = undefined;
        for (0..len) |k| buf16[k] = @intCast('a' + (k % 26));
        if (len > 0) buf16[len - 1] = 0x00E9; // U+00E9 at end

        const want_bytes = zig_utf8_encode_measure(&buf16, len, KIND_TRUE_UTF8);
        var enc: [200]u8 = undefined;
        var ew: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_encode(&enc, enc.len, &buf16, len, KIND_TRUE_UTF8, &ew));
        try std.testing.expectEqual(want_bytes, ew);

        var dec: [65]u16 = undefined;
        var dc: usize = 0;
        var dw: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_decode_units(&dec, dec.len, &enc, ew, OPT_DEFAULT, &dc, &dw, null));
        try std.testing.expectEqual(ew, dc);
        try std.testing.expectEqual(len, dw);
        try std.testing.expectEqualSlices(u16, buf16[0..len], dec[0..dw]);

        var eq: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_chars_are_equal(&buf16, len, &enc, ew, OPT_DEFAULT, &eq));
        try std.testing.expectEqual(@as(u8, 1), eq);

        var cch_calc: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_calculate_length(&enc, ew, OPT_DEFAULT, &cch_calc));
        try std.testing.expectEqual(len, cch_calc);

        var bidx: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_char_index_to_byte_index(&enc, ew, len, OPT_DEFAULT, &bidx));
        try std.testing.expectEqual(ew, bidx);
    }

    // Surrogate-pair mid-index check (byte index 1 at char_index 1, byte index 4 at char_index 2)
    {
        const emoji = [_]u8{ 0xF0, 0x9F, 0x98, 0x80 };
        var b1: usize = 0;
        var b2: usize = 0;
        _ = zig_utf8_char_index_to_byte_index(&emoji, emoji.len, 1, OPT_DEFAULT, &b1);
        _ = zig_utf8_char_index_to_byte_index(&emoji, emoji.len, 2, OPT_DEFAULT, &b2);
        try std.testing.expectEqual(@as(usize, 1), b1);
        try std.testing.expectEqual(@as(usize, 4), b2);
    }
}

test "decode_tail writes out_truncated 0/1 and chars_are_equal stops on chunked truncation" {
    // Non-truncated tail MUST explicitly write 0 into *out_truncated.
    {
        const tail = [_]u8{ 0x81, 0x82 };
        var opts: u32 = OPT_CHUNKED_ENCODING;
        var adv: isize = 0;
        var ch: u16 = 0;
        var trunc: u8 = 0xAA;
        const st = zig_utf8_decode_tail(&tail, tail.len, 0xE3, &opts, &adv, &ch, &trunc);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(isize, 2), adv);
        try std.testing.expectEqual(@as(u16, 0x3042), ch);
        try std.testing.expectEqual(@as(u8, 0), trunc);
    }
    // Truncated tail MUST write 1 into *out_truncated and rewind by -1.
    {
        const tail = [_]u8{0x81};
        var opts: u32 = OPT_CHUNKED_ENCODING;
        var adv: isize = 0;
        var ch: u16 = 0;
        var trunc: u8 = 0;
        const st = zig_utf8_decode_tail(&tail, tail.len, 0xE3, &opts, &adv, &ch, &trunc);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(isize, -1), adv);
        try std.testing.expectEqual(@as(u8, 1), trunc);
    }
    // chars_are_equal with OPT_CHUNKED_ENCODING on truncated tail matching U+FFFD must terminate with out_equal == 0.
    {
        const utf16 = [_]u16{ 'a', 0xFFFD, 0xFFFD };
        const utf8_trunc = [_]u8{ 'a', 0xE3, 0x81 };
        var eq: u8 = 0xAA;
        const st = zig_utf8_chars_are_equal(&utf16, utf16.len, &utf8_trunc, utf8_trunc.len, OPT_CHUNKED_ENCODING, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(u8, 0), eq);
    }
}

test "Wave R2 regressions: null-ptr decode_tail, bounded chars_are_equal, surrogate-split decode_units, chunked char_index, @ctz SIMD sweep" {
    // 1. decode_tail with ptr == null and remaining > 0 must never dereference null.
    for ([_]u8{ 0x80, 0xC2, 0xE3, 0xF0 }) |lead| {
        var opts: u32 = if (lead == 0x80) OPT_SECOND_SURROGATE_PAIR else OPT_DEFAULT;
        var adv: isize = 99;
        var ch: u16 = 0;
        var trunc: u8 = 0xAA;
        const st = zig_utf8_decode_tail(null, 5, lead, &opts, &adv, &ch, &trunc);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(isize, 0), adv);
        try std.testing.expectEqual(REPLACEMENT_CHAR, ch);
        try std.testing.expectEqual(@as(u8, 0), trunc);
    }
    {
        // With OPT_CHUNKED_ENCODING and ptr == null, 2/3/4-byte leads rewind cleanly (-1, truncated = 1).
        var opts: u32 = OPT_CHUNKED_ENCODING;
        var adv: isize = 0;
        var ch: u16 = 0;
        var trunc: u8 = 0;
        const st = zig_utf8_decode_tail(null, 5, 0xF0, &opts, &adv, &ch, &trunc);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(isize, -1), adv);
        try std.testing.expectEqual(@as(u8, 1), trunc);
    }

    // 2. zig_utf8_chars_are_equal respects utf16_len (no 32B OOB read on short utf16 buffers).
    {
        const short16 = [_]u16{'x'};
        const long8 = "0123456789abcdef0123456789abcdef";
        var eq: u8 = 0xAA;
        const st = zig_utf8_chars_are_equal(&short16, short16.len, long8.ptr, long8.len, OPT_DEFAULT, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(u8, 0), eq);

        // Matching prefix of shorter utf16 must return not-equal.
        const prefix16 = [_]u16{ '0', '1', '2', '3', '4', '5' };
        const st2 = zig_utf8_chars_are_equal(&prefix16, prefix16.len, long8.ptr, long8.len, OPT_DEFAULT, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st2);
        try std.testing.expectEqual(@as(u8, 0), eq);

        // Longer utf16 than decoded utf8 must return not-equal.
        const st3 = zig_utf8_chars_are_equal(&prefix16, prefix16.len, long8.ptr, 4, OPT_DEFAULT, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st3);
        try std.testing.expectEqual(@as(u8, 0), eq);

        // Empty utf8 vs non-empty utf16 -> not equal; empty vs empty -> equal.
        const st4 = zig_utf8_chars_are_equal(&short16, short16.len, long8.ptr, 0, OPT_DEFAULT, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st4);
        try std.testing.expectEqual(@as(u8, 0), eq);

        const st5 = zig_utf8_chars_are_equal(&short16, 0, long8.ptr, 0, OPT_DEFAULT, &eq);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st5);
        try std.testing.expectEqual(@as(u8, 1), eq);
    }

    // 3. zig_utf8_decode_units never splits a 4-byte surrogate pair across dst_cap.
    {
        const emoji = [_]u8{ 0xF0, 0x9F, 0x98, 0x80 };
        var dst1: [1]u16 = @splat(0xBEEF);
        var consumed: usize = 99;
        var written: usize = 99;
        const st1 = zig_utf8_decode_units(&dst1, 1, &emoji, emoji.len, OPT_DEFAULT, &consumed, &written, null);
        try std.testing.expectEqual(@intFromEnum(Status.err_dst_too_small), st1);
        try std.testing.expectEqual(@as(usize, 0), consumed);
        try std.testing.expectEqual(@as(usize, 0), written);

        // With 1 ASCII char before the 4-byte emoji and dst_cap == 2, stop cleanly before the emoji.
        const a_emoji = [_]u8{ 'A', 0xF0, 0x9F, 0x98, 0x80 };
        var dst2: [2]u16 = @splat(0xBEEF);
        const st2 = zig_utf8_decode_units(&dst2, 2, &a_emoji, a_emoji.len, OPT_DEFAULT, &consumed, &written, null);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st2);
        try std.testing.expectEqual(@as(usize, 1), consumed);
        try std.testing.expectEqual(@as(usize, 1), written);
        try std.testing.expectEqual(@as(u16, 'A'), dst2[0]);

        // Caller resumes at a_emoji[consumed..] with dst_cap == 2 and decodes the full surrogate pair.
        const st3 = zig_utf8_decode_units(&dst2, 2, a_emoji[consumed..].ptr, a_emoji.len - consumed, OPT_DEFAULT, &consumed, &written, null);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st3);
        try std.testing.expectEqual(@as(usize, 4), consumed);
        try std.testing.expectEqual(@as(usize, 2), written);
        try std.testing.expectEqualSlices(u16, &.{ 0xD83D, 0xDE00 }, dst2[0..2]);
    }

    // 4. zig_utf8_char_index_to_byte_index with OPT_CHUNKED_ENCODING stops before truncated tail.
    {
        const trunc_tail = [_]u8{ 'a', 0xE3, 0x81 };
        var byte_idx: usize = 99;
        const st = zig_utf8_char_index_to_byte_index(&trunc_tail, trunc_tail.len, 2, OPT_CHUNKED_ENCODING, &byte_idx);
        try std.testing.expectEqual(@intFromEnum(Status.ok), st);
        try std.testing.expectEqual(@as(usize, 1), byte_idx);
    }

    // 5. SIMD @ctz lane sweep: non-ASCII at every lane offset 0..15 inside a 32-unit buffer.
    for (0..16) |pos| {
        var u16_buf: [32]u16 = undefined;
        for (0..32) |idx| u16_buf[idx] = @intCast('a' + (idx % 26));
        u16_buf[pos] = 0x00E9;
        u16_buf[pos + 16] = 0x3042;

        const want_len = zig_utf8_encode_measure(&u16_buf, u16_buf.len, KIND_TRUE_UTF8);
        try std.testing.expectEqual(@as(usize, 30 + 2 + 3), want_len);

        var enc: [64]u8 = undefined;
        var ew: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_encode(&enc, enc.len, &u16_buf, u16_buf.len, KIND_TRUE_UTF8, &ew));
        try std.testing.expectEqual(want_len, ew);

        var dec: [32]u16 = undefined;
        var dc: usize = 0;
        var dw: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_decode_units(&dec, dec.len, &enc, ew, OPT_DEFAULT, &dc, &dw, null));
        try std.testing.expectEqual(ew, dc);
        try std.testing.expectEqual(@as(usize, 32), dw);
        try std.testing.expectEqualSlices(u16, &u16_buf, &dec);

        var eq: u8 = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_chars_are_equal(&u16_buf, u16_buf.len, &enc, ew, OPT_DEFAULT, &eq));
        try std.testing.expectEqual(@as(u8, 1), eq);

        // Single-char mismatch before non-ASCII lane must be caught by @ctz prefix mask!
        if (pos > 0) {
            var bad16 = u16_buf;
            bad16[pos - 1] = 'Z';
            try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_chars_are_equal(&bad16, bad16.len, &enc, ew, OPT_DEFAULT, &eq));
            try std.testing.expectEqual(@as(u8, 0), eq);
        }

        var cch_out: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_byte_index_to_char_index(&enc, ew, OPT_DEFAULT, &cch_out));
        try std.testing.expectEqual(@as(usize, 32), cch_out);

        var bi_out: usize = 0;
        try std.testing.expectEqual(@intFromEnum(Status.ok), zig_utf8_char_index_to_byte_index(&enc, ew, pos + 1, OPT_DEFAULT, &bi_out));
        try std.testing.expectEqual(pos + 2, bi_out);
    }
}
