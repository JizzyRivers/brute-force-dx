/* "build 2 is out". Asked once, in the main menu. The game cannot get it by itself: the store's list is no proof, and with somebody's patches in it the
xbe has to be made anew from the player's own one. Proteus does all that already, so the console restarts into it, with a note of what to do and what
to start after it (docs/FORMAT.md of Proteus). */
#include <xtl.h>
#include "bf.h"
#include "bf_draw.h"
#include "online_latest.h"
#include "online_store.h"

#define GAME "Brute Force DX"               /* play in recomp.ini, and the store's name for it */
#define MAIN 0xF228042F
#define WHERE "\\Device\\Harddisk0\\Partition1\\XboxHomebrew\\proteus.txt"         /* Proteus writes there where it is */
#define gameNetwork (*(unsigned char **)0x46995C)

typedef struct string { unsigned short length, room; char *text; } string;
typedef struct attributes { void *root; string *name; unsigned long flags; } attributes;
typedef struct launchPage { unsigned long type, title; char path[520]; unsigned long flags; char gap[492]; char data[3072]; } launchPage;
typedef char pageIsRight[sizeof(launchPage) == 4096 ? 1 : -1];
typedef struct updateNote { char magic[8], path[256], play[48]; } updateNote;       /* also in main.c of Proteus */

LONG __stdcall NtOpenFile(HANDLE *, DWORD, attributes *, DWORD *, DWORD, DWORD);
LONG __stdcall NtReadFile(HANDLE, HANDLE, void *, void *, DWORD *, void *, DWORD, LARGE_INTEGER *);
LONG __stdcall NtClose(HANDLE);
void __stdcall HalReturnToFirmware(int);
void *__stdcall MmAllocateContiguousMemory(DWORD);
void __stdcall MmPersistContiguousMemory(void *, DWORD, BOOLEAN);
extern launchPage **LaunchDataPage;
extern string *XeImageFileName;

char bf_updateNew[LATEST_VERSION] = "";
volatile int bf_updateAsked = 0;            /* 1 to be asked, 2 asking, 3 it has an answer or gave up */
static int since = 0, asked = 0, told = 0, later = 0;
static char where[256] = "";

/* ---- is there one? ---- */

/* the room's thread, with the lock held */
void bf_updateNet(void)
{
	static const unsigned char address[4] = { 104, 21, 74, 161 };
	int state;

	if (bf_mode == BF_LINK || bf_linked) {                      /* System Link has the network chip for itself */
		if (bf_updateAsked == 2) {
			online_latestStop();
			bf_updateAsked = 1;                 /* once it is over */
		}
		return;
	}
	if (bf_updateAsked == 1) {
#ifdef BF_TEST
		if (!bf_social.testPort)                            /* no test may talk to the real store */
			return;
		online_latestStart("", bf_social.testPort, bf_social.testAddress);
#else
		online_latestStart("api.xboxhomebrew.store", 80, address);
#endif
		bf_updateAsked = 2;
	}
	if (bf_updateAsked != 2 || (state = online_latestPoll()) == LATEST_BUSY)
		return;
	if (state == LATEST_DONE)
		online_latestFind(GAME, BF_VERSION, bf_updateNew);
	bf_updateAsked = 3;
}

static void words(char *to, const char *a, const char *b, const char *c)
{
	strcpy(to, a);
	strcat(to, b);
	strcat(to, c);
}

/* once a frame, on the game's thread */
void bf_updateStep(void)
{
	char text[48];
	int now = GetTickCount();

	if (!since && bf_menuTop() == MAIN)                         /* the menus come first */
		since = now | 1;
	if (since && !asked && bf_menuTop() && now - since > 3000)
		bf_updateAsked = asked = 1;
	if (bf_updateAsked != 3 || told || !bf_menuTop())
		return;
	told = 1;
	if (bf_updateNew[0]) {
		words(text, "Build ", bf_updateNew, " is out");
		bf_note(text, "To get it, press Y where Online Play is");
		bf_menuRefresh();
	}
}

/* ---- where is Proteus? ---- */

static HANDLE openFile(char *path)
{
	string name;
	attributes what;
	DWORD status[2];
	HANDLE file;

	name.text = path;
	name.length = strlen(path);
	name.room = name.length + 1;
	what.root = NULL;
	what.name = &name;
	what.flags = 0x40;                                          /* in any case */
	return NtOpenFile(&file, 0x80100000, &what, status, 1, 0x60) < 0 ? NULL : file;
}

static int isFile(char *path)
{
	HANDLE file = openFile(path);

	if (file)
		NtClose(file);
	return file != NULL;
}

static int find(void)
{
	static const char *folders[4] = { "Apps\\", "Applications\\", "Homebrew\\", "" };
	char text[300], *p;
	DWORD status[2] = { 0, 0 };
	LARGE_INTEGER start;
	HANDLE file = openFile(WHERE);
	int i;

	where[0] = 0;
	if (file) {
		start.QuadPart = 0;
		if (NtReadFile(file, NULL, NULL, NULL, status, text, sizeof(text) - 1, &start) < 0)
			status[1] = 0;
		NtClose(file);
		text[status[1]] = 0;
		for (p = text; *p && *p != '\r' && *p != '\n'; p++)
			;
		*p = 0;
		if (p - text < sizeof(where) && !strncmp(text, "\\Device\\Harddisk0\\", 18) && strrchr(text, '\\') > text + 17 && isFile(text))
			strcpy(where, text);
	}
	for (i = 0; i < 12 && !where[0]; i++) {                     /* one that is older than that file, where people put it */
		strcpy(text, "\\Device\\Harddisk0\\Partition1\\");
		text[27] = "167"[i / 4];
		strcat(text, folders[i % 4]);
		strcat(text, "Proteus\\default.xbe");
		if (isFile(text))
			strcpy(where, text);
	}
	return where[0] != 0;
}

/* does not come back when it worked */
static void toProteus(void)
{
	launchPage *page = *LaunchDataPage;
	updateNote *note;
	int n;

	if (!find() || !page && !(page = (launchPage *)MmAllocateContiguousMemory(4096)))
		return;
	bf_lock();                                                  /* for good: the network is not to start again */
	online_latestStop();
	if (online_store_running())
		online_store_stop();
	*LaunchDataPage = page;
	MmPersistContiguousMemory(page, 4096, TRUE);
	memset(page, 0, sizeof(*page));
	page->title = *(DWORD *)(*(DWORD *)0x10118 + 8);
	strcpy(page->path, where);
	*strrchr(page->path, '\\') = ';';                           /* folder;file */
	note = (updateNote *)page->data;
	memcpy(note->magic, "PRUPDATE", 8);
	n = min(XeImageFileName->length, 255);
	memcpy(note->path, XeImageFileName->text, n);
	strcpy(note->play, GAME);
	HalReturnToFirmware(2);                                     /* a quick restart */
}

/* ---- the page ---- */

void bf_updateOpen(void)
{
	if (!bf_updateNew[0])
		return;
	later = 0;
	find();
	bf_open(UPDATE);
}

void bf_updateInput(int b)
{
	if (b & NO || b & (YES | GO) && (later || !where[0]))
		bf_open(CLOSED);
	else if (b & (YES | GO))
		toProteus();
	else if (b & (UP | DOWN) && where[0])
		later = !later;
}

unsigned int bf_updateShows(void) { return later * 2 + (where[0] != 0); }

void bf_updateDraw(void)
{
	static const char *names[2] = { "Get it now", "Later" }, *about[2] = { "Proteus gets it, then the game starts again", "To play online, both need the same build" };
	char text[48];
	unsigned int under;
	int i, y;

	bf_panel(110, 88, 420, 304);
	words(text, "BUILD ", bf_updateNew, " IS OUT");
	bf_middle(1, 110, 420, 98, text, WHITE, 0xFF144898);
	words(text, "This is build ", BF_VERSION, "");
	bf_middle(0, 110, 420, 130, text, PALE, 0xFF134288);
	if (!where[0]) {
		bf_middle(0, 110, 420, 196, "It comes with Proteus, which is not on this Xbox.", WHITE, UNDER);
		bf_middle(0, 110, 420, 224, "Get it on xboxhomebrew.store", WHITE, UNDER);
		bf_middle(0, 110, 420, 362, "B  Back", PALE, 0xFF0A1C40);
		return;
	}
	for (i = 0; i < 2; i++) {
		y = 172 + i * 76;
		under = i == later ? 0xFFE8F6FF : 0xFF0C2450;
		bf_box(140, y, 360, 60, under);
		bf_draw(1, 156, y + 4, names[i], i == later ? 0xFF08183C : WHITE, under);
		bf_draw(0, 156, y + 35, about[i], i == later ? 0xFF2A5890 : PALE, under);
	}
	bf_middle(0, 110, 420, 362, "A  Choose      B  Back", PALE, 0xFF0A1C40);
}
