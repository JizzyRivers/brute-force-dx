/* bf_screens.c draws; bf_friends.c says what */
#ifndef BF_DRAW_H
#define BF_DRAW_H
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, YES = 16, NO = 32, GO = 64, OTHER = 128 };
enum { CLOSED, CODE, SERVER, ADDRESS, FRIENDS, NAME, READ, WRITE, TYPE, UPDATE };     /* what is open: a room code, which server, the address of an own one; friends, somebody's name, a message, a ready one to send, one to type; a newer build */
#define WHITE 0xFFFFFFFF
#define PALE 0xFFA8D8F8
#define YELLOW 0xFFFFD860
#define RED 0xFFFF9070
#define GREEN 0xFF70E890
#define UNDER 0xFF103878
void bf_box(int x, int y, int w, int h, unsigned int colour);
void bf_panel(int x, int y, int w, int h);
int bf_width(int large, const char *s);
void bf_draw(int large, int x, int y, const char *s, unsigned int colour, unsigned int under);
void bf_face(const unsigned char *data, int x, int y, int size);       /* a picture of the store's, up to 64 wide */
void bf_middle(int large, int x, int w, int y, const char *s, unsigned int colour, unsigned int under);
void bf_open(int which);                    /* CLOSED closes it */
int bf_opened(void);
int bf_push(int button);                    /* UP, DOWN or YES, pressed for the game; 0: not yet */
#endif
