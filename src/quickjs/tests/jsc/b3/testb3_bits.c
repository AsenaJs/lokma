/// And, or, xor, not, shifts, rotations, fields of bits, after b3/testb3_1.cpp, testb3_2.cpp and testb3_3.cpp (BSD).
#include "testb3.h"

#define LOGIC(NAME, OP, SIGN) \
    T2("test" NAME "Args", L, L, L, "(ret (" OP " a b))", a SIGN b) T1("test" NAME "SameArg", L, L, "(ret (" OP " a a))", a SIGN a) T2("test" NAME "Imms", L, L, L, "(ret (" OP " $a $b))", a SIGN b) \
    T2("test" NAME "ArgImm", L, L, L, "(ret (" OP " a $b))", a SIGN b) T2("test" NAME "ImmArg", L, L, L, "(ret (" OP " $a b))", a SIGN b) \
    T2("test" NAME "ArgMem", L, L, L, "x=(" OP " a @b) (Store x p +8) (ret x)", (M64(8) = (uint64_t)(a SIGN b), a SIGN b)) \
    T2("test" NAME "MemImm", L, L, V, "(Store (" OP " @a $b) p) (ret)", M64(0) = (uint64_t)(a SIGN b)) \
    T3("test" NAME NAME "ArgImmImm", L, L, L, L, "(ret (" OP " (" OP " a $b) $c))", a SIGN b SIGN c) T3("test" NAME "Imm" NAME "ArgImm", L, L, L, L, "(ret (" OP " $a (" OP " b $c)))", a SIGN b SIGN c) \
    T2("test" NAME "Args32", I, I, I, "(ret (" OP " a b))", a SIGN b) T1("test" NAME "SameArg32", I, I, "(ret (" OP " a a))", a SIGN a) T2("test" NAME "Imms32", I, I, I, "(ret (" OP " $a $b))", a SIGN b) \
    T2("test" NAME "ArgImm32", I, I, I, "(ret (" OP " a $b))", a SIGN b) T2("test" NAME "ImmArg32", I, I, I, "(ret (" OP " $a b))", a SIGN b) \
    T2("test" NAME "MemArg32", I, I, I, "x=(" OP " @a b) (Store x p) (ret x)", (M32(0) = (uint32_t)(a SIGN b), a SIGN b)) \
    T3("test" NAME NAME "ArgImmImm32", I, I, I, I, "(ret (" OP " (" OP " a $b) $c))", a SIGN b SIGN c) \
    T3("test" NAME "Imm" NAME "ArgImm32", I, I, I, I, "(ret (" OP " $a (" OP " b $c)))", a SIGN b SIGN c) \
    T1("test" NAME "TreeArg32", I, I, "x=(" OP " a a) y=(" OP " x x) (ret (" OP " y (" OP " y a)))", ({ int32_t x = a SIGN a, y = x SIGN x; y SIGN (y SIGN a); })) \
    T2("test" NAME "NotNot", L, L, L, "(ret (" OP " (BitXor a -1L) (BitXor b -1L)))", ~a SIGN ~b) T2("test" NAME "NotNot32", I, I, I, "(ret (" OP " (BitXor a -1) (BitXor b -1)))", ~a SIGN ~b) \
    T2("test" NAME "NotImm", L, L, L, "(ret (" OP " (BitXor a -1L) $b))", ~a SIGN b) T2("test" NAME "NotImm32", I, I, I, "(ret (" OP " (BitXor a -1) $b))", ~a SIGN b)
LOGIC("BitAnd", "BitAnd", &)
LOGIC("BitOr", "BitOr", |)
LOGIC("BitXor", "BitXor", ^)
#define ANDAND(NAME, OP, SIGN) \
    T3("test" NAME "AndAndArgs", L, L, L, L, "(ret (" OP " (BitAnd a b) (BitAnd a c)))", (a & b) SIGN (a & c)) T3("test" NAME "AndAndArgs32", I, I, I, I, "(ret (" OP " (BitAnd a b) (BitAnd a c)))", (a & b) SIGN (a & c)) \
    T2("test" NAME "AndSameArgs", L, L, L, "(ret (" OP " (BitAnd a b) a))", (a & b) SIGN a) T2("test" NAME "AndSameArgs32", I, I, I, "(ret (" OP " (BitAnd a b) a))", (a & b) SIGN a)
ANDAND("BitOr", "BitOr", |) ANDAND("BitXor", "BitXor", ^)
T2("testBitXorTreeArgs", L, L, L, "x=(BitXor a b) y=(BitXor x a) (ret (BitXor y (BitXor x b)))", b ^ a)
T2("testBitXorTreeArgsEven", L, L, L, "x=(BitXor a b) y=(BitXor a b) (ret (BitXor x y))", 0)
T2("testBitXorTreeArgImm", L, L, L, "(ret (BitXor (BitXor a $b) (BitXor $b a)))", 0)
T2("testBitAndWithMaskReturnsBooleans", L, L, I, "x=(NotEqual a b) (ret (BitAnd x 0xff))", a != b)
T2("testBitAndWithMaskReturnsBooleans#one", L, L, I, "x=(LessThan a b) (ret (BitAnd x 1))", a < b)
#define MASK_D(a, SIGN, b) ({ Operand x = { .D = a }, y = { .D = b }; x.bits = x.bits SIGN y.bits; x.D; })
#define MASK_F(a, SIGN, b) ({ Operand x = { .F = a }, y = { .F = b }; x.J = x.J SIGN y.J; x.F; })
#define LOGIC_F(NAME, OP, SIGN) \
    T1("test" NAME "ArgDouble", D, D, "(ret (" OP " a a))", MASK_D(a, SIGN, a)) T2("test" NAME "ArgsDouble", D, D, D, "(ret (" OP " a b))", MASK_D(a, SIGN, b)) \
    T2("test" NAME "ArgImmDouble", D, D, D, "(ret (" OP " a $b))", MASK_D(a, SIGN, b)) T2("test" NAME "ImmsDouble", D, D, D, "(ret (" OP " $a $b))", MASK_D(a, SIGN, b)) \
    T1("test" NAME "ArgFloat", F, F, "(ret (" OP " a a))", MASK_F(a, SIGN, a)) T2("test" NAME "ArgsFloat", F, F, F, "(ret (" OP " a b))", MASK_F(a, SIGN, b)) \
    T2("test" NAME "ArgImmFloat", F, F, F, "(ret (" OP " a $b))", MASK_F(a, SIGN, b)) T2("test" NAME "ImmsFloat", F, F, F, "(ret (" OP " $a $b))", MASK_F(a, SIGN, b)) \
    T2("test" NAME "ArgsFloatWithUselessDoubleConversion", F, F, F, "(ret (DoubleToFloat (" OP " (FloatToDouble a) (FloatToDouble b))))", (float)MASK_D((double)a, SIGN, (double)b))
LOGIC_F("BitAnd", "BitAnd", &) LOGIC_F("BitOr", "BitOr", |)

T1("testBitNotArg", L, L, "(ret (BitXor a -1L))", ~a) T1("testBitNotImm", L, L, "(ret (BitXor $a -1L))", ~a)
T1("testBitNotMem", L, L, "x=(BitXor @a -1L) (Store x p) (ret @a)", (M64(0) = ~(uint64_t)a, ~a))
T1("testBitNotArg32", I, I, "(ret (BitXor a -1))", ~a) T1("testBitNotImm32", I, I, "(ret (BitXor $a -1))", ~a)
T1("testBitNotMem32", I, I, "x=(BitXor @a -1) (Store x p) (ret @a)", (M32(0) = ~(uint32_t)a, ~a))
T2("testNotOnBooleanAndBranch32", I, I, I, "x=(BitXor (Equal a b) 1) (br x y z) :y (ret 1) :z (ret 2)", a != b ? 1 : 2)
T2("testBitNotOnBooleanAndBranch32", I, I, I, "x=(BitXor (Equal a b) -1) (br x y z) :y (ret 1) :z (ret 2)", ~(a == b) ? 1 : 2)

#define SHIFT(NAME, OP, A, A32, E, E32) \
    T2("test" NAME "Args", A, S, A, "(ret (" OP " a b))", E) T2("test" NAME "Imms", A, S, A, "(ret (" OP " $a $b))", E) T2("test" NAME "ArgImm", A, S, A, "(ret (" OP " a $b))", E) \
    T2("test" NAME "ImmArg", A, S, A, "(ret (" OP " $a b))", E) T2("test" NAME "MemImm", A, S, V, "(Store (" OP " @a $b) p) (ret)", M64(0) = (uint64_t)(E)) \
    T2("test" NAME "MemArg", A, S, V, "(Store (" OP " @a b) p) (ret)", M64(0) = (uint64_t)(E)) \
    T1("test" NAME "Arg32", A32, A32, "(ret (" OP " a a))", ({ int32_t b = (int32_t)a; E32; })) T2("test" NAME "Args32", A32, S, A32, "(ret (" OP " a b))", E32) \
    T2("test" NAME "Imms32", A32, S, A32, "(ret (" OP " $a $b))", E32) T2("test" NAME "ArgImm32", A32, S, A32, "(ret (" OP " a $b))", E32) \
    T2("test" NAME "ImmArg32", A32, S, A32, "(ret (" OP " $a b))", E32) T2("test" NAME "MemImm32", A32, S, V, "(Store (" OP " @a $b) p) (ret)", M32(0) = (uint32_t)(E32)) \
    T2("test" NAME "MemArg32", A32, S, V, "(Store (" OP " @a b) p) (ret)", M32(0) = (uint32_t)(E32)) \
    T2("test" NAME "ArgSExt", A, L, A, "(ret (" OP " a (Trunc b)))", E) T2("test" NAME "ArgMasked", A, S, A, "(ret (" OP " a (BitAnd b 63)))", E) \
    T2("test" NAME "ArgMasked32", A32, S, A32, "(ret (" OP " a (BitAnd b 31)))", E32)
SHIFT("Shl", "Shl", L, I, a << (b & 63), a << (b & 31))
SHIFT("SShr", "SShr", L, I, a >> (b & 63), a >> (b & 31))
SHIFT("ZShr", "ZShr", U, J, a >> (b & 63), a >> (b & 31))
SHIFT("RotR", "RotR", U, J, a >> (b & 63) | a << (-b & 63), a >> (b & 31) | a << (-b & 31))
SHIFT("RotL", "RotL", U, J, a << (b & 63) | a >> (-b & 63), a << (b & 31) | a >> (-b & 31))
#define ROT(NAME, OP, E, E32) \
    T2("test" NAME, U, S, U, "(ret (" OP " a b))", E) T2("test" NAME "#32", J, S, J, "(ret (" OP " a b))", E32) \
    T2("test" NAME "WithImmShift", U, S, U, "(ret (" OP " a $b))", E) T2("test" NAME "WithImmShift#32", J, S, J, "(ret (" OP " a $b))", E32)
ROT("RotR", "RotR", a >> (b & 63) | a << (-b & 63), a >> (b & 31) | a << (-b & 31)) ROT("RotL", "RotL", a << (b & 63) | a >> (-b & 63), a << (b & 31) | a >> (-b & 31))
#define R32(x, n) ((x) >> (n) | (x) << (32 - (n)))
#define R64(x, n) ((x) >> (n) | (x) << (64 - (n)))
#define FROM_SHIFTS(NAME, OP, SIGN) \
    T1("testRotRFromShift" NAME, J, J, "(ret (" OP " (ZShr a 7) (Shl a 25)))", R32(a, 7)) T1("testRotRFromShift" NAME "#64", U, U, "(ret (" OP " (ZShr a 23) (Shl a 41)))", R64(a, 23)) \
    T1("testRotRFromShift" NAME "Reversed", J, J, "(ret (" OP " (Shl a 25) (ZShr a 7)))", R32(a, 7)) T1("testRotRFromShift" NAME "Reversed#64", U, U, "(ret (" OP " (Shl a 1) (ZShr a 63)))", R64(a, 63)) \
    T1("testRotRFromShift" NAME "ChainSHA256Sigma1_32", J, J, "x=(" OP " (ZShr a 6) (Shl a 26)) y=(" OP " (ZShr a 11) (Shl a 21)) z=(" OP " (ZShr a 25) (Shl a 7)) (ret (BitXor (BitXor x y) z))", \
        R32(a, 6) ^ R32(a, 11) ^ R32(a, 25)) \
    T2("testShiftOrDifferentBasesNoRotate#" NAME, J, J, J, "(ret (" OP " (ZShr a 7) (Shl b 25)))", a >> 7 SIGN b << 25) \
    T1("testShiftOrMismatchedAmountsNoRotate#" NAME, J, J, "(ret (" OP " (ZShr a 7) (Shl a 24)))", a >> 7 SIGN a << 24)
FROM_SHIFTS("Or", "BitOr", |) FROM_SHIFTS("Xor", "BitXor", ^)
T1("testRotRFromShiftXorChainSHA256Sigma1_32#flat", J, J, "(ret (BitXor (BitXor (BitXor (BitXor (BitXor (ZShr a 6) (Shl a 26)) (ZShr a 11)) (Shl a 21)) (ZShr a 25)) (Shl a 7)))", R32(a, 6) ^ R32(a, 11) ^ R32(a, 25))
T1("testRotRFromShiftXorChainSHA512Sigma1_64", U, U, "(ret (BitXor (BitXor (BitXor (BitXor (BitXor (ZShr a 14) (Shl a 50)) (ZShr a 18)) (Shl a 46)) (ZShr a 41)) (Shl a 23)))", R64(a, 14) ^ R64(a, 18) ^ R64(a, 41))
T1("testRotRFromShiftXorChainSHA256sigma0_32", J, J, "(ret (BitXor (BitXor (BitXor (BitXor (ZShr a 7) (Shl a 25)) (ZShr a 18)) (Shl a 14)) (ZShr a 3)))", R32(a, 7) ^ R32(a, 18) ^ a >> 3)
T1("testRotRFromShiftXorChainSharedShiftOperand", J, J, "x=(ZShr a 7) (ret (BitXor (BitXor (BitXor x (Shl a 25)) (ZShr a 18)) x))", (a << 25) ^ a >> 18)
T2("testShlSShrArgImm", L, S, L, "(ret (SShr (Shl a $b) $b))", a << (b & 63) >> (b & 63))
T2("testShlZShrArgImm32", J, S, J, "(ret (ZShr (Shl a $b) $b))", a << (b & 31) >> (b & 31))
T3("testSShrShl32", I, S, S, I, "(ret (SShr (Shl a $c) $b))", a << (c & 31) >> (b & 31))
T3("testSShrShl64", L, S, S, L, "(ret (SShr (Shl a $c) $b))", a << (c & 63) >> (b & 63))
T3("testSShrMulConstantInt32Operand", I, L, S, L, "(ret (SShr (Mul (SExt32 a) $b) $c))", (int64_t)a * b >> (c & 63))
T3("testSShrMulConstantInt64Operand", L, L, S, L, "(ret (SShr (Mul a $b) $c))", a * b >> (c & 63))
#define SELF(NAME, OP, A, W, E) T1("test" NAME, A, A, "(ret (" OP " a a))", E) T1("test" NAME "#zext", A, A, "(ret (" OP " a (BitAnd a " W ")))", E)
SELF("LShiftSelf32", "Shl", I, "31", a << (a & 31)) SELF("RShiftSelf32", "SShr", I, "31", a >> (a & 31)) SELF("URShiftSelf32", "ZShr", J, "31", a >> (a & 31))
#define SELF64(NAME, OP, A, E) T1("test" NAME, A, A, "(ret (" OP " a (Trunc a)))", E)
SELF64("LShiftSelf64", "Shl", L, a << (a & 63)) SELF64("RShiftSelf64", "SShr", L, a >> (a & 63)) SELF64("URShiftSelf64", "ZShr", U, a >> (a & 63))
T1("testClzArg64", L, L, "(ret (Clz a))", a ? __builtin_clzll((uint64_t)a) : 64) T1("testClzMem64", L, L, "(ret (Clz @a))", a ? __builtin_clzll((uint64_t)a) : 64)
T1("testClzArg32", I, I, "(ret (Clz a))", a ? __builtin_clz((uint32_t)a) : 32) T1("testClzMem32", I, I, "(ret (Clz @a))", a ? __builtin_clz((uint32_t)a) : 32)
T1("testClzArg64#imm", L, L, "(ret (Clz $a))", a ? __builtin_clzll((uint64_t)a) : 64)

/// Fields of bits: what arm64 does in one instruction. The names on the right are the opcodes of Air.
#define FIELD(NAME, A, TEXT, ARM, E) K1("test" NAME, A, A, "(ret " TEXT ")", ARM, E)
FIELD("Ubfx32ShiftAnd", J, "(BitAnd (ZShr a 5) 0xff)", "arm:ExtractUnsignedBitfield32", a >> 5 & 0xff)
FIELD("Ubfx32AndShift", J, "(BitAnd 0xff (ZShr a 5))", "arm:ExtractUnsignedBitfield32", a >> 5 & 0xff)
FIELD("Ubfx64ShiftAnd", U, "(BitAnd (ZShr a 5) 0x3ffffffffL)", "arm:ExtractUnsignedBitfield64", a >> 5 & 0x3ffffffff)
FIELD("Ubfx64AndShift", U, "(BitAnd 0x3ffffffffL (ZShr a 5))", "arm:ExtractUnsignedBitfield64", a >> 5 & 0x3ffffffff)
FIELD("Ubfx32ArithmeticShiftAnd", I, "(BitAnd (SShr a 5) 0xff)", "arm:ExtractUnsignedBitfield32", a >> 5 & 0xff)
FIELD("Ubfx64ArithmeticShiftAnd", L, "(BitAnd (SShr a 5) 0x3ffffL)", "arm:ExtractUnsignedBitfield64", a >> 5 & 0x3ffff)
FIELD("Ubfiz32AndShiftValueMask", J, "(Shl (BitAnd a 0xff) 5)", "arm:InsertUnsignedBitfieldInZero32", (a & 0xff) << 5)
FIELD("Ubfiz32AndShiftMaskValue", J, "(Shl (BitAnd 0xff a) 5)", "arm:InsertUnsignedBitfieldInZero32", (a & 0xff) << 5)
FIELD("Ubfiz32ShiftAnd", J, "(BitAnd (Shl a 5) 0x1fe0)", "arm:InsertUnsignedBitfieldInZero32", a << 5 & 0x1fe0)
FIELD("Ubfiz32AndShift", J, "(BitAnd 0x1fe0 (Shl a 5))", "arm:InsertUnsignedBitfieldInZero32", a << 5 & 0x1fe0)
FIELD("Ubfiz64AndShiftValueMask", U, "(Shl (BitAnd a 0xffL) 40)", "arm:InsertUnsignedBitfieldInZero64", (a & 0xff) << 40)
FIELD("Ubfiz64AndShiftMaskValue", U, "(Shl (BitAnd 0xffL a) 40)", "arm:InsertUnsignedBitfieldInZero64", (a & 0xff) << 40)
FIELD("Ubfiz64ShiftAnd", U, "(BitAnd (Shl a 5) 0x1fe0L)", "arm:InsertUnsignedBitfieldInZero64", a << 5 & 0x1fe0)
FIELD("Ubfiz64AndShift", U, "(BitAnd 0x1fe0L (Shl a 5))", "arm:InsertUnsignedBitfieldInZero64", a << 5 & 0x1fe0)
#define FIELD2(NAME, A, TEXT, ARM, E) K2("test" NAME, A, A, A, "(ret " TEXT ")", ARM, E)
FIELD2("InsertBitField32", J, "(BitOr (Shl (BitAnd a 0xff) 5) (BitAnd b 0xffffe01f))", "arm:InsertBitField32", (a & 0xff) << 5 | (b & 0xffffe01f))
FIELD2("InsertBitField64", U, "(BitOr (Shl (BitAnd a 0xffL) 5) (BitAnd b 0xffffffffffffe01fL))", "arm:InsertBitField64", (a & 0xff) << 5 | (b & 0xffffffffffffe01f))
FIELD2("ExtractInsertBitfieldAtLowEnd32", J, "(BitOr (BitAnd (ZShr a 5) 0xff) (BitAnd b 0xffffff00))", "arm:ExtractInsertBitfieldAtLowEnd32", (a >> 5 & 0xff) | (b & 0xffffff00))
FIELD2("ExtractInsertBitfieldAtLowEnd64", U, "(BitOr (BitAnd (ZShr a 5) 0xffL) (BitAnd b 0xffffffffffffff00L))", "arm:ExtractInsertBitfieldAtLowEnd64", (a >> 5 & 0xff) | (b & 0xffffffffffffff00))
FIELD2("BIC32", J, "(BitAnd a (BitXor b -1))", "arm:ClearBitsWithMask32", a & ~b) FIELD2("BIC64", U, "(BitAnd a (BitXor b -1L))", "arm:ClearBitsWithMask64", a & ~b)
FIELD2("OrNot32", J, "(BitOr a (BitXor b -1))", "arm:OrNot32", a | ~b) FIELD2("OrNot64", U, "(BitOr a (BitXor b -1L))", "arm:OrNot64", a | ~b)
FIELD2("XorNot32", J, "(BitXor a (BitXor b -1))", "arm:XorNot32", a ^ ~b) FIELD2("XorNot64", U, "(BitXor a (BitXor b -1L))", "arm:XorNot64", a ^ ~b)
#define SHIFTED(NAME, OP, SIGN, WITH) \
    FIELD2(NAME WITH "LeftShift32", I, "(" OP " a (Shl b 7))", "arm:" NAME "LeftShift32", a SIGN (b << 7)) FIELD2(NAME WITH "RightShift32", I, "(" OP " a (SShr b 7))", "arm:" NAME "RightShift32", a SIGN (b >> 7)) \
    FIELD2(NAME WITH "UnsignedRightShift32", J, "(" OP " a (ZShr b 7))", "arm:" NAME "UnsignedRightShift32", a SIGN (b >> 7)) \
    FIELD2(NAME WITH "LeftShift64", L, "(" OP " a (Shl b 39))", "arm:" NAME "LeftShift64", a SIGN (b << 39)) FIELD2(NAME WITH "RightShift64", L, "(" OP " a (SShr b 39))", "arm:" NAME "RightShift64", a SIGN (b >> 39)) \
    FIELD2(NAME WITH "UnsignedRightShift64", U, "(" OP " a (ZShr b 39))", "arm:" NAME "UnsignedRightShift64", a SIGN (b >> 39))
SHIFTED("Add", "Add", +, "With") SHIFTED("Sub", "Sub", -, "With") SHIFTED("And", "BitAnd", &, "") SHIFTED("Xor", "BitXor", ^, "") SHIFTED("Or", "BitOr", |, "")
FIELD2("XorNotWithLeftShift32", I, "(BitXor a (BitXor (Shl b 7) -1))", "arm:XorNotLeftShift32", a ^ ~(b << 7)) FIELD2("XorNotWithRightShift32", I, "(BitXor a (BitXor (SShr b 7) -1))", "arm:XorNotRightShift32", a ^ ~(b >> 7))
FIELD2("XorNotWithUnsignedRightShift32", J, "(BitXor a (BitXor (ZShr b 7) -1))", "arm:XorNotUnsignedRightShift32", a ^ ~(b >> 7))
FIELD2("XorNotWithLeftShift64", L, "(BitXor a (BitXor (Shl b 7) -1L))", "arm:XorNotLeftShift64", a ^ ~(b << 7)) FIELD2("XorNotWithRightShift64", L, "(BitXor a (BitXor (SShr b 7) -1L))", "arm:XorNotRightShift64", a ^ ~(b >> 7))
FIELD2("XorNotWithUnsignedRightShift64", U, "(BitXor a (BitXor (ZShr b 7) -1L))", "arm:XorNotUnsignedRightShift64", a ^ ~(b >> 7))
FIELD("BitfieldZeroExtend32", J, "(ZShr (Shl a 16) 16)", "", a & 0xffff) FIELD("BitfieldZeroExtend64", U, "(ZShr (Shl a 32) 32)", "", a & 0xffffffff)
FIELD2("ExtractRegister32", J, "(BitOr (Shl (BitAnd a 0x7f) 25) (ZShr b 7))", "arm:ExtractRegister32", (a & 0x7f) << 25 | b >> 7)
FIELD2("ExtractRegister64", U, "(BitOr (Shl (BitAnd a 0x7fL) 57) (ZShr b 7))", "arm:ExtractRegister64", (a & 0x7f) << 57 | b >> 7)
K2("testAddZeroExtend64", U, J, U, "(ret (Add a (ZExt32 b)))", "arm:AddZeroExtend64", a + b) K2("testAddSignExtend64", L, I, L, "(ret (Add a (SExt32 b)))", "arm:AddSignExtend64", a + b)
FIELD("InsertSignedBitfieldInZero32", I, "(Shl (Sub (BitXor (BitAnd a 0x7f) 0x40) 0x40) 5)", "arm:InsertSignedBitfieldInZero32", ((a & 0x7f ^ 0x40) - 0x40) << 5)
FIELD("InsertSignedBitfieldInZero64", L, "(Shl (Sub (BitXor (BitAnd a 0x7fL) 0x40L) 0x40L) 5)", "arm:InsertSignedBitfieldInZero64", ((a & 0x7f ^ 0x40) - 0x40) << 5)
FIELD("ExtractSignedBitfield32", I, "(Sub (BitXor (BitAnd (SShr a 5) 0x7f) 0x40) 0x40)", "arm:ExtractSignedBitfield32", ((a >> 5 & 0x7f ^ 0x40) - 0x40))
FIELD("ExtractSignedBitfield64", L, "(Sub (BitXor (BitAnd (SShr a 5) 0x7fL) 0x40L) 0x40L)", "arm:ExtractSignedBitfield64", ((a >> 5 & 0x7f ^ 0x40) - 0x40))
FIELD("ExtractSignedBitfieldNonCanonical32", I, "(SShr (Shl a 12) 20)", "", a << 12 >> 20) FIELD("ExtractSignedBitfieldNonCanonical64", L, "(SShr (Shl a 12) 20)", "", a << 12 >> 20)
T2("testBitAndZeroShiftRightArgImmMask32", J, S, J, "(ret (BitAnd (ZShr a $b) 0xff))", a >> (b & 31) & 0xff) T2("testBitAndZeroShiftRightArgImmMask64", U, S, U, "(ret (BitAnd (ZShr a $b) 0xffL))", a >> (b & 63) & 0xff)
/// The address arithmetic of x64.
#define LEA(NAME, TEXT, E) K2("testX86Lea" NAME, L, L, L, "(ret " TEXT ")", "", E)
LEA("AddAddShlLeft", "(Add (Add (Shl b 2) a) 100L)", a + b * 4 + 100) LEA("AddAddShlRight", "(Add (Add a (Shl b 2)) 100L)", a + b * 4 + 100) LEA("AddAdd", "(Add (Add a b) 100L)", a + b + 100) LEA("AddShlRight", "(Add a (Shl b 2))", a + b * 4)
LEA("AddShlLeftScale1", "(Add (Shl b 0) a)", a + b) LEA("AddShlLeftScale2", "(Add (Shl b 1) a)", a + b * 2) LEA("AddShlLeftScale4", "(Add (Shl b 2) a)", a + b * 4) LEA("AddShlLeftScale8", "(Add (Shl b 3) a)", a + b * 8)
LEA("AddShlLeftScale8#16", "(Add (Shl b 4) a)", a + b * 16) LEA("AddAdd#far", "(Add (Add a b) 0x7fffffffffL)", a + b + 0x7fffffffff)
T1("testAddShl32", L, L, "(ret (Add a (Shl 1L 32)))", a + (1ll << 32)) T1("testAddShl64", L, L, "(ret (Add a (Shl 1L 64)))", a + 1) T1("testAddShl65", L, L, "(ret (Add a (Shl 1L 65)))", a + 2)
T2("testReduceStrengthReassociation", I, I, I, "(ret (Add (Add a 7) (Add b 11)))", a + b + 18) T2("testReduceStrengthReassociation#flip", I, I, I, "(ret (Add (Add 11 b) (Add 7 a)))", a + b + 18)
