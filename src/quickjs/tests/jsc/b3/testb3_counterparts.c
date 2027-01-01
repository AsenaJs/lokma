#include "testb3.h"

K3("testTernarySubInstructionSelection#counterpart", U, U, U, U, "(ret (Sub a (Mul b c)))", "arm:MultiplySub64", a - b * c)
K2("testTernarySubInstructionSelection#counterpartShift", U, U, U, "(ret (Sub a (Shl b 3)))", "arm:SubLeftShift64", a - (b << 3))
T1("testPhiFoldDeadLoopWithStalePredecessor#counterpart", I, I,
    "(ups a val) (br 0 dead done) :dead x=(phi:I val) (ups x val) (br x dead done) :done (ret a)", a)
T1("testResetReachabilityDanglingReference#counterpart", I, I,
    "(ups a unused) (ret a) :dead (ret (phi:I unused))", a)
T1("testReduceStrengthCheckBottomUseInAnotherBlock#counterpart", I, I,
    "(check 1 71 a!c) y=(Add a 1) (jump next) :next (ret (Mul y 3))", (X(0) = (uint32_t)a, 71))
T1("testTouchAllBottomTupleValue#counterpart", U, U,
    "x=(bottomTuple) (Store (first x) p +128) (Store (second x) p +136) (ret a)", (M64(128) = M64(136) = 0, a))

T2("testCallPairResult#counterpart", U, U, U,
    "x=(call pair a b) (ret (Sub (first x) (second x)))", a + 3 - (b ^ a))
T2("testCallPairResultRare#counterpart", U, U, U,
    "(br (Equal a 0L) fast ~slow) :fast (ret b) :slow x=(call pair a b) (ret (Sub (second x) (first x)))", a ? (b ^ a) - (a + 3) : b)
#define MOVE_BYTES "(Select b (Shl (Add (BitAnd a 3L) 1L) 3) (BitAnd a 504L))"
#define EXPECTED_BYTES (b ? ((a & 3) + 1) * 8 : a & 504)
T2("testGCSafeMemoryMove#counterpartForward", U, N, V,
    "(GCSafeMemoryMove (Add p 128L) (Add p 136L) " MOVE_BYTES ") (ret)", memmove(wanted + 128, wanted + 136, EXPECTED_BYTES))
T2("testGCSafeMemoryMove#counterpartBackward", U, N, V,
    "(GCSafeMemoryMove (Add p 136L) (Add p 128L) " MOVE_BYTES ") (ret)", memmove(wanted + 136, wanted + 128, EXPECTED_BYTES))

#define ENTRIES(name, body, first, second) \
    T1("testEntrySwitch" name "#counterpart0", I, I, "(entry 0) " body, first) \
    T1("testEntrySwitch" name "#counterpart1", I, I, "(entry 1) " body, second)
ENTRIES("Simple", "(entrySwitch left right) :left (ret 11) :right (ret 29)", 11, 29)
ENTRIES("NoEntrySwitch", "(ret (Sub a 5))", a - 5, a - 5)
ENTRIES("WithCommonPaths",
    "(entrySwitch left right) :left (ups 13 r) (jump join) :right (ups 31 r) (jump join) :join (ret (Add a (phi:I r)))", a + 13, a + 31)
ENTRIES("WithCommonPathsAndNonTrivialEntrypoint",
    "(br a yes no) :yes (ups 7 r) (jump join) :no (ups 19 r) (jump join) :join x=(phi:I r) (entrySwitch left ~right) "
    ":left (ret (Add a x)) :right (ret (Sub a x))", a + (a ? 7 : 19), a - (a ? 7 : 19))
ENTRIES("Loop",
    "(ups 3 n) (ups a acc) (jump head) :head i=(phi:I n) x=(phi:I acc) (entrySwitch left right) "
    ":left (ups (Add x 2) acc) (jump tail) :right (ups (Sub x 3) acc) (jump tail) "
    ":tail j=(Sub i 1) (ups j n) (br j head done) :done (ret x)", a + 4, a - 6)

T2("testPinRegisters#counterpart", U, U, U,
    "(pin) (writePin a) x=(pp:L b!r a!r pure) (ret (Sub x (readPin)))", a + b)
#define PIN_LOOP "(pin) (writePin a) (ups 4 n) (jump head) :head i=(phi:I n) "
#define PIN_END " j=(Sub i 1) (ups j n) (br j head done) :done "
#define SUM_PIN_READS(body) "(ups 0L total) " PIN_LOOP "sum=(phi:L total) " body " next=(Add sum x) (ups next total)" PIN_END "(ret next)"
T1("testLICMPureWritesPinned#counterpart", U, U,
    SUM_PIN_READS("x=(readPin) (writePin 17L)"), a + 51)
T1("testLICMReadsPinned#counterpart", U, U,
    PIN_LOOP "x=(readPin) (writePin (Add x 2L))" PIN_END "(ret x)", a + 6)
T1("testLICMWritesPinned#counterpart", U, U,
    PIN_LOOP "(writePin a) x=(readPin) (writePin (ZExt32 i))" PIN_END "(ret x)", a)
T1("testLICMReadsPinnedWritesPinned#counterpart", U, U,
    SUM_PIN_READS("x=(swapPin 37L)"), a + 111)

T1("testReportUsedRegistersLateUseFollowedByEarlyDefDoesNotMarkUseAsDead#counterpart", U, U,
    "x=(pp:L a!A0 report) y=(pp:L x!r early:0) (ret y)", a)
T2("testForcedSpillCalleeOnStack#counterpart", U, U, U,
    "target=(pp:L (addTarget)!r >r) (clobberGP) (ret (indirectAdd target a b))", a + b)
T1("testOverrideFramePointer#counterpart", U, U,
    "(pin) (writePin fp) x=(overrideFP a) (ret x)", a)
