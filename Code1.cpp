#include <byteswap.h>

#include <type_traits>
#include <algorithm>
#include <utility>
#include <limits>
#include <new>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cmath>

using namespace std;

#if !defined(__BYTE_ORDER) || !defined(__LITTLE_ENDIAN) || (__BYTE_ORDER != __LITTLE_ENDIAN)
	#error "This game is compatible only with little-endian CPUs!"
#endif
#if !defined(__WORDSIZE) || (__WORDSIZE != 32 && __WORDSIZE != 64)
	#error "This game is compatible only with 32-bit or 64-bit CPUs!"
#endif
#if __WORDSIZE == 64
	/* 64-bit host: the game still uses 32-bit addresses. All memory visible to the game lives
	 * in a "guest arena" mapped at a fixed address below 2 GiB, and code addresses visible to
	 * the game are 32-bit function IDs resolved through a table. */
	#define NFS_GUEST_ARENA
#endif

#ifdef NFS_GUEST_ARENA
	#define NFS_ARENA_BASE   0x10000000u
	#define NFS_ARENA_SIZE   0x40000000u
	#define NFS_FN_BASE      0x01000000u
	#define NFS_PAGE_ALIGN(x) (((uintptr_t)(x) + 0xFFFFu) & ~(uintptr_t)0xFFFFu)

	extern "C" int nfs_guest_arena_init(uintptr_t base, uintptr_t size, uintptr_t heapOffset);
	extern "C" void *nfs_guest_malloc(size_t size);
	extern "C" void nfs_guest_free(void *ptr);
	extern "C" void nfsCallFn(void *game, uint32_t fnId);

	typedef uint32_t gptr_t;
	typedef uintptr_t nfsarg_t;
	#define GADDR(x) ((gptr_t)(uintptr_t)(x))
	#define GFN(x) ((gptr_t)(NFS_FN_BASE + FNIDX_##x))
	#define GNULL 0u
	#define FN(x) ((int32_t)(NFS_FN_BASE + FNIDX_##x))
	#define NFS_BSS_ADDR NFS_ARENA_BASE
#else
	typedef void *gptr_t;
	typedef int32_t nfsarg_t;
	#define GADDR(x) ((void *)(x))
	#define GFN(x) ((void *)(x))
	#define GNULL nullptr
	#define FN(x) ((int32_t)(x))
#endif

/* Arguments for external (wrapper) functions, read from the game stack */
#define ARG32(addr) ((nfsarg_t)*(uint32_t *)Application::hptr(addr))
#define ARGF(addr) (*(float *)Application::hptr(addr))
#if defined(i386) || defined(__i386__) || defined(__i386) || defined(_M_IX86)
	#define CPU_X86
#endif
#ifdef CPU_X86
	#define MAYBE_VOLATILE
#else
	#define MAYBE_VOLATILE volatile // Prevent unaligned memory access by e.g. VFP
#endif

#define ASSERT_SIZE(size,val) \
	static_assert(sizeof(val) == size, "Size of the argument doesn't match!")

#define ASSERT_SIZES(val1,val2) \
	static_assert(sizeof(val1) == sizeof(val2), "Both arguments must have the same size!")

#define SIGNED(val) \
	(make_signed_t<decay_t<decltype(val)>>)val
#define SIGNED_REF(val) \
	(make_signed_t<decay_t<decltype(val)>> &)val

#define UNSIGNED(val) \
	(make_unsigned_t<decay_t<decltype(val)>>)val
#define UNSIGNED_REF(val) \
	(make_unsigned_t<decay_t<decltype(val)>> &)val

#define GET_TYPE(val) \
	decay_t<decltype(val)>

#define Fn(type) \
	__attribute__((__noinline__)) type

#ifdef NDEBUG
	#define FnInl(type) \
		__attribute__((__always_inline__)) type
#else
	#define FnInl(type) \
		Fn(type)
#endif

#define packed \
	__attribute__((__packed__))

struct FPU
{
	static constexpr uint16_t C0 = 0b0000000100000000;
	static constexpr uint16_t C2 = 0b0000010000000000;
	static constexpr uint16_t C3 = 0b0100000000000000;

	FPU()
	{
		init();
	}

	FnInl(void) init()
	{
		control.word = 0x037F;
		status.flags = 0x0000;
	}

	FnInl(void) store(double &val)
	{
		assert((uintptr_t)&val % 4 == 0);
		val = st(0);
	}
	FnInl(void) store(float &val)
	{
		assert((uintptr_t)&val % 4 == 0);
		val = st(0);
	}

	FnInl(double &) st(const int32_t idx)
	{
		return regs[(status.top + idx) & 0x7];
	}

	FnInl(void) push(const double val)
	{
		status.top = (status.top - 1) & 0x7;
		regs[status.top] = val;
	}
	FnInl(void) pop()
	{
		status.top = (status.top + 1) & 0x7;
	}

	FnInl(void) compare(const double val1, const double val2)
	{
		if (val1 == val2)
		{
			status.flags = C3;
		}
		else if (val1 > val2)
		{
			status.flags = 0x0000;
		}
		else if (val1 < val2)
		{
			status.flags = C0;
		}
		else
		{
			status.flags = C3 | C2 | C0;
		}
	}

	double regs[8]; //Real x87 has 80-bit (long double) registers

	struct
	{
		uint16_t word;
	} control;

	struct
	{
		uint16_t flags; //Doesn't contain "top" value, because it's not needed here
		uint16_t top;
	} status;
};

struct CPU
{
	CPU()
	{
		const size_t stack_size = 1 << 20;
#ifdef NFS_GUEST_ARENA
		stack = (uint8_t *)nfs_guest_malloc(stack_size);
		esp = (int32_t)(uintptr_t)stack + stack_size;
#else
		stack = (uint8_t *)malloc(stack_size);
		esp = (int32_t)stack + stack_size;
#endif

		flags.setWord(0x0202);
	}
	~CPU()
	{
#ifdef NFS_GUEST_ARENA
		nfs_guest_free(stack);
#else
		free(stack);
#endif
	}

	uint8_t *stack;

	union { int32_t eax = 0; int16_t  ax; struct { int8_t al; int8_t ah; }; };
	union { int32_t ebx = 0; int16_t  bx; struct { int8_t bl; int8_t bh; }; };
	union { int32_t ecx = 0; int16_t  cx; struct { int8_t cl; int8_t ch; }; };
	union { int32_t edx = 0; int16_t  dx; struct { int8_t dl; int8_t dh; }; };
	union { int32_t esp = 0; int16_t  sp; };
	union { int32_t ebp = 0; int16_t  bp; };
	union { int32_t esi = 0; int16_t  si; };
	union { int32_t edi = 0; int16_t  di; };

	int16_t cs = 0, ds = 0, es = 0, fs = 0, gs = 0, ss = 0;

	struct Flags
	{
		FnInl(uint16_t) getWord()
		{
			return ((uint16_t)getHi() << 8) | (uint16_t)getLo();
		}
		FnInl(void) setWord(uint16_t word)
		{
			setHi(word >> 8);
			setLo(word & 0xFF);
		}

		FnInl(uint8_t) getLo()
		{
			uint8_t lo = 0;
			lo |= (uint8_t)cf << 0;
			lo |= (uint8_t)u1 << 1;
			lo |= (uint8_t)pf << 2;
			lo |= (uint8_t)u2 << 3;
			lo |= (uint8_t)af << 4;
			lo |= (uint8_t)u3 << 5;
			lo |= (uint8_t)zf << 6;
			lo |= (uint8_t)sf << 7;
			return lo;
		}
		FnInl(void) setLo(uint8_t lo)
		{
			cf = (lo >> 0) & 1;
			u1 = (lo >> 1) & 1;
			pf = (lo >> 2) & 1;
			u2 = (lo >> 3) & 1;
			af = (lo >> 4) & 1;
			u3 = (lo >> 5) & 1;
			zf = (lo >> 6) & 1;
			sf = (lo >> 7) & 1;
		}

		FnInl(uint8_t) getHi()
		{
			uint8_t hi = 0;
			hi |= (uint8_t)u4 << 0;
			hi |= (uint8_t)u5 << 1;
			hi |= (uint8_t)df << 2;
			hi |= (uint8_t)of << 3;
			hi |= (uint8_t)u6 << 4;
			return hi;
		}
		FnInl(void) setHi(uint8_t hi)
		{
			u4 = (hi >> 0) & 1;
			u5 = (hi >> 1) & 1;
			df = (hi >> 2) & 1;
			of = (hi >> 3) & 1;
			u6 = (hi >> 4) & 1;
		}

		/* lo */
		bool cf;
		bool u1; //1
		bool pf;
		bool u2;
		bool af;
		bool u3;
		bool zf;
		bool sf;
		/* hi */
		bool u4;
		bool u5; //1
		bool df;
		bool of;
		bool u6;
	} flags;

	FPU fpu;
};

template<typename T> using IntToPtr = enable_if_t<is_integral<T>::value, void *>;
template<typename T> using IfIntegralVoid = enable_if_t<is_integral<T>::value>;

struct Application : public CPU
{
	/* Convert a game (guest) address to a host pointer */
	template<typename T>
	static FnInl(void *) hptr(T *addr)
	{
		return (void *)addr;
	}
	template<typename T>
	static FnInl(IntToPtr<T>) hptr(const T addr)
	{
		return (void *)(uintptr_t)(uint32_t)addr;
	}

	/* AF and PF flags are ignored */

	template<typename T>
	static FnInl(bool) getMSB(const T val)
	{
		return val & numeric_limits<make_signed_t<T>>::min();
	}

	template<typename T>
	static FnInl(double &) to64f(const T addr)
	{
		assert((uintptr_t)hptr(addr) % 4 == 0);
		return *(double *)hptr(addr);
	}
	template<typename T>
	static FnInl(float &) to32f(const T addr)
	{
		assert((uintptr_t)hptr(addr) % 4 == 0);
		return *(float *)hptr(addr);
	}
	template<typename T>
	static FnInl(int64_t &) to64i(const T addr)
	{
		return *(int64_t *)hptr(addr);
	}
	template<typename T>
	static FnInl(int32_t &) to32i(const T addr)
	{
		return *(int32_t *)hptr(addr);
	}
	template<typename T>
	static FnInl(int16_t &) to16i(const T addr)
	{
		return *(int16_t *)hptr(addr);
	}
	template<typename T>
	static FnInl(int8_t &) to8i(const T addr)
	{
		return *(int8_t *)hptr(addr);
	}

	FnInl(int64_t) getEdxEax()
	{
		return ((uint64_t)UNSIGNED(edx) << 32) | (uint64_t)UNSIGNED(eax);
	}

	FnInl(bool) ja()
	{
		return !flags.cf && !flags.zf;
	}
	FnInl(bool) jb()
	{
		return flags.cf;
	}
	FnInl(bool) jbe()
	{
		return flags.cf || flags.zf;
	}
	FnInl(bool) jg()
	{
		return !flags.zf && (flags.sf == flags.of);
	}
	FnInl(bool) jge()
	{
		return flags.sf == flags.of;
	}
	FnInl(bool) jl()
	{
		return flags.sf != flags.of;
	}
	FnInl(bool) jle()
	{
		return flags.zf || (flags.sf != flags.of);
	}
	FnInl(bool) jnb()
	{
		return !flags.cf;
	}
	FnInl(bool) jns()
	{
		return !flags.sf;
	}
	FnInl(bool) jnz()
	{
		return !flags.zf;
	}
	FnInl(bool) js()
	{
		return flags.sf;
	}
	FnInl(bool) jz()
	{
		return flags.zf;
	}

	template<typename T>
	FnInl(void) callAddr(T *addr)
	{
		((void(*)(void *))addr)(this);
	}
	template<typename T>
	FnInl(IfIntegralVoid<T>) callAddr(const T addr)
	{
#ifdef NFS_GUEST_ARENA
		nfsCallFn(this, (uint32_t)addr);
#else
		((void(*)(void *))addr)(this);
#endif
	}
	template<typename T>
	FnInl(void) call(const T addr)
	{
		esp -= 4;
		callAddr(addr);
		esp += 4;
	}

	template<typename T>
	FnInl(void) set_ZF_SF_flags(const T val)
	{
		flags.zf = !val;
		flags.sf = getMSB(val);
	}
	FnInl(void) clr_CF_OF_flags()
	{
		flags.of = flags.cf = 0;
	}

	template<typename T>
	FnInl(void) push32(T *val)
	{
		push32((int32_t)(uintptr_t)val);
	}
	template<typename T>
	FnInl(void) push32(const T val)
	{
		ASSERT_SIZE(4, val);
		esp -= 4;
		to32i(esp) = (int32_t)val;
	}
	template<typename T>
	FnInl(void) push16(const T val)
	{
		ASSERT_SIZE(2, val);
		esp -= 4;
		to32i(esp) = UNSIGNED(val);
	}

	template<typename T>
	FnInl(void) pop32(T &val)
	{
		ASSERT_SIZE(4, val);
		val = to32i(esp);
		esp += 4;
	}
	template<typename T>
	FnInl(void) pop16(T &val)
	{
		ASSERT_SIZE(2, val);
		val = to32i(esp);
		esp += 4;
	}

	FnInl(void) pusha()
	{
		const int32_t tmp = esp;
		push32(eax);
		push32(ecx);
		push32(edx);
		push32(ebx);
		push32(tmp);
		push32(ebp);
		push32(esi);
		push32(edi);
	}
	FnInl(void) popa()
	{
		int32_t tmp;
		pop32(edi);
		pop32(esi);
		pop32(ebp);
		pop32(tmp);
		pop32(ebx);
		pop32(edx);
		pop32(ecx);
		pop32(eax);
		esp = tmp;
	}

	FnInl(void) pushf()
	{
		push16(flags.getWord());
	}
	FnInl(void) popf()
	{
		uint16_t word;
		pop16(word);
		flags.setWord(word);
	}

	FnInl(void) leave()
	{
		esp = ebp;
		pop32(ebp);
	}

	FnInl(void) sahf()
	{
		flags.setLo((ah & 0xD7) | 0x02);
	}
	FnInl(void) lahf()
	{
		ah = (flags.getLo() & 0xD7) | 0x02;
	}

	FnInl(void) setnbe(int8_t &val) //seta
	{
		val = (!flags.cf && !flags.zf);
	}

	template<bool cf, typename T1, typename T2>
	Fn(T1) addHelper(const T1 val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		const T1 val = val1 + val2;
		set_ZF_SF_flags(val);
		flags.of = (getMSB(val1) != getMSB(val)) && (getMSB(val1) == getMSB(val2));
		if (cf) //if constexpr
			flags.cf = UNSIGNED(val) < UNSIGNED(val1);
		return val;
	}
	template<bool cf, typename T1, typename T2>
	Fn(T1) subHelper(const T1 val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		const T1 val = val1 - val2;
		set_ZF_SF_flags(val);
		flags.of = (getMSB(val1) != getMSB(val)) && (getMSB(val1) != getMSB(val2));
		if (cf) //if constexpr
			flags.cf = UNSIGNED(val1) < UNSIGNED(val2);
		return val;
	}

	template<typename T1, typename T2>
	FnInl(void) add(T1 &val1, const T2 val2)
	{
		val1 = addHelper<true>(val1, val2);
	}
	template<typename T1, typename T2>
	FnInl(void) sub(T1 &val1, const T2 val2)
	{
		val1 = subHelper<true>(val1, val2);
	}

	template<typename T>
	FnInl(void) inc(T &val)
	{
		val = addHelper<false>(val, (GET_TYPE(val))1);
	}
	template<typename T>
	FnInl(void) dec(T &val)
	{
		val = subHelper<false>(val, (GET_TYPE(val))1);
	}

	template<typename T1, typename T2>
	FnInl(void) adc(T1 &val1, const T2 val2)
	{
		val1 = addHelper<true>(val1, val2 + (T2)flags.cf);
	}
	template<typename T1, typename T2>
	FnInl(void) sbb(T1 &val1, const T2 val2)
	{
		val1 = subHelper<true>(val1, val2 + (T2)flags.cf);
	}

	template<typename T1, typename T2>
	FnInl(void) and_(T1 &val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		val1 &= val2;
		set_ZF_SF_flags(val1);
		clr_CF_OF_flags();
	}
	template<typename T1, typename T2>
	FnInl(void) or_(T1 &val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		val1 |= val2;
		set_ZF_SF_flags(val1);
		clr_CF_OF_flags();
	}
	template<typename T1, typename T2>
	FnInl(void) xor_(T1 &val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		val1 ^= val2;
		set_ZF_SF_flags(val1);
		clr_CF_OF_flags();
	}

	template<typename T1, typename T2>
	FnInl(void) cmp(const T1 val1, const T2 val2)
	{
		subHelper<true>(val1, val2);
	}
	template<typename T1, typename T2>
	FnInl(void) test(const T1 val1, const T2 val2)
	{
		ASSERT_SIZES(val1, val2);
		const T1 val = val1 & val2;
		set_ZF_SF_flags(val);
		clr_CF_OF_flags();
	}

	FnInl(void) div8(const uint8_t val)
	{
		const uint8_t quotient  = UNSIGNED(ax) / val;
		const uint8_t remainder = UNSIGNED(ax) % val;
		ah = remainder;
		al = quotient;
	} //flags undefined, no exceptions
	FnInl(void) div32(const uint32_t val)
	{
		const uint64_t edx_eax = getEdxEax();
		eax = edx_eax / val;
		edx = edx_eax % val;
	} //flags undefined, no exceptions
	FnInl(void) idiv32(const int32_t val)
	{
		const int64_t edx_eax = getEdxEax();
		eax = edx_eax / val;
		edx = edx_eax % val;
	} //flags undefined, no exceptions

	//TODO: OF and CF flags in mul (probably are not needed)
	FnInl(void) mul32(const uint32_t val)
	{
		const uint64_t edx_eax = (uint64_t)UNSIGNED(eax) * (uint64_t)val;
		eax = edx_eax;
		edx = edx_eax >> 32;
	}
	FnInl(void) imul32(const int32_t val)
	{
		const uint64_t edx_eax = (int64_t)eax * (int64_t)val;
		eax = edx_eax;
		edx = edx_eax >> 32;
	}
	FnInl(void) imul32(int32_t &val1, const int32_t val2)
	{
		val1 *= val2;
	}
	FnInl(void) imul32(int32_t &val1, const int32_t val2, const int32_t val3)
	{
		val1 = val2 * val3;
	}
	FnInl(void) imul16(int16_t &val1, const int16_t val2)
	{
		val1 *= val2;
	}

	template<typename T1, typename T2>
	FnInl(void) shr(T1 &val1, const T2 val2)
	{
		if (val2 == 1)
			flags.of = getMSB(val1);
		flags.cf = ((UNSIGNED(val1)) >> (val2 - 1)) & 1;
		UNSIGNED_REF(val1) >>= val2;
		set_ZF_SF_flags(val1);
	}
	template<typename T1, typename T2>
	FnInl(void) sar(T1 &val1, const T2 val2)
	{
		if (val2 == 1)
			flags.of = 0;
		flags.cf = ((SIGNED(val1)) >> (val2 - 1)) & 1;
		SIGNED_REF(val1) >>= val2;
		set_ZF_SF_flags(val1);
	}
	template<typename T1, typename T2>
	FnInl(void) shl(T1 &val1, const T2 val2)
	{
		flags.cf =  (UNSIGNED(val1) >> ((sizeof(val1) << 3) - val2)) & 1;
		val1 <<= val2;
		if (val2 == 1)
			flags.of = (flags.cf != getMSB(val1));
		set_ZF_SF_flags(val1);
	}

	template<typename T1, typename T2>
	FnInl(void) rol(T1 &val1, const T2 val2)
	{
		val1 = (val1 << val2) | (UNSIGNED(val1) >> ((sizeof val1 << 3) - val2));
	} //TODO: OF, CF, ZF, SF but not needed
	template<typename T1, typename T2>
	FnInl(void) ror(T1 &val1, const T2 val2)
	{
		val1 = (UNSIGNED_REF(val1) >> val2) | (val1 << ((sizeof val1 << 3) - val2));
	} //TODO: OF, CF, ZF, SF but not needed

	template<typename T>
	FnInl(void) neg(T &val)
	{
//		flags.cf = !!val; //probably not needed
		val = -val;
	} //TODO: OF, ZF, SF but probably not needed

	template<typename T1, typename T2, typename T3>
	FnInl(void) shrd(T1 &val1, const T2 val2, const T3 cnt)
	{
		ASSERT_SIZES(val1, val2);
		val1 = (UNSIGNED(val1) >> cnt) | (val2 << ((sizeof val1 << 3) - cnt));
	} //TODO: CF, OF, ZF, SF, but not needed

	template<typename T>
	FnInl(void) bsr(T &val1, const uint32_t val2)
	{
		if (val2)
		{
			val1 = 0x1F - __builtin_clz(val2);
			flags.zf = 0;
		}
		else
		{
			flags.zf = 1;
		}
	}

	/* DF flag is ignored */

	FnInl(void) movsb()
	{
		to8i(edi) = to8i(esi);
		esi += 1;
		edi += 1;
	}
	FnInl(void) movsw()
	{
		to16i(edi) = to16i(esi);
		esi += 2;
		edi += 2;
	}
	FnInl(void) movsd()
	{
		to32i(edi) = to32i(esi);
		esi += 4;
		edi += 4;
	}

	FnInl(void) stosb()
	{
		to8i(edi) = al;
		edi += 1;
	}
	FnInl(void) stosd()
	{
		to32i(edi) = eax;
		edi += 4;
	}

	FnInl(void) scasb()
	{
		const int8_t val = al - to8i(edi);
		set_ZF_SF_flags(val);
		edi += 1;
	} //TODO: OF, CF, but not needed

	FnInl(void) cmpsb()
	{
		cmp(to8i(esi), to8i(edi));
		esi += 1;
		edi += 1;
	}

	FnInl(void) cpuid()
	{
		//Should not be called
	}

	/* FPU */

	FnInl(void) finit()
	{
		fpu.init();
	}

	FnInl(void) fnstsw(int16_t &val)
	{
		val = fpu.status.flags;
	}

	FnInl(void) fstcw(int16_t &val)
	{
		val = fpu.control.word;
	}
	FnInl(void) fldcw(const int16_t val)
	{
		fpu.control.word = val;
	}

	FnInl(void) fldz()
	{
		fpu.push(0.0);
	}
	FnInl(void) fld1()
	{
		fpu.push(1.0);
	}

	FnInl(void) fchs()
	{
		fpu.st(0) = -fpu.st(0);
	}

	FnInl(void) frndint()
	{
		//This game uses "control.rc == 3" which does the same as casting to integer,
		//so make this method NO-OP.
	}

	FnInl(void) fcompp()
	{
		fpu.compare(fpu.st(0), fpu.st(1));
		fpu.pop();
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fild(const T &val)
	{
		static_assert(!is_floating_point<decay_t<decltype(val)>>::value, "FILD requires integer!");
		alignas(max<size_t>(sizeof(T), 4)) MAYBE_VOLATILE const auto valAligned = val;
		assert((uintptr_t)&valAligned % 4 == 0);
		fpu.push(valAligned);
	}
	template<typename T>
	FnInl(void) fld(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FLD requires floating-point!");
		fpu.push(val);
	}
	FnInl(void) fld_st(const int32_t num)
	{
		fpu.push(fpu.st(num));
	}

	template<typename T>
	FnInl(void) fistp(T &val)
	{
		static_assert(!is_floating_point<GET_TYPE(val)>::value, "FISTP requires integer!");
		val = fpu.st(0);
		fpu.pop();
	}
	template<typename T>
	FnInl(void) fstp(T &val)
	{
		fpu.store(val);
		fpu.pop();
	}
	FnInl(void) fstp_st(const int32_t num)
	{
		fpu.st(num) = fpu.st(0);
		fpu.pop();
	}
	template<typename T>
	FnInl(void) fst(T &val)
	{
		fpu.store(val);
	}
	FnInl(void) fst_st(const int32_t num)
	{
		fpu.st(num) = fpu.st(0);
	}

	FnInl(void) fsqrt()
	{
		fpu.st(0) = sqrt(fpu.st(0));
	}
	FnInl(void) fcos()
	{
		fpu.st(0) = cos(fpu.st(0));
	}
	FnInl(void) fptan()
	{
		fpu.st(0) = tan(fpu.st(0));
		fpu.push(1.0);
	}

	FnInl(void) fxch_st(const int32_t num)
	{
		swap(fpu.st(0), fpu.st(num));
	}

	template<typename T>
	FnInl(void) fcomp(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FCOMP requires floating-point!");
		fpu.compare(fpu.st(0), val);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fadd(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FADD requires floating-point!");
		fpu.st(0) += val;
	}
	FnInl(void) fadd_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) += fpu.st(num2);
	}
	FnInl(void) faddp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) += fpu.st(num2);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fsub(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FSUB requires floating-point!");
		fpu.st(0) -= val;
	}
	FnInl(void) fsub_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) -= fpu.st(num2);
	}
	FnInl(void) fsubp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) -= fpu.st(num2);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fsubr(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FSUBR requires floating-point!");
		fpu.st(0) = val - fpu.st(0);
	}
	FnInl(void) fsubrp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) = fpu.st(num2) - fpu.st(num1);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fmul(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FMUL requires floating-point!");
		fpu.st(0) *= val;
	}
	FnInl(void) fmul_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) *= fpu.st(num2);
	}
	FnInl(void) fmulp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) *= fpu.st(num2);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fdiv(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FDIV requires floating-point!");
		fpu.st(0) /= val;
	}
	FnInl(void) fdiv_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) /= fpu.st(num2);
	}
	FnInl(void) fdivp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) /= fpu.st(num2);
		fpu.pop();
	}

	template<typename T>
	FnInl(void) fdivr(const T val)
	{
		static_assert(is_floating_point<decltype(val)>::value, "FDIVR requires floating-point!");
		fpu.st(0) = val / fpu.st(0);
	}
	FnInl(void) fdivrp_st(const int32_t num1, const int32_t num2)
	{
		fpu.st(num1) = fpu.st(num2) / fpu.st(num1);
		fpu.pop();
	}
};
