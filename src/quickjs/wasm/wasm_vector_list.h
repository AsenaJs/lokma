/// The instructions behind 0xfd: their number, the name of the operation, what they take and give (`WasmVectorKind`), the type of the number
/// among it, and how many lanes there are or what an access is aligned to. An operation that stands in two rows is named in the second list.
#define WASM_VECTORS(X) \
    X(0, load128, LOAD, 0, 4) X(1, load8x8_s, LOAD, 0, 3) X(2, load8x8_u, LOAD, 0, 3) X(3, load16x4_s, LOAD, 0, 3) X(4, load16x4_u, LOAD, 0, 3) \
    X(5, load32x2_s, LOAD, 0, 3) X(6, load32x2_u, LOAD, 0, 3) X(7, load_splat8, LOAD, 0, 0) X(8, load_splat16, LOAD, 0, 1) \
    X(9, load_splat32, LOAD, 0, 2) X(10, load_splat64, LOAD, 0, 3) X(11, store128, STORE, 0, 4) X(12, const128, CONSTANT, 0, 0) \
    X(13, shuffle, SHUFFLE, 0, 0) X(14, swizzle, TWO, 0, 0) \
    X(15, splat8, SPLAT, WASM_I32, 0) X(16, splat16, SPLAT, WASM_I32, 0) X(17, splat32, SPLAT, WASM_I32, 0) X(18, splat64, SPLAT, WASM_I64, 0) \
    X(21, extract8_s, EXTRACT, WASM_I32, 16) X(22, extract8_u, EXTRACT, WASM_I32, 16) X(23, replace8, REPLACE, WASM_I32, 16) \
    X(24, extract16_s, EXTRACT, WASM_I32, 8) X(25, extract16_u, EXTRACT, WASM_I32, 8) X(26, replace16, REPLACE, WASM_I32, 8) \
    X(27, extract32, EXTRACT, WASM_I32, 4) X(28, replace32, REPLACE, WASM_I32, 4) X(29, extract64, EXTRACT, WASM_I64, 2) X(30, replace64, REPLACE, WASM_I64, 2) \
    X(35, eq8, TWO, 0, 0) X(36, ne8, TWO, 0, 0) X(37, lt_s8, TWO, 0, 0) X(38, lt_u8, TWO, 0, 0) X(41, le_s8, TWO, 0, 0) X(42, le_u8, TWO, 0, 0) \
    X(45, eq16, TWO, 0, 0) X(46, ne16, TWO, 0, 0) X(47, lt_s16, TWO, 0, 0) X(48, lt_u16, TWO, 0, 0) X(51, le_s16, TWO, 0, 0) X(52, le_u16, TWO, 0, 0) \
    X(55, eq32, TWO, 0, 0) X(56, ne32, TWO, 0, 0) X(57, lt_s32, TWO, 0, 0) X(58, lt_u32, TWO, 0, 0) X(61, le_s32, TWO, 0, 0) X(62, le_u32, TWO, 0, 0) \
    X(65, feq32, TWO, 0, 0) X(66, fne32, TWO, 0, 0) X(67, flt32, TWO, 0, 0) X(69, fle32, TWO, 0, 0) \
    X(71, feq64, TWO, 0, 0) X(72, fne64, TWO, 0, 0) X(73, flt64, TWO, 0, 0) X(75, fle64, TWO, 0, 0) \
    X(77, not, ONE, 0, 0) X(78, and, TWO, 0, 0) X(79, andnot, TWO, 0, 0) X(80, or, TWO, 0, 0) X(81, xor, TWO, 0, 0) X(82, bitselect, THREE, 0, 0) X(83, any_true, TEST, 0, 0) \
    X(84, load8_lane, LOAD_LANE, 0, 0) X(85, load16_lane, LOAD_LANE, 0, 1) X(86, load32_lane, LOAD_LANE, 0, 2) X(87, load64_lane, LOAD_LANE, 0, 3) \
    X(88, store8_lane, STORE_LANE, 0, 0) X(89, store16_lane, STORE_LANE, 0, 1) X(90, store32_lane, STORE_LANE, 0, 2) X(91, store64_lane, STORE_LANE, 0, 3) \
    X(92, load32_zero, LOAD, 0, 2) X(93, load64_zero, LOAD, 0, 3) X(94, demote_zero, ONE, 0, 0) X(95, promote_low, ONE, 0, 0) \
    X(96, abs8, ONE, 0, 0) X(97, neg8, ONE, 0, 0) X(98, popcnt8, ONE, 0, 0) X(99, all_true8, TEST, 0, 0) X(100, bitmask8, TEST, 0, 0) \
    X(101, narrow16_s, TWO, 0, 0) X(102, narrow16_u, TWO, 0, 0) X(103, fceil32, ONE, 0, 0) X(104, ffloor32, ONE, 0, 0) X(105, ftrunc32, ONE, 0, 0) X(106, fnearest32, ONE, 0, 0) \
    X(107, shl8, SHIFT, 0, 0) X(108, shr_s8, SHIFT, 0, 0) X(109, shr_u8, SHIFT, 0, 0) X(110, add8, TWO, 0, 0) X(111, add_sat_s8, TWO, 0, 0) X(112, add_sat_u8, TWO, 0, 0) \
    X(113, sub8, TWO, 0, 0) X(114, sub_sat_s8, TWO, 0, 0) X(115, sub_sat_u8, TWO, 0, 0) X(116, fceil64, ONE, 0, 0) X(117, ffloor64, ONE, 0, 0) \
    X(118, min_s8, TWO, 0, 0) X(119, min_u8, TWO, 0, 0) X(120, max_s8, TWO, 0, 0) X(121, max_u8, TWO, 0, 0) X(122, ftrunc64, ONE, 0, 0) X(123, avgr8, TWO, 0, 0) \
    X(124, add_pairs8_s, ONE, 0, 0) X(125, add_pairs8_u, ONE, 0, 0) X(126, add_pairs16_s, ONE, 0, 0) X(127, add_pairs16_u, ONE, 0, 0) \
    X(128, abs16, ONE, 0, 0) X(129, neg16, ONE, 0, 0) X(130, q15mulr, TWO, 0, 0) X(131, all_true16, TEST, 0, 0) X(132, bitmask16, TEST, 0, 0) \
    X(133, narrow32_s, TWO, 0, 0) X(134, narrow32_u, TWO, 0, 0) \
    X(135, extend_low8_s, ONE, 0, 0) X(136, extend_high8_s, ONE, 0, 0) X(137, extend_low8_u, ONE, 0, 0) X(138, extend_high8_u, ONE, 0, 0) \
    X(139, shl16, SHIFT, 0, 0) X(140, shr_s16, SHIFT, 0, 0) X(141, shr_u16, SHIFT, 0, 0) X(142, add16, TWO, 0, 0) X(143, add_sat_s16, TWO, 0, 0) X(144, add_sat_u16, TWO, 0, 0) \
    X(145, sub16, TWO, 0, 0) X(146, sub_sat_s16, TWO, 0, 0) X(147, sub_sat_u16, TWO, 0, 0) X(148, fnearest64, ONE, 0, 0) X(149, mul16, TWO, 0, 0) \
    X(150, min_s16, TWO, 0, 0) X(151, min_u16, TWO, 0, 0) X(152, max_s16, TWO, 0, 0) X(153, max_u16, TWO, 0, 0) X(155, avgr16, TWO, 0, 0) \
    X(156, mul_low8_s, TWO, 0, 0) X(157, mul_high8_s, TWO, 0, 0) X(158, mul_low8_u, TWO, 0, 0) X(159, mul_high8_u, TWO, 0, 0) \
    X(160, abs32, ONE, 0, 0) X(161, neg32, ONE, 0, 0) X(163, all_true32, TEST, 0, 0) X(164, bitmask32, TEST, 0, 0) \
    X(167, extend_low16_s, ONE, 0, 0) X(168, extend_high16_s, ONE, 0, 0) X(169, extend_low16_u, ONE, 0, 0) X(170, extend_high16_u, ONE, 0, 0) \
    X(171, shl32, SHIFT, 0, 0) X(172, shr_s32, SHIFT, 0, 0) X(173, shr_u32, SHIFT, 0, 0) X(174, add32, TWO, 0, 0) X(177, sub32, TWO, 0, 0) X(181, mul32, TWO, 0, 0) \
    X(182, min_s32, TWO, 0, 0) X(183, min_u32, TWO, 0, 0) X(184, max_s32, TWO, 0, 0) X(185, max_u32, TWO, 0, 0) X(186, dot16, TWO, 0, 0) \
    X(188, mul_low16_s, TWO, 0, 0) X(189, mul_high16_s, TWO, 0, 0) X(190, mul_low16_u, TWO, 0, 0) X(191, mul_high16_u, TWO, 0, 0) \
    X(192, abs64, ONE, 0, 0) X(193, neg64, ONE, 0, 0) X(195, all_true64, TEST, 0, 0) X(196, bitmask64, TEST, 0, 0) \
    X(199, extend_low32_s, ONE, 0, 0) X(200, extend_high32_s, ONE, 0, 0) X(201, extend_low32_u, ONE, 0, 0) X(202, extend_high32_u, ONE, 0, 0) \
    X(203, shl64, SHIFT, 0, 0) X(204, shr_s64, SHIFT, 0, 0) X(205, shr_u64, SHIFT, 0, 0) X(206, add64, TWO, 0, 0) X(209, sub64, TWO, 0, 0) X(213, mul64, TWO, 0, 0) \
    X(214, eq64, TWO, 0, 0) X(215, ne64, TWO, 0, 0) X(216, lt_s64, TWO, 0, 0) X(218, le_s64, TWO, 0, 0) \
    X(220, mul_low32_s, TWO, 0, 0) X(221, mul_high32_s, TWO, 0, 0) X(222, mul_low32_u, TWO, 0, 0) X(223, mul_high32_u, TWO, 0, 0) \
    X(224, fabs32, ONE, 0, 0) X(225, fneg32, ONE, 0, 0) X(227, fsqrt32, ONE, 0, 0) X(228, fadd32, TWO, 0, 0) X(229, fsub32, TWO, 0, 0) X(230, fmul32, TWO, 0, 0) \
    X(231, fdiv32, TWO, 0, 0) X(232, fmin32, TWO, 0, 0) X(233, fmax32, TWO, 0, 0) X(234, fpmin32, TWO, 0, 0) X(235, fpmax32, TWO, 0, 0) \
    X(236, fabs64, ONE, 0, 0) X(237, fneg64, ONE, 0, 0) X(239, fsqrt64, ONE, 0, 0) X(240, fadd64, TWO, 0, 0) X(241, fsub64, TWO, 0, 0) X(242, fmul64, TWO, 0, 0) \
    X(243, fdiv64, TWO, 0, 0) X(244, fmin64, TWO, 0, 0) X(245, fmax64, TWO, 0, 0) X(246, fpmin64, TWO, 0, 0) X(247, fpmax64, TWO, 0, 0) \
    X(248, sat32_s, ONE, 0, 0) X(249, sat32_u, ONE, 0, 0) X(250, convert32_s, ONE, 0, 0) X(251, convert32_u, ONE, 0, 0) \
    X(252, sat64_s_zero, ONE, 0, 0) X(253, sat64_u_zero, ONE, 0, 0) X(254, convert_low32_s, ONE, 0, 0) X(255, convert_low32_u, ONE, 0, 0)

/// A float is splatted, taken out and put in like the integer with its bits. `a > b` is `b < a`.
#define WASM_VECTORS_AGAIN(X) \
    X(19, splat32, SPLAT, WASM_F32, 0) X(20, splat64, SPLAT, WASM_F64, 0) \
    X(31, extract32, EXTRACT, WASM_F32, 4) X(32, replace32, REPLACE, WASM_F32, 4) X(33, extract64, EXTRACT, WASM_F64, 2) X(34, replace64, REPLACE, WASM_F64, 2) \
    X(39, lt_s8, SWAPPED, 0, 0) X(40, lt_u8, SWAPPED, 0, 0) X(43, le_s8, SWAPPED, 0, 0) X(44, le_u8, SWAPPED, 0, 0) \
    X(49, lt_s16, SWAPPED, 0, 0) X(50, lt_u16, SWAPPED, 0, 0) X(53, le_s16, SWAPPED, 0, 0) X(54, le_u16, SWAPPED, 0, 0) \
    X(59, lt_s32, SWAPPED, 0, 0) X(60, lt_u32, SWAPPED, 0, 0) X(63, le_s32, SWAPPED, 0, 0) X(64, le_u32, SWAPPED, 0, 0) \
    X(68, flt32, SWAPPED, 0, 0) X(70, fle32, SWAPPED, 0, 0) X(74, flt64, SWAPPED, 0, 0) X(76, fle64, SWAPPED, 0, 0) \
    X(217, lt_s64, SWAPPED, 0, 0) X(219, le_s64, SWAPPED, 0, 0)
