#ifndef LOKMA_TESTB3_H
#define LOKMA_TESTB3_H
/// The tests of B3 (part 5.P2), after JavaScriptCore's b3/testb3_1.cpp to testb3_8.cpp (BSD): what each test asks, in a notation of our own. A row is a name, the letters of its arguments and of
/// its result, a procedure as text, and the answer in C. C is the judge: neither the interpreter of B3 nor a phase has a say in what is right.
///
/// Letters: L int64, U uint64, I int32, J uint32, S int32 that is a distance of a shift, N 0 or 1, D double, F float (its bits in a general register), G float (from a double register), V nothing.
///
/// The text. `a` to `f` are the arguments, `$a` is a constant with the value of the argument (one procedure for each value), `@a` a load of it from memory.
///   42 42L 1.5D 1.5F    constants. `m` is the address of the memory as a constant, `p` as an argument, `fp` the frame pointer.
///   x=(Op child ...)    gives a value a name. `Op:T` names the type where the children do not say it. `chill:Op`, `trap:Op`.
///   (Load:I base +8 r8-12 acq fixed)   offset, range of the heap, fence, immutable. Stores and atomics alike: `w1` `w2` is the width of an atomic.
///   :name               the next block. (jump b) (br x b c) (switch x 1:b 2:c rest) (ret x) (ret) (oops). `~b`: rare.
///   (ups x phi) (phi:T phi) (set v x) (get:T v)
///   (check x K operand ...), (CheckAdd a b K operand ...): an exit writes its operands into X(0), X(1), ... and gives K back.
///   (call name child ...) (pure name child ...): a function of testb3.c.
///   (pp:T operand ... >wish early:N late:N s:N pure): a patchpoint, the sum of (i + 1) * operand i. (ppj operand b c): a terminal one that jumps to b when its operand is 0.
///   (slot N): a place on the stack. (fence) (tuple a b): a patchpoint with two results, (first x) (second x).
/// Behind an operand of a stackmap: !w warm, !c cold, !l late and cold, !r a register, !R a late one, !k a register that is spoiled, !0 to !5 this register, !A0 to !A5 this one late, !s8 a place for
/// an argument on the stack. The same behind `>` for a result, and !e for an early one.
///
/// Memory: 2048 bytes. Argument i lies at 8 * i. X(i) lies at 1024 + 8 * i. The rest holds a pattern.
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <limits.h>

typedef union Operand { int64_t L; uint64_t U; int32_t I; uint32_t J; int32_t S; int32_t N; double D; float F; float G; uint64_t bits; } Operand;
typedef uint64_t Want(const Operand *v);
typedef struct Case { const char *name, *signature; char result; const char *text; Want *want; const char *checks; } Case;
void addCase(Case c);

extern uint8_t *wanted;
extern bool isNotAsked;
#define NOT_ASKED (isNotAsked = true, 0)
#define AT(T, at) (*(T *)(void *)(wanted + (at)))
#define M8(at) AT(uint8_t, at)
#define M16(at) AT(uint16_t, at)
#define M32(at) AT(uint32_t, at)
#define M64(at) AT(uint64_t, at)
#define MF(at) AT(float, at)
#define MD(at) AT(double, at)
#define X(i) M64(1024 + 8 * (i))

#define C_L int64_t
#define C_U uint64_t
#define C_I int32_t
#define C_J uint32_t
#define C_S int32_t
#define C_N int32_t
#define C_D double
#define C_F float
#define C_G float
static inline uint64_t bits_L(int64_t x) { return (uint64_t)x; }
static inline uint64_t bits_U(uint64_t x) { return x; }
static inline uint64_t bits_I(int32_t x) { return (uint32_t)x; }
static inline uint64_t bits_J(uint32_t x) { return x; }
static inline uint64_t bits_D(double x) { return ((Operand){ .D = x }).bits; }
static inline uint64_t bits_F(float x) { Operand v = { 0 }; v.F = x; return v.bits; }
#define bits_V(...) ((void)(__VA_ARGS__), UINT64_C(0))

#define ADD_OVERFLOWS(T, a, b) ({ T r_; __builtin_add_overflow((T)(a), (T)(b), &r_); })
#define SUB_OVERFLOWS(T, a, b) ({ T r_; __builtin_sub_overflow((T)(a), (T)(b), &r_); })
#define MUL_OVERFLOWS(T, a, b) ({ T r_; __builtin_mul_overflow((T)(a), (T)(b), &r_); })
#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define ROW(n, name, signature, R, text, checks, expression, ...) \
    static uint64_t JOIN(want_, n)(const Operand *v) { (void)v; __VA_ARGS__ return bits_##R(expression); } \
    __attribute__((constructor)) static void JOIN(add_, n)(void) { addCase((Case){ name, signature, #R[0], text, JOIN(want_, n), checks }); }
#define ARG(i, T, n) C_##T n = v[i].T; (void)n;
/// `name`, letters, result, text, answer; the ones with a K say also what the code has to look like: `x86:`, `arm:` or `all:` and the name of an instruction of Air, `!` in front when it must not be there.
#define T0(name, R, text, e) ROW(__COUNTER__, name, "", R, text, "", e, )
#define T1(name, A, R, text, e) ROW(__COUNTER__, name, #A, R, text, "", e, ARG(0, A, a))
#define T2(name, A, B, R, text, e) ROW(__COUNTER__, name, #A #B, R, text, "", e, ARG(0, A, a) ARG(1, B, b))
#define T3(name, A, B, C, R, text, e) ROW(__COUNTER__, name, #A #B #C, R, text, "", e, ARG(0, A, a) ARG(1, B, b) ARG(2, C, c))
#define T4(name, A, B, C, D, R, text, e) ROW(__COUNTER__, name, #A #B #C #D, R, text, "", e, ARG(0, A, a) ARG(1, B, b) ARG(2, C, c) ARG(3, D, d))
#define T6(name, A, B, C, D, E, F, R, text, e) \
    ROW(__COUNTER__, name, #A #B #C #D #E #F, R, text, "", e, ARG(0, A, a) ARG(1, B, b) ARG(2, C, c) ARG(3, D, d) ARG(4, E, e_) ARG(5, F, f))
#define K0(name, R, text, checks, e) ROW(__COUNTER__, name, "", R, text, checks, e, )
#define K1(name, A, R, text, checks, e) ROW(__COUNTER__, name, #A, R, text, checks, e, ARG(0, A, a))
#define K2(name, A, B, R, text, checks, e) ROW(__COUNTER__, name, #A #B, R, text, checks, e, ARG(0, A, a) ARG(1, B, b))
#define K3(name, A, B, C, R, text, checks, e) ROW(__COUNTER__, name, #A #B #C, R, text, checks, e, ARG(0, A, a) ARG(1, B, b) ARG(2, C, c))
#define K4(name, A, B, C, D, R, text, checks, e) ROW(__COUNTER__, name, #A #B #C #D, R, text, checks, e, ARG(0, A, a) ARG(1, B, b) ARG(2, C, c) ARG(3, D, d))
#endif
