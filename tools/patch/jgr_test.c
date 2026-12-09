/* The title MK-51058's patches (core/patch/patch_jgr.c), with no disc:
 * its tables against the game's own words; its vertical blank hook, its
 * traps and what it does when a state is saved and loaded, against a
 * main memory in which this test plays the game's part - the turn's
 * control block, a state that steps, the journal and the lists the turn
 * puts back from; and what it moves for a picture, on words taken from
 * the disc at four steps in a row (sh tools/patch/jgr_run.sh). What the
 * game itself does with them is measured on the disc: docs/patch-jgr.md,
 * tools/patch/jgr_disc.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "patch/patch_manager.h"
#include "reios/reios.h"
#include "hw/mem/_vmem.h"
#include "hw/pvr/spg.h"
#include "hw/sh4/sh4_sched.h"
#include "hw/sh4/sh4_if.h"

ip_meta_t ip_meta;

/* (32 MB: Expansion RAM's machine) */
#define MEM_SIZE (32 * 1024 * 1024)
static u8 *mem;
static u8 *at(u32 a) { return &mem[(a - 0x8C000000) % MEM_SIZE]; }
u8 DYNACALL _vmem_ReadMem8(u32 a) { return *at(a); }
u16 DYNACALL _vmem_ReadMem16(u32 a) { u16 v; memcpy(&v, at(a), 2); return v; }
u32 DYNACALL _vmem_ReadMem32(u32 a) { u32 v; memcpy(&v, at(a), 4); return v; }
void DYNACALL _vmem_WriteMem8(u32 a, u8 v) { *at(a) = v; }
void DYNACALL _vmem_WriteMem16(u32 a, u16 v) { memcpy(at(a), &v, 2); }
void DYNACALL _vmem_WriteMem32(u32 a, u32 v) { memcpy(at(a), &v, 4); }
u8 *GetMemPtr(u32 a, u32 size) { (void)size; return at(a); }
void spg_set_unlock_hz(u32 hz) { (void)hz; }
void sh4_set_cycle_percent(u32 percent) { (void)percent; }
u64 sh4_sched_now64(void) { return 0; }
/* the machine's memory: a Dreamcast's, or with Expansion RAM a NAOMI's */
unsigned RAM_SIZE = 16u * 1024u * 1024u, VRAM_SIZE = 8u * 1024u * 1024u;
/* video and sound memory (none here but jgr_test's) */
VArray2 vram, aica_ram;

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static u32 rd(u32 a) { return _vmem_ReadMem32(a); }
static void wr(u32 a, u32 v) { _vmem_WriteMem32(a, v); }
static float rdf(u32 a) { u32 v = rd(a); float f; memcpy(&f, &v, 4); return f; }
static void wrf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); wr(a, v); }

/* The turn's code, control block, journal and lists, as patch_jgr.c has
 * them */
#define CAVE    0x8C004000u
#define LEFT    0x8C0040C2u
#define CTL     0x8C004200u
#define JOURNAL 0x8C004240u
#define JROOM   480u
#define LIST    0x8C005140u
#define ROOM    1496u
#define LIST2   0x8C008400u
#define ENTRY   0x8C014378u
#define DRAWS   0x8C2E9D04u
#define TURN    (CTL + 0)
#define PHASE   (CTL + 4)
#define STEPS   (CTL + 8)
#define UNDO    (CTL + 12)
#define UNDO2   (CTL + 16)
#define TURNS   (CTL + 20)
#define LEAVE   (CTL + 24)
#define DRAW    (CTL + 28)
#define JCOUNT  (CTL + 32)
#define LOST    (CTL + 36)
#define TAINT   (CTL + 40)
#define ALIEN   (CTL + 44)

/* Words of the state: a place that moves evenly, one that jumps, a
 * packed word that keeps its lower half, a figure's three joints, an
 * address, a count, a variable the drawing stores to (the sky's angle
 * is one of a range of them) that moves evenly, and a word of the heap
 * the drawing advances for itself */
#define EVEN   0x8C2C9E08u
#define JUMPS  0x8C2C9E0Cu
#define PACKED 0x8C2C9E20u
#define JOINTS 0x8C483B74u
#define LINK   0x8C2E99A4u
#define COUNT  0x8C2E2E18u
#define DRAWN  0x8C2FACCCu
#define OWN    0x8C375900u

static const pdc_patch_write_t *find(const pdc_patch_write_t *t, size_t n, u32 address)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (t[i].address == address)
			return &t[i];
	return NULL;
}

/* The state after step @k */
static void state(unsigned k)
{
	unsigned j;

	wrf(EVEN, 1000.0f + 2.0f * (float)k);
	wrf(JUMPS, k < 3 ? 5.0f + 0.5f * (float)k : 900.0f);
	wr(PACKED, 0x40FF0000u - (k << 16) * 2 + 0x1234u);
	for (j = 0; j < 3; j++)
	{
		/* (two angles in a word, the third in the half of the next; the
		 * second joint's first angle goes through zero) */
		wr(JOINTS + j * 32, ((0x1000u + k * 0x100u) << 16) | ((0xFF00u + k * 0x80u + j) & 0xFFFFu));
		wr(JOINTS + j * 32 + 4, (0x8000u - k * 0x40u) & 0xFFFFu);
	}
	wr(LINK, 0x8C580000u + k * 0x200u);
	wr(COUNT, 3000 - k);
	wrf(DRAWN, 3.0f + 0.25f * (float)k);
	wrf(OWN, 300.0f + 1.5f * (float)k);
}

/* What the turn's code does after it has drawn: what the journal has
 * goes back, last first, after a draw between two steps that is not
 * tainted; then the lists' pairs */
static unsigned put_back(void)
{
	const unsigned n = rd(UNDO), n2 = rd(UNDO2);
	unsigned i;

	if (rd(DRAW) == 1 && rd(TAINT) == 0)
		for (i = rd(JCOUNT); i-- > 0; )
			wr(rd(JOURNAL + i * 8), rd(JOURNAL + i * 8 + 4));
	wr(DRAW, 0);
	CHECK(n <= ROOM);
	wr(UNDO, 0);
	wr(UNDO2, 0);
	for (i = 0; i < n; i++)
		wr(rd(LIST + i * 8), rd(LIST + i * 8 + 4));
	for (i = 0; i < n2; i++)
		wr(rd(LIST2 + i * 8), rd(LIST2 + i * 8 + 4));
	return n + n2;
}

/* The turn's code begins a draw */
static void draw_begins(unsigned turns)
{
	wr(DRAW, rd(PHASE) + 1 >= turns ? 2 : 1);
	wr(JCOUNT, 0);
	wr(TAINT, 0);
}

/* The SH4 at a trap */
static Sh4Context cpu;

static int trap_at(u32 pc)
{
	cpu.pc = pc + 2;
	return pdc_patch_manager_trap(pc, &cpu);
}

/* The game's program, where the title looks for it before it writes
 * its tables */
static void program(void)
{
	const pdc_patch_write_t *own;
	size_t count = 0, i;

	wr(0x8C014340u, 0x400BD00Eu);
	wr(0x8C0D9378u, 0x6002D00Fu);
	wr(0x8C28D66Cu, 0x00027FFCu);
	/* (the models' routines, next to Code Optimizations' traps) */
	wr(0x8C2336C0u, 0x67466346u);
	wr(0x8C2337B8u, 0xFFCBFFDBu);
	wr(0x8C232150u, 0x63632F86u);
	wr(0x8C235DFCu, 0x03836746u);
	wr(0x8C235D20u, 0x6E732FD6u);
	wr(0x8C2956E4u, 0xFFCBFFDBu);
	wr(0x8C2944ECu, 0x2FC62FD6u);
	wr(0x8C294370u, 0x2FA62FB6u);
	/* (and the game's words where Graphics Enhancements writes) */
	own = pdc_patch_title_jgr.gfx(0, &count);
	for (i = 0; own && i < count; i++)
		if (own[i].bits == 32)
			wr(own[i].address, own[i].value);
		else
			_vmem_WriteMem16(own[i].address, (u16)own[i].value);
	/* (and where Widescreen writes) */
	own = pdc_patch_title_jgr.wide(0, &count);
	for (i = 0; own && i < count; i++)
		wr(own[i].address, own[i].value);
	/* (and where Expansion RAM Enhancements writes) */
	own = pdc_patch_title_jgr.xram(0, &count);
	for (i = 0; own && i < count; i++)
		wr(own[i].address, own[i].value);
	/* (and Code Optimizations' traps, in force with FPS Unlock) */
	own = pdc_patch_title_jgr.code(1, &count);
	for (i = 0; own && i < count; i++)
		_vmem_WriteMem16(own[i].address, (u16)own[i].value);
}

/* The game's memory with the option's words in it, at the first step */
static void begin(unsigned fps)
{
	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(fps, 0) == fps);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	state(0);
	wr(TURN, 2);
	wr(ENTRY, 0x8C0B2828u);
	pdc_patch_manager_vblank();
	CHECK(rd(ENTRY) == CAVE);
}

/* A step and its turns, as the game makes them; @blended: the pictures
 * between this step and the one before are expected to be moved */
static void step(unsigned fps, unsigned k, int blended)
{
	const unsigned turns = fps / 30;
	unsigned p;

	state(k);
	wr(STEPS, k + 1);
	for (p = 0; p < turns; p++)
	{
		const int between = p + 1 < turns;

		wr(PHASE, p);
		wr(TURN, 2);
		pdc_patch_manager_vblank();
		CHECK(rd(TURN) == 3);
		CHECK(rd(TURNS) == turns);
		if (!between)
			CHECK(rd(UNDO) == 0 && rd(UNDO2) == 0);
		if (!between || !blended)
			CHECK(rdf(EVEN) == 1000.0f + 2.0f * (float)k);
		else
		{
			const float t = (float)(p + 1) / (float)turns;
			const float want = 1000.0f + 2.0f * (float)(k - 1) + 2.0f * t;
			const u32 joint = rd(JOINTS + 32);

			/* a place that goes on evenly: between the two steps */
			CHECK(rdf(EVEN) > want - 0.01f && rdf(EVEN) < want + 0.01f);
			/* one that jumps: as it is after the step */
			if (k == 3)
				CHECK(rdf(JUMPS) == 900.0f);
			/* a packed word, an address, a count: as they are */
			CHECK(rd(PACKED) == 0x40FF0000u - (k << 16) * 2 + 0x1234u);
			CHECK(rd(LINK) == 0x8C580000u + k * 0x200u);
			CHECK(rd(COUNT) == 3000 - k);
			/* a joint's angles: each between its two, the short way */
			CHECK((joint >> 16) == 0x1000u + (k - 1) * 0x100u + 0x100u * (p + 1) / turns);
			CHECK((joint & 0xFFFFu) == ((0xFF00u + (k - 1) * 0x80u + 1 + 0x80u * (p + 1) / turns) & 0xFFFFu));
			CHECK(rd(JOINTS + 32 + 4) == ((0x8000u - (k - 1) * 0x40u - 0x40u * (p + 1) / turns) & 0xFFFFu));
			/* a variable the drawing stores to, and a word the last draw
			 * advanced for itself (it is in the journal): never moved */
			CHECK(rdf(DRAWN) == 3.0f + 0.25f * (float)k);
			CHECK(rdf(OWN) == 300.0f + 1.5f * (float)k);
		}
		/* the draw: it advances a word of its own, through a trap */
		draw_begins(turns);
		cpu.r[7] = OWN;
		cpu.r[6] = rd(OWN) + 1;
		CHECK(trap_at(0x8C0D9444u));        /* (the game's mov.l r6,@r7) */
		CHECK(rd(OWN) == cpu.r[6]);
		put_back();
		/* between two steps it is back as it was; before a step it stays */
		if (between)
			CHECK(rdf(OWN) == 300.0f + 1.5f * (float)k);
		else
			CHECK(rd(OWN) == cpu.r[6]);
		/* after the turn the state is the game's own again */
		CHECK(rdf(EVEN) == 1000.0f + 2.0f * (float)k);
		CHECK(rd(JOINTS + 32) == (((0x1000u + k * 0x100u) << 16) | ((0xFF00u + k * 0x80u + 1) & 0xFFFFu)));
		CHECK(rd(JOINTS + 32 + 4) == ((0x8000u - k * 0x40u) & 0xFFFFu));
	}
}

static void rate_check(unsigned fps)
{
	const unsigned turns = fps / 30;
	unsigned k;

	begin(fps);
	/* Nothing is known of the steps before: the first pictures are the
	 * steps' own, until two steps have been seen */
	for (k = 0; k < 7; k++)
		step(fps, k, k >= 2);

	/* a turn that is running is left alone, and so is a game not drawing */
	state(8);
	wr(STEPS, 9);
	wr(PHASE, 0);
	wr(TURN, 1);
	pdc_patch_manager_vblank();
	CHECK(rd(TURN) == 1 && rd(UNDO) == 0);
	wr(DRAWS, 0);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	CHECK(rd(TURN) == 3 && rd(UNDO) == 0 && rd(UNDO2) == 0);
	(void)turns;
}

/* A state saved while words are moved for a picture has them as the game
 * has them, and what the title kept is dropped when a state is saved or
 * loaded: the pictures are the steps' own until two steps have been seen
 * again. */
static void state_check(unsigned fps)
{
	const unsigned turns = fps / 30;
	unsigned k, moved;

	if (turns < 2)
		return;
	begin(fps);
	for (k = 0; k < 5; k++)
		step(fps, k, k >= 2);
	/* the turn after a step is prepared: words are moved */
	state(5);
	wr(STEPS, 6);
	wr(PHASE, 0);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	moved = rd(UNDO);
	CHECK(moved > 0 && rdf(EVEN) != 1010.0f);
	/* a draw that runs has noted a moved word, as it was moved */
	draw_begins(turns);
	cpu.r[7] = EVEN;
	cpu.r[6] = 0x12345678u;
	CHECK(trap_at(0x8C0D9444u));
	CHECK(rd(EVEN) == 0x12345678u && rd(JCOUNT) == 1 && rd(JOURNAL) == EVEN);
	pdc_patch_manager_settle();
	/* the lists' words are the game's, the lists are empty, and the
	 * journal will put the game's word back, not the moved one */
	CHECK(rdf(EVEN) == 1010.0f);
	CHECK(rd(UNDO) == 0 && rd(UNDO2) == 0);
	CHECK(rd(JOINTS + 32) == (((0x1000u + 5 * 0x100u) << 16) | ((0xFF00u + 5 * 0x80u + 1) & 0xFFFFu)));
	CHECK(rdf(JOURNAL + 4) == 1010.0f);
	put_back();
	CHECK(rdf(EVEN) == 1010.0f);
	/* and nothing is moved for the next two steps, whether the machine
	 * goes on from here or the state is loaded */
	for (k = 6; k < 12; k++)
		step(fps, k, k >= 8);
	CHECK(pdc_patch_manager_loaded() == 0);
	for (k = 12; k < 18; k++)
		step(fps, k, k >= 14);
	/* a frontend that saves and loads a state every frame: never moved */
	pdc_patch_manager_settle();
	for (k = 18; k < 24; k++)
	{
		unsigned p;

		state(k);
		wr(STEPS, k + 1);
		for (p = 0; p < turns; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			CHECK(rd(UNDO) == 0 && rdf(EVEN) == 1000.0f + 2.0f * (float)k);
			pdc_patch_manager_settle();
			pdc_patch_manager_vblank();
			CHECK(rd(UNDO) == 0 && rdf(EVEN) == 1000.0f + 2.0f * (float)k);
			CHECK(pdc_patch_manager_loaded() == 0);
		}
	}
}

/* The option off, and a state that was saved with it on: the turn's code
 * stays for one more turn, which is the draw the state's step has not
 * had, and then the game's own words are there. */
static void leave_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *off;
	size_t count = 0, i;

	begin(120);
	step(120, 0, 0);
	step(120, 1, 0);
	wr(PHASE, 1);
	wr(TURN, 2);
	CHECK(pdc_patch_manager_start(0, 0) == 0);
	/* (the state is loaded: its memory is as the option on left it) */
	CHECK(pdc_patch_manager_loaded() != 0);
	off = title->fps_unlock(0, &count);
	CHECK(rd(LEAVE) == 1);
	CHECK(rd(ENTRY) == CAVE && _vmem_ReadMem16(0x8C01433Cu) == 0x402Bu);
	CHECK(find(off, count, ENTRY)->value == CAVE);
	CHECK(_vmem_ReadMem16(LEFT) == PDC_PATCH_TRAP);
	/* a vertical blank changes nothing of that */
	pdc_patch_manager_vblank();
	CHECK(rd(ENTRY) == CAVE && rd(TURN) == 2);
	/* the turn's code, leaving: r8 and pr are on the stack */
	cpu.r[15] = 0x8C00F000u;
	wr(0x8C00F000u, 0x11112222u);
	wr(0x8C00F004u, 0x8C0140A4u);
	wr(LEAVE, 0);
	wr(TURN, 0);
	CHECK(trap_at(LEFT));
	CHECK(cpu.r[8] == 0x11112222u && cpu.pr == 0x8C0140A4u && cpu.pc == 0x8C0140A4u);
	CHECK(cpu.r[15] == 0x8C00F008u && cpu.r[0] == 0);
	/* the game's own words, at once and from then on */
	CHECK(rd(ENTRY) == 0x8C0B2828u && _vmem_ReadMem16(0x8C01433Cu) == 0x400Bu);
	CHECK(_vmem_ReadMem16(0x8C223416u) == 0x4211u && rd(CAVE) == 0);
	for (i = 0; i < count; i++)
		CHECK((off[i].bits == 32 ? rd(off[i].address) : _vmem_ReadMem16(off[i].address)) == off[i].value);
	CHECK(find(off, count, ENTRY)->value == 0x8C0B2828u);
	/* a state saved with the option off: nothing to leave */
	CHECK(pdc_patch_manager_loaded() == 0);
	CHECK(find(off, count, ENTRY)->value == 0x8C0B2828u && rd(LEAVE) == 0);
}

/* A state of the first version of the turn's code (its control block at
 * 0x8C004180, its list at 0x8C0041A0), saved between two turns */
static void v1_check(void)
{
	begin(120);
	memset(at(CAVE), 0, 0x4000);
	wr(CAVE, 0xD8252F86u);
	wr(0x8C004180u, 3);       /* the turn is prepared */
	wr(0x8C004184u, 2);       /* turns since the step */
	wr(0x8C004188u, 77);      /* steps */
	wr(0x8C00418Cu, 1);       /* one word moved */
	wr(0x8C004194u, 4);
	wr(0x8C0041A0u, EVEN);
	wrf(0x8C0041A4u, 1234.0f);
	wrf(EVEN, 1233.5f);
	CHECK(pdc_patch_manager_loaded() == 0);
	CHECK(rdf(EVEN) == 1234.0f);
	CHECK(rd(TURN) == 2 && rd(PHASE) == 2 && rd(STEPS) == 77 && rd(UNDO) == 0 && rd(LEAVE) == 0);
	CHECK(rd(0x8C004180u) == 0 && rd(0x8C0041A0u) == 0);
	pdc_patch_manager_vblank();
	CHECK(rd(CAVE) != 0xD8252F86u && rd(TURN) == 3);
}

/* The traps: each store of the game's drawing that the tables replace is
 * made as the game's own instruction makes it, and noted while a draw
 * runs. */
static void trap_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *on, *off;
	size_t on_count = 0, off_count = 0, i, sites = 0;
	u32 last = 0;
	float f;

	begin(120);
	on  = title->fps_unlock(120, &on_count);
	off = title->fps_unlock(0, &off_count);
	/* every trap the tables write is one the title takes, at a store or
	 * at a branch with a store in its delay slot, and goes on where the
	 * game's own instruction would */
	for (i = 0; i < on_count; i++)
	{
		const u32 pc = on[i].address;
		const u16 own = (u16)off[i].value;
		unsigned k;

		if (on[i].bits != 16 || on[i].value != PDC_PATCH_TRAP || pc == LEFT)
			continue;
		sites++;
		CHECK(off[i].address == pc && own != PDC_PATCH_TRAP);
		CHECK(last < pc);
		last = pc;
		memset(&cpu, 0, sizeof(cpu));
		for (k = 0; k < 15; k++)
			cpu.r[k] = 0x8C400000u + k * 0x1000u;
		cpu.r[15] = 0x8C00F000u;
		cpu.pr    = 0x8C0B1234u;
		wr(DRAW, 0);
		CHECK(trap_at(pc));
		if (cpu.pc != pc + 2)
		{
			/* a branch: to its target (or, not taken, past its slot) */
			const int jsr = (own & 0xF0FFu) == 0x400Bu, jmp = (own & 0xF0FFu) == 0x402Bu;
			const int bra = (own & 0xF000u) == 0xA000u, cond = (own & 0xFD00u) == 0x8D00u;

			CHECK(jsr || jmp || bra || cond || own == 0x000Bu);
			if (jsr)
				CHECK(cpu.pr == pc + 4 && cpu.pc == 0x8C400000u + ((own >> 8) & 15) * 0x1000u);
			if (own == 0x000Bu)
				CHECK(cpu.pc == 0x8C0B1234u);
			if (cond)
				CHECK(cpu.pc == pc + 4 || (cpu.pc > pc - 0x200 && cpu.pc < pc + 0x200));
		}
	}
	CHECK(sites >= 90);

	/* mov.l r6,@r7 (0x8C0D9444), with no draw running: the store alone */
	memset(&cpu, 0, sizeof(cpu));
	wr(DRAW, 0);
	wr(JCOUNT, 0);
	wr(OWN, 5);
	cpu.r[7] = OWN;
	cpu.r[6] = 6;
	CHECK(trap_at(0x8C0D9444u) && cpu.pc == 0x8C0D9446u);
	CHECK(rd(OWN) == 6 && rd(JCOUNT) == 0);
	/* in a draw: the word as it was is noted, each time */
	wr(DRAW, 1);
	cpu.r[6] = 7;
	CHECK(trap_at(0x8C0D9444u));
	cpu.r[6] = 8;
	CHECK(trap_at(0x8C0D9444u));
	CHECK(rd(OWN) == 8 && rd(JCOUNT) == 2);
	CHECK(rd(JOURNAL) == OWN && rd(JOURNAL + 4) == 6 && rd(JOURNAL + 12) == 7);
	put_back();
	CHECK(rd(OWN) == 6);
	/* mov.l r5,@(4,r7) (0x8C0D9446), and the address named another way */
	cpu.r[7] = 0x0C000000u | (OWN & 0x00FFFFFFu);
	cpu.r[5] = 0xAABBCCDDu;
	CHECK(trap_at(0x8C0D9446u) && rd(OWN + 4) == 0xAABBCCDDu);
	/* bf/s with mov.l r5,@(8,r7) in its slot (0x8C0D9464): both ways */
	cpu.r[7] = OWN;
	cpu.r[5] = 0x01020304u;
	cpu.sr.T = 0;
	CHECK(trap_at(0x8C0D9464u) && rd(OWN + 8) == 0x01020304u);
	CHECK(cpu.pc == 0x8C0D9464u + 4 - 27 * 2);
	cpu.sr.T = 1;
	CHECK(trap_at(0x8C0D9464u) && cpu.pc == 0x8C0D9468u);
	/* jsr @r0 with mov.l r3,@r5 in its slot (0x8C0C3586): the sky's angle */
	cpu.r[0] = 0x8C0C4000u;
	cpu.r[5] = 0x8C2FAC44u;
	cpu.r[3] = 0x1234u;
	CHECK(trap_at(0x8C0C3586u) && rd(0x8C2FAC44u) == 0x1234u);
	CHECK(cpu.pc == 0x8C0C4000u && cpu.pr == 0x8C0C358Au);
	/* fmov fr2,@r9 in the slot of a bf/s (0x8C0C3ED2); and the same
	 * instruction while moves are of pairs */
	f = 2.5f;
	memcpy(&cpu.xffr[16 + 2], &f, 4);
	f = 7.5f;
	memcpy(&cpu.xffr[16 + 3], &f, 4);
	cpu.r[9] = OWN + 16;
	cpu.fpscr.SZ = 0;
	wr(OWN + 20, 0x55555555u);
	CHECK(trap_at(0x8C0C3ED2u) && rdf(OWN + 16) == 2.5f && rd(OWN + 20) == 0x55555555u);
	cpu.fpscr.SZ = 1;
	CHECK(trap_at(0x8C0C3ED2u) && rdf(OWN + 16) == 2.5f && rdf(OWN + 20) == 7.5f);
	cpu.fpscr.SZ = 0;
	/* mov.l r2,@(r0,r4) in the slot of a bra (0x8C0D94C4) */
	cpu.r[0] = 0x80;
	cpu.r[4] = OWN;
	cpu.r[2] = 0x600Du;
	CHECK(trap_at(0x8C0D94C4u) && rd(OWN + 0x80) == 0x600Du && cpu.pc == 0x8C0D94C4u + 4 + 0x16 * 2);
	/* rts with mov.l r4,@r5 in its slot (0x8C0D9EC2) */
	cpu.pr   = 0x8C0D9500u;
	cpu.r[5] = OWN + 24;
	cpu.r[4] = 0x7777u;
	CHECK(trap_at(0x8C0D9EC2u) && rd(OWN + 24) == 0x7777u && cpu.pc == 0x8C0D9500u);

	/* The journal full: the draw is one that keeps all it did */
	wr(DRAW, 1);
	wr(TAINT, 0);
	wr(JCOUNT, JROOM);
	wr(LOST, 0);
	cpu.r[7] = OWN;
	cpu.r[6] = 99;
	CHECK(trap_at(0x8C0D9444u) && rd(OWN) == 99 && rd(JCOUNT) == JROOM);
	CHECK(rd(TAINT) == 1 && rd(LOST) == 1);
	/* The allocator (mov.l r6,@r14 at 0x8C28D6E4) in a draw between two
	 * steps: called by the trails' code, whose every store is a trap, it
	 * is noted like any; called by anything else, the draw keeps all */
	wr(JCOUNT, 0);
	wr(TAINT, 0);
	wr(ALIEN, 0);
	cpu.r[14] = 0x8C33C67Cu;
	cpu.r[6]  = 0x8C400020u;
	cpu.pr    = 0x8C0D98C6u;
	CHECK(trap_at(0x8C28D6E4u) && rd(0x8C33C67Cu) == 0x8C400020u);
	CHECK(rd(TAINT) == 0 && rd(JCOUNT) == 1 && rd(JOURNAL) == 0x8C33C67Cu);
	cpu.pr = 0x8C0B79B8u;
	CHECK(trap_at(0x8C28D6E4u) && rd(TAINT) == 1 && rd(ALIEN) == 1);
	/* (and outside a draw, or in the last before a step, it is not) */
	wr(TAINT, 0);
	wr(DRAW, 2);
	CHECK(trap_at(0x8C28D6E4u) && rd(TAINT) == 0);
	wr(DRAW, 0);
	CHECK(trap_at(0x8C28D6E4u) && rd(TAINT) == 0 && rd(ALIEN) == 1);
	/* a pc that is not one of the title's */
	CHECK(!trap_at(0x8C0D9000u));
}

/* The garage's and the character select's figures: their animation's
 * frame (in the game's own data, 0x8C105D84 + 4n, outside the state the
 * hook looks at) is advanced by the drawing (fadd and bf/s with fmov
 * fr0,@r5 in its slot, 0x8C0BDF36), and a random number is drawn when an
 * animation ends (rand's mov.l r3,@r4, 0x8C013A54). Each draw advances
 * them, and the turn puts them back after a draw between two steps: one
 * frame a step, and the game's own random numbers, at every rate. */
#define FRAME 0x8C105D88u
#define SEED  0x8C104540u
static void select_check(unsigned fps)
{
	const unsigned turns = fps / 30;
	unsigned k, p;
	float f = 0.0f;

	begin(fps);
	wrf(FRAME, 10.0f);
	wr(SEED, 0x706E6DE6u);
	for (k = 0; k < 5; k++)
	{
		wr(STEPS, k + 1);
		for (p = 0; p < turns; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			draw_begins(turns);
			memset(&cpu, 0, sizeof(cpu));
			/* frame += rate (1); r6 = 1, so T after tst is 0: bf/s taken */
			f = rdf(FRAME) + 1.0f;
			memcpy(&cpu.xffr[16 + 0], &f, 4);
			cpu.r[5] = FRAME;
			cpu.sr.T = 0;
			CHECK(trap_at(0x8C0BDF36u) && rdf(FRAME) == f);
			CHECK(cpu.pc == 0x8C0BDF36u + 4 + 0x27 * 2);
			/* an animation ended: rand */
			cpu.r[4] = SEED;
			cpu.r[3] = rd(SEED) * 0x41C64E6Du + 0x3039u;
			CHECK(trap_at(0x8C013A54u) && rd(SEED) == cpu.r[3]);
			put_back();
		}
		/* once a step, whatever the rate */
		CHECK(rdf(FRAME) == 11.0f + (float)k);
	}
	{
		u32 seed = 0x706E6DE6u;

		for (k = 0; k < 5; k++)
			seed = seed * 0x41C64E6Du + 0x3039u;
		CHECK(rd(SEED) == seed);
	}
	/* the stores of the screens' drawing found by the census are traps */
	{
		static const u32 pcs[] =
		{
			0x8C013A54u, 0x8C02226Eu, 0x8C022292u, 0x8C0226F0u, 0x8C0226FAu, 0x8C022704u,
			0x8C02528Cu, 0x8C025C4Au, 0x8C025CF4u, 0x8C025E12u, 0x8C025E3Au, 0x8C025E44u,
			0x8C0260B2u, 0x8C026112u, 0x8C02611Cu, 0x8C026436u, 0x8C0264ACu, 0x8C0BDF36u,
			0x8C0BDF4Au, 0x8C0BDF5Eu, 0x8C0BDF70u, 0x8C0BDF84u, 0x8C0BDF98u, 0x8C0BDFA4u,
			0x8C0C36A4u, 0x8C0C36A6u
		};
		size_t count = 0, i;
		const pdc_patch_write_t *on = pdc_patch_title_jgr.fps_unlock(120, &count);

		for (i = 0; i < sizeof(pcs) / sizeof(pcs[0]); i++)
		{
			const pdc_patch_write_t *w = find(on, count, pcs[i]);

			CHECK(w && w->bits == 16 && w->value == PDC_PATCH_TRAP);
		}
	}
}

/* Words of the game at four steps in a row (the first challenge's street,
 * skating: steps 0x3D9 to 0x3DC of tools/patch/jgr_disc.sh's state): the
 * player's place, a figure's three joints, the level's clock, the count
 * of steps and an address. What is moved for the pictures between the
 * last two, at 120: the place and the joints, each a quarter of its step
 * at a time; the rest as it is. */
static const struct { u32 address; u32 at[4]; } fixture[] =
{
	{0x8C2C9E08u, {0x4485A07Cu, 0x4485D2A6u, 0x44860632u, 0x44863B0Du}},
	{0x8C2C9E0Cu, {0x4000DD43u, 0x4000EB59u, 0x4000F9C1u, 0x40010883u}},
	{0x8C2C9E10u, {0x44B2833Fu, 0x44B2589Au, 0x44B22D9Fu, 0x44B20268u}},
	{0x8C483B74u, {0xFDDF1051u, 0xFFD10C51u, 0x0207094Au, 0x03EF07DFu}},
	{0x8C483B78u, {0x0000FDE4u, 0x00000199u, 0x0000037Au, 0x00000381u}},
	{0x8C483B94u, {0x06D8CEEEu, 0x06BDC824u, 0x064BC3BBu, 0x040AC19Au}},
	{0x8C483B98u, {0x00000DFFu, 0x00000AC2u, 0x000008EBu, 0x00000B6Eu}},
	{0x8C483BB4u, {0x00283D7Fu, 0x0028389Bu, 0x002836E7u, 0x002839D2u}},
	{0x8C483BB8u, {0x00000031u, 0x0000002Cu, 0x0000002Au, 0x0000002Cu}},
	{0x8C2E2E18u, {0x00000B83u, 0x00000B82u, 0x00000B81u, 0x00000B80u}},
	{0x8C2C380Cu, {0x000003D9u, 0x000003DAu, 0x000003DBu, 0x000003DCu}},
	{0x8C2E99A4u, {0x8C5083ACu, 0x8C507D2Cu, 0x8C50772Cu, 0x8C5060ACu}}
};
#define FIXTURES (sizeof(fixture) / sizeof(fixture[0]))

/* A 16-bit angle a quarter @q of the way from @a to @b, the short way */
static u32 angle(u32 a, u32 b, unsigned q)
{
	int d = (int)((b - a) & 0xFFFFu);

	if (d >= 0x8000)
		d -= 0x10000;
	return (u32)((int)(a & 0xFFFFu) + d * (int)q / 4) & 0xFFFFu;
}

static void fixture_check(void)
{
	unsigned k, p;
	size_t i;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		for (i = 0; i < FIXTURES; i++)
			wr(fixture[i].address, fixture[i].at[k]);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				/* the place: three floats, each on its way */
				for (i = 0; i < 3; i++)
				{
					float a, b;

					memcpy(&a, &fixture[i].at[2], 4);
					memcpy(&b, &fixture[i].at[3], 4);
					CHECK(rdf(fixture[i].address) == a + (b - a) * (float)(p + 1) / 4.0f);
				}
				/* the joints: three angles each, the short way round */
				for (i = 3; i < 9; i += 2)
				{
					const u32 a = fixture[i].at[2], b = fixture[i].at[3];

					CHECK(rd(fixture[i].address) == (angle(a, b, p + 1) | (angle(a >> 16, b >> 16, p + 1) << 16)));
					CHECK(rd(fixture[i + 1].address) == angle(fixture[i + 1].at[2], fixture[i + 1].at[3], p + 1));
				}
				CHECK((rd(0x8C483B74u) >> 16) > 0x0207u && (rd(0x8C483B74u) >> 16) < 0x03EFu);
				/* the clock, the count of steps, the address: as they are */
				for (i = 9; i < FIXTURES; i++)
					CHECK(rd(fixture[i].address) == fixture[i].at[3]);
				CHECK(rd(UNDO) == 9);
			}
			else if (k == 0 || p == 3)
				CHECK(rd(UNDO) == 0);
			put_back();
			for (i = 0; i < FIXTURES; i++)
				CHECK(rd(fixture[i].address) == fixture[i].at[k]);
		}
	}
}

/* A figure's first three joints (Benten-cho's opening, a skater's
 * tricks: four steps in a row at 0x8C45FBF4 + 32 n): in the last step the
 * third joint's third angle stays as it was, and the first joint's
 * lower angle went through zero in the steps before. Each is still a
 * joint: its angles are moved the short way round (taken for a number,
 * the first joint was drawn turned the long way), and the third joint's
 * stays. */
static const struct { u32 address; u32 at[4]; } fixture2[] =
{
	{0x8C45FBF4u, {0xBAED1B1Au, 0xBB44219Cu, 0xBB9D2836u, 0xBBF82EFFu}},
	{0x8C45FBF8u, {0x0000E69Fu, 0x0000DFD2u, 0x0000D8ECu, 0x0000D1D4u}},
	{0x8C45FC14u, {0xE854BEA7u, 0xE6ACBED0u, 0xE4F0BF0Fu, 0xE38CBFA1u}},
	{0x8C45FC18u, {0x0000047Au, 0x000003E3u, 0x00000344u, 0x000002ADu}},
	{0x8C45FC34u, {0x002743D3u, 0x002644A1u, 0x00264571u, 0x00264625u}},
	{0x8C45FC38u, {0x00000038u, 0x00000039u, 0x0000003Au, 0x0000003Au}},
	{0x8C45FC54u, {0x13B207EBu, 0x14490749u, 0x151F0719u, 0x1592062Fu}},
	{0x8C45FC58u, {0x00001517u, 0x000014CCu, 0x000014ACu, 0x0000143Du}}
};
#define FIXTURES2 (sizeof(fixture2) / sizeof(fixture2[0]))

static void fixture2_check(void)
{
	unsigned k, p;
	size_t i;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		for (i = 0; i < FIXTURES2; i++)
			wr(fixture2[i].address, fixture2[i].at[k]);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
				for (i = 0; i < FIXTURES2; i += 2)
				{
					const u32 a = fixture2[i].at[2], b = fixture2[i].at[3];
					const u32 a2 = fixture2[i + 1].at[2], b2 = fixture2[i + 1].at[3];

					CHECK(rd(fixture2[i].address) == (angle(a, b, p + 1) | (angle(a >> 16, b >> 16, p + 1) << 16)));
					CHECK(rd(fixture2[i + 1].address) == angle(a2, b2, p + 1));
				}
			put_back();
			for (i = 0; i < FIXTURES2; i++)
				CHECK(rd(fixture2[i].address) == fixture2[i].at[k]);
		}
	}
	/* a small count in a joint's place, beside joints: not moved */
	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		for (i = 0; i < FIXTURES2; i++)
			wr(fixture2[i].address, fixture2[i].at[k]);
		wr(0x8C45FBD4u, 0x56u + k);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			CHECK(rd(0x8C45FBD4u) == 0x56u + k);
			put_back();
		}
	}
}

/* Numbers that go on as they were going, at the edges of the blocks the
 * hook compares the state in (256 words) and of its two parts: each is
 * found and moved. And a joint with a word changed seven after it is
 * not one (its angles drawn as they are after the step), where one
 * changed eight after it, the next joint's, is. */
static void edges_check(void)
{
	static const u32 edge[] =
	{
		0x8C2B9000u, 0x8C2B93FCu, 0x8C2B9400u, 0x8C2B97FCu,
		0x8C2FDFFCu, 0x8C35C000u, 0x8C35C3FCu, 0x8C5DFFFCu
	};
	const size_t edges = sizeof(edge) / sizeof(edge[0]);
	unsigned k, p;
	size_t i;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		for (i = 0; i < edges; i++)
			wrf(edge[i], (float)((i + 1) * (k + 1)));
		for (i = 0; i < FIXTURES2; i++)
			wr(fixture2[i].address, fixture2[i].at[k]);
		/* seven words after the second joint */
		wr(0x8C45FC30u, 0x00010000u * (k + 1));
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				for (i = 0; i < edges; i++)
				{
					const float a = (float)((i + 1) * 3), b = (float)((i + 1) * 4);

					CHECK(rdf(edge[i]) == a + (b - a) * (float)(p + 1) / 4.0f);
				}
				CHECK(rd(fixture2[2].address) == fixture2[2].at[3]);
				CHECK(rd(fixture2[3].address) == fixture2[3].at[3]);
			}
			put_back();
			for (i = 0; i < edges; i++)
				CHECK(rdf(edge[i]) == (float)((i + 1) * (k + 1)));
		}
	}
}

/* An object's rotation (three rows of a matrix, four words a row: a tank
 * turning about one axis, 120, 150, 180 and 170 degrees at four steps) and
 * a word that goes back and forth between two values a step (the tank's
 * scene, 0x8C3EBECC). Between the last two steps the rotation's four
 * changed numbers are moved together, the same part of the way (taken
 * one by one, the cosines were left as after the step and the sines moved:
 * a matrix that is no rotation, and the tank's shading flickered); the
 * word going back and forth is as after the step. */
#define ROT  0x8C3EBFCCu
#define BACK 0x8C3EBECCu
static void fixture3_check(void)
{
	/* (cosine and sine of 120, 150, 180 and 170 degrees) */
	static const float cs[4] = { -0.5f, -0.8660254f, -1.0f, -0.98480775f };
	static const float sn[4] = { 0.8660254f, 0.5f, 0.0f, 0.17364818f };
	static const float back[2] = { -11.199327f, -7.6291099f };
	unsigned k, p;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		wrf(ROT, cs[k]);
		wrf(ROT + 4, sn[k]);
		wrf(ROT + 16, -sn[k]);
		wrf(ROT + 20, cs[k]);
		wrf(ROT + 40, 1.0f);
		wrf(BACK, back[k & 1]);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				const float t  = (float)(p + 1) / 4.0f;
				const float wc = cs[2] + (cs[3] - cs[2]) * t;
				const float ws = sn[2] + (sn[3] - sn[2]) * t;

				CHECK(rdf(ROT) == wc && rdf(ROT + 20) == wc);
				CHECK(rdf(ROT + 4) == ws && rdf(ROT + 16) == -ws);
				CHECK(rdf(ROT + 40) == 1.0f);
				CHECK(rdf(BACK) == back[1]);
			}
			put_back();
			CHECK(rdf(BACK) == back[k & 1]);
		}
	}
}

/* A place (three numbers side by side: the skater's, followed by the
 * camera, turning round while she speeds up) whose x went on evenly, whose
 * z was nearly still and then sped up to three times as fast, and a place
 * that jumps (all three at once: a cut). Between the last two steps the
 * first place's three numbers are moved, each the same part of the way
 * (taken alone, z was drawn as after the step: the camera jumped on one
 * picture and stood on the others); the place that jumps is as after the
 * step. */
#define PLACE 0x8C3E0100u
#define CUT   0x8C3E0200u
static void fixture4_check(void)
{
	static const float x[4] = { 100.0f, 102.0f, 104.0f, 106.0f };
	static const float y[4] = { 5.0f, 5.0f, 5.0f, 5.0f };
	static const float z[4] = { 50.0f, 50.0f, 50.13f, 51.71f };
	static const float cut[4] = { 10.0f, 10.5f, 11.0f, 900.0f };
	unsigned k, p, j;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		wrf(PLACE, x[k]);
		wrf(PLACE + 4, y[k]);
		wrf(PLACE + 8, z[k]);
		for (j = 0; j < 3; j++)
			wrf(CUT + j * 4, cut[k] + (float)j);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				const float t = (float)(p + 1) / 4.0f;

				CHECK(rdf(PLACE) == x[2] + (x[3] - x[2]) * t);
				CHECK(rdf(PLACE + 8) == z[2] + (z[3] - z[2]) * t);
				for (j = 0; j < 3; j++)
					CHECK(rdf(CUT + j * 4) == cut[3] + (float)j);
			}
			put_back();
			CHECK(rdf(PLACE + 8) == z[k]);
		}
	}
}

/* A block of the heap given out again (Jet Grind Radio's scene, frozen
 * at 120 with the music playing on): where an object's numbers had been
 * going on, a node of a list, whose links to the next node and to its
 * first child are zero after the step. The links are drawn as zero, as
 * after the step: moved a quarter of the way, the null link was 7.125
 * (0x40E40000), the draw followed it as an address and the game never
 * came back. A number beside them still moves. */
#define NEXT   0x8C446584u
#define CHILD  0x8C446588u
#define BESIDE 0x8C4465A0u
static void reuse_check(void)
{
	static const float was[3] = { 19.0f, 14.25f, 9.5f };
	unsigned k, p;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		if (k < 3)
		{
			wrf(NEXT, was[k]);
			wrf(CHILD, was[k] * 2.0f);
		}
		else
		{
			wr(NEXT, 0);
			wr(CHILD, 0);
		}
		wrf(BESIDE, 40.0f + 4.0f * (float)k);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				CHECK(rd(NEXT) == 0);
				CHECK(rd(CHILD) == 0);
				CHECK(rdf(BESIDE) == 48.0f + (float)(p + 1));
			}
			if (k == 2 && p < 3)
				CHECK(rdf(NEXT) == 14.25f - 4.75f * (float)(p + 1) / 4.0f);
			put_back();
			if (k == 3)
				CHECK(rd(NEXT) == 0 && rd(CHILD) == 0);
		}
	}
}

/* A word whose lower half is zero in every state (an opposing skater's,
 * on a street: a 16-bit value in the upper half, the lower half another
 * that stays zero), going on as a number would. Between the last two
 * steps it is moved and its lower half stays zero (moved as a float, the
 * lower half was 0xC000 and the skater was drawn lying on the ground or
 * not at all), and it lies between its two steps' words. */
#define HALVES 0x8C45A634u
static void fixture5_check(void)
{
	static const u32 at[4] = { 0x46430000u, 0x46830000u, 0x46C30000u, 0x47370000u };
	unsigned k, p;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 4; k++)
	{
		wr(HALVES, at[k]);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k == 3 && p < 3)
			{
				CHECK((rd(HALVES) & 0xFFFFu) == 0);
				CHECK(rd(HALVES) > at[2] && rd(HALVES) < at[3]);
			}
			put_back();
			CHECK(rd(HALVES) == at[k]);
		}
	}
}

/* The game's replay (the maintainer's state 42: a grind up a crane's
 * boom shown again, letterboxed). Its camera and what it draws are
 * blocks recorded when the trick was made, one set an index, and the
 * index steps by one a step: the blocks never change, so nothing was
 * moved and the replay was 30 pictures a second at every rate. Taken
 * from the disc at four indexes in a row (53 to 50): the camera's node,
 * its eye and target, the skater's entry (its matrix) and her pose (three
 * joints of it). Between two steps each is between its two indexes',
 * the rotation a rotation and the joints the short way; after the turn
 * the blocks are as recorded; and an index that jumps, or the replay's
 * end, moves nothing. */
#define REPLAY_ON    0x8C2E9994u
#define REPLAY_AT    0x8C2E99A0u
#define REPLAY_CAMS  0x8C2E99A8u
#define REPLAY_LISTS 0x8C2E9B10u
#define POOL_AT      0x8C2E9D08u
static const struct
{
	u32 index, node, cam, eye, entry, pose;
	u32 cam_words[6];      /* +0x44.. the eye, +0x5C.. the target */
	u32 eye_words[6];
	u32 mat[16];
	u32 joints[6];         /* the pose's +0x194, +0x198, +0x1B4 ... */
} replay[4] =
{
	{ 53, 0x8C4BB8A4u, 0x8C4BBE24u, 0x8C4DFBA4u, 0x8C4BBAA4u, 0x8C3F0E60u,
	  { 0x44A94763u, 0x430EBE7Fu, 0xC386F62Cu, 0x44A928D8u, 0x43187C6Au, 0xC387FC08u },
	  { 0x44A73039u, 0x431F507Au, 0xC398AA4Du, 0x3ED82938u, 0xBE3DAB63u, 0x3F632B83u },
	  { 0x3F672712u, 0xBAEA84E8u, 0xBEDC09E9u, 0, 0xBDC3766Au, 0x3F796443u, 0xBE517D02u, 0,
	    0x3ED68BCDu, 0x3E67281Bu, 0x3F612457u, 0, 0x44A94763u, 0x430EBE7Fu, 0xC386F62Cu, 0x3F800000u },
	  { 0xDE2EC39Au, 0x000001D0u, 0x00244B16u, 0x00000040u, 0x1A76052Cu, 0x00001331u } },
	{ 52, 0x8C4BBEA4u, 0x8C4BBF24u, 0x8C4DFCA4u, 0x8C4BB9A4u, 0x8C3F5C60u,
	  { 0x44A96C49u, 0x430F5F63u, 0xC385BCE8u, 0x44A94DB7u, 0x43191D48u, 0xC386C2C4u },
	  { 0x44A75531u, 0x431FF3BBu, 0xC3976B8Au, 0x3ED82949u, 0xBE3DAB27u, 0x3F632B83u },
	  { 0x3F662745u, 0xBB77E2FBu, 0xBEE02EC9u, 0, 0xBDC3A874u, 0x3F7963ACu, 0xBE517C84u, 0,
	    0x3EDACA39u, 0x3E672BCBu, 0x3F601E20u, 0, 0x44A96C49u, 0x430F5F63u, 0xC385BCE8u, 0x3F800000u },
	  { 0xDD5FC311u, 0x000001F7u, 0x00244BC7u, 0x00000040u, 0x1B0B05D6u, 0x00001371u } },
	{ 51, 0x8C4DFC24u, 0x8C4DFEA4u, 0x8C4DFD24u, 0x8C4DF124u, 0x8C3F5540u,
	  { 0x44A99146u, 0x430FFF8Cu, 0xC384858Au, 0x44A972ACu, 0x4319BD6Bu, 0xC3858B65u },
	  { 0x44A778DDu, 0x43209622u, 0xC3962C0Bu, 0x3ED8E4EBu, 0xBE3DA679u, 0x3F62FF07u },
	  { 0x3F6626BAu, 0xBB725B9Au, 0xBEE0311Bu, 0, 0xBDC3DA7Eu, 0x3F796315u, 0xBE517C05u, 0,
	    0x3EDAC9B5u, 0x3E67364Eu, 0x3F601D93u, 0, 0x44A99146u, 0x430FFF8Cu, 0xC384858Au, 0x3F800000u },
	  { 0xDCA0C273u, 0x00000239u, 0x00234C6Eu, 0x00000041u, 0x1B8E06A6u, 0x000013CAu } },
	{ 50, 0x8C4E02A4u, 0x8C4E00A4u, 0x8C4DFFA4u, 0x8C4E0224u, 0x8C3F6CE0u,
	  { 0x44A9B618u, 0x43109EFEu, 0xC3834F8Eu, 0x44A9977Eu, 0x431A5CDDu, 0xC3845569u },
	  { 0x44A79C2Du, 0x432137DDu, 0xC394ED85u, 0x3ED9D98Cu, 0xBE3DA38Eu, 0x3F62C496u },
	  { 0x3F6626BAu, 0xBB725B9Au, 0xBEE0311Bu, 0, 0xBDC3DA7Eu, 0x3F796315u, 0xBE517C05u, 0,
	    0x3EDAC9B5u, 0x3E67364Eu, 0x3F601D93u, 0, 0x44A9B618u, 0x43109EFEu, 0xC3834F8Eu, 0x3F800000u },
	  { 0xDC2CC1A9u, 0x000002A5u, 0x00234D06u, 0x00000042u, 0x1BE7075Cu, 0x00001420u } }
};

/* The replay's blocks of index @j are as recorded */
static int replay_as_recorded(unsigned j)
{
	unsigned w;

	for (w = 0; w < 6; w++)
		if (rd(replay[j].cam + 0x44 + (w < 3 ? w : w + 3) * 4) != replay[j].cam_words[w]
				|| rd(replay[j].eye + w * 4) != replay[j].eye_words[w]
				|| rd(replay[j].pose + 0x194 + (w / 2) * 32 + (w & 1) * 4) != replay[j].joints[w])
			return 0;
	for (w = 0; w < 16; w++)
		if (rd(replay[j].entry + 12 + w * 4) != replay[j].mat[w])
			return 0;
	return 1;
}

/* @v is @t of the way from @a to @b, as floats, within @eps */
static int replay_between(u32 v, u32 a, u32 b, float t, float eps)
{
	float fv, fa, fb;

	memcpy(&fv, &v, 4);
	memcpy(&fa, &a, 4);
	memcpy(&fb, &b, 4);
	return fv > fa + (fb - fa) * t - eps && fv < fa + (fb - fa) * t + eps;
}

static void fixture6_check(void)
{
	unsigned j, w, k, p;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(POOL_AT, 0x8C4A6B20u);
	wr(0x8C1CCF2Cu + 21 * 4, 2);         /* (the pose's kind: 48 bytes a joint) */
	wr(REPLAY_ON, 1);
	for (j = 0; j < 4; j++)
	{
		wr(REPLAY_CAMS + replay[j].index * 4, replay[j].node);
		wr(REPLAY_LISTS + replay[j].index * 4, replay[j].entry);
		wr(replay[j].node, 0x8C01E238u);
		wr(replay[j].node + 76, replay[j].cam);
		wr(replay[j].node + 80, replay[j].eye);
		wr(replay[j].entry, 0x8C01A360u);
		wr(replay[j].entry + 4, 0x8C01A354u);
		wr(replay[j].entry + 76, replay[j].pose);
		wr(replay[j].pose, 0x00011415u);
		for (w = 0; w < 6; w++)
		{
			wr(replay[j].cam + 0x44 + (w < 3 ? w : w + 3) * 4, replay[j].cam_words[w]);
			wr(replay[j].eye + w * 4, replay[j].eye_words[w]);
			wr(replay[j].pose + 0x194 + (w / 2) * 32 + (w & 1) * 4, replay[j].joints[w]);
		}
		for (w = 0; w < 16; w++)
			wr(replay[j].entry + 12 + w * 4, replay[j].mat[w]);
	}
	/* (an index the replay jumps to: index 53's blocks again) */
	wr(REPLAY_CAMS + 40 * 4, replay[0].node);
	wr(REPLAY_LISTS + 40 * 4, replay[0].entry);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 6; k++)
	{
		wr(REPLAY_AT, k < 4 ? replay[k].index : 40);
		if (k == 5)
			wr(REPLAY_ON, 0);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if (k >= 2 && k < 4 && p < 3)
			{
				const float t = (float)(p + 1) / 4.0f;
				float m[9], d;
				unsigned r;

				/* the camera's eye and target, the skater's place: between
				 * the two indexes' */
				for (w = 0; w < 6; w++)
				{
					const u32 a = 0x44 + (w < 3 ? w : w + 3) * 4;

					CHECK(replay_between(rd(replay[k].cam + a), replay[k - 1].cam_words[w],
							replay[k].cam_words[w], t, 0.01f));
					CHECK(replay_between(rd(replay[k].eye + w * 4), replay[k - 1].eye_words[w],
							replay[k].eye_words[w], t, 0.001f));
				}
				for (w = 12; w < 15; w++)
					CHECK(replay_between(rd(replay[k].entry + 12 + w * 4), replay[k - 1].mat[w],
							replay[k].mat[w], t, 0.01f));
				/* her rotation: still one */
				for (w = 0; w < 9; w++)
				{
					const u32 v = rd(replay[k].entry + 12 + ((w / 3) * 4 + w % 3) * 4);

					memcpy(&m[w], &v, 4);
				}
				for (r = 0; r < 3; r++)
				{
					d = m[r * 3] * m[r * 3] + m[r * 3 + 1] * m[r * 3 + 1] + m[r * 3 + 2] * m[r * 3 + 2];
					CHECK(d > 0.99f && d < 1.01f);
				}
				/* her joints: each angle between its two, the short way */
				for (w = 0; w < 6; w++)
				{
					const u32 a = replay[k - 1].joints[w], b = replay[k].joints[w];
					const u32 v = rd(replay[k].pose + 0x194 + (w / 2) * 32 + (w & 1) * 4);
					unsigned h;

					for (h = 0; h < 2; h++)
					{
						const int from = (int)((a >> (h * 16)) & 0xFFFFu);
						int dv = (int)(((b >> (h * 16)) - (a >> (h * 16))) & 0xFFFFu);
						int got = (int)(((v >> (h * 16)) - (u32)from) & 0xFFFFu);

						if ((w & 1) && h)
							break;
						if (dv >= 0x8000)
							dv -= 0x10000;
						if (got >= 0x8000)
							got -= 0x10000;
						CHECK(dv >= 0 ? got >= 0 && got <= dv : got <= 0 && got >= dv);
						CHECK(got >= dv * (int)(p + 1) / 4 - 1 && got <= dv * (int)(p + 1) / 4 + 1);
					}
				}
			}
			/* an index that jumps, and the replay's end: as recorded */
			if (k >= 4)
				CHECK(replay_as_recorded(0));
			put_back();
			for (j = 0; j < 4; j++)
				CHECK(replay_as_recorded(j));
		}
	}
}

/* Graphics Enhancements. Its tables: at 0 the game's own words (the
 * boot file's, here as the disc has them), at 1 to 3 the circles' tests
 * sent to the title's own, the levels' drawings of their blocks sent to
 * the title's, 1300 and 2400 for 650 and 1200 (1, 2), and the detailed
 * models' distances past everything (2, 3); written only once the game's
 * program is there, at every setting of FPS Unlock, and the game's words
 * again at once when a state is loaded with the option off. And the
 * title's code itself, run here by the SH4's instructions it has: an
 * object is in the circle twice as far ahead with twice the radius, which
 * holds the game's own; the third circle's test, called from the logic,
 * is the game's; and a level's drawing draws the block the camera is in,
 * its list and the lists' lists, each block once, while the graphics
 * library's buffer has room. */
#define GFX_TEST   0x8C172000u
#define GFX_AREA   0x8C1720E4u
#define GFX_OLD    0x8C004180u
#define GFX_A      0x8C0C3498u
#define GFX_B      0x8C0C34C0u
#define GFX_C      0x8C0C3470u
#define GFX_CUR    0x8C0C2224u   /* the block the camera is in */
#define GFX_TAB    0x8C2E2DF8u
#define GFX_PUT    0x8C32EE98u
#define GFX_END    0x8C32DBCCu
#define GFX_DRAW   0x8C0482F8u   /* Benten-cho's drawing of a block */
static const u32 gfx_check_own[4] = { 0xD207D006u, 0xF128F208u, 0xD006F241u, 0xF222F151u };
static const struct { u32 address, own; } gfx_lods[] =
{
	{0x8C0310E0u, 0x48AFC800u}, {0x8C031230u, 0x48AFC800u}, {0x8C03137Cu, 0x47AFC800u},
	{0x8C039624u, 0x47AFC800u}, {0x8C039474u, 0x481C4000u}, {0x8C17FAC8u, 0x48742400u},
	{0x8C17FADCu, 0x481C4000u}, {0x8C17FAF8u, 0x48F42400u}, {0x8C17FB7Cu, 0x48742400u}
};
static const struct { u32 at, end, draw; u16 first; } gfx_loops[] =
{
	{0x8C030EAAu, 0x8C030EDAu, 0x8C030F14u, 0xD019u},
	{0x8C03923Cu, 0x8C03926Cu, 0x8C03928Cu, 0xD010u},
	{0x8C0482B6u, 0x8C0482E4u, 0x8C0482F8u, 0x400Bu},
	{0x8C0F4516u, 0x8C0F4544u, 0x8C0F4558u, 0x400Bu},
	{0x8C0F5452u, 0x8C0F5480u, 0x8C0F5494u, 0x400Bu}
};
#define GFX_LOOPS (sizeof(gfx_loops) / sizeof(gfx_loops[0]))

/* What the SH4 run below did: the blocks drawn, in order; block gfx_free
 * puts nothing in the buffer (not loaded, or not in view);
 * the times the block being drawn was not where the title notes it */
static int gfx_drawn[128];
static int gfx_draws;
static u32 gfx_free = 0xFFFFFFFFu;
/* the blocks whose part of the level is not loaded (Benten-cho's own
 * test, 0x8C096374 of its part, 0x8C0319F8, which here is the block) */
static u64 gfx_unloaded;
/* r2 at the call of the title's code (where a circle's test is called
 * with it at the object's x, y and z) */
static u32 gfx_r2;
/* and r0 */
static u32 gfx_r0;
#define GFX_PART   0x8C0319F8u
#define GFX_LOADED 0x8C096374u
static int gfx_unnamed;
#define GFX_VARS   0x8C172800u

typedef struct { u32 r[16], pr, t; float fr[16]; } gfx_cpu_t;

/* Where the title has a block's objects as having been (Graphics
 * Enhancements learns it from the circles' tests while drawing it) */
#define GFX_PLACES 0x8C172900u
#define GFX_LOWEST 0x8C172D00u
static void gfx_place(u32 block, float x0, float x1, float z0, float z1)
{
	wrf(GFX_PLACES + block * 16, x0);
	wrf(GFX_PLACES + block * 16 + 4, x1);
	wrf(GFX_PLACES + block * 16 + 8, z0);
	wrf(GFX_PLACES + block * 16 + 12, z1);
}

/* One instruction that is not a branch; 0 if the test does not know it */
static int gfx_op(gfx_cpu_t *c, u32 pc, u16 op)
{
	u32 *r = c->r;
	float *fr = c->fr;
	const unsigned hi = op >> 12, rn = (op >> 8) & 15, rm = (op >> 4) & 15, lo = op & 15;

	if (hi == 0xD)
		r[rn] = rd(((pc + 4) & ~3u) + (op & 0xFFu) * 4);
	else if (hi == 0xE)
		r[rn] = (u32)(int)(signed char)(op & 0xFF);
	else if (hi == 0x7)
		r[rn] += (u32)(int)(signed char)(op & 0xFF);
	else if (hi == 0x5)
		r[rn] = rd(r[rm] + lo * 4);
	else if (hi == 0x6 && lo == 3)
		r[rn] = r[rm];
	else if (hi == 0x6 && lo == 2)
		r[rn] = rd(r[rm]);
	else if (hi == 0x6 && lo == 6)
	{
		const u32 v = rd(r[rm]);
		r[rm] += 4;
		r[rn] = v;
	}
	else if (hi == 0x2 && lo == 6)
	{
		r[rn] -= 4;
		wr(r[rn], r[rm]);
	}
	else if (hi == 0x1)
		wr(r[rn] + lo * 4, r[rm]);
	else if (hi == 0x2 && lo == 2)
		wr(r[rn], r[rm]);
	else if (hi == 0x6 && lo == 7)
		r[rn] = ~r[rm];
	else if (hi == 0x2 && lo == 9)
		r[rn] &= r[rm];
	else if (hi == 0x2 && lo == 8)
		c->t = (r[rn] & r[rm]) == 0;
	else if (hi == 0x2 && lo == 0xB)
		r[rn] |= r[rm];
	else if (hi == 0x3 && lo == 0)
		c->t = r[rn] == r[rm];
	else if (hi == 0x3 && lo == 3)
		c->t = (int)r[rn] >= (int)r[rm];
	else if (hi == 0x3 && lo == 6)
		c->t = r[rn] > r[rm];
	else if (hi == 0x3 && lo == 8)
		r[rn] -= r[rm];
	else if (hi == 0x3 && lo == 0xC)
		r[rn] += r[rm];
	else if ((op & 0xF0FFu) == 0x4011u)
		c->t = (int)r[rn] >= 0;
	else if ((op & 0xF0FFu) == 0x4008u)
		r[rn] <<= 2;
	else if ((op & 0xF0FFu) == 0x4000u)
		r[rn] <<= 1;
	else if ((op & 0xF0FFu) == 0x4009u)
		r[rn] >>= 2;
	else if ((op & 0xF0FFu) == 0x4029u)
		r[rn] >>= 16;
	else if (hi == 0x6 && lo == 0xC)
		r[rn] = r[rm] & 0xFFu;
	else if (hi == 0x6 && lo == 0xD)
		r[rn] = r[rm] & 0xFFFFu;
	else if ((op & 0xFF00u) == 0xC700u)
		r[0] = ((pc + 4) & ~3u) + (op & 0xFFu) * 4;
	else if ((op & 0xFF00u) == 0xC800u)
		c->t = (r[0] & (op & 0xFFu)) == 0;
	else if (hi == 0x4 && lo == 0xD)
		r[rn] = (int)r[rm] >= 0 ? r[rn] << (r[rm] & 31)
			: (r[rm] & 31) == 0 ? 0 : r[rn] >> ((~r[rm] & 31) + 1);
	else if ((op & 0xF0FFu) == 0x4001u)
	{
		c->t = r[rn] & 1;
		r[rn] >>= 1;
	}
	else if (hi == 0x6 && lo == 0xB)
		r[rn] = 0u - r[rm];
	else if (hi == 0x6 && lo == 0)
		r[rn] = (u32)(int)(signed char)*at(r[rm]);
	else if ((op & 0xFF00u) == 0xC900u)
		r[0] &= op & 0xFFu;
	else if ((op & 0xF0FFu) == 0x4022u)
	{
		r[rn] -= 4;
		wr(r[rn], c->pr);
	}
	else if ((op & 0xF0FFu) == 0x4026u)
	{
		c->pr = rd(r[rn]);
		r[rn] += 4;
	}
	else if ((op & 0xF0FFu) == 0x002Au)
		r[rn] = c->pr;
	else if ((op & 0xF0FFu) == 0x0029u)
		r[rn] = c->t;
	else if (op == 0x0008)
		c->t = 0;
	else if (op == 0x0018)
		c->t = 1;
	else if ((op & 0xF0FFu) == 0x0083u)
		;
	else if ((op & 0xFF00u) == 0x8800u)
		c->t = r[0] == (u32)(int)(signed char)(op & 0xFF);
	else if (hi == 0x3 && lo == 2)
		c->t = r[rn] >= r[rm];
	else if ((op & 0xF0FFu) == 0x4010u)
		c->t = --r[rn] == 0;
	else if (hi == 0xF && lo == 0xA)
		wrf(r[rn], fr[rm]);
	else if (hi == 0xF && lo == 0xC)
		fr[rn] = fr[rm];
	else if ((op & 0xF0FFu) == 0xF08Du)
		fr[rn] = 0.0f;
	else if (op == 0x0009)
		;
	else if (hi == 0xF && lo == 0x8)
		fr[rn] = rdf(r[rm]);
	else if (hi == 0xF && lo == 0x9)
	{
		fr[rn] = rdf(r[rm]);
		r[rm] += 4;
	}
	else if (hi == 0xF && lo == 0x0)
		fr[rn] += fr[rm];
	else if (hi == 0xF && lo == 0x1)
		fr[rn] -= fr[rm];
	else if (hi == 0xF && lo == 0x2)
		fr[rn] *= fr[rm];
	else if (hi == 0xF && lo == 0x3)
		fr[rn] /= fr[rm];
	else if (hi == 0xF && lo == 0x5)
		c->t = fr[rn] > fr[rm];
	else if (hi == 0xF && lo == 0x4)
		c->t = fr[rn] == fr[rm];
	else
		return 0;
	return 1;
}

/* The SH4 running the title's code from @pc, called from @pr, until it
 * returns there (r15 a stack of the test's); the level's drawing of a
 * block and the game's "which block" are stood in for. r0 is returned. */
static u32 gfx_sh4(u32 pc, u32 pr, u32 r1, u32 r4, float x, float z)
{
	gfx_cpu_t c;
	const u32 back = pr;
	int n;

	memset(&c, 0, sizeof(c));
	c.pr = pr;
	c.r[1] = r1;
	c.r[0] = gfx_r0;
	c.r[2] = gfx_r2;
	c.r[4] = r4;
	c.r[15] = 0x8C7F0000u;
	c.fr[4] = x;
	c.fr[5] = z;
	for (n = 0; n < 200000; n++)
	{
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned rn = (op >> 8) & 15;
		u32 target;

		if (pc == back)
			return c.r[0];
		if (pc == 0x8C2763BCu || pc == 0x8C275792u)
		{
			/* (the polygon library's: the store queue sent, its end) */
			pc = c.pr;
			continue;
		}
		if (pc == GFX_PART || pc == GFX_LOADED)
		{
			c.r[0] = pc == GFX_PART ? c.r[4]
				: c.r[4] < 64 && (gfx_unloaded >> c.r[4] & 1) ? 0 : 2;
			pc = c.pr;
			continue;
		}
		if (pc == GFX_CUR || pc == GFX_DRAW)
		{
			if (pc == GFX_CUR)
				c.r[0] = rd(0x8C2E2DF4u);
			else
			{
				if (gfx_draws < 128)
					gfx_drawn[gfx_draws++] = (int)c.r[4];
				if (rd(GFX_VARS + 44) != c.r[4])
					gfx_unnamed++;
				/* (a block's polygons in the library's buffer) */
				if (c.r[4] != gfx_free)
					wr(GFX_PUT, rd(GFX_PUT) + 0x20000u);
			}
			pc = c.pr;
			continue;
		}
		if ((op & 0xFF00u) == 0x8900u || (op & 0xFF00u) == 0x8B00u)
		{
			pc = (c.t != 0) == ((op & 0xFF00u) == 0x8900u)
				? pc + 4 + (u32)((int)(signed char)(op & 0xFF) * 2) : pc + 2;
			continue;
		}
		if (op == 0x000B)
			target = c.pr;
		else if ((op & 0xF0FFu) == 0x400Bu)
		{
			target = c.r[rn];
			c.pr = pc + 4;
		}
		else if ((op & 0xF0FFu) == 0x402Bu)
			target = c.r[rn];
		else if ((op >> 12) == 0xA || (op >> 12) == 0xB)
		{
			int d = op & 0xFFF;
			if (d & 0x800)
				d -= 0x1000;
			target = pc + 4 + (u32)(d * 2);
			if ((op >> 12) == 0xB)
				c.pr = pc + 4;
		}
		else
		{
			if (!gfx_op(&c, pc, op))
			{
				CHECK(!"an instruction the test does not know");
				return 0xFFFFFFFFu;
			}
			pc += 2;
			continue;
		}
		/* (the delay slot) */
		if (!gfx_op(&c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			CHECK(!"a delay slot the test does not know");
			return 0xFFFFFFFFu;
		}
		pc = target;
	}
	CHECK(!"the code did not return");
	return 0xFFFFFFFFu;
}

static void gfx_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *t[4];
	size_t count[4], i, k;
	unsigned v;
	int inside = 0, game = 0;

	CHECK(title->option_gfx && !strcmp(title->option_gfx, "patch_jgr_gfx") && title->gfx);
	for (v = 0; v < 4; v++)
	{
		t[v] = title->gfx(v, &count[v]);
		CHECK(t[v] != NULL && count[v] == count[0]);
	}
	CHECK(title->gfx(4, &count[0]) == NULL);
	t[0] = title->gfx(0, &count[0]);
	for (i = 0; i < count[0]; i++)
		for (v = 1; v < 4; v++)
			CHECK(t[v][i].address == t[0][i].address && t[v][i].bits == t[0][i].bits);
	/* the game's own words: the circles' tests, the loops, the distances;
	 * nothing of the title's code */
	for (k = 0; k < 4; k++)
	{
		CHECK(find(t[0], count[0], GFX_A + (u32)k * 4)->value == gfx_check_own[k]);
		CHECK(find(t[0], count[0], GFX_B + (u32)k * 4)->value == gfx_check_own[k]);
		CHECK(find(t[0], count[0], GFX_C + (u32)k * 4)->value == gfx_check_own[k]);
	}
	for (k = 0; k < sizeof(gfx_lods) / sizeof(gfx_lods[0]); k++)
		CHECK(find(t[0], count[0], gfx_lods[k].address)->value == gfx_lods[k].own);
	for (k = 0; k < GFX_LOOPS; k++)
	{
		const pdc_patch_write_t *w = find(t[0], count[0], gfx_loops[k].at);
		CHECK(w && w->bits == 16 && w->value == gfx_loops[k].first);
	}
	CHECK(find(t[0], count[0], 0x8C031370u)->value == 0x48CE4C80u);
	CHECK(find(t[0], count[0], 0x8C03EA30u)->value == 0x49AFC800u);
	for (i = 0; i < count[0]; i++)
		if ((t[0][i].address >= GFX_OLD && t[0][i].address < GFX_OLD + 0x30)
				|| (t[0][i].address >= GFX_TEST && t[0][i].address < GFX_TEST + 0x200))
			CHECK(t[0][i].value == 0);
	/* (and no word the game's state is made of) */
	for (i = 0; i < count[0]; i++)
		CHECK(t[0][i].address < 0x8C2B9000u || t[0][i].address >= 0x8C5E0000u
			|| (t[0][i].address >= 0x8C2FE000u && t[0][i].address < 0x8C35C000u));
	/* twice as far: 1 and 2; the detailed models: 2 and 3 */
	for (v = 1; v < 4; v++)
	{
		const int far = v != 3, detail = v != 1;

		CHECK(find(t[v], count[v], 0x8C031370u)->value == (far ? 0x49CE4C80u : 0x48CE4C80u));
		CHECK(find(t[v], count[v], 0x8C03EA30u)->value == (far ? 0x4AAFC800u : 0x49AFC800u));
		CHECK((find(t[v], count[v], GFX_A + 8)->value == 0x8C2E2D10u) == far);
		CHECK((find(t[v], count[v], GFX_B + 8)->value == 0x8C2E2CFCu) == far);
		CHECK((find(t[v], count[v], GFX_C + 8)->value == 0x8C2E2D24u) == far);
		CHECK((find(t[v], count[v], GFX_TEST)->value != 0) == far);
		for (k = 0; k < GFX_LOOPS; k++)
			CHECK((find(t[v], count[v], gfx_loops[k].at)->value != gfx_loops[k].first) == far);
		for (k = 0; k < sizeof(gfx_lods) / sizeof(gfx_lods[0]); k++)
			CHECK((find(t[v], count[v], gfx_lods[k].address)->value > 0x7E000000u) == detail);
		CHECK((find(t[v], count[v], 0x8C2045F8u)->value == 0x5DDE0B6Bu) == detail);
	}

	/* Not before the game's program is there, then at every vertical
	 * blank, with FPS Unlock on or off */
	memset(mem, 0, MEM_SIZE);
	for (k = 0; k < 4; k++)
		wr(GFX_A + (u32)k * 4, gfx_check_own[k]);
	pdc_patch_manager_set_gfx(2);
	CHECK(pdc_patch_manager_start(0, 0) == 0 && pdc_patch_manager_gfx() == 2);
	pdc_patch_manager_vblank();
	CHECK(rd(GFX_A) == gfx_check_own[0] && rd(GFX_TEST) == 0);
	program();
	pdc_patch_manager_vblank();
	for (i = 0; i < count[2]; i++)
		CHECK((t[2][i].bits == 32 ? rd(t[2][i].address) : _vmem_ReadMem16(t[2][i].address))
			== t[2][i].value);

	/* The test, against the circle it stands for, on a grid of the
	 * ground: centre 800 ahead of the camera, radius 1200, as the first
	 * street has it; the third circle's too, and called from the logic
	 * the third is the game's own */
	wrf(0x8C2E2E84u, 1036.6f);
	wrf(0x8C2E2E8Cu, 1469.2f);
	for (k = 0; k < 2; k++)
	{
		/* (the centre: z, then x, 800 ahead along (0.866, -0.5)) */
		const u32 centre = k ? 0x8C2E2D24u : 0x8C2E2D10u;
		wrf(centre, 1469.2f - 400.0f);
		wrf(centre + 4, 1036.6f + 693.0f);
		wrf(centre + 12, 1200.0f * 1200.0f);
	}
	for (k = 0; k < 41 * 41; k++)
	{
		const float x = -6000.0f + 300.0f * (float)(k % 41), z = -6000.0f + 300.0f * (float)(k / 41);
		const float cx = 2.0f * rdf(0x8C2E2D14u) - 1036.6f, cz = 2.0f * rdf(0x8C2E2D10u) - 1469.2f;
		const float gx = rdf(0x8C2E2D14u) - x, gz = rdf(0x8C2E2D10u) - z;
		const int want = (cx - x) * (cx - x) + (cz - z) * (cz - z) < 4.0f * 1200.0f * 1200.0f;
		const int own = gx * gx + gz * gz < 1200.0f * 1200.0f;

		CHECK(gfx_sh4(GFX_A, 0x8C031040u, 0, 0, x, z) == (u32)want);
		CHECK(gfx_sh4(GFX_C, 0x8C048390u, 0, 0, x, z) == (u32)want);
		CHECK(gfx_sh4(GFX_C, 0x8C058B3Eu, 0, 0, x, z) == (u32)own);
		CHECK(gfx_sh4(GFX_C, 0x8C05AD7Au, 0, 0, x, z) == (u32)own);
		inside += want;
		/* (the game's circle is in it) */
		if (own)
		{
			game++;
			CHECK(want);
		}
	}
	CHECK(inside > 3 * game && game > 10);

	/* A level's drawing: blocks 0 to 5, the camera in 0; 0 names 1 and 2,
	 * 1 names 0 and 3, 2 names 3, 4 and 40; 3 names 5. Drawn: 0, 1, 2,
	 * then the extra blocks 3, 4, 40 (each once; 5 is three lists away).
	 * With the library's buffer nearly full, 0, 1 and 2 alone, and from
	 * then on no extra block, picture after picture and through a game
	 * step, until two game steps in a row have had room for one more (the
	 * dearest extra block of late) and a quarter of the buffer to spare (a
	 * block 128 KB of it); the camera in another block, all of them. */
	{
		static const int lists[6][4] = { {1, 2, -1}, {0, 3, -1}, {3, 4, 40, -1}, {5, -1}, {-1}, {-1} };
		static const int want[6] = { 0, 1, 2, 3, 4, 40 };
		u32 b, at = 0x8C7E0000u, step = 100, shorts;
		int pictures;

		wr(GFX_TAB, 0x8C7D0000u);
		for (b = 0; b < 41; b++)
		{
			wr(0x8C7D0000u + b * 8, 0);
			wr(0x8C7D0000u + b * 8 + 4, at);
			for (k = 0; b < 6 && lists[b][k] >= 0; k++, at += 4)
				wr(at, (u32)lists[b][k]);
			wr(at, 0xFFFFFFFFu);
			at += 4;
		}
		/* (the table's end; every block's place known, far from the
		 * circles ahead, a small one about the camera at 0, 0: so no
		 * block is drawn for being near, until below) */
		wr(0x8C7D0000u + 41 * 8, 6);
		wr(GFX_VARS + 48, 0x8C7D0000u);
		for (b = 0; b < 64; b++)
			gfx_place(b, 100000.0f, 100100.0f, 100000.0f, 100100.0f);
		for (k = 0; k < 3; k++)
		{
			static const u32 circles[3] = { 0x8C2E2D10u, 0x8C2E2CFCu, 0x8C2E2D24u };

			wrf(circles[k], 0.0f);
			wrf(circles[k] + 4, 0.0f);
			wrf(circles[k] + 12, 1.0f);
		}
		wrf(0x8C2E2E84u, 0.0f);
		wrf(0x8C2E2E8Cu, 0.0f);
		wr(0x8C2E2DF4u, 0);
		wr(GFX_END, 0xAC6DAE00u);
		wr(0x8C2C380Cu, step);
		/* (what the pictures put in the buffer after the blocks, as
		 * measured: 96 KB, so that the spare is a quarter of it) */
		wr(GFX_VARS + 36, 0x18000u);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 6);
		for (k = 0; k < 6 && k < (size_t)gfx_draws; k++)
			CHECK(gfx_drawn[k] == want[k]);
		/* (the record of the last picture: its block and blocks) */
		CHECK(rd(0x8C172810u) == 0 && rd(0x8C172814u) == 0x1Fu && rd(0x8C172818u) == 0x100u);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC6DAE00u - 0x30000u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 3);
		CHECK(rd(0x8C172814u) == 0x7u && rd(0x8C172818u) == 0 && rd(0x8C172820u) == 1);
		/* the level's loop goes to it, with its drawing of a block; the
		 * buffer empty again, still no extra block */
		CHECK(_vmem_ReadMem16(gfx_loops[2].at + 4) == 0x400Bu);
		for (pictures = 0; pictures < 4; pictures++)
		{
			gfx_draws = 0;
			wr(GFX_PUT, 0xAC5E6B40u);
			gfx_sh4(gfx_loops[2].at, gfx_loops[2].end, 0, 0, 0.0f, 0.0f);
			CHECK(gfx_draws == 3);
		}
		for (pictures = 0; pictures < 16; pictures++)
		{
			static const int want_draws[4] = { 3, 4, 4, 5 };

			wr(0x8C2C380Cu, ++step);
			gfx_draws = 0;
			wr(GFX_PUT, 0xAC5E6B40u);
			gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
			CHECK(gfx_draws == want_draws[pictures < 3 ? pictures : 3]);
		}
		/* (and no more: with five blocks the room left, 336 KB, is not a
		 * quarter and the dearest extra block of late, 384 KB) */
		CHECK(rd(0x8C172800u) == 62);
		/* the camera in another block (1: its list 0 and 3, their lists
		 * 2 and 5): the count let go at once, every block drawn */
		wr(0x8C2E2DF4u, 1);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 5 && gfx_drawn[0] == 1 && gfx_drawn[3] == 2 && gfx_drawn[4] == 5);
		CHECK(rd(0x8C172800u) == 0 && rd(0x8C172810u) == 1);
		/* (each block drawn named at +44 while it is, none after) */
		CHECK(gfx_unnamed == 0 && rd(GFX_VARS + 44) == 0xFFFFFFFFu);

		/* An extra block a list names counts though it puts nothing in
		 * the buffer (so what is drawn does not shift with what of it is
		 * in view): at a count of one, block 3 costs nothing, and 4 is
		 * not drawn; a block drawn for being near (below) that costs
		 * nothing is not counted */
		wr(0x8C2E2DF4u, 0);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		wr(GFX_VARS, 63);
		wr(0x8C2C380Cu, rd(GFX_VARS + 8));
		gfx_free = 3;
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 4 && gfx_drawn[3] == 3);
		gfx_free = 0xFFFFFFFFu;

		/* The buffer's spare: a quarter of it until what the pictures put
		 * in it after the blocks has been measured (the library's last
		 * four sizes of its opaque list, from its start, against where
		 * the blocks left off), then 64 KB and twice that: 150 KB left
		 * after the camera's block and its list is no room for an extra
		 * block with a quarter to spare, and room for one with 3,392
		 * bytes measured */
		wr(0x8C2E2DF4u, 1);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		wr(0x8C2E2DF4u, 0);
		wr(GFX_VARS + 36, 0);
		wr(GFX_VARS + 40, 0);
		shorts = rd(GFX_VARS + 32);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC6DAE00u - 150 * 1024 - 3 * 0x20000u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		/* (short with nothing measured, as in the first picture from a
		 * state: the count is left, and no shortage counted) */
		CHECK(gfx_draws == 3 && rd(GFX_VARS) == 0 && rd(GFX_VARS + 32) == shorts);
		/* (the count let go again: the camera in block 1 and back) */
		wr(0x8C2E2DF4u, 1);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		wr(0x8C2E2DF4u, 0);
		wr(0x8C32DBBCu, 0xAC5E6B40u);
		for (k = 0; k < 4; k++)
			wr(0x8C32DC0Cu + (u32)k * 4, k == 2 ? 0xBA200u : 0xB0000u);
		wr(GFX_VARS + 40, 0xAC6A0000u);
		/* (and room for the dearest block of late besides: 64 KB) */
		wr(GFX_VARS + 4, 0x10000u);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC6DAE00u - 150 * 1024 - 3 * 0x20000u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(rd(GFX_VARS + 36) == 0xD40u && gfx_draws == 4);
		/* (and where the blocks left off, for the next picture) */
		CHECK(rd(GFX_VARS + 40) == rd(GFX_PUT));
		/* a picture that put more after them: the measure is the most,
		 * going down by a 64th a picture */
		wr(0x8C32DC0Cu, 0xBF000u);
		wr(GFX_VARS + 40, 0xAC6A0000u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(rd(GFX_VARS + 36) == 0xBF000u + 0x5E6B40u - 0x6A0000u);
		wr(0x8C32DC0Cu, 0xB0000u);
		wr(GFX_VARS + 40, 0xAC6A0000u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(rd(GFX_VARS + 36) == 0xBF000u + 0x5E6B40u - 0x6A0000u
			- ((0xBF000u + 0x5E6B40u - 0x6A0000u) >> 6));

		/* A block no list within reach names, whose objects have been
		 * seen within the circles ahead (twice as far, twice as wide:
		 * the circle about 0, 0 of radius 1 lets in what is within 2 of
		 * the camera at 0, 0): drawn after the blocks the lists' lists
		 * name, while the count and the room allow. 5 is three
		 * lists away from 0. */
		wr(0x8C2E2DF4u, 1);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		wr(0x8C2E2DF4u, 0);
		wr(GFX_VARS + 36, 0x1000u);
		wr(GFX_VARS + 40, 0);
		gfx_place(5, 1.5f, 50.0f, -3.0f, 3.0f);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 7 && gfx_drawn[5] == 40 && gfx_drawn[6] == 5);
		/* and the blocks its list names (12, whose place is not known):
		 * what the game draws with the camera in 5 */
		{
			const u32 own5 = rd(0x8C7D0000u + 5 * 8 + 4);

			wr(0x8C7E8000u, 12);
			wr(0x8C7E8004u, 0xFFFFFFFFu);
			wr(0x8C7D0000u + 5 * 8 + 4, 0x8C7E8000u);
			/* (40 puts nothing in the buffer this time, for room) */
			gfx_free = 40;
			gfx_draws = 0;
			wr(GFX_PUT, 0xAC5E6B40u);
			gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
			gfx_free = 0xFFFFFFFFu;
			CHECK(gfx_draws == 8 && gfx_drawn[6] == 5 && gfx_drawn[7] == 12);
			/* A block whose list names one whose part of the level is not
			 * loaded (by the level's own test of a part, found at the
			 * start of its drawing of a block) is not drawn by the option:
			 * its supports and ground may be there. 12 not loaded: 5 is
			 * left out (12 itself is drawn, and the level's drawing draws
			 * nothing of it); 5 not loaded: 3, whose list names it */
			for (k = 0; k < 12; k++)
			{
				static const u16 draw[12] = { 0x2FE6u, 0x4F22u, 0x6E43u, 0xD00Eu, 0x400Bu, 0x0009u,
					0x6403u, 0xD00Du, 0x400Bu, 0x0009u, 0x8802u, 0x8B0Fu };

				_vmem_WriteMem16(GFX_DRAW + (u32)k * 2, draw[k]);
			}
			wr(0x8C048338u, GFX_PART);
			wr(0x8C04833Cu, GFX_LOADED);
			gfx_unloaded = (u64)1 << 12;
			gfx_free = 40;
			gfx_draws = 0;
			wr(GFX_PUT, 0xAC5E6B40u);
			gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
			CHECK(gfx_draws == 7 && gfx_drawn[5] == 40 && gfx_drawn[6] == 12);
			gfx_unloaded = (u64)1 << 5;
			gfx_draws = 0;
			wr(GFX_PUT, 0xAC5E6B40u);
			gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
			gfx_free = 0xFFFFFFFFu;
			gfx_unloaded = 0;
			CHECK(gfx_draws == 7 && gfx_drawn[3] == 4 && gfx_drawn[5] == 5);
			wr(0x8C7D0000u + 5 * 8 + 4, own5);
		}
		/* With the circles' radius a little smaller it is still drawn
		 * while it puts something in the buffer; then, not */
		wrf(0x8C2E2D10u + 12, 0.5f);
		wrf(0x8C2E2CFCu + 12, 0.5f);
		wrf(0x8C2E2D24u + 12, 0.5f);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 7 && gfx_drawn[6] == 5);
		gfx_free = 5;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		gfx_free = 0xFFFFFFFFu;
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 6);
		/* A block whose place is not known (no circle's test has seen its
		 * objects since the level came) is not drawn for being near: only
		 * a list within reach draws it (a block the game never draws from
		 * where the camera is can be partly built; what of it is not
		 * tested by a circle is drawn however far) */
		gfx_place(7, 1e30f, -1e30f, 1e30f, -1e30f);
		gfx_place(9, 1e30f, -1e30f, 1e30f, -1e30f);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(gfx_draws == 6);
		/* The circles' tests note where a block's objects are, while it
		 * is drawn (+44 the block): 9 seen at 10, 20 and -4, 30 */
		wr(GFX_VARS + 44, 9);
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 10.0f, 20.0f);
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, -4.0f, 30.0f);
		CHECK(rdf(GFX_PLACES + 9 * 16) == -4.0f && rdf(GFX_PLACES + 9 * 16 + 4) == 10.0f
			&& rdf(GFX_PLACES + 9 * 16 + 8) == 20.0f && rdf(GFX_PLACES + 9 * 16 + 12) == 30.0f);
		/* and, with r2 at its x, y and z, its lowest y: 9 at 40 then 25
		 * (an r2 elsewhere, or at an x that is not the object's, not) */
		wr(GFX_LOWEST + 9 * 4, 0x7F000000u);
		wrf(0x8C7C0000u, 10.0f);
		wrf(0x8C7C0004u, 40.0f);
		wrf(0x8C7C0008u, 20.0f);
		gfx_r2 = 0x8C7C0000u;
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 10.0f, 20.0f);
		CHECK(rdf(GFX_LOWEST + 9 * 4) == 40.0f);
		wrf(0x8C7C0004u, 25.0f);
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 10.0f, 20.0f);
		wrf(0x8C7C0004u, 5.0f);
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 11.0f, 20.0f);
		gfx_r2 = 0x8C7C0001u;
		gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 10.0f, 20.0f);
		gfx_r2 = 0;
		CHECK(rdf(GFX_LOWEST + 9 * 4) == 25.0f);
		wr(GFX_VARS + 44, 0xFFFFFFFFu);
		/* A near block whose lowest object stands 200 above the level the
		 * camera is at (its y, here 0, or the lowest of its block and its
		 * list, 0 and 1 here at 50): not drawn; 249 above it, drawn */
		gfx_place(5, 1.5f, 50.0f, -3.0f, 3.0f);
		wrf(0x8C2E2E88u, 0.0f);
		for (b = 0; b < 64; b++)
			wrf(GFX_LOWEST + b * 4, 0.0f);
		wrf(GFX_LOWEST + 1 * 4, 50.0f);
		wrf(GFX_LOWEST + 5 * 4, 251.0f);
		wr(GFX_VARS + 36, 0x1000u);
		wr(GFX_VARS + 40, 0);
		wr(GFX_VARS, 0);
		wr(GFX_VARS + 4, 0x10000u);
		gfx_free = 40;
		wrf(0x8C2E2D10u + 12, 1.0f);
		wrf(0x8C2E2CFCu + 12, 1.0f);
		wrf(0x8C2E2D24u + 12, 1.0f);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		for (k = 0; k < (size_t)gfx_draws; k++)
			CHECK(gfx_drawn[k] != 5);
		wrf(GFX_LOWEST + 5 * 4, 249.0f);
		wr(GFX_VARS, 0);
		wr(GFX_VARS + 4, 0x10000u);
		wr(GFX_VARS + 36, 0x1000u);
		wr(GFX_VARS + 40, 0);
		gfx_draws = 0;
		wr(GFX_PUT, 0xAC5E6B40u);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		gfx_free = 0xFFFFFFFFu;
		for (b = 0, k = 0; k < (size_t)gfx_draws; k++)
			b |= gfx_drawn[k] == 5;
		CHECK(b == 1);
		/* another level (its table elsewhere): every place unknown again */
		wr(GFX_TAB, 0x8C7D0000u + 0x100u);
		wr(0x8C7D0100u, 6);
		gfx_sh4(GFX_AREA, 0x8C0482BEu, 0, GFX_DRAW, 0.0f, 0.0f);
		CHECK(rdf(GFX_PLACES + 5 * 16) > rdf(GFX_PLACES + 5 * 16 + 4) && rd(GFX_VARS + 48) == 0x8C7D0100u);
		wr(GFX_TAB, 0x8C7D0000u);
	}

	/* A state loaded with the option off: the game's words at once, with
	 * FPS Unlock on as well */
	pdc_patch_manager_set_gfx(0);
	CHECK(pdc_patch_manager_start(120, 0) == 120 && pdc_patch_manager_gfx() == 0);
	CHECK(pdc_patch_manager_loaded() != 0);
	for (i = 0; i < count[0]; i++)
		CHECK((t[0][i].bits == 32 ? rd(t[0][i].address) : _vmem_ReadMem16(t[0][i].address))
			== t[0][i].value);
	CHECK(pdc_patch_manager_loaded() == 0);
	pdc_patch_manager_start(0, 0);
}

/* Widescreen. Its tables: at 0 the game's own words, at 16:9, 21:9 and
 * 32:9 the tests of the view's sides, of a node's cone and of a point on
 * the screen sent to the title's code with the shape's width, and the
 * polygon library's copy of a polygon's vertices sent to the title's,
 * which draws a polygon across the 4:3 screen (every x 0 or 640) across
 * the picture: run here, a black band of the game's (0 and 640 across)
 * comes out at -534.33 and 1174.33 at 32:9, and a polygon of other x as
 * the game has it. And Graphics Enhancements' circles at the shape. */
#define WIDE_FILL 0x8C1731BCu
static void wide_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *t[4];
	size_t count[4], i, k;
	unsigned v;

	CHECK(title->option_wide && !strcmp(title->option_wide, "patch_jgr_widescreen") && title->wide);
	/* (the title's ready() covers its tables: no Widescreen of its own) */
	CHECK(title->wide_ready == NULL);
	for (v = 0; v < 4; v++)
	{
		t[v] = title->wide(v, &count[v]);
		CHECK(t[v] != NULL && count[v] == count[0]);
	}
	CHECK(title->wide(4, &count[0]) == NULL);
	count[0] = count[1];
	for (i = 0; i < count[0]; i++)
		for (v = 1; v < 4; v++)
			CHECK(t[v][i].address == t[0][i].address);
	/* the sites: the game's own words off, a jump to the code on */
	{
		static const struct { u32 address, own; } sites[] =
		{
			{0x8C0C32CCu, 0xC718D217u}, {0x8C0C3344u, 0xC718D217u}, {0x8C0C33BCu, 0xC718D217u},
			{0x8C0C9D50u, 0xFFEBFFFBu}, {0x8C0C9DD0u, 0xFFEBFFFBu}, {0x8C272844u, 0xD30C62F6u},
			/* (the walkers' test's two calls, and the logic's and the
			 * drawing's first calls: the pass flag) */
			{0x8C08A43Cu, 0x8C08B608u}, {0x8C08A74Cu, 0x8C08B608u},
			{0x8C09146Cu, 0x4F222FE6u}, {0x8C091F64u, 0x4F222FE6u},
			{0x8C0B2C80u, 0x8C28A9B6u}, {0x8C0B3008u, 0x8C28A9B6u}
		};
		for (k = 0; k < sizeof(sites) / sizeof(sites[0]); k++)
		{
			CHECK(find(t[0], count[0], sites[k].address) && find(t[0], count[0], sites[k].address)->value == sites[k].own);
			for (v = 1; v < 4; v++)
				CHECK(find(t[v], count[v], sites[k].address)
					&& find(t[v], count[v], sites[k].address)->value != sites[k].own);
		}
	}
	/* The map of the calls widened: a bit for each call of the list (the
	 * drawing of Shibuya-cho's blocks, 0x8C03104E; the model library's,
	 * 0x8C0C9E54; the objects whose model is put back, 0x8C09148E),
	 * none for the logic's (0x8C058B4E, 0x8C05AD86) or the calls whose
	 * drawing keeps what it saw (0x8C06DD08, 0x8C0C100A); all clear off */
	{
		static const struct { u32 call; int on; } calls[] =
		{
			{0x8C03104Eu, 1}, {0x8C0C9E54u, 1}, {0x8C08B632u, 1}, {0x8C058B4Eu, 0}, {0x8C05AD86u, 0},
			{0x8C06DD08u, 0}, {0x8C06DD9Au, 0}, {0x8C09148Eu, 1}, {0x8C091F86u, 1}, {0x8C0C100Au, 0}
		};
		for (k = 0; k < sizeof(calls) / sizeof(calls[0]); k++)
		{
			const u32 h = (calls[k].call - 0x8C010000u) / 2;
			const u32 address = 0x8C110000u + (h / 8 & ~3u);
			const u32 bit = 1u << ((h / 8 & 3u) * 8 + h % 8);
			const pdc_patch_write_t *w3 = find(t[3], count[3], address);
			const pdc_patch_write_t *w0 = find(t[0], count[0], address);

			CHECK(calls[k].on ? w3 && (w3->value & bit) && w0 && w0->value == 0
				: !w3 || !(w3->value & bit));
		}
	}
	/* 1/k at each shape */
	CHECK(find(t[1], count[1], 0x8C173400u) && find(t[1], count[1], 0x8C173400u)->value == 0x3F400000u);
	CHECK(find(t[3], count[3], 0x8C173400u) && find(t[3], count[3], 0x8C173400u)->value == 0x3EC00000u);
	CHECK(find(t[0], count[0], 0x8C173400u) && find(t[0], count[0], 0x8C173400u)->value == 0);

	/* The fill, at 32:9 */
	for (i = 0; i < count[3]; i++)
		wr(t[3][i].address, t[3][i].value);
	for (k = 0; k < 2; k++)
	{
		static const float x[2][4] = { {0.0f, 0.0f, 640.0f, 640.0f}, {0.0f, 100.0f, 640.0f, 640.0f} };
		static const float want[2][4] = { {-534.33333f, -534.33333f, 1174.33333f, 1174.33333f},
			{0.0f, 100.0f, 640.0f, 640.0f} };
		u32 j;

		for (j = 0; j < 4; j++)
		{
			wrf(0x8C79F000u + j * 16, x[k][j]);
			wrf(0x8C79F004u + j * 16, j & 1 ? 28.0f : 0.0f);
			wrf(0x8C79F008u + j * 16, 5.0f);
			wr(0x8C79F00Cu + j * 16, 0xFF000000u);
		}
		memset(at(0x8C7A0000u), 0, 256);
		/* (the copy's state: r0 its next store-queue block, r1 the
		 * vertices, on the stack the array and the caller's pr) */
		wr(0x8C7F0000u, 0x8C79F000u);
		wr(0x8C7F0004u, 0x8C0482BEu);
		gfx_r0 = 0x8C7A0000u;
		gfx_sh4(WIDE_FILL, 0x8C0482BEu, 4, 0, 0.0f, 0.0f);
		gfx_r0 = 0;
		for (j = 0; j < 4; j++)
		{
			const float got = rdf(0x8C7A0004u + j * 32);

			CHECK(got > want[k][j] - 0.01f && got < want[k][j] + 0.01f);
			CHECK(rdf(0x8C7A0008u + j * 32) == (j & 1 ? 28.0f : 0.0f));
			CHECK(rd(0x8C7A0000u + j * 32) == (j == 3 ? 0xF0000000u : 0xE0000000u));
		}
	}
	/* and back to the game's words */
	for (i = 0; i < count[0]; i++)
		wr(t[0][i].address, t[0][i].value);

	/* Graphics Enhancements' circles take the shape: at 2x and 32:9 an
	 * object's distance from the camera is taken 3/16 as far (2 times
	 * 8/3), and the blocks near it found 16/3 as far */
	{
		size_t n = 0;
		const pdc_patch_write_t *g;

		title->wide(3, &n);
		g = title->gfx(1, &n);
		CHECK(g && find(g, n, 0x8C172E00u) && find(g, n, 0x8C172E00u)->value == 0x3E400000u);
		CHECK(g && find(g, n, 0x8C172E04u) && find(g, n, 0x8C172E04u)->value == 0x40AAAAABu);
		/* run: the camera at 0, 0, a circle ahead at z 100 of radius 80;
		 * an object 300 to the side at z 100 is brought to 56 across and
		 * 50 ahead, inside (brought 3/16 nearer both ways, 19 ahead, it
		 * would be out); one 600 across, at 112, is not */
		for (i = 0; i < n; i++)
			if (g[i].bits == 32)
				wr(g[i].address, g[i].value);
			else
				_vmem_WriteMem16(g[i].address, (u16)g[i].value);
		wrf(0x8C2E2E84u, 0.0f);
		wrf(0x8C2E2E8Cu, 0.0f);
		wrf(0x8C2E2D10u, 100.0f);
		wrf(0x8C2E2D14u, 0.0f);
		wrf(0x8C2E2D1Cu, 6400.0f);
		wr(GFX_VARS + 44, 0xFFFFFFFFu);
		CHECK(gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 300.0f, 100.0f) == 1);
		CHECK(gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 600.0f, 100.0f) == 0);
		CHECK(gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 0.0f, 300.0f) == 1);
		title->wide(0, &n);
		g = title->gfx(1, &n);
		CHECK(g && find(g, n, 0x8C172E00u) && find(g, n, 0x8C172E00u)->value == 0x3F000000u);
		for (i = 0; i < n; i++)
			if (g[i].bits == 32)
				wr(g[i].address, g[i].value);
			else
				_vmem_WriteMem16(g[i].address, (u16)g[i].value);
		/* (at 4:3, 2x: 150 across and 50 ahead, out) */
		CHECK(gfx_sh4(GFX_A, 0x8C031040u, 0, 0, 300.0f, 100.0f) == 0);
		/* (off: neither) */
		g = title->gfx(0, &n);
		CHECK(g && find(g, n, 0x8C172E00u) && find(g, n, 0x8C172E00u)->value == 0);
	}
}

/* Expansion RAM Enhancements' disc cache, by its traps, against a BIOS
 * this test plays: a read not kept goes to the BIOS (the wrapper's
 * registers, returning through the cache's trap), the sectors kept when
 * the BIOS says it is done, the same read again done at once from what
 * is kept (the game's buffer filled, an id of the cache's, reported done
 * once with the bytes moved, then no request), music never kept, a read
 * part of one kept served, one past it not, and the oldest given up
 * first: never a sector other than the disc's. */
#define XC_PARAMS 0x8C0FF000u
#define XC_BUF    0x8C100000u
#define XC_VECTOR 0x8C001000u
#define XC_CALLER 0x8C2830FAu
#define XC_STACK  0x8C00F000u
static Sh4Context xc;
static u32 xc_id = 0xD00u;

static u32 xc_byte(u32 fad, u32 i) { return (fad * 7u + i * 13u + (fad >> 8)) & 0xFFu; }

static void xc_sectors(u32 fad, u32 n, u32 buf)
{
	u32 s, i;

	for (s = 0; s < n; s++)
		for (i = 0; i < 2048u; i++)
			*at(buf + s * 2048u + i) = (u8)xc_byte(fad + s, i);
}

static int xc_has(u32 fad, u32 n, u32 buf)
{
	u32 s, i;

	for (s = 0; s < n; s++)
		for (i = 0; i < 2048u; i += 61u)
			if (*at(buf + s * 2048u + i) != (u8)xc_byte(fad + s, i))
				return 0;
	return 1;
}

/* the game's read of [fad, fad + n) to buf: 1 when done from what is
 * kept, 0 when the BIOS read it (and the sectors were kept) */
static int xc_read(u32 fad, u32 n, u32 buf)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	u32 st;

	wr(XC_PARAMS, fad);
	wr(XC_PARAMS + 4, n);
	wr(XC_PARAMS + 8, buf & 0x1FFFFFFFu);
	wr(XC_PARAMS + 12, 0);
	memset(at(buf), 0xEE, n * 2048u);
	memset(&xc, 0, sizeof(xc));
	xc.r[4] = 0x11u;
	xc.r[5] = XC_PARAMS;
	xc.r[15] = XC_STACK;
	xc.pr = XC_CALLER;
	CHECK(title->trap(0, 0x8C282808u, &xc));
	if (xc.pc == XC_CALLER)
	{
		/* done at once: the cache's id, reported done once */
		const u32 id = xc.r[0];

		CHECK(id >= 0x7FFF0000u && xc.r[15] == XC_STACK);
		xc.r[4] = id;
		xc.r[5] = 0x8C0FF100u;
		xc.pr = XC_CALLER;
		CHECK(title->trap(0, 0x8C1700A0u, &xc));
		CHECK(xc.r[0] == 2 && xc.pc == XC_CALLER);
		CHECK(rd(0x8C0FF100u) == 0 && rd(0x8C0FF104u) == 0 && rd(0x8C0FF108u) == n * 2048u
				&& rd(0x8C0FF10Cu) == 0);
		CHECK(title->trap(0, 0x8C1700A0u, &xc));
		CHECK(xc.r[0] == 0);
		return 1;
	}
	/* to the BIOS as the wrapper sends it, back through the cache's trap */
	CHECK(xc.pc == XC_VECTOR && xc.r[6] == 0 && xc.r[7] == 0 && xc.pr == 0x8C170060u);
	CHECK(xc.r[15] == XC_STACK - 16u);
	xc.r[0] = ++xc_id;
	CHECK(title->trap(0, 0x8C170060u, &xc));
	CHECK(xc.pc == XC_CALLER && xc.pr == XC_CALLER && xc.r[15] == XC_STACK);
	/* the drive reads; GetCmdStat's code, the BIOS saying done */
	xc_sectors(fad, n, buf);
	st = xc.r[15];
	xc.r[15] = st - 8u;
	wr(st - 4u, XC_CALLER);
	wr(st - 8u, xc_id);
	xc.r[0] = 2;
	CHECK(title->trap(0, 0x8C170096u, &xc));
	CHECK(xc.pc == 0x8C170098u && xc.r[0] == 2);
	return 0;
}

static void xram_cache_check(void)
{
	u32 k;

	vram.size = 16u * 1024u * 1024u;
	vram.data = (u8 *)calloc(1, vram.size);
	aica_ram.size = 8u * 1024u * 1024u;
	aica_ram.data = (u8 *)calloc(1, aica_ram.size);
	if (!vram.data || !aica_ram.data)
	{
		fails++;
		return;
	}
	memset(mem, 0, MEM_SIZE);
	program();
	wr(0x8C0000BCu, XC_VECTOR);
	RAM_SIZE  = 32u * 1024u * 1024u;
	VRAM_SIZE = 16u * 1024u * 1024u;
	pdc_patch_manager_set_xram(1);
	CHECK(pdc_patch_manager_start(0, 0) == 0);
	CHECK(pdc_patch_manager_xram() == 1);

	/* a stage's file, read, then again: from what is kept */
	CHECK(xc_read(459808u, 1463u, XC_BUF) == 0);
	CHECK(xc_read(459808u, 1463u, XC_BUF + 0x200000u) == 1);
	CHECK(xc_has(459808u, 1463u, XC_BUF + 0x200000u));
	/* a part of it, at another place */
	CHECK(xc_read(459900u, 40u, XC_BUF + 0x100800u) == 1);
	CHECK(xc_has(459900u, 40u, XC_BUF + 0x100800u));
	/* past it: the drive's */
	CHECK(xc_read(461200u, 100u, XC_BUF) == 0);
	CHECK(xc_has(461200u, 100u, XC_BUF));
	/* music (an .ADX's sectors), twice: the drive's both times */
	CHECK(xc_read(273422u, 17u, XC_BUF) == 0);
	CHECK(xc_read(273422u, 17u, XC_BUF) == 0);
	/* more than there is room for: the oldest given up first, and what
	 * is served is always the disc's */
	for (k = 0; k < 16u; k++)
		CHECK(xc_read(120000u + k * 2000u, 1000u, XC_BUF) == 0);
	CHECK(xc_read(459808u, 1463u, XC_BUF) == 0);
	CHECK(xc_has(459808u, 1463u, XC_BUF));
	CHECK(xc_read(120000u + 15u * 2000u, 1000u, XC_BUF + 0x200000u) == 1);
	CHECK(xc_has(120000u + 15u * 2000u, 1000u, XC_BUF + 0x200000u));
	CHECK(xc_read(120000u, 1000u, XC_BUF) == 0);
	CHECK(xc_has(120000u, 1000u, XC_BUF));

	pdc_patch_manager_set_xram(0);
	pdc_patch_manager_start(0, 0);
	RAM_SIZE  = 16u * 1024u * 1024u;
	VRAM_SIZE = 8u * 1024u * 1024u;
	free(vram.data);
	free(aica_ram.data);
	vram.data = aica_ram.data = NULL;
	vram.size = aica_ram.size = 0;
}

/* Expansion RAM Enhancements: the init's call of njInitVertexBuffer sent
 * to xram_vb, which is run here by its instructions against a library
 * that records how it is called: the allocation the library would have
 * made, made once and kept; the library given the buffer in the upper
 * 16 MB, large enough for what it is asked for, through njSetVertexBuffer's
 * two words; the call's arguments the game's but for four times the
 * opaque list; the stack and pr as the game left them. Off, the game's
 * own call and nothing in the room. */
static u32 xram_malloc_size, xram_mallocs, xram_init_r[5], xram_init_sp, xram_init_pr;
static void xram_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *on, *off;
	size_t on_n = 0, off_n = 0, i;
	u32 r[16], pc, pr, steps, size_need;
	int done = 0;

	CHECK(title->option_xram && !strcmp(title->option_xram, "patch_jgr_xram"));
	on  = title->xram(1, &on_n);
	off = title->xram(0, &off_n);
	CHECK(on && off && on_n == off_n && on_n >= 2);
	if (!on || !off || on_n != off_n)
		return;
	CHECK(find(off, off_n, 0x8C0142B8u) && find(off, off_n, 0x8C0142B8u)->value == 0x8C27C5F6u);
	CHECK(find(on, on_n, 0x8C0142B8u) && find(on, on_n, 0x8C0142B8u)->value == 0x8C170000u);
	for (i = 0; i < off_n; i++)
		if (off[i].address == 0x8C282808u)
			/* (the disc cache's: the wrappers' own words) */
			CHECK(off[i].value == 0xE600u && on[i].value == PDC_PATCH_TRAP);
		else if (off[i].address == 0x8C28282Cu)
			CHECK(off[i].value == 0x8C0000BCu && on[i].value == 0x8C1700ACu);
		else if (off[i].address != 0x8C0142B8u)
		{
			/* the room: the game's own is nothing, in what the game never uses
			 * and no other option's code is in */
			CHECK(off[i].value == 0);
			CHECK(off[i].address >= 0x8C120000u && off[i].address < 0x8C171000u);
		}

	/* the game's program, its call, and the code */
	memset(mem, 0, MEM_SIZE);
	for (i = 0; i < on_n; i++)
		wr(on[i].address, on[i].value);
	memset(r, 0, sizeof(r));
	r[4] = 250000u; r[5] = 150000u; r[6] = (u32)-100000; r[7] = 100000u;
	r[15] = 0x8C00F000u;
	wr(r[15], 50000u);	/* the fifth argument, on the stack */
	pr = 0x8C0141DAu;
	pc = rd(0x8C0142B8u);
	xram_mallocs = 0;
	for (steps = 0; steps < 64 && !done; steps++)
	{
		u16 op;

		if (pc == 0x8C28D656u)
		{
			/* the library's allocation */
			xram_malloc_size = r[4];
			xram_mallocs++;
			r[0] = 0x8C5E6B20u;
			pc = pr;
			continue;
		}
		if (pc == 0x8C27C5F6u)
		{
			memcpy(xram_init_r, &r[4], 4 * sizeof(u32));
			xram_init_r[4] = rd(r[15]);
			xram_init_sp = r[15];
			xram_init_pr = pr;
			done = 1;
			break;
		}
		op = (u16)(rd(pc & ~3u) >> ((pc & 2) * 8));
		if ((op & 0xF000) == 0xD000)
			r[(op >> 8) & 15] = rd(((pc + 4) & ~3u) + (op & 0xFF) * 4);
		else if (op == 0x4F22) { r[15] -= 4; wr(r[15], pr); }
		else if (op == 0x4F26) { pr = rd(r[15]); r[15] += 4; }
		else if ((op & 0xF00F) == 0x2006) { r[(op >> 8) & 15] -= 4; wr(r[(op >> 8) & 15], r[(op >> 4) & 15]); }
		else if ((op & 0xF00F) == 0x6006) { r[(op >> 8) & 15] = rd(r[(op >> 4) & 15]); if (((op >> 8) & 15) != ((op >> 4) & 15)) r[(op >> 4) & 15] += 4; }
		else if ((op & 0xF00F) == 0x2002) wr(r[(op >> 8) & 15], r[(op >> 4) & 15]);
		else if ((op & 0xF000) == 0x1000) wr(r[(op >> 8) & 15] + (op & 15) * 4, r[(op >> 4) & 15]);
		else if (op == 0x0009) { }
		else if ((op & 0xF0FF) == 0x400B)
		{
			/* jsr @rn: its delay slot, then there */
			u32 to = r[(op >> 8) & 15];
			pr = pc + 4;
			pc += 2;
			op = (u16)(rd(pc & ~3u) >> ((pc & 2) * 8));
			CHECK(op == 0x0009);
			pc = to;
			continue;
		}
		else if ((op & 0xF0FF) == 0x402B)
		{
			u32 to = r[(op >> 8) & 15];
			pc += 2;
			op = (u16)(rd(pc & ~3u) >> ((pc & 2) * 8));
			CHECK(op == 0x0009);
			pc = to;
			continue;
		}
		else
		{
			printf("xram_vb: %08X: %04X not expected\n", pc, op);
			fails++;
			break;
		}
		pc += 2;
	}
	CHECK(done);
	/* the library's own allocation, once, as the init makes it */
	CHECK(xram_mallocs == 1 && xram_malloc_size == 0x2194B0u);
	/* the arguments, but the opaque list four times, and the stack and pr
	 * the game's */
	CHECK(xram_init_r[0] == 1000000u && xram_init_r[1] == 150000u && xram_init_r[2] == (u32)-100000
			&& xram_init_r[3] == 100000u && xram_init_r[4] == 50000u);
	CHECK(xram_init_sp == 0x8C00F000u && xram_init_pr == 0x8C0141DAu);
	/* njSetVertexBuffer's words: the upper 16 MB, room for it all (the
	 * library wants its words and 224 bytes, the translucent list's 100) */
	size_need = (1000000u + 150000u + 100u + 100000u + 50000u) * 4u + 224u;
	CHECK(rd(0x8C2AD498u) == 0xAD000000u);
	CHECK(rd(0x8C2AD49Cu) >= size_need);
	CHECK(0x0D000000u + rd(0x8C2AD49Cu) <= 0x0E000000u);
}

/* ---- Code Optimizations: the models' geometry ----
 *
 * The eight routines' own instructions (the disc's, below; jgr_disc.sh
 * holds them to its boot file), run by a small SH4 of the test's with the
 * core's arithmetic, against the traps, from the same memory and
 * registers: every byte of memory, every register (the FPU's both banks,
 * FPUL, MACL, T, FPSCR), and the store queues' sends and words the same
 * after. Random models, strips, lights and views, with the floats' odd
 * values among them; where a trap leaves a call to the game (a count of
 * 0, memory not taken, the strips not to the store queues, the store
 * queues not there, a strip of two, a cel vertex neither lit nor unlit,
 * pairs moved) it does the routine's first instruction, and the routine
 * run on from there leaves the same. And a broken result (a register, a
 * byte, an FPU register, T, FPUL, a block sent) is found. */
#include "hw/sh4/sh4_fmac.h"

#define GT_CNK_V      0x8C2336BCu
#define GT_CNK_VN     0x8C2337B4u
#define GT_CNK_STRIP  0x8C23214Cu
#define GT_VOL_V      0x8C235DF8u
#define GT_VOL_TRI    0x8C235D1Cu
#define GT_CEL_V      0x8C2956E0u
#define GT_CEL_STRIP  0x8C2944EAu
#define GT_CEL_FLAT   0x8C29436Cu

/* 0x8C23214C to 0x8C232260: the chunk strips */
static const u16 gt_strip_code[138] =
{
	0x2FA6, 0x2F96, 0x2F86, 0x6363, 0xC73D, 0x6106, 0x2319, 0xE2F2, 0x462D, 0xE203, 0xE100, 0x2629,
	0xF509, 0x4600, 0xFA08, 0xE000, 0xFB9D, 0x6245, 0x6845, 0x4808, 0x6945, 0x4808, 0x495A, 0x4211,
	0xF62D, 0x385C, 0xF642, 0x0883, 0x8900, 0x622B, 0x6945, 0x302C, 0x495A, 0xF189, 0xF72D, 0xF289,
	0xF742, 0x312C, 0xF389, 0x72FE, 0xF889, 0x6845, 0x4808, 0xF05C, 0x4808, 0xF98C, 0xF3FD, 0x385C,
	0x0883, 0xF9B1, 0x7720, 0xF78B, 0x6945, 0xF76B, 0x495A, 0xF72B, 0xF62D, 0xF70B, 0xF642, 0x0783,
	0x7720, 0xF3FD, 0x6945, 0xF189, 0x495A, 0xF289, 0xF72D, 0xF389, 0xF742, 0xF889, 0xF98C, 0x6845,
	0x4808, 0x6945, 0x4808, 0x6A45, 0x385C, 0xF3FD, 0x0883, 0xF9B1, 0x7720, 0xF78B, 0x495A, 0xF76B,
	0xF62D, 0xF72B, 0xF642, 0xF70B, 0x4A5A, 0xF72D, 0x0783, 0xF3FD, 0x346C, 0xF189, 0x7720, 0xF289,
	0xF742, 0xF389, 0x4210, 0xF889, 0x8FE1, 0xF98C, 0x7720, 0xF0AC, 0xF9B1, 0xF3FD, 0xF78B, 0xF76B,
	0x4310, 0xF72B, 0xF70B, 0x0783, 0xF3FD, 0x8F9E, 0x7720, 0xD209, 0xD309, 0x6422, 0x6532, 0x340C,
	0x351C, 0x2242, 0x2352, 0x6073, 0x68F6, 0x69F6, 0x000B, 0x6AF6, 0x3FFF, 0x0000, 0x0000, 0xE000,
	0x0000, 0xF000, 0xE170, 0x8C32, 0xE16C, 0x8C32
};
/* 0x8C2336BC to 0x8C233870: the chunk vertices, plain and lit */
static const u16 gt_cnk_code[218] =
{
	0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x7510, 0xF849, 0xF949, 0xFA49, 0xFB49,
	0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0x7510, 0xF639, 0xF79D, 0xF5FD, 0x0583, 0xF09D, 0xF063,
	0xF19D, 0x7210, 0xF615, 0xF139, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592, 0xF3FD, 0xF24E,
	0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110, 0xF3FD, 0x8FDE,
	0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x0009, 0x000B, 0x0009, 0x7414, 0x6146,
	0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x7510, 0xF049, 0xF149, 0xF249, 0xF349, 0xC718, 0xF908,
	0x0583, 0xE000, 0xE600, 0xFB9D, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD, 0x6436, 0xF89D, 0x7510,
	0xF863, 0x7210, 0x0583, 0x4429, 0x644F, 0x445A, 0xFA2D, 0xFA92, 0xF2AB, 0xF6B5, 0x8900, 0x7601,
	0xF512, 0xF402, 0xF582, 0xF28B, 0xF482, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B,
	0x0793, 0x7720, 0x0283, 0x4110, 0x8FDA, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063,
	0xFFFF, 0x37FF, 0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49, 0xFE49, 0xFF8D,
	0xF3FD, 0xF01C, 0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C,
	0xFD7C, 0xFEBC, 0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533,
	0xFE02, 0x7518, 0xF849, 0xF949, 0xFA49, 0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639,
	0xF79D, 0xF5FD, 0xF039, 0xF139, 0xF239, 0xF39D, 0xF3ED, 0xF09D, 0x7518, 0xF063, 0x0583, 0xF19D,
	0xF3F5, 0x7210, 0x8900, 0xF3FC, 0xF615, 0xF13C, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592,
	0xF3FD, 0xF24E, 0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110,
	0xF3FD, 0x8FD6, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B,
	0x6063, 0x0009
};
/* 0x8C235D1C to 0x8C235E70: a shadow volume's triangles and vertices */
static const u16 gt_vol_code[170] =
{
	0x2FE6, 0x6343, 0x2FD6, 0x6E73, 0x2FC6, 0x7306, 0x2FB6, 0x6D43, 0x2FA6, 0x6B53, 0x2F96, 0x6C63,
	0x2F86, 0x4F22, 0x0383, 0x9254, 0x6063, 0xE3F2, 0xD629, 0x2C29, 0xD82A, 0x403D, 0x65C3, 0x63C3,
	0x4500, 0x6162, 0x353C, 0xE403, 0xDA27, 0x315C, 0x2612, 0x2409, 0xD623, 0x6943, 0x4900, 0x6362,
	0x335C, 0x2632, 0x64D5, 0x4408, 0x4408, 0x34BC, 0x0483, 0x2EA2, 0x7E10, 0x65D5, 0x66D5, 0x4508,
	0x4508, 0x4608, 0x4608, 0x36BC, 0x35BC, 0x0583, 0xF649, 0xF549, 0xF448, 0xFE4B, 0xFE5B, 0xFE6B,
	0x7E18, 0x0683, 0xF559, 0xF659, 0xF458, 0xFE4B, 0xFE6B, 0xFE5B, 0xF469, 0x7E10, 0xFE4B, 0x0E83,
	0xF569, 0x7E0C, 0xF468, 0xFE4B, 0xFE5B, 0x0E83, 0x60C3, 0x8802, 0x7E20, 0x8F03, 0x3D9C, 0x480B,
	0x64E3, 0x6E03, 0x62D3, 0x7206, 0x0283, 0x4C10, 0x8BCA, 0x4F26, 0x60E3, 0x68F6, 0x69F6, 0x6AF6,
	0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x3FFF, 0xE170, 0x8C32, 0xE16C, 0x8C32, 0x6384, 0x8C27,
	0x0000, 0xF000, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x750C, 0xF049, 0xF149, 0xF249,
	0xF349, 0xC716, 0xF809, 0xF908, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD,
	0x750C, 0xF79D, 0x0583, 0xF763, 0x7210, 0xF26B, 0xF685, 0x8901, 0x7601, 0xF79C, 0xF512, 0xF402,
	0xF572, 0xF27B, 0xF472, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720,
	0x0283, 0x4110, 0x8FDF, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0xC5AC, 0x3727,
	0x5000, 0x47C3
};
/* 0x8C276384 to 0x8C276400: a volume's last polygon's header */
static const u16 gt_last_code[62] =
{
	0xD31C, 0x7408, 0xD111, 0x2436, 0x6212, 0xD317, 0xD01A, 0x2239, 0x220B, 0x2426, 0x0483, 0x7420,
	0x000B, 0x6043, 0xD317, 0x7408, 0xD10A, 0x2436, 0x6212, 0xD310, 0xD013, 0x2239, 0x220B, 0x2426,
	0x0483, 0x7420, 0x000B, 0x6043, 0xD20D, 0xD105, 0x6322, 0xD207, 0x2419, 0x6022, 0x240B, 0x000B,
	0x2342, 0x0000, 0xEE88, 0x8C32, 0xFFFF, 0x03FF, 0x0000, 0xE000, 0x0000, 0xFC00, 0xEEAC, 0x8C32,
	0x003C, 0xFF00, 0x0038, 0xFF00, 0x0000, 0x0003, 0x0000, 0x8100, 0xEEB0, 0x8C32, 0x0000, 0x2000,
	0x0040, 0x8100
};
/* 0x8C29436C to 0x8C294A30: the cel-shaded strips and the cut */
static const u16 gt_cel_code[866] =
{
	0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86, 0xFFFB, 0xFFDB, 0xFFCB, 0xD8BA, 0xFC9D, 0xD9B8,
	0xFC4D, 0x6A45, 0x6145, 0x4108, 0x4108, 0x4100, 0x315C, 0x0183, 0x4A11, 0x8D02, 0xFF9D, 0xFFCC,
	0x6AAB, 0x6345, 0x7AFE, 0xED00, 0x435A, 0x6345, 0xF32D, 0x435A, 0x6C45, 0x4C08, 0x4C08, 0xF63C,
	0xF32D, 0xF642, 0x4C00, 0x3C5C, 0xF53C, 0xF542, 0x0C83, 0x6345, 0x435A, 0x6345, 0xF32D, 0x435A,
	0xFB3C, 0xF32D, 0xFB42, 0xFA3C, 0xFA42, 0x6B45, 0x4B08, 0x4B08, 0x4B00, 0x3B5C, 0x0B83, 0x6345,
	0xE008, 0xF8C6, 0x435A, 0x6345, 0xF32D, 0x435A, 0xFD3C, 0xF32D, 0xFD42, 0xF03C, 0xF316, 0xE004,
	0xF7C6, 0xF2B6, 0xF381, 0xF271, 0xF322, 0xF216, 0xE008, 0xF1B6, 0xF271, 0xF181, 0xF212, 0xF321,
	0xF28D, 0xF3F2, 0xF235, 0x8F24, 0xF042, 0x2DD8, 0x8B0F, 0x7104, 0x6392, 0xF819, 0x771C, 0xF919,
	0xF718, 0x2736, 0xF75B, 0xF76B, 0xF77B, 0xF79B, 0xF78B, 0x2786, 0x0783, 0x7D01, 0x7720, 0x61C3,
	0x7104, 0xF619, 0x771C, 0x6392, 0xF719, 0xF518, 0x2736, 0xF7AB, 0xF7BB, 0xF75B, 0xF77B, 0xF76B,
	0x2786, 0x0783, 0x7720, 0xA014, 0x7D01, 0x2DD8, 0x8911, 0x61C3, 0x7104, 0xF619, 0x771C, 0x6392,
	0xF719, 0xF518, 0x2736, 0xF7AB, 0xF7BB, 0xF75B, 0xD37A, 0xF77B, 0xF76B, 0x2736, 0x0783, 0xED00,
	0x7720, 0x6243, 0x7206, 0x0283, 0xF6BC, 0x61C3, 0xFBDC, 0x4A10, 0xF5AC, 0x6CB3, 0xFF4D, 0x8F98,
	0xFA0C, 0x2DD8, 0x8910, 0x61B3, 0x7104, 0xF719, 0x771C, 0x6392, 0xF619, 0xF518, 0x2736, 0xF70B,
	0xF7DB, 0xF75B, 0xD36A, 0xF76B, 0xF77B, 0x2736, 0x0783, 0x7720, 0x4610, 0x8901, 0xAF59, 0x0009,
	0xFCF9, 0x6073, 0xFDF9, 0xFFF9, 0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x000B, 0x6DF6, 0x2FE6,
	0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0x4F22, 0x7FF0,
	0xD85A, 0x6A73, 0x6943, 0x1F52, 0x1F63, 0xFF4A, 0x6C95, 0x53F2, 0x6495, 0x4408, 0x4408, 0x4400,
	0x343C, 0x0483, 0x4C11, 0x8D03, 0xFD9D, 0xFD9D, 0x6CCB, 0xFD4D, 0x6395, 0xEE00, 0xF6F8, 0x7CFE,
	0x435A, 0x6395, 0xF32D, 0x435A, 0x6D95, 0x53F2, 0x4D08, 0x4D08, 0xF43C, 0xF32D, 0xF462, 0x4D00,
	0x3D3C, 0xF53C, 0xF562, 0x0D83, 0x6395, 0x435A, 0x6395, 0xF32D, 0x435A, 0xFF3C, 0xF32D, 0xFF62,
	0xFE3C, 0xFE62, 0x6B95, 0x53F2, 0x4B08, 0x4B08, 0x4B00, 0x3B3C, 0x0B83, 0x6395, 0xE004, 0xF2F8,
	0x435A, 0x6395, 0xF32D, 0x435A, 0xFC3C, 0xF32D, 0xFC22, 0xF322, 0xFF37, 0xE008, 0xF346, 0xF6D6,
	0xE004, 0xF2B6, 0xF7D6, 0xF361, 0xF271, 0xF322, 0xF246, 0xE008, 0xF1B6, 0xF271, 0xF161, 0xF212,
	0xF321, 0xF28D, 0xF3D2, 0xF235, 0x8B5E, 0x6542, 0x63D2, 0x62B2, 0x353C, 0x352C, 0x2558, 0x8902,
	0x6053, 0x8803, 0x8B2A, 0x2EE8, 0x8B13, 0x6042, 0x6543, 0x7504, 0xD324, 0x4008, 0xF759, 0x048E,
	0x7A1C, 0xF859, 0xF658, 0x2A46, 0xFA5B, 0xFA4B, 0xFA6B, 0xFA8B, 0xFA7B, 0x2A36, 0x0A83, 0x7E01,
	0x7A20, 0x64D3, 0x7404, 0xF649, 0x7A1C, 0x60D2, 0xF549, 0x4008, 0xD318, 0xF448, 0x048E, 0x2A46,
	0xFAEB, 0xFAFB, 0xFA4B, 0xFA5B, 0xFA6B, 0x2A36, 0x0A83, 0x7A20, 0xA040, 0x7E01, 0x2EE8, 0x8913,
	0x65D3, 0x7504, 0xF859, 0x7A1C, 0x60D2, 0xF759, 0x4008, 0xD30E, 0xF658, 0x058E, 0x2A56, 0xFAEB,
	0xFAFB, 0xFA6B, 0xFA7B, 0xFA8B, 0x2A36, 0x0A83, 0xEE00, 0x7A20, 0xE004, 0x67A3, 0xF9F6, 0x66B3,
	0xF6FC, 0xF8CC, 0xF7EC, 0xB05F, 0x65D3, 0xA01F, 0x6A03, 0x0000, 0x4ECC, 0x8C34, 0x0000, 0xE000,
	0x0000, 0xF000, 0x4EC8, 0x8C34, 0x2EE8, 0x8913, 0x64D3, 0x7404, 0xF549, 0x7A1C, 0x60D2, 0xF649,
	0x4008, 0xD324, 0xF448, 0x048E, 0x2A46, 0xFAEB, 0xFAFB, 0xFA4B, 0xFA6B, 0xFA5B, 0x2A36, 0x0A83,
	0xEE00, 0x7A20, 0x6293, 0x7206, 0x0283, 0xF4FC, 0x64D3, 0xFFCC, 0xE004, 0x4C10, 0x6DB3, 0xFD4D,
	0xF5EC, 0x8D02, 0xFEF6, 0xAF55, 0x0009, 0x2EE8, 0x8914, 0x64B3, 0x7404, 0xF549, 0x7A1C, 0x60B2,
	0xF649, 0x4008, 0xD311, 0xF448, 0x048E, 0xE004, 0x2A46, 0xF3F6, 0xFA3B, 0xFACB, 0xFA4B, 0xFA6B,
	0xFA5B, 0x2A36, 0x0A83, 0x7A20, 0x52F3, 0x72FF, 0x2228, 0x8D02, 0x1F23, 0xAF0B, 0x0009, 0x60A3,
	0x7F10, 0x4F26, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6,
	0x000B, 0x6EF6, 0x0000, 0xF000, 0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x90AD, 0x2F96, 0x2F86,
	0x3F0C, 0x9EAA, 0xE004, 0xEA03, 0x3EFC, 0x6DE3, 0x2D42, 0xFD47, 0xE008, 0x64D3, 0xFD57, 0xE004,
	0x6CD3, 0x740C, 0x2452, 0xE500, 0xF467, 0xE008, 0xF477, 0x64D3, 0xE004, 0x6953, 0x7418, 0x2462,
	0x6653, 0xF487, 0xE008, 0x6543, 0xF497, 0x6452, 0xF99D, 0x6442, 0x6BC2, 0x6BB2, 0x63B3, 0x234A,
	0x2338, 0x8975, 0x6152, 0xE010, 0x6E63, 0x4E00, 0x6363, 0x6D93, 0x3E3C, 0x6393, 0x2F12, 0x62F3,
	0x68C2, 0x4E08, 0xF416, 0x61F3, 0xF386, 0x7104, 0xF24C, 0xE01C, 0xF231, 0x4E00, 0x4D00, 0x3D3C,
	0x63F2, 0x4D08, 0xF423, 0x7264, 0x4D00, 0xF536, 0x3E2C, 0x3D1C, 0x7E18, 0x7D18, 0xF386, 0xE004,
	0xF04C, 0x7601, 0xF351, 0xF25C, 0xF656, 0x7901, 0xF59C, 0xF23E, 0xF3C6, 0xE008, 0xF361, 0xF756,
	0xF523, 0xF26C, 0xF23E, 0xF3C6, 0xE014, 0xF371, 0xF836, 0xD329, 0xF62C, 0xF27C, 0xF23E, 0xF386,
	0xF381, 0xF72C, 0xF28C, 0xF23E, 0xF038, 0xF202, 0x61F2, 0xE018, 0xF386, 0x730C, 0xFA16, 0xD222,
	0xF3A1, 0xF05C, 0xF828, 0x6243, 0xD120, 0x4208, 0xF82E, 0xF04C, 0xF2AC, 0xF23E, 0xF018, 0xF438,
	0xFE8B, 0xF202, 0xF05C, 0xF42E, 0xFE4B, 0xFE0B, 0xFE6B, 0xFE7B, 0xFD8B, 0xFD4B, 0xFD0B, 0xFD6B,
	0xFD7B, 0x2F22, 0xD816, 0x2448, 0x65D3, 0x8D09, 0x75FC, 0x328C, 0x63B3, 0x6022, 0x4308, 0x2E06,
	0xD011, 0x023E, 0xA008, 0x2522, 0x60B3, 0x4008, 0x038E, 0xD00E, 0x2E36, 0x62F2, 0x032E, 0x2532,
	0x65C2, 0x2BB8, 0x8D16, 0x7504, 0x6463, 0x4400, 0x6363, 0x343C, 0x62F3, 0x4408, 0x7264, 0x4400,
	0x342C, 0x7418, 0xA015, 0x7601, 0xFF18, 0x00C4, 0x4E8C, 0x8C34, 0x4E94, 0x8C34, 0x4E90, 0x8C34,
	0x4EC8, 0x8C34, 0x6493, 0x4400, 0x6393, 0x343C, 0x62F3, 0x4408, 0x7204, 0x4400, 0x342C, 0x7901,
	0x7418, 0xF359, 0xE004, 0x63B3, 0x4308, 0xF43B, 0x4A10, 0xF359, 0xF43B, 0xF358, 0x65C3, 0xF43B,
	0xF3C6, 0xE008, 0xF43B, 0xF3C6, 0xD055, 0xF43B, 0x023E, 0x2426, 0x64B3, 0x8D02, 0x7C0C, 0xAF47,
	0x0009, 0x64F3, 0x7464, 0xF349, 0x771C, 0xDE50, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349,
	0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x27E6, 0x0783, 0x64F3, 0x747C, 0xF349, 0x773C, 0xF73B,
	0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x27E6, 0x0783,
	0x6063, 0x8803, 0x8D12, 0x7720, 0x9477, 0x771C, 0x34FC, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349,
	0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x27E6, 0x0783, 0x7720, 0x9466, 0x771C,
	0xD535, 0x34FC, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B,
	0xF348, 0xF73B, 0x2756, 0x0783, 0x64F3, 0x7404, 0xF349, 0x773C, 0xF73B, 0xF349, 0xF73B, 0xF349,
	0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x27E6, 0x0783, 0x64F3, 0x741C, 0xF349,
	0x773C, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B,
	0x27E6, 0x0783, 0x6093, 0x8803, 0x8D12, 0x7720, 0x64F3, 0x744C, 0xF349, 0x771C, 0xF73B, 0xF349,
	0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x27E6, 0x0783, 0x7720,
	0x64F3, 0x7434, 0xF349, 0x771C, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349,
	0xF73B, 0xF348, 0xF73B, 0x2756, 0x0783, 0x910C, 0x7720, 0x6073, 0x3F1C, 0x68F6, 0x69F6, 0x6AF6,
	0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x00AC, 0x0094, 0x00E8, 0x4EC8, 0x8C34, 0x0000, 0xE000,
	0x0000, 0xF000
};
/* 0x8C2956E0 to 0x8C2957A0: the cel-shaded vertices */
static const u16 gt_celv_code[96] =
{
	0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0x2F86, 0x2F96, 0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C,
	0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC,
	0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533, 0xFE02, 0x7518,
	0xF849, 0xF949, 0xFA49, 0xFB49, 0xE801, 0xE900, 0x0583, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D,
	0xF5FD, 0xF039, 0xF139, 0xF239, 0xF39D, 0xF3ED, 0xF09D, 0x7518, 0xF063, 0x0583, 0x7220, 0xF19D,
	0xF26B, 0xF615, 0xF25B, 0x8900, 0x7601, 0xF24B, 0xF592, 0xF2BC, 0xF482, 0xF1AC, 0xF25E, 0xF23B,
	0xF68D, 0xF20B, 0xF14E, 0xF22B, 0xF365, 0xF21B, 0x2286, 0x8900, 0x2292, 0x4110, 0x0793, 0x7720,
	0x0283, 0x8FD5, 0x7220, 0x69F6, 0x68F6, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063, 0x0009
};

#define GT_BACK  0x8C7F0000u   /* where a call returns to */
#define GT_STACK 0x8C7E0000u
#define GT_SQ    0xE1000000u   /* the store queues the strips go to */
#define GT_SENT_MAX 16384u
#define GT_CASES 60u
#define GT_ROUTINES 9
/* the memory compared: the first 8 MB, where the routines, their tables
 * and their stack are (and every address the trap reaches through
 * RAM_SIZE's mask but the upper half's, which no case uses) */
#define GT_SPAN  0x00800000u

typedef struct gt_cpu
{
	u32 r[16];
	float fr[16], xf[16];
	u32 fpul, macl, mach, pr, pc, fpscr, old_fpscr;
	int t;
} gt_cpu_t;

/* a side's store queues and what it sent */
typedef struct gt_sq
{
	u8 q[64];
	u32 at[GT_SENT_MAX];
	u32 block[GT_SENT_MAX][8];
	u32 n;
} gt_sq_t;
static gt_sq_t gt_sq_a, gt_sq_b, *gt_sq_now;
static unsigned long gt_ran;   /* instructions the SH4 ran */
static u8 *gt_other, *gt_kept;  /* the memory after the routine; before */

static u8 *gt_q(void) { return gt_sq_now->q; }
static void gt_send(u32 a)
{
	gt_sq_t *s = gt_sq_now;

	if (s->n < GT_SENT_MAX)
	{
		s->at[s->n] = a;
		memcpy(s->block[s->n], &s->q[a & 32u], 32);
	}
	s->n++;
}

static float gt_f(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 gt_u(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static float gt_nan(float f)
{
#if HOST_CPU != CPU_ARM && HOST_CPU != CPU_ARM64
	if (f != f)
		f = gt_f(0x7FC00000u);
#endif
	return f;
}
static u32 gt_rd(u32 a, unsigned size)
{
	return size == 1 ? _vmem_ReadMem8(a) : size == 2 ? _vmem_ReadMem16(a) : _vmem_ReadMem32(a);
}
static void gt_wr(u32 a, u32 v, unsigned size)
{
	if ((a >> 26) == 0x38u)
	{
		u32 i;

		for (i = 0; i < size; i++)
			gt_sq_now->q[(a + i) & 63u] = (u8)(v >> (8 * i));
	}
	else if (size == 1)
		_vmem_WriteMem8(a, (u8)v);
	else if (size == 2)
		_vmem_WriteMem16(a, (u16)v);
	else
		_vmem_WriteMem32(a, v);
}
static u32 gt_shift(u32 n, u32 m, int arith)
{
	if (!(m & 0x80000000u))
		return n << (m & 31u);
	if (!(m & 31u))
		return arith ? (u32)((s32)n >> 31) : 0;
	return arith ? (u32)((s32)n >> ((~m & 31u) + 1)) : n >> ((~m & 31u) + 1);
}

/* a pair's two words, FRn's (n even) or XDn's (n odd), as fmov moves them */
static float *gt_pair(gt_cpu_t *c, unsigned n)
{
	return (n & 1) ? &c->xf[n & 14] : &c->fr[n & 14];
}
static void gt_wpair(gt_cpu_t *c, u32 a, unsigned m)
{
	const float *p = gt_pair(c, m);

	gt_wr(a, gt_u(p[0]), 4);
	gt_wr(a + 4, gt_u(p[1]), 4);
}
static void gt_rpair(gt_cpu_t *c, u32 a, unsigned n)
{
	float *p = gt_pair(c, n);

	p[0] = gt_f(gt_rd(a, 4));
	p[1] = gt_f(gt_rd(a + 4, 4));
}

/* One instruction, not a branch: 0 for one the test does not know */
static int gt_op(gt_cpu_t *c, u32 pc, u16 op)
{
	const unsigned hi = op >> 12, n = (op >> 8) & 15, m = (op >> 4) & 15, lo = op & 15;
	const int sz = (c->fpscr & 0x00100000u) != 0;
	u32 *r = c->r;
	float *fr = c->fr;

	gt_ran++;
	switch (hi)
	{
	case 0x0:
		if (op == 0x0009) return 1;
		if (lo == 3 && m == 0xC) { gt_wr(r[n], r[0], 4); return 1; }          /* movca.l */
		if (lo == 3 && m == 9) return 1;                                      /* ocbi */
		if (lo == 3 && m == 8)                                                /* pref */
		{
			if ((r[n] >> 26) == 0x38u)
				gt_send(r[n]);
			return 1;
		}
		if (lo == 7) { c->macl = r[n] * r[m]; return 1; }                     /* mul.l */
		if (lo == 0xA && m == 1) { r[n] = c->macl; return 1; }
		if (lo == 0xA && m == 5) { r[n] = c->fpul; return 1; }
		if (lo == 4) { gt_wr(r[0] + r[n], r[m], 1); return 1; }
		if (lo == 5) { gt_wr(r[0] + r[n], r[m], 2); return 1; }
		if (lo == 6) { gt_wr(r[0] + r[n], r[m], 4); return 1; }
		if (lo == 0xC) { r[n] = (u32)(s32)(s8)gt_rd(r[0] + r[m], 1); return 1; }
		if (lo == 0xD) { r[n] = (u32)(s32)(s16)gt_rd(r[0] + r[m], 2); return 1; }
		if (lo == 0xE) { r[n] = gt_rd(r[0] + r[m], 4); return 1; }
		if (op == 0x0008) { c->t = 0; return 1; }
		if (lo == 9 && m == 2) { r[n] = (u32)c->t; return 1; }                /* movt */
		return 0;
	case 0x1: gt_wr(r[n] + lo * 4u, r[m], 4); return 1;
	case 0x2:
		switch (lo)
		{
		case 0: gt_wr(r[n], r[m], 1); return 1;
		case 1: gt_wr(r[n], r[m], 2); return 1;
		case 2: gt_wr(r[n], r[m], 4); return 1;
		case 4: gt_wr(r[n] - 1, r[m], 1); r[n] -= 1; return 1;
		case 5: gt_wr(r[n] - 2, r[m], 2); r[n] -= 2; return 1;
		case 6: gt_wr(r[n] - 4, r[m], 4); r[n] -= 4; return 1;
		case 8: c->t = (r[n] & r[m]) == 0; return 1;
		case 9: r[n] &= r[m]; return 1;
		case 0xA: r[n] ^= r[m]; return 1;
		case 0xB: r[n] |= r[m]; return 1;
		case 0xE: c->macl = (r[n] & 0xFFFFu) * (r[m] & 0xFFFFu); return 1;
		}
		return 0;
	case 0x3:
		switch (lo)
		{
		case 0: c->t = r[n] == r[m]; return 1;
		case 2: c->t = r[n] >= r[m]; return 1;
		case 3: c->t = (s32)r[n] >= (s32)r[m]; return 1;
		case 6: c->t = r[n] > r[m]; return 1;
		case 7: c->t = (s32)r[n] > (s32)r[m]; return 1;
		case 8: r[n] -= r[m]; return 1;
		case 0xC: r[n] += r[m]; return 1;
		}
		return 0;
	case 0x4:
		if (lo == 0xC) { r[n] = gt_shift(r[n], r[m], 1); return 1; }
		if (lo == 0xD) { r[n] = gt_shift(r[n], r[m], 0); return 1; }
		switch (op & 0xFF)
		{
		case 0x00: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x01: c->t = r[n] & 1; r[n] >>= 1; return 1;
		case 0x08: r[n] <<= 2; return 1;
		case 0x09: r[n] >>= 2; return 1;
		case 0x10: c->t = --r[n] == 0; return 1;
		case 0x11: c->t = (s32)r[n] >= 0; return 1;
		case 0x15: c->t = (s32)r[n] > 0; return 1;
		case 0x18: r[n] <<= 8; return 1;
		case 0x19: r[n] >>= 8; return 1;
		case 0x20: c->t = r[n] >> 31; r[n] <<= 1; return 1;
		case 0x21: c->t = r[n] & 1; r[n] = (u32)((s32)r[n] >> 1); return 1;
		case 0x22: gt_wr(r[n] - 4, c->pr, 4); r[n] -= 4; return 1;
		case 0x26: c->pr = gt_rd(r[n], 4); r[n] += 4; return 1;
		case 0x28: r[n] <<= 16; return 1;
		case 0x29: r[n] >>= 16; return 1;
		case 0x5A: c->fpul = r[n]; return 1;
		}
		return 0;
	case 0x5: r[n] = gt_rd(r[m] + lo * 4u, 4); return 1;
	case 0x6:
		switch (lo)
		{
		case 0: r[n] = (u32)(s32)(s8)gt_rd(r[m], 1); return 1;
		case 1: r[n] = (u32)(s32)(s16)gt_rd(r[m], 2); return 1;
		case 2: r[n] = gt_rd(r[m], 4); return 1;
		case 3: r[n] = r[m]; return 1;
		case 4: { const u32 v = (u32)(s32)(s8)gt_rd(r[m], 1); if (n != m) r[m] += 1; r[n] = v; return 1; }
		case 5: { const u32 v = (u32)(s32)(s16)gt_rd(r[m], 2); if (n != m) r[m] += 2; r[n] = v; return 1; }
		case 6: { const u32 v = gt_rd(r[m], 4); if (n != m) r[m] += 4; r[n] = v; return 1; }
		case 7: r[n] = ~r[m]; return 1;
		case 0xB: r[n] = 0u - r[m]; return 1;
		case 0xC: r[n] = r[m] & 0xFFu; return 1;
		case 0xD: r[n] = r[m] & 0xFFFFu; return 1;
		case 0xE: r[n] = (u32)(s32)(s8)r[m]; return 1;
		case 0xF: r[n] = (u32)(s32)(s16)r[m]; return 1;
		}
		return 0;
	case 0x7: r[n] += (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0x8:
		if (n == 4) { r[0] = (u32)(s32)(s8)gt_rd(r[m] + lo, 1); return 1; }
		if (n == 5) { r[0] = (u32)(s32)(s16)gt_rd(r[m] + lo * 2u, 2); return 1; }
		if (n == 8) { c->t = r[0] == (u32)(s32)(s8)(op & 0xFF); return 1; }
		return 0;
	case 0x9: r[n] = (u32)(s32)(s16)gt_rd(pc + 4 + (op & 0xFFu) * 2, 2); return 1;
	case 0xC:
		if (n == 7) { r[0] = ((pc & ~3u) + 4) + (op & 0xFFu) * 4; return 1; }
		if (n == 8) { c->t = (r[0] & op & 0xFFu) == 0; return 1; }
		if (n == 9) { r[0] &= op & 0xFFu; return 1; }
		if (n == 0xA) { r[0] ^= op & 0xFFu; return 1; }
		if (n == 0xB) { r[0] |= op & 0xFFu; return 1; }
		return 0;
	case 0xD: r[n] = gt_rd(((pc & ~3u) + 4) + (op & 0xFFu) * 4, 4); return 1;
	case 0xE: r[n] = (u32)(s32)(s8)(op & 0xFF); return 1;
	case 0xF:
		if (c->fpscr & 0x00080000u)
			return 0;  /* the test's SH4 knows single precision only */
		switch (lo)
		{
		case 0: fr[n] = gt_nan(fr[n] + fr[m]); return 1;
		case 1: fr[n] = gt_nan(fr[n] - fr[m]); return 1;
		case 2: fr[n] = gt_nan(fr[n] * fr[m]); return 1;
		case 3: fr[n] = gt_nan(fr[n] / fr[m]); return 1;
		case 4: c->t = fr[n] == fr[m]; return 1;
		case 5: c->t = fr[n] > fr[m]; return 1;
		case 6:
			if (sz) gt_rpair(c, r[0] + r[m], n);
			else fr[n] = gt_f(gt_rd(r[0] + r[m], 4));
			return 1;
		case 7:
			if (sz) gt_wpair(c, r[0] + r[n], m);
			else gt_wr(r[0] + r[n], gt_u(fr[m]), 4);
			return 1;
		case 8:
			if (sz) gt_rpair(c, r[m], n);
			else fr[n] = gt_f(gt_rd(r[m], 4));
			return 1;
		case 9:
			if (sz) { gt_rpair(c, r[m], n); r[m] += 8; }
			else { fr[n] = gt_f(gt_rd(r[m], 4)); r[m] += 4; }
			return 1;
		case 0xA:
			if (sz) gt_wpair(c, r[n], m);
			else gt_wr(r[n], gt_u(fr[m]), 4);
			return 1;
		case 0xB:
			if (sz) { gt_wpair(c, r[n] - 8, m); r[n] -= 8; }
			else { gt_wr(r[n] - 4, gt_u(fr[m]), 4); r[n] -= 4; }
			return 1;
		case 0xC:
			if (sz)
			{
				float *d = gt_pair(c, n);
				const float *s = gt_pair(c, m);
				float t0 = s[0], t1 = s[1];

				d[0] = t0;
				d[1] = t1;
			}
			else
				fr[n] = fr[m];
			return 1;
		case 0xE:
			fr[n] = gt_nan(sh4_fmac(fr[0], fr[m], fr[n], (c->fpscr & 3u) == 1));
			return 1;
		case 0xD:
			switch (m)
			{
			case 0: fr[n] = gt_f(c->fpul); return 1;
			case 1: c->fpul = gt_u(fr[n]); return 1;
			case 2: fr[n] = (float)(s32)c->fpul; return 1;
			case 3:
			{
				const float f = fr[n];

				c->fpul = f != f ? 0x80000000u : f >= 2147483648.0f ? 0x7FFFFFFFu
					: f <= -2147483648.0f ? 0x80000000u : (u32)(s32)f;
				return 1;
			}
			case 4: fr[n] = gt_f(gt_u(fr[n]) ^ 0x80000000u); return 1;
			case 5: fr[n] = gt_f(gt_u(fr[n]) & 0x7FFFFFFFu); return 1;
			case 8: fr[n] = 0.0f; return 1;
			case 9: fr[n] = 1.0f; return 1;
			case 0xE:
			{
				/* fipr fvm,fvn: in doubles, the products summed in turn */
				const unsigned a = n & 0xC, b = (n & 3) << 2;
				double s = (double)fr[a] * fr[b];

				s += (double)fr[a + 1] * fr[b + 1];
				s += (double)fr[a + 2] * fr[b + 2];
				s += (double)fr[a + 3] * fr[b + 3];
				fr[a + 3] = gt_nan((float)s);
				return 1;
			}
			case 0xF:
				if (n == 0xB)
				{
					float t[16];

					memcpy(t, c->fr, sizeof(t));
					memcpy(c->fr, c->xf, sizeof(t));
					memcpy(c->xf, t, sizeof(t));
					c->fpscr ^= 0x00200000u;
					c->old_fpscr = c->fpscr;
					return 1;
				}
				if (n == 3)
				{
					c->fpscr ^= 0x00100000u;
					return 1;
				}
				if ((n & 3) == 1)
				{
					/* ftrv xmtrx,fv: in doubles, the products summed in turn */
					const unsigned b = n & 0xC;
					double s[4];
					unsigned i;

					for (i = 0; i < 4; i++)
						s[i] = (double)c->xf[i] * fr[b] + (double)c->xf[4 + i] * fr[b + 1]
							+ (double)c->xf[8 + i] * fr[b + 2] + (double)c->xf[12 + i] * fr[b + 3];
					for (i = 0; i < 4; i++)
						fr[b + i] = gt_nan((float)s[i]);
					return 1;
				}
			}
		}
		return 0;
	}
	return 0;
}

/* The SH4 from c->pc until it returns to GT_BACK: whether it got there */
static int gt_sh4(gt_cpu_t *c)
{
	unsigned long n;

	for (n = 0; n < 50000000ul && c->pc != GT_BACK; n++)
	{
		const u32 pc = c->pc;
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned hi = op >> 12;
		u32 to;
		int delayed = 1;

		if (hi == 0x8 && ((op >> 8) & 15) >= 9 && ((op >> 8) & 15) != 0xA && ((op >> 8) & 15) != 0xC
				&& ((op >> 8) & 15) != 0xE)
		{
			/* bt, bf, bt/s, bf/s */
			const unsigned k = (op >> 8) & 15;
			const int taken = (k == 9 || k == 0xD) ? c->t : !c->t;

			gt_ran++;
			delayed = k == 0xD || k == 0xF;
			to = taken ? pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2) : pc + (delayed ? 4u : 2u);
		}
		else if (hi == 0xA || hi == 0xB)
		{
			s32 d = op & 0xFFF;

			if (d & 0x800)
				d -= 0x1000;
			gt_ran++;
			to = pc + 4 + (u32)(d * 2);
			if (hi == 0xB)
				c->pr = pc + 4;
		}
		else if (op == 0x000B)
		{
			gt_ran++;
			to = c->pr;
		}
		else if ((op & 0xF0FFu) == 0x400Bu)
		{
			gt_ran++;
			to = c->r[(op >> 8) & 15];
			c->pr = pc + 4;
		}
		else
		{
			if (!gt_op(c, pc, op))
			{
				printf("FAIL: the test's SH4 does not know %04X at %08X\n", op, pc);
				fails++;
				return 0;
			}
			c->pc = pc + 2;
			continue;
		}
		if (delayed && !gt_op(c, pc + 2, _vmem_ReadMem16(pc + 2)))
		{
			printf("FAIL: the test's SH4 does not know the slot %04X at %08X\n", _vmem_ReadMem16(pc + 2), pc + 2);
			fails++;
			return 0;
		}
		c->pc = to;
	}
	return c->pc == GT_BACK;
}

static void gt_to_x(const gt_cpu_t *c, Sh4Context *x)
{
	memset(x, 0, sizeof(*x));
	memcpy(x->r, c->r, sizeof(c->r));
	memcpy(&x->xffr[0], c->xf, sizeof(c->xf));
	memcpy(&x->xffr[16], c->fr, sizeof(c->fr));
	x->fpul = c->fpul;
	x->mac.l = c->macl;
	x->mac.h = c->mach;
	x->pr = c->pr;
	x->pc = c->pc;
	x->sr.T = (u32)c->t;
	x->fpscr.full = c->fpscr;
	x->old_fpscr.full = c->old_fpscr;
}

static void gt_from_x(gt_cpu_t *c, const Sh4Context *x)
{
	memcpy(c->r, x->r, sizeof(c->r));
	memcpy(c->xf, &x->xffr[0], sizeof(c->xf));
	memcpy(c->fr, &x->xffr[16], sizeof(c->fr));
	c->fpul = x->fpul;
	c->macl = x->mac.l;
	c->mach = x->mac.h;
	c->pr = x->pr;
	c->pc = x->pc;
	c->t = (int)x->sr.T;
	c->fpscr = x->fpscr.full;
	c->old_fpscr = x->old_fpscr.full;
}

/* the ways a test breaks the trap's result, to see it found */
enum { GT_WHOLE, GT_BREAK_REG, GT_BREAK_FR, GT_BREAK_BYTE, GT_BREAK_T, GT_BREAK_FPUL, GT_BREAK_SENT, GT_BREAKS };
static unsigned long gt_calls[GT_ROUTINES], gt_fell[GT_ROUTINES], gt_instr[GT_ROUTINES], gt_sends[GT_ROUTINES];
static u32 gt_touch;   /* a byte a call writes, for GT_BREAK_BYTE */

/* The routine at pc and the trap, from the same memory and registers (c):
 * 1 the same after, 0 not. took: whether the trap did it at once. */
static int gt_same(const gt_cpu_t *c0, u32 pc, int k, int brk, int *took)
{
	gt_cpu_t a = *c0, b;
	Sh4Context x;
	unsigned long before = gt_ran;
	u32 i;
	int ok = 1;

	memcpy(gt_kept, mem, GT_SPAN);
	/* the routine */
	gt_sq_a.n = 0;
	memset(gt_sq_a.q, 0x5A, 64);
	gt_sq_now = &gt_sq_a;
	if (!gt_sh4(&a))
	{
		printf("FAIL: %08X did not return\n", pc);
		fails++;
		return 0;
	}
	gt_instr[k] += gt_ran - before;
	gt_sends[k] += gt_sq_a.n;
	memcpy(gt_other, mem, GT_SPAN);
	memcpy(mem, gt_kept, GT_SPAN);
	/* the trap, and the routine on from where it leaves it */
	gt_sq_b.n = 0;
	memset(gt_sq_b.q, 0x5A, 64);
	gt_sq_now = &gt_sq_b;
	gt_to_x(c0, &x);
	CHECK(pdc_patch_title_jgr.trap(0, pc, &x) == 1);
	*took = x.pc == GT_BACK;
	gt_from_x(&b, &x);
	if (!*took && !gt_sh4(&b))
	{
		printf("FAIL: %08X did not return after the trap\n", pc);
		fails++;
		memcpy(mem, gt_kept, GT_SPAN);
		return 0;
	}
	switch (brk)
	{
		case GT_BREAK_REG:  b.r[(unsigned)k % 8] ^= 1; break;
		case GT_BREAK_FR:   b.fr[3] = gt_f(gt_u(b.fr[3]) ^ 1); break;
		case GT_BREAK_BYTE: *at(gt_touch) ^= 1; break;
		case GT_BREAK_T:    b.t = !b.t; break;
		case GT_BREAK_FPUL: b.fpul ^= 0x100; break;
		case GT_BREAK_SENT: if (gt_sq_b.n) gt_sq_b.block[gt_sq_b.n / 2][3] ^= 1; else gt_sq_b.n++; break;
	}
	if (memcmp(a.r, b.r, sizeof(a.r)) || memcmp(a.fr, b.fr, sizeof(a.fr)) || memcmp(a.xf, b.xf, sizeof(a.xf))
			|| a.fpul != b.fpul || a.macl != b.macl || a.mach != b.mach || a.pr != b.pr || a.t != b.t
			|| a.fpscr != b.fpscr || a.old_fpscr != b.old_fpscr)
		ok = 0;
	if (memcmp(gt_other, mem, GT_SPAN))
		ok = 0;
	if (memcmp(gt_sq_a.q, gt_sq_b.q, 64) || gt_sq_a.n != gt_sq_b.n)
		ok = 0;
	for (i = 0; ok && i < gt_sq_a.n && i < GT_SENT_MAX; i++)
		if (gt_sq_a.at[i] != gt_sq_b.at[i] || memcmp(gt_sq_a.block[i], gt_sq_b.block[i], 32))
			ok = 0;
	if (!ok && brk == GT_WHOLE)
	{
		for (i = 0; i < 16; i++)
			if (a.r[i] != b.r[i])
				printf("  r%u %08X, the trap's %08X\n", i, a.r[i], b.r[i]);
		for (i = 0; i < 16; i++)
			if (gt_u(a.fr[i]) != gt_u(b.fr[i]) || gt_u(a.xf[i]) != gt_u(b.xf[i]))
				printf("  fr%u/xf%u %08X %08X, the trap's %08X %08X\n", i, i, gt_u(a.fr[i]), gt_u(a.xf[i]),
						gt_u(b.fr[i]), gt_u(b.xf[i]));
		printf("  fpul %08X macl %08X T %d fpscr %08X, the trap's %08X %08X %d %08X; sent %u, %u\n", a.fpul,
				a.macl, a.t, a.fpscr, b.fpul, b.macl, b.t, b.fpscr, gt_sq_a.n, gt_sq_b.n);
		for (i = 0; i < GT_SPAN && gt_other[i] == mem[i]; i++)
			;
		if (i < GT_SPAN)
			printf("  memory at %08X: %02X, the trap's %02X\n", 0x8C000000u + i, gt_other[i], mem[i]);
	}
	memcpy(mem, gt_kept, GT_SPAN);
	return ok;
}

static u32 gt_seed;
static u32 gt_rnd(void)
{
	gt_seed = gt_seed * 1664525u + 1013904223u;
	return gt_seed >> 8;
}
/* a float, now and then one of the odd ones */
static float gt_float(float range)
{
	const u32 k = gt_rnd() % 64;

	switch (k)
	{
		case 0: return 0.0f;
		case 1: return gt_f(0x80000000u);
		case 2: return gt_f(0x7F800000u);
		case 3: return gt_f(0xFF800000u);
		case 4: return gt_f(0x7FC00000u | (gt_rnd() & 0xFFu));
		case 5: return gt_f(0x00000001u + (gt_rnd() & 0x7FFFFu));
		case 6: return gt_f(0x7F000000u | (gt_rnd() & 0x7FFFFFu));
	}
	return ((float)(gt_rnd() % 200001u) / 100000.0f - 1.0f) * range;
}
static void gt_putf(u32 a, float f) { wr(a, gt_u(f)); }

static void gt_cpu(gt_cpu_t *c, u32 pc)
{
	u32 i;

	memset(c, 0, sizeof(*c));
	for (i = 0; i < 16; i++)
	{
		c->r[i] = gt_rnd() | gt_rnd() << 24;
		c->fr[i] = gt_float(4.0f);
		c->xf[i] = gt_float(2.0f);
	}
	c->r[15] = GT_STACK;
	c->pr = GT_BACK;
	c->pc = pc;
	c->fpul = gt_rnd();
	c->macl = gt_rnd();
	c->mach = gt_rnd();
	c->t = (int)(gt_rnd() & 1);
	c->fpscr = 0x00040001u | (gt_rnd() % 4 == 0 ? 0x00200000u : 0);
	c->old_fpscr = c->fpscr;
}

#define GT_IN   0x8C600000u
#define GT_OUT  0x8C640000u
#define GT_TAB  0x8C700000u

static const u32 gt_pcs[GT_ROUTINES] = { 0, GT_CNK_V, GT_CNK_VN, GT_CNK_STRIP, GT_VOL_V, GT_VOL_TRI, GT_CEL_V,
	GT_CEL_STRIP, GT_CEL_FLAT };
static const char *gt_names[GT_ROUTINES] = { "", "chunk vertices", "lit chunk vertices", "chunk strips",
	"volume vertices", "volume triangles", "cel vertices", "cel strips", "cel strips of a colour" };

/* the strips of a call: each its count (its sign the winding) and its
 * vertices, an index and u and v each, and (extra) halfwords after each
 * past the second; indices into the table's n */
static u32 gt_strips(u32 p, u32 strips, u32 n, u32 extra, int neg)
{
	u32 s, v, e;

	for (s = 0; s < strips; s++)
	{
		const u32 k = 3 + gt_rnd() % 18;

		_vmem_WriteMem16(p, (u16)(gt_rnd() % 2 ? k : 0u - k));
		p += 2;
		for (v = 0; v < k; v++)
		{
			const u32 idx = gt_rnd() % n;

			_vmem_WriteMem16(p, (u16)(neg && gt_rnd() % 4 == 0 ? idx - n : idx));
			_vmem_WriteMem16(p + 2, (u16)gt_rnd());
			_vmem_WriteMem16(p + 4, (u16)gt_rnd());
			p += 6;
			for (e = 0; v >= 2 && e < extra; e++, p += 2)
				_vmem_WriteMem16(p, (u16)gt_rnd());
		}
	}
	return p;
}

/* the projection's and the transforms' parameters at GT_IN */
static void gt_params(u32 n, u32 src, u32 dst, int light)
{
	u32 i;

	for (i = 0; i < 13; i++)
		gt_putf(GT_IN + i * 4, gt_float(i < 3 ? 1.0f : 400.0f));
	if (light)
	{
		gt_putf(GT_IN + 12, gt_float(2.0f));
		gt_putf(GT_IN + 16, gt_float(0.5f));
	}
	wr(GT_IN + 20, n);
	wr(GT_IN + 24, src);
	wr(GT_IN + 28, gt_rnd());
	wr(GT_IN + 32, dst);
}

/* the vertices' table: n of them, (size) bytes each, the z in view
 * mostly in front */
static void gt_table(u32 base, u32 n, u32 size, int cel)
{
	u32 i, w;

	for (i = 0; i < n; i++)
		for (w = 0; w < size / 4; w++)
		{
			const u32 a = base + i * size + w * 4;

			if (cel && w == 0)
				wr(a, gt_rnd() % 2);
			else if (w == (cel ? 3u : 2u))
				gt_putf(a, gt_rnd() % 8 ? 0.001f + (float)(gt_rnd() % 1000) / 999.0f : gt_float(2.0f));
			else
				gt_putf(a, gt_float(cel && w == 4 ? 1.0f : 500.0f));
		}
}

static void gt_case(gt_cpu_t *c, int k)
{
	u32 n, i;

	gt_cpu(c, gt_pcs[k]);
	gt_touch = GT_STACK - 4;
	switch (k)
	{
	case 1: /* the chunk's vertices */
	case 2: /* lit */
	case 6: /* the cel-shaded vertices */
	{
		const u32 step = k == 1 ? 16u : 24u;

		n = 1 + gt_rnd() % 100;
		for (i = 0; i < n * step / 4; i++)
			gt_putf(GT_TAB + i * 4, gt_float(i % (step / 4) < 3 ? 300.0f : 1.0f));
		gt_params(n, GT_TAB, gt_rnd() % 4 ? GT_SQ + (gt_rnd() % 64) * 16 : GT_OUT, k != 1);
		c->r[4] = GT_IN;
		if (k == 1)
			gt_touch = GT_IN + 4;
		break;
	}
	case 4: /* a volume's vertices */
		n = 1 + gt_rnd() % 100;
		for (i = 0; i < n * 3; i++)
			gt_putf(GT_TAB + i * 4, gt_float(i % 3 == 2 && gt_rnd() % 4 ? 0.01f : 300.0f));
		wr(GT_IN, n);
		wr(GT_IN + 4, GT_TAB);
		wr(GT_IN + 8, gt_rnd());
		wr(GT_IN + 12, gt_rnd() % 4 ? GT_SQ + (gt_rnd() % 64) * 16 : GT_OUT);
		for (i = 0; i < 4; i++)
			gt_putf(GT_IN + 16 + i * 4, gt_float(400.0f));
		c->r[4] = GT_IN;
		gt_touch = GT_IN;
		break;
	case 5: /* a volume's triangles */
		n = 1 + gt_rnd() % 60;
		c->r[6] = n | (gt_rnd() % 4) << 14 | (gt_rnd() << 16);
		for (i = 0; i < n * 9 + 9; i++)
			_vmem_WriteMem16(GT_IN + i * 2, (u16)(gt_rnd() % 4 ? gt_rnd() % 200 : 0u - gt_rnd() % 50));
		gt_table(GT_TAB, 200, 16, 0);
		for (i = 0; i < 50 * 4; i++)
			gt_putf(GT_TAB - 50 * 16 + i * 4, gt_float(300.0f));
		wr(0x8C32E16Cu, gt_rnd());
		wr(0x8C32E170u, gt_rnd());
		wr(0x8C32EE88u, gt_rnd() | gt_rnd() << 24);
		c->r[4] = GT_IN;
		c->r[5] = GT_TAB;
		c->r[7] = GT_SQ + (gt_rnd() % 64) * 32;
		break;
	case 3: /* the chunk's strips */
	{
		const u32 strips = 1 + gt_rnd() % 8, extra = gt_rnd() % 4;

		c->r[6] = strips | extra << 14 | (gt_rnd() << 16);
		gt_strips(GT_IN, strips, 300, extra, 1);
		gt_table(GT_TAB, 300, 16, 0);
		for (i = 0; i < 100 * 4; i++)
			gt_putf(GT_TAB - 100 * 16 + i * 4, gt_float(300.0f));
		wr(0x8C32E16Cu, gt_rnd());
		wr(0x8C32E170u, gt_rnd());
		c->r[4] = GT_IN;
		c->r[5] = GT_TAB;
		c->r[7] = GT_SQ + (gt_rnd() % 64) * 32;
		c->fr[4] = gt_float(0.01f);
		gt_touch = 0x8C32E170u;
		break;
	}
	case 7: /* the cel-shaded strips */
	case 8: /* of a colour */
	{
		const u32 strips = 1 + gt_rnd() % 6;

		gt_strips(GT_IN, strips, 120, 0, 1);
		gt_table(GT_TAB - 120 * 32, 240, 32, 1);
		wr(0x8C344EC8u, gt_rnd() | gt_rnd() << 24);
		wr(0x8C344ECCu, gt_rnd() | gt_rnd() << 24);
		for (i = 0; i < 4; i++)
			gt_putf(0x8C344E8Cu + i * 4, gt_float(400.0f));
		c->r[4] = GT_IN;
		c->r[5] = GT_TAB;
		c->r[6] = strips;
		c->r[7] = GT_SQ + (gt_rnd() % 64) * 32;
		c->fr[4] = gt_float(0.01f);
		break;
	}
	}
}

/* the routines, as the game has them */
static void gt_code(void)
{
	u32 i;

	for (i = 0; i < sizeof(gt_strip_code) / 2; i++)
		_vmem_WriteMem16(0x8C23214Cu + i * 2, gt_strip_code[i]);
	for (i = 0; i < sizeof(gt_cnk_code) / 2; i++)
		_vmem_WriteMem16(0x8C2336BCu + i * 2, gt_cnk_code[i]);
	for (i = 0; i < sizeof(gt_vol_code) / 2; i++)
		_vmem_WriteMem16(0x8C235D1Cu + i * 2, gt_vol_code[i]);
	for (i = 0; i < sizeof(gt_last_code) / 2; i++)
		_vmem_WriteMem16(0x8C276384u + i * 2, gt_last_code[i]);
	for (i = 0; i < sizeof(gt_cel_code) / 2; i++)
		_vmem_WriteMem16(0x8C29436Cu + i * 2, gt_cel_code[i]);
	for (i = 0; i < sizeof(gt_celv_code) / 2; i++)
		_vmem_WriteMem16(0x8C2956E0u + i * 2, gt_celv_code[i]);
}

static void geo_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	gt_cpu_t c;
	int k, brk, took;
	u32 i, j;

	gt_other = (u8 *)malloc(GT_SPAN);
	gt_kept  = (u8 *)malloc(GT_SPAN);
	if (!gt_other || !gt_kept)
	{
		fails++;
		return;
	}
	memset(mem, 0, MEM_SIZE);
	program();
	pdc_patch_manager_start(0, 1);
	CHECK(pdc_patch_manager_code());
	pdc_patch_sq = gt_q;
	pdc_patch_sq_send = gt_send;
	gt_code();
	/* the table: the traps on, the routines' own first words off */
	{
		const pdc_patch_write_t *on, *off;
		size_t on_n = 0, off_n = 0, m;

		on  = title->code(1, &on_n);
		off = title->code(0, &off_n);
		CHECK(on && off && on_n == off_n);
		for (k = 1; k < GT_ROUTINES; k++)
		{
			int found = 0;

			for (m = 0; on && off && m < on_n; m++)
				if (on[m].address == gt_pcs[k])
				{
					found = 1;
					CHECK(on[m].bits == 16 && on[m].value == PDC_PATCH_TRAP);
					CHECK(off[m].address == gt_pcs[k] && off[m].value == _vmem_ReadMem16(gt_pcs[k]));
				}
			CHECK(found);
		}
	}
	for (k = 1; k < GT_ROUTINES; k++)
	{
		gt_seed = 0x6E0000u + (u32)k * 977u;
		for (i = 0; i < GT_CASES; i++)
		{
			gt_case(&c, k);
			if (!gt_same(&c, gt_pcs[k], k, GT_WHOLE, &took))
			{
				printf("FAIL: %s, case %u\n", gt_names[k], i);
				fails++;
			}
			gt_calls[k]++;
			gt_fell[k] += !took;
		}
		/* each way of breaking the trap's result is found */
		for (brk = GT_BREAK_REG; brk < GT_BREAKS; brk++)
		{
			if (brk == GT_BREAK_SENT && k != 3 && k != 5 && k != 7 && k != 8)
				continue;
			gt_seed = 0x6E1000u + (u32)k * 31u + (u32)brk;
			gt_case(&c, k);
			CHECK(!gt_same(&c, gt_pcs[k], k, brk, &took));
		}
		/* what the trap leaves to the game: the routine goes on from its
		 * first instruction done */
		for (j = 0; j < 5; j++)
		{
			Sh4Context x;

			gt_seed = 0x6E2000u + (u32)k * 7u + j;
			gt_case(&c, k);
			switch (j)
			{
				case 0: /* memory it does not take */
					if (k == 1 || k == 2 || k == 6)
						wr(GT_IN + 24, 0x0C700000u);
					else if (k == 4)
						wr(GT_IN + 4, 0xA5700000u);
					else
						c.r[5] = 0x8F700000u;
					break;
				case 1: /* a count of 0 */
					if (k == 1 || k == 2 || k == 6)
						wr(GT_IN + 20, 0);
					else if (k == 4)
						wr(GT_IN, 0);
					else if (k == 3 || k == 5)
						c.r[6] &= ~0x3FFFu;
					else
						c.r[6] = 0;
					break;
				case 2: /* the strips to main memory, not the store queues */
					if (k == 3 || k == 5 || k == 7 || k == 8)
						c.r[7] = GT_OUT;
					else if (k == 4)
						wr(GT_IN + 12, 0x0C640000u);
					else
						wr(GT_IN + 32, 0x0C640000u);
					break;
				case 3: /* a strip of two, a cel vertex neither lit nor unlit */
					if (k == 3 || k == 7 || k == 8)
						_vmem_WriteMem16(GT_IN, gt_rnd() % 2 ? 2 : 0xFFFEu);
					if (k == 7)
					{
						_vmem_WriteMem16(GT_IN, 3);
						_vmem_WriteMem16(GT_IN + 2, 5);
						wr(GT_TAB + 5 * 32u, 2);
					}
					if (k != 3 && k != 7 && k != 8)
						continue;
					break;
				case 4: /* the store queues not there (the MMU on) */
					pdc_patch_sq = NULL;
					if (k == 1 || k == 2 || k == 6)
						wr(GT_IN + 32, GT_SQ);
					else if (k == 4)
						wr(GT_IN + 12, GT_SQ);
					break;
			}
			gt_to_x(&c, &x);
			memcpy(gt_kept, mem, GT_SPAN);
			gt_sq_now = &gt_sq_b;
			CHECK(title->trap(0, gt_pcs[k], &x) == 1 && x.pc == gt_pcs[k] + 2);
			memcpy(mem, gt_kept, GT_SPAN);
			if (j == 4)
				pdc_patch_sq = gt_q;
			if (j == 1 || (j == 3 && k != 7) || j == 4)
				continue;   /* (the game's routine would count 2^32 down; the test's SH4 has its store queues) */
			if (!gt_same(&c, gt_pcs[k], k, GT_WHOLE, &took) || took)
			{
				printf("FAIL: %s, left to the game (%u)\n", gt_names[k], j);
				fails++;
			}
		}
		/* with pairs moved or double precision, the game's */
		{
			Sh4Context x;

			gt_case(&c, k);
			gt_to_x(&c, &x);
			x.fpscr.SZ = 1;
			memcpy(gt_kept, mem, GT_SPAN);
			CHECK(title->trap(0, gt_pcs[k], &x) == 1 && x.pc == gt_pcs[k] + 2);
			memcpy(mem, gt_kept, GT_SPAN);
		}
		printf("jgr_test: %s: %lu calls, %lu left to the game, the routine %lu instructions, %lu blocks sent\n",
				gt_names[k], gt_calls[k], gt_fell[k], gt_instr[k], gt_sends[k]);
	}
	/* off: the routine's first instruction, and on */
	pdc_patch_manager_start(0, 0);
	{
		Sh4Context x;

		gt_seed = 99;
		gt_case(&c, 2);
		gt_to_x(&c, &x);
		CHECK(title->trap(0, GT_CNK_VN, &x) == 1 && x.pc == GT_CNK_VN + 2 && x.r[15] == GT_STACK - 4
				&& rd(GT_STACK - 4) == gt_u(c.fr[15]));
		gt_case(&c, 5);
		gt_to_x(&c, &x);
		CHECK(title->trap(0, GT_VOL_TRI, &x) == 1 && x.pc == GT_VOL_TRI + 2 && x.r[15] == GT_STACK - 4
				&& rd(GT_STACK - 4) == c.r[14]);
	}
	pdc_patch_sq = NULL;
	pdc_patch_sq_send = NULL;
	free(gt_other);
	free(gt_kept);
}

/* (with the disc's boot file: the routines above are its own, loaded at
 * 0x8C010000; jgr_disc.sh) */
static int geo_boot(const char *path)
{
	static const struct { const u16 *code; size_t n; u32 at; } parts[] =
	{
		{ gt_strip_code, sizeof(gt_strip_code) / 2, 0x8C23214Cu },
		{ gt_cnk_code, sizeof(gt_cnk_code) / 2, 0x8C2336BCu },
		{ gt_vol_code, sizeof(gt_vol_code) / 2, 0x8C235D1Cu },
		{ gt_last_code, sizeof(gt_last_code) / 2, 0x8C276384u },
		{ gt_cel_code, sizeof(gt_cel_code) / 2, 0x8C29436Cu },
		{ gt_celv_code, sizeof(gt_celv_code) / 2, 0x8C2956E0u }
	};
	FILE *f = fopen(path, "rb");
	size_t p, i;
	int ok = f != NULL;

	for (p = 0; ok && p < sizeof(parts) / sizeof(parts[0]); p++)
	{
		if (fseek(f, (long)(parts[p].at - 0x8C010000u), SEEK_SET))
			ok = 0;
		for (i = 0; ok && i < parts[p].n; i++)
		{
			const int lo = fgetc(f), hi = fgetc(f);

			ok = lo != EOF && hi != EOF && (u16)(lo | hi << 8) == parts[p].code[i];
		}
	}
	if (f)
		fclose(f);
	printf("jgr_test boot: the models' routines %s the disc's\n", ok ? "are" : "are NOT");
	return ok ? 0 : 1;
}

#if HOST_CPU == CPU_ARM
/* The core runs the SH4 with the host's FPSCR.DN set (sh4_core_regs.c):
 * a NaN is the one default NaN */
static void host_default_nan(void)
{
	unsigned long v;
	__asm__ __volatile__ ("fmrx %0, fpscr" : "=r"(v));
	v |= 0x02000000;
	__asm__ __volatile__ ("fmxr fpscr, %0" : : "r"(v));
}
#else
static void host_default_nan(void) { }
#endif

int main(int argc, char **argv)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *on, *off, *idle, *own;
	size_t on_count = 0, off_count = 0, idle_count = 0, own_count = 0, i;
	static const unsigned rates[3] = { 60, 90, 120 };
	unsigned r;

	host_default_nan();
	mem = (u8 *)malloc(MEM_SIZE);
	if (!mem)
		return 1;
	memset(mem, 0, MEM_SIZE);
	memset(&ip_meta, ' ', sizeof(ip_meta));
	memcpy(ip_meta.product_number, title->product, strlen(title->product));
	memcpy(ip_meta.product_version, title->version, strlen(title->version));
	/* (the disc's boot file alone: jgr_disc.sh) */
	if (argc == 3 && !strcmp(argv[1], "boot"))
		return geo_boot(argv[2]);

	/* The title has what a title with a hook has to have */
	CHECK(title->vblank && title->trap && title->settle && title->loaded);

	/* The game's own words at the places of its program the tables write,
	 * as they are in the boot file (the turn's code goes where memory is
	 * empty) */
	off = title->fps_unlock(0, &off_count);
	CHECK(off != NULL);
	for (i = 0; off && i < off_count; i++)
		if (off[i].address < 0x8C008000u)
			CHECK(off[i].value == 0 && off[i].address >= CAVE && off[i].address < CTL);
	CHECK(find(off, off_count, ENTRY) && find(off, off_count, ENTRY)->value == 0x8C0B2828u);
	CHECK(find(off, off_count, 0x8C01433Cu) && find(off, off_count, 0x8C01433Cu)->value == 0x400Bu);
	CHECK(find(off, off_count, 0x8C223416u) && find(off, off_count, 0x8C223416u)->value == 0x4211u);
	CHECK(find(off, off_count, 0x8C014178u) && find(off, off_count, 0x8C014178u)->value == 0x8C289416u);
	CHECK(find(off, off_count, 0x8C0140D4u) && find(off, off_count, 0x8C0140D4u)->value == 0x0009u);
	for (r = 0; r < 3; r++)
	{
		on = title->fps_unlock(rates[r], &on_count);
		CHECK(on != NULL && on_count == off_count);
		/* every rate: the same code, the rate is the hook's */
		for (i = 0; on && off && i < on_count && i < off_count; i++)
			CHECK(on[i].address == off[i].address && on[i].bits == off[i].bits);
		/* the loop's call of its turn is a jump to it, the turn's code
		 * begins by keeping r8, and where it leaves is a trap */
		CHECK(on && find(on, on_count, ENTRY)->value == CAVE);
		CHECK(on && find(on, on_count, 0x8C01433Cu)->value == 0x402Bu);
		CHECK(on && (find(on, on_count, CAVE)->value & 0xFFFFu) == 0x2F86u);
		CHECK(on && (find(on, on_count, LEFT & ~3u)->value >> 16) == PDC_PATCH_TRAP);
		/* the display driver's count of vertical blanks to a picture always
		 * runs out: clrt where it compared */
		CHECK(on && find(on, on_count, 0x8C223416u)->value == 0x0008u);
		/* the loop's call of the pads' server goes through the turn's
		 * code, and the word after the call is changed with it (to one
		 * that does nothing either) for the recompiler's check */
		CHECK(on && find(on, on_count, 0x8C014178u)->value > LEFT
				&& find(on, on_count, 0x8C014178u)->value < CTL);
		CHECK(on && find(on, on_count, 0x8C0140D4u)->value == 0x6003u);
		CHECK(title->cpu_percent(rates[r]) == rates[r] * 25 / 6);
	}
	CHECK(title->cpu_percent(0) == 100);

	/* The idle loops: a sleep where each wait called the function that
	 * does nothing */
	CHECK(title->option_code && !strcmp(title->option_code, "patch_jgr_code_opt"));
	idle = title->idle_loops(1, &idle_count);
	own  = title->idle_loops(0, &own_count);
	CHECK(idle && own && idle_count == 2 && own_count == 2);
	for (i = 0; idle && own && i < 2; i++)
	{
		CHECK(idle[i].address == own[i].address && idle[i].bits == 16);
		CHECK(idle[i].value == 0x001Bu && own[i].value == 0x420Bu);
	}

	/* Before the game's program is in memory (the BIOS is at work there)
	 * the tables write nothing, at any setting */
	for (r = 0; r < 4; r++)
	{
		memset(mem, 0x5A, MEM_SIZE);
		pdc_patch_manager_start(r < 3 ? rates[r] : 0, 0);
		pdc_patch_manager_vblank();
		pdc_patch_manager_vblank();
		for (i = 0; off && i < off_count; i++)
			CHECK(*at(off[i].address) == 0x5A && *at(off[i].address + off[i].bits / 8 - 1) == 0x5A);
		CHECK(*at(CTL) == 0x5A && *at(TURNS) == 0x5A);
	}

	for (r = 0; r < 3; r++)
	{
		rate_check(rates[r]);
		state_check(rates[r]);
	}
	leave_check();
	v1_check();
	trap_check();
	for (r = 0; r < 3; r++)
		select_check(rates[r]);
	fixture_check();
	fixture2_check();
	fixture3_check();
	fixture4_check();
	fixture5_check();
	fixture6_check();
	gfx_check();
	wide_check();
	xram_check();
	xram_cache_check();
	reuse_check();
	edges_check();
	geo_check();

	if (fails)
	{
		printf("jgr_test: %d failed\n", fails);
		return 1;
	}
	printf("jgr_test: ok\n");
	return 0;
}
