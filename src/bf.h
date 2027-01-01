/* Brute Force DX: the room (bf_room.c) and the made-up local network over it (bf_net.c) */
#ifndef BF_H
#define BF_H
#include "online_net.h"

enum { BF_OFF, BF_STARTING, BF_ENTERING, BF_WAITING, BF_TOGETHER, BF_FAILED };      /* online_net starts; np_host/_join; alone in the room; not alone */
enum { BF_NONE, BF_HOST, BF_JOIN, BF_LEAVE };

enum { BF_ALONE, BF_LINK, BF_ONLINE };                                              /* bf_mode */

#define BF_LOST 2001                        /* the server went away while the room was open */
typedef struct bf_roomState
{
	volatile int wanted;                    /* BF_HOST.. : taken by the thread, then 0 */
	volatile int state;                     /* BF_OFF.. */
	volatile int error;                     /* np_error; 1000 + an online_net state; 2000 no memory; BF_LOST */
	int hosting, slot;
	char code[NP_CODE_SIZE + 1];            /* of this room */
	char typed[NP_CODE_SIZE + 1];           /* the one to join */
	int rtt, direct;                        /* of the slowest */
	int sent, received, lost, streamed;     /* counts, for tests */
	int polls;
	char server[64];                        /* "" and an address below: for tests with a relay here */
	unsigned char address[4];
	int port;
} bf_roomState;

extern bf_roomState bf_room;
extern netplay bf_netplay;
extern int bf_build;
extern int bf_ticks;
extern volatile int bf_mode;
extern int bf_linked;

void bf_lock(void);
void bf_unlock(void);
void bf_roomInit(void);                     /* the thread starts with the game's network layer */
void bf_screensStep(void);                  /* bf_screens.c, on the game's thread */
/* bf_net.c, all with the lock held */
void bf_netReceive(int peer, const unsigned char *data, int size);
void bf_netLeft(int peer);
void bf_netFlush(void);                     /* what could not be sent at once */
void bf_netReset(void);
void bf_linkStart(void);                    /* the real network, for System Link */
void bf_linkStop(void);
/* bf_menu.c */
#define BF_SERVER 48                        /* the longest address of a server, with its end */
typedef struct bf_serverChoice { unsigned int magic; int own; char address[BF_SERVER]; } bf_serverChoice;
extern bf_serverChoice bf_server;
int bf_serverSet(int own, const char *address);     /* 0: that is no address; kept on the hard disk */
void bf_serverLoad(void);
void bf_menuRefresh(void);
int bf_menuOpen(void);                      /* one of the menus with ONLINE PLAY is in front */
unsigned int bf_menuTop(void);              /* the menu in front, or 0 */
int bf_menuLead(int kind);                  /* on the way to Join Online: the button to press, or 0: not from here */
extern int bf_kind;                         /* the type menu something was last chosen in: 0 campaign, 1 deathmatch, 2 squad deathmatch */
/* bf_friends.c */
typedef struct bf_socialState {
	volatile int wanted, file, again;       /* file: 1 to be read, 2 read; again: look for an account once more */
	volatile int state, tried;              /* SOCIAL_.. */
	int matches;                            /* sent, for tests */
	char code[NP_CODE_SIZE + 1];            /* of the last room somebody else was in */
	int testPort;                           /* tests: the store is here, nothing runs without it */
	unsigned char testAddress[4];
	char testKey[161];
} bf_socialState;
extern bf_socialState bf_social;
#define BF_NOTE_W 380
#define BF_NOTE_H 48
void bf_socialFile(void);                   /* the room's thread, before it takes the lock */
void bf_socialNet(void);                    /* and with it */
void bf_socialStep(void);                   /* the game's thread, once a frame */
void bf_socialMatch(void);                  /* the numbers of a match are final */
int bf_socialCode(char *code);              /* 1: an invite was accepted, this is its room */
void bf_friendsOpen(void);
void bf_friendsInput(int b);
void bf_friendsDraw(void);
unsigned int bf_friendsShows(void);
int bf_noteShows(void);
void bf_noteDraw(int x, int y);
void bf_note(const char *head, const char *text);
/* bf_update.c */
#ifndef BF_VERSION
#define BF_VERSION "5"                      /* version in recomp.ini, and the tag of the release: build-5 */
#endif
extern char bf_updateNew[];                 /* the version that is out, "" when this is the newest one or nobody knows */
void bf_updateNet(void);                    /* the room's thread, with the lock held */
void bf_updateStep(void);                   /* the game's thread, once a frame */
void bf_updateOpen(void);
void bf_updateInput(int b);
void bf_updateDraw(void);
unsigned int bf_updateShows(void);
#define BF_BLADE_X 314                      /* where its edge is furthest to the left */
#define BF_BLADE_W (640 - BF_BLADE_X)
#define BF_BLADE_BEND 26
int bf_bladeOut(void);
int bf_bladeBend(int y);
/* bf_score.c */
#define BF_PLAYERS 8
#define BF_PER_KILL 100
#define BF_PER_HEAD 50
#define BF_PER_LOSS 50
#define BF_PER_OBJECTIVE 250
typedef struct bf_scoreRow {
	int here, score, kills, deaths, shots, hits, heads;     /* score: the game's, a kill 1, killing oneself or a teammate -1 */
	int before, wins;                       /* points of the earlier missions, matches won, since the menu */
	char name[20];
	int mine;                               /* played on this console, over a network */
	int won;                                /* this match */
} bf_scoreRow;
typedef struct bf_scoreState {
	int shown, campaign, won, done, count, tick;            /* shown: the numbers are of what just ended */
	unsigned int seed;
	int since, sent;                        /* shown since; given to the store */
	int first, page;                        /* the game has the first page of its results open; ours is over it (1), or below its table of a match (2) */
	bf_scoreRow rows[BF_PLAYERS];
} bf_scoreState;
extern bf_scoreState bf_score;
int bf_scorePoints(const bf_scoreRow *r);
void bf_scoreStep(void);
typedef struct bf_playerRow { char name[20]; int mine, kills, deaths; } bf_playerRow;
typedef struct bf_playerList { int count; bf_playerRow rows[BF_PLAYERS]; } bf_playerList;
int bf_players(bf_playerList *list);        /* who is in this mission or match, right now; how many */
#endif
