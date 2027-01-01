/// Fractions and conversions, after b3/testb3_3.cpp, testb3_5.cpp and testb3_7.cpp (BSD).
#include "testb3.h"
#define SMALL "WithUselessDoubleConversion"
#define ROUND(NAME, OP, C) \
    T1("test" NAME "Arg", D, D, "(ret (" OP " a))", C(a)) T1("test" NAME "Imm", D, D, "(ret (" OP " $a))", C(a)) T1("test" NAME "Mem", D, D, "x=(" OP " @a) (Store x p) (ret x)", (MD(0) = C(a), C(a))) \
    T1("test" NAME "Arg#float", F, F, "(ret (" OP " a))", C##f(a)) T1("test" NAME "Imm#float", F, F, "(ret (" OP " $a))", C##f(a)) T1("test" NAME "Mem#float", F, F, "(ret (" OP " @a))", C##f(a)) \
    T1("test" NAME "ArgWithUselessDoubleConversion", F, F, "(ret (DoubleToFloat (" OP " (FloatToDouble a))))", (float)C((double)a)) \
    T1("test" NAME "ArgWithEffectfulDoubleConversion", F, F, "x=(" OP " (FloatToDouble a)) (Store x p +200) (ret (DoubleToFloat x))", (MD(200) = C((double)a), (float)C((double)a)))
ROUND("Abs", "Abs", fabs) ROUND("Ceil", "Ceil", ceil) ROUND("Floor", "Floor", floor) ROUND("FTrunc", "FTrunc", trunc) ROUND("Sqrt", "Sqrt", sqrt)
#define TWICE(NAME, O1, O2, E, Ef) T1("test" NAME, D, D, "(ret (" O1 " (" O2 " a)))", E) T1("test" NAME "#float", F, F, "(ret (" O1 " (" O2 " a)))", Ef)
TWICE("AbsAbsArg", "Abs", "Abs", fabs(a), fabsf(a)) TWICE("AbsNegArg", "Abs", "Neg", fabs(a), fabsf(a)) TWICE("CeilCeilArg", "Ceil", "Ceil", ceil(a), ceilf(a)) TWICE("FloorFloorArg", "Floor", "Floor", floor(a), floorf(a))
TWICE("FloorCeilArg", "Floor", "Ceil", ceil(a), ceilf(a)) TWICE("CeilFloorArg", "Ceil", "Floor", floor(a), floorf(a))
#define BITS_D(x) ((Operand){ .D = x }).L
#define OF_BITS(x) ((Operand){ .L = x }).D
#define BITS_F(x) ((Operand){ .F = x }).I
#define OF_BITS_F(x) ((Operand){ .I = x }).F
T1("testAbsBitwiseCastArg", L, D, "(ret (Abs (BitwiseCast a)))", fabs(OF_BITS(a))) T1("testAbsBitwiseCastArg#float", I, F, "(ret (Abs (BitwiseCast a)))", fabsf(OF_BITS_F(a)))
T1("testBitwiseCastAbsBitwiseCastArg", L, L, "(ret (BitwiseCast (Abs (BitwiseCast a))))", a & INT64_MAX) T1("testBitwiseCastAbsBitwiseCastArg#float", I, I, "(ret (BitwiseCast (Abs (BitwiseCast a))))", a & INT32_MAX)
T1("testCeilIToD64", L, D, "(ret (Ceil (IToD a)))", (double)a) T1("testCeilIToD32", I, D, "(ret (Ceil (IToD a)))", (double)a) T1("testFloorIToD64", L, D, "(ret (Floor (IToD a)))", (double)a) T1("testFloorIToD32", I, D, "(ret (Floor (IToD a)))", (double)a)
T1("testPurifyNaN", L, L, "(ret (BitwiseCast (PurifyNaN (BitwiseCast a))))", isnan(OF_BITS(a)) ? 0x7ff8000000000000 : a) T1("testPurifyNaN#float", I, I, "(ret (BitwiseCast (PurifyNaN (BitwiseCast a))))", isnan(OF_BITS_F(a)) ? 0x7fc00000 : a)
T0("testImpureNaN", L, "(ret (BitwiseCast (PurifyNaN (BitwiseCast 0xfff8000000000123L))))", 0x7ff8000000000000)
T1("testDoubleArgToInt64BitwiseCast", D, L, "(ret (BitwiseCast a))", BITS_D(a)) T1("testDoubleImmToInt64BitwiseCast", D, L, "(ret (BitwiseCast $a))", BITS_D(a)) T1("testTwoBitwiseCastOnDouble", D, D, "(ret (BitwiseCast (BitwiseCast a)))", a)
T1("testBitwiseCastOnDoubleInMemory", D, V, "(Store (BitwiseCast (Load:D p)) p +200) (ret)", MD(200) = a) T1("testBitwiseCastOnDoubleInMemoryIndexed", D, V, "x=(Add p (Shl 1L 3)) (Store (BitwiseCast (Load:D x +-8)) x +200) (ret)", MD(208) = a)
T1("testInt64BArgToDoubleBitwiseCast", L, D, "(ret (BitwiseCast a))", OF_BITS(a)) T1("testInt64BImmToDoubleBitwiseCast", L, D, "(ret (BitwiseCast $a))", OF_BITS(a)) T1("testTwoBitwiseCastOnInt64", L, L, "(ret (BitwiseCast (BitwiseCast a)))", a)
T1("testBitwiseCastOnInt64InMemory", L, V, "(Store (BitwiseCast @a) p +200) (ret)", M64(200) = a) T1("testBitwiseCastOnInt64InMemoryIndexed", L, V, "x=(Add p (Shl 1L 3)) (Store (BitwiseCast (Load:L x +-8)) x +200) (ret)", M64(208) = a)
T1("testFloatImmToInt32BitwiseCast", F, I, "(ret (BitwiseCast $a))", BITS_F(a)) T1("testFloatImmToInt32BitwiseCast#arg", F, I, "(ret (BitwiseCast a))", BITS_F(a)) T1("testBitwiseCastOnFloatInMemory", F, V, "(Store (BitwiseCast @a) p +200) (ret)", MF(200) = a)
T1("testInt32BArgToFloatBitwiseCast", I, F, "(ret (BitwiseCast a))", OF_BITS_F(a)) T1("testInt32BImmToFloatBitwiseCast", I, F, "(ret (BitwiseCast $a))", OF_BITS_F(a)) T1("testTwoBitwiseCastOnInt32", I, I, "(ret (BitwiseCast (BitwiseCast a)))", a)
T1("testBitwiseCastOnInt32InMemory", I, V, "(Store (BitwiseCast @a) p +200) (ret)", M32(200) = (uint32_t)a)
T1("testConvertDoubleToFloatArg", D, F, "(ret (DoubleToFloat a))", (float)a) T1("testConvertDoubleToFloatImm", D, F, "(ret (DoubleToFloat $a))", (float)a) T1("testConvertDoubleToFloatMem", D, F, "(ret (DoubleToFloat @a))", (float)a)
T1("testConvertFloatToDoubleArg", F, D, "(ret (FloatToDouble a))", a) T1("testConvertFloatToDoubleImm", F, D, "(ret (FloatToDouble $a))", a) T1("testConvertFloatToDoubleMem", F, D, "(ret (FloatToDouble @a))", a)
T1("testConvertDoubleToFloatToDouble", D, D, "(ret (FloatToDouble (DoubleToFloat a)))", (double)(float)a) T1("testConvertDoubleToFloatToDoubleToFloat", D, F, "(ret (DoubleToFloat (FloatToDouble (DoubleToFloat a))))", (float)a)
T1("testConvertDoubleToFloatEqual", D, I, "(ret (Equal a (FloatToDouble (DoubleToFloat a))))", a == (double)(float)a) T1("testLoadFloatConvertDoubleConvertFloatStoreFloat", F, V, "(Store (DoubleToFloat (FloatToDouble @a)) p +200) (ret)", MF(200) = a)
T1("testFroundArg", D, D, "(ret (FloatToDouble (DoubleToFloat a)))", (double)(float)a) T1("testFroundMem", D, D, "(ret (FloatToDouble (DoubleToFloat @a)))", (double)(float)a)
#define ITO(N, A) \
    T1("testIToD" #N "Arg", A, D, "(ret (IToD a))", (double)a) T1("testIToF" #N "Arg", A, F, "(ret (IToF a))", (float)a) T1("testIToD" #N "Mem", A, D, "(ret (IToD @a))", (double)a) \
    T1("testIToF" #N "Mem", A, F, "(ret (IToF @a))", (float)a) T1("testIToD" #N "Imm", A, D, "(ret (IToD $a))", (double)a) T1("testIToF" #N "Imm", A, F, "(ret (IToF $a))", (float)a) \
    T1("testIToDReducedToIToF" #N "Arg", A, F, "(ret (DoubleToFloat (IToD a)))", (float)(double)a)
ITO(64, L) ITO(32, I)
T1("testIToDU32Arg", J, D, "(ret (IToD (ZExt32 a)))", (double)a) T1("testIToFU32Arg", J, F, "(ret (IToF (ZExt32 a)))", (float)a)
T2("testCompareTwoFloatToDouble", F, F, I, "(ret (Equal (FloatToDouble a) (FloatToDouble b)))", a == b) T2("testCompareOneFloatToDouble", F, D, I, "(ret (Equal (FloatToDouble a) b))", (double)a == b)
T3("testCompareFloatToDoubleThroughPhi", F, F, N, I, "(br c y z) :y (ups (FloatToDouble a) r) (jump j) :z (ups 0.D r) (jump j) :j (ret (Equal (phi:D r) (FloatToDouble b)))", (c ? a : 0) == b)
T2("testDoubleToFloatThroughPhi", F, N, F, "(br b y z) :y (ups (Add (FloatToDouble a) (FloatToDouble a)) r) (jump j) :z (ups 1.5D r) (jump j) :j (ret (DoubleToFloat (phi:D r)))", b ? (float)((double)a + a) : 1.5f)
T2("testDoubleProducerPhiToFloatConversion", F, N, F, "(br b y z) :y (ups (FloatToDouble a) r) (jump j) :z (ups 1.5D r) (jump j) :j x=(phi:D r) (ret (DoubleToFloat (Add x x)))", b ? (float)((double)a + a) : 3.f)
T2("testDoubleProducerPhiToFloatConversionWithDoubleConsumer", F, N, F, "(br b y z) :y (ups (FloatToDouble a) r) (jump j) :z (ups 0.1D r) (jump j) :j x=(phi:D r) (Store x p +200) (ret (DoubleToFloat x))", (MD(200) = b ? (double)a : 0.1, (float)(b ? (double)a : 0.1)))
T3("testDoubleProducerPhiWithNonFloatConst", F, N, D, F, "(br b y z) :y (ups (FloatToDouble a) r) (jump j) :z (ups $c r) (jump j) :j x=(phi:D r) (ret (DoubleToFloat (Mul x x)))", b ? (float)((double)a * a) : (float)(c * c))
T2("testReduceFloatToDoubleValidates", F, N, F, "(br b y z) :y (ups (FloatToDouble a) r) (jump j) :z (ups (Sqrt (FloatToDouble a)) r) (jump j) :j (ret (DoubleToFloat (phi:D r)))", b ? a : (float)sqrt((double)a))
T1("testStoreDouble", D, V, "(Store a p +200) (ret)", MD(200) = a) T1("testStoreDoubleConstant", D, V, "(Store $a p +200) (ret)", MD(200) = a) T1("testStoreFloat", F, V, "(Store a p +200) (ret)", MF(200) = a)
T1("testStoreFloatConstant", F, V, "(Store $a p +200) (ret)", MF(200) = a) T1("testStoreDoubleConstantAsFloat", D, V, "(Store (DoubleToFloat $a) p +200) (ret)", MF(200) = (float)a)
T1("testReturnDouble", D, D, "(ret $a)", a) T1("testReturnFloat", F, F, "(ret $a)", a)
#define ZERO(NAME, T, SUFFIX, SET, OTHER) \
    T0("testConst" NAME "Zero", T, "(ret 0." SUFFIX ")", 0) T0("testConst" NAME "NegativeZero", T, "(ret -0." SUFFIX ")", -0.0) T1("testConst" NAME "AddZero", T, T, "(ret (Add a 0." SUFFIX "))", a + 0) \
    T1("testConst" NAME "CompareZero", T, I, "(ret (Equal a 0." SUFFIX "))", a == 0) T1("testConst" NAME "CompareZero#less", T, I, "(ret (LessThan a 0." SUFFIX "))", a < 0) \
    T2("testConst" NAME "SelectZero", T, N, T, "(ret (Select b a 0." SUFFIX "))", b ? a : 0) \
    T0("testConst" NAME "MultipleZeroUses", V, "(Store 0." SUFFIX " p +200) (Store 0." SUFFIX " p +208) (Store -0." SUFFIX " p +216) (ret)", (SET(200) = 0, SET(208) = 0, SET(216) = -0.0)) \
    T0("testConst" NAME "Move", V, "(Store 1.5" SUFFIX " p +200) (Store 0.1" SUFFIX " p +208) (Store -2." SUFFIX " p +216) (Store 31." SUFFIX " p +224) (Store 1e30" SUFFIX " p +232) (ret)", \
        (SET(200) = 1.5, SET(208) = (OTHER)0.1, SET(216) = -2, SET(224) = 31, SET(232) = (OTHER)1e30))
ZERO("Double", D, "D", MD, double) ZERO("Float", F, "F", MF, float)
#define EOU(a, b) (a == b || isnan(a) || isnan(b))
#define ORDER(T, X) \
    T2("testBranchEqualOrUnordered" X "Args", T, T, I, "(br (EqualOrUnordered a b) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 1 : 2) \
    T2("testBranchNotEqualAndOrdered" X "Args", T, T, I, "(br (Equal (EqualOrUnordered a b) 0) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 2 : 1) \
    T2("testBranchEqualOrUnordered" X "ArgImm", T, T, I, "(br (EqualOrUnordered a $b) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 1 : 2) T2("testBranchEqualOrUnordered" X "Imms", T, T, I, "(br (EqualOrUnordered $a $b) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 1 : 2) \
    T2("test" X "EqualOrUnorderedFolding", T, T, I, "(ret (EqualOrUnordered $a $b))", EOU(a, b)) T2("testFloatEqualOrUnorderedDontFold#" X, T, T, I, "(ret (EqualOrUnordered a $b))", EOU(a, b))
ORDER(D, "Double") ORDER(F, "Float")
T2("testBranchEqualOrUnorderedArgs", D, D, I, "(br (EqualOrUnordered a b) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 1 : 2) T2("testBranchNotEqualAndOrderedArgs", F, F, I, "(br (BitXor (EqualOrUnordered a b) 1) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 2 : 1)
T2("testBranchEqualOrUnorderedFloatWithUselessDoubleConversion", F, F, I, "(br (EqualOrUnordered (FloatToDouble a) (FloatToDouble b)) y z) :y (ret 1) :z (ret 2)", EOU(a, b) ? 1 : 2)
T0("testFloatEqualOrUnorderedFoldingNaN", I, "x=(Div 0.F 0.F) (ret (EqualOrUnordered x 1.F))", 1)
#define CMP_F(OP, SIGN) \
    T2("testCompareDouble#" OP, D, D, I, "(ret (" OP " a b))", a SIGN b) T2("testCompareFloat#" OP, F, F, I, "(ret (" OP " a b))", a SIGN b) T2("testDoubleLiteralComparison#" OP, D, D, I, "(ret (" OP " $a $b))", a SIGN b) \
    T2("testSelectCompareDouble#" OP, D, D, L, "(ret (Select (" OP " a b) 5L 6L))", a SIGN b ? 5 : 6) T2("testSelectCompareFloat#" OP, F, F, I, "(ret (Select (" OP " a b) 5 6))", a SIGN b ? 5 : 6) \
    T2("testSelectCompareFloatToDouble#" OP, F, F, I, "(ret (Select (" OP " (FloatToDouble a) (FloatToDouble b)) 5 6))", a SIGN b ? 5 : 6) T2("testCompareDoubleMem#" OP, D, D, I, "(ret (" OP " a @b))", a SIGN b) \
    T3("testSelectDoubleCompareDouble#" OP, D, D, D, D, "(ret (Select (" OP " a b) c a))", a SIGN b ? c : a) T3("testSelectDoubleCompareFloat#" OP, F, F, D, D, "(ret (Select (" OP " a b) c 1.5D))", a SIGN b ? c : 1.5) \
    T3("testSelectFloatCompareFloat#" OP, F, F, F, F, "(ret (Select (" OP " a b) c a))", a SIGN b ? c : a) T2("testSelectDoubleCompareDoubleWithAliasing#" OP, D, D, D, "(ret (Select (" OP " a b) b a))", a SIGN b ? b : a) \
    T2("testSelectFloatCompareFloatWithAliasing#" OP, F, F, F, "(ret (Select (" OP " a b) b a))", a SIGN b ? b : a) T2("testBranchCompareDouble#" OP, D, D, I, "(br (" OP " a b) y z) :y (ret 1) :z (ret 2)", a SIGN b ? 1 : 2) \
    T2("testBranchNotCompareDouble#" OP, D, D, I, "(br (Equal (" OP " a b) 0) y z) :y (ret 1) :z (ret 2)", a SIGN b ? 2 : 1)
CMP_F("Equal", ==) CMP_F("NotEqual", !=) CMP_F("LessThan", <) CMP_F("GreaterThan", >) CMP_F("LessEqual", <=) CMP_F("GreaterEqual", >=)
T2("testEqualDouble", D, D, I, "(ret (Equal a b))", a == b)
T3("testSelectDouble", N, D, D, D, "(ret (Select a b c))", a ? b : c) T3("testSelectDoubleTest", I, D, D, D, "(ret (Select (BitAnd a 255) b c))", a & 255 ? b : c)
#define DIAMOND(NAME, T, THEN, E) T3("testFloatingPointDiamondToSelect" NAME, T, T, N, T, "(br c y z) :y (ups a r) (jump j) :z (ups " THEN " r) (jump j) :j (ret (phi r))", c ? a : E)
DIAMOND("Double", D, "b", b) DIAMOND("Float", F, "b", b) DIAMOND("SameValue", D, "a", a) DIAMOND("Rejected", D, "(Div a b)", a / b)
T2("testInt32ToDoublePartialRegisterStall", I, D, D, "(ups 0.D s) (ups 30 n) (jump l) :l s=(phi:D s) n=(phi:I n) t=(Add s (IToD a)) (ups t s) (ups (Sub n 1) n) (br n l e) :e (ret (Add t b))", ({ double s = 0; for (int n = 31; n--;) s += a; s + b; }))
T2("testInt32ToDoublePartialRegisterWithoutStall", I, D, D, "(ret (Add (Mul b (IToD a)) (IToD (Add a 1))))", b * a + (double)(int32_t)(a + 1))
T1("testPowDoubleByIntegerLoop", D, D, "(ups 1.D s) (ups 9 n) (ups a x) (jump l) :l s=(phi:D s) n=(phi:I n) x=(phi:D x) (br (BitAnd n 1) o v) :o (ups (Mul s x) t) (jump w) :v (ups s t) (jump w) :w t=(phi:D t) (ups t s) (ups (Mul x x) x) k=(ZShr n 1) (ups k n) (br k l e) :e (ret t)", \
    ({ double s = 1, x = a; for (int n = 9; n; n >>= 1, x *= x) if (n & 1) s *= x; s; }))
T1("testInt52RoundTripUnary", I, L, "x=(IToD a) (ret (BitwiseCast (IToD (Add (SExt32 a) 1L))))", BITS_D((double)((int64_t)a + 1)))
