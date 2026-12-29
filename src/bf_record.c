/* Only in a build made with --record: what this console's game was at every tick of a mission, to lay beside another's. Nothing of the game is changed.
tools: D:/xemu/xbdm/record.py */
#include <xtl.h>
#include "bf.h"

#define RECORDS 2048                        /* 68 seconds */
#define gameTick (*(int *)0x4698D0)
#define gameSeed (*(unsigned int *)0x46CFD8)
#define gameWorld (*(unsigned char **)0x469AAC)
#define gameNetwork (*(unsigned char **)0x46995C)

typedef struct record
{
	int tick;
	unsigned int seed, checks[2];           /* the three that the game itself compares */
	unsigned int input[2];                  /* of what each player pressed */
	unsigned int place[2][3], health[2];    /* floats, bit for bit */
	unsigned int rules, time;               /* time: this console's own */
} record;

record bf_records[RECORDS] = { 0 };
/* tick, time: the game's own note that they are not the same; the cable not seen; the session gone. Then how often the cable was not seen */
int bf_recordNotes[8] = { -1, 0, -1, 0, -1, 0, 0, 0 };

static void __cdecl keep(unsigned char *rules)
{
	record *r = &bf_records[gameTick & RECORDS - 1];
	unsigned char *p, *c, *slots = *(unsigned char **)(gameWorld + 0xBEC);
	unsigned int *in, h;
	int i, k;

	r->tick = -1;
	r->seed = gameSeed;
	((void (__cdecl *)(unsigned int *, unsigned int *))0x85320)(&r->checks[0], &r->checks[1]);
	r->rules = *(unsigned int *)(rules + 0x24) & 0xFF;
	r->time = GetTickCount();
	for (i = 0; i < 2; i++) {
		in = (unsigned int *)(gameNetwork + 0x16C + i * 0x598);         /* what the game plays from: a few ticks, each with its number */
		for (k = 0; k < 31 && in[0] != (unsigned int)gameTick; k++)
			in += 10;
		r->input[i] = 0;
		if (in[0] == (unsigned int)gameTick) {
			for (h = 2166136261u, k = 1; k < 10; k++)
				h = (h ^ in[k]) * 16777619u;
			r->input[i] = h;
		}
		p = slots ? *(unsigned char **)(slots + 8 + i * 8) : NULL;
		c = p ? *(unsigned char **)(p + 0x10) : NULL;
		memset(r->place[i], 0, 12);
		r->health[i] = 0;
		if (c && *(unsigned char **)(c + 0x6C)) {
			memcpy(r->place[i], *(unsigned char **)(c + 0x6C) + 0x38, 12);
			r->health[i] = *(unsigned int *)(c + 0x54);
		}
	}
	r->tick = gameTick;
}

/* in place of the campaign's question once a tick, whether the squad is dead */
__declspec(naked) void bf_recordHook(void)
{
	__asm {
		pushad
		push dword ptr [esp + 36]                   /* the rules */
		call keep
		add esp, 4
		popad
		push 89D30h
		ret
	}
}

/* in place of the game's question for its network cable, once a frame */
int __cdecl bf_cableHook(void)
{
	static int playing = 0;
	int up = ((int (__cdecl *)(void))0x2E5A70)(), game = *(int *)(gameNetwork + 0x1C);

	if (game == 5 && !playing) {
		bf_recordNotes[0] = bf_recordNotes[2] = bf_recordNotes[4] = -1;
		bf_recordNotes[6] = 0;
	}
	if (playing && game != 5 && game != 6 && bf_recordNotes[4] == -1) {
		bf_recordNotes[4] = gameTick;
		bf_recordNotes[5] = GetTickCount();
	}
	if (game == 5 && !gameNetwork[0x2E24] && bf_recordNotes[0] == -1) {
		bf_recordNotes[0] = gameTick;
		bf_recordNotes[1] = GetTickCount();
	}
	if (!(up & 1) && game) {
		bf_recordNotes[6]++;
		if (bf_recordNotes[2] == -1) {
			bf_recordNotes[2] = gameTick;
			bf_recordNotes[3] = GetTickCount();
		}
	}
	playing = game == 5;
	return up;
}
