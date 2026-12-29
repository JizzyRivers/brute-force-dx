/* Who did what in a mission or a match. The game counts score, kills, deaths, shots and hits for each player itself, but after a mission it only
shows what the team did. Headshots are counted here: a killing blow carries the bone that was hit, and every character knows its head.
All of it comes from what all consoles calculate alike, so nothing is sent. The numbers are taken when the game opens its result screen: from
there on the consoles no longer keep in step. */
#include <xtl.h>
#include "bf.h"

#define gameWorld (*(unsigned char **)0x469AAC)
#define gameTick (*(int *)0x4698D0)
#define gameSeed (*(unsigned int *)0x46CFD8)
#define gameCampaign (*(unsigned char **)(*(unsigned char **)0x469B58 + 8))
#define CAMPAIGN 0x159BEC67                 /* rules + 0x14 */
#define MISSION_END 0xE8E14FCF              /* screens */
#define MATCH_END 0xF4FE7EB7                /* the sorts of deathmatch */
#define MATCH_END_2 0xF2B3B861
#define MATCH_END_3 0xE3976152
#define OBJECTIVES 0xFD65F05F               /* on its first page: the word, and "1 / 2" */
#define OBJECTIVES_DONE 0xFE272709

#define gameNetwork (*(unsigned char **)0x46995C)

typedef void (__stdcall *killed)(unsigned char *, unsigned char *);
#define gameKilled ((killed)0x125F40)

bf_scoreState bf_score = { 0 };
static int heads[BF_PLAYERS] = { 0 };
static int lastTick = 0;

static unsigned char *player(int slot) { return *(unsigned char **)(*(unsigned char **)(gameWorld + 0xBEC) + 8 + slot * 8); }
static int *stats(int slot) { unsigned char *p = player(slot); return p ? *(int **)(p + 0x2C) : NULL; }    /* 1 score, kills, deaths, shots, hits, time, wins */

/* played on this console: the network keeps a list of those, one for each controller. Without a network everyone is, and nobody is marked */
static int mine(const unsigned char *p)
{
	int i;

	if (!gameNetwork || !*(int *)(gameNetwork + 0x1C))
		return 0;
	for (i = 0; i < 4; i++)
		if (*(int *)(gameNetwork + 0xAC + i * 0x2C) == *(const int *)(p + 4))
			return 1;
	return 0;
}

/* the same search as the game's own, 0x127FF0, which picks how the body falls */
static int inTheHead(unsigned char *victim, unsigned char *blow)
{
	unsigned int bone = *(unsigned int *)(blow + 0x20), head = *(unsigned int *)(victim + 0x3E8), **e, **end;
	int kind = *(int *)(blow + 4);

	if (!bone || !head || head == ~0u || kind == 4 || kind == 5)
		return 0;
	end = *(unsigned int ***)(victim + 0x4DC);
	for (e = *(unsigned int ***)(victim + 0x4D8); e != end; e++)
		if ((*e)[2] == bone)
			return (*e)[3] == head;
	return 0;
}

#ifdef BF_TEST
/* tools set these to the same on all machines: at that tick a player's character stands somewhere else */
volatile int bf_testMoveAt = -1, bf_testMoveWho = 0;      /* a player, or the address of a character */
volatile float bf_testMoveTo[3] = { 0 };
int bf_testKills[33] = { 0 };               /* count; then tick, kind, bone, in the head */

/* at that tick a player deals a character a deadly blow, by the game's own way for damage; in the head or not */
volatile int bf_testBlowAt = -1, bf_testBlowWho = 0, bf_testBlowBy = 0, bf_testBlowHead = 0;

static void testBlow(void)
{
	static int blow[32];
	unsigned char *victim = (unsigned char *)bf_testBlowWho, *health = victim + 0x48;
	unsigned int head = *(unsigned int *)(victim + 0x3E8), **e;

	memset(blow, 0, sizeof(blow));
	blow[1] = 1;
	*(float *)&blow[2] = 1000.0f;
	blow[5] = *(int *)(player(bf_testBlowBy) + 0x10);
	blow[7] = (int)player(bf_testBlowBy);
	*(float *)&blow[9] = 1.0f;
	for (e = *(unsigned int ***)(victim + 0x4D8); e != *(unsigned int ***)(victim + 0x4DC); e++)
		if (((*e)[3] == head) == bf_testBlowHead) {
			blow[8] = (*e)[2];
			break;
		}
	__asm {
		push offset blow
		mov ecx, health
		mov eax, [ecx]
		call dword ptr [eax]
		fstp st(0)
	}
}

void __cdecl bf_testMove(void)
{
	static const int places[3] = { 0x38, 0xB8, 0x138 };
	unsigned char *p, *a, *b;
	int i;

	if (bf_testBlowAt != -1 && gameTick >= bf_testBlowAt) {
		bf_testBlowAt = -1;
		testBlow();
	}
	if (bf_testMoveAt == -1 || gameTick < bf_testMoveAt)
		return;
	bf_testMoveAt = -1;
	if (bf_testMoveWho >= BF_PLAYERS || bf_testMoveWho < 0)
		a = (unsigned char *)bf_testMoveWho;
	else if ((p = player(bf_testMoveWho)) == NULL || (a = *(unsigned char **)(p + 0x10)) == NULL)
		return;
	b = *(unsigned char **)(a + 0x6C);
	for (i = 0; i < 3; i++)
		memcpy(b + places[i], (const void *)bf_testMoveTo, 12);
	if (*(unsigned char **)(a + 0x21C))
		memcpy(*(unsigned char **)(a + 0x21C) + 0xB0, (const void *)bf_testMoveTo, 12);
	if (*(unsigned char **)(a + 0x5A0))
		memcpy(*(unsigned char **)(a + 0x5A0) + 0x70, (const void *)bf_testMoveTo, 12);
}

/* the rules of deathmatch, every tick; the campaign's: bf_missionHook */
__declspec(naked) void bf_matchHook(void)
{
	__asm {
		pushad
		call bf_testMove
		popad
		push 89830h
		ret
	}
}
#endif

/* in place of the game's count of a kill */
void __stdcall bf_killed(unsigned char *victim, unsigned char *blow)
{
	int before[BF_PLAYERS], *s, i, head = inTheHead(victim, blow);

	for (i = 0; i < BF_PLAYERS; i++)
		before[i] = (s = stats(i)) != NULL ? s[2] : 0;
	gameKilled(victim, blow);
#ifdef BF_TEST
	s = bf_testKills + 1 + (bf_testKills[0]++ & 7) * 4;
	s[0] = gameTick; s[1] = *(int *)(blow + 4); s[2] = *(int *)(blow + 0x20); s[3] = head;
#endif
	if (bf_score.shown)
		return;
	for (i = 0; i < BF_PLAYERS; i++)
		if ((s = stats(i)) != NULL && s[2] > before[i] && head)
			heads[i]++;
}

/* in place of the clock of a match, each console's own milliseconds: two consoles would end it at different moments. Together they count ticks */
int __stdcall bf_matchClock(void)
{
	return bf_mode == BF_ALONE ? (int)GetTickCount() : 1 + gameTick * 100 / 3;
}

static void nameOf(const unsigned char *p, char *to, int size)
{
	const unsigned short *name = *(int *)(p + 0x54) >= 8 ? *(const unsigned short **)(p + 0x40) : (const unsigned short *)(p + 0x40);
	int j;

	for (j = 0; j < size - 1 && j < *(int *)(p + 0x50); j++)
		to[j] = name[j] < 32 || name[j] > 126 ? '?' : (char)name[j];
	to[j] = 0;
}

int bf_players(bf_playerList *list)
{
	bf_playerRow *r;
	int i, *s;

	memset(list, 0, sizeof(*list));
	if (!gameWorld || !*(unsigned char **)(gameWorld + 0xBEC))
		return 0;
	for (i = 0; i < BF_PLAYERS; i++) {
		if ((s = stats(i)) == NULL)
			continue;
		r = &list->rows[list->count++];
		nameOf(player(i), r->name, sizeof(r->name));
		r->mine = mine(player(i));
		r->kills = s[2];
		r->deaths = s[3];
	}
	return list->count;
}

/* a result screen opens */
static void __cdecl take(void)
{
	unsigned char *rules = *(unsigned char **)(gameWorld + 0xC4C), *p;
	bf_scoreRow *r;
	int i, *s;

	if (bf_score.shown || !rules)
		return;
	bf_score.campaign = *(unsigned int *)(rules + 0x14) == CAMPAIGN;
	bf_score.won = bf_score.campaign && !(rules[0x24] & 2);
	bf_score.tick = gameTick;
	bf_score.count = bf_score.done = 0;
	for (i = 0; i < BF_PLAYERS; i++) {
		r = &bf_score.rows[i];
		s = stats(i);
		r->here = s != NULL;
		if (!s)
			continue;
		bf_score.count++;
		p = player(i);
		r->mine = mine(p);
		nameOf(p, r->name, sizeof(r->name));
		r->score = s[1];
		r->kills = s[2];
		r->deaths = s[3];
		r->shots = s[4];
		r->hits = s[5];
		r->heads = heads[i];
		if (!bf_score.campaign && s[7] > 0)
			r->wins++;
		r->won = s[7] > 0;
	}
	bf_score.seed = gameSeed;
	bf_score.since = GetTickCount();
	bf_score.sent = 0;
	bf_score.shown = 1;
}

/* in place of the game's call of 0x1EDA80, which takes esi: it stops keeping in step */
__declspec(naked) void bf_overHook(void)
{
	__asm {
		pushad
		call take
		popad
		push 1EDA80h
		ret
	}
}

int bf_scorePoints(const bf_scoreRow *r)
{
	int n = r->score * BF_PER_KILL + r->heads * BF_PER_HEAD - r->deaths * BF_PER_LOSS + (bf_score.won ? bf_score.done * BF_PER_OBJECTIVE : 0);

	return n > 0 ? n : 0;
}

static unsigned int *element(unsigned int *screen, unsigned int id)
{
	unsigned int **e;

	for (e = (unsigned int **)screen[29]; e < (unsigned int **)screen[30]; e++)
		if ((*e)[9] == id)
			return *e;
	return NULL;
}

/* once a frame; the page is ours while the game has its first one open, until Y */
void bf_scoreStep(void)
{
	unsigned int *manager, *top = NULL, *e;
	const unsigned short *s;
	int i, first = 0;

	if (gameTick < lastTick) {                          /* a new mission or match */
		for (i = 0; i < BF_PLAYERS; i++) {
			if (bf_score.shown && bf_score.won && bf_score.rows[i].here)
				bf_score.rows[i].before += bf_scorePoints(&bf_score.rows[i]);
			heads[i] = 0;
		}
		bf_score.shown = 0;
	}
	lastTick = gameTick;
	if (bf_menuOpen()) {                                /* another evening */
		bf_score.shown = 0;
		memset(bf_score.rows, 0, sizeof(bf_score.rows));
	}
	if (bf_score.shown && bf_score.count > 1 && *(unsigned char **)0x469B58 && gameCampaign) {
		manager = *(unsigned int **)(gameCampaign + 0x5C4);
		if (manager && manager[2] && manager[3])
			top = (unsigned int *)((unsigned int **)((unsigned int **)manager[2])[1])[2];
		if (top && top[9] == MISSION_END && (e = element(top, OBJECTIVES)) != NULL && e[10] & 4) {
			first = 1;
			if ((e = element(top, OBJECTIVES_DONE)) != NULL && e[29]) {
				s = e[30] >= 8 ? *(const unsigned short **)&e[25] : (const unsigned short *)&e[25];
				for (i = 0; *s >= '0' && *s <= '9'; s++)
					i = i * 10 + *s - '0';
				bf_score.done = i;
			}
		} else if (top && (top[9] == MATCH_END || top[9] == MATCH_END_2 || top[9] == MATCH_END_3))
			first = 2;
	}
	/* (what was reached in a mission is read from the game's page) */
	if (bf_score.shown && !bf_score.sent && bf_score.count > 1 && (first || (int)GetTickCount() - bf_score.since > 4000)) {
		bf_score.sent = 1;
		bf_socialMatch();
	}
	if (first == 2 && bf_score.count > 4)               /* the game's own table needs the room */
		first = 0;
	if (first && !bf_score.first)
		bf_score.page = first;
	else if (!first)
		bf_score.page = 0;
	bf_score.first = first;
}
