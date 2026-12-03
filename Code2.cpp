void *main_game_thread, *audio_game_thread;

#ifdef NFS_GUEST_ARENA

/* Guest memory: BSS and DATA live at fixed addresses in the guest arena */

static struct NfsGuestMemoryInit
{
	NfsGuestMemoryInit()
	{
		if (!nfs_guest_arena_init(NFS_ARENA_BASE, NFS_ARENA_SIZE, NFS_HEAP_OFFSET))
			abort();
		memcpy(&_data, &_data_init, sizeof(NfsData));
	}
} nfsGuestMemoryInit;

/* Function IDs: game-visible 32-bit code addresses */

static void (*nfsDynamicFns[64])(void *);
static uint32_t nfsDynamicFnsCount;

extern "C" uint32_t nfsHostFnId(void *fn)
{
	for (uint32_t i = 0; i < nfsDynamicFnsCount; ++i)
	{
		if ((void *)nfsDynamicFns[i] == fn)
			return NFS_FN_BASE + NFS_STATIC_FN_COUNT + i;
	}
	if (nfsDynamicFnsCount >= sizeof nfsDynamicFns / sizeof *nfsDynamicFns)
	{
		fprintf(stderr, "Too many host functions registered\n");
		abort();
	}
	nfsDynamicFns[nfsDynamicFnsCount] = (void (*)(void *))fn;
	return NFS_FN_BASE + NFS_STATIC_FN_COUNT + nfsDynamicFnsCount++;
}

extern "C" void nfsCallFn(void *game, uint32_t fnId)
{
	const uint32_t idx = fnId - NFS_FN_BASE;
	if (idx < NFS_STATIC_FN_COUNT)
		nfsStaticFns[idx]((Game *)game);
	else if (idx - NFS_STATIC_FN_COUNT < nfsDynamicFnsCount)
		nfsDynamicFns[idx - NFS_STATIC_FN_COUNT](game);
	else
	{
		fprintf(stderr, "Call to invalid function address: 0x%08X\n", fnId);
		abort();
	}
}

static inline void callGameFn(Game &game, void *func)
{
	nfsCallFn(&game, (uint32_t)(uintptr_t)func);
}

#else

static inline void callGameFn(Game &game, void *func)
{
	((void (*)(Game &))func)(game);
}

#endif

extern "C" void nfs2seEntrypoint()
{
	Game game, audio;
	main_game_thread = &game;
	audio_game_thread = &audio;
	game._start();
}

/* External functions */

#undef sub_41B250
extern "C" void sub_41B250(Game &game, nfsarg_t arg1, nfsarg_t arg2)
{
	game.eax = arg1;
	game.edx = arg2;
	game._sub_41B250();
}

extern "C" void wrap_regparm2(Game &game, void *func, int32_t arg0, int32_t arg1)
{
	game.eax = arg0;
	game.edx = arg1;
	callGameFn(game, func);
}

extern "C" int32_t wrap_stdcall2_ret(Game &game, void *func, int32_t arg0, int32_t arg1)
{
	game.push32(arg1);
	game.push32(arg0);
	game.esp -= 4;
	callGameFn(game, func);
	game.esp += 4;
	return game.eax;
}
extern "C" void wrap_stdcall4(Game &game, void *func, int32_t arg0, int32_t arg1, int32_t arg2, int32_t arg3)
{
	game.push32(arg3);
	game.push32(arg2);
	game.push32(arg1);
	game.push32(arg0);
	game.esp -= 4;
	callGameFn(game, func);
	game.esp += 4;
}

/* DInput */

#define WrapFunction1Arg(func_name) \
	extern "C" int32_t func_name(nfsarg_t arg0); \
	extern "C" void func_name##_wrap(Game &game) \
	{ \
		game.eax = func_name(ARG32(game.esp + 4)); \
		game.esp += 4; \
	}
#define WrapFunction2Arg(func_name) \
	extern "C" int32_t func_name(nfsarg_t arg0, nfsarg_t arg1); \
	extern "C" void func_name##_wrap(Game &game) \
	{ \
		game.eax = func_name(ARG32(game.esp + 4), ARG32(game.esp + 8)); \
		game.esp += 8; \
	}
#define WrapFunction3Arg(func_name) \
	extern "C" int32_t func_name(nfsarg_t arg0, nfsarg_t arg1, nfsarg_t arg2); \
	extern "C" void func_name##_wrap(Game &game) \
	{ \
		game.eax = func_name(ARG32(game.esp + 4), ARG32(game.esp + 8), ARG32(game.esp + 12)); \
		game.esp += 12; \
	}
#define WrapFunction4Arg(func_name) \
	extern "C" int32_t func_name(nfsarg_t arg0, nfsarg_t arg1, nfsarg_t arg2, nfsarg_t arg3); \
	extern "C" void func_name##_wrap(Game &game) \
	{ \
		game.eax = func_name(ARG32(game.esp + 4), ARG32(game.esp + 8), ARG32(game.esp + 12), ARG32(game.esp + 16)); \
		game.esp += 16; \
	}
#define WrapFunction5Arg(func_name) \
	extern "C" int32_t func_name(nfsarg_t arg0, nfsarg_t arg1, nfsarg_t arg2, nfsarg_t arg3, nfsarg_t arg4); \
	extern "C" void func_name##_wrap(Game &game) \
	{ \
		game.eax = func_name(ARG32(game.esp + 4), ARG32(game.esp + 8), ARG32(game.esp + 12), ARG32(game.esp + 16), ARG32(game.esp + 20)); \
		game.esp += 20; \
	}

WrapFunction5Arg(EnumDevices)
WrapFunction4Arg(CreateDevice)
WrapFunction1Arg(Release)

WrapFunction3Arg(QueryInterface)

WrapFunction2Arg(GetCapabilities)
WrapFunction3Arg(SetProperty)
WrapFunction1Arg(Acquire)
WrapFunction1Arg(Unacquire)
WrapFunction3Arg(GetDeviceState)
WrapFunction5Arg(GetDeviceData)
WrapFunction2Arg(SetDataFormat)
WrapFunction2Arg(SetEventNotification)
WrapFunction3Arg(SetCooperativeLevel)
WrapFunction4Arg(GetObjectInfo)
WrapFunction5Arg(CreateEffect)
WrapFunction2Arg(SendForceFeedbackCommand)
WrapFunction1Arg(Poll)

WrapFunction3Arg(SetParameters)
WrapFunction3Arg(Start)
WrapFunction1Arg(Stop)
WrapFunction1Arg(Download)
WrapFunction1Arg(Unload)

/* External variables (as pointers) */

#undef dword_4DDA70
#undef dword_5637CC
#undef dword_5637D8
#undef dword_4DB1B0
#undef dword_5637A0
void **dword_4DDA70 = (void **)&_data.dword_4DDA70, **dword_5637CC = (void **)&_bss.dword_5637CC, **dword_5637D8 = (void **)&_bss.dword_5637D8;
void *dword_4DB1B0 = (void *)&_data.dword_4DB1B0, *dword_5637A0 = (void *)&_bss.dword_5637A0;

#undef dword_557540
void *dword_557540 = (void *)&_bss.dword_557540;

#undef mousePositionX
#undef mousePositionY
void *mousePositionX = (void *)&_bss.mousePositionX;
void *mousePositionY = (void *)&_bss.mousePositionY;

#undef inControlAssignMode
void *inControlAssignMode = (void *)&_data.inControlAssignMode;

#undef binaryGameVersion
void *binaryGameVersion = (void *)&_data.binaryGameVersion;
