//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft Corporation and contributors. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

#ifndef WASM_LANE_OPCODE
#define WASM_LANE_OPCODE(opname, opcode, sig, imp, wat) WASM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_EXTRACTLANE_OPCODE
#define WASM_EXTRACTLANE_OPCODE(opname, opcode, sig, asmjsop, imp, wat) WASM_LANE_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_REPLACELANE_OPCODE
#define WASM_REPLACELANE_OPCODE(opname, opcode, sig, asmjsop, imp, wat) WASM_LANE_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMREAD_OPCODE
#define WASM_SIMD_MEMREAD_OPCODE(opname, opcode, sig, asmjsop, viewtype, dataWidth, imp, wat) WASM_MEM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMSTORE_OPCODE
#define WASM_SIMD_MEMSTORE_OPCODE(opname, opcode, sig, asmjsop, viewtype, dataWidth, imp, wat) WASM_MEM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMEXTEND_OPCODE
#define WASM_SIMD_MEMEXTEND_OPCODE(opname, opcode, sig, viewtype, extendOp, imp, wat) WASM_MEM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMSPLAT_OPCODE
#define WASM_SIMD_MEMSPLAT_OPCODE(opname, opcode, sig, viewtype, splatOp, imp, wat) WASM_MEM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMZERO_OPCODE
#define WASM_SIMD_MEMZERO_OPCODE(opname, opcode, sig, viewtype, replaceOp, imp, wat) WASM_MEM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMLANE_OPCODE
#define WASM_SIMD_MEMLANE_OPCODE(opname, opcode, sig, imp, wat) WASM_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMLOADLANE_OPCODE
#define WASM_SIMD_MEMLOADLANE_OPCODE(opname, opcode, sig, viewtype, replaceOp, imp, wat) WASM_SIMD_MEMLANE_OPCODE(opname, opcode, sig, imp, wat)
#endif

#ifndef WASM_SIMD_MEMSTORELANE_OPCODE
#define WASM_SIMD_MEMSTORELANE_OPCODE(opname, opcode, sig, viewtype, extractOp, imp, wat) WASM_SIMD_MEMLANE_OPCODE(opname, opcode, sig, imp, wat)
#endif

#define WASM_PREFIX_SIMD 0xfd
WASM_PREFIX(Simd, WASM_PREFIX_SIMD, Wasm::Simd::IsEnabled(), "WebAssembly Simd support is not enabled")

// SIMD Signatures
WASM_SIGNATURE(F_V128, 2, WasmTypes::F32, WasmTypes::V128)
WASM_SIGNATURE(I_V128, 2, WasmTypes::I32, WasmTypes::V128)
WASM_SIGNATURE(V128_I, 2, WasmTypes::V128, WasmTypes::I32)
WASM_SIGNATURE(V128_F, 2, WasmTypes::V128, WasmTypes::F32)
WASM_SIGNATURE(V128_L, 2, WasmTypes::V128, WasmTypes::I64)
WASM_SIGNATURE(V128_D, 2, WasmTypes::V128, WasmTypes::F64)
WASM_SIGNATURE(V128X3, 3, WasmTypes::V128, WasmTypes::V128, WasmTypes::V128)
WASM_SIGNATURE(V128_V128_I, 3, WasmTypes::V128, WasmTypes::V128, WasmTypes::I32)
WASM_SIGNATURE(V128_V128, 2, WasmTypes::V128, WasmTypes::V128)
WASM_SIGNATURE(L_V128, 2, WasmTypes::I64, WasmTypes::V128)
WASM_SIGNATURE(D_V128, 2, WasmTypes::F64, WasmTypes::V128)
WASM_SIGNATURE(V128_I_V128, 3, WasmTypes::V128, WasmTypes::I32, WasmTypes::V128)

#define __prefix (WASM_PREFIX_SIMD << 8)

// Memory load/store, const, shuffle, swizzle (0x00..0x0e)
WASM_SIMD_MEMREAD_OPCODE(V128Load, __prefix | 0x00, V128_I, Simd128_LdArr_F4, Js::ArrayBufferView::TYPE_FLOAT32, 16, true, "v128.load")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load8x8S, __prefix | 0x01, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_I16_I8, true, "v128.load8x8_s")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load8x8U, __prefix | 0x02, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_U16_I8, true, "v128.load8x8_u")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load16x4S, __prefix | 0x03, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_I8_I4, true, "v128.load16x4_s")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load16x4U, __prefix | 0x04, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_U8_I4, true, "v128.load16x4_u")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load32x2S, __prefix | 0x05, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_I4_I2, true, "v128.load32x2_s")
WASM_SIMD_MEMEXTEND_OPCODE(V128Load32x2U, __prefix | 0x06, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtendLow_U4_I2, true, "v128.load32x2_u")
WASM_SIMD_MEMSPLAT_OPCODE(V128Load8Splat, __prefix | 0x07, V128_I, Js::ArrayBufferView::TYPE_UINT8, Simd128_Splat_I16, true, "v128.load8_splat")
WASM_SIMD_MEMSPLAT_OPCODE(V128Load16Splat, __prefix | 0x08, V128_I, Js::ArrayBufferView::TYPE_UINT16, Simd128_Splat_I8, true, "v128.load16_splat")
WASM_SIMD_MEMSPLAT_OPCODE(V128Load32Splat, __prefix | 0x09, V128_I, Js::ArrayBufferView::TYPE_INT32, Simd128_Splat_I4, true, "v128.load32_splat")
WASM_SIMD_MEMSPLAT_OPCODE(V128Load64Splat, __prefix | 0x0a, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_Splat_I2, true, "v128.load64_splat")
WASM_SIMD_MEMSTORE_OPCODE(V128Store, __prefix | 0x0b, V128_I, Simd128_StArr_F4, Js::ArrayBufferView::TYPE_FLOAT32, 16, true, "v128.store")
WASM_MISC_OPCODE(V128Const, __prefix | 0x0c, Limit, true, "v128.const")
WASM_MISC_OPCODE(V8X16Shuffle, __prefix | 0x0d, Limit, true, "i8x16.shuffle")
WASM_BINARY_OPCODE(I16Swizzle, __prefix | 0x0e, V128X3, Simd128_Swizzle_V8X16, true, "i8x16.swizzle")

// Splat, extract_lane, replace_lane (0x0f..0x22)
WASM_UNARY__OPCODE(I16Splat, __prefix | 0x0f, V128_I, Simd128_Splat_I16, true, "i8x16.splat")
WASM_UNARY__OPCODE(I8Splat, __prefix | 0x10, V128_I, Simd128_Splat_I8, true, "i16x8.splat")
WASM_UNARY__OPCODE(I4Splat, __prefix | 0x11, V128_I, Simd128_Splat_I4, true, "i32x4.splat")
WASM_UNARY__OPCODE(I2Splat, __prefix | 0x12, V128_L, Simd128_Splat_I2, true, "i64x2.splat")
WASM_UNARY__OPCODE(F4Splat, __prefix | 0x13, V128_F, Simd128_Splat_F4, true, "f32x4.splat")
WASM_UNARY__OPCODE(F2Splat, __prefix | 0x14, V128_D, Simd128_Splat_D2, true, "f64x2.splat")
WASM_EXTRACTLANE_OPCODE(I16ExtractLaneS, __prefix | 0x15, I_V128, Simd128_ExtractLane_I16, true, "i8x16.extract_lane_s")
WASM_EXTRACTLANE_OPCODE(I16ExtractLaneU, __prefix | 0x16, I_V128, Simd128_ExtractLane_U16, true, "i8x16.extract_lane_u")
WASM_REPLACELANE_OPCODE(I16ReplaceLane, __prefix | 0x17, V128_I, Simd128_ReplaceLane_I16, true, "i8x16.replace_lane")
WASM_EXTRACTLANE_OPCODE(I8ExtractLaneS, __prefix | 0x18, I_V128, Simd128_ExtractLane_I8, true, "i16x8.extract_lane_s")
WASM_EXTRACTLANE_OPCODE(I8ExtractLaneU, __prefix | 0x19, I_V128, Simd128_ExtractLane_U8, true, "i16x8.extract_lane_u")
WASM_REPLACELANE_OPCODE(I8ReplaceLane, __prefix | 0x1a, V128_I, Simd128_ReplaceLane_I8, true, "i16x8.replace_lane")
WASM_EXTRACTLANE_OPCODE(I4ExtractLane, __prefix | 0x1b, I_V128, Simd128_ExtractLane_I4, true, "i32x4.extract_lane")
WASM_REPLACELANE_OPCODE(I4ReplaceLane, __prefix | 0x1c, V128_I, Simd128_ReplaceLane_I4, true, "i32x4.replace_lane")
WASM_EXTRACTLANE_OPCODE(I2ExtractLane, __prefix | 0x1d, L_V128, Simd128_ExtractLane_I2, true, "i64x2.extract_lane")
WASM_REPLACELANE_OPCODE(I2ReplaceLane, __prefix | 0x1e, V128_L, Simd128_ReplaceLane_I2, true, "i64x2.replace_lane")
WASM_EXTRACTLANE_OPCODE(F4ExtractLane, __prefix | 0x1f, F_V128, Simd128_ExtractLane_F4, true, "f32x4.extract_lane")
WASM_REPLACELANE_OPCODE(F4ReplaceLane, __prefix | 0x20, V128_F, Simd128_ReplaceLane_F4, true, "f32x4.replace_lane")
WASM_EXTRACTLANE_OPCODE(F2ExtractLane, __prefix | 0x21, D_V128, Simd128_ExtractLane_D2, true, "f64x2.extract_lane")
WASM_REPLACELANE_OPCODE(F2ReplaceLane, __prefix | 0x22, V128_D, Simd128_ReplaceLane_D2, true, "f64x2.replace_lane")

// Comparisons (0x23..0x4c)
WASM_BINARY_OPCODE(I16Eq, __prefix | 0x23, V128X3, Simd128_Eq_I16, true, "i8x16.eq")
WASM_BINARY_OPCODE(I16Ne, __prefix | 0x24, V128X3, Simd128_Neq_I16, true, "i8x16.ne")
WASM_BINARY_OPCODE(I16LtS, __prefix | 0x25, V128X3, Simd128_Lt_I16, true, "i8x16.lt_s")
WASM_BINARY_OPCODE(I16LtU, __prefix | 0x26, V128X3, Simd128_Lt_U16, true, "i8x16.lt_u")
WASM_BINARY_OPCODE(I16GtS, __prefix | 0x27, V128X3, Simd128_Gt_I16, true, "i8x16.gt_s")
WASM_BINARY_OPCODE(I16GtU, __prefix | 0x28, V128X3, Simd128_Gt_U16, true, "i8x16.gt_u")
WASM_BINARY_OPCODE(I16LeS, __prefix | 0x29, V128X3, Simd128_LtEq_I16, true, "i8x16.le_s")
WASM_BINARY_OPCODE(I16LeU, __prefix | 0x2a, V128X3, Simd128_LtEq_U16, true, "i8x16.le_u")
WASM_BINARY_OPCODE(I16GeS, __prefix | 0x2b, V128X3, Simd128_GtEq_I16, true, "i8x16.ge_s")
WASM_BINARY_OPCODE(I16GeU, __prefix | 0x2c, V128X3, Simd128_GtEq_U16, true, "i8x16.ge_u")
WASM_BINARY_OPCODE(I8Eq, __prefix | 0x2d, V128X3, Simd128_Eq_I8, true, "i16x8.eq")
WASM_BINARY_OPCODE(I8Ne, __prefix | 0x2e, V128X3, Simd128_Neq_I8, true, "i16x8.ne")
WASM_BINARY_OPCODE(I8LtS, __prefix | 0x2f, V128X3, Simd128_Lt_I8, true, "i16x8.lt_s")
WASM_BINARY_OPCODE(I8LtU, __prefix | 0x30, V128X3, Simd128_Lt_U8, true, "i16x8.lt_u")
WASM_BINARY_OPCODE(I8GtS, __prefix | 0x31, V128X3, Simd128_Gt_I8, true, "i16x8.gt_s")
WASM_BINARY_OPCODE(I8GtU, __prefix | 0x32, V128X3, Simd128_Gt_U8, true, "i16x8.gt_u")
WASM_BINARY_OPCODE(I8LeS, __prefix | 0x33, V128X3, Simd128_LtEq_I8, true, "i16x8.le_s")
WASM_BINARY_OPCODE(I8LeU, __prefix | 0x34, V128X3, Simd128_LtEq_U8, true, "i16x8.le_u")
WASM_BINARY_OPCODE(I8GeS, __prefix | 0x35, V128X3, Simd128_GtEq_I8, true, "i16x8.ge_s")
WASM_BINARY_OPCODE(I8GeU, __prefix | 0x36, V128X3, Simd128_GtEq_U8, true, "i16x8.ge_u")
WASM_BINARY_OPCODE(I4Eq, __prefix | 0x37, V128X3, Simd128_Eq_I4, true, "i32x4.eq")
WASM_BINARY_OPCODE(I4Ne, __prefix | 0x38, V128X3, Simd128_Neq_I4, true, "i32x4.ne")
WASM_BINARY_OPCODE(I4LtS, __prefix | 0x39, V128X3, Simd128_Lt_I4, true, "i32x4.lt_s")
WASM_BINARY_OPCODE(I4LtU, __prefix | 0x3a, V128X3, Simd128_Lt_U4, true, "i32x4.lt_u")
WASM_BINARY_OPCODE(I4GtS, __prefix | 0x3b, V128X3, Simd128_Gt_I4, true, "i32x4.gt_s")
WASM_BINARY_OPCODE(I4GtU, __prefix | 0x3c, V128X3, Simd128_Gt_U4, true, "i32x4.gt_u")
WASM_BINARY_OPCODE(I4LeS, __prefix | 0x3d, V128X3, Simd128_LtEq_I4, true, "i32x4.le_s")
WASM_BINARY_OPCODE(I4LeU, __prefix | 0x3e, V128X3, Simd128_LtEq_U4, true, "i32x4.le_u")
WASM_BINARY_OPCODE(I4GeS, __prefix | 0x3f, V128X3, Simd128_GtEq_I4, true, "i32x4.ge_s")
WASM_BINARY_OPCODE(I4GeU, __prefix | 0x40, V128X3, Simd128_GtEq_U4, true, "i32x4.ge_u")
WASM_BINARY_OPCODE(F4Eq, __prefix | 0x41, V128X3, Simd128_Eq_F4, true, "f32x4.eq")
WASM_BINARY_OPCODE(F4Ne, __prefix | 0x42, V128X3, Simd128_Neq_F4, true, "f32x4.ne")
WASM_BINARY_OPCODE(F4Lt, __prefix | 0x43, V128X3, Simd128_Lt_F4, true, "f32x4.lt")
WASM_BINARY_OPCODE(F4Gt, __prefix | 0x44, V128X3, Simd128_Gt_F4, true, "f32x4.gt")
WASM_BINARY_OPCODE(F4Le, __prefix | 0x45, V128X3, Simd128_LtEq_F4, true, "f32x4.le")
WASM_BINARY_OPCODE(F4Ge, __prefix | 0x46, V128X3, Simd128_GtEq_F4, true, "f32x4.ge")
WASM_BINARY_OPCODE(F2Eq, __prefix | 0x47, V128X3, Simd128_Eq_D2, true, "f64x2.eq")
WASM_BINARY_OPCODE(F2Ne, __prefix | 0x48, V128X3, Simd128_Neq_D2, true, "f64x2.ne")
WASM_BINARY_OPCODE(F2Lt, __prefix | 0x49, V128X3, Simd128_Lt_D2, true, "f64x2.lt")
WASM_BINARY_OPCODE(F2Gt, __prefix | 0x4a, V128X3, Simd128_Gt_D2, true, "f64x2.gt")
WASM_BINARY_OPCODE(F2Le, __prefix | 0x4b, V128X3, Simd128_LtEq_D2, true, "f64x2.le")
WASM_BINARY_OPCODE(F2Ge, __prefix | 0x4c, V128X3, Simd128_GtEq_D2, true, "f64x2.ge")

// Bitwise, any_true, lane memory, load_zero, demote/promote (0x4d..0x5f)
WASM_UNARY__OPCODE(V128Not, __prefix | 0x4d, V128_V128, Simd128_Not_I4, true, "v128.not")
WASM_BINARY_OPCODE(V128And, __prefix | 0x4e, V128X3, Simd128_And_I4, true, "v128.and")
WASM_BINARY_OPCODE(V128AndNot, __prefix | 0x4f, V128X3, Simd128_AndNot_I4, true, "v128.andnot")
WASM_BINARY_OPCODE(V128Or, __prefix | 0x50, V128X3, Simd128_Or_I4, true, "v128.or")
WASM_BINARY_OPCODE(V128Xor, __prefix | 0x51, V128X3, Simd128_Xor_I4, true, "v128.xor")
WASM_MISC_OPCODE(V128Bitselect, __prefix | 0x52, Limit, true, "v128.bitselect")
WASM_UNARY__OPCODE(V128AnyTrue, __prefix | 0x53, I_V128, Simd128_AnyTrue_B4, true, "v128.any_true")
WASM_SIMD_MEMLOADLANE_OPCODE(V128Load8Lane, __prefix | 0x54, V128_I_V128, Js::ArrayBufferView::TYPE_UINT8, Simd128_ReplaceLane_I16, true, "v128.load8_lane")
WASM_SIMD_MEMLOADLANE_OPCODE(V128Load16Lane, __prefix | 0x55, V128_I_V128, Js::ArrayBufferView::TYPE_UINT16, Simd128_ReplaceLane_I8, true, "v128.load16_lane")
WASM_SIMD_MEMLOADLANE_OPCODE(V128Load32Lane, __prefix | 0x56, V128_I_V128, Js::ArrayBufferView::TYPE_INT32, Simd128_ReplaceLane_I4, true, "v128.load32_lane")
WASM_SIMD_MEMLOADLANE_OPCODE(V128Load64Lane, __prefix | 0x57, V128_I_V128, Js::ArrayBufferView::TYPE_INT64, Simd128_ReplaceLane_I2, true, "v128.load64_lane")
WASM_SIMD_MEMSTORELANE_OPCODE(V128Store8Lane, __prefix | 0x58, V128_I_V128, Js::ArrayBufferView::TYPE_UINT8, Simd128_ExtractLane_U16, true, "v128.store8_lane")
WASM_SIMD_MEMSTORELANE_OPCODE(V128Store16Lane, __prefix | 0x59, V128_I_V128, Js::ArrayBufferView::TYPE_UINT16, Simd128_ExtractLane_U8, true, "v128.store16_lane")
WASM_SIMD_MEMSTORELANE_OPCODE(V128Store32Lane, __prefix | 0x5a, V128_I_V128, Js::ArrayBufferView::TYPE_INT32, Simd128_ExtractLane_I4, true, "v128.store32_lane")
WASM_SIMD_MEMSTORELANE_OPCODE(V128Store64Lane, __prefix | 0x5b, V128_I_V128, Js::ArrayBufferView::TYPE_INT64, Simd128_ExtractLane_I2, true, "v128.store64_lane")
WASM_SIMD_MEMZERO_OPCODE(V128Load32Zero, __prefix | 0x5c, V128_I, Js::ArrayBufferView::TYPE_INT32, Simd128_ReplaceLane_I4, true, "v128.load32_zero")
WASM_SIMD_MEMZERO_OPCODE(V128Load64Zero, __prefix | 0x5d, V128_I, Js::ArrayBufferView::TYPE_INT64, Simd128_ReplaceLane_I2, true, "v128.load64_zero")
WASM_UNARY__OPCODE(F4DemoteF2Zero, __prefix | 0x5e, V128_V128, Simd128_DemoteZero_D2_F4, true, "f32x4.demote_f64x2_zero")
WASM_UNARY__OPCODE(F2PromoteLowF4, __prefix | 0x5f, V128_V128, Simd128_PromoteLow_F4_D2, true, "f64x2.promote_low_f32x4")

// i8x16, f32x4/f64x2 rounding, extadd_pairwise (0x60..0x7f)
WASM_UNARY__OPCODE(I16Abs, __prefix | 0x60, V128_V128, Simd128_Abs_I16, true, "i8x16.abs")
WASM_UNARY__OPCODE(I16Neg, __prefix | 0x61, V128_V128, Simd128_Neg_I16, true, "i8x16.neg")
WASM_UNARY__OPCODE(I16Popcnt, __prefix | 0x62, V128_V128, Simd128_Popcnt_I16, true, "i8x16.popcnt")
WASM_UNARY__OPCODE(I16AllTrue, __prefix | 0x63, I_V128, Simd128_AllTrue_B16, true, "i8x16.all_true")
WASM_UNARY__OPCODE(I16BitMask, __prefix | 0x64, I_V128, Simd128_BitMask_I16, true, "i8x16.bitmask")
WASM_BINARY_OPCODE(I16NarrowI8S, __prefix | 0x65, V128X3, Simd128_Narrow_I8_I16, true, "i8x16.narrow_i16x8_s")
WASM_BINARY_OPCODE(I16NarrowI8U, __prefix | 0x66, V128X3, Simd128_Narrow_I8_U16, true, "i8x16.narrow_i16x8_u")
WASM_UNARY__OPCODE(F4Ceil, __prefix | 0x67, V128_V128, Simd128_Ceil_F4, true, "f32x4.ceil")
WASM_UNARY__OPCODE(F4Floor, __prefix | 0x68, V128_V128, Simd128_Floor_F4, true, "f32x4.floor")
WASM_UNARY__OPCODE(F4Trunc, __prefix | 0x69, V128_V128, Simd128_Trunc_F4, true, "f32x4.trunc")
WASM_UNARY__OPCODE(F4Nearest, __prefix | 0x6a, V128_V128, Simd128_Nearest_F4, true, "f32x4.nearest")
WASM_BINARY_OPCODE(I16Shl, __prefix | 0x6b, V128_V128_I, Simd128_ShLtByScalar_I16, true, "i8x16.shl")
WASM_BINARY_OPCODE(I16ShrS, __prefix | 0x6c, V128_V128_I, Simd128_ShRtByScalar_I16, true, "i8x16.shr_s")
WASM_BINARY_OPCODE(I16ShrU, __prefix | 0x6d, V128_V128_I, Simd128_ShRtByScalar_U16, true, "i8x16.shr_u")
WASM_BINARY_OPCODE(I16Add, __prefix | 0x6e, V128X3, Simd128_Add_I16, true, "i8x16.add")
WASM_BINARY_OPCODE(I16AddSaturateS, __prefix | 0x6f, V128X3, Simd128_AddSaturate_I16, true, "i8x16.add_sat_s")
WASM_BINARY_OPCODE(I16AddSaturateU, __prefix | 0x70, V128X3, Simd128_AddSaturate_U16, true, "i8x16.add_sat_u")
WASM_BINARY_OPCODE(I16Sub, __prefix | 0x71, V128X3, Simd128_Sub_I16, true, "i8x16.sub")
WASM_BINARY_OPCODE(I16SubSaturateS, __prefix | 0x72, V128X3, Simd128_SubSaturate_I16, true, "i8x16.sub_sat_s")
WASM_BINARY_OPCODE(I16SubSaturateU, __prefix | 0x73, V128X3, Simd128_SubSaturate_U16, true, "i8x16.sub_sat_u")
WASM_UNARY__OPCODE(F2Ceil, __prefix | 0x74, V128_V128, Simd128_Ceil_D2, true, "f64x2.ceil")
WASM_UNARY__OPCODE(F2Floor, __prefix | 0x75, V128_V128, Simd128_Floor_D2, true, "f64x2.floor")
WASM_BINARY_OPCODE(I16MinS, __prefix | 0x76, V128X3, Simd128_Min_I16, true, "i8x16.min_s")
WASM_BINARY_OPCODE(I16MinU, __prefix | 0x77, V128X3, Simd128_Min_U16, true, "i8x16.min_u")
WASM_BINARY_OPCODE(I16MaxS, __prefix | 0x78, V128X3, Simd128_Max_I16, true, "i8x16.max_s")
WASM_BINARY_OPCODE(I16MaxU, __prefix | 0x79, V128X3, Simd128_Max_U16, true, "i8x16.max_u")
WASM_UNARY__OPCODE(F2Trunc, __prefix | 0x7a, V128_V128, Simd128_Trunc_D2, true, "f64x2.trunc")
WASM_BINARY_OPCODE(I16AvgrU, __prefix | 0x7b, V128X3, Simd128_Avgr_U16, true, "i8x16.avgr_u")
WASM_UNARY__OPCODE(I8ExtAddPairwiseI16S, __prefix | 0x7c, V128_V128, Simd128_ExtAddPairwise_I16_I8, true, "i16x8.extadd_pairwise_i8x16_s")
WASM_UNARY__OPCODE(I8ExtAddPairwiseI16U, __prefix | 0x7d, V128_V128, Simd128_ExtAddPairwise_U16_I8, true, "i16x8.extadd_pairwise_i8x16_u")
WASM_UNARY__OPCODE(I4ExtAddPairwiseI8S, __prefix | 0x7e, V128_V128, Simd128_ExtAddPairwise_I8_I4, true, "i32x4.extadd_pairwise_i16x8_s")
WASM_UNARY__OPCODE(I4ExtAddPairwiseI8U, __prefix | 0x7f, V128_V128, Simd128_ExtAddPairwise_U8_I4, true, "i32x4.extadd_pairwise_i16x8_u")

// i16x8 (0x80..0x9f; 0x9a unused)
WASM_UNARY__OPCODE(I8Abs, __prefix | 0x80, V128_V128, Simd128_Abs_I8, true, "i16x8.abs")
WASM_UNARY__OPCODE(I8Neg, __prefix | 0x81, V128_V128, Simd128_Neg_I8, true, "i16x8.neg")
WASM_BINARY_OPCODE(I8Q15MulrSatS, __prefix | 0x82, V128X3, Simd128_Q15MulrSat_I8, true, "i16x8.q15mulr_sat_s")
WASM_UNARY__OPCODE(I8AllTrue, __prefix | 0x83, I_V128, Simd128_AllTrue_B8, true, "i16x8.all_true")
WASM_UNARY__OPCODE(I8BitMask, __prefix | 0x84, I_V128, Simd128_BitMask_I8, true, "i16x8.bitmask")
WASM_BINARY_OPCODE(I8NarrowI4S, __prefix | 0x85, V128X3, Simd128_Narrow_I4_I8, true, "i16x8.narrow_i32x4_s")
WASM_BINARY_OPCODE(I8NarrowI4U, __prefix | 0x86, V128X3, Simd128_Narrow_I4_U8, true, "i16x8.narrow_i32x4_u")
WASM_UNARY__OPCODE(I8ExtendLowI16S, __prefix | 0x87, V128_V128, Simd128_ExtendLow_I16_I8, true, "i16x8.extend_low_i8x16_s")
WASM_UNARY__OPCODE(I8ExtendHighI16S, __prefix | 0x88, V128_V128, Simd128_ExtendHigh_I16_I8, true, "i16x8.extend_high_i8x16_s")
WASM_UNARY__OPCODE(I8ExtendLowI16U, __prefix | 0x89, V128_V128, Simd128_ExtendLow_U16_I8, true, "i16x8.extend_low_i8x16_u")
WASM_UNARY__OPCODE(I8ExtendHighI16U, __prefix | 0x8a, V128_V128, Simd128_ExtendHigh_U16_I8, true, "i16x8.extend_high_i8x16_u")
WASM_BINARY_OPCODE(I8Shl, __prefix | 0x8b, V128_V128_I, Simd128_ShLtByScalar_I8, true, "i16x8.shl")
WASM_BINARY_OPCODE(I8ShrS, __prefix | 0x8c, V128_V128_I, Simd128_ShRtByScalar_I8, true, "i16x8.shr_s")
WASM_BINARY_OPCODE(I8ShrU, __prefix | 0x8d, V128_V128_I, Simd128_ShRtByScalar_U8, true, "i16x8.shr_u")
WASM_BINARY_OPCODE(I8Add, __prefix | 0x8e, V128X3, Simd128_Add_I8, true, "i16x8.add")
WASM_BINARY_OPCODE(I8AddSaturateS, __prefix | 0x8f, V128X3, Simd128_AddSaturate_I8, true, "i16x8.add_sat_s")
WASM_BINARY_OPCODE(I8AddSaturateU, __prefix | 0x90, V128X3, Simd128_AddSaturate_U8, true, "i16x8.add_sat_u")
WASM_BINARY_OPCODE(I8Sub, __prefix | 0x91, V128X3, Simd128_Sub_I8, true, "i16x8.sub")
WASM_BINARY_OPCODE(I8SubSaturateS, __prefix | 0x92, V128X3, Simd128_SubSaturate_I8, true, "i16x8.sub_sat_s")
WASM_BINARY_OPCODE(I8SubSaturateU, __prefix | 0x93, V128X3, Simd128_SubSaturate_U8, true, "i16x8.sub_sat_u")
WASM_UNARY__OPCODE(F2Nearest, __prefix | 0x94, V128_V128, Simd128_Nearest_D2, true, "f64x2.nearest")
WASM_BINARY_OPCODE(I8Mul, __prefix | 0x95, V128X3, Simd128_Mul_I8, true, "i16x8.mul")
WASM_BINARY_OPCODE(I8MinS, __prefix | 0x96, V128X3, Simd128_Min_I8, true, "i16x8.min_s")
WASM_BINARY_OPCODE(I8MinU, __prefix | 0x97, V128X3, Simd128_Min_U8, true, "i16x8.min_u")
WASM_BINARY_OPCODE(I8MaxS, __prefix | 0x98, V128X3, Simd128_Max_I8, true, "i16x8.max_s")
WASM_BINARY_OPCODE(I8MaxU, __prefix | 0x99, V128X3, Simd128_Max_U8, true, "i16x8.max_u")
WASM_BINARY_OPCODE(I8AvgrU, __prefix | 0x9b, V128X3, Simd128_Avgr_U8, true, "i16x8.avgr_u")
WASM_BINARY_OPCODE(I8ExtMulLowI16S, __prefix | 0x9c, V128X3, Simd128_ExtMulLow_I16_I8, true, "i16x8.extmul_low_i8x16_s")
WASM_BINARY_OPCODE(I8ExtMulHighI16S, __prefix | 0x9d, V128X3, Simd128_ExtMulHigh_I16_I8, true, "i16x8.extmul_high_i8x16_s")
WASM_BINARY_OPCODE(I8ExtMulLowI16U, __prefix | 0x9e, V128X3, Simd128_ExtMulLow_U16_I8, true, "i16x8.extmul_low_i8x16_u")
WASM_BINARY_OPCODE(I8ExtMulHighI16U, __prefix | 0x9f, V128X3, Simd128_ExtMulHigh_U16_I8, true, "i16x8.extmul_high_i8x16_u")

// i32x4 (0xa0..0xbf; 0xa2, 0xa5, 0xa6, 0xaf, 0xb0, 0xb2, 0xb3, 0xb4, 0xbb unused)
WASM_UNARY__OPCODE(I4Abs, __prefix | 0xa0, V128_V128, Simd128_Abs_I4, true, "i32x4.abs")
WASM_UNARY__OPCODE(I4Neg, __prefix | 0xa1, V128_V128, Simd128_Neg_I4, true, "i32x4.neg")
WASM_UNARY__OPCODE(I4AllTrue, __prefix | 0xa3, I_V128, Simd128_AllTrue_B4, true, "i32x4.all_true")
WASM_UNARY__OPCODE(I4BitMask, __prefix | 0xa4, I_V128, Simd128_BitMask_I4, true, "i32x4.bitmask")
WASM_UNARY__OPCODE(I4ExtendLowI8S, __prefix | 0xa7, V128_V128, Simd128_ExtendLow_I8_I4, true, "i32x4.extend_low_i16x8_s")
WASM_UNARY__OPCODE(I4ExtendHighI8S, __prefix | 0xa8, V128_V128, Simd128_ExtendHigh_I8_I4, true, "i32x4.extend_high_i16x8_s")
WASM_UNARY__OPCODE(I4ExtendLowI8U, __prefix | 0xa9, V128_V128, Simd128_ExtendLow_U8_I4, true, "i32x4.extend_low_i16x8_u")
WASM_UNARY__OPCODE(I4ExtendHighI8U, __prefix | 0xaa, V128_V128, Simd128_ExtendHigh_U8_I4, true, "i32x4.extend_high_i16x8_u")
WASM_BINARY_OPCODE(I4Shl, __prefix | 0xab, V128_V128_I, Simd128_ShLtByScalar_I4, true, "i32x4.shl")
WASM_BINARY_OPCODE(I4ShrS, __prefix | 0xac, V128_V128_I, Simd128_ShRtByScalar_I4, true, "i32x4.shr_s")
WASM_BINARY_OPCODE(I4ShrU, __prefix | 0xad, V128_V128_I, Simd128_ShRtByScalar_U4, true, "i32x4.shr_u")
WASM_BINARY_OPCODE(I4Add, __prefix | 0xae, V128X3, Simd128_Add_I4, true, "i32x4.add")
WASM_BINARY_OPCODE(I4Sub, __prefix | 0xb1, V128X3, Simd128_Sub_I4, true, "i32x4.sub")
WASM_BINARY_OPCODE(I4Mul, __prefix | 0xb5, V128X3, Simd128_Mul_I4, true, "i32x4.mul")
WASM_BINARY_OPCODE(I4MinS, __prefix | 0xb6, V128X3, Simd128_Min_I4, true, "i32x4.min_s")
WASM_BINARY_OPCODE(I4MinU, __prefix | 0xb7, V128X3, Simd128_Min_U4, true, "i32x4.min_u")
WASM_BINARY_OPCODE(I4MaxS, __prefix | 0xb8, V128X3, Simd128_Max_I4, true, "i32x4.max_s")
WASM_BINARY_OPCODE(I4MaxU, __prefix | 0xb9, V128X3, Simd128_Max_U4, true, "i32x4.max_u")
WASM_BINARY_OPCODE(I4DotI8S, __prefix | 0xba, V128X3, Simd128_Dot_I8_I4, true, "i32x4.dot_i16x8_s")
WASM_BINARY_OPCODE(I4ExtMulLowI8S, __prefix | 0xbc, V128X3, Simd128_ExtMulLow_I8_I4, true, "i32x4.extmul_low_i16x8_s")
WASM_BINARY_OPCODE(I4ExtMulHighI8S, __prefix | 0xbd, V128X3, Simd128_ExtMulHigh_I8_I4, true, "i32x4.extmul_high_i16x8_s")
WASM_BINARY_OPCODE(I4ExtMulLowI8U, __prefix | 0xbe, V128X3, Simd128_ExtMulLow_U8_I4, true, "i32x4.extmul_low_i16x8_u")
WASM_BINARY_OPCODE(I4ExtMulHighI8U, __prefix | 0xbf, V128X3, Simd128_ExtMulHigh_U8_I4, true, "i32x4.extmul_high_i16x8_u")

// i64x2 (0xc0..0xdf; 0xc2, 0xc5, 0xc6, 0xcf, 0xd0, 0xd2, 0xd3, 0xd4 unused)
WASM_UNARY__OPCODE(I2Abs, __prefix | 0xc0, V128_V128, Simd128_Abs_I2, true, "i64x2.abs")
WASM_UNARY__OPCODE(I2Neg, __prefix | 0xc1, V128_V128, Simd128_Neg_I2, true, "i64x2.neg")
WASM_UNARY__OPCODE(I2AllTrue, __prefix | 0xc3, I_V128, Simd128_AllTrue_B2, true, "i64x2.all_true")
WASM_UNARY__OPCODE(I2BitMask, __prefix | 0xc4, I_V128, Simd128_BitMask_I2, true, "i64x2.bitmask")
WASM_UNARY__OPCODE(I2ExtendLowI4S, __prefix | 0xc7, V128_V128, Simd128_ExtendLow_I4_I2, true, "i64x2.extend_low_i32x4_s")
WASM_UNARY__OPCODE(I2ExtendHighI4S, __prefix | 0xc8, V128_V128, Simd128_ExtendHigh_I4_I2, true, "i64x2.extend_high_i32x4_s")
WASM_UNARY__OPCODE(I2ExtendLowI4U, __prefix | 0xc9, V128_V128, Simd128_ExtendLow_U4_I2, true, "i64x2.extend_low_i32x4_u")
WASM_UNARY__OPCODE(I2ExtendHighI4U, __prefix | 0xca, V128_V128, Simd128_ExtendHigh_U4_I2, true, "i64x2.extend_high_i32x4_u")
WASM_BINARY_OPCODE(I2Shl, __prefix | 0xcb, V128_V128_I, Simd128_ShLtByScalar_I2, true, "i64x2.shl")
WASM_BINARY_OPCODE(I2ShrS, __prefix | 0xcc, V128_V128_I, Simd128_ShRtByScalar_I2, true, "i64x2.shr_s")
WASM_BINARY_OPCODE(I2ShrU, __prefix | 0xcd, V128_V128_I, Simd128_ShRtByScalar_U2, true, "i64x2.shr_u")
WASM_BINARY_OPCODE(I2Add, __prefix | 0xce, V128X3, Simd128_Add_I2, true, "i64x2.add")
WASM_BINARY_OPCODE(I2Sub, __prefix | 0xd1, V128X3, Simd128_Sub_I2, true, "i64x2.sub")
WASM_BINARY_OPCODE(I2Mul, __prefix | 0xd5, V128X3, Simd128_Mul_I2, true, "i64x2.mul")
WASM_BINARY_OPCODE(I2Eq, __prefix | 0xd6, V128X3, Simd128_Eq_I2, true, "i64x2.eq")
WASM_BINARY_OPCODE(I2Ne, __prefix | 0xd7, V128X3, Simd128_Neq_I2, true, "i64x2.ne")
WASM_BINARY_OPCODE(I2LtS, __prefix | 0xd8, V128X3, Simd128_Lt_I2, true, "i64x2.lt_s")
WASM_BINARY_OPCODE(I2GtS, __prefix | 0xd9, V128X3, Simd128_Gt_I2, true, "i64x2.gt_s")
WASM_BINARY_OPCODE(I2LeS, __prefix | 0xda, V128X3, Simd128_LtEq_I2, true, "i64x2.le_s")
WASM_BINARY_OPCODE(I2GeS, __prefix | 0xdb, V128X3, Simd128_GtEq_I2, true, "i64x2.ge_s")
WASM_BINARY_OPCODE(I2ExtMulLowI4S, __prefix | 0xdc, V128X3, Simd128_ExtMulLow_I4_I2, true, "i64x2.extmul_low_i32x4_s")
WASM_BINARY_OPCODE(I2ExtMulHighI4S, __prefix | 0xdd, V128X3, Simd128_ExtMulHigh_I4_I2, true, "i64x2.extmul_high_i32x4_s")
WASM_BINARY_OPCODE(I2ExtMulLowI4U, __prefix | 0xde, V128X3, Simd128_ExtMulLow_U4_I2, true, "i64x2.extmul_low_i32x4_u")
WASM_BINARY_OPCODE(I2ExtMulHighI4U, __prefix | 0xdf, V128X3, Simd128_ExtMulHigh_U4_I2, true, "i64x2.extmul_high_i32x4_u")

// f32x4, f64x2, saturating trunc & convert (0xe0..0xff; 0xe2, 0xee unused)
WASM_UNARY__OPCODE(F4Abs, __prefix | 0xe0, V128_V128, Simd128_Abs_F4, true, "f32x4.abs")
WASM_UNARY__OPCODE(F4Neg, __prefix | 0xe1, V128_V128, Simd128_Neg_F4, true, "f32x4.neg")
WASM_UNARY__OPCODE(F4Sqrt, __prefix | 0xe3, V128_V128, Simd128_Sqrt_F4, true, "f32x4.sqrt")
WASM_BINARY_OPCODE(F4Add, __prefix | 0xe4, V128X3, Simd128_Add_F4, true, "f32x4.add")
WASM_BINARY_OPCODE(F4Sub, __prefix | 0xe5, V128X3, Simd128_Sub_F4, true, "f32x4.sub")
WASM_BINARY_OPCODE(F4Mul, __prefix | 0xe6, V128X3, Simd128_Mul_F4, true, "f32x4.mul")
WASM_BINARY_OPCODE(F4Div, __prefix | 0xe7, V128X3, Simd128_Div_F4, true, "f32x4.div")
WASM_BINARY_OPCODE(F4Min, __prefix | 0xe8, V128X3, Simd128_Min_F4, true, "f32x4.min")
WASM_BINARY_OPCODE(F4Max, __prefix | 0xe9, V128X3, Simd128_Max_F4, true, "f32x4.max")
WASM_BINARY_OPCODE(F4PMin, __prefix | 0xea, V128X3, Simd128_PMin_F4, true, "f32x4.pmin")
WASM_BINARY_OPCODE(F4PMax, __prefix | 0xeb, V128X3, Simd128_PMax_F4, true, "f32x4.pmax")
WASM_UNARY__OPCODE(F2Abs, __prefix | 0xec, V128_V128, Simd128_Abs_D2, true, "f64x2.abs")
WASM_UNARY__OPCODE(F2Neg, __prefix | 0xed, V128_V128, Simd128_Neg_D2, true, "f64x2.neg")
WASM_UNARY__OPCODE(F2Sqrt, __prefix | 0xef, V128_V128, Simd128_Sqrt_D2, true, "f64x2.sqrt")
WASM_BINARY_OPCODE(F2Add, __prefix | 0xf0, V128X3, Simd128_Add_D2, true, "f64x2.add")
WASM_BINARY_OPCODE(F2Sub, __prefix | 0xf1, V128X3, Simd128_Sub_D2, true, "f64x2.sub")
WASM_BINARY_OPCODE(F2Mul, __prefix | 0xf2, V128X3, Simd128_Mul_D2, true, "f64x2.mul")
WASM_BINARY_OPCODE(F2Div, __prefix | 0xf3, V128X3, Simd128_Div_D2, true, "f64x2.div")
WASM_BINARY_OPCODE(F2Min, __prefix | 0xf4, V128X3, Simd128_Min_D2, true, "f64x2.min")
WASM_BINARY_OPCODE(F2Max, __prefix | 0xf5, V128X3, Simd128_Max_D2, true, "f64x2.max")
WASM_BINARY_OPCODE(F2PMin, __prefix | 0xf6, V128X3, Simd128_PMin_D2, true, "f64x2.pmin")
WASM_BINARY_OPCODE(F2PMax, __prefix | 0xf7, V128X3, Simd128_PMax_D2, true, "f64x2.pmax")
WASM_UNARY__OPCODE(I4TruncSatF4S, __prefix | 0xf8, V128_V128, Simd128_TruncSat_F4_I4, true, "i32x4.trunc_sat_f32x4_s")
WASM_UNARY__OPCODE(I4TruncSatF4U, __prefix | 0xf9, V128_V128, Simd128_TruncSat_F4_U4, true, "i32x4.trunc_sat_f32x4_u")
WASM_UNARY__OPCODE(F4ConvertS, __prefix | 0xfa, V128_V128, Simd128_FromInt32x4_F4, true, "f32x4.convert_i32x4_s")
WASM_UNARY__OPCODE(F4ConvertU, __prefix | 0xfb, V128_V128, Simd128_FromUint32x4_F4, true, "f32x4.convert_i32x4_u")
WASM_UNARY__OPCODE(I4TruncSatF2SZero, __prefix | 0xfc, V128_V128, Simd128_TruncSatZero_D2_I4, true, "i32x4.trunc_sat_f64x2_s_zero")
WASM_UNARY__OPCODE(I4TruncSatF2UZero, __prefix | 0xfd, V128_V128, Simd128_TruncSatZero_D2_U4, true, "i32x4.trunc_sat_f64x2_u_zero")
WASM_UNARY__OPCODE(F2ConvertLowI4S, __prefix | 0xfe, V128_V128, Simd128_ConvertLow_I4_D2, true, "f64x2.convert_low_i32x4_s")
WASM_UNARY__OPCODE(F2ConvertLowI4U, __prefix | 0xff, V128_V128, Simd128_ConvertLow_U4_D2, true, "f64x2.convert_low_i32x4_u")

#undef __prefix
#undef WASM_PREFIX_SIMD
#undef WASM_SIMD_BUILD_OPCODE
#undef WASM_LANE_OPCODE
#undef WASM_EXTRACTLANE_OPCODE
#undef WASM_SIMD_MEMREAD_OPCODE
#undef WASM_SIMD_MEMSTORE_OPCODE
#undef WASM_SIMD_MEMEXTEND_OPCODE
#undef WASM_SIMD_MEMSPLAT_OPCODE
#undef WASM_SIMD_MEMZERO_OPCODE
#undef WASM_SIMD_MEMLANE_OPCODE
#undef WASM_SIMD_MEMLOADLANE_OPCODE
#undef WASM_SIMD_MEMSTORELANE_OPCODE
#undef WASM_REPLACELANE_OPCODE
