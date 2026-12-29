/* The room: a thread of its own keeps it alive, also while the game loads. Everything of netplay is used with the lock held. */
#include <xtl.h>
#include <winsockx.h>
#include "bf.h"

#define WORKER_STACK 0x10000

typedef HANDLE (__stdcall *createThread)(void *, DWORD, LPTHREAD_START_ROUTINE, void *, DWORD, DWORD *);
#define gameCreateThread ((createThread)0x2F4D98)
#define gameAlloc (*(void *(__cdecl **)(unsigned int))0x3BC650)
#define gameFree (*(void (__cdecl **)(void *))0x3BC654)
#define gameNetwork (*(unsigned char **)0x46995C)       /* its manager; +0x10 the transport, whose byte 0x9D says that its own address is known */

bf_roomState bf_room = { BF_NONE, BF_OFF, 0, 0, 0, "", "", 0, 0, 0, 0, 0, 0, 0, "play.xboxhomebrew.store", { 0, 0, 0, 0 }, 7475 };
netplay bf_netplay = { 0 };
int bf_build = 1;                           /* a checksum of the build, written by build.py: others cannot join */
int bf_ticks = 3;                           /* the game's own */
volatile int bf_mode = BF_ALONE;            /* what the player has chosen: the room, the real network or neither */
static CRITICAL_SECTION lock;
/* 1 MB for making keys from the room's code: only the game's own pool has that much, and only its own thread may take it */
static void *volatile work = NULL;
static volatile int workWanted = 0;         /* 1: get it, 2: give it back */
static int started = 0;

void bf_lock(void) { EnterCriticalSection(&lock); }
void bf_unlock(void) { LeaveCriticalSection(&lock); }

/* in place of: mov esi,[edx]; add eax,3; cmp eax,esi */
__declspec(naked) void bf_ticksAhead(void)
{
	__asm {
		mov esi, [edx]
		add eax, bf_ticks
		cmp eax, esi
		push 1EDD18h
		ret
	}
}

static void forgetAddress(void)
{
	unsigned char *transport = gameNetwork ? *(unsigned char **)(gameNetwork + 0x10) : 0;

	if (transport)
		transport[0x9D] = 0;
}

static void end(int state, int error)
{
	if (bf_room.state > BF_STARTING && bf_room.state != BF_FAILED)
		online_np_leave(&bf_netplay);
	bf_netReset();
	online_net_stop();
	bf_room.error = error;
	bf_room.state = state;
	forgetAddress();
}

/* every frame, on the game's thread */
void bf_frame(void)
{
	void *memory;

	bf_screensStep();
	if (workWanted == 1) {
		memory = gameAlloc(NP_WORK_SIZE);
		work = memory;
		workWanted = memory ? 0 : -1;
	} else if (workWanted == 2) {
		gameFree(work);
		work = NULL;
		workWanted = 0;
	}
}

/* in place of the game's call of 0x69270, one turn of its main loop */
unsigned short bf_fpu = 1;                          /* how the processor rounds, to look at in tests */

__declspec(naked) void bf_frameHook(void)
{
	__asm {
		fnstcw bf_fpu
		pushad
		call bf_frame
		popad
		push 69270h
		ret
	}
}

static void enter(void)
{
	np_config config;
	int begun;

	if (!work) {
		if (workWanted < 0) {
			workWanted = 0;
			end(BF_FAILED, 2000);
		} else
			workWanted = 1;
		return;
	}
	memset(&config, 0, sizeof(config));
	online_net_config(&config);
	config.title = 0x42464458;                          /* "BFDX": the same for the disc and the hard disk, whose certificates differ */
	config.build = bf_build;
	config.players = 2;
	begun = bf_room.hosting ? online_np_host(&bf_netplay, &config, work, bf_room.code) : online_np_join(&bf_netplay, &config, work, bf_room.typed);
	workWanted = 2;
	if (begun)
		bf_room.state = BF_ENTERING;
	else
		end(BF_FAILED, NP_ERROR_BAD_CODE);
}

static void step(void)
{
	np_event event;
	int wanted = bf_room.wanted, state;

	bf_room.polls++;
	bf_socialNet();
	bf_updateNet();
	/* the console's network chip serves either the room or System Link */
	if (bf_mode == BF_LINK) {
		if (!bf_linked) {
#ifdef BF_TEST
			extern volatile int bf_testLate;
			static DWORD since = 0;

			if (!since)
				since = GetTickCount();
			if (GetTickCount() - since < (DWORD)abs(bf_testLate))
				return;
#endif
			if (bf_room.state != BF_OFF)
				end(BF_OFF, 0);
			bf_room.wanted = BF_NONE;
			bf_ticks = 3;
			bf_linkStart();
			forgetAddress();
		}
		return;
	}
	if (bf_linked) {
		bf_linkStop();
		forgetAddress();
	}
	if (wanted && !workWanted) {
		bf_room.wanted = BF_NONE;
		if (bf_room.state != BF_OFF && bf_room.state != BF_FAILED)
			end(BF_OFF, 0);
		if (wanted == BF_LEAVE) {
			bf_room.state = BF_OFF;
			return;
		}
		bf_room.hosting = wanted == BF_HOST;
		bf_room.error = 0;
		online_net_start(bf_room.server, (uint16_t)bf_room.port, bf_room.address, 0);
		bf_room.state = BF_STARTING;
	}
	if (bf_room.state == BF_STARTING) {
		state = online_net_poll();
		if (state == ONLINE_NET_READY)
			enter();
		else if (state != ONLINE_NET_STARTING)
			end(BF_FAILED, 1000 + state);
		return;
	}
	if (bf_room.state < BF_ENTERING || bf_room.state > BF_TOGETHER)
		return;
	while (online_np_poll(&bf_netplay, &event)) {
		switch (event.type) {
		case NP_EVENT_READY:
			bf_room.slot = online_np_slot(&bf_netplay);
			if (bf_room.state == BF_ENTERING)
				bf_room.state = BF_WAITING;
			forgetAddress();
			break;
		case NP_EVENT_PEER_JOINED:
			bf_room.state = BF_TOGETHER;
			break;
		case NP_EVENT_PEER_LEFT:
			bf_netLeft(event.peer);
			bf_room.state = BF_WAITING;
			break;
		case NP_EVENT_MESSAGE:
			bf_netReceive(event.peer, event.data, event.size);
			break;
		case NP_EVENT_FAILED:
			if (event.error == NP_ERROR_GONE && bf_room.state == BF_TOGETHER)       /* those here already carry on */
				break;
			end(BF_FAILED, event.error == NP_ERROR_GONE && bf_room.state == BF_WAITING ? BF_LOST : event.error);
			return;
		}
	}
	if (bf_room.state == BF_TOGETHER) {
		bf_room.rtt = online_np_rtt(&bf_netplay, !bf_room.slot);
		bf_room.direct = online_np_is_direct(&bf_netplay, !bf_room.slot);
		/* a mission keeps what it began with. Measured: 3 are enough for 75 ms there and back, 6 for 150 */
		if (!gameNetwork || *(int *)(gameNetwork + 0x1C) != 5)
			bf_ticks = min(max((bf_room.rtt + 25 + 33) / 33, 3), 10);
	}
	bf_netFlush();
}

static DWORD __stdcall thread(void *unused)
{
	for (;;) {
		bf_socialFile();
		bf_lock();
		step();
		bf_unlock();
		Sleep(bf_room.state == BF_OFF || bf_room.state == BF_FAILED ? 50 : 2);
	}
}

void bf_roomInit(void)
{
	HANDLE handle;

	if (started)
		return;
	started = 1;
	InitializeCriticalSection(&lock);
	handle = gameCreateThread(NULL, WORKER_STACK, thread, NULL, 0, NULL);
	if (handle) {
		SetThreadPriority(handle, THREAD_PRIORITY_ABOVE_NORMAL);
		CloseHandle(handle);
	}
}
