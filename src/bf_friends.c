/* Friends, messages, game nights, invites, what friends see, match results and achievements: the store's part (netplay's online_store.c and docs/SOCIAL.md there) in this game.
The talking is done on the room's thread; everything else here runs on the game's own, with the lock held where the two meet. Nothing of it is part
of what the consoles calculate alike */
#include <xtl.h>
#include "bf.h"
#include "bf_draw.h"
#include "online_store.h"

#define GAME "bruteforce"
#define ROWS 7                              /* that fit on the page */
#define MOST (SOCIAL_CALLS + SOCIAL_NOTES + SOCIAL_PLANS + SOCIAL_ASKS + SOCIAL_FRIENDS + MET + 1)
#define MET 3
#define SIGNS 38
#define SIGNS_ROW 10
#define TYPED 64                            /* of a message typed here: two lines */
#define KEYS 48
#define KEYS_ROW 12
#define READY 6
#define LINES 7                             /* of a message on its page */
#define NOTES 5
#define NOTE_MS 5000
#define PENDING_MS (5 * 60000)
#define FACES (ROWS + 5)                    /* pictures that are kept */

typedef struct string { unsigned short length, room; char *text; } string;
LONG __stdcall IoCreateSymbolicLink(string *, string *);
LONG __stdcall IoDeleteSymbolicLink(string *);

#define gameNetwork (*(unsigned char **)0x46995C)
#define gameWorld (*(unsigned char **)0x469AAC)
#define gameTick (*(int *)0x4698D0)
#define gameSeed (*(unsigned int *)0x46CFD8)
#define gameCampaign (*(unsigned char **)(*(unsigned char **)0x469B58 + 8))
#define MISSIONS 0x17506391                 /* the three sorts of its list of missions and maps */
#define MATCHES 0x120785EF
#define SQUADS 0xEFB18D28

enum { ROW_INVITE, ROW_NOTE, ROW_PLAN, ROW_ASK, ROW_FRIEND, ROW_MET, ROW_ADD };
typedef struct row { int kind, online, open, face; unsigned int color; char name[SOCIAL_NAME], id[9], text[80]; } row;

bf_socialState bf_social = { 0 };
static char key[161] = "";                  /* link.txt's text, between reading it and using it */
static char version[12] = "";
static row rows[MOST];
static int count = 0, at = 0, moved = 0, top = 0, state = 0, down = 0, more = 0, sure = 0;
static char user[64] = "";
static social_face faces[FACES] = { 0 };
static struct { int face; unsigned int color; char title[32]; } own = { 0 };    /* what this player wears */
static char met[MET][SOCIAL_NAME] = { "" };
static struct { char head[48], text[96]; } notes[NOTES];
static int noteCount = 0;
static int noteSince = 0;
static int noteFace = 0;                    /* of the one that is shown: 1 it is somebody's who has a picture, 2 and it is here */
static struct {
	int on, since, pressed, stable;         /* a code is there; when; its Join Online was pressed */
	int kind;                               /* 0 campaign, 1 deathmatch, 2 squad deathmatch */
	char code[NP_CODE_SIZE + 1];
	char wish[SOCIAL_NAME];                 /* asked this friend to let us in */
	int told;                               /* of which it was said that the menu is not the right one */
} joining = { 0 };
static const char signs[SIGNS + 1] = "1234567890abcdefghijklmnopqrstuvwxyz-_";
static char typed[SOCIAL_NAME] = "";
static int sign = 0;
static const char keys[KEYS + 1] = "1234567890-'abcdefghijklmnopqrstuvwxyz.,?!:;()+/";
static const char *ready[READY] = { "Want to play some co-op?", "On my way!", "Give me 5 minutes", "Not now, maybe later", "Good game!", "Same time tomorrow?" };
static char message[TYPED + 1] = "", who[SOCIAL_NAME] = "";     /* what is typed, and for whom */
static social_note reading = { 0 };
static int letter = 0, choice = 0, from = FRIENDS;                 /* the page a message is written from */

/* ---- words ---- */

static void put(char *to, int size, const char *s)
{
	int n = strlen(to);

	while (*s && n < size - 1)
		to[n++] = *s++;
	to[n] = 0;
}

static void putNumber(char *to, int size, int n)
{
	char s[12], *p = s + 11;

	if (n < 0)
		n = 0;
	*p = 0;
	do
		*--p = (char)('0' + n % 10);
	while ((n /= 10) != 0);
	put(to, size, p);
}

static void note(const char *head, const char *a, const char *b)
{
	if (noteCount == NOTES) {               /* the one that is shown stays */
		memmove(&notes[1], &notes[2], sizeof(notes[0]) * (NOTES - 2));
		noteCount--;
	}
	notes[noteCount].head[0] = notes[noteCount].text[0] = 0;
	put(notes[noteCount].head, sizeof(notes[0].head), head);
	put(notes[noteCount].text, sizeof(notes[0].text), a);
	put(notes[noteCount].text, sizeof(notes[0].text), b);
	if (!noteCount++)
		noteSince = GetTickCount();
}

/* the store writes UTF-8, our letters are ASCII */
static void plain(char *to, int size, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	int n = 0;

	while (*p && n < size - 1) {
		if (*p < 0x80) {
			to[n++] = *p < 32 ? ' ' : (char)*p;
			p++;
			continue;
		}
		to[n++] = p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x98 || p[2] == 0x99) ? '\'' : p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x93 || p[2] == 0x94) ? '-' : '?';
		for (p++; (*p & 0xC0) == 0x80; p++)
			;
	}
	to[n] = 0;
}

void bf_note(const char *head, const char *text) { note(head, text, ""); }

/* ---- the room's thread ---- */

/* before it takes the lock: the disk may have to start turning. Proteus wrote the file on E:, which a game does not have by itself */
void bf_socialFile(void)
{
	static char linkText[] = "\\??\\E:", deviceText[] = "\\Device\\Harddisk0\\Partition1\\";
	string link, device;
	char got[161];
	DWORD size = 0;
	HANDLE file;

	if (bf_social.file != 1)
		return;
	link.text = linkText;
	link.length = sizeof(linkText) - 1;
	link.room = sizeof(linkText);
	device.text = deviceText;
	device.length = sizeof(deviceText) - 1;
	device.room = sizeof(deviceText);
	IoCreateSymbolicLink(&link, &device);
	file = CreateFile(LINK_FILE, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (file != INVALID_HANDLE_VALUE) {
		if (!ReadFile(file, got, sizeof(got) - 1, &size, NULL))
			size = 0;
		CloseHandle(file);
	}
	IoDeleteSymbolicLink(&link);
	got[size] = 0;
#ifdef BF_TEST
	if (bf_social.testKey[0])
		strcpy(got, bf_social.testKey);
#endif
	strcpy(key, got);
	memset(got, 0, sizeof(got));
	bf_social.file = 2;
}

/* with the lock held. System Link has the network chip for itself */
void bf_socialNet(void)
{
	int now = GetTickCount();

	if (bf_mode == BF_LINK || bf_linked) {
		if (online_store_running())
			online_store_stop();
		if (bf_social.state != SOCIAL_NOT_LINKED)
			bf_social.state = SOCIAL_OFF;
		bf_social.tried = now - 13000;                              /* soon after it is over */
		return;
	}
	if (!bf_social.wanted)
		return;
#ifdef BF_TEST
	if (!bf_social.testPort)                                    /* no test may talk to the real store */
		return;
#endif
	if (!online_store_running()) {
		if (bf_social.file == 2) {
			bf_social.file = 0;
			if (!version[0])
				putNumber(version, sizeof(version), bf_build);
#ifdef BF_TEST
			online_store_start(GAME, version, "", bf_social.testAddress, (uint16_t)bf_social.testPort, key);
#else
			online_store_start(GAME, version, NULL, NULL, 0, key);
#endif
			if (online_store_running()) {
				online_social_messages(&online_store);
				online_social_faces(&online_store, faces, FACES);
			}
			memset(key, 0, sizeof(key));
			bf_social.state = online_store.state;
			bf_social.tried = now;
		} else if (!bf_social.file && (bf_social.again || !bf_social.tried || bf_social.state != SOCIAL_NOT_LINKED && now - bf_social.tried > 15000)) {
			bf_social.again = 0;
			bf_social.file = 1;
		}
		return;
	}
	online_store_poll();
	bf_social.state = online_store.state;
	if (online_store.state == SOCIAL_NOT_LINKED || online_store.state == SOCIAL_REFUSED)
		online_store_stop();
}

/* ---- where the player is ---- */

/* the place of the mission or map in the game's list, from 0, and its sort. The name of a part ("M01_b") is at +0x660 of the campaign */
static int mission(unsigned int *sort, const char **name)
{
	unsigned char *campaign = gameCampaign, *list, *m, *p;
	const char *s, *part;
	int i;

	if (!campaign || !(list = *(unsigned char **)(campaign + 0x574)) || *(unsigned char **)list == list)
		return -1;
	list = *(unsigned char **)(*(unsigned char **)list + 8);
	s = *(unsigned int *)(campaign + 0x674) >= 16 ? *(const char **)(campaign + 0x660) : (const char *)(campaign + 0x660);
	if (!*s)
		return -1;
	for (i = 0, m = *(unsigned char **)(list + 0x90); m && m < *(unsigned char **)(list + 0x94); m += 0x6C, i++)
		for (p = *(unsigned char **)(m + 0x1C); p && p < *(unsigned char **)(m + 0x20); p += 0x4C) {
			part = *(unsigned int *)(p + 0x18) >= 16 ? *(const char **)(p + 4) : (const char *)(p + 4);
			if (!_stricmp(part, s)) {
				*sort = *(unsigned int *)(m + 0x10);
				*name = part;
				return i;
			}
		}
	return -1;
}

/* what is being played. Taken when it starts: with the win the campaign is already at its next mission */
static struct { int number; unsigned int sort; const char *name; } played = { -1, 0, "x" };

static void remember(void)
{
	unsigned int sort = 0;
	const char *name = "x";
	int i;

	if (bf_score.shown || gameTick <= 0 || gameTick > 60 && played.number >= 0 || !gameWorld)
		return;
	i = mission(&sort, &name);
	if (i < 0)
		return;
	played.number = i;
	played.sort = sort;
	played.name = name;
}

static void where(void)
{
	static int last = 0, turned = 0;
	int now = GetTickCount(), game = gameNetwork ? *(int *)(gameNetwork + 0x1C) : 0, i;
	char text[64] = "";

	if (gameTick != last) {
		last = gameTick;
		turned = now;
	}
	if (gameWorld && *(unsigned char **)(gameWorld + 0xC4C) && last && now - turned < 3000 && !bf_menuTop()) {
		i = played.number;
		if (i < 0)
			put(text, sizeof(text), "Playing");
		else if (played.sort == MISSIONS) {
			put(text, sizeof(text), bf_mode == BF_ONLINE ? "Online co-op, mission " : "Mission ");
			putNumber(text, sizeof(text), i + 1);
		} else {
			put(text, sizeof(text), played.sort == SQUADS ? "Squad deathmatch" : "Deathmatch");
			put(text, sizeof(text), bf_mode == BF_ONLINE ? " online" : "");
		}
		online_social_at(&online_store, SOCIAL_PLAYING, text, 0);
	} else if (bf_mode == BF_ONLINE && (game == 1 || game == 2)) {
		i = bf_room.state == BF_WAITING;
		put(text, sizeof(text), i ? "Waiting for a friend: " : "Getting ready: ");
		put(text, sizeof(text), bf_kind == 2 ? "squad deathmatch" : bf_kind ? "deathmatch" : "co-op");
		online_social_at(&online_store, SOCIAL_LOBBY, text, i && bf_room.hosting);
	} else if (bf_score.shown && bf_mode == BF_ONLINE && bf_room.state == BF_TOGETHER)
		online_social_at(&online_store, SOCIAL_PLAYING, "Looking at the scores", 0);
	else if (now - turned > 8000 || bf_menuTop())                                      /* (a mission is loading) */
		online_social_at(&online_store, SOCIAL_MENU, "In the menu", 0);
}

/* ---- invites. What is sent: the code without its dashes and a digit, the sort of game; or a ? to be let in ---- */

static const social_friend *friendNamed(const char *name)
{
	int i;

	for (i = 0; i < online_store.count; i++)
		if (online_store.friends[i].online == SOCIAL_HERE && !strcmp(online_store.friends[i].name, name))
			return &online_store.friends[i];
	return NULL;
}

static int invite(const char *name)
{
	const social_friend *f = friendNamed(name);
	char code[SOCIAL_CODE];
	const char *p;
	int n = 0;

	if (!f || bf_room.state != BF_WAITING || !bf_room.hosting)
		return 0;
	for (p = bf_room.code; *p && n < 20; p++)
		if (*p != '-')
			code[n++] = *p;
	code[n++] = (char)('0' + bf_kind);
	code[n] = 0;
	return online_social_invite_friend(&online_store, f, code);
}

static void take(const social_invite *call)
{
	int n = strlen(call->code) - 1;

	if (n < 1 || n > NP_CODE_SIZE || call->code[n] < '0' || call->code[n] > '2')
		return;
	joining.kind = call->code[n] - '0';
	memcpy(joining.code, call->code, n);
	joining.code[n] = 0;
	joining.on = 1;
	joining.pressed = 0;
	joining.wish[0] = 0;
	joining.since = GetTickCount();
	if (bf_opened() == FRIENDS)
		bf_open(CLOSED);
	note(call->from, "Joining the game", "");
}

/* the code that is to be used now, once */
int bf_socialCode(char *code)
{
	if (!joining.on || (int)GetTickCount() - joining.since > PENDING_MS)
		return 0;
	joining.on = 0;
	strcpy(code, joining.code);
	return 1;
}

/* an accepted invite: through the main menu to Join Online of the right sort, as if the player had pressed it */
static void lead(void)
{
	int now = GetTickCount(), game = gameNetwork ? *(int *)(gameNetwork + 0x1C) : 0, i;
	unsigned int screen = bf_menuTop();
	static unsigned int was = 0;

	if (!joining.on)
		return;
	if (now - joining.since > PENDING_MS) {
		joining.on = 0;
		return;
	}
	if (screen != was) {
		was = screen;
		joining.stable = now;
	}
	if (joining.pressed || game || bf_opened() || now - joining.stable < 700)
		return;
	i = bf_menuLead(joining.kind);
	if (i) {
		if (bf_push(i) && i == YES && screen != 0xF228042F)
			joining.pressed = 1;
		joining.stable = now - 400;                                 /* a while until the next */
	} else if (joining.told != joining.since) {
		joining.told = joining.since;
		note("Invite taken", "Go back to the main menu to join", "");
	}
}

/* ---- what comes ---- */

static void calls(void)
{
	social_invite call;
	int i;

	for (i = online_store.invites - 1; i >= 0; i--) {
		call = online_store.calls[i];
		if (call.code[0] == '?') {                                  /* a friend who saw that our room is open */
			online_social_invite_done(&online_store, call.id);
			if (invite(call.from))
				note(call.from, "is coming in", "");
		} else if (joining.wish[0] && !strcmp(joining.wish, call.from)) {
			online_social_invite_done(&online_store, call.id);
			take(&call);
		}
	}
}

static void events(void)
{
	social_event e;
	char text[64];

	while (online_social_next(&online_store, &e)) {
		switch (e.type) {
		case SOCIAL_EVENT_AWARD:
			text[0] = 0;
			put(text, sizeof(text), "Achievement: ");
			put(text, sizeof(text), e.text);
			note(text, e.note, "");
			break;
		case SOCIAL_EVENT_BEST:
			text[0] = 0;
			putNumber(text, sizeof(text), e.number);
			note("Your best on this mission", text, " points");
			break;
		case SOCIAL_EVENT_ASKED: note(e.name, "wants to be friends: see Friends", ""); break;
		case SOCIAL_EVENT_CALL:
			{
				int i;

				for (i = 0; i < online_store.invites; i++)              /* (what calls() has taken is not said twice) */
					if (!strcmp(online_store.calls[i].from, e.name))
						break;
				if (i < online_store.invites)
					note(e.name, "invites you to play: see Friends", "");
			}
			break;
		case SOCIAL_EVENT_MET: {
			int i;

			for (i = 0; i < MET && strcmp(met[i], e.name); i++)
				;
			if (i == MET) {
				memmove(met[1], met[0], sizeof(met[0]) * (MET - 1));
				strcpy(met[0], "");
				put(met[0], SOCIAL_NAME, e.name);
				note(e.name, "played with you: add them in Friends", "");
			}
			break;
		}
		case SOCIAL_EVENT_NOTE: {
			char words[96];

			if (bf_opened() == READ && reading.id == e.number)
				break;
			words[0] = 0;
			if (e.was)
				put(words, sizeof(words), "sent a voice message: see Friends");
			else
				plain(words, sizeof(words), e.text);
			note(e.name, words, "");
			break;
		}
		case SOCIAL_EVENT_PLAN: {
			char title[48], words[48] = "";

			plain(title, sizeof(title), e.text);
			if (e.number) {
				put(words, sizeof(words), "Game night in ");
				putNumber(words, sizeof(words), e.number);
				put(words, sizeof(words), " minutes");
			} else
				put(words, sizeof(words), "Game night, it starts now");
			note(title, words, "");
			break;
		}
		case SOCIAL_EVENT_ERROR: note("Friends", e.text, ""); joining.wish[0] = 0; break;
		case SOCIAL_EVENT_DONE:
			if (!strcmp(e.text, "ask"))
				note(e.name, !strcmp(e.note, "friends") ? "is your friend now" : "was asked", "");
			else if (!strcmp(e.text, "yes"))
				note(e.name, "is your friend now", "");
			else if (!strcmp(e.text, "call") && strcmp(joining.wish, e.name))
				note(e.name, "was invited", "");
			else if (!strcmp(e.text, "say"))
				note(e.name, "has your message", "");
			break;
		}
	}
}

/* ---- the page ---- */

static void add(int kind, const char *name, const char *id, const char *text, int online, int open)
{
	row *r = &rows[count];

	if (count == MOST)
		return;
	count++;
	memset(r, 0, sizeof(*r));
	r->kind = kind;
	put(r->name, sizeof(r->name), name);
	put(r->id, sizeof(r->id), id);
	put(r->text, sizeof(r->text), text);
	r->online = online;
	r->open = open;
}

/* with the lock held. The picture of this name: 0 there is none, 1 it is on its way, 2 it can be drawn */
static int wears(const char *name, unsigned int *color)
{
	const social_look *look = online_social_look_of(&online_store, name);

	*color = look ? look->color : 0;
	return !look || !look->pictured ? 0 : online_social_face_of(&online_store, look, GetTickCount()) ? 2 : 1;
}

/* somebody's picture, or the first letter of the name */
static void drawFace(const char *name, int x, int y, int size)
{
	static const unsigned int colours[8] = { 0xFF7A2E2E, 0xFF7A562A, 0xFF5E6E24, 0xFF2C6E3A, 0xFF246C6C, 0xFF2C4C86, 0xFF56388A, 0xFF7C2E68 };
	const unsigned char *data;
	const char *p;
	char s[2] = { 0, 0 };
	unsigned int h = 0;

	bf_lock();
	data = online_social_face_of(&online_store, online_social_look_of(&online_store, name), GetTickCount());
	if (data)
		bf_face(data, x, y, size);
	bf_unlock();
	if (data)
		return;
	for (p = name; *p; p++)
		h = h * 31 + (unsigned char)*p;
	h = colours[(h ^ h >> 5) & 7];
	bf_box(x, y, size, size, h);
	s[0] = name[0] >= 'a' && name[0] <= 'z' ? (char)(name[0] - 32) : name[0];
	bf_middle(size > 30, x, size, y + (size > 30 ? (size - 24) / 2 : (size - 17) / 2), s, WHITE, h);
}

static void list(void)
{
	row old = rows[at];
	int had = count, i, k;
	char text[80];

	count = 0;
	for (i = online_store.invites - 1; i >= 0; i--)
		add(ROW_INVITE, online_store.calls[i].from, online_store.calls[i].id, "invites you to play", 1, 1);
	for (i = 0; i < online_store.notes; i++) {
		char id[9] = "";

		putNumber(id, sizeof(id), online_store.note[i].id);
		if (online_store.note[i].seconds)
			strcpy(text, "Voice message");
		else
			plain(text, sizeof(text), online_store.note[i].text);
		add(ROW_NOTE, online_store.note[i].from, id, text, 1, 0);
	}
	for (i = 0; i < online_store.plans; i++) {
		char title[SOCIAL_NAME];

		plain(title, sizeof(title), online_store.plan[i].title);
		text[0] = 0;
		if (online_store.plan[i].minutes > 0) {
			put(text, sizeof(text), "Game night in ");
			putNumber(text, sizeof(text), online_store.plan[i].minutes);
			put(text, sizeof(text), " minutes");
		} else
			put(text, sizeof(text), "Game night, on now");
		add(ROW_PLAN, title, "", text, 0, 0);
	}
	for (i = 0; i < online_store.asked; i++)
		add(ROW_ASK, online_store.asks[i], "", "wants to be friends", 0, 0);
	for (i = 0; i < online_store.count; i++) {
		const social_friend *f = &online_store.friends[i];

		text[0] = 0;
		if (f->online == SOCIAL_ELSEWHERE)
			put(text, sizeof(text), f->game);
		else if (f->online)
			put(text, sizeof(text), f->text[0] ? f->text : "Here");
		else {
			const social_look *look = online_social_look_of(&online_store, f->name);

			put(text, sizeof(text), look && look->title[0] ? look->title : "Not playing");
		}
		add(ROW_FRIEND, f->name, "", text, f->online, f->open);
	}
	for (i = 0; i < MET; i++) {
		for (k = 0; k < online_store.count && strcmp(online_store.friends[k].name, met[i]); k++)
			;
		if (met[i][0] && k == online_store.count)
			add(ROW_MET, met[i], "", "played with you", 0, 0);
	}
	add(ROW_ADD, "Add a friend", "", "by their name on the store", 0, 0);
	if (!moved)                                                 /* what comes in is at the top */
		at = 0;
	for (i = 0; moved && had && i < count; i++)                 /* the choice stays with the name */
		if (rows[i].kind == old.kind && !strcmp(rows[i].name, old.name) && !strcmp(rows[i].id, old.id)) {
			at = i;
			break;
		}
	if (at >= count)
		at = count - 1;
	if (top > at) top = at;
	if (top < at - ROWS + 1) top = at - ROWS + 1;
	more = online_store.more;
	strcpy(user, online_store.user);
	for (i = top; i < count && i < top + ROWS; i++)
		if (rows[i].kind != ROW_PLAN && rows[i].kind != ROW_ADD)
			rows[i].face = wears(rows[i].name, &rows[i].color);
	own.face = wears(user, &own.color);
	{                                                           /* they come one after the other: the page is drawn again once, when all are here */
		static int since = 0;
		int now = GetTickCount(), coming = own.face == 1;

		for (i = top; i < count && i < top + ROWS; i++)
			coming |= rows[i].face == 1;
		if (!coming)
			since = 0;
		else if (!since)
			since = now | 1;
		if (coming && now - since < 1500)
			for (own.face = 0, i = top; i < count && i < top + ROWS; i++)
				rows[i].face = 0;
	}
	{
		const social_look *look = online_social_look_of(&online_store, user);

		strcpy(own.title, look ? look->title : "");
	}
}

void bf_friendsOpen(void)
{
	at = top = sure = moved = 0;
	count = 0;
	bf_social.again = 1;                                        /* it may have been linked since */
	bf_open(FRIENDS);
}

/* ---- messages ---- */

static void sendText(const char *text)
{
	int sent;

	bf_lock();
	sent = online_store_running() && online_social_say(&online_store, who, text);
	bf_unlock();
	if (sent) {
		message[0] = 0;
		bf_open(FRIENDS);
	} else
		note("One moment", "It could not be sent, try it again", "");
}

static void writeTo(const char *name, int page)
{
	if (strcmp(who, name)) {                                    /* what was typed for somebody else is not for this one */
		message[0] = 0;
		strcpy(who, name);
	}
	from = page;
	choice = 0;
	bf_open(WRITE);
}

static void readInput(int b)
{
	if (b & NO)
		bf_open(FRIENDS);
	else if (b & YES)
		writeTo(reading.from, READ);
}

static void writeInput(int b)
{
	if (b & NO)
		bf_open(from);
	else if (b & (UP | DOWN))
		choice = (choice + (b & UP ? READY : 1)) % (READY + 1);
	else if (b & YES && !choice) {
		letter = KEYS_ROW;
		bf_open(TYPE);
	} else if (b & YES)
		sendText(ready[choice - 1]);
}

static void typeInput(int b)
{
	int row = letter / KEYS_ROW, column = letter % KEYS_ROW, n = strlen(message);
	char c = 0;

	if (b & NO) {
		if (n)
			message[n - 1] = 0;
		else
			bf_open(WRITE);
		return;
	}
	if (b & LEFT) column = (column + KEYS_ROW - 1) % KEYS_ROW;
	if (b & RIGHT) column = (column + 1) % KEYS_ROW;
	if (b & UP) row = (row + KEYS / KEYS_ROW - 1) % (KEYS / KEYS_ROW);
	if (b & DOWN) row = (row + 1) % (KEYS / KEYS_ROW);
	letter = row * KEYS_ROW + column;
	if (b & YES)
		c = keys[letter];
	else if (b & OTHER && n && message[n - 1] != ' ')
		c = ' ';
	if (c >= 'a' && c <= 'z' && (!n || n > 1 && message[n - 1] == ' ' && strchr(".?!", message[n - 2])))     /* a sentence begins */
		c -= 32;
	if (c && n < TYPED) {
		message[n] = c;
		message[n + 1] = 0;
	}
	if (b & GO && n)
		sendText(message);
}

/* one line of the text that fits, from s; gives back where the next one begins */
static const char *wrap(char *out, int size, const char *s, int width)
{
	int n = 0, space = 0;

	while (s[n] && n < size - 1) {
		out[n] = s[n];
		out[n + 1] = 0;
		if (bf_width(0, out) > width)
			break;
		if (s[n] == ' ')
			space = n;
		n++;
	}
	if (s[n] && space)
		n = space;
	out[n] = 0;
	s += n;
	while (*s == ' ')
		s++;
	return s;
}

static void drawLines(const char *s, int x, int y, int width, int lines, unsigned int under)
{
	char out[80];

	for (; lines-- && *s; y += 22) {
		const char *next = wrap(out, sizeof(out), s, width);

		if (next == s)
			break;
		bf_draw(0, x, y, out, WHITE, under);
		s = next;
	}
}

static void drawRead(void)
{
	char text[SOCIAL_NOTE], number[12] = "";

	bf_panel(110, 88, 420, 304);
	bf_middle(1, 110, 420, 98, reading.from, WHITE, 0xFF144898);
	drawFace(reading.from, 122, 98, 48);
	if (reading.seconds) {
		putNumber(number, sizeof(number), reading.seconds);
		strcpy(text, "A voice message, ");
		put(text, sizeof(text), number);
		put(text, sizeof(text), " seconds. It plays on xboxhomebrew.store, under Players.");
	} else
		plain(text, sizeof(text), reading.text);
	if (!reading.seconds && strlen(text) >= 119)                /* the store sends the first 120 letters */
		put(text, sizeof(text), "...");
	bf_middle(0, 110, 420, 130, "wrote to you", PALE, 0xFF134288);
	drawLines(text, 134, 170, 372, LINES, UNDER);
	bf_middle(0, 110, 420, 364, "A  Answer      B  Back", PALE, 0xFF0A1C40);
}

static void drawWrite(void)
{
	unsigned int under;
	int i, y;

	bf_panel(110, 88, 420, 304);
	bf_middle(1, 110, 420, 98, who, WHITE, 0xFF144898);
	drawFace(who, 124, 98, 48);
	bf_middle(0, 110, 420, 130, "Send a message", PALE, 0xFF134288);
	for (i = 0; i <= READY; i++) {
		y = 152 + i * 29;
		under = i == choice ? 0xFFE8F6FF : 0xFF0C2450;
		bf_box(124, y, 392, 27, under);
		bf_draw(0, 136, y + 5, i ? ready[i - 1] : "Type your own...", i == choice ? 0xFF08183C : i ? WHITE : YELLOW, under);
	}
	bf_middle(0, 110, 420, 364, choice ? "A  Send      B  Back" : "A  Type      B  Back", PALE, 0xFF0A1C40);
}

static void drawType(void)
{
	char s[2] = { 0, 0 }, out[80];
	const char *next = message;
	int i, x, y, on;

	bf_panel(110, 88, 420, 304);
	bf_middle(1, 110, 420, 98, who, WHITE, 0xFF144898);
	bf_box(126, 138, 388, 52, 0xFF3FB4F0);
	bf_box(127, 139, 386, 50, 0xFF08183C);
	for (i = 0, x = 136, y = 143; i < 2; i++) {
		if (!*next && i)
			break;
		next = wrap(out, sizeof(out), next, 366);
		y = 143 + i * 22;
		bf_draw(0, 136, y, out, WHITE, 0xFF08183C);
		x = 138 + bf_width(0, out);
	}
	bf_box(x, y, 2, 17, 0xFF3FB4F0);
	for (i = 0; i < KEYS; i++) {
		x = 126 + i % KEYS_ROW * 32 + 2;
		y = 204 + i / KEYS_ROW * 36;
		on = i == letter;
		bf_box(x, y, 29, 31, on ? 0xFFE8F6FF : 0xFF0C2450);
		s[0] = keys[i];
		bf_middle(1, x, 29, y + 2, s, on ? 0xFF08183C : PALE, on ? 0xFFE8F6FF : 0xFF0C2450);
	}
	bf_middle(0, 110, 420, 364, !message[0] ? "A  Type      X  Space      B  Back" : "A  Type    X  Space    B  Delete    START  Send", PALE, 0xFF0A1C40);
}

void bf_friendsInput(int b)
{
	row *r = &rows[at];
	int i;

	switch (bf_opened()) {
	case READ: readInput(b); return;
	case WRITE: writeInput(b); return;
	case TYPE: typeInput(b); return;
	}

	if (bf_opened() == NAME) {
		int line = sign / SIGNS_ROW, column = sign % SIGNS_ROW, n = strlen(typed);

		if (b & NO) {
			if (n)
				typed[n - 1] = 0;
			else
				bf_open(FRIENDS);
			return;
		}
		if (b & LEFT) column = (column + SIGNS_ROW - 1) % SIGNS_ROW;
		if (b & RIGHT) column = (column + 1) % SIGNS_ROW;
		if (b & UP) line = (line + 3) % 4;
		if (b & DOWN) line = (line + 1) % 4;
		sign = min(line * SIGNS_ROW + column, SIGNS - 1);
		if (b & YES && n < SOCIAL_NAME - 1) {
			typed[n] = signs[sign];
			typed[n + 1] = 0;
		}
		if (b & GO && n >= 3) {
			bf_lock();
			online_social_friend_word(&online_store, "ask", typed);
			bf_unlock();
			typed[0] = 0;
			bf_open(FRIENDS);
		}
		return;
	}
	if (b & NO) {
		bf_open(CLOSED);
		return;
	}
	if (state != SOCIAL_ON || down || !count)
		return;
	if (b & UP) at = (at + count - 1) % count;
	if (b & DOWN) at = (at + 1) % count;
	if (b & (UP | DOWN)) {
		moved = 1;
		sure = 0;
		return;
	}
	if (b & GO) {
		if (r->kind == ROW_FRIEND)
			writeTo(r->name, FRIENDS);
		return;
	}
	bf_lock();
	if (b & YES) {
		switch (r->kind) {
		case ROW_NOTE:
			for (i = 0, reading.id = 0; i < online_store.notes; i++)    /* the oldest of theirs first: what is before a read one counts as read */
				if (!strcmp(online_store.note[i].from, r->name) && (!reading.id || online_store.note[i].id < reading.id))
					reading = online_store.note[i];
			if (reading.id) {
				online_social_read(&online_store, &reading);
				bf_open(READ);
			}
			break;
		case ROW_INVITE:
			for (i = 0; i < online_store.invites; i++)
				if (!strcmp(online_store.calls[i].id, r->id)) {
					social_invite call = online_store.calls[i];

					online_social_invite_done(&online_store, call.id);
					take(&call);
					break;
				}
			break;
		case ROW_ASK: online_social_friend_word(&online_store, "yes", r->name); break;
		case ROW_MET:
			online_social_friend_word(&online_store, "ask", r->name);
			for (i = 0; i < MET; i++)
				if (!strcmp(met[i], r->name))
					met[i][0] = 0;
			break;
		case ROW_FRIEND:
			if (r->online != SOCIAL_HERE)
				break;
			if (bf_room.state == BF_WAITING && bf_room.hosting)
				invite(r->name);
			else if (r->open && friendNamed(r->name) && online_social_invite_friend(&online_store, friendNamed(r->name), "?")) {
				strcpy(joining.wish, r->name);
				note(r->name, "Asking to come in", "");
			}
			break;
		case ROW_ADD:
			typed[0] = 0;
			sign = 10;
			bf_open(NAME);
		}
	} else if (b & OTHER) {
		if (r->kind == ROW_INVITE)
			online_social_invite_done(&online_store, r->id);
		else if (r->kind == ROW_ASK)
			online_social_friend_word(&online_store, "no", r->name);
		else if (r->kind == ROW_FRIEND && !sure)
			sure = 1;
		else if (r->kind == ROW_FRIEND) {
			sure = 0;
			online_social_friend_word(&online_store, "drop", r->name);
		}
	}
	bf_unlock();
}

#define MIX(v) h = (h ^ (unsigned int)(v)) * 16777619u
static unsigned int mixText(unsigned int h, const char *s)
{
	for (; *s; s++) MIX(*s);
	MIX(1);
	return h;
}

unsigned int bf_friendsShows(void)
{
	unsigned int h = 2166136261u;
	int i;

	MIX(state); MIX(down); MIX(at); MIX(top); MIX(count); MIX(sure); MIX(sign); MIX(bf_room.state); MIX(more);
	h = mixText(mixText(h, typed), user);
	MIX(bf_opened()); MIX(letter); MIX(choice); MIX(reading.id);
	h = mixText(mixText(h, message), who);
	MIX(own.face); MIX(own.color);
	h = mixText(h, own.title);
	for (i = top; i < count && i < top + ROWS; i++) {
		MIX(rows[i].kind); MIX(rows[i].online); MIX(rows[i].open); MIX(rows[i].face); MIX(rows[i].color);
		h = mixText(mixText(h, rows[i].name), rows[i].text);
	}
	return h;
}

static void drawName(void)
{
	char s[2] = { 0, 0 };
	int i, x, y, on;

	bf_panel(110, 88, 420, 304);
	bf_middle(1, 110, 420, 98, "ADD A FRIEND", WHITE, 0xFF144898);
	bf_middle(0, 110, 420, 130, "Their name on xboxhomebrew.store", PALE, 0xFF134288);
	bf_box(126, 160, 388, 34, 0xFF3FB4F0);
	bf_box(127, 161, 386, 32, 0xFF08183C);
	bf_draw(1, 134, 164, typed, WHITE, 0xFF08183C);
	bf_box(136 + bf_width(1, typed), 166, 2, 22, 0xFF3FB4F0);
	for (i = 0; i < SIGNS; i++) {
		x = 142 + i % SIGNS_ROW * 36;
		y = 210 + i / SIGNS_ROW * 34;
		on = i == sign;
		bf_box(x, y, 32, 29, on ? 0xFFE8F6FF : 0xFF0C2450);
		s[0] = signs[i];
		bf_middle(1, x, 32, y + 1, s, on ? 0xFF08183C : PALE, on ? 0xFFE8F6FF : 0xFF0C2450);
	}
	bf_middle(0, 110, 420, 362, !typed[0] ? "A  Type      B  Back" : strlen(typed) < 3 ? "A  Type      B  Delete" : "A  Type      B  Delete      START  Ask", PALE, 0xFF0A1C40);
}

void bf_friendsDraw(void)
{
	static const char *notLinked[] = { "Link this Xbox to your account, once for all games:", "1. Make an account at xboxhomebrew.store", "2. Start Proteus on this Xbox, press the white button,",
		"    then A: it shows six letters", "3. Type them in on the website, under Account" };
	const char *help = "B  Back";
	const row *r;
	char head[80];
	int i, y, on;
	unsigned int under;

	switch (bf_opened()) {
	case NAME: drawName(); return;
	case READ: drawRead(); return;
	case WRITE: drawWrite(); return;
	case TYPE: drawType(); return;
	}
	bf_panel(110, 88, 420, 304);
	bf_middle(1, 110, 420, 98, "FRIENDS", WHITE, 0xFF144898);
	if (state == SOCIAL_NOT_LINKED) {
		for (i = 0; i < 5; i++)
			bf_draw(0, 134, 170 + i * 28, notLinked[i], i ? WHITE : PALE, UNDER);
	} else if (state == SOCIAL_REFUSED)
		bf_middle(0, 110, 420, 220, "This version is too old for the store", RED, UNDER);
	else if (down) {
		bf_middle(0, 110, 420, 206, "The store does not answer right now.", RED, UNDER);
		bf_middle(0, 110, 420, 234, "It keeps trying", PALE, UNDER);
	} else if (state != SOCIAL_ON)
		bf_middle(1, 110, 420, 214, "Connecting...", WHITE, UNDER);
	else {
		drawFace(user, 124, 98, 48);
		head[0] = 0;
		if (own.title[0]) {
			put(head, sizeof(head), ", ");
			put(head, sizeof(head), own.title);
		}
		y = 110 + (420 - bf_width(0, "You are ") - bf_width(0, user) - bf_width(0, head)) / 2;
		bf_draw(0, y, 128, "You are ", PALE, 0xFF134288);
		y += bf_width(0, "You are ");
		bf_draw(0, y, 128, user, own.color ? own.color : PALE, 0xFF134288);
		bf_draw(0, y + bf_width(0, user), 128, head, PALE, 0xFF134288);
		for (i = top; i < count && i < top + ROWS; i++) {
			r = &rows[i];
			y = 152 + (i - top) * 29;
			on = i == at;
			under = on ? 0xFFE8F6FF : 0xFF0C2450;
			bf_box(124, y, 392, 27, under);
			if (r->kind == ROW_ADD || r->kind == ROW_PLAN) {
				bf_box(125, y + 1, 25, 25, 0xFF1C4C88);
				bf_middle(0, 125, 25, y + 5, r->kind == ROW_ADD ? "+" : "!", r->kind == ROW_ADD ? WHITE : YELLOW, 0xFF1C4C88);
			} else
				drawFace(r->name, 125, y + 1, 25);
			if (r->kind == ROW_FRIEND) {
				bf_box(142, y + 18, 9, 9, under);
				bf_box(143, y + 19, 7, 7, r->online ? on ? 0xFF10A040 : GREEN : on ? 0xFFA0B4C8 : 0xFF38587C);
			}
			bf_draw(0, 158, y + 5, r->name, on ? 0xFF08183C : r->kind <= ROW_ASK ? YELLOW : r->color ? r->color : WHITE, under);
			strcpy(head, r->text);
			for (y = strlen(head); y > 1 && bf_width(0, head) > 346 - bf_width(0, r->name) - 14; )
				head[--y] = 0;
			y = 152 + (i - top) * 29;
			bf_draw(0, 508 - bf_width(0, head), y + 5, head, on ? 0xFF2A5890 : r->open ? GREEN : PALE, under);
		}
		if (top + ROWS < count || top) {                            /* there is more: a bar */
			bf_box(520, 152, 3, ROWS * 29 - 2, 0xFF0C2450);
			bf_box(520, 152 + top * (ROWS * 29 - 2) / count, 3, ROWS * (ROWS * 29 - 2) / count, 0xFF3FB4F0);
		}
		r = &rows[at];
		if (sure)
			help = "X  Yes, remove this friend      B  Back";
		else if (r->kind == ROW_INVITE)
			help = "A  Join      X  No      B  Back";
		else if (r->kind == ROW_ASK)
			help = "A  Yes      X  No      B  Back";
		else if (r->kind == ROW_NOTE)
			help = "A  Read      B  Back";
		else if (r->kind == ROW_FRIEND)
			help = r->online == SOCIAL_HERE && bf_room.state == BF_WAITING && bf_room.hosting ? "A  Invite    START  Message    X  Remove    B  Back"
				: r->online == SOCIAL_HERE && r->open ? "A  Join    START  Message    X  Remove    B  Back" : "START  Message      X  Remove      B  Back";
		else if (r->kind == ROW_PLAN)
			help = "B  Back";
		else
			help = "A  Add      B  Back";
	}
	bf_middle(0, 110, 420, 364, help, PALE, 0xFF0A1C40);
}

/* ---- a word over everything, for some seconds ---- */

int bf_noteShows(void) { return noteCount ? (noteSince | 1) ^ noteFace << 29 : 0; }

void bf_noteDraw(int x, int y)
{
	char text[96];
	int n, left = noteFace ? 52 : 14;

	bf_panel(x, y, BF_NOTE_W, BF_NOTE_H);
	if (noteFace)
		drawFace(notes[0].head, x + 6, y + 6, BF_NOTE_H - 12);
	bf_draw(0, x + left, y + 5, notes[0].head, YELLOW, 0xFF144898);
	strcpy(text, notes[0].text);
	for (n = strlen(text); n > 1 && bf_width(0, text) > BF_NOTE_W - 14 - left; )
		text[--n] = 0;
	bf_draw(0, x + left, y + 25, text, WHITE, UNDER);
}

/* ---- a match is over ---- */

/* once, when its numbers no longer change. All consoles send the same table; which row is their own differs */
void bf_socialMatch(void)
{
	static char text[BF_PLAYERS][96];
	const char *lines[BF_PLAYERS], *name = played.name, *mode;
	struct { char code[16]; int tick; unsigned int seed; int build; } match;
	const bf_scoreRow *r;
	unsigned int sort = played.sort;
	char id[33], map[24] = "";
	const char *p;
	int i, n = 0, own = -1;

	i = played.number;
	if (i < 0 || bf_mode != BF_ONLINE)
		return;
	mode = sort == MISSIONS ? "mission" : sort == SQUADS ? "squad" : "deathmatch";
	if (sort == MISSIONS)
		putNumber(map, sizeof(map), i + 1);
	else
		for (p = name; *p && n < (int)sizeof(map) - 1; p++, map[n] = 0)
			map[n++] = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p;
	for (i = 0; i < BF_PLAYERS; i++) {
		r = &bf_score.rows[i];
		text[i][0] = 0;
		lines[i] = text[i];
		if (!r->here)
			continue;
		if (r->mine && own < 0)
			own = i;
#define STAT(word, v) put(text[i], sizeof(text[i]), word); putNumber(text[i], sizeof(text[i]), v)
		STAT("score=", bf_scorePoints(r));
		STAT(",kills=", r->kills);
		STAT(",heads=", min(r->heads, r->kills));
		STAT(",lost=", r->deaths);
		STAT(",shots=", r->shots);
		STAT(",hits=", min(r->hits, r->shots));                         /* one shot can hit more than once */
	}
	if (own < 0)
		return;
	memset(&match, 0, sizeof(match));                               /* the code is known to the players alone */
	for (n = 0, p = bf_social.code; *p && n < 15; p++)
		if (*p != '-')
			match.code[n++] = *p;
	match.tick = bf_score.tick;
	match.seed = bf_score.seed;
	match.build = bf_build;
	online_social_match_id(id, &match, sizeof(match));
	bf_lock();
	online_social_match(&online_store, id, mode, map, sort == MISSIONS ? bf_score.won : bf_score.rows[own].won, bf_score.tick / 30, own, lines, BF_PLAYERS);
	bf_unlock();
	bf_social.matches++;
}

/* once a frame, on the game's thread */
void bf_socialStep(void)
{
	int now = GetTickCount();

	if (!bf_social.wanted && bf_menuTop())                          /* the title screen is behind us: the network may start */
		bf_social.wanted = 1;
	if (noteCount && now - noteSince > NOTE_MS) {
		memmove(&notes[0], &notes[1], sizeof(notes[0]) * (NOTES - 1));
		noteCount--;
		noteSince = now;
	}
	if (!bf_social.wanted)
		return;
	if (bf_mode == BF_LINK && bf_menuTop() == 0xF228042F)            /* back in the main menu: System Link is over */
		bf_mode = BF_ALONE;
	remember();
	bf_lock();
	if (bf_room.state == BF_TOGETHER)
		strcpy(bf_social.code, bf_room.hosting ? bf_room.code : bf_room.typed);
	state = bf_social.state;
	{                                                           /* no answer from the store: its failures, or no address for it at all */
		static DWORD since = 0;

		if (state != SOCIAL_CONNECTING || !since)
			since = GetTickCount();
		down = online_store.failures > 2 || state == SOCIAL_CONNECTING && GetTickCount() - since > 20000;
	}
	if (online_store_running()) {
		where();
		calls();
		events();
		if (bf_opened() == FRIENDS) {
			list();
			online_social_soon(&online_store, now + 4000);
		} else if (joining.wish[0] || bf_room.state == BF_WAITING)
			online_social_soon(&online_store, now + 5000);
		noteFace = 0;
		if (noteCount) {
			const social_look *look = online_social_look_of(&online_store, notes[0].head);

			if (look && look->pictured)
				noteFace = online_social_face_of(&online_store, look, now) ? 2 : 1;
		}
	} else
		noteFace = 0;
	bf_unlock();
	lead();
}
