/* A third part in the menus CAMPAIGN TYPE, DEATHMATCH TYPE and SQUAD DEATHMATCH TYPE: ONLINE PLAY, below SYSTEM LINK.
The game builds a screen from a description that stays in memory. For these three it gets a longer one of ours: its own buttons and texts moved
closer together, and copies of the two of SYSTEM LINK, and FRIENDS (bf_friends.c). So everything behind them (what they open, how they look and sound) is the game's; which
network it then uses is decided when one of them is chosen (bf_mode). */
#include <xtl.h>
#include "bf.h"
#include "bf_draw.h"

#define BUTTONS 8
#define TEXTS 12
#define HEADING 0x0BFD0001                  /* names of ours; those of the game are checksums */
#define HOST_TEXT 0x0BFD0002
#define JOIN_TEXT 0x0BFD0003
#define HOST_ITEM 0x0BFD0004                /* only while the screen is being built */
#define JOIN_ITEM 0x0BFD0005
#define FRIENDS_ITEM 0x0BFD0006
#define FRIENDS_TEXT 0x0BFD0007
#define MAIN 0xF228042F                     /* the main menu, and its buttons that lead to the three */

typedef struct button {                     /* 0x50 bytes */
	unsigned int id;
	float x, y, w, h;
	unsigned int *style, unused1, *look, *lookEnd, *lookMost, text, copyOf;
	unsigned int *action, *next, *nextEnd, *nextMost, unused2, *shown,     /* next: which screen it leads to */ *shownEnd, *shownMost;
} button;

typedef struct text {                       /* 0x2C bytes */
	unsigned int id;
	float x, y, w, h;
	unsigned int *style, unused, *look, *lookEnd, *lookMost, text;
} text;

typedef struct menu {
	unsigned int screen;
	button buttons[BUTTONS];
	text texts[TEXTS];
	int count;                              /* of the game's buttons; host, join and friends are the last three */
	unsigned int links[3][2];
	unsigned int hostText, joinText;        /* the game's words about System Link */
} menu;

typedef char buttonIsRight[sizeof(button) == 0x50 ? 1 : -1];
typedef char textIsRight[sizeof(text) == 0x2C ? 1 : -1];

static menu menus[3] = { { 0xF9728897 }, { 0x1854A812 }, { 0xEC00D7FA } };
static unsigned int kept[4];                /* the game's own, while ours are in their place */
static menu *building = NULL;
int bf_kind = 0;
static const unsigned int mainButtons[3] = { 0xEEC14341, 0x14546F18, 0xE33AAC9B };

bf_serverChoice bf_server = { 0x31534642, 0, "" };          /* "BFS1" */
#define FILE_NAME "T:\\bf_server.bin"

#define gameCampaign (*(unsigned char **)(*(unsigned char **)0x469B58 + 8))
typedef int (__cdecl *buildScreen)(void *, unsigned int *);
#define gameBuildScreen ((buildScreen)0xFD9A0)

/* ---- the server ---- */

static void serverUse(void)
{
	memset(bf_room.address, 0, 4);
	bf_room.port = 7475;
	strcpy(bf_room.server, "play.xboxhomebrew.store");
}

/* "name", "10.0.0.5" or either with ":port" */
int bf_serverSet(int own, const char *address)
{
	char name[BF_SERVER];
	unsigned char ip[4];
	int n = 0, i, dots = 0, digits = 0, value = 0, number = 1, port = 7475;
	const char *p = address;
	DWORD done;
	HANDLE file;

	if (own) {
		for (; *p && *p != ':'; p++) {
			if (n >= BF_SERVER - 1)
				return 0;
			name[n++] = *p;
			if (*p != '.' && (*p < '0' || *p > '9'))
				number = 0;
		}
		name[n] = 0;
		if (*p == ':') {
			for (port = 0, p++; *p >= '0' && *p <= '9' && port < 65536; p++)
				port = port * 10 + *p - '0';
			if (*p || port < 1 || port > 65535)
				return 0;
		}
		if (!n)
			return 0;
		if (number) {
			for (i = 0; i <= n; i++) {
				if (i < n && name[i] != '.') {
					value = value * 10 + name[i] - '0';
					if (++digits > 3 || value > 255)
						return 0;
				} else {
					if (!digits || dots > 3)
						return 0;
					ip[dots++] = (unsigned char)value;
					digits = value = 0;
				}
			}
			if (dots != 4 || !ip[0])
				return 0;
		}
	}
	bf_lock();
	serverUse();
	if (own) {
		strcpy(bf_room.server, number ? "" : name);
		if (number)
			memcpy(bf_room.address, ip, 4);
		bf_room.port = port;
		if (address != bf_server.address)
			strcpy(bf_server.address, address);
	}
	bf_server.own = own;
	if (bf_room.state != BF_OFF)                        /* one there is no use any more */
		bf_room.wanted = BF_LEAVE;
	bf_unlock();

	file = CreateFile(FILE_NAME, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file != INVALID_HANDLE_VALUE) {
		WriteFile(file, &bf_server, sizeof(bf_server), &done, NULL);
		CloseHandle(file);
	}
	return 1;
}

void bf_serverLoad(void)
{
	bf_serverChoice got;
	DWORD size = 0;
	HANDLE file = CreateFile(FILE_NAME, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);

	if (file == INVALID_HANDLE_VALUE)
		return;
	if (!ReadFile(file, &got, sizeof(got), &size, NULL) || size != sizeof(got) || got.magic != bf_server.magic)
		got.magic = 0;
	CloseHandle(file);
	if (!got.magic)
		return;
	got.address[BF_SERVER - 1] = 0;
	bf_server = got;
	if (got.own && !bf_serverSet(1, bf_server.address))
		bf_server.own = 0;
}

/* ---- the words ---- */

static unsigned short words[256];

static unsigned short *add(unsigned short *to, const char *s)
{
	while (*s && to < words + 255)
		*to++ = (unsigned char)*s++;
	*to = 0;
	return to;
}

/* the texts of the game that speak of System Link, for when it is the other: kept, as the game may hold on to one */
static const struct { unsigned int name; const char *words; } instead[] = {
	{ 0x00F801EF, "Connection lost. Your friend has left, or the network is unavailable." },
	{ 0x030229CE, "Are you sure you want to terminate the online game?" },
	{ 0x0884F941, "Are you sure you want to terminate the online game and lose your progress with this chapter?" },
	{ 0x17781B28, "Looking for your friend's game." },
	{ 0x1EE7A868, "Unable to host online game." },
	{ 0x1FA7AE77, "Are you sure you want to leave the online game?" },
	{ 0xE76F4DA1, "Leave online game?" },
	{ 0xE9A26C73, "Joining ..." }
};
static unsigned short online[sizeof(instead) / sizeof(*instead)][100];

/* the text with this name: ours, or the game's with some more, or the game's. Those in `words` are used up before the next one is asked for */
const unsigned short *__cdecl bf_text(unsigned int name, const unsigned short *game)
{
	unsigned short *p = words;
	int i, k;

	for (i = 0; bf_mode == BF_ONLINE && i < sizeof(instead) / sizeof(*instead); i++) {
		if (name != instead[i].name)
			continue;
		for (k = 0; instead[i].words[k]; k++)
			online[i][k] = (unsigned char)instead[i].words[k];
		return online[i];
	}

	if (name == HEADING)
		add(p, "ONLINE PLAY");
	else if (name == HOST_ITEM)
		add(p, "HOST ONLINE");
	else if (name == JOIN_ITEM)
		add(p, "JOIN ONLINE");
	else if (name == FRIENDS_ITEM)
		add(p, "FRIENDS");
	else if (name == FRIENDS_TEXT)
		add(p, "See who is playing, invite a friend or join one.\n\nWith your account on xboxhomebrew.store.");
	else if (name == HOST_TEXT || name == JOIN_TEXT) {
		p = add(p, name == HOST_TEXT ? "Play with a friend over the Internet, 2 Xbox consoles. You get a room code to give to your friend."
			: "Play with a friend over the Internet, 2 Xbox consoles. You type in the room code that your friend got.");
		p = add(p, "\n\nServer: ");
		p = add(p, bf_server.own ? bf_server.address : "xboxhomebrew.store");
		p = add(p, "\nPress X to change it.");
		if (bf_updateNew[0]) {
			p = add(p, "\n\nBuild ");
			p = add(p, bf_updateNew);
			add(p, " is out. Press Y to get it.");
		}
	} else if (building && (name == building->hostText || name == building->joinText)) {
		while (*game && p < words + 160)
			*p++ = *game++;
		add(p, "\n\nEvery console needs Brute Force DX.");
	} else
		return game;
	return words;
}

/* the game's 0x1E97C0, whose start leads to ours: ebx points to the name of a text, eax is the text */
static __declspec(naked) void gameText(void)
{
	__asm {
		push ecx
		mov eax, ds:[469970h]
		push 1E97C6h
		ret
	}
}

__declspec(naked) void bf_textHook(void)
{
	__asm {
		push ecx
		push edx
		call gameText
		push eax
		push dword ptr [ebx]
		call bf_text
		add esp, 8
		pop edx
		pop ecx
		ret
	}
}

/* ---- the description ---- */

static void make(menu *m, const button *b, int buttons, const text *t, int texts)
{
	int alone = buttons - 2, i;
	float y = 117.0f, step = alone > 1 ? 22.0f : 25.0f, gap = alone > 1 ? 26.0f : 32.0f, first = alone > 1 ? 25.0f : 29.0f;

	m->count = buttons;
	memcpy(m->buttons, b, buttons * sizeof(*b));
	memcpy(m->texts, t, texts * sizeof(*t));
	m->hostText = t[texts - 2].text;
	m->joinText = t[texts - 1].text;
	for (i = 0; i < 3; i++) {
		button *n = &m->buttons[buttons + i];
		unsigned int item = i == 2 ? FRIENDS_ITEM : HOST_ITEM + i, words = i == 2 ? FRIENDS_TEXT : HOST_TEXT + i;

		*n = m->buttons[alone + (i & 1)];
		n->id = n->text = item;
		if (i == 2)
			n->next = n->nextEnd = n->nextMost = NULL;
		m->links[i][0] = words;
		m->links[i][1] = n->shown[1];
		n->shown = m->links[i];
		n->shownEnd = n->shownMost = m->links[i] + 2;
		m->texts[texts + 1 + i] = t[texts - 2 + (i & 1)];
		m->texts[texts + 1 + i].id = m->texts[texts + 1 + i].text = words;
	}
	m->texts[texts] = t[2];
	m->texts[texts].id = m->texts[texts].text = HEADING;

	m->texts[1].y = y;
	y += first;
	for (i = 0; i < alone; i++, y += step)
		m->buttons[i].y = y;
	y += gap - step;
	m->texts[2].y = y;
	y += first;
	for (i = 0; i < 2; i++, y += step)
		m->buttons[alone + i].y = y;
	y += gap - step;
	m->texts[texts].y = y;
	y += first;
	for (i = 0; i < 3; i++, y += step)
		m->buttons[buttons + i].y = y;
}

/* in place of the game's 0xFD9A0 where it builds a screen; what it reads is 0x20 into the description of the screen */
int __cdecl bf_buildHook(void *screen, unsigned int *what)
{
	int i, buttons = (what[5] - what[4]) / sizeof(button), texts = (what[15] - what[14]) / sizeof(text);

	building = NULL;
	for (i = 0; i < 3; i++)
		if (what[-8] == menus[i].screen && buttons >= 3 && buttons <= BUTTONS - 3 && texts >= 6 && texts <= TEXTS - 4)
			building = &menus[i];
	if (building) {
		make(building, (const button *)what[4], buttons, (const text *)what[14], texts);
		kept[0] = what[4];
		kept[1] = what[5];
		kept[2] = what[14];
		kept[3] = what[15];
		what[4] = (unsigned int)building->buttons;
		what[5] = (unsigned int)(building->buttons + buttons + 3);
		what[14] = (unsigned int)building->texts;
		what[15] = (unsigned int)(building->texts + texts + 4);
	}
	return gameBuildScreen(screen, what);
}

static void named(unsigned char *element, unsigned int id)
{
	*(unsigned int *)(element + 0x24) = id;
	__asm {
		mov ecx, element
		mov eax, [ecx]
		call dword ptr [eax + 2Ch]
	}
}

/* after the buttons have found their texts by name: ours now get the names of the two that they copy, by which the game knows what they do */
void __cdecl bf_built(unsigned char *screen, unsigned int *definition)
{
	unsigned int **e;
	menu *m = building;

	building = NULL;
	if (!m)
		return;
	definition[12] = kept[0];
	definition[13] = kept[1];
	definition[22] = kept[2];
	definition[23] = kept[3];
	for (e = *(unsigned int ***)(screen + 0x74); e < *(unsigned int ***)(screen + 0x78); e++)
		if ((*e)[9] == HOST_ITEM || (*e)[9] == JOIN_ITEM || (*e)[9] == FRIENDS_ITEM)
			named((unsigned char *)*e, m->buttons[m->count - ((*e)[9] == HOST_ITEM ? 2 : 1)].id);
}

/* in place of the game's 0xFC150, which ties the texts to the buttons: eax is the description, the screen is on the stack */
__declspec(naked) void bf_builtHook(void)
{
	__asm {
		push eax
		push dword ptr [esp + 8]
		mov ecx, 0FC150h
		call ecx
		add esp, 4
		push dword ptr [esp + 8]
		call bf_built
		add esp, 8
		ret
	}
}

/* ---- what is chosen ---- */

/* a button was pressed, in any menu. 1: it was ours alone */
int __cdecl bf_chosen(unsigned char *element)
{
	unsigned char *screen = *(unsigned char **)(element + 4);
	int i, k;

	for (i = 0; screen && i < 3; i++) {
		if (*(unsigned int *)(screen + 0x24) != menus[i].screen)
			continue;
		k = (*(int *)(element + 0x60) - 0x30 - (int)menus[i].buttons) / (int)sizeof(button) - menus[i].count;
		if (k == 2) {
			bf_friendsOpen();
			return 1;
		}
		bf_kind = i;
		bf_mode = k == 0 || k == 1 ? BF_ONLINE : k == -2 || k == -1 ? BF_LINK : BF_ALONE;
	}
	return 0;
}

/* in place of the game's 0xF8AB0 in the table of what its menus answer to */
__declspec(naked) void bf_chosenHook(void)
{
	__asm {
		push ecx
		push dword ptr [esp + 8]
		call bf_chosen
		add esp, 4
		pop ecx
		test eax, eax
		jnz ours
		push 0F8AB0h
		ret
	ours:
		mov al, 1
		ret 4
	}
}

static unsigned int *topScreen(void)
{
	unsigned int *manager;

	if (!*(unsigned char **)0x469B58 || !gameCampaign)
		return 0;
	manager = *(unsigned int **)(gameCampaign + 0x5C4);
	if (!manager || !manager[2] || !manager[3])
		return 0;
	return ((unsigned int ***)manager[2])[1][2];
}

unsigned int bf_menuTop(void)
{
	unsigned int *screen = topScreen();

	return screen ? screen[9] : 0;
}

int bf_menuOpen(void)
{
	unsigned int id = bf_menuTop();
	int i;

	for (i = 0; i < 3; i++)
		if (id == menus[i].screen)
			return 1;
	return 0;
}

/* 0x39E140: the sort of element that can be chosen; bit 0 of +0x28: it is the one now */
int bf_menuLead(int kind)
{
	unsigned int *screen = topScreen(), **e, id = 0;
	int i = 0, now = -1, want = -1;

	if (!screen || !screen[29])
		return 0;
	if (screen[9] == MAIN)
		id = mainButtons[kind];
	else if (screen[9] != menus[kind].screen)
		return bf_menuOpen() ? NO : 0;                      /* back from another of the three */
	for (e = (unsigned int **)screen[29]; e < (unsigned int **)screen[30]; e++) {
		if (**e != 0x39E140)
			continue;
		if ((*e)[10] & 1)
			now = i;
		if (id ? (*e)[9] == id : (*e)[24] == (unsigned int)&menus[kind].buttons[menus[kind].count + 1] + 0x30)
			want = i;
		i++;
	}
	if (want < 0)
		return 0;
	return now == want ? YES : now < want ? DOWN : UP;
}

static void __cdecl setText(void *element, const unsigned short *s)
{
	__asm {
		push esi
		push edi
		mov esi, element
		mov edi, s
		mov eax, 10A7D0h
		call eax
		pop edi
		pop esi
	}
}

/* the server has changed: say so in the menu that is open */
void bf_menuRefresh(void)
{
	unsigned int *manager, **last, **e;

	if (!bf_menuOpen())
		return;
	manager = *(unsigned int **)(gameCampaign + 0x5C4);
	last = (unsigned int **)((unsigned int **)manager[2])[1];
	for (e = (unsigned int **)last[2][29]; e < (unsigned int **)last[2][30]; e++)
		if ((*e)[9] == HOST_TEXT || (*e)[9] == JOIN_TEXT)
			setText(*e, bf_text((*e)[9], NULL));
}
