/// Sums, products, quotients and negation, after b3/testb3_2.cpp (BSD).
#include "testb3.h"

T0("test42", I, "(ret 42)", 42)
T0("testLoad42", I, "(Store 42 p +200) (ret (Load:I p +200))", (M32(200) = 42, 42))
T0("testLoadAcq42", I, "(Store 42 p +200) (ret (Load:I p +200 acq))", (M32(200) = 42, 42))
T1("testArg", L, L, "(ret a)", a)
T1("testReturnConst64", L, L, "(ret $a)", a)
T0("testReturnVoid", V, "(ret)", 0)

/// Two operands in each of their forms: a whole number.
#define WHOLE(NAME, OP, E) \
    T1("test" NAME "Arg", L, L, "(ret (" OP " a a))", ({ int64_t b = a; E; })) \
    T2("test" NAME "Args", L, L, L, "(ret (" OP " a b))", E) \
    T2("test" NAME "ArgImm", L, L, L, "(ret (" OP " a $b))", E) \
    T2("test" NAME "ImmArg", L, L, L, "(ret (" OP " $a b))", E) \
    T2("test" NAME "Imms", L, L, L, "(ret (" OP " $a $b))", E) \
    T2("test" NAME "ArgMem", L, L, L, "x=(" OP " a @b) (Store x p +8) (ret @b)", (M64(8) = (uint64_t)(E), (int64_t)M64(8))) \
    T2("test" NAME "MemArg", L, L, L, "x=(" OP " @a b) (Store x p) (ret @a)", (M64(0) = (uint64_t)(E), (int64_t)M64(0))) \
    T2("test" NAME "ImmMem", L, L, L, "x=(" OP " $a @b) (Store x p +8) (ret @b)", (M64(8) = (uint64_t)(E), (int64_t)M64(8))) \
    T2("test" NAME "MemImm", L, L, L, "x=(" OP " @a $b) (Store x p) (ret @a)", (M64(0) = (uint64_t)(E), (int64_t)M64(0))) \
    T1("test" NAME "Arg32", I, I, "(ret (" OP " a a))", ({ int32_t b = a; E; })) \
    T2("test" NAME "Args32", I, I, I, "(ret (" OP " a b))", E) \
    T2("test" NAME "ArgImm32", I, I, I, "(ret (" OP " a $b))", E) \
    T2("test" NAME "ImmArg32", I, I, I, "(ret (" OP " $a b))", E) \
    T2("test" NAME "Imms32", I, I, I, "(ret (" OP " $a $b))", E) \
    T2("test" NAME "ArgMem32", I, I, I, "x=(" OP " a @b) (Store x p +8) (ret @b)", (M32(8) = (uint32_t)(E), (int32_t)M32(8))) \
    T2("test" NAME "MemArg32", I, I, I, "x=(" OP " @a b) (Store x p) (ret @a)", (M32(0) = (uint32_t)(E), (int32_t)M32(0))) \
    T2("test" NAME "ImmMem32", I, I, I, "x=(" OP " $a @b) (Store x p +8) (ret @b)", (M32(8) = (uint32_t)(E), (int32_t)M32(8))) \
    T2("test" NAME "MemImm32", I, I, I, "x=(" OP " @a $b) (Store x p) (ret @a)", (M32(0) = (uint32_t)(E), (int32_t)M32(0)))
WHOLE("Add", "Add", a + b)
WHOLE("Sub", "Sub", a - b)
WHOLE("Mul", "Mul", a * b)

#define FRACTIONS(NAME, OP, E32, E) \
    T1("test" NAME "ArgDouble", D, D, "(ret (" OP " a a))", ({ double b = a; E; })) \
    T2("test" NAME "ArgsDouble", D, D, D, "(ret (" OP " a b))", E) \
    T2("test" NAME "ArgImmDouble", D, D, D, "(ret (" OP " a $b))", E) \
    T2("test" NAME "ImmArgDouble", D, D, D, "(ret (" OP " $a b))", E) \
    T2("test" NAME "ImmsDouble", D, D, D, "(ret (" OP " $a $b))", E) \
    T2("test" NAME "ArgMemDouble", D, D, D, "(ret (" OP " a @b))", E) \
    T2("test" NAME "MemArgDouble", D, D, D, "(ret (" OP " @a b))", E) \
    T1("test" NAME "ArgFloat", F, F, "(ret (" OP " a a))", ({ float b = a; E32; })) \
    T2("test" NAME "ArgsFloat", F, F, F, "(ret (" OP " a b))", E32) \
    T2("test" NAME "FPRArgsFloat", G, G, F, "(ret (" OP " a b))", E32) \
    T2("test" NAME "ArgImmFloat", F, F, F, "(ret (" OP " a $b))", E32) \
    T2("test" NAME "ImmArgFloat", F, F, F, "(ret (" OP " $a b))", E32) \
    T2("test" NAME "ImmsFloat", F, F, F, "(ret (" OP " $a $b))", E32) \
    T2("test" NAME "ArgMemFloat", F, F, F, "(ret (" OP " a @b))", E32) \
    T2("test" NAME "MemArgFloat", F, F, F, "(ret (" OP " @a b))", E32) \
    T1("test" NAME "ArgFloatWithUselessDoubleConversion", F, F, "x=(FloatToDouble a) (ret (DoubleToFloat (" OP " x x)))", ({ double b = a; (float)(double)(E); })) \
    T2("test" NAME "ArgsFloatWithUselessDoubleConversion", F, F, F, "(ret (DoubleToFloat (" OP " (FloatToDouble a) (FloatToDouble b))))", ({ double x = a, y = b; double a = x, b = y; (float)(E); })) \
    T2("test" NAME "ArgsFloatWithEffectfulDoubleConversion", F, F, F, "x=(" OP " (FloatToDouble a) (FloatToDouble b)) (Store x p +200) (ret (DoubleToFloat x))", \
        ({ double x = a, y = b; double a = x, b = y; MD(200) = E; (float)(E); }))
FRACTIONS("Add", "Add", a + b, a + b)
FRACTIONS("Sub", "Sub", a - b, a - b)
FRACTIONS("Mul", "Mul", a * b, a * b)
FRACTIONS("Div", "Div", a / b, a / b)
FRACTIONS("Mod", "Mod", (float)fmod(a, b), fmod(a, b))

T2("testAddNeg1", L, L, L, "(ret (Add (Neg a) b))", b - a)
T2("testAddNeg2", L, L, L, "(ret (Add a (Neg b)))", a - b)
T1("testAddArgZeroImmZDef", L, L, "(ret (Add (ZExt32 (Trunc a)) 0L))", (int64_t)(uint32_t)a)
T1("testAddLoadTwice", I, I, "x=@a (ret (Add x (Add x a)))", 3 * a)
T1("testAddLoadTwice#fold", I, I, "x=(Add @a a) (Store x p +200) (ret (Add x @a))", (M32(200) = (uint32_t)(a + a), 3 * a))
T3("testAddMulMulArgs", L, L, L, L, "(ret (Add (Mul a b) (Mul a c)))", a * b + a * c)
T3("testSubMulMulArgs", L, L, L, L, "(ret (Sub (Mul a b) (Mul a c)))", a * b - a * c)
T1("testAddTreeArg32", I, I, "x=(Add a a) y=(Add x x) (ret (Add y (Add y a)))", 9 * a)
T1("testMulTreeArg32", I, I, "x=(Mul a a) y=(Mul x x) (ret (Mul y (Mul y a)))", a * a * a * a * a * a * a * a * a)
T1("testMulArgStore", I, I, "x=(Mul a a) (Store x p +200) (Store a p +204) (ret x)", (M32(200) = (uint32_t)(a * a), M32(204) = (uint32_t)a, a * a))
T1("testMulAddArg", I, I, "(ret (Add (Mul a a) a))", a * a + a)
T2("testMulArgNegArg", L, L, L, "(ret (Mul a (Neg b)))", -(a * b))
T2("testMulNegArgArg", L, L, L, "(ret (Mul (Neg a) b))", -(a * b))
T2("testNegMulArgImm", L, L, L, "(ret (Neg (Mul a $b)))", -(a * b))
T2("testMulArgs32SignExtend", I, I, L, "(ret (Mul (SExt32 a) (SExt32 b)))", (int64_t)a * b)
T2("testMulArgs32ZeroExtend", J, J, U, "(ret (Mul (ZExt32 a) (ZExt32 b)))", (uint64_t)a * b)
T2("testMulImm32SignExtend", I, I, L, "(ret (Mul (SExt32 $a) (SExt32 b)))", (int64_t)a * b)
T1("testMulLoadTwice", I, I, "x=@a (ret (Mul x (Mul x a)))", a * a * a)
T3("testMulAddArgsLeft", L, L, L, L, "(ret (Add (Mul a b) c))", a * b + c)
T3("testMulAddArgsRight", L, L, L, L, "(ret (Add a (Mul b c)))", a + b * c)
T3("testMulAddArgsLeft32", I, I, I, I, "(ret (Add (Mul a b) c))", a * b + c)
T3("testMulAddArgsRight32", I, I, I, I, "(ret (Add a (Mul b c)))", a + b * c)
T3("testMulAddSignExtend32ArgsLeft", I, I, L, L, "(ret (Add (Mul (SExt32 a) (SExt32 b)) c))", (int64_t)a * b + c)
T3("testMulAddSignExtend32ArgsRight", L, I, I, L, "(ret (Add a (Mul (SExt32 b) (SExt32 c))))", a + (int64_t)b * c)
T3("testMulAddZeroExtend32ArgsLeft", J, J, U, U, "(ret (Add (Mul (ZExt32 a) (ZExt32 b)) c))", (uint64_t)a * b + c)
T3("testMulAddZeroExtend32ArgsRight", U, J, J, U, "(ret (Add a (Mul (ZExt32 b) (ZExt32 c))))", a + (uint64_t)b * c)
T3("testMulSubArgsLeft", L, L, L, L, "(ret (Sub (Mul a b) c))", a * b - c)
T3("testMulSubArgsRight", L, L, L, L, "(ret (Sub a (Mul b c)))", a - b * c)
T3("testMulSubArgsLeft32", I, I, I, I, "(ret (Sub (Mul a b) c))", a * b - c)
T3("testMulSubArgsRight32", I, I, I, I, "(ret (Sub a (Mul b c)))", a - b * c)
T3("testMulSubSignExtend32", L, I, I, L, "(ret (Sub a (Mul (SExt32 b) (SExt32 c))))", a - (int64_t)b * c)
T3("testMulSubZeroExtend32", U, J, J, U, "(ret (Sub a (Mul (ZExt32 b) (ZExt32 c))))", a - (uint64_t)b * c)
T2("testMulNegArgs", L, L, L, "(ret (Neg (Mul a b)))", -(a * b))
T2("testMulNegArgs32", I, I, I, "(ret (Neg (Mul a b)))", -(a * b))
T2("testMulNegSignExtend32", I, I, L, "(ret (Neg (Mul (SExt32 a) (SExt32 b))))", -((int64_t)a * b))
T2("testMulNegZeroExtend32", J, J, U, "(ret (Neg (Mul (ZExt32 a) (ZExt32 b))))", -((uint64_t)a * b))
T2("testMulNegArgsDouble", D, D, D, "(ret (Neg (Mul a b)))", -(a * b))
T2("testMulNegArgsFloat", F, F, F, "(ret (Neg (Mul a b)))", -(a * b))
T2("testMulNegOperandFP", D, D, D, "(ret (Mul (Neg a) b))", -a * b)
T2("testMulNegOperandFP#right", D, D, D, "(ret (Mul a (Neg b)))", a * -b)
T2("testMulNegArgArgDouble", D, D, D, "(ret (Mul (Neg a) b))", -(a * b))
T2("testMulArgNegArgDouble", D, D, D, "(ret (Mul a (Neg b)))", -(a * b))
T2("testMulNegArgArgFloat", F, F, F, "(ret (Mul (Neg a) b))", -(a * b))
T2("testMulArgNegArgFloat", F, F, F, "(ret (Mul a (Neg b)))", -(a * b))
T2("testMulNegArgArgInt32", I, I, I, "(ret (Mul (Neg a) b))", -(a * b))
T2("testMulNegNegArgsDouble", D, D, D, "(ret (Mul (Neg a) (Neg b)))", a * b)
T2("testMulNegArgArgDoubleMultiUse", D, D, D, "x=(Neg a) (Store x p +200) (ret (Mul x b))", (MD(200) = -a, -(a * b)))
T3("testMulNegArgArgDoubleAcrossBlocks", D, D, N, D, "x=(Neg a) (br c y z) :y (ret (Mul x b)) :z (ret x)", c ? -a * b : -a)
#define BY(NAME, OP, N, E) T1("test" NAME, D, D, "(ret (" OP " a " N "D))", a E) T1("test" NAME "#folded", D, D, "(ret (" OP " $a " N "D))", a E)
#define BYF(NAME, OP, N, E) T1("test" NAME, F, F, "(ret (" OP " a " N "F))", a E) T1("test" NAME "#folded", F, F, "(ret (" OP " $a " N "F))", a E)
BY("MulDoubleByTwo", "Mul", "2.", * 2.) BYF("MulFloatByTwo", "Mul", "2.", * 2.f)
BY("MulDoubleByNegOne", "Mul", "-1.", * -1.) BYF("MulFloatByNegOne", "Mul", "-1.", * -1.f)
BY("MulDoubleByNegTwo", "Mul", "-2.", * -2.) BYF("MulFloatByNegTwo", "Mul", "-2.", * -2.f)
BY("DivDoubleByNegOne", "Div", "-1.", / -1.) BYF("DivFloatByNegOne", "Div", "-1.", / -1.f)
BY("DivDoubleByPowerOfTwo", "Div", "8.", / 8.) BYF("DivFloatByPowerOfTwo", "Div", "8.", / 8.f)
BY("DivDoubleByPowerOfTwo#small", "Div", "0.25", / 0.25) BY("DivDoubleByPowerOfTwo#other", "Div", "3.", / 3.)
BY("ReduceStrengthMulDoubleByTwo", "Mul", "2.", * 2.) BYF("ReduceStrengthMulFloatByTwo", "Mul", "2.", * 2.f)
BY("ReduceStrengthMulDoubleByNegOne", "Mul", "-1.", * -1.) BYF("ReduceStrengthMulFloatByNegOne", "Mul", "-1.", * -1.f)
BY("ReduceStrengthMulDoubleByNegTwo", "Mul", "-2.", * -2.) BYF("ReduceStrengthMulFloatByNegTwo", "Mul", "-2.", * -2.f)
BY("ReduceStrengthDivDoubleByNegOne", "Div", "-1.", / -1.) BYF("ReduceStrengthDivFloatByNegOne", "Div", "-1.", / -1.f)
BY("ReduceStrengthDivDoubleByTwo", "Div", "2.", / 2.) BYF("ReduceStrengthDivFloatByTwo", "Div", "2.", / 2.f)
BY("ReduceStrengthDivDoubleByFour", "Div", "4.", / 4.) BYF("ReduceStrengthDivFloatByFour", "Div", "4.", / 4.f)
BY("ReduceStrengthDivDoubleByNegTwo", "Div", "-2.", / -2.) BYF("ReduceStrengthDivFloatByNegTwo", "Div", "-2.", / -2.f)

/// A quotient that has no answer is not asked for, except where the opcode is chill.
#define QUOTIENT(NAME, S, A, OP, E) \
    T2("test" NAME "Args" S, A, A, A, "(ret (" OP " a b))", E) \
    T2("test" NAME "ArgImm" S, A, A, A, "(ret (" OP " a $b))", E) \
    T2("test" NAME "ImmArg" S, A, A, A, "(ret (" OP " $a b))", E) \
    T2("test" NAME "Imms" S, A, A, A, "(ret (" OP " $a $b))", E) \
    T1("test" NAME "Arg" S, A, A, "(ret (" OP " a a))", ({ C_##A b = a; E; })) \
    T2("test" NAME "MemMem" S, A, A, A, "(ret (" OP " @a @b))", E)
#define IS_BAD(MIN) (!b || (b == -1 && a == MIN))
QUOTIENT("UDiv", "Int32", J, "UDiv", b ? a / b : NOT_ASKED)
QUOTIENT("UDiv", "Int64", U, "UDiv", b ? a / b : NOT_ASKED)
QUOTIENT("UMod", "Int32", J, "UMod", b ? a % b : NOT_ASKED)
QUOTIENT("UMod", "Int64", U, "UMod", b ? a % b : NOT_ASKED)
QUOTIENT("Div", "32", I, "Div", IS_BAD(INT32_MIN) ? NOT_ASKED : a / b)
QUOTIENT("Div", "64", L, "Div", IS_BAD(INT64_MIN) ? NOT_ASKED : a / b)
QUOTIENT("Mod", "32", I, "Mod", IS_BAD(INT32_MIN) ? NOT_ASKED : a % b)
QUOTIENT("Mod", "", L, "Mod", IS_BAD(INT64_MIN) ? NOT_ASKED : a % b)
QUOTIENT("ChillDiv", "32", I, "chill:Div", !b ? 0 : b == -1 ? -a : a / b)
QUOTIENT("ChillDiv", "64", L, "chill:Div", !b ? 0 : b == -1 ? -a : a / b)
QUOTIENT("ChillMod", "32", I, "chill:Mod", !b || b == -1 ? 0 : a % b)
QUOTIENT("ChillMod", "", L, "chill:Mod", !b || b == -1 ? 0 : a % b)
T2("testChillDiv", I, I, I, "(ret (chill:Div a b))", !b ? 0 : b == -1 ? -a : a / b)
T2("testChillDiv64", L, L, L, "(ret (chill:Div a b))", !b ? 0 : b == -1 ? -a : a / b)
T4("testChillDivTwice", I, I, I, I, I, "(ret (Add (chill:Div a b) (chill:Div c d)))", (!b ? 0 : b == -1 ? -a : a / b) + (!d ? 0 : d == -1 ? -c : c / d))
#define BY_CONSTANT(NAME, N) \
    T1("testUDivByConstantInt32" NAME "#" #N, J, J, "(ret (UDiv a " #N "))", a / N##u) T1("testUModByConstantInt32#" #N, J, J, "(ret (UMod a " #N "))", a % N##u) \
    T1("testDivByConstantInt32#" #N, I, I, "(ret (Div a " #N "))", (int32_t)N##u == -1 && a == INT32_MIN ? NOT_ASKED : a / (int32_t)N##u) \
    T1("testDivByConstantInt64#" #N, L, L, "(ret (Div a " #N "L))", a / (int64_t)N##u) T1("testModByConstantInt32#" #N, I, I, "(ret (Mod a " #N "))", (int32_t)N##u == -1 ? NOT_ASKED : a % (int32_t)N##u)
T2("testUDivByConstantInt32", J, J, J, "(ret (UDiv a $b))", b ? a / b : NOT_ASKED)
BY_CONSTANT("PowerOf2", 1) BY_CONSTANT("PowerOf2", 2) BY_CONSTANT("PowerOf2", 1024) BY_CONSTANT("PowerOf2", 0x80000000)
BY_CONSTANT("NonPowerOf2", 3) BY_CONSTANT("NonPowerOf2", 5) BY_CONSTANT("NonPowerOf2", 10) BY_CONSTANT("NonPowerOf2", 641)
BY_CONSTANT("EvenDivisors", 6) BY_CONSTANT("EvenDivisors", 14) BY_CONSTANT("EvenDivisors", 100) BY_CONSTANT("EvenDivisors", 1000000)
BY_CONSTANT("EdgeCases", 0x7fffffff) BY_CONSTANT("EdgeCases", 0x80000001) BY_CONSTANT("EdgeCases", 0xfffffffe) BY_CONSTANT("EdgeCases", 0xffffffff)
BY_CONSTANT("With33BitMagic", 7) BY_CONSTANT("With33BitMagic", 19) BY_CONSTANT("With33BitMagic", 21) BY_CONSTANT("With33BitMagic", 27)

T2("testSubNeg", L, L, L, "(ret (Sub a (Neg b)))", a + b)
T2("testNegSub", L, L, L, "(ret (Neg (Sub a b)))", b - a)
T1("testNegValueSubOne", L, L, "(ret (Sub (Neg a) 1L))", -a - 1)
T1("testNegValueSubOne32", I, I, "(ret (Sub (Neg a) 1))", -a - 1)
T3("testSubSub", L, L, L, L, "(ret (Sub (Sub a b) c))", a - b - c)
T3("testSubSub2", L, L, L, L, "(ret (Sub c (Sub a b)))", c - (a - b))
T3("testSubAdd", L, L, L, L, "(ret (Sub (Add a b) c))", a + b - c)
T2("testSubFirstNeg", L, L, L, "(ret (Sub (Neg a) b))", -a - b)
T2("testSubArgs32ZeroExtend", I, I, L, "(ret (ZExt32 (Sub a b)))", (int64_t)(uint32_t)(a - b))
T1("testNegDouble", D, D, "(ret (Neg a))", -a)
T1("testNegFloat", F, F, "(ret (Neg a))", -a)
T1("testNegFloatWithUselessDoubleConversion", F, F, "(ret (DoubleToFloat (Neg (FloatToDouble a))))", -a)
T1("testNeg32", I, I, "(ret (Neg a))", -a)
T1("testNegPtr", L, L, "(ret (Neg a))", -a)
T1("testAdd1", I, I, "(ret (Add a 1))", a + 1)
T1("testAdd1Ptr", L, L, "(ret (Add a 1L))", a + 1)
T1("testAdd1Uncommuted", I, I, "(ret (Add 1 a))", a + 1)
#define MINMAX(OP, C) \
    T2("test" OP, D, D, D, "(ret (" OP " a b))", isnan(a) || isnan(b) ? NAN : C) T2("test" OP "#imm", D, D, D, "(ret (" OP " a $b))", isnan(a) || isnan(b) ? NAN : C) \
    T2("test" OP "#imms", D, D, D, "(ret (" OP " $a $b))", isnan(a) || isnan(b) ? NAN : C) T1("test" OP "#same", D, D, "(ret (" OP " a a))", a) \
    T2("testFloat" OP, F, F, F, "(ret (" OP " a b))", isnan(a) || isnan(b) ? NAN : C) T2("testFloat" OP "#imm", F, F, F, "(ret (" OP " $a b))", isnan(a) || isnan(b) ? NAN : C) \
    T2("testFloat" OP "#mem", F, F, F, "(ret (" OP " @a @b))", isnan(a) || isnan(b) ? NAN : C)
MINMAX("FMax", a == b ? (signbit(a) ? b : a) : a > b ? a : b)
MINMAX("FMin", a == b ? (signbit(a) ? a : b) : a < b ? a : b)
T3("testFMaxMin", D, D, D, D, "(ret (FMax (FMin a b) c))", ({ double x = a == b ? (signbit(a) ? a : b) : a < b ? a : b; isnan(a) || isnan(b) || isnan(c) ? NAN : x == c ? (signbit(x) ? c : x) : x > c ? x : c; }))
T3("testDoubleMaxMin", D, D, D, D, "(ret (FMin (FMax a b) c))", ({ double x = a == b ? (signbit(a) ? b : a) : a > b ? a : b; isnan(a) || isnan(b) || isnan(c) ? NAN : x == c ? (signbit(x) ? x : c) : x < c ? x : c; }))
T3("testFloatMaxMin", F, F, F, F, "(ret (FMin (FMax a b) c))", ({ float x = a == b ? (signbit(a) ? b : a) : a > b ? a : b; isnan(a) || isnan(b) || isnan(c) ? NAN : x == c ? (signbit(x) ? x : c) : x < c ? x : c; }))
#define HIGH(T, U_, S, N) T2("testMulHigh" #N, T, T, T, "(ret (MulHigh a b))", (C_##T)((S)a * b >> N)) T2("testMulHigh" #N "#imm", T, T, T, "(ret (MulHigh a $b))", (C_##T)((S)a * b >> N)) \
    T2("testUMulHigh" #N, U_, U_, U_, "(ret (UMulHigh a b))", (C_##U_)((unsigned S)a * b >> N)) T2("testUMulHigh" #N "#imms", U_, U_, U_, "(ret (UMulHigh $a $b))", (C_##U_)((unsigned S)a * b >> N))
HIGH(L, U, __int128, 64) HIGH(I, J, long long, 32)
