/* What the player sees of it. HOST ONLINE opens a room and shows its code over the game's own waiting screen; JOIN ONLINE asks for a code first.
Which of the two is on is read from the game's network state. X in the menus with ONLINE PLAY (bf_menu.c) asks for the server. Drawn by hand into the picture just before the flip */
#include <xtl.h>
#include "bf.h"
#include "bf_letters.h"
#include "bf_draw.h"

#define gameNetwork (*(unsigned char **)0x46995C)
#define gameSurface (*(D3DSurface **)0x469B40)
#define WIDTH 640
#define ROW 8
#define KEYS 32
#define LETTERS 12                          /* of a code, without its dashes */

typedef DWORD (__stdcall *getState)(HANDLE, XINPUT_STATE *);
#define gameGetState ((getState)0x37FDB6)


static const char keys[KEYS + 1] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
#define SIGNS 39
#define SIGNS_ROW 13
static const char signs[SIGNS + 1] = "1234567890.-:abcdefghijklmnopqrstuvwxyz";
static struct {
	int open, tried, refused;               /* CODE..; a code was sent; the player backed out of this search */
	int count, key;
	char code[LETTERS + 1];
	int held, pressed, reads, since, quiet, back;       /* the pads together; quiet: until all buttons are up; back: B is pressed for the game, for so many reads */
	int shownSince, wasTogether, idleSince;
	int other, otherHeld;                   /* X was pressed; is still down */
	int moreHeld, moreKept;                 /* Y is down; and not for the game */
	int news;                               /* Y was pressed for the newer build */
	int push, pushing;                      /* a button pressed for the game, for so many reads; then as many without */
	int own, sign, length, wrong;           /* the server screens */
	char address[BF_SERVER];
	int listAt;                             /* when BACK was last seen held for the list of players; 0: it is not shown */
} screen = { 0 };
static unsigned int *picture = NULL;
static int pitch = 0;

static int gameState(void) { return gameNetwork ? *(int *)(gameNetwork + 0x1C) : 0; }

static int sessionState(void)
{
	unsigned char *session = gameNetwork ? *(unsigned char **)(gameNetwork + 0x18) : 0;

	return session ? *(int *)(session + 0x4898) : 0;
}

/* ---- the pads ---- */

static int buttons(const XINPUT_GAMEPAD *p)
{
	int b = 0;

	if (p->wButtons & XINPUT_GAMEPAD_DPAD_UP || p->sThumbLY > 18000) b |= UP;
	if (p->wButtons & XINPUT_GAMEPAD_DPAD_DOWN || p->sThumbLY < -18000) b |= DOWN;
	if (p->wButtons & XINPUT_GAMEPAD_DPAD_LEFT || p->sThumbLX < -18000) b |= LEFT;
	if (p->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT || p->sThumbLX > 18000) b |= RIGHT;
	if (p->bAnalogButtons[XINPUT_GAMEPAD_A] > 40) b |= YES;
	if (p->bAnalogButtons[XINPUT_GAMEPAD_B] > 40) b |= NO;
	if (p->bAnalogButtons[XINPUT_GAMEPAD_X] > 40) b |= OTHER;
	if (p->wButtons & XINPUT_GAMEPAD_START) b |= GO;
	return b;
}

#ifdef BF_TEST
XINPUT_GAMEPAD bf_testPad = { 1 };                  /* a pad worked from outside, over the debug monitor; the 1 only makes it data */
volatile int bf_testPadOn = 0;                      /* 1: added to the real one */
void __cdecl bf_testMove(void);
volatile int bf_testWinAt = -1;                     /* the tick at which the mission is won; the same on all machines */

/* the campaign's store of numbers: tables of 16 bytes an entry (name, value, -, type), a table in a table is type 4 */
static unsigned int *entry(unsigned int *table, unsigned int name)
{
	unsigned int *e;

	for (e = (unsigned int *)table[1]; e && e < (unsigned int *)table[2]; e += 4)
		if (*e == name)
			return e;
	return NULL;
}

/* every objective of this mission has been reached once: what the end of the mission asks for, besides "over" */
static void __cdecl reachAll(void)
{
	unsigned char *campaign = *(unsigned char **)(*(unsigned char **)0x469B58 + 8), *mission, *o;
	unsigned int *store = *(unsigned int **)(campaign + 0x5CC + *(int *)(campaign + 0x5C8) * 4), *table, *e, *name, *last;

	__asm {
		mov ecx, campaign
		mov eax, [ecx]
		call dword ptr [eax + 0E0h]
		mov mission, eax
	}
	if (!store || !mission)
		return;
	for (o = *(unsigned char **)(mission + 0x2C); o < *(unsigned char **)(mission + 0x30); o += 0x18) {
		table = store + 4;                              /* its first table is at +0x10 */
		last = *(unsigned int **)(o + 8);
		for (name = *(unsigned int **)(o + 4); table && name < last; name++) {
			e = entry(table, *name);
			table = e && e[3] == 4 ? (unsigned int *)e[1] : NULL;
		}
		if (table && (e = entry(table, 0x0F8084C9)) != NULL && e[3] == 2 && !e[1])
			e[1] = 1;
	}
}

/* in place of the call that asks whether the whole squad is dead (0x89D30), made once a tick by the rules of a campaign mission: from the tick
bf_testWinAt on it does what the mission's own script does at its end, which is to set "over" (1) in the rules and not "failed" (2) */
__declspec(naked) void bf_missionHook(void)
{
	__asm {
		pushad
		call bf_testMove
		popad
		push eax
		mov eax, bf_testWinAt
		cmp eax, -1
		je no
		cmp dword ptr ds:[4698D0h], eax
		jl no
		mov bf_testWinAt, -1
		mov eax, [esp + 8]                          /* the rules */
		or byte ptr [eax + 24h], 1
		pushad
		call reachAll
		popad
	no:
		pop eax
		push 89D30h
		ret
	}
}
#endif

/* BACK opens the objectives. In a mission or match online it does so when it is let go; held down it shows who is here, and the game never hears of it */
#define HOLD 300
#define TAP 120
static void backButton(HANDLE pad, XINPUT_GAMEPAD *p)
{
	static struct { HANDLE pad; int since, tap, reads; } pads[4] = { 0 };
	int now = GetTickCount() | 1, i, down = p->wButtons & XINPUT_GAMEPAD_BACK;

	for (i = 0; i < 4 && pads[i].pad != pad; i++);
	if (i == 4) {
		for (i = 0; i < 3 && pads[i].pad; i++);
		memset(&pads[i], 0, sizeof(pads[i]));
		pads[i].pad = pad;
	}
	if (bf_mode != BF_ONLINE || gameState() != 5 || bf_score.shown || screen.open || screen.quiet) {
		pads[i].since = pads[i].tap = 0;
		return;
	}
	p->wButtons &= ~XINPUT_GAMEPAD_BACK;
	if (down) {
		if (!pads[i].since)
			pads[i].since = now;
		if (now - pads[i].since >= HOLD)
			screen.listAt = now;
	} else if (pads[i].since) {
		if (now - pads[i].since < HOLD) {
			pads[i].tap = now;
			pads[i].reads = 0;
		}
		pads[i].since = 0;
	}
	if (pads[i].tap) {                                  /* long enough for a tick to see it */
		p->wButtons |= XINPUT_GAMEPAD_BACK;
		if (++pads[i].reads > 3 && now - pads[i].tap >= TAP)
			pads[i].tap = 0;
	}
}

/* in place of the game's XInputGetState: while our screen is open it sees a pad that nobody touches */
DWORD __stdcall bf_XInputGetState(HANDLE pad, XINPUT_STATE *state)
{
	DWORD result = gameGetState(pad, state);
	int now, i;

	if (result)
		return result;
#ifdef BF_TEST
	if (bf_testPadOn) {
		static DWORD packet = 1;

		state->Gamepad = bf_testPad;
		state->dwPacketNumber = ++packet;
	}
#endif
	backButton(pad, &state->Gamepad);
	now = buttons(&state->Gamepad);
	if (now & OTHER && !screen.otherHeld && !screen.open)
		screen.other = 1;
	screen.otherHeld = now & OTHER;
	i = state->Gamepad.bAnalogButtons[XINPUT_GAMEPAD_Y] > 30;
	if (i && bf_score.page == 1) {                           /* MORE STATS: from our page to the game's first */
		if (!screen.moreHeld)
			bf_score.page = 0;
		screen.moreKept = 1;
	}
	if (i && !screen.moreHeld && !screen.open && !screen.quiet && !bf_score.page && bf_updateNew[0] && !gameState() && bf_menuOpen())
		screen.news = screen.moreKept = 1;
	if (!i)
		screen.moreKept = 0;
	else if (screen.moreKept)
		state->Gamepad.bAnalogButtons[XINPUT_GAMEPAD_Y] = 0;
	screen.moreHeld = i;
	if (screen.open || screen.quiet) {
		screen.pressed |= now;
		screen.reads++;
		memset(&state->Gamepad, 0, sizeof(state->Gamepad));
	}
	if (!screen.open && screen.back > 0) {
		screen.back--;
		state->Gamepad.bAnalogButtons[XINPUT_GAMEPAD_B] = 255;
	}
	if (screen.pushing > 0 && !screen.open && --screen.pushing >= 6) {
		if (screen.push == YES)
			state->Gamepad.bAnalogButtons[XINPUT_GAMEPAD_A] = 255;
		else if (screen.push == NO)
			state->Gamepad.bAnalogButtons[XINPUT_GAMEPAD_B] = 255;
		else
			state->Gamepad.wButtons |= screen.push == UP ? XINPUT_GAMEPAD_DPAD_UP : XINPUT_GAMEPAD_DPAD_DOWN;
	}
	return result;
}

int bf_push(int button)
{
	if (screen.pushing || screen.open || screen.quiet)
		return 0;
	screen.push = button;
	screen.pushing = 12;
	return 1;
}

static void close(void)
{
	screen.open = 0;
	screen.quiet = 1;                                   /* what closed it is not for the game */
}

static void openScreen(int which)
{
	screen.open = which;
	screen.quiet = 1;                                   /* what opened it is not for us */
	screen.held = 0;
}

void bf_open(int which)
{
	if (which == CLOSED)
		close();
	else
		openScreen(which);
}

int bf_opened(void) { return screen.open; }

/* which server */
static void choose(int b)
{
	if (b & NO)
		close();
	if (b & (UP | DOWN))
		screen.own = !screen.own;
	if (b & (YES | GO) && !screen.own) {
		bf_serverSet(0, bf_server.address);
		bf_menuRefresh();
		close();
	} else if (b & (YES | GO)) {
		strcpy(screen.address, bf_server.address);
		screen.length = strlen(screen.address);
		screen.sign = screen.wrong = 0;
		openScreen(ADDRESS);
	}
}

/* the address of an own one */
static void typeAddress(int b)
{
	int row = screen.sign / SIGNS_ROW, column = screen.sign % SIGNS_ROW;

	if (b & NO) {
		screen.wrong = 0;
		if (screen.length)
			screen.address[--screen.length] = 0;
		else
			openScreen(SERVER);
		return;
	}
	if (b & LEFT) column = (column + SIGNS_ROW - 1) % SIGNS_ROW;
	if (b & RIGHT) column = (column + 1) % SIGNS_ROW;
	if (b & UP) row = (row + 2) % 3;
	if (b & DOWN) row = (row + 1) % 3;
	screen.sign = row * SIGNS_ROW + column;
	if (b & YES && screen.length < 40) {
		screen.address[screen.length++] = signs[screen.sign];
		screen.address[screen.length] = 0;
		screen.wrong = 0;
	}
	if (b & GO) {
		screen.wrong = !bf_serverSet(1, screen.address);
		if (!screen.wrong) {
			bf_menuRefresh();
			close();
		}
	}
}

static void type(int b)
{
	int busy = bf_room.wanted || (bf_room.state > BF_OFF && bf_room.state < BF_TOGETHER);

	if (b & NO) {
		if (busy)
			bf_room.wanted = BF_LEAVE;
		else if (screen.count)
			screen.code[--screen.count] = 0;
		else {
			screen.refused = 1;
			screen.back = 6;
			close();
		}
		screen.tried = 0;
		return;
	}
	if (busy)
		return;
	if (b & LEFT) screen.key = screen.key & ~(ROW - 1) | (screen.key + ROW - 1) % ROW;
	if (b & RIGHT) screen.key = screen.key & ~(ROW - 1) | (screen.key + 1) % ROW;
	if (b & UP) screen.key = (screen.key + KEYS - ROW) % KEYS;
	if (b & DOWN) screen.key = (screen.key + ROW) % KEYS;
	if (b & YES && screen.count < LETTERS) {
		screen.code[screen.count++] = keys[screen.key];
		screen.code[screen.count] = 0;
		screen.tried = 0;
		b |= screen.count == LETTERS ? GO : 0;
	}
	if (b & GO && screen.count == LETTERS) {
		strcpy(bf_room.typed, screen.code);
		screen.tried = 1;
		bf_room.wanted = BF_JOIN;
	}
}

/* every turn of the game's main loop */
void bf_screensStep(void)
{
	static int loaded = 0, invited = 0;
	int online = bf_mode == BF_ONLINE, game = gameState(), searching = online && !game && sessionState() == 5, now, fresh, time = GetTickCount();

	if (!loaded) {
		loaded = 1;
		bf_serverLoad();
	}
	bf_scoreStep();
	bf_socialStep();
	bf_updateStep();
	if (screen.other) {
		screen.other = 0;
		if (!screen.open && !screen.quiet && !game && bf_menuOpen()) {
			screen.own = bf_server.own;
			openScreen(SERVER);
		} else if (!screen.open && !screen.quiet && online && (game == 1 || game == 2) && bf_room.hosting && bf_room.state == BF_WAITING)
			bf_friendsOpen();
	}
	if (screen.news) {
		screen.news = 0;
		if (!screen.open && !screen.quiet && !game && bf_menuOpen())
			bf_updateOpen();
	}
	if (screen.open >= FRIENDS && (game > 2 || game && bf_room.state == BF_TOGETHER))       /* the friend is there, the game goes on */
		close();

	/* a room of our own, as soon as the game opens a session */
	if (online && (game == 1 || game == 2) && !bf_room.wanted && (bf_room.state == BF_OFF || bf_room.state == BF_WAITING && !bf_room.hosting))
		bf_room.wanted = BF_HOST;
	if (!game && !searching && bf_room.state == BF_FAILED && !bf_room.wanted)
		bf_room.wanted = BF_LEAVE;                      /* seen: the next try starts afresh */

	if (game || searching || bf_room.state != BF_WAITING)
		screen.idleSince = time;
	else if ((time - screen.idleSince > 10000 || !bf_room.hosting) && !bf_room.wanted)      /* nobody plays any more */
		bf_room.wanted = BF_LEAVE;

	if (!searching) {
		screen.refused = 0;
		if (screen.open == CODE)
			close();
	} else if (!screen.open && !screen.refused && bf_room.state != BF_TOGETHER) {
		if (bf_room.state != BF_OFF)
			bf_room.wanted = BF_LEAVE;
		screen.tried = 0;
		openScreen(CODE);
		if (bf_socialCode(screen.code)) {               /* invited: nothing to type */
			screen.count = strlen(screen.code);
			strcpy(bf_room.typed, screen.code);
			screen.tried = 1;
			invited = 1;
		}
	} else if (invited && screen.open == CODE && !bf_room.wanted && (bf_room.state == BF_OFF || bf_room.state == BF_FAILED)) {
		invited = 0;
		bf_room.wanted = BF_JOIN;
	} else if (screen.open == CODE && bf_room.state == BF_TOGETHER)
		close();

	now = screen.pressed;
	if (screen.quiet && screen.reads && !now)
		screen.quiet = 0;
	if (screen.reads)
		screen.reads = screen.pressed = 0;
	if (screen.open && !screen.quiet) {
		fresh = now & ~screen.held;
		if (now != screen.held)
			screen.since = time + 350;
		else if (now & 15 && time - screen.since > 0) {
			fresh = now & 15;
			screen.since = time + 90;
		}
		screen.held = now;
		if (fresh && screen.open == CODE)
			type(fresh);
		else if (fresh && screen.open == UPDATE)
			bf_updateInput(fresh);
		else if (fresh && screen.open >= FRIENDS)
			bf_friendsInput(fresh);
		else if (fresh && screen.open == SERVER)
			choose(fresh);
		else if (fresh)
			typeAddress(fresh);
	}
	if (bf_room.state == BF_TOGETHER && !screen.wasTogether)
		screen.shownSince = time;
	screen.wasTogether = bf_room.state == BF_TOGETHER;
}

/* ---- the picture ---- */

static void box(int x, int y, int w, int h, unsigned int colour)
{
	unsigned int *p;
	int i;

	for (; h > 0; h--, y++)
		for (p = picture + y * pitch + x, i = 0; i < w; i++)
			p[i] = colour;
}

static void panel(int x, int y, int w, int h)
{
	int i;

	box(x, y, w, h, 0xFF3FB4F0);
	for (i = 2; i < h - 2; i++)                         /* from blue to nearly black, as the game's */
		box(x + 2, y + i, w - 4, 1, 0xFF000000 | (8 + 14 * (h - i) / h) << 16 | (16 + 60 * (h - i) / h) << 8 | (48 + 112 * (h - i) / h));
}

static const bf_letter *letter(const bf_font *f, char c) { return &f->letters[c < 32 || c > 126 ? '?' - 32 : c - 32]; }

static int width(const bf_font *f, const char *s)
{
	int w = 0;

	for (; *s; s++)
		w += letter(f, *s)->step;
	return w;
}

static void draw(const bf_font *f, int x, int y, const char *s, unsigned int colour, unsigned int under)
{
	const bf_letter *l;
	const unsigned char *b;
	int i, j, a, k;
	unsigned int c;

	for (; *s; s++, x += l->step) {
		l = letter(f, *s);
		b = bf_shades + l->at;
		for (j = 0; j < l->h; j++) {
			for (i = 0; i < l->w; i++, b++) {
				a = *b;
				if (!a)
					continue;
				for (c = 0xFF, k = 16; k >= 0; k -= 8)
					c = c << 8 | ((colour >> k & 255) * a + (under >> k & 255) * (255 - a)) / 255;
				picture[(y + l->y + j) * pitch + x + l->x + i] = c;
			}
		}
	}
}

static void middle(const bf_font *f, int x, int w, int y, const char *s, unsigned int colour, unsigned int under) { draw(f, x + (w - width(f, s)) / 2, y, s, colour, under); }

static const char *trouble(void)
{
	switch (bf_room.error) {
	case NP_ERROR_BAD_CODE: case NP_ERROR_GONE: return "No room with that code. Check it with your friend.";
	case NP_ERROR_FULL: return "That room is full.";
	case NP_ERROR_VERSION: case NP_ERROR_BUILD: return "Your friend has another version of Brute Force DX.";
	case NP_ERROR_TITLE: return "That code belongs to another game.";
	case NP_ERROR_BUSY: return "The server is busy. Try again in a minute.";
	case 1000 + ONLINE_NET_NO_CABLE: return "No network cable.";
	case 1000 + ONLINE_NET_NO_ADDRESS: return "Your router did not give an address.";
	case 1000 + ONLINE_NET_NO_NAME: return bf_server.own ? "Your own server was not found. Check its address." : "This Xbox has no internet.";
	case NP_ERROR_NO_SERVER: return bf_server.own ? "Your own server does not answer. Is it on?" : "The server is down. Try again later.";
	case BF_LOST: return bf_server.own ? "Your own server went away. Is it on?" : "The server went down. Try again later.";
	case 2000: return "Not enough memory.";
	}
	return "Could not connect.";
}

void bf_box(int x, int y, int w, int h, unsigned int colour) { box(x, y, w, h, colour); }
void bf_panel(int x, int y, int w, int h) { panel(x, y, w, h); }
int bf_width(int large, const char *s) { return width(large ? &bf_large : &bf_small, s); }
void bf_draw(int large, int x, int y, const char *s, unsigned int colour, unsigned int under) { draw(large ? &bf_large : &bf_small, x, y, s, colour, under); }
void bf_face(const unsigned char *data, int x, int y, int size) { online_social_face_draw(data, picture + y * pitch + x, pitch, size); }
void bf_middle(int large, int x, int w, int y, const char *s, unsigned int colour, unsigned int under) { middle(large ? &bf_large : &bf_small, x, w, y, s, colour, under); }

static int points(int slot) { return bf_scorePoints(&bf_score.rows[slot]); }

static void drawCode(void)
{
	char s[2] = { 0, 0 };
	int i, x, y, busy = bf_room.wanted || (bf_room.state > BF_OFF && bf_room.state < BF_TOGETHER), on;

	panel(110, 88, 420, 304);
	middle(&bf_large, 110, 420, 98, "JOIN ONLINE", WHITE, 0xFF144898);
	middle(&bf_small, 110, 420, 130, "Type the room code that your friend's screen shows", PALE, 0xFF134288);
	for (i = 0; i < LETTERS; i++) {
		x = 134 + i * 28 + i / 4 * 22;
		on = i == screen.count && !busy;
		box(x, 160, 25, 32, on ? 0xFF3FB4F0 : 0xFF2A5890);
		box(x + 1, 161, 23, 30, 0xFF08183C);
		s[0] = i < screen.count ? screen.code[i] : 0;
		middle(&bf_large, x, 25, 163, s, WHITE, 0xFF08183C);
		if (i % 4 == 3 && i < 11)
			box(x + 31, 175, 12, 2, PALE);
	}
	if (busy)
		middle(&bf_large, 110, 420, 262, "Connecting...", WHITE, UNDER);
	else for (i = 0; i < KEYS; i++) {
		x = 160 + i % ROW * 41;
		y = 206 + i / ROW * 32;
		on = i == screen.key;
		box(x, y, 34, 28, on ? 0xFFE8F6FF : 0xFF0C2450);
		s[0] = keys[i];
		middle(&bf_large, x, 34, y + 1, s, on ? 0xFF08183C : PALE, on ? 0xFFE8F6FF : 0xFF0C2450);
	}
	if (!busy && screen.tried && bf_room.state == BF_FAILED)
		middle(&bf_small, 110, 420, 338, trouble(), RED, 0xFF0C2450);
	middle(&bf_small, 110, 420, 362, busy ? "B  Stop" : screen.count ? "A  Type      B  Delete" : "A  Type      B  Back", PALE, 0xFF0A1C40);
}

static void drawServer(void)
{
	static const char *names[2] = { "xboxhomebrew.store", "Your own server" };
	unsigned int under;
	int i, y;

	panel(110, 88, 420, 304);
	middle(&bf_large, 110, 420, 98, "SERVER", WHITE, 0xFF144898);
	middle(&bf_small, 110, 420, 130, "Your friend needs the same one as you", PALE, 0xFF134288);
	for (i = 0; i < 2; i++) {
		y = 172 + i * 76;
		under = i == screen.own ? 0xFFE8F6FF : 0xFF0C2450;
		box(140, y, 360, 60, under);
		draw(&bf_large, 156, y + 4, names[i], i == screen.own ? 0xFF08183C : WHITE, under);
		draw(&bf_small, 156, y + 35, !i ? "The usual one, nothing to set up" : bf_server.address[0] ? bf_server.address : "Type its address", i == screen.own ? 0xFF2A5890 : PALE, under);
	}
	middle(&bf_small, 110, 420, 362, "A  Choose      B  Back", PALE, 0xFF0A1C40);
}

static void drawAddress(void)
{
	const char *p = screen.address;
	char s[2] = { 0, 0 };
	int i, x, y, on;

	panel(110, 88, 420, 304);
	middle(&bf_large, 110, 420, 98, "YOUR OWN SERVER", WHITE, 0xFF144898);
	middle(&bf_small, 110, 420, 130, "A name or numbers, like 192.168.1.20 (:port if not 7475)", PALE, 0xFF134288);
	box(126, 160, 388, 34, 0xFF3FB4F0);
	box(127, 161, 386, 32, 0xFF08183C);
	while (width(&bf_large, p) > 364)                   /* its end, if it is too long */
		p++;
	draw(&bf_large, 134, 164, p, WHITE, 0xFF08183C);
	box(136 + width(&bf_large, p), 166, 2, 22, 0xFF3FB4F0);
	for (i = 0; i < SIGNS; i++) {
		x = 127 + i % SIGNS_ROW * 30;
		y = 214 + i / SIGNS_ROW * 34;
		on = i == screen.sign;
		box(x, y, 26, 29, on ? 0xFFE8F6FF : 0xFF0C2450);
		s[0] = signs[i];
		middle(&bf_large, x, 26, y + 1, s, on ? 0xFF08183C : PALE, on ? 0xFFE8F6FF : 0xFF0C2450);
	}
	if (screen.wrong)
		middle(&bf_small, 110, 420, 334, "That is not an address.", RED, 0xFF0C2450);
	middle(&bf_small, 110, 420, 362, screen.length ? "A  Type      B  Delete      START  Done" : "A  Type      B  Back", PALE, 0xFF0A1C40);
}

static void drawHost(void)
{
	panel(74, 50, 492, 54);
	if (bf_room.state == BF_WAITING) {
		draw(&bf_small, 92, 57, "Room code", PALE, 0xFF144898);
		draw(&bf_large, 548 - width(&bf_large, bf_room.code), 54, bf_room.code, YELLOW, 0xFF144898);
		draw(&bf_small, 92, 80, "Your friend picks Join Online and types it in", PALE, UNDER);
		if (bf_social.state == SOCIAL_ON)
			draw(&bf_small, 548 - width(&bf_small, "X  Friends"), 80, "X  Friends", WHITE, UNDER);
	} else if (bf_room.state == BF_TOGETHER) {
		middle(&bf_large, 74, 492, 54, "Your friend is here", WHITE, 0xFF144898);
		middle(&bf_small, 74, 492, 80, "Hold BACK while you play to see players and ping", PALE, UNDER);
	} else if (bf_room.state == BF_FAILED) {
		middle(&bf_small, 74, 492, 58, trouble(), RED, 0xFF144898);
		middle(&bf_small, 74, 492, 80, "Go back and host again to try once more", PALE, UNDER);
	} else
		middle(&bf_large, 74, 492, 63, "Opening a room...", WHITE, 0xFF123C80);
}

/* Our box is drawn in memory of its own when something in it has changed, and copied in by the graphics chip for each frame: writing into the
picture itself would wait for the chip, and is very slow in xemu */
#define LINE 512                            /* points of a line in that memory */
#define TALLEST 304
#define gameDevice (*(DWORD ***)0x37DD88)       /* its first two: the end of the commands written, and how far they may go */
#define gameQueueSize (*(DWORD *)0x37EC88)
/* what each player did: over the first page of the game's results, between its title and its buttons */
#define SCORE_X 64
#define SCORE_Y 114
#define SCORE_W 512
#define SCORE_H 290

static void number(int right, int y, int n, const char *after, unsigned int colour, unsigned int under)
{
	char s[16], *p = s + 15;
	int less = n < 0;

	for (*p = 0, n = less ? -n : n; p == s + 15 || n; n /= 10)
		*--p = (char)('0' + n % 10);
	if (less)
		*--p = '-';
	draw(&bf_small, right - width(&bf_small, after) - width(&bf_small, p), y, p, colour, under);
	draw(&bf_small, right - width(&bf_small, after), y, after, colour, under);
}

static void drawScore(void)
{
	static const char *head[] = { "Kills", "Headshots", "Accuracy", "Lost", "Score", "Total" };
	static const int right[] = { 172, 268, 344, 390, 444, 496 };
	const bf_scoreRow *r;
	int order[BF_PLAYERS], n = 0, i, j, k, y, high, own;
	unsigned int colour;
	char name[sizeof(r->name)];

	for (i = 0; i < BF_PLAYERS; i++) {
		if (!bf_score.rows[i].here)
			continue;
		for (j = n++; j > 0 && points(i) > points(order[j - 1]); j--)
			order[j] = order[j - 1];
		order[j] = i;
	}
	panel(SCORE_X, SCORE_Y, SCORE_W, SCORE_H);
	middle(&bf_large, SCORE_X, SCORE_W, SCORE_Y + 8, "PLAYER SCORES", WHITE, 0xFF144898);
	for (k = 0; k < 6; k++) {
		draw(&bf_small, SCORE_X + right[k] - width(&bf_small, head[k]), SCORE_Y + 46, head[k], PALE, UNDER);
	}
	high = n > 4 ? 22 : 34;
	for (i = 0; i < n; i++) {
		r = &bf_score.rows[order[i]];
		y = SCORE_Y + 70 + i * high;
		own = r->mine;
		box(SCORE_X + 12, y, SCORE_W - 24, high - 4, own ? 0xFF1C5088 : 0xFF0C2450);
		colour = !i && n > 1 && points(order[0]) > points(order[1]) ? YELLOW : WHITE;
		j = own ? 0xFF1C5088 : 0xFF0C2450;
		y += (high - 4 - 16) / 2;
		strcpy(name, r->name);
		for (k = strlen(name); k > 1 && width(&bf_small, name) > 112; )
			name[--k] = 0;
		draw(&bf_small, SCORE_X + 22, y, name, colour, j);
		number(SCORE_X + right[0], y, r->kills, "", colour, j);
		number(SCORE_X + right[1], y, r->heads, "", colour, j);
		k = r->shots > 0 ? r->hits * 100 / r->shots : 0;
		number(SCORE_X + right[2], y, k > 100 ? 100 : k, "%", colour, j);
		number(SCORE_X + right[3], y, r->deaths, "", colour, j);
		number(SCORE_X + right[4], y, points(order[i]), "", colour, j);
		number(SCORE_X + right[5], y, r->before + (bf_score.won ? points(order[i]) : 0), "", colour, j);
	}
	middle(&bf_small, SCORE_X, SCORE_W, SCORE_Y + SCORE_H - 70, "Kill 100     Headshot +50     Operative lost -50", PALE, 0xFF0C2450);
	middle(&bf_small, SCORE_X, SCORE_W, SCORE_Y + SCORE_H - 48, "Killing a teammate or yourself -100", PALE, 0xFF0C2450);     /* the game takes it off the score */
	middle(&bf_small, SCORE_X, SCORE_W, SCORE_Y + SCORE_H - 26, bf_score.won ? "Each objective +250 for everyone" : "Mission failed: no points for the total", PALE, 0xFF0A1C40);
}

/* after a match the game has a table of its own; below it what that lacks, for up to four players */
#define MATCH_X 130
#define MATCH_W 380
#define MATCH_H (38 + bf_score.count * 20)
#define MATCH_Y (404 - MATCH_H)

static void drawMatch(void)
{
	const bf_scoreRow *r;
	int i, y = MATCH_Y + 32;
	unsigned int colour;

	panel(MATCH_X, MATCH_Y, MATCH_W, MATCH_H);
	draw(&bf_small, MATCH_X + 252 - width(&bf_small, "Headshots"), MATCH_Y + 8, "Headshots", PALE, UNDER);
	draw(&bf_small, MATCH_X + 364 - width(&bf_small, "Matches won"), MATCH_Y + 8, "Matches won", PALE, UNDER);
	for (i = 0; i < BF_PLAYERS; i++) {
		r = &bf_score.rows[i];
		if (!r->here)
			continue;
		colour = r->mine ? WHITE : PALE;
		draw(&bf_small, MATCH_X + 16, y, r->name, colour, UNDER);
		number(MATCH_X + 252, y, r->heads, "", colour, UNDER);
		number(MATCH_X + 364, y, r->wins, "", colour, UNDER);
		y += 20;
	}
}

/* who is here, while BACK is held */
#define LIST_X 120
#define LIST_Y 122
#define LIST_W 400
#define LIST_H (86 + list.count * 22)
static bf_playerList list = { 0 };

static int listShows(void)
{
	if (screen.listAt && ((int)GetTickCount() - screen.listAt > 150 || gameState() != 5 || bf_score.shown))
		screen.listAt = 0;
	return screen.listAt && !screen.open && bf_players(&list);
}

static void drawList(void)
{
	const bf_playerRow *r;
	int i, k, y = LIST_Y + 58, ping = bf_room.rtt;
	unsigned int under;
	char name[sizeof(r->name)];

	panel(LIST_X, LIST_Y, LIST_W, LIST_H);
	middle(&bf_large, LIST_X, LIST_W, LIST_Y + 6, "PLAYERS", WHITE, 0xFF144898);
	draw(&bf_small, LIST_X + 236 - width(&bf_small, "Kills"), LIST_Y + 38, "Kills", PALE, UNDER);
	draw(&bf_small, LIST_X + 296 - width(&bf_small, "Lost"), LIST_Y + 38, "Lost", PALE, UNDER);
	draw(&bf_small, LIST_X + 382 - width(&bf_small, "Ping"), LIST_Y + 38, "Ping", PALE, UNDER);
	for (i = 0; i < list.count; i++, y += 22) {
		r = &list.rows[i];
		under = r->mine ? 0xFF1C5088 : 0xFF0C2450;
		box(LIST_X + 10, y, LIST_W - 20, 20, under);
		strcpy(name, r->name);
		for (k = strlen(name); k > 1 && width(&bf_small, name) > 164; )
			name[--k] = 0;
		draw(&bf_small, LIST_X + 18, y + 2, name, WHITE, under);
		number(LIST_X + 236, y + 2, r->kills, "", WHITE, under);
		number(LIST_X + 296, y + 2, r->deaths, "", WHITE, under);
		if (r->mine)
			draw(&bf_small, LIST_X + 382 - width(&bf_small, "here"), y + 2, "here", PALE, under);
		else if (bf_room.state != BF_TOGETHER)
			draw(&bf_small, LIST_X + 382 - width(&bf_small, "gone"), y + 2, "gone", RED, under);
		else
			number(LIST_X + 382, y + 2, ping, " ms", ping < 80 ? GREEN : ping < 160 ? YELLOW : RED, under);
	}
	middle(&bf_small, LIST_X, LIST_W, LIST_Y + LIST_H - 22, bf_room.state != BF_TOGETHER ? "The other Xbox is gone" :
		bf_room.direct ? "Connected directly" : "Connected through the server", PALE, UNDER);
}

typedef DWORD *(__stdcall *makeSpace)(DWORD, DWORD);
#define gameMakeSpace ((makeSpace)0x371E10)
#define gameAlloc (*(void *(__cdecl **)(unsigned int))0x3BC650)
#define gameFree (*(void (__cdecl **)(void *))0x3BC654)

typedef struct sheet {
	unsigned char *memory;                  /* from the game's pool, which is one piece of real memory */
	unsigned int drawn;                     /* what it shows, in short */
	int hidden;                             /* frames without it */
} sheet;
static sheet canvas = { 0 }, slip = { 0 }, side = { 0 };     /* our box; the word over everything; the blade */

static void rest(sheet *s)
{
	if (s->memory && ++s->hidden > 30) {                /* the chip has long finished with it */
		gameFree(s->memory);
		s->memory = NULL;
	}
}

static int ready(sheet *s, int lines)
{
	s->hidden = 0;
	if (!s->memory) {
		s->memory = (unsigned char *)gameAlloc(LINE * 4 * lines + 64);
		s->drawn = 0;
	}
	return s->memory != NULL;
}

static unsigned int shows(void)
{
	unsigned int h = 2166136261u;
	const char *p;

#define MIX(v) h = (h ^ (unsigned int)(v)) * 16777619u
	if (bf_score.page) { MIX(bf_score.tick); MIX(bf_score.done); MIX(bf_score.won); MIX(bf_score.page + 7); return h | 1; }
	if (screen.listAt && !screen.open) {
		for (p = (const char *)&list; p < (const char *)(&list + 1); p++) MIX(*p);
		MIX(bf_room.rtt); MIX(bf_room.direct); MIX(bf_room.state);
		return h | 1;
	}
	MIX(screen.open); MIX(bf_room.state); MIX(bf_room.error); MIX(bf_room.wanted);
	MIX(bf_social.state);
	if (screen.open >= FRIENDS)
		return (h ^ bf_friendsShows()) | 1;
	if (screen.open > CODE) {
		MIX(screen.own); MIX(screen.sign); MIX(screen.wrong);
		for (p = screen.address; *p; p++) MIX(*p);
		for (p = bf_server.address; *p; p++) MIX(*p);
	} else if (screen.open) {
		MIX(screen.key); MIX(screen.tried); MIX(screen.count);
		for (p = screen.code; *p; p++) MIX(*p);
	} else
		for (p = bf_room.code; *p; p++) MIX(*p);
	return h | 1;
}

static void copyPart(const sheet *from, int line, int fx, int fy, D3DSurface *to, int x, int y, int w, int h)
{
	DWORD **device = gameDevice, *p = device[0];
	int k = ((int)from->memory + 63 & ~63) & 0x03FFFFFF;

	if (p >= device[1])
		p = gameMakeSpace(gameQueueSize >> 1, gameQueueSize);
	p[0] = 0x00086308;                                  /* where from, where to */
	p[1] = k;
	p[2] = to->Data;
	p[3] = 0x00086300;                                  /* 32 bits a point, bytes a line of both */
	p[4] = 10;
	p[5] = ((to->Size >> 24) + 1) * 64 << 16 | line * 4;
	p[6] = 0x000C4300;                                  /* corners and size: go */
	p[7] = fy << 16 | fx;
	p[8] = y << 16 | x;
	p[9] = h << 16 | w;
	device[0] = p + 10;
}

static void copy(const sheet *from, D3DSurface *to, int x, int y, int w, int h) { copyPart(from, LINE, 0, 0, to, x, y, w, h); }

/* the newer build, from the right. It is drawn once; the chip moves it, a piece for every few lines whose edge is at the same place */
#define SIDE_LINE 336
static void bladeShow(D3DSurface *s)
{
	int out = bf_bladeOut(), y, n, edge, high = min(480, (int)(s->Size >> 12 & 0xFFF) + 1);

	if (out >= BF_BLADE_W) {
		rest(&side);
		return;
	}
	if (!ready(&side, SIDE_LINE * 480 / LINE)) {
		if (screen.open == UPDATE)                      /* no memory: nobody is to answer what cannot be seen */
			close();
		return;
	}
	if (side.drawn != bf_updateShows() + 1) {
		side.drawn = bf_updateShows() + 1;
		pitch = SIDE_LINE;
		picture = (unsigned int *)((int)side.memory + 63 & ~63) - BF_BLADE_X;
		bf_updateDraw();
		__asm wbinvd
	}
	for (y = 0; y < high; y += n) {
		edge = bf_bladeBend(y);
		for (n = 1; y + n < high && bf_bladeBend(y + n) == edge; n++)
			;
		if (out + edge < BF_BLADE_W)
			copyPart(&side, SIDE_LINE, edge, y, s, BF_BLADE_X + out + edge, y, BF_BLADE_W - out - edge, n);
	}
}

/* just before the flip */
void __cdecl bf_picture(void)
{
	D3DSurface *s = gameSurface;
	int game = gameState(), host = 0, held, x, y, w, h;

	if (bf_mode == BF_ONLINE && (game == 2 || game == 1))
		host = bf_room.state != BF_TOGETHER || (int)GetTickCount() - screen.shownSince < 4000;
	if (!s || (s->Size & 0xFFF) + 1 != WIDTH || (s->Format >> 8 & 0xFF) != D3DFMT_LIN_A8R8G8B8 && (s->Format >> 8 & 0xFF) != D3DFMT_LIN_X8R8G8B8) {
		rest(&canvas);
		rest(&slip);
		rest(&side);
		return;
	}
	bladeShow(s);
	x = (WIDTH - BF_NOTE_W) / 2;
	y = host && !screen.open && !bf_score.page ? 112 : 34;
	if (bf_noteShows() && ready(&slip, BF_NOTE_H)) {
		if (slip.drawn != (unsigned int)(bf_noteShows() + y)) {
			slip.drawn = bf_noteShows() + y;
			pitch = LINE;
			picture = (unsigned int *)((int)slip.memory + 63 & ~63) - (y * LINE + x);
			bf_noteDraw(x, y);
			__asm wbinvd
		}
		copy(&slip, s, x, y, BF_NOTE_W, BF_NOTE_H);
	} else if (!bf_noteShows())
		rest(&slip);
	held = !bf_score.page && listShows();
	if (screen.open == UPDATE || !(screen.open || host || bf_score.page || held)) {
		rest(&canvas);
		return;
	}
	if (!ready(&canvas, TALLEST))
		return;
	x = screen.open ? 110 : 74;
	y = screen.open ? 88 : 50;
	w = screen.open ? 420 : 492;
	h = screen.open ? TALLEST : 54;
	if (bf_score.page == 2) {
		x = MATCH_X;
		y = MATCH_Y;
		w = MATCH_W;
		h = MATCH_H;
	} else if (bf_score.page) {
		x = SCORE_X;
		y = SCORE_Y;
		w = SCORE_W;
		h = SCORE_H;
	} else if (held) {
		x = LIST_X;
		y = LIST_Y;
		w = LIST_W;
		h = LIST_H;
	}
	if (canvas.drawn != shows()) {
		canvas.drawn = shows();
		pitch = LINE;
		picture = (unsigned int *)((int)canvas.memory + 63 & ~63) - (y * LINE + x);
		if (bf_score.page == 2)
			drawMatch();
		else if (bf_score.page)
			drawScore();
		else if (held)
			drawList();
		else if (screen.open == CODE)
			drawCode();
		else if (screen.open == SERVER)
			drawServer();
		else if (screen.open >= FRIENDS)
			bf_friendsDraw();
		else if (screen.open)
			drawAddress();
		else
			drawHost();
		__asm wbinvd                                    /* the chip reads the memory, not the processor's cache */
	}
	copy(&canvas, s, x, y, w, h);
}

/* in place of the game's call of its flip, 0x36DF50, which takes eax */
__declspec(naked) void bf_flipHook(void)
{
	__asm {
		pushad
		call bf_picture
		popad
		push 36DF50h
		ret
	}
}
