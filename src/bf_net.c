/* A local network that does not exist: what the game asks of its own network library, answered over the room.
Player n of the room has the address 10.66.0.n+1. Datagrams go as unreliable messages, streams as reliable ones.

A message: kind, then
  DATAGRAM  part (high half: number of parts, low half: this one), its number (2), port from (2), port to (2), data
  OPEN      whose stream (1), its number (2), port to (2)
  DATA      whose, number, data
  TAKEN     whose, number, bytes read since the last one (2)
  CLOSE     whose, number

With System Link the same sockets lead to a real network instead: each has one of the console's own behind it (bf_linkStart). The numbers the
game knows stay the same, as it opens two of them when it starts and keeps them. */
#include <xtl.h>
#include <winsockx.h>
#include "bf.h"

#define SOCKETS 12
#define FIRST 0x100                         /* the number of the first one */
#define BIGGEST 1304                        /* the game never asks for more than its 0x518 */
#define QUEUE 40
#define STREAM 8192                         /* what one side may have on its way */
#define PART 1000
#define TELL 512
#define OPTIONS 4

enum { DATAGRAM = 1, OPEN, DATA, TAKEN, CLOSE };
enum { FREE, PACKETS, FRESH, LISTENING, WAITING, STREAMING };           /* WAITING: opened from there, not accepted yet */

typedef struct packet
{
	int size, peer, order;                  /* size 0: free; order: which was first */
	unsigned short from, to;
	unsigned char data[BIGGEST];
} packet;

typedef struct endpoint
{
	int kind;
	unsigned short port;                    /* ours; for a stream not accepted, the one asked for */
	int peer, owner, number;                /* a stream's name: who opened it, and that one's count */
	int openDue, closeDue, closed;          /* closed: there will be no more from there */
	int dropped;                            /* closed here too: free once CLOSE is out */
	int away;                               /* bytes sent and not read there yet */
	int linked;                             /* System Link: `real` is behind it */
	SOCKET real;
	int options;                            /* what the game has set, for a real one opened later: without leave to broadcast no search goes out */
	struct { int level, name, size; char value[8]; } option[OPTIONS];
	int start, size, taken;                 /* in the ring; read since we last said so */
	unsigned char ring[STREAM];
} endpoint;

static endpoint ends[SOCKETS] = { 0 };
static packet queue[QUEUE] = { 0 };
static struct { int number, parts, have, size; unsigned char data[2 * PART]; } halves[2] = { 0 };    /* put together again, for each player */
static int arrivals = 0, streams = 0, datagrams = 0;
static DWORD linkedSince = 0;
int bf_linked = 0;                          /* 1: the network is the real one, -1: it did not start */

int __stdcall bf_recvfrom(SOCKET s, char *data, int size, int flags, SOCKADDR_IN *address, int *length);
#define together() (bf_room.state == BF_TOGETHER)
#define inRoom() (bf_room.state == BF_WAITING || bf_room.state == BF_TOGETHER)

static void put16(unsigned char *p, int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static int get16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static int fail(int error) { SetLastError(error); return -1; }

static endpoint *find(SOCKET s)
{
	unsigned int i = (unsigned int)s - FIRST;

	return i < SOCKETS && ends[i].kind != FREE && !ends[i].dropped ? &ends[i] : NULL;
}

#ifdef BF_TEST
volatile int bf_testLate = 0;               /* tools: the real network starts this many ms later; below 0: and options set before are forgotten */
int bf_testNet[24] = { 0 };                 /* System Link: 0 sends, 1 last result, 2 last error, 3 to, 4 size, 5 failed; 6 recvs, 7 last good size; 8 asked for the address, 9 kind, 10 address, 11 cable; 12 options set before the real one */
#endif

static int real(int result)                 /* the game asks for the error from its own library */
{
	if (result == SOCKET_ERROR)
		SetLastError(WSAGetLastError());
	return result;
}

static endpoint *take(int kind)
{
	int i;

	for (i = 0; i < SOCKETS; i++) {
		if (ends[i].kind == FREE) {
			memset(&ends[i], 0, sizeof(ends[i]) - STREAM);
			ends[i].kind = kind;
			return &ends[i];
		}
	}
	return NULL;
}

static endpoint *stream(int peer, const unsigned char *p)
{
	int i;

	for (i = 0; i < SOCKETS; i++)
		if ((ends[i].kind == WAITING || ends[i].kind == STREAMING) && ends[i].peer == peer && ends[i].owner == p[0] && ends[i].number == get16(p + 1))
			return &ends[i];
	return NULL;
}

/* ---- to and from the room ---- */

static int tell(endpoint *e, int kind, int value, int words)
{
	unsigned char m[6];

	m[0] = (unsigned char)kind;
	m[1] = (unsigned char)e->owner;
	put16(m + 2, e->number);
	put16(m + 4, value);
	return online_np_send(&bf_netplay, e->peer, 1, m, words ? 6 : 4);
}

void bf_netFlush(void)
{
	int i;

	for (i = 0; i < SOCKETS; i++) {
		endpoint *e = &ends[i];

		if (e->kind != STREAMING && e->kind != WAITING)
			continue;
		if (e->openDue && tell(e, OPEN, e->port, 1))
			e->openDue = 0;
		if (e->openDue)
			continue;
		if (e->taken && (e->taken >= TELL || !e->size) && tell(e, TAKEN, e->taken, 1))
			e->taken = 0;
		if (e->closeDue == 1 && tell(e, CLOSE, 0, 0))
			e->closeDue = 2;
		if (e->dropped && (e->closeDue == 2 || !together()))
			e->kind = FREE;
	}
}

static void arrived(int peer, int from, int to, const unsigned char *data, int size)
{
	int i, use = 0;

	for (i = 0; i < SOCKETS && !(ends[i].kind == PACKETS && ends[i].port == to); i++)
		;
	if (i == SOCKETS || size <= 0 || size > BIGGEST)
		return;
	for (i = 0; i < QUEUE; i++) {                       /* a free one, or the oldest */
		if (!queue[i].size) {
			use = i;
			break;
		}
		if (queue[i].order - queue[use].order < 0)
			use = i;
	}
	if (queue[use].size)
		bf_room.lost++;
	queue[use].size = size;
	queue[use].peer = peer;
	queue[use].from = (unsigned short)from;
	queue[use].to = (unsigned short)to;
	queue[use].order = arrivals++;
	memcpy(queue[use].data, data, size);
	bf_room.received++;
}

void bf_netReceive(int peer, const unsigned char *data, int size)
{
	endpoint *e;
	int i, n, part, parts;

	if (size < 4 || peer < 0 || peer > 1)
		return;
	if (data[0] == DATAGRAM && size > 8) {
		parts = data[1] >> 4;
		part = data[1] & 15;
		n = size - 8;
		if (parts == 1) {
			arrived(peer, get16(data + 4), get16(data + 6), data + 8, n);
			return;
		}
		if (parts != 2 || part > 1 || n > PART || (!part && n != PART))
			return;
		if (halves[peer].number != get16(data + 2) || halves[peer].have == 3) {
			halves[peer].number = get16(data + 2);
			halves[peer].have = 0;
		}
		memcpy(halves[peer].data + part * PART, data + 8, n);
		halves[peer].have |= 1 << part;
		if (part)
			halves[peer].size = PART + n;
		if (halves[peer].have == 3)
			arrived(peer, get16(data + 4), get16(data + 6), halves[peer].data, halves[peer].size);
		return;
	}
	if (data[0] == OPEN && size == 6 && data[1] == peer) {
		for (i = 0; i < SOCKETS && !(ends[i].kind == LISTENING && ends[i].port == get16(data + 4)); i++)
			;
		if (stream(peer, data + 1))
			return;
		e = take(WAITING);
		if (!e)
			return;
		e->peer = peer;
		e->owner = data[1];
		e->number = get16(data + 2);
		e->port = (unsigned short)get16(data + 4);
		if (i == SOCKETS)                               /* nobody listens */
			e->closeDue = e->dropped = 1;
		return;
	}
	e = stream(peer, data + 1);
	if (!e)
		return;
	if (data[0] == DATA) {
		n = size - 4;
		if (n > STREAM - e->size)                       /* it does not send more than we have room for */
			return;
		for (i = 0; i < n; i++)
			e->ring[(e->start + e->size + i) % STREAM] = data[4 + i];
		e->size += n;
		if (e->dropped) {                               /* nobody reads it */
			e->taken += e->size;
			e->size = 0;
		}
	} else if (data[0] == TAKEN && size == 6) {
		e->away -= get16(data + 4);
	} else if (data[0] == CLOSE) {
		e->closed = 1;
	}
}

void bf_netLeft(int peer)
{
	int i;

	for (i = 0; i < SOCKETS; i++) {
		if ((ends[i].kind == WAITING || ends[i].kind == STREAMING) && ends[i].peer == peer) {
			ends[i].closed = 1;
			ends[i].closeDue = 2;
			if (ends[i].kind == WAITING || ends[i].dropped)
				ends[i].kind = FREE;
		}
	}
	for (i = 0; i < QUEUE; i++)
		if (queue[i].peer == peer)
			queue[i].size = 0;
	halves[peer & 1].have = 0;
}

void bf_netReset(void)
{
	bf_netLeft(0);
	bf_netLeft(1);
}

/* ---- System Link: the real network ---- */

static int openReal(endpoint *e, int type)
{
	e->real = socket(AF_INET, type, 0);
	e->linked = e->real != INVALID_SOCKET;
	return e->linked;
}

/* the console's own network, for as long as System Link is chosen; the room has given it back. What the game has open already gets a real one */
void bf_linkStart(void)
{
	XNetStartupParams parameters;
	SOCKADDR_IN address;
	WSADATA data;
	u_long yes = 1;
	int i, k;

	memset(&parameters, 0, sizeof(parameters));
	parameters.cfgSizeOfStruct = sizeof(parameters);
	parameters.cfgFlags = 0;                                    /* secure, as in the shop's version of the game: works on a bare cable, where nobody has an address */
	bf_linked = -1;
	if (XNetStartup(&parameters))
		return;
	if (WSAStartup(MAKEWORD(2, 2), &data)) {
		XNetCleanup();
		return;
	}
	bf_linked = 1;
	linkedSince = GetTickCount();
	for (i = 0; i < SOCKETS; i++) {
		endpoint *e = &ends[i];

		if (e->kind != PACKETS && e->kind != LISTENING && e->kind != FRESH)
			continue;
		if (!openReal(e, e->kind == PACKETS ? SOCK_DGRAM : SOCK_STREAM))
			continue;
		ioctlsocket(e->real, FIONBIO, &yes);
#ifdef BF_TEST
		bf_testNet[12] = e->options;
		if (bf_testLate < 0)
			e->options = 0;
#endif
		for (k = 0; k < e->options; k++)
			setsockopt(e->real, e->option[k].level, e->option[k].name, e->option[k].value, e->option[k].size);
		if (!e->port)
			continue;
		memset(&address, 0, sizeof(address));
		address.sin_family = AF_INET;
		put16((unsigned char *)&address.sin_port, e->port);
		bind(e->real, (const struct sockaddr *)&address, sizeof(address));
		if (e->kind == LISTENING)
			listen(e->real, 32);
	}
}

void bf_linkStop(void)
{
	int i;

	for (i = 0; i < SOCKETS; i++) {
		if (ends[i].kind == FREE || !ends[i].linked)
			continue;
		closesocket(ends[i].real);
		ends[i].linked = 0;
		if (ends[i].kind == STREAMING) {                /* it ends for the game as if the other had gone */
			ends[i].closed = 1;
			ends[i].closeDue = 2;
		}
	}
	if (bf_linked > 0) {
		WSACleanup();
		XNetCleanup();
	}
	bf_linked = 0;
}

/* ---- XNet ---- */

INT __stdcall bf_XNetStartup(const XNetStartupParams *parameters) { bf_roomInit(); return 0; }
INT __stdcall bf_WSAStartup(WORD version, WSADATA *data) { memset(data, 0, sizeof(*data)); data->wVersion = data->wHighVersion = version; return 0; }

INT __stdcall bf_XNetRandom(BYTE *buffer, UINT size)
{
	static unsigned int seed = 0;
	LARGE_INTEGER now;

	if (inRoom() || bf_linked > 0)
		return XNetRandom(buffer, size);
	for (; size; size--) {                              /* only names a session that nobody can reach yet */
		QueryPerformanceCounter(&now);
		seed = (seed ^ now.LowPart) * 0x01000193 + 0x9E3779B9;
		*buffer++ = (BYTE)(seed >> 16);
	}
	return 0;
}

/* what is said in the room is encrypted by netplay: these keys only have to differ */
INT __stdcall bf_XNetCreateKey(XNKID *id, XNKEY *key)
{
	if (bf_linked > 0)
		return XNetCreateKey(id, key);
	bf_XNetRandom((BYTE *)id, sizeof(*id));
	bf_XNetRandom((BYTE *)key, sizeof(*key));
	id->ab[0] &= 0x0F;                                  /* a key of a local network */
	return 0;
}

INT __stdcall bf_XNetRegisterKey(const XNKID *id, const XNKEY *key) { return bf_linked > 0 ? XNetRegisterKey(id, key) : 0; }
INT __stdcall bf_XNetUnregisterKey(const XNKID *id) { return bf_linked > 0 ? XNetUnregisterKey(id) : 0; }
INT __stdcall bf_XNetUnregisterInAddr(const IN_ADDR address) { return bf_linked > 0 ? XNetUnregisterInAddr(address) : 0; }
INT __stdcall bf_XNetQosListen(const XNKID *id, const BYTE *data, UINT size, DWORD speed, DWORD flags) { return bf_linked > 0 ? XNetQosListen(id, data, size, speed, flags) : 0; }
INT __stdcall bf_XNetQosRelease(XNQOS *qos) { return bf_linked > 0 ? XNetQosRelease(qos) : 0; }

static void player(XNADDR *a, int slot)
{
	memset(a, 0, sizeof(*a));
	a->ina.S_un.S_un_b.s_b1 = 10;
	a->ina.S_un.S_un_b.s_b2 = 66;
	a->ina.S_un.S_un_b.s_b4 = (unsigned char)(slot + 1);
	a->abEnet[0] = 2;                                   /* the other console is told apart by this one */
	a->abEnet[1] = 'B';
	a->abEnet[2] = 'F';
	a->abEnet[5] = (BYTE)(slot + 1);
}

static int peerAt(DWORD address)                        /* the player with this address, or -1 */
{
	int slot = (int)(address >> 24) - 1;

	return (address & 0xFFFFFF) == 0x00420A && slot >= 0 && slot < 2 && slot != bf_room.slot ? slot : -1;
}

DWORD __stdcall bf_XNetGetTitleXnAddr(XNADDR *a)
{
	if (bf_mode == BF_LINK) {
		DWORD kind = bf_linked > 0 ? XNetGetTitleXnAddr(a) : bf_linked ? XNET_GET_XNADDR_NONE : XNET_GET_XNADDR_PENDING;

		/* the game asks once and keeps the answer; it is not yet known to a router for a moment. On a bare cable it stays without an address */
		if (kind != XNET_GET_XNADDR_PENDING && bf_linked > 0 && !a->ina.s_addr && GetTickCount() - linkedSince < 5000)
			kind = XNET_GET_XNADDR_PENDING;
#ifdef BF_TEST
		bf_testNet[8]++; bf_testNet[9] = (int)kind; bf_testNet[10] = (int)a->ina.s_addr; bf_testNet[11] = (int)XNetGetEthernetLinkStatus();
#endif
		return kind;
	}
	/* the game takes this down before a room is open: who opens one is its first, and who enters another's is told anew (bf_room.c) */
	player(a, inRoom() ? bf_room.slot : 0);
	return XNET_GET_XNADDR_ETHERNET | XNET_GET_XNADDR_STATIC;
}

INT __stdcall bf_XNetXnAddrToInAddr(const XNADDR *a, const XNKID *id, IN_ADDR *address)
{
	if (bf_linked > 0)
		return XNetXnAddrToInAddr(a, id, address);
	*address = a->ina;
	return 0;
}

INT __stdcall bf_XNetInAddrToXnAddr(const IN_ADDR address, XNADDR *a, XNKID *id)
{
	int slot = peerAt(address.s_addr);

	if (bf_linked > 0)
		return XNetInAddrToXnAddr(address, a, id);
	if (slot < 0)
		return WSAEINVAL;
	player(a, slot);
	return 0;
}

/* ---- sockets ---- */

SOCKET __stdcall bf_socket(int family, int type, int protocol)
{
	endpoint *e;

	bf_lock();
	e = take(type == SOCK_STREAM ? FRESH : PACKETS);
	if (e && bf_linked > 0 && !openReal(e, type)) {
		e->kind = FREE;
		e = NULL;
	}
	bf_unlock();
	return e ? (SOCKET)(FIRST + (e - ends)) : (SOCKET)fail(WSAENOBUFS);
}

static void finish(endpoint *e)                         /* no more from here */
{
	if (e->kind == STREAMING && !e->closeDue)
		e->closeDue = 1;
}

int __stdcall bf_closesocket(SOCKET s)
{
	endpoint *e;
	int i;

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		closesocket(e->real);
		e->kind = FREE;
	} else if (e && e->kind == STREAMING) {
		finish(e);
		e->dropped = 1;
		e->taken += e->size;
		e->size = 0;
		bf_netFlush();
	} else if (e) {
		for (i = 0; i < QUEUE; i++)
			if (e->kind == PACKETS && queue[i].to == e->port)
				queue[i].size = 0;
		e->kind = FREE;
	}
	bf_unlock();
	return e ? 0 : fail(WSAENOTSOCK);
}

int __stdcall bf_shutdown(SOCKET s, int how)
{
	endpoint *e;

	bf_lock();
	e = find(s);
	if (e && e->linked)
		shutdown(e->real, how);
	else if (e && how != SD_RECEIVE) {
		finish(e);
		bf_netFlush();
	}
	bf_unlock();
	return e ? 0 : fail(WSAENOTSOCK);
}

int __stdcall bf_ioctlsocket(SOCKET s, long command, u_long *value)                      /* nothing of the room ever waits */
{
	endpoint *e = find(s);

	return e && e->linked ? real(ioctlsocket(e->real, command, value)) : 0;
}

int __stdcall bf_setsockopt(SOCKET s, int level, int name, const char *value, int size)
{
	endpoint *e;
	int i, result;

	bf_lock();
	e = find(s);
	if (e && size > 0 && size <= sizeof(e->option[0].value)) {
		for (i = 0; i < e->options && (e->option[i].level != level || e->option[i].name != name); i++)
			;
		if (i < OPTIONS) {
			e->option[i].level = level;
			e->option[i].name = name;
			e->option[i].size = size;
			memcpy(e->option[i].value, value, size);
			e->options = max(e->options, i + 1);
		}
	}
	result = e && e->linked ? real(setsockopt(e->real, level, name, value, size)) : 0;
	bf_unlock();
	return result;
}

int __stdcall bf_bind(SOCKET s, const SOCKADDR_IN *address, int size)
{
	endpoint *e = find(s);

	if (!e)
		return fail(WSAENOTSOCK);
	e->port = (unsigned short)get16((const unsigned char *)&address->sin_port);
	return e->linked ? real(bind(e->real, (const struct sockaddr *)address, size)) : 0;
}

int __stdcall bf_listen(SOCKET s, int most)
{
	endpoint *e = find(s);

	if (!e)
		return fail(WSAENOTSOCK);
	e->kind = LISTENING;
	return e->linked ? real(listen(e->real, most)) : 0;
}

int __stdcall bf_connect(SOCKET s, const SOCKADDR_IN *address, int size)
{
	endpoint *e;
	int peer = peerAt(address->sin_addr.s_addr), error = 0;

	bf_lock();
	e = find(s);
	if (!e || e->kind != FRESH)
		error = WSAENOTSOCK;
	else if (e->linked) {
		e->kind = STREAMING;
		if (connect(e->real, (const struct sockaddr *)address, size))
			error = WSAGetLastError();
	}
	else if (peer < 0 || !together())
		error = WSAEHOSTUNREACH;
	else {
		e->kind = STREAMING;
		e->peer = peer;
		e->owner = bf_room.slot;
		e->number = ++streams & 0xFFFF;
		e->port = (unsigned short)get16((const unsigned char *)&address->sin_port);
		e->openDue = 1;
		bf_netFlush();
	}
	bf_unlock();
	return error ? fail(error) : 0;
}

static void from(SOCKADDR_IN *address, int *size, int peer, int port)
{
	XNADDR a;

	if (!address)
		return;
	player(&a, peer);
	memset(address, 0, sizeof(*address));
	address->sin_family = AF_INET;
	address->sin_addr = a.ina;
	put16((unsigned char *)&address->sin_port, port);
	if (size)
		*size = sizeof(*address);
}

SOCKET __stdcall bf_accept(SOCKET s, SOCKADDR_IN *address, int *size)
{
	endpoint *e;
	int i, found = -1;

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		endpoint *f = take(STREAMING);
		int error = WSAENOBUFS;

		if (f) {
			f->real = accept(e->real, (struct sockaddr *)address, size);
			f->linked = f->real != INVALID_SOCKET;
			if (!f->linked) {
				error = WSAGetLastError();
				f->kind = FREE;
			}
		}
		bf_unlock();
		return f && f->linked ? (SOCKET)(FIRST + (f - ends)) : (SOCKET)fail(error);
	}
	for (i = 0; e && i < SOCKETS && found < 0; i++) {
		if (ends[i].kind == WAITING && !ends[i].dropped && ends[i].port == e->port) {
			ends[i].kind = STREAMING;
			found = i;
			from(address, size, ends[i].peer, ends[i].number);
		}
	}
	bf_unlock();
	return found >= 0 ? (SOCKET)(FIRST + found) : (SOCKET)fail(e ? WSAEWOULDBLOCK : WSAENOTSOCK);
}

int __stdcall bf_send(SOCKET s, const char *data, int size, int flags)
{
	unsigned char m[4 + PART];
	endpoint *e;
	int sent = 0, n, error = 0;

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		sent = real(send(e->real, data, size, flags));
		bf_unlock();
		return sent;
	}
	if (!e || e->kind != STREAMING)
		error = WSAENOTCONN;
	else if (e->closeDue || e->closed || !together())
		error = WSAECONNRESET;
	else if (!e->openDue) {
		while (sent < size) {
			n = min(size - sent, min(PART, STREAM - e->away));
			if (n <= 0)
				break;
			m[0] = DATA;
			m[1] = (unsigned char)e->owner;
			put16(m + 2, e->number);
			memcpy(m + 4, data + sent, n);
			if (!online_np_send(&bf_netplay, e->peer, 1, m, 4 + n))
				break;
			sent += n;
			e->away += n;
			bf_room.streamed += n;
		}
	}
	bf_unlock();
	return error ? fail(error) : sent || !size ? sent : fail(WSAEWOULDBLOCK);
}

int __stdcall bf_recv(SOCKET s, char *data, int size, int flags)
{
	endpoint *e;
	int i, n = 0, error = 0;

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		n = real(recv(e->real, data, size, flags));
		bf_unlock();
		return n;
	}
	if (e && e->kind == PACKETS) {
		bf_unlock();
		return bf_recvfrom(s, data, size, flags, NULL, NULL);
	}
	if (!e || e->kind != STREAMING)
		error = WSAENOTCONN;
	else if (e->size) {
		n = min(size, e->size);
		for (i = 0; i < n; i++)
			data[i] = e->ring[(e->start + i) % STREAM];
		e->start = (e->start + n) % STREAM;
		e->size -= n;
		e->taken += n;
	} else if (!e->closed)
		error = WSAEWOULDBLOCK;
	bf_unlock();
	return error ? fail(error) : n;
}

int __stdcall bf_sendto(SOCKET s, const char *data, int size, int flags, const SOCKADDR_IN *address, int length)
{
	unsigned char m[8 + PART];
	endpoint *e;
	int parts = size > PART ? 2 : 1, part, n, all = address->sin_addr.s_addr == INADDR_BROADCAST, peer = all ? !bf_room.slot : peerAt(address->sin_addr.s_addr);

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		n = real(sendto(e->real, data, size, flags, (const struct sockaddr *)address, length));
#ifdef BF_TEST
		bf_testNet[0]++; bf_testNet[1] = n; bf_testNet[3] = (int)address->sin_addr.s_addr; bf_testNet[4] = size;
		if (n < 0) { bf_testNet[2] = WSAGetLastError(); bf_testNet[5]++; }
#endif
		bf_unlock();
		return n;
	}
	if (e && peer >= 0 && size <= BIGGEST && together()) {      /* to nobody: lost, as on a real one */
		datagrams++;
		for (part = 0; part < parts; part++) {
			n = min(size - part * PART, PART);
			m[0] = DATAGRAM;
			m[1] = (unsigned char)(parts << 4 | part);
			put16(m + 2, datagrams);
			put16(m + 4, e->port);
			memcpy(m + 6, &address->sin_port, 2);
			memcpy(m + 8, data + part * PART, n);
			online_np_send(&bf_netplay, peer, 0, m, 8 + n);
		}
		bf_room.sent++;
	}
	bf_unlock();
	return e ? size : fail(WSAENOTSOCK);
}

int __stdcall bf_recvfrom(SOCKET s, char *data, int size, int flags, SOCKADDR_IN *address, int *length)
{
	endpoint *e;
	packet *p = NULL;
	int i, n = 0;

	bf_lock();
	e = find(s);
	if (e && e->linked) {
		n = real(recvfrom(e->real, data, size, flags, (struct sockaddr *)address, length));
		bf_unlock();
		return n;
	}
	for (i = 0; e && i < QUEUE; i++)
		if (queue[i].size && queue[i].to == e->port && (!p || queue[i].order - p->order < 0))
			p = &queue[i];
	if (p) {
		n = min(size, p->size);
		memcpy(data, p->data, n);
		from(address, length, p->peer, p->from);
		p->size = 0;
	}
	bf_unlock();
	return p ? n : fail(e ? WSAEWOULDBLOCK : WSAENOTSOCK);
}

static int keep(fd_set *set, int kind)                  /* 0 can be read, 1 can be written, 2 went wrong */
{
	unsigned int i, n = 0;
	int k;

	if (!set)
		return 0;
	for (i = 0; i < set->fd_count; i++) {
		endpoint *e = find(set->fd_array[i]);
		int yes = 0;

		if (e && e->kind == STREAMING)
			yes = kind == 0 ? e->size || e->closed : kind == 1 ? !e->openDue && !e->closed && !e->closeDue && e->away < STREAM : e->closed && e->openDue;
		else if (e && kind == 0 && e->kind == PACKETS)
			for (k = 0; k < QUEUE; k++)
				yes |= queue[k].size && queue[k].to == e->port;
		else if (e && kind == 0 && e->kind == LISTENING)
			for (k = 0; k < SOCKETS; k++)
				yes |= ends[k].kind == WAITING && !ends[k].dropped && ends[k].port == e->port;
		else if (e && kind == 1)
			yes = 1;
		if (yes)
			set->fd_array[n++] = set->fd_array[i];
	}
	set->fd_count = n;
	return n;
}

static fd_set *realSet(const fd_set *set, fd_set *to)
{
	unsigned int i;

	to->fd_count = 0;
	for (i = 0; set && i < set->fd_count; i++) {
		endpoint *e = find(set->fd_array[i]);

		if (e && e->linked)
			to->fd_array[to->fd_count++] = e->real;
	}
	return to->fd_count ? to : NULL;
}

static int keepReal(fd_set *set, fd_set *from)          /* of ours, those whose real one is still there */
{
	unsigned int i, k, n = 0;

	if (!set)
		return 0;
	for (i = 0; i < set->fd_count; i++) {
		endpoint *e = find(set->fd_array[i]);

		for (k = 0; e && e->linked && k < from->fd_count; k++) {
			if (from->fd_array[k] == e->real) {
				set->fd_array[n++] = set->fd_array[i];
				break;
			}
		}
	}
	set->fd_count = n;
	return n;
}

int __stdcall bf_select(int unused, fd_set *read, fd_set *write, fd_set *wrong, const struct timeval *wait)
{
	int n;

	bf_lock();
	if (bf_linked > 0) {
		static fd_set r, w, x;
		static const struct timeval now = { 0, 0 };
		fd_set *a = realSet(read, &r), *b = realSet(write, &w), *c = realSet(wrong, &x);

		n = a || b || c ? real(select(0, a, b, c, &now)) : 0;
		if (n >= 0)
			n = keepReal(read, &r) + keepReal(write, &w) + keepReal(wrong, &x);
		bf_unlock();
		return n;
	}
	n = keep(read, 0) + keep(write, 1) + keep(wrong, 2);
	bf_unlock();
	return n;
}
