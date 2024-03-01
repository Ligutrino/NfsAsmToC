#include <byteswap.h>

#include <type_traits>
#include <utility>
#include <limits>
#include <new>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cmath>

using namespace std;

#if !defined(__BYTE_ORDER) || !defined(__LITTLE_ENDIAN) || (__BYTE_ORDER != __LITTLE_ENDIAN)
	#error "This game is compatible only with little-endian CPUs!"
#endif
#if !defined(__WORDSIZE) || (__WORDSIZE != 32)
	#error "This game is compatible only with 32-bit CPUs!"
#endif
#if defined(i386) || defined(__i386__) || defined(__i386) || defined(_M_IX86)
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

union Float64
{
	int64_t i;
	double f;
};
union Float32
{
	int32_t i;
	float f;
};

struct FPU
{
	FPU()
	{
		init();
	}

	FnInl(void) init()
	{
		control.word = 0x037F;
		status.word  = 0x0000;
	}

	/* Store double and float as integers to prevent unaligned memory access, e.g. on VFP */
	FnInl(void) store(int64_t &val)
	{
		MAYBE_VOLATILE Float64 v;
		v.f = st(0);
		val = v.i;
	}
	FnInl(void) store(int32_t &val)
	{
		MAYBE_VOLATILE Float32 v;
		v.f = st(0);
		val = v.i;
	}

	FnInl(double &) st(const int32_t idx)
	{
		return regs[(status.top + idx) & 0x7];
	}

	FnInl(void) push(const double val)
	{
		regs[--status.top] = val;
	}
	FnInl(void) pop()
	{
		++status.top;
	}

	FnInl(void) compare(const double val1, const double val2)
	{
		if (val1 == val2)
		{
			status.c3 = true;
			status.c2 = false;
			status.c0 = false;
		}
		else if (val1 > val2)
		{
			status.c3 = false;
			status.c2 = false;
			status.c0 = false;
		}
		else if (val1 < val2)
		{
			status.c3 = false;
			status.c2 = false;
			status.c0 = true;
		}
		else
		{
			status.c3 = true;
			status.c2 = true;
			status.c0 = true;
		}
	}

	double regs[8]; //Real x87 has 80-bit (long double) registers

	union
	{
		uint16_t word;
		struct
		{
			uint8_t im      : 1;
			uint8_t dm      : 1;
			uint8_t zm      : 1;
			uint8_t om      : 1;
			uint8_t um      : 1;
			uint8_t pm      : 1;
			uint8_t unused1 : 2;
			uint8_t pc      : 2;
			uint8_t rc      : 2;
			uint8_t ic      : 1;
			uint8_t unused2 : 3;
		};
	} control;

	union
	{
		uint16_t word;
		struct
		{
			uint8_t ie  : 1;
			uint8_t de  : 1;
			uint8_t ze  : 1;
			uint8_t oe  : 1;
			uint8_t ue  : 1;
			uint8_t pe  : 1;
			uint8_t sf  : 1;
			uint8_t es  : 1;
			uint8_t c0  : 1;
			uint8_t c1  : 1;
			uint8_t c2  : 1;
			uint8_t top : 3;
			uint8_t c3  : 1;
			uint8_t b   : 1;
		};
	} status;
};

struct CPU
{
	CPU()
	{
		const size_t stack_size = 1 << 20;
		stack = (uint8_t *)malloc(stack_size);
		esp = (int32_t)stack + stack_size;

		flags.setWord(0x0202);
	}
	~CPU()
	{
		free(stack);
	}

	uint8_t *stack;

	union { int32_t eax = 0; int16_t  ax; struct { int8_t al; int8_t ah; }; };
	union { int32_t ecx = 0; int16_t  cx; struct { int8_t cl; int8_t ch; }; };
	union { int32_t edx = 0; int16_t  dx; struct { int8_t dl; int8_t dh; }; };
	union { int32_t ebx = 0; int16_t  bx; struct { int8_t bl; int8_t bh; }; };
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

struct Application : public CPU
{
	/* AF and PF flags are ignored */

	template<typename T>
	static FnInl(bool) getMSB(const T val)
	{
		return val & numeric_limits<make_signed_t<T>>::min();
	}

	template<typename T>
	static FnInl(int64_t &) to64i(const T addr)
	{
		return *(int64_t *)addr;
	}
	template<typename T>
	static FnInl(int32_t &) to32i(const T addr)
	{
		return *(int32_t *)addr;
	}
	template<typename T>
	static FnInl(int16_t &) to16i(const T addr)
	{
		return *(int16_t *)addr;
	}
	template<typename T>
	static FnInl(int8_t &) to8i(const T addr)
	{
		return *(int8_t *)addr;
	}

	/* Copy double or float to prevent unaligned memory access, e.g. by VFP */
	template<typename T>
	static FnInl(double) get64f(const T addr)
	{
		MAYBE_VOLATILE Float64 v;
		v.i = *(uint64_t *)addr;
		return v.f;
	}
	template<typename T>
	static FnInl(float) get32f(const T addr)
	{
		MAYBE_VOLATILE Float32 v;
		v.i = *(uint32_t *)addr;
		return v.f;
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
	FnInl(void) call(const T addr)
	{
		esp -= 4;
		((void(*)(void *))addr)(this);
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
		*(int8_t *)edi = *(int8_t *)esi;
		esi += 1;
		edi += 1;
	}
	FnInl(void) movsw()
	{
		*(int16_t *)edi = *(int16_t *)esi;
		esi += 2;
		edi += 2;
	}
	FnInl(void) movsd()
	{
		*(int32_t *)edi = *(int32_t *)esi;
		esi += 4;
		edi += 4;
	}

	FnInl(void) stosb()
	{
		*(int8_t *)edi = al;
		edi += 1;
	}
	FnInl(void) stosd()
	{
		*(int32_t *)edi = eax;
		edi += 4;
	}

	FnInl(void) scasb()
	{
		const int8_t val = al - *(int8_t *)edi;
		set_ZF_SF_flags(val);
		edi += 1;
	} //TODO: OF, CF, but not needed

	FnInl(void) cmpsb()
	{
		cmp(*(int8_t *)esi, *(int8_t *)edi);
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
		val = fpu.status.word;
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
	FnInl(void) fild(const T &valIn)
	{
		static_assert(!is_floating_point<decay_t<decltype(valIn)>>::value, "FILD requires integer!");
		const MAYBE_VOLATILE auto val = valIn;
		fpu.push(val);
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
	FnInl(void) fstp(T &addr)
	{
		fpu.store(addr);
		fpu.pop();
	}
	FnInl(void) fstp_st(const int32_t num)
	{
		fpu.st(num) = fpu.st(0);
		fpu.pop();
	}
	template<typename T>
	FnInl(void) fst(T &addr)
	{
		fpu.store(addr);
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
