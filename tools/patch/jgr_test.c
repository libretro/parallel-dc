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
#define TEXTS   (CTL + 48)
/* the routine every text of the game is drawn through */
#define PRINT   0x8C0C0D60u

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
	wr(0x8C232D64u, 0xFFDBFFEBu);
	wr(0x8C232F88u, 0x2FB62FC6u);
	wr(0x8C2335D8u, 0x67466346u);
	wr(0x8C233938u, 0x67466346u);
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
		if (own[i].bits == 32)
			wr(own[i].address, own[i].value);
		else
			_vmem_WriteMem16(own[i].address, (u16)own[i].value);
	/* (and where Fast I/O Enhancements writes) */
	own = pdc_patch_title_jgr.fast_io(0, &count);
	for (i = 0; own && i < count; i++)
		_vmem_WriteMem16(own[i].address, (u16)own[i].value);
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
		/* (in order of pc: the sites; the text's routine is a word of
		 * the title's own) */
		if (pc != PRINT)
		{
			CHECK(last < pc);
			last = pc;
		}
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

/* A camera's eye and its direction (the maintainer's state 94, the
 * title's opening: 0x8C41A670, at five steps in a row) through a cut.
 * At the cut y and z jump and x happens to go on (the other way, by
 * as much): x is as after the step with them, and so are all three at
 * the step after it, whose step before was the cut. Moved alone, x was
 * moved across the cut and then back while y and z stood: the camera
 * slid and came back. The step after that is moved whole. */
#define EYE 0x8C41A670u
static void fixture7_check(void)
{
	static const u32 at[5][6] =
	{
		{ 0xC39E2E74u, 0x42ED1717u, 0xC35E0E4Au, 0xBE619548u, 0x3DBF7045u, 0x3F788FC8u },
		{ 0xC39F3656u, 0x42ED80D1u, 0xC3600402u, 0xBE4D4CD2u, 0x3DB99B3Fu, 0x3F79BA0Fu },
		{ 0xC39D8AB5u, 0x43036967u, 0xC33351AFu, 0xBF2E7B79u, 0xBEAB6EC6u, 0xBF269133u },
		{ 0xC39E942Fu, 0x43039EB8u, 0xC3354A24u, 0xBF2E7533u, 0xBEAB82D3u, 0xBF26929Du },
		{ 0xC39F9CB6u, 0x4303D3D4u, 0xC3374151u, 0xBF2E70C7u, 0xBEAB90E7u, 0xBF26939Du }
	};
	unsigned k, p, w;

	memset(mem, 0, MEM_SIZE);
	program();
	CHECK(pdc_patch_manager_start(120, 0) == 120);
	CHECK(pdc_patch_manager_loaded() == 0);
	wr(DRAWS, 1);
	wr(TURN, 2);
	pdc_patch_manager_vblank();
	for (k = 0; k < 5; k++)
	{
		for (w = 0; w < 6; w++)
			wr(EYE + w * 4, at[k][w]);
		wr(STEPS, k + 1);
		for (p = 0; p < 4; p++)
		{
			wr(PHASE, p);
			wr(TURN, 2);
			pdc_patch_manager_vblank();
			if ((k == 2 || k == 3) && p < 3)
				for (w = 0; w < 3; w++)
					CHECK(rd(EYE + w * 4) == at[k][w]);
			if (k == 4 && p < 3)
				for (w = 0; w < 3; w++)
				{
					const float a = rdf(EYE + w * 4);
					float lo, hi;

					memcpy(&lo, &at[3][w], 4);
					memcpy(&hi, &at[4][w], 4);
					CHECK(lo < hi ? a > lo && a < hi : a < lo && a > hi);
				}
			put_back();
			for (w = 0; w < 6; w++)
				CHECK(rd(EYE + w * 4) == at[k][w]);
		}
	}
}

/* Text the logic draws (the maintainer's state 97, the garage's SAVE?
 * YES NO: the logic, not the drawing, draws it): it was in the render
 * after the step and in no other, and the pictures between two steps
 * were black three in four at 120. The routine every text goes through
 * notes the step when the logic calls it, and that step's renders after
 * the first are held (not shown, the picture before stays), its words
 * not moved. Text a draw makes notes nothing. */
static void text_check(unsigned fps)
{
	const unsigned turns = fps / 30;
	unsigned k, p;

	begin(fps);
	for (k = 0; k < 4; k++)
		step(fps, k, k >= 2);
	/* the logic of step 5 draws text */
	state(4);
	wr(TURN, 1);
	wr(DRAW, 0);
	wr(STEPS, 4);
	cpu.r[15] = 0x8C00F400u;
	cpu.pr    = 0x8C0152D0u;
	CHECK(trap_at(PRINT));
	CHECK(rd(TEXTS) == 5);
	CHECK(cpu.pc == PRINT + 2 && cpu.r[15] == 0x8C00F3FCu && rd(0x8C00F3FCu) == 0x8C0152D0u);
	wr(STEPS, 5);
	for (p = 0; p < turns; p++)
	{
		wr(PHASE, p);
		wr(TURN, 2);
		pdc_patch_manager_vblank();
		CHECK(rd(UNDO) == 0 && rd(UNDO2) == 0);
		CHECK(rdf(EVEN) == 1008.0f);
		CHECK(pdc_patch_manager_held() == (p != 0));
		/* (text a draw makes, and the draw's own word) */
		draw_begins(turns);
		cpu.r[15] = 0x8C00F400u;
		CHECK(trap_at(PRINT));
		CHECK(rd(TEXTS) == 5);
		cpu.r[7] = OWN;
		cpu.r[6] = rd(OWN) + 1;
		CHECK(trap_at(0x8C0D9444u));
		put_back();
	}
	/* the steps after it, whose logic draws none: moved and shown */
	for (k = 5; k < 7; k++)
	{
		step(fps, k, 1);
		for (p = 0; p < turns; p++)
		{
			wr(PHASE, p);
			CHECK(!pdc_patch_manager_held());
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
#define GFX_KOG 0x8C173440u
static const struct { u32 at, own, to; } gfx_car_sites[] =
{
	{0x8C0F876Au, 0x8903u, 0xA003u}, {0x8C0FC802u, 0x8903u, 0xA003u},
	{0x8C091FD4u, 0xD019u, 0xD017u}, {0x8C091FF4u, 0x6033u, 0xD00Fu}
};
static const struct { u32 at, own, to, b; int tex; } gfx_kog_sites[] =
{
	{0x8C04D514u, 0x8C27EED4u, GFX_KOG, 0x90u, 1}, {0x8C04D520u, 0x8C0C9E64u, GFX_KOG + 6u, 0x90u, 0},
	{0x8C057930u, 0x8C27EED4u, GFX_KOG + 12u, 0x9Cu, 1}, {0x8C05793Cu, 0x8C0C9E64u, GFX_KOG + 18u, 0x9Cu, 0},
	{0x8C04CED0u, 0x8C27EED4u, GFX_KOG + 0x5Cu, 0x98u, 1}, {0x8C04CEDCu, 0x8C0C9E64u, GFX_KOG + 0x62u, 0x98u, 0},
	{0x8C05A7BCu, 0x8C27EED4u, GFX_KOG, 0x90u, 1}, {0x8C05A7C8u, 0x8C0C9E64u, GFX_KOG + 6u, 0x90u, 0},
	{0x8C05A7D4u, 0x8C0B8B1Cu, GFX_KOG + 0x6Cu, 0x90u, 0}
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
/* r14, and what Kogane-cho's wrappers (below) sent on: r4 and where */
static u32 gfx_r14, gfx_kog_r4, gfx_kog_to;
#define GFX_PART   0x8C0319F8u
#define GFX_LOADED 0x8C096374u
static int gfx_unnamed;
#define GFX_VARS   0x8C172800u

typedef struct { u32 r[16], pr, t, fpul; float fr[16]; } gfx_cpu_t;

/* The game's own code of the three drawings which pick a model by the
 * distance (0x8C091F64 from 0x8C0C2B7C's distance squared against 300's;
 * 0x8C0F8724 against 500's; 0x8C0FC7C4 against 250's), with their
 * literals: the SH4 below runs them */
static const u32 gfx_car_mdl2[] =
{
	0x4F222FE6u, 0x60E36E43u, 0xF508707Cu, 0x727462E3u,
	0x400BD026u, 0x2008F428u, 0xD0258945u, 0x400B64E3u,
	0x20087474u, 0xD023893Fu, 0x0009400Bu, 0xD023D422u,
	0x0009400Bu, 0x04EED022u, 0x400BD022u, 0xD0220009u,
	0x400B64E3u, 0xC7217474u, 0xF105F108u, 0xD0208B02u,
	0x04EEA002u, 0x04EED01Fu, 0x62E3D31Fu, 0x60337270u,
	0x60220E46u, 0x89038802u, 0x89018803u, 0x0009A010u,
	0x04EED019u, 0x89162448u, 0x05EED018u, 0x89122558u,
	0xE601D017u, 0xD0173E0Cu, 0xF4E8400Bu, 0x0009A00Bu,
	0x00EE6033u, 0x89062008u, 0x5401500Bu, 0x89022448u,
	0x400BD011u, 0x4F260009u, 0x6EF6000Bu, 0x8C0C3498u,
	0x8C0C3344u, 0x8C0C4004u, 0x00004400u, 0x8C27125Cu,
	0x000000B4u, 0x8C27EED4u, 0x8C0C2B7Cu, 0x47AFC800u,
	0x000000ACu, 0x000000B0u, 0x000000A8u, 0x000000B8u,
	0x0000010Cu, 0x8C0B8B1Cu, 0x8C234FC6u
};
static const u32 gfx_car_p500[] =
{
	0x2FD62FE6u, 0x2FC66E43u, 0x60E34F22u, 0xF508707Cu,
	0x727462E3u, 0x400BD017u, 0x2008F428u, 0xD0168925u,
	0xE400400Bu, 0xD216D015u, 0xD01605EEu, 0x04EE420Bu,
	0x64E3D014u, 0xD0140DEEu, 0xD0140CEEu, 0x7474400Bu,
	0xF108C713u, 0x8903F105u, 0x0DEED012u, 0x0CEED012u,
	0x400BD012u, 0xD01264C3u, 0xD31262E3u, 0x05EE64D3u,
	0xF428323Cu, 0x400BD010u, 0x4F26E601u, 0x6DF66CF6u,
	0x6EF6000Bu, 0x8C0C3498u, 0x8C27125Cu, 0x000000C4u,
	0x8C0C45D8u, 0x000000A0u, 0x00000098u, 0x8C0C2B7Cu,
	0x48742400u, 0x000000A4u, 0x0000009Cu, 0x8C27EED4u,
	0x000000A8u, 0x000000ACu, 0x8C0B8B1Cu
};
static const u32 gfx_car_p250[] =
{
	0x2FD62FE6u, 0x6D432FC6u, 0x60D34F22u, 0xF508707Cu,
	0x727462D3u, 0x400BD027u, 0x2008F428u, 0xD4268944u,
	0x400BD026u, 0xD0260009u, 0x0EDE64D3u, 0x0CDED025u,
	0x400BD025u, 0xD0257474u, 0xF112F108u, 0x8903F105u,
	0x0EDED023u, 0x0CDED023u, 0x400BD023u, 0xD02364C3u,
	0x255805DEu, 0x60D38917u, 0x60027070u, 0x2008C904u,
	0xD01F8908u, 0xE60264E3u, 0xD01E3D0Cu, 0xF4D8400Bu,
	0x0009A01Au, 0x64E3D01Au, 0x3D0CE601u, 0x400BD019u,
	0xA011F4D8u, 0x7D700009u, 0xC90460D2u, 0x89062008u,
	0xF408C715u, 0x400BD015u, 0xA00564E3u, 0xC7120009u,
	0xD013F408u, 0x64E3400Bu, 0x6CF64F26u, 0x000B6DF6u,
	0x00006EF6u, 0x8C0C34C0u, 0x00000400u, 0x8C27125Cu,
	0x000000A0u, 0x00000098u, 0x8C0C2B7Cu, 0x8C20BB54u,
	0x000000A4u, 0x0000009Cu, 0x8C27EED4u, 0x000000A8u,
	0x000000ACu, 0x8C0B8B1Cu, 0x43FA0000u, 0x8C0C9F1Cu,
	0x8C0C9E64u
};
static const struct { u32 at; const u32 *code; u32 words; } gfx_cars[] =
{
	{0x8C091F64u, gfx_car_mdl2, sizeof(gfx_car_mdl2) / 4},
	{0x8C0F8724u, gfx_car_p500, sizeof(gfx_car_p500) / 4},
	{0x8C0FC7C4u, gfx_car_p250, sizeof(gfx_car_p250) / 4}
};
/* the distance squared the drawings are told, and the model, and the
 * times, the drawing was called with */
static float gfx_car_d2;
static u32 gfx_car_model, gfx_car_draws;
static int gfx_car_on;
/* The walkers' test (0x8C08B608, the game's own code, from its first
 * word to its literals): the depth its cone test is told, and r1 and r3
 * where the code run returned */
static const u32 gfx_walk_test[] =
{
	0x4F222FE6u, 0x6E437FF4u, 0x64F3D614u, 0xC715D314u, 0x52616562u, 0x14212452u,
	0xD21365E3u, 0x352C5662u, 0x1462D212u, 0x420BF538u, 0x2008F408u, 0xA0108B01u,
	0xD00DE000u, 0xD00E3E0Cu, 0xF008F1E8u, 0x8901F105u, 0xE001A007u, 0xF008D00Bu,
	0x8B01F015u, 0xE002A001u, 0x7F0CE003u, 0x000B4F26u, 0x00006EF6u, 0x8C1B99B0u,
	0x8C2C5B70u, 0x41000000u, 0x000000B8u, 0x8C0C9D50u, 0x8C2C5B64u, 0x8C2C5B6Cu
};
static float gfx_walk_z;
static int gfx_walk_on;
static u32 gfx_ret_r1, gfx_ret_r3, gfx_walk_flag[4], gfx_walk_calls;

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

	if (hi == 0x0 && lo == 0xE)
		r[rn] = rd(r[0] + r[rm]);
	else if (hi == 0x0 && lo == 0x6)
		wr(r[0] + r[rn], r[rm]);
	else if (hi == 0xD)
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
	else if ((op & 0xFF00u) == 0xCB00u)
		r[0] |= op & 0xFFu;
	else if ((op & 0xF0FFu) == 0x4019u)
		r[rn] >>= 8;
	else if ((op & 0xFF00u) == 0x8400u)
		r[0] = (u32)(int)(signed char)*at(r[rm] + lo);
	else if ((op & 0xF0FFu) == 0xF09Du)
		fr[rn] = 1.0f;
	else if ((op & 0xF0FFu) == 0x405Au)
		c->fpul = r[rn];
	else if ((op & 0xF0FFu) == 0xF00Du)
		memcpy(&fr[rn], &c->fpul, 4);
	else if ((op & 0xF0FFu) == 0xF04Du)
		fr[rn] = -fr[rn];
	else if (hi == 0x3 && lo == 0xA)
	{
		/* (subc: the borrow in and out) */
		const u32 was = r[rn], less = r[rm] + c->t;

		r[rn] = was - less;
		c->t  = was < r[rm] || (c->t && was == r[rm]);
	}
	else if (hi == 0xF && lo == 0x6)
		fr[rn] = rdf(r[0] + r[rm]);
	else if (hi == 0xF && lo == 0xB)
	{
		r[rn] -= 4;
		wrf(r[rn], fr[rm]);
	}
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

/* The game's tests of a model with a fade (0x8C06DCF0 and 0x8C06DD7C, to
 * the literals' end) and three of the drawings which ask them: the
 * police's cars (0x8C0933AC), Onishima's (0x8C085E5C) and the tank's
 * gunner's (0x8C0A01F4), the game's own code */
static const u32 gfx_fade_test[] =
{
	0xFFEBFFFBu, 0x4F22FF5Cu, 0xFE4C7FFCu, 0x700C6043u, 0xD016F408u, 0x65F3400Bu,
	0x8B012008u, 0xE000A021u, 0xF0F6E000u, 0x8B09FE05u, 0xD012D411u, 0x0009400Bu,
	0xD012D511u, 0xE4FF400Bu, 0xE001A013u, 0xD00DD410u, 0x0009400Bu, 0xF0F6E000u,
	0xD40EFFE1u, 0xFEF3FE01u, 0xD00DF4EAu, 0x0009400Bu, 0xD008D507u, 0xE4FF400Bu,
	0x7F04E003u, 0xFEF94F26u, 0xFFF9000Bu, 0x8C0C9D50u, 0x00000C02u, 0x8C27125Cu,
	0x00000800u, 0x8C271262u, 0x00000C22u, 0x8C1B4C48u, 0x8C27126Cu, 0xFFEBFFFBu,
	0xFFDBFF6Cu, 0x4F22FE5Cu, 0xFD4C7FFCu, 0x700C6043u, 0xF5FCF408u, 0x400BD01Au,
	0x200865F3u, 0xA0288B01u, 0xE000E000u, 0xFE05F0F6u, 0xD4168B10u, 0x400BD016u,
	0xD5160009u, 0x400BD016u, 0xE000E4FFu, 0xFD05F0F6u, 0xA0168B01u, 0xE002E001u,
	0x0009A013u, 0xD00ED411u, 0x0009400Bu, 0xF0F6E000u, 0xD40FFFE1u, 0xFEF3FE01u,
	0xD00EF4EAu, 0x0009400Bu, 0xD009D508u, 0xE4FF400Bu, 0x7F04E003u, 0xFDF94F26u,
	0x000BFEF9u, 0x0000FFF9u, 0x8C0C9D50u, 0x00000C02u, 0x8C27125Cu, 0x00000800u,
	0x8C271262u, 0x00000C22u, 0x8C1B4C68u, 0x8C27126Cu
};
static const u32 gfx_fade_car[] =
{
	0x2FD62FE6u, 0x6D434F22u, 0x00DED080u, 0x2008C920u, 0xA0F78901u, 0xD07E0009u,
	0x00DED27Eu, 0x6502707Cu, 0x6353D07Du, 0x04DE7308u, 0x6053F638u, 0xF5087004u,
	0xF458420Bu, 0x2EE86E03u, 0xD5748B23u, 0x6053D377u, 0xD27704DEu, 0x0D46243Bu,
	0xD37104DEu, 0x0D462429u, 0x00DE6033u, 0x6202706Cu, 0x002ED072u, 0x2008C910u,
	0xA0CF8B01u, 0x60530009u, 0xCB2000DEu, 0x60536203u, 0x60330D26u, 0xD06C03DEu,
	0x72FF023Eu, 0xA0C10326u, 0xD5620009u, 0x6053D369u, 0x624304DEu, 0x22282239u,
	0xD35F8918u, 0x00DE6033u, 0x6202706Cu, 0x002ED061u, 0x2008C910u, 0xA0AD8B01u,
	0x60430009u, 0x6203CB20u, 0x0D266053u, 0x03DE6033u, 0x023ED05Bu, 0x032672FFu,
	0x0009A0A0u, 0x2429D25Au, 0xD05A0D46u, 0x420BD25Au, 0x60E304DEu, 0x8B3F8801u,
	0x05DED058u, 0x890A2558u, 0x62D3D057u, 0x320CE600u, 0x04DED056u, 0x400BD056u,
	0xA005F428u, 0xD0530009u, 0xD05404DEu, 0x0009400Bu, 0x00DED053u, 0x89132008u,
	0x400BD052u, 0xD04BE400u, 0x255805DEu, 0xD04E8907u, 0x04DEE606u, 0x400BD04Au,
	0xA005F48Du, 0xD04A0009u, 0xD04B04DEu, 0x0009400Bu, 0x04DED04Au, 0x89042448u,
	0x05DED049u, 0x400BD049u, 0xD049E600u, 0x244804DEu, 0xD048895Cu, 0xD04505DEu,
	0xE600400Bu, 0x0009A056u, 0x8B3F8802u, 0x05DED037u, 0x890A2558u, 0x62D3D036u,
	0x320CE600u, 0x04DED040u, 0x400BD035u, 0xA005F428u, 0xD03D0009u, 0xD03304DEu,
	0x0009400Bu, 0x00DED032u, 0x89132008u, 0x400BD031u, 0xD02AE400u, 0x255805DEu,
	0xD02D8907u, 0x04DEE606u, 0x400BD029u, 0xA005F48Du, 0xD0290009u, 0xD02A04DEu,
	0x0009400Bu, 0x04DED029u, 0x89042448u, 0x05DED028u, 0x400BD028u, 0xD028E600u,
	0x244804DEu, 0xD027891Au, 0xD02405DEu, 0xE600400Bu, 0x0009A014u, 0x05DED017u,
	0x890A2558u, 0x62D3D016u, 0x320CE601u, 0x04DED020u, 0x400BD015u, 0xA005F428u,
	0xD01D0009u, 0xD01D04DEu, 0x0009400Bu, 0x6DF64F26u, 0x6EF6000Bu, 0x00000084u,
	0x00000090u, 0x8C06DD7Cu, 0x00000088u, 0x00010000u, 0xFFFFFEFFu, 0x000000D0u,
	0x0000008Cu, 0x00000100u, 0xFFFEFFFFu, 0x00000094u, 0x8C27EED4u, 0x000000A4u,
	0x000000A8u, 0x00000098u, 0x8C0B8B1Cu, 0x8C294336u, 0x000000A0u, 0x8C0BA51Cu,
	0x8C0BA698u, 0x000000B4u, 0x000000BCu, 0x8C0D97C0u, 0x000000B8u, 0x000000C0u,
	0x0000009Cu, 0x8C234FDAu
};
static const u32 gfx_fade_man[] =
{
	0x2FD62FE6u, 0x6D434F22u, 0x706C60D3u, 0xD25A6302u, 0x003ED05Au, 0x20082029u,
	0xA0A88901u, 0xD3580009u, 0x6033D458u, 0xF508703Cu, 0x72406233u, 0xF6287338u,
	0x400BD055u, 0x2008F438u, 0x7D6C8B11u, 0x64D2D34Fu, 0x024E6033u, 0xC9106023u,
	0x8B012008u, 0x0009A08Fu, 0xCB206023u, 0x60336203u, 0xA0880426u, 0x88010009u,
	0xD04A8B18u, 0x726C62D3u, 0xEE006302u, 0x0D36D048u, 0xD2486022u, 0x6422707Cu,
	0xD0476202u, 0x3428400Bu, 0xE606D046u, 0xD04605DEu, 0xD04604DEu, 0xF48D400Bu,
	0x0009A020u, 0x8B188802u, 0x62D3D043u, 0x6302726Cu, 0xD03BEE00u, 0x60220D36u,
	0x707CD23Au, 0x62026422u, 0x400BD039u, 0xD0393428u, 0x05DEE606u, 0x04DED038u,
	0x400BD038u, 0xA005F48Du, 0xD0370009u, 0x6202EE01u, 0x0D26D02Fu, 0x706C60D3u,
	0xD2346502u, 0x045ED034u, 0x400BD034u, 0x2008352Cu, 0x60D38913u, 0x6302706Cu,
	0xD032D231u, 0x043E420Bu, 0x62D3D028u, 0x05DE726Cu, 0x6222E602u, 0xD02AF48Du,
	0xD02D032Eu, 0x420BD225u, 0xD02C043Eu, 0xD02804DEu, 0x0009400Bu, 0x00DED016u,
	0x891C2008u, 0x66E3D01Du, 0x05DED727u, 0x04DED018u, 0x400BD026u, 0xD026F48Du,
	0xD01F6402u, 0x0009400Bu, 0x63D3D00Du, 0x05DED223u, 0xD223332Cu, 0xF438D01Eu,
	0xD0226402u, 0x420B5642u, 0xA00804DEu, 0xD00F0009u, 0x05DE66E3u, 0x04DED00Au,
	0x400BD00Eu, 0x4F26F48Du, 0x000B6DF6u, 0x00006EF6u, 0x00000120u, 0x000000D0u,
	0x8C1B918Cu, 0x8C1B90C8u, 0x8C06DD7Cu, 0x8C1B60D8u, 0x000000F8u, 0x8C2C55ACu,
	0x8C0BA51Cu, 0x00000118u, 0x00000100u, 0x8C0B8B1Cu, 0x8C1B60E0u, 0x00000110u,
	0x00000108u, 0x8C06E074u, 0x8C27EED4u, 0x0000010Cu, 0x000000BCu, 0x000000FCu,
	0x8C1B9240u, 0x8C0B937Cu, 0x8C1B66A8u, 0x00000130u, 0x8C06E17Cu, 0x00000104u
};
static const u32 gfx_fade_gun[] =
{
	0x2FD62FE6u, 0x4F222FC6u, 0x60C36C43u, 0x62027070u, 0x2209D026u, 0x8B432228u,
	0xF508C725u, 0xC726D425u, 0x420BD226u, 0x2008F408u, 0x8801893Au, 0xD0248B03u,
	0xA003EE00u, 0xD0230DCEu, 0x0DCEEE01u, 0x04CED022u, 0x400BD022u, 0xD0220009u,
	0x200800CEu, 0xD021891Eu, 0xD72162C3u, 0xD021320Cu, 0xF42866E3u, 0xD02005CEu,
	0x64D3400Bu, 0x6402D01Fu, 0x400BD018u, 0xD0180009u, 0xD21D63C3u, 0x332C05CEu,
	0xD017D21Cu, 0x6402F438u, 0x5642D01Bu, 0x04CE420Bu, 0x0009A00Au, 0x62C3D011u,
	0x320C66E3u, 0x64D3D011u, 0xD01605CEu, 0xF428400Bu, 0x6CF64F26u, 0x000B6DF6u,
	0x00006EF6u, 0x00000120u, 0x44480000u, 0x8C1C8DD8u, 0x43FA0000u, 0x8C06DCF0u,
	0x000000ACu, 0x000000B0u, 0x000000B4u, 0x8C27EED4u, 0x000000C0u, 0x000000C4u,
	0x8C1C8E18u, 0x000000BCu, 0x8C0B937Cu, 0x8C1B66A8u, 0x000000C8u, 0x8C06E17Cu,
	0x000000B8u, 0x8C0B8B1Cu
};
static const struct { u32 at; const u32 *code; u32 words; } gfx_fades[] =
{
	{0x8C06DCF0u, gfx_fade_test, sizeof(gfx_fade_test) / 4},
	{0x8C0933ACu, gfx_fade_car, sizeof(gfx_fade_car) / 4},
	{0x8C085E5Cu, gfx_fade_man, sizeof(gfx_fade_man) / 4},
	{0x8C0A01F4u, gfx_fade_gun, sizeof(gfx_fade_gun) / 4}
};
static int gfx_fade_on;
static float gfx_fade_x, gfx_fade_z;
static int gfx_fade_wide;
/* what the drawing did: models drawn, the last and its blending, a car's
 * lights lit, the marker drawn */
static u32 gfx_fade_draws, gfx_fade_model, gfx_fade_r6, gfx_fade_lights, gfx_fade_marks;
/* (what is added to a fading model's alpha: 0 solid, -1 gone) */
static float gfx_fade_alpha;

/* The library's calls the drawings make, stood in for; 1 if @pc is one */
static int gfx_fade_call(gfx_cpu_t *c, u32 pc)
{
	switch (pc)
	{
		case 0x8C0C9D50u:   /* the cone, 45 degrees either side: the depth kept at r5 */
			if (gfx_fade_wide)
				return 0;   /* (Widescreen's own, run) */
			CHECK(rd(c->r[4]) == 0x41100000u && rd(c->r[4] + 4) == 0x41200000u && rd(c->r[4] + 8) == 0x41300000u);
			wrf(c->r[5], gfx_fade_z);
			c->r[0] = !(gfx_fade_z > c->fr[5] || gfx_fade_z < -c->fr[4]
				|| (gfx_fade_x - gfx_fade_z) * 1.4142f > c->fr[4]);
			break;
		case 0x8C1034BCu:   /* a sphere's middle, as the camera has it */
			CHECK(rd(c->r[4]) == 0x41100000u && rd(c->r[4] + 4) == 0x41200000u && rd(c->r[4] + 8) == 0x41300000u);
			wrf(c->r[5], gfx_fade_x);
			wrf(c->r[5] + 4, 0.0f);
			wrf(c->r[5] + 8, gfx_fade_z);
			break;
		case 0x8C103D8Cu:   /* a square root (of the x squared) */
		{
			float v = gfx_fade_x;

			if (v * v > c->fr[4] * 1.0001f)
				v *= rdf(0x8C173400u);
			CHECK(v * v < c->fr[4] * 1.001f + 1e-3f && v * v > c->fr[4] * 0.999f - 1e-3f);
			memset(c->r + 1, 0, 7 * sizeof(c->r[0]));
			c->fr[0] = v;
			return 1;
		}
		case 0x8C0B8B1Cu:   /* a model */
		case 0x8C0B937Cu:
			gfx_fade_draws++;
			gfx_fade_model = c->r[4];
			gfx_fade_r6    = c->r[6];
			break;
		case 0x8C0D97C0u:   /* a car's light: lit for the game to draw */
			wr(c->r[4], 1);
			gfx_fade_lights++;
			break;
		case 0x8C06E074u:   /* the marker over a head: a step of its animation */
			wrf(c->r[5], rdf(c->r[5]) + 0.5f);
			gfx_fade_marks++;
			c->r[0] = 0;
			break;
		case 0x8C27126Cu:
			gfx_fade_alpha = rdf(c->r[4]);
			break;
		case 0x8C27125Cu: case 0x8C271262u: case 0x8C27EED4u:
		case 0x8C0BA51Cu:   /* the time of the model being animated */
			wr(0x8C2F6834u, c->r[4]);
			break;
		case 0x8C294336u: case 0x8C234FDAu: case 0x8C0BA698u:
		case 0x8C06E17Cu:
			break;
		default:
			return 0;
	}
	/* (a call keeps none of these) */
	c->r[1] = c->r[2] = c->r[3] = c->r[4] = c->r[5] = c->r[6] = c->r[7] = 0xDEADBEEFu;
	c->fr[0] = c->fr[1] = c->fr[2] = c->fr[3] = -1.0f;
	return 1;
}

/* Benten-cho's signs: the drawing and the update of the two kinds
 * (0x8C05ACEC, 0x8C058AA8), the game's own code */
static const u32 gfx_sign_a[] =
{
	0x4F222FE6u, 0x60E36E43u, 0xF508707Cu, 0x727462E3u, 0x400BD00Fu, 0x2008F428u,
	0xD00E8916u, 0x255805EEu, 0xD00D8904u, 0xD00D04EEu, 0x0009400Bu, 0xD00DD40Cu,
	0x0009400Bu, 0x04EED00Cu, 0x400BD00Cu, 0xD0060009u, 0xD00B04EEu, 0x0009400Bu,
	0x000B4F26u, 0x00006EF6u, 0x8C0C3470u, 0x000000A4u, 0x00000098u, 0x8C0C45D8u,
	0x00000400u, 0x8C27125Cu, 0x0000009Cu, 0x8C27EED4u, 0x8C234FDAu, 0x4F222FE6u,
	0xE3006E43u, 0x1E3560E3u, 0xF508707Cu, 0x727462E3u, 0x400BD030u, 0x2008F428u,
	0xD02F8958u, 0x400B64E3u, 0x20087474u, 0xD02D8952u, 0xE400400Bu, 0x707C60E3u,
	0x63E3F608u, 0x737862E3u, 0xD0297274u, 0x400BF538u, 0xD028F428u, 0xD228E400u,
	0xD02807EEu, 0xD02806EEu, 0x05EE420Bu, 0x64E3D027u, 0x340C63E3u, 0x62E3D026u,
	0x330CF648u, 0xF538D025u, 0xD025320Cu, 0xF428400Bu, 0x64E360E2u, 0x2E02CB04u,
	0x400BD022u, 0x60E3742Cu, 0x60027070u, 0x8B1C2008u, 0x64E3D01Fu, 0x7474400Bu,
	0xF108C71Eu, 0x8B14F105u, 0x64E3D01Du, 0x06EEF48Du, 0x05EED01Cu, 0x400BD01Cu,
	0xE500E700u, 0xD01B2F56u, 0xD21B66E3u, 0x04EEF48Du, 0xD01A362Cu, 0x57E1400Bu,
	0xD0197F04u, 0xE401400Bu, 0x1E05D018u, 0x000B4F26u, 0x00006EF6u, 0x8C0C3470u,
	0x8C0C32CCu, 0x8C278CB4u, 0x8C103404u, 0x00000088u, 0x8C27A198u, 0x00000084u,
	0x00000080u, 0x00000094u, 0x00000090u, 0x0000008Cu, 0x8C103450u, 0x8C274A14u,
	0x8C0C284Cu, 0x451C4000u, 0x00000098u, 0x0000009Cu, 0x8C0E1284u, 0x000000A8u,
	0x000000B0u, 0x8C0B6F88u, 0x8C278B9Cu, 0x8C05ACECu
};
static const u32 gfx_sign_b[] =
{
	0x4F222FE6u, 0xD0116E43u, 0x62E363E3u, 0xD010330Cu, 0x320CF538u, 0x400BD00Fu,
	0x2008F428u, 0xD40E8913u, 0x400BD00Eu, 0xD00E0009u, 0xD00E04EEu, 0x0009400Bu,
	0x62E3D00Du, 0x05EEE601u, 0x320CD00Cu, 0x04EED00Cu, 0x400BD00Cu, 0x4F26F428u,
	0x6EF6000Bu, 0x000000ACu, 0x000000A4u, 0x8C0C3470u, 0x00000400u, 0x8C27125Cu,
	0x000000CCu, 0x8C27EED4u, 0x000000D0u, 0x000000D4u, 0x000000C8u, 0x8C0B8B1Cu,
	0x4F222FE6u, 0xD4356E43u, 0xD03563E3u, 0x62E3E500u, 0x320C1E55u, 0xF538334Cu,
	0x400BD032u, 0x2008F428u, 0xD02F8958u, 0x340C64E3u, 0x400BD02Fu, 0x20080009u,
	0xD02E8950u, 0xE400400Bu, 0x64E3D029u, 0xD02C340Cu, 0x0009400Bu, 0x64E3D02Bu,
	0xD02B340Cu, 0xE500400Bu, 0x64E3D02Au, 0x340C63E3u, 0x62E3D029u, 0x330CF648u,
	0xF538D028u, 0xD028320Cu, 0xF428400Bu, 0x64E360E2u, 0x2E02CB04u, 0x400BD025u,
	0x60E3742Cu, 0x60027070u, 0x8B222008u, 0x64E3D016u, 0xD021340Cu, 0x0009400Bu,
	0xF108C720u, 0x8B18F105u, 0x62E3D01Fu, 0x64E3D31Fu, 0x323C07EEu, 0x06EED01Eu,
	0x05EED01Eu, 0x400BD01Eu, 0xE500F428u, 0xD01D2F56u, 0xD21D66E3u, 0x04EEF48Du,
	0xD01C362Cu, 0x57E1400Bu, 0xD01B7F04u, 0xE401400Bu, 0x1E05D01Au, 0x000B4F26u,
	0x00006EF6u, 0x000000ACu, 0x000000A4u, 0x8C0C3470u, 0x8C0C32CCu, 0x8C278CB4u,
	0x8C27F13Cu, 0x000000B0u, 0x8C27A06Cu, 0x000000C4u, 0x000000C0u, 0x000000BCu,
	0x8C103450u, 0x8C274A14u, 0x8C0C284Cu, 0x451C4000u, 0x000000D0u, 0x000000D4u,
	0x000000C8u, 0x000000CCu, 0x8C0E1284u, 0x000000D8u, 0x000000DCu, 0x8C0B6F88u,
	0x8C278B9Cu, 0x8C058AA8u
};
static const struct { u32 at; const u32 *code; u32 words, method, update, draw, place; } gfx_signs[] =
{
	{0x8C05ACECu, gfx_sign_a, sizeof(gfx_sign_a) / 4, 0x8C05A9E0u, 0x8C05AD60u, 0x8C05ACECu, 0x74u},
	{0x8C058AA8u, gfx_sign_b, sizeof(gfx_sign_b) / 4, 0x8C0586D0u, 0x8C058B20u, 0x8C058AA8u, 0xA4u}
};
#define GFX_SOBJ 0x8C401000u
static int gfx_sign_on;
/* the answers of the circle and of the sides, the game's (in its update)
 * and the drawing's; whether the sign is near enough to be run into */
static int gfx_sign_circle[2], gfx_sign_side[2], gfx_sign_near;
/* what the matrix is (1 unit, as the logic's pass has it, 2 the camera's,
 * as the drawing's), and its stack */
static int gfx_sign_matrix[8], gfx_sign_level;
static u32 gfx_sign_draws, gfx_sign_spawns, gfx_sign_bad;

/* The library's calls the signs make, stood in for; 1 if @pc is one */
static int gfx_sign_call(gfx_cpu_t *c, u32 pc)
{
	const int own = c->pr == 0x8C05AD7Au || c->pr == 0x8C05AD86u || c->pr == 0x8C058B3Eu || c->pr == 0x8C058B4Eu;
	u32 k;

	switch (pc)
	{
		case GFX_C:
			c->r[0] = (u32)gfx_sign_circle[!own];
			break;
		case 0x8C0C32CCu:
			c->r[0] = (u32)gfx_sign_side[!own];
			break;
		case 0x8C0C284Cu:   /* how far it is */
			c->fr[0] = gfx_sign_near ? 1.0f : 1e9f;
			return 1;
		case 0x8C278CB4u:   /* the matrix kept */
		case 0x8C278D38u:
			if (gfx_sign_level < 7)
			{
				gfx_sign_matrix[gfx_sign_level + 1] = gfx_sign_matrix[gfx_sign_level];
				gfx_sign_level++;
			}
			else
				gfx_sign_bad++;
			break;
		case 0x8C278B9Cu:   /* and put back */
		case 0x8C278BE0u:
			if (gfx_sign_level > 0)
				gfx_sign_level--;
			else
				gfx_sign_bad++;
			break;
		case 0x8C2808E0u:
			gfx_sign_matrix[gfx_sign_level] = 1;
			break;
		case 0x8C274A14u:   /* the matrix written: where it stands, from what it was */
			for (k = 0; k < 16; k++)
				wr(c->r[4] + k * 4, 0x5000u + (u32)gfx_sign_matrix[gfx_sign_level]);
			break;
		case 0x8C27886Cu:   /* the camera's by the sign's own */
			if (gfx_sign_matrix[gfx_sign_level] != 2 || c->r[4] != 0 || rd(c->r[5]) != 0x5001u
				|| rd(c->r[5] + 60) != 0x5001u)
				gfx_sign_bad++;
			gfx_sign_matrix[gfx_sign_level] = 3;
			break;
		case 0x8C234FDAu:   /* the model */
		case 0x8C0B8B1Cu:
			gfx_sign_draws++;
			gfx_sign_bad += gfx_sign_matrix[gfx_sign_level] != 3;
			break;
		case 0x8C0E1284u:
		case 0x8C0B6F88u:   /* what is run into */
			gfx_sign_spawns++;
			break;
		case 0x8C0B305Cu:   /* the drawing's list: a sign with its drawing set */
			CHECK(c->r[4] == 0x77u);
			break;
		case 0x8C27F13Cu: case 0x8C103404u: case 0x8C27A198u: case 0x8C27A06Cu: case 0x8C103450u:
		case 0x8C27125Cu: case 0x8C27EED4u: case 0x8C0C45D8u:
			break;
		default:
			return 0;
	}
	k = c->r[0];
	memset(c->r, 0xDE, 8 * sizeof(c->r[0]));
	c->r[0] = k;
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
	c.r[14] = gfx_r14;
	c.r[15] = 0x8C7F0000u;
	c.fr[4] = x;
	c.fr[5] = z;
	for (n = 0; n < 200000; n++)
	{
		const u16 op = _vmem_ReadMem16(pc);
		const unsigned rn = (op >> 8) & 15;
		u32 target;

		if (pc == back)
		{
			gfx_ret_r1 = c.r[1];
			gfx_ret_r3 = c.r[3];
			return c.r[0];
		}
		if (gfx_walk_on && pc == 0x8C0C9D50u)
		{
			/* (the cone test: the depth is kept at r5, in view where it
			 * is within the radius behind (fr4) and the far limit (fr5)) */
			if (gfx_walk_calls < 4)
				gfx_walk_flag[gfx_walk_calls] = rd(0x8C173410u);
			gfx_walk_calls++;
			wrf(c.r[5], gfx_walk_z);
			c.r[0] = !(gfx_walk_z > c.fr[5] || gfx_walk_z < -c.fr[4]);
			pc = c.pr;
			continue;
		}
		if (gfx_sign_on && gfx_sign_call(&c, pc))
		{
			pc = c.pr;
			continue;
		}
		if (gfx_fade_on && gfx_fade_call(&c, pc))
		{
			pc = c.pr;
			continue;
		}
		if (pc == 0x8C2763BCu || pc == 0x8C275792u)
		{
			/* (the polygon library's: the store queue sent, its end) */
			pc = c.pr;
			continue;
		}
		if (gfx_car_on && pc == 0x8C0C2B7Cu)
		{
			c.fr[0] = gfx_car_d2;
			pc = c.pr;
			continue;
		}
		if (gfx_car_on && (pc == 0x8C0C3498u || pc == 0x8C0C34C0u || pc == 0x8C0C3344u || pc == 0x8C0C4004u))
		{
			/* (the circle's, the wedge's tests: in view) */
			c.r[0] = 1;
			pc = c.pr;
			continue;
		}
		if (gfx_car_on && (pc == 0x8C0B8B1Cu || pc == 0x8C234FC6u || pc == 0x8C27125Cu
			|| pc == 0x8C0C45D8u))
		{
			if (pc == 0x8C0B8B1Cu || pc == 0x8C234FC6u)
			{
				gfx_car_model = c.r[4];
				gfx_car_draws++;
			}
			pc = c.pr;
			continue;
		}
		if (pc == 0x8C0C9E64u || pc == 0x8C27EED4u || pc == 0x8C0B8B1Cu)
		{
			gfx_kog_r4 = c.r[4];
			gfx_kog_to = pc;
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
		if ((op & 0xFD00u) == 0x8D00u)
		{
			/* (bt/s, bf/s: the condition before the delay slot) */
			const int taken = (c.t != 0) == ((op & 0xFF00u) == 0x8D00u);

			target = taken ? pc + 4 + (u32)((int)(signed char)(op & 0xFF) * 2) : pc + 4;
		}
		else if (op == 0x000B)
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

/* An object of the drawing at @fn as the game has it, at 0x8C400000, its
 * parent at 0x8C400400, the flags @flags */
#define GFX_FOBJ  0x8C400000u
#define GFX_FPAR  0x8C400400u
#define GFX_FTAB  0x8C400C00u
static void gfx_fade_object(u32 fn, u32 flags)
{
	u32 j;

	for (j = 0; j < 0x1000u; j += 4)
		wr(GFX_FOBJ + j, 0);
	/* (the sphere: its middle, which the stand-ins look for, its radius) */
	{
		const u32 at_ = fn == 0x8C0933ACu ? GFX_FTAB : fn == 0x8C085E5Cu ? 0x8C1B90C8u : 0x8C1C8DD8u;

		wrf(at_, 9.0f);
		wrf(at_ + 4, 10.0f);
		wrf(at_ + 8, 11.0f);
		wrf(at_ + 12, 10.0f);
	}
	if (fn == 0x8C0933ACu)
	{
		wr(GFX_FOBJ + 0x84, flags);
		wr(GFX_FOBJ + 0x88, GFX_FTAB);
		wr(GFX_FOBJ + 0x90, GFX_FPAR);
		wr(GFX_FOBJ + 0x98, 0x111u);     /* (the near, the far model) */
		wr(GFX_FOBJ + 0x9C, 0x222u);
		wr(GFX_FOBJ + 0xA4, GFX_FTAB);
		wr(GFX_FOBJ + 0xB4, 0x8C400E00u);
		wr(GFX_FOBJ + 0xB8, 0x8C400E40u);
		wr(GFX_FPAR + 0x7C, 0x8C400D00u);
		wr(GFX_FPAR + 0x6C, 0x8C400800u);
		wr(GFX_FPAR + 0x8C, 4);
		wr(0x8C4008D0u, 0x10u);          /* (its parent goes: "out" ends it) */
		wrf(0x8C400D00u, 100.0f);
		wrf(0x8C400D04u, 300.0f);
		wrf(0x8C400D08u, 600.0f);
	}
	else if (fn == 0x8C085E5Cu)
	{
		wr(GFX_FOBJ + 0x6C, GFX_FPAR);
		wr(GFX_FOBJ + 0xF8, 0x999u);
		wr(GFX_FPAR + 0xD0, flags);
		wrf(GFX_FPAR + 0x110, 7.0f);
		wr(0x8C1B60D8u, 0x111u);
		wr(0x8C1B60E0u, 0x222u);
		wrf(0x8C1B918Cu + 56, 100.0f);
		wrf(0x8C1B918Cu + 60, 300.0f);
		wrf(0x8C1B918Cu + 64, 600.0f);
	}
	else
	{
		wr(GFX_FOBJ + 0x70, flags);
		wr(GFX_FOBJ + 0xAC, 0x111u);
		wr(GFX_FOBJ + 0xB0, 0x222u);
	}
}

/* Benten-cho's signs: at every setting of the two options and each answer
 * of the tests, a step's update and the drawing's pass after it leave each
 * sign's words the game's own and what is run into the game's; a sign the
 * game leaves out and the picture has is drawn once, where it stands */
static void gfx_sign_check(void)
{
	static const struct { u32 at, own; } lits[] =
	{
		{0x8C058C04u, GFX_C}, {0x8C05AE38u, GFX_C}, {0x8C058C08u, 0x8C0C32CCu}, {0x8C05AE3Cu, 0x8C0C32CCu},
		{0x8C058C30u, 0x8C0C284Cu}, {0x8C05AE6Cu, 0x8C0C284Cu}, {0x8C0B3040u, 0x8C0B305Cu}
	};
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	size_t i, n, wn;
	unsigned v, w, k, m, f;
	u32 j, step = 100, made = 0;

	gfx_sign_on = 1;
	for (w = 0; w < 4; w++)
		for (v = 0; v < 4; v++)
		{
			const int on = w != 0 || v == 1 || v == 2;
			const pdc_patch_write_t *t;

			title->wide(w, &wn);
			t = title->gfx(v, &n);
			for (i = 0; i < n; i++)
				if (t[i].address >= 0x8C171800u && t[i].address < 0x8C171C00u)
					wr(t[i].address, t[i].value);
			for (i = 0; i < sizeof(lits) / sizeof(lits[0]); i++)
			{
				const pdc_patch_write_t *e = find(t, n, lits[i].at);

				CHECK(e != NULL && (e->value == lits[i].own) == !on);
			}
			for (k = 0; k < 2; k++)
				for (m = 0; m < 32; m++)
					for (f = 0; f < 4; f++)
					{
						static u32 snap[0x100 / 4];
						/* (0x40: not drawn by the list; +4 1: nor so) */
						const u32 flags = f == 1 ? 0x40u : 0, state = f == 2 ? 1u : 0x6A7u;
						const u32 up = f == 3 ? 0x28u : 0;
						u32 spawns;
						int own, seen, pass;

						gfx_sign_circle[0] = m & 1;
						gfx_sign_side[0]   = m >> 1 & 1;
						gfx_sign_circle[1] = (m >> 2 & 1) | (m & 1);
						gfx_sign_side[1]   = (m >> 3 & 1) | (m >> 1 & 1);
						gfx_sign_near      = m >> 4 & 1;
						own  = gfx_sign_circle[0] && gfx_sign_side[0];
						seen = gfx_sign_circle[1] && gfx_sign_side[1];
						spawns = 0;
						for (pass = 0; pass < 2; pass++)
						{
							for (i = 0; i < sizeof(gfx_signs) / sizeof(gfx_signs[0]); i++)
								for (j = 0; j < gfx_signs[i].words; j++)
									wr(gfx_signs[i].at + j * 4, gfx_signs[i].code[j]);
							if (pass)
								for (i = 0; i < 6; i++)
									wr(lits[i].at, find(t, n, lits[i].at)->value);
							for (j = 0; j < 0x100u; j += 4)
								wr(GFX_SOBJ + j, 0x100u + j);
							wr(GFX_SOBJ, flags);
							wr(GFX_SOBJ + 4, state);
							wr(GFX_SOBJ + 12, gfx_signs[k].method);
							wr(GFX_SOBJ + 40, up);
							wr(GFX_SOBJ + 0x70, 0);
							wr(0x8C2C380Cu, ++step);
							gfx_sign_draws = gfx_sign_spawns = gfx_sign_bad = 0;
							gfx_sign_level = 0;
							gfx_sign_matrix[0] = 1;
							gfx_sh4(gfx_signs[k].update, 0x8C0B2A60u, 0, GFX_SOBJ, 0.0f, 0.0f);
							if (!pass)
							{
								spawns = gfx_sign_spawns;
								for (j = 0; j < 0x100u; j += 4)
									snap[j / 4] = rd(GFX_SOBJ + j);
								continue;
							}
							CHECK(gfx_sign_draws == 0);
							gfx_sign_matrix[0] = 2;
							gfx_sh4(find(t, n, 0x8C0B3040u)->value, 0x8C0B2FB2u, 0, 0x77u, 0.0f, 0.0f);
							for (j = 0; j < 0x100u; j += 4)
								CHECK(rd(GFX_SOBJ + j) == snap[j / 4]);
							CHECK(gfx_sign_spawns == spawns && spawns == (own && gfx_sign_near ? 2u : 0u));
							CHECK(gfx_sign_bad == 0 && gfx_sign_level == 0 && gfx_sign_matrix[0] == 2);
							CHECK(gfx_sign_draws == (u32)(on && !own && seen && f == 0));
							CHECK(!on || rd(0x8C171A08u) == 0);
							made += gfx_sign_draws;
							/* (and none of a scene left behind) */
							wr(0x8C2C380Cu, step + 2);
							gfx_sign_draws = 0;
							gfx_sh4(find(t, n, 0x8C0B3040u)->value, 0x8C0B2FB2u, 0, 0x77u, 0.0f, 0.0f);
							CHECK(gfx_sign_draws == 0);
							step += 2;
						}
					}
			if (on)
			{
				/* (more signs than there is room for: 64 noted, no more) */
				gfx_sign_circle[0] = gfx_sign_circle[1] = 0;
				wr(0x8C2C380Cu, ++step);
				wr(0x8C171A00u + 16 + 64 * 4, 0x55u);
				for (j = 0; j < 80; j++)
					gfx_sh4(gfx_signs[0].update, 0x8C0B2A60u, 0, GFX_SOBJ, 0.0f, 0.0f);
				CHECK(rd(0x8C171A04u) == 64 && rd(0x8C171A00u + 16 + 64 * 4) == 0x55u);
			}
		}
	CHECK(made > 0);
	title->wide(0, &wn);
	gfx_sign_on = 0;
	for (i = 0; i < sizeof(gfx_signs) / sizeof(gfx_signs[0]); i++)
		for (j = 0; j < gfx_signs[i].words; j++)
			wr(gfx_signs[i].at + j * 4, 0);
	for (j = 0; j < 0x100u; j += 4)
		wr(GFX_SOBJ + j, 0);
	for (j = 0x8C171800u; j < 0x8C171C00u; j += 4)
		wr(j, 0);
	wr(0x8C2C380Cu, 0);
}

/* Widescreen's table and Graphics Enhancements', which are both written:
 * at every setting of the two, no byte is written by both with two values,
 * nor twice by one */
static void gfx_wide_apart(void)
{
	static u8 mark[4][0x40000];
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	unsigned v, w;

	for (w = 0; w < 4; w++)
		for (v = 0; v < 4; v++)
		{
			const pdc_patch_write_t *t[2];
			size_t n[2], i;
			unsigned k, b, twice = 0;

			t[0] = title->wide(w, &n[0]);
			t[1] = title->gfx(v, &n[1]);
			/* (a hash of each byte's address, open: address and value) */
			memset(mark, 0, sizeof(mark));
			for (k = 0; k < 2; k++)
				for (i = 0; i < n[k]; i++)
					for (b = 0; b < t[k][i].bits / 8u; b++)
					{
						const u32 a = t[k][i].address + b;
						const u8 val = (u8)(t[k][i].value >> (b * 8));
						u32 h = (a * 2654435761u) >> 14;

						/* (three bytes tell a byte of main memory) */
						while (mark[0][h] | mark[1][h] | mark[2][h])
						{
							if (mark[0][h] == (u8)a && mark[1][h] == (u8)(a >> 8)
								&& mark[2][h] == (u8)((a >> 16) | 0x80u))
								break;
							h = (h + 1) & 0x3FFFFu;
						}
						if (mark[2][h])
							twice += k == 0 || mark[3][h] != val;
						mark[0][h] = (u8)a;
						mark[1][h] = (u8)(a >> 8);
						mark[2][h] = (u8)((a >> 16) | 0x80u);
						mark[3][h] = val;
					}
			CHECK(twice == 0);
		}
	{
		size_t none;

		title->wide(0, &none);
	}
}

/* The drawings with a fade, twice as far and as wide as the picture: at
 * each of Widescreen's shapes, each depth and place across, and with each
 * of the flags, the object, its parent and what else the drawing keeps are
 * word for word what the game's own words leave, its lights and its marker
 * too, and what is drawn is the game's class, the fade twice as far */
static void gfx_fade_check(void)
{
	static const struct { u32 fn; float lim, mid, nearest; } d[] =
	{
		{0x8C0933ACu, 600.0f, 300.0f, 100.0f},
		{0x8C085E5Cu, 600.0f, 300.0f, 100.0f},
		{0x8C0A01F4u, 800.0f, 500.0f, 500.0f}
	};
	static const struct { u32 at, own; } lits[] =
	{
		{0x8C0935C0u, 0x8C06DD7Cu}, {0x8C0779ECu, 0x8C06DD7Cu}, {0x8C0DFC40u, 0x8C06DD7Cu},
		{0x8C085FE4u, 0x8C06DD7Cu}, {0x8C0A1E78u, 0x8C06DCF0u}, {0x8C0A2288u, 0x8C06DCF0u},
		{0x8C0A02B0u, 0x8C06DCF0u}, {0x8C093610u, 0x8C0D97C0u}, {0x8C086010u, 0x8C06E074u},
		{0x8C0DFC74u, 0x8C06E074u}, {0x8C0A1EACu, 0x8C06E074u}
	};
	/* (the drawings no state reaches: the game's own at every value) */
	static const u32 left[] =
	{
		0x8C07D2BCu, 0x8C07FEE0u, 0x8C083794u, 0x8C094CCCu, 0x8C09C430u, 0x8C0AD0D0u,
		0x8C0FD738u, 0x8C07BE4Cu, 0x8C0931A4u, 0x8C09A030u, 0x8C0F9970u
	};
	static const float zs[] =
	{
		-50.0f, 50.0f, 150.0f, 299.0f, 350.0f, 550.0f, 599.0f, 601.0f, 750.0f,
		850.0f, 1100.0f, 1199.0f, 1300.0f, 1599.0f, 1700.0f
	};
	/* (across, in depths: the game's cone ends at 1, the shapes' at theirs) */
	static const float xs[] = {0.0f, 0.95f, 1.25f, 1.65f, 2.5f, 3.0f};
	static const float shapes[] = {1.0f, 4.0f / 3.0f, 7.0f / 4.0f, 8.0f / 3.0f};
	static const u32 flags[] = {0, 0x10u, 0x100u, 0x110u, 0x10000u, 0x20u};
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	size_t i, k, n, wn;
	unsigned v, w, z, x, f;
	u32 j, second = 0;

	for (i = 0; i < sizeof(gfx_fades) / sizeof(gfx_fades[0]); i++)
		for (j = 0; j < gfx_fades[i].words; j++)
			wr(gfx_fades[i].at + j * 4, gfx_fades[i].code[j]);
	wrf(0x8C2FAD88u, 1.4142f);
	wrf(0x8C2FAD8Cu, 1.0f);
	gfx_fade_on = 1;
	for (w = 0; w < 4; w++)
	for (v = 0; v < 4; v++)
	{
		const pdc_patch_write_t *wt = title->wide(w, &wn);
		const pdc_patch_write_t *t = title->gfx(v, &n);
		const int far_on = v == 1 || v == 2, on = far_on || w;
		const float m = far_on ? 2.0f : 1.0f;

		for (i = 0; i < sizeof(lits) / sizeof(lits[0]); i++)
		{
			const pdc_patch_write_t *e = find(t, n, lits[i].at);

			CHECK(e != NULL && e->bits == 32 && (e->value == lits[i].own) == !on);
			CHECK(!on || (e->value >= 0x8C1735A4u && e->value < 0x8C173700u));
		}
		for (i = 0; i < sizeof(left) / 4; i++)
			CHECK(find(t, n, left[i]) == NULL && find(wt, wn, left[i]) == NULL);
		/* (the option's code; Widescreen's, its cone and its map) */
		for (i = 0; i < n; i++)
			if ((t[i].address >= 0x8C1735A4u && t[i].address < 0x8C173700u)
				|| (t[i].address >= 0x8C173720u && t[i].address < 0x8C173800u))
				wr(t[i].address, t[i].value);
		for (i = 0; i < wn; i++)
			if ((wt[i].address >= 0x8C110000u && wt[i].address < 0x8C173500u)
				|| (wt[i].address >= 0x8C0C9D50u && wt[i].address < 0x8C0C9D60u))
				wr(wt[i].address, wt[i].value);
		for (k = 0; k < sizeof(d) / sizeof(d[0]); k++)
			for (f = 0; f < sizeof(flags) / 4; f++)
				for (z = 0; z < sizeof(zs) / sizeof(zs[0]); z++)
					for (x = 0; x < sizeof(xs) / sizeof(xs[0]); x++)
					{
						static u32 snap[0x1000 / 4];
						u32 lights, marks, own_draws, own_model, own_r6, time_;
						const float at_z = zs[z], at_x = at_z > 0.0f ? xs[x] * at_z : 0.0f;
						const int in = at_z >= -10.0f && at_z <= d[k].lim * m
							&& (at_x / shapes[w] - at_z) * 1.4142f <= 10.0f;
						const int own = at_z >= -10.0f && at_z <= d[k].lim && (at_x - at_z) * 1.4142f <= 10.0f;
						u32 want;

						gfx_fade_z = at_z;
						gfx_fade_x = at_x;
						gfx_fade_wide = 0;
						wr(0x8C2F6834u, 0x1234u);
						for (i = 0; i < sizeof(lits) / sizeof(lits[0]); i++)
							wr(lits[i].at, lits[i].own);
						gfx_fade_object(d[k].fn, flags[f]);
						gfx_fade_draws = gfx_fade_lights = gfx_fade_marks = gfx_fade_model = 0;
						gfx_sh4(d[k].fn, 0x8C0B3124u, 0, GFX_FOBJ, 0.0f, 0.0f);
						for (j = 0; j < 0x1000u; j += 4)
							snap[j / 4] = rd(GFX_FOBJ + j);
						lights = gfx_fade_lights;
						marks = gfx_fade_marks;
						own_draws = gfx_fade_draws;
						own_model = gfx_fade_model;
						own_r6 = gfx_fade_r6;
						time_ = rd(0x8C2F6834u);

						gfx_fade_wide = w != 0;
						wr(0x8C2F6834u, 0x1234u);
						for (i = 0; i < sizeof(lits) / sizeof(lits[0]); i++)
							wr(lits[i].at, find(t, n, lits[i].at)->value);
						gfx_fade_object(d[k].fn, flags[f]);
						gfx_fade_draws = gfx_fade_lights = gfx_fade_marks = gfx_fade_model = 0;
						gfx_sh4(d[k].fn, 0x8C0B3124u, 0, GFX_FOBJ, 0.0f, 0.0f);
						for (j = 0; j < 0x1000u; j += 4)
							CHECK(rd(GFX_FOBJ + j) == snap[j / 4]);
						CHECK(gfx_fade_lights == lights && rd(0x8C2F6834u) == time_);
						CHECK(!on || (rd(0x8C1737A0u) == 0 && rd(0x8C1737A8u) == 0 && rd(0x8C173410u) == 0));
						if (!on || (own && !far_on))
						{
							CHECK(gfx_fade_draws == own_draws && gfx_fade_model == own_model
								&& gfx_fade_r6 == own_r6 && gfx_fade_marks == marks);
							continue;
						}
						/* (0x20, 0x100: gone, or not drawn) */
						want = !in || (flags[f] & 0x120u) ? 0 : at_z < d[k].nearest ? 0x111u : 0x222u;
						second += want && !own;
						CHECK((gfx_fade_draws != 0) == (want != 0) && gfx_fade_model == want);
						/* (the game's class, and past its fade's distance solid
						 * up to twice that, then fading to twice the limit) */
						if (want)
						{
							const float off = at_z < d[k].mid * m ? 0.0f
								: (d[k].mid * m - at_z) / (d[k].lim * m - d[k].mid * m);

							CHECK(gfx_fade_r6 == (u32)(at_z >= d[k].mid));
							if (at_z >= d[k].mid)
								CHECK(gfx_fade_alpha > off - 1e-5f && gfx_fade_alpha < off + 1e-5f);
						}
					}
	}
	CHECK(second > 0);
	title->wide(0, &wn);
	gfx_fade_on = gfx_fade_wide = 0;
	for (i = 0; i < sizeof(gfx_fades) / sizeof(gfx_fades[0]); i++)
		for (j = 0; j < gfx_fades[i].words; j++)
			wr(gfx_fades[i].at + j * 4, 0);
	for (j = 0; j < 0x1000u; j += 4)
		wr(GFX_FOBJ + j, 0);
	for (j = 0x8C173000u; j < 0x8C173800u; j += 4)
		wr(j, 0);
	for (j = 0x8C110000u; j < 0x8C130000u; j += 4)
		wr(j, 0);
	for (j = 0; j < 4; j++)
	{
		wr(0x8C0C9D50u + j * 4, 0);
		wr(0x8C1B90C8u + j * 4, 0);
		wr(0x8C1C8DD8u + j * 4, 0);
	}
	for (j = 0; j < 17; j++)
		wr(0x8C1B918Cu + j * 4, 0);
	wr(0x8C1B60D8u, 0);
	wr(0x8C1B60E0u, 0);
	wr(0x8C2FAD88u, 0);
	wr(0x8C2FAD8Cu, 0);
	wr(0x8C2F6834u, 0);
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
		const int far_off = v != 3, detail = v != 1;

		CHECK(find(t[v], count[v], 0x8C031370u)->value == (far_off ? 0x49CE4C80u : 0x48CE4C80u));
		CHECK(find(t[v], count[v], 0x8C03EA30u)->value == (far_off ? 0x4AAFC800u : 0x49AFC800u));
		CHECK((find(t[v], count[v], GFX_A + 8)->value == 0x8C2E2D10u) == far_off);
		CHECK((find(t[v], count[v], GFX_B + 8)->value == 0x8C2E2CFCu) == far_off);
		CHECK((find(t[v], count[v], GFX_C + 8)->value == 0x8C2E2D24u) == far_off);
		CHECK((find(t[v], count[v], GFX_TEST)->value != 0) == far_off);
		for (k = 0; k < GFX_LOOPS; k++)
			CHECK((find(t[v], count[v], gfx_loops[k].at)->value != gfx_loops[k].first) == far_off);
		for (k = 0; k < sizeof(gfx_lods) / sizeof(gfx_lods[0]); k++)
			CHECK((find(t[v], count[v], gfx_lods[k].address)->value > 0x7E000000u) == detail);
		CHECK((find(t[v], count[v], 0x8C2045F8u)->value == 0x5DDE0B6Bu) == detail);
		/* the drawings which pick a model by a distance: the near one always */
		for (k = 0; k < 4; k++)
			CHECK((find(t[v], count[v], gfx_car_sites[k].at)->value == gfx_car_sites[k].to) == detail
				&& (find(t[0], count[0], gfx_car_sites[k].at)->value == gfx_car_sites[k].own));
		/* Kogane-cho's draws: the code, and the game's own literals */
		CHECK((find(t[v], count[v], GFX_KOG)->value != 0) == detail);
		for (k = 0; k < 9; k++)
			CHECK(find(t[v], count[v], gfx_kog_sites[k].at)->value
				== (detail ? gfx_kog_sites[k].to : gfx_kog_sites[k].own));
	}
	for (k = 0; k < 37; k++)
		CHECK(find(t[0], count[0], GFX_KOG + (u32)k * 4)->value == 0);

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

	/* Kogane-cho's draws, run: where the object holds a detailed pair
	 * (+4 and +16 from its pick, and +8 there) it is the one sent on, to
	 * the texture list's call and the model's; else the game's own; the
	 * object is not written. 0x8C400000 is an object of the first kind
	 * (the pick at +0x90), 0x8C400200 of the second (+0x9C), 0x8C400400
	 * of the third (+0x98) */
	for (k = 0; k < 9; k++)
	{
		const u32 b = gfx_kog_sites[k].b, obj = 0x8C400000u + b * 0x10u;
		const int tex = gfx_kog_sites[k].tex;
		const u32 pick = tex ? 0xAA0u : 0xAA4u, near_ = tex ? 0xBB0u : 0xBB4u;
		unsigned g;

		for (g = 0; g < 4; g++)
		{
			/* (g: 1 no far, 2 no near model, 3 no near texture list) */
			u32 want = near_, snap[16], j;

			wr(obj + b, 0xAA4u);
			wr(obj + b + 4, 0xBB4u);
			wr(obj + b + 8, g == 1 ? 0 : 0xCC0u);
			wr(obj + b + 12, 0xAA0u);
			wr(obj + b + 16, 0xBB0u);
			if (g == 2)
				wr(obj + b + 4, 0);
			if (g == 3)
				wr(obj + b + 16, 0);
			if (g)
				want = pick;
			for (j = 0; j < 16; j++)
				snap[j] = rd(obj + b - 16 + j * 4);
			gfx_r14 = obj;
			gfx_kog_to = 0;
			gfx_sh4(gfx_kog_sites[k].to, 0x8C031040u, 0, tex ? 0xAA0u : 0xAA4u, 0.0f, 0.0f);
			CHECK(gfx_kog_to == gfx_kog_sites[k].own);
			CHECK(gfx_kog_r4 == want);
			for (j = 0; j < 16; j++)
				CHECK(rd(obj + b - 16 + j * 4) == snap[j]);
		}
	}
	gfx_r14 = 0;

	/* The objects which pick a model by their distance, run on the game's
	 * own code: off, the near one within the distance and the far one
	 * past it; the detailed models, the near one always, with the object
	 * the game's (the first drawing keeps its pick, +0xA8, as it always
	 * did) */
	for (k = 0; k < 3; k++)
	{
		const u32 obj = 0x8C400800u, near_m = 0xAC0u, far_m = 0xB00u, near_t = 0xAD0u, far_t = 0xB10u;
		unsigned d;

		for (i = 0; i < gfx_cars[k].words; i++)
			wr(gfx_cars[k].at + (u32)i * 4, gfx_cars[k].code[i]);
		for (v = 0; v < 2; v++)
		{
			/* (v 0: the option's off, 1: the detailed models) */
			static const u32 sites[3][2] = {{0x8C091FD4u, 0x8C091FF4u},
				{0x8C0F876Au, 0}, {0x8C0FC802u, 0}};
			unsigned s2;

			for (s2 = 0; s2 < 2; s2++)
			{
				const u32 a = sites[k][s2];
				const pdc_patch_write_t *w;
				u32 word;

				if (!a)
					continue;
				w = find(t[v ? 3 : 0], count[v ? 3 : 0], a);
				CHECK(w && w->bits == 16);
				word = rd(a & ~3u);
				word = (a & 2u) ? (word & 0xFFFFu) | ((u32)w->value << 16)
					: (word & 0xFFFF0000u) | w->value;
				wr(a & ~3u, word);
			}
			for (d = 0; d < 2; d++)
			{
				u32 snap[64], j;
				u32 want_m, want_t;

				for (j = 0; j < 64; j++)
					wr(obj + j * 4, 0);
				wr(obj + 112, k == 0 ? 2u : 0u);
				wr(obj + (k == 0 ? 0xACu : 0xA0u), near_m);
				wr(obj + (k == 0 ? 0xB0u : 0xA4u), far_m);
				wr(obj + 0x98u, near_t);
				wr(obj + 0x9Cu, far_t);
				wr(obj + 0xB8u, 0x8C410000u);
				if (k == 2)
				{
					wr(obj + 0xA8u, 0xDD0u);
					wrf(0x8C20BB54u, 250.0f);
				}
				gfx_car_d2 = d ? 1.0e6f : 100.0f;
				for (j = 0; j < 64; j++)
					snap[j] = rd(obj + j * 4);
				gfx_r14 = 0;
				gfx_car_draws = 0;
				gfx_car_model = 0;
				gfx_kog_r4 = 0;
				gfx_car_on = 1;
				gfx_sh4(gfx_cars[k].at, 0x8C031040u, 0, obj, 0.0f, 0.0f);
				gfx_car_on = 0;
				CHECK(gfx_car_draws == 1);
				want_m = (d && !v) ? far_m : near_m;
				want_t = (d && !v) ? far_t : near_t;
				CHECK(gfx_car_model == want_m);
				if (k)
					CHECK(gfx_kog_r4 == want_t);
				/* (the object: the first's pick, and nothing else) */
				for (j = 0; j < 64; j++)
					if (!(k == 0 && j * 4 == 0xA8u))
						CHECK(rd(obj + j * 4) == snap[j]);
				if (k == 0)
					CHECK(rd(obj + 0xA8u) == (d ? far_m : near_m));
			}
		}
	}
	gfx_r14 = 0;

	/* The walkers' test, run on the game's own code: off, the class by
	 * the game's figures (0 out of view, 1 within 20, 2 within 170, else 3,
	 * and out of view past 300); twice as far, by ge_walk, the class for
	 * twice the figures with r3 1 where the game's own is 0 (what the
	 * drawing puts in the walker's bit) and r1 ~1; the figures the test
	 * reads the game's, and nothing the game keeps written */
	{
		static const u32 addrs[] =
		{
			0x8C08A43Cu, 0x8C08A74Cu, 0x8C08A2E8u, 0x8C08A2ECu, 0x8C08A654u, 0x8C08A658u,
			0x8C08B668u, 0x8C08B678u, 0x8C08B67Cu, 0x8C08A4A4u, 0x8C08A4ACu, 0x8C08A4B0u,
			0x8C08A788u, 0x8C08A794u, 0x8C08A798u
		};
		static const float zs[] = {-50.0f, 10.0f, 30.0f, 100.0f, 250.0f, 450.0f, 700.0f};
		static const int own_c[] = {0, 1, 2, 2, 3, 0, 0};
		static const int wide_c[] = {0, 1, 1, 2, 2, 3, 0};
		static const u32 vars[] = {0x8C2C5B70u, 0x8C2C5B64u, 0x8C2C5B6Cu, 0x8C2C5B68u, 0x8C2C5B74u};
		const u32 obj = 0x8C400C00u;
		unsigned z;

		for (v = 0; v < 4; v++)
			for (k = 0; k < 41 + 1; k++)
				wr(0x8C173500u + (u32)k * 4, 0);
		for (i = 0; i < sizeof(gfx_walk_test) / 4; i++)
			wr(0x8C08B608u + (u32)i * 4, gfx_walk_test[i]);
		wrf(0x8C2C5B70u, 300.0f);
		wrf(0x8C2C5B64u, 20.0f);
		wrf(0x8C2C5B6Cu, 170.0f);
		wrf(0x8C2C5B68u, 0.05f);
		wrf(0x8C2C5B74u, 1.0f / 130.0f);
		/* (off, twice as far: the tables' words, the code and the figures) */
		for (v = 0; v < 4; v += 1)
		{
			for (k = 0; k < count[v]; k++)
			{
				const u32 a = t[v][k].address;
				unsigned j;
				int mine = (a >= 0x8C173500u && a < 0x8C1735A4u) || (a >= 0x8C173700u && a < 0x8C173720u);

				for (j = 0; j < sizeof(addrs) / 4; j++)
					mine = mine || a == addrs[j];
				if (mine)
					wr(a, t[v][k].value);
			}
			for (z = 0; z < sizeof(zs) / sizeof(zs[0]); z++)
			{
				u32 snap[5], r0, j;
				const int far_on = v == 1 || v == 2;

				for (j = 0; j < 5; j++)
					snap[j] = rd(vars[j]);
				gfx_walk_z = zs[z];
				gfx_walk_on = 1;
				if (far_on)
				{
					/* (the two calls' words: ge_walk, and the bit) */
					CHECK(rd(0x8C08A43Cu) == 0x8C173500u && rd(0x8C08A74Cu) == 0x8C173500u);
					CHECK(rd(0x8C08A2E8u) == 0x221902DEu && rd(0x8C08A2ECu) == 0x0D26223Bu
						&& rd(0x8C08A654u) == 0x221902DEu && rd(0x8C08A658u) == 0x0D26223Bu);
					gfx_walk_calls = 0;
					r0 = gfx_sh4(0x8C173500u, 0x8C031040u, 0, obj, 0.0f, 0.0f);
					CHECK((int)r0 == wide_c[z]);
					/* (Widescreen's flag: 1 for the game's own, then 0) */
					CHECK(gfx_walk_calls == 2 && gfx_walk_flag[0] == 1 && gfx_walk_flag[1] == 0);
					CHECK(gfx_ret_r3 == (own_c[z] == 0) && gfx_ret_r1 == 0xFFFFFFFEu);
					/* (the test's own figures back; the drawing's, doubled) */
					CHECK(rdf(0x8C173700u) == 300.0f && rdf(0x8C173704u) == 20.0f
						&& rdf(0x8C173708u) == 170.0f);
					CHECK(rdf(0x8C173710u) == 0.025f && rdf(0x8C173714u) == 340.0f
						&& rdf(0x8C173718u) == (1.0f / 130.0f) / 2.0f);
					CHECK(rdf(0x8C17370Cu) == 2.0f);
				}
				else
				{
					CHECK(rd(0x8C08A43Cu) == 0x8C08B608u && rd(0x8C08A2E8u) == 0x420102DEu);
					CHECK(rd(0x8C08B668u) == 0x8C2C5B70u && rd(0x8C08A4A4u) == 0x8C2C5B68u);
					r0 = gfx_sh4(0x8C08B608u, 0x8C031040u, 0, obj, 0.0f, 0.0f);
					CHECK((int)r0 == own_c[z]);
				}
				gfx_walk_on = 0;
				for (j = 0; j < 5; j++)
					CHECK(rd(vars[j]) == snap[j]);
			}
		}
		/* the shape's: Widescreen's lodw and its bit, or ge_walk twice as far */
		{
			size_t n;
			const pdc_patch_write_t *g;

			title->wide(2, &n);
			g = title->gfx(0, &n);
			CHECK(find(g, n, 0x8C08A43Cu)->value == 0x8C1732A8u && find(g, n, 0x8C08A2E8u)->value == 0x221902DEu);
			CHECK(find(g, n, 0x8C08B668u)->value == 0x8C2C5B70u);
			g = title->gfx(1, &n);
			CHECK(find(g, n, 0x8C08A43Cu)->value == 0x8C173500u && find(g, n, 0x8C08B668u)->value == 0x8C173700u);
			title->wide(0, &n);
			g = title->gfx(0, &n);
			CHECK(find(g, n, 0x8C08A43Cu)->value == 0x8C08B608u && find(g, n, 0x8C08A2E8u)->value == 0x420102DEu);
		}
		for (i = 0; i < 31; i++)
			wr(0x8C08B608u + (u32)i * 4, 0);
		for (k = 0; k < 5; k++)
			wr(vars[k], 0);
		for (k = 0; k < 8; k++)
			wr(0x8C173700u + (u32)k * 4, 0);
	}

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
			/* (the logic's and the drawing's first calls: the pass flag) */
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
	 * none for the logic's (0x8C058B4E, 0x8C05AD86: the signs, drawn by
	 * the option) or the calls whose drawing keeps what it saw (0x8C06DD08,
	 * 0x8C0C100A); all clear off */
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
	/* The sides, at 32:9, the camera at 0, 0 looking along z: a point half
	 * as far again to the side as ahead is in the picture for a call of the
	 * map and for the option's own code (jgr_gfx_sign), not for the logic's
	 * call, nor for any in the logic's pass; one three times is for none */
	{
		static const struct { u32 pr; float x; u32 pass; u32 want; } sides[] =
		{
			{0x8C04A3AAu, 1.5f, 0, 1}, {0x8C0960A8u, 1.5f, 0, 1}, {0x8C171900u, 1.5f, 0, 1},
			{0x8C058B4Eu, 1.5f, 0, 0}, {0x8C05AD86u, 1.5f, 0, 0}, {0x8C171900u, 1.5f, 1, 0},
			{0x8C058B4Eu, 0.5f, 0, 1}, {0x8C04A3AAu, 3.0f, 0, 0}, {0x8C171900u, -3.0f, 0, 0},
			{0x8C171900u, -1.5f, 0, 1}
		};

		wrf(0x8C2E2D90u, -0.767f);
		wrf(0x8C2E2D98u, 1.0f);
		wrf(0x8C2E2D9Cu, 0.767f);
		wrf(0x8C2E2DA4u, 1.0f);
		wrf(0x8C79F008u, 1.0f);
		for (k = 0; k < sizeof(sides) / sizeof(sides[0]); k++)
		{
			wrf(0x8C79F000u, sides[k].x);
			wr(0x8C173414u, sides[k].pass);
			CHECK(gfx_sh4(0x8C0C32CCu, sides[k].pr, 0, 0x8C79F000u, 0.0f, 0.0f) == sides[k].want);
		}
		wr(0x8C173414u, 0);
		for (k = 0; k < 6; k++)
			wr(0x8C2E2D90u + (u32)k * 4, 0);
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

/* The disc's own directory, as the test's discs have it: ISO9660's
 * volume descriptor at the high-density area's start (45166), the root
 * (a sector), and the game's directory, JETRADIO (a sector), with the
 * cities' archives and a stream of music */
#define ISO_PVD   45166u
#define ISO_ROOT  45200u   /* (sectors from 150) */
#define ISO_DIR   45201u
#define ISO_ADX   273422u
#define ISO_ADX_N 68u
static const struct { const char *name; u32 fad, bytes; } iso_files[] =
{
	{"STAGE3TXP_ZONE1.AFS;1", 462467u, 1048576u}, {"STAGE3TXP_ZONE2.AFS;1", 463229u, 1048576u},
	{"STAGE1TXP_AREA2.AFS;1", 453414u, 1048576u}, {"STAGE1TXP_AREA3.AFS;1", 453897u, 1048576u},
	{"HUM_M2.ADX;1", ISO_ADX, ISO_ADX_N * 2048u}
};
#define ISO_FILES (sizeof(iso_files) / sizeof(iso_files[0]))

/* a record of a directory at @r: its length */
static u32 iso_record(u8 *r, const char *name, u32 n, u32 lba, u32 bytes, int dir)
{
	const u32 len = (33u + n + 1u) & ~1u;

	memset(r, 0, len);
	r[0] = (u8)len;
	memcpy(r + 2, &lba, 4);
	memcpy(r + 10, &bytes, 4);
	r[25] = dir ? 2 : 0;
	r[32] = (u8)n;
	memcpy(r + 33, name, n);
	return len;
}

/* the directory's sector @fad to @p: whether it is one */
static int iso_sector(u8 *p, u32 fad)
{
	u32 o = 0, k, v;

	memset(p, 0, 2048);
	if (fad == ISO_PVD)
	{
		p[0] = 1;
		memcpy(p + 1, "CD001", 5);
		o = iso_record(p + 156, "\0", 1, ISO_ROOT, 2048u, 1);
		return o != 0;
	}
	if (fad == ISO_ROOT + 150u)
	{
		o += iso_record(p + o, "\0", 1, ISO_ROOT, 2048u, 1);
		o += iso_record(p + o, "\1", 1, ISO_ROOT, 2048u, 1);
		o += iso_record(p + o, "SEGA", 4, ISO_DIR + 7u, 2048u, 1);
		o += iso_record(p + o, "JETRADIO", 8, ISO_DIR, 2048u, 1);
		return 1;
	}
	if (fad == ISO_DIR + 150u)
	{
		o += iso_record(p + o, "\0", 1, ISO_DIR, 2048u, 1);
		o += iso_record(p + o, "\1", 1, ISO_ROOT, 2048u, 1);
		for (k = 0; k < ISO_FILES; k++)
		{
			v = (u32)strlen(iso_files[k].name);
			o += iso_record(p + o, iso_files[k].name, v, iso_files[k].fad - 150u, iso_files[k].bytes, 0);
		}
		return 1;
	}
	return 0;
}

/* A disc put in the drive (NULL: taken out): the Patch Manager makes its
 * list of the disc's files from the directory, as the core has it do
 * when a disc is opened, and a title's reads come from @disc */
static int (*disc_now)(u8 *to, u32 fad, u32 n);

static int disc_one(void *from, u8 *to, u32 fad)
{
	(void)from;
	return disc_now(to, fad, 1);
}

static void disc_put(int (*disc)(u8 *to, u32 fad, u32 n))
{
	disc_now            = disc;
	pdc_patch_disc_read = disc;
	if (disc)
		pdc_patch_disc_opened(disc_one, NULL, 45150u, 549300u, 0);
	else
		pdc_patch_disc_closed();
}

/* the disc of the cache's test: its directory, the rest the sectors
 * xc_sectors gives */
static u32 xc_byte(u32 fad, u32 i);
static int xc_disc(u8 *to, u32 fad, u32 n)
{
	u32 s, i;

	for (s = 0; s < n; s++)
		if (!iso_sector(to + s * 2048u, fad + s))
			for (i = 0; i < 2048u; i++)
				to[s * 2048u + i] = (u8)xc_byte(fad + s, i);
	return 1;
}

/* Expansion RAM Enhancements' disc cache, by its traps, against a BIOS
 * this test plays: a read not kept goes to the BIOS (the wrapper's
 * registers, returning through the cache's trap), the sectors kept when
 * the BIOS says it is done, the same read again done at once from what
 * is kept (the game's buffer filled, an id of the cache's, reported done
 * once with the bytes moved, then no request), a read part of one kept
 * served, one past it not, one across two kept served; music (what the
 * disc's directory calls .ADX) in a ring of its own, which the files do
 * not take; the oldest given up first, a read served from the older half
 * kept again: never a sector other than the disc's. */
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
	/* (the files' ring: main memory past the polygons, 3.5 MB of video
	 * memory, 4 MB of sound memory) */
	const u32 ring = (0x8E000000u - 0x8D810000u) / 2048u + 0x380000u / 2048u + 0x400000u / 2048u;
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
	/* the disc's directory, from the list made when the disc was put in:
	 * the music's file found, and no sector read for it by the title */
	disc_put(xc_disc);
	for (k = 0; k < 6; k++)
		pdc_patch_manager_vblank();
	CHECK(rd(0x8D80F000u) == 0x4A475244u && rd(0x8D80F004u) == 4 && rd(0x8D80F028u) == 1);
	CHECK(rd(0x8D80F080u) == ISO_ADX && rd(0x8D80F084u) == ISO_ADX + ISO_ADX_N);
	CHECK(rd(0x8D80F01Cu) == 0);
	/* (a state of before the core's list, saved in the title's own walk
	 * of the directory - its step 2, some of the music found: taken from
	 * the list, from the start) */
	wr(0x8D80F004u, 2);
	wr(0x8D80F028u, 7);
	wr(0x8D80F080u, 1000u);
	for (k = 0; k < 6; k++)
		pdc_patch_manager_vblank();
	CHECK(rd(0x8D80F004u) == 4 && rd(0x8D80F028u) == 1 && rd(0x8D80F01Cu) == 0);
	CHECK(rd(0x8D80F080u) == ISO_ADX && rd(0x8D80F084u) == ISO_ADX + ISO_ADX_N);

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
	/* across two kept apart: served */
	CHECK(xc_read(461400u, 50u, XC_BUF) == 0);
	CHECK(xc_read(461300u, 50u, XC_BUF) == 0);
	CHECK(xc_read(461350u, 50u, XC_BUF) == 0);
	CHECK(xc_read(461280u, 160u, XC_BUF) == 1);
	CHECK(xc_has(461280u, 160u, XC_BUF));
	/* music, twice: the second from what is kept */
	CHECK(xc_read(ISO_ADX, 17u, XC_BUF) == 0);
	CHECK(xc_read(ISO_ADX, 17u, XC_BUF + 0x10000u) == 1);
	CHECK(xc_has(ISO_ADX, 17u, XC_BUF + 0x10000u));
	/* more than there is room for: the oldest given up first, what is
	 * served always the disc's, the music still kept */
	for (k = 0; k < 16u; k++)
		CHECK(xc_read(120000u + k * 2000u, 1000u, XC_BUF) == 0);
	CHECK(xc_read(459808u, 1463u, XC_BUF) == 0);
	CHECK(xc_has(459808u, 1463u, XC_BUF));
	CHECK(xc_read(120000u + 15u * 2000u, 1000u, XC_BUF + 0x200000u) == 1);
	CHECK(xc_has(120000u + 15u * 2000u, 1000u, XC_BUF + 0x200000u));
	CHECK(xc_read(120000u, 1000u, XC_BUF) == 0);
	CHECK(xc_has(120000u, 1000u, XC_BUF));
	CHECK(xc_read(ISO_ADX, 17u, XC_BUF) == 1);
	CHECK(xc_has(ISO_ADX, 17u, XC_BUF));
	/* a read served from the older half of the ring kept again: it
	 * outlives what was read after it, as a ring's worth more is read */
	CHECK(xc_read(300000u, 500u, XC_BUF) == 0);
	for (k = 0; k < ring / 2u / 1000u + 1u; k++)
		CHECK(xc_read(310000u + k * 1000u, 1000u, XC_BUF) == 0);
	CHECK(xc_read(300000u, 500u, XC_BUF) == 1);
	for (k = 0; k < ring / 2u / 1000u + 1u; k++)
		CHECK(xc_read(330000u + k * 1000u, 1000u, XC_BUF) == 0);
	CHECK(xc_read(300000u, 500u, XC_BUF) == 1);
	CHECK(xc_has(300000u, 500u, XC_BUF));

	disc_put(NULL);
	pdc_patch_manager_set_xram(0);
	pdc_patch_manager_start(0, 0);
	RAM_SIZE  = 16u * 1024u * 1024u;
	VRAM_SIZE = 8u * 1024u * 1024u;
	free(vram.data);
	free(aica_ram.data);
	vram.data = aica_ram.data = NULL;
	vram.size = aica_ram.size = 0;
}

/* Fast I/O Enhancements, by its trap in the file library's gdFsReqRd32
 * (0x8C28527E, where the routine takes the drive's read from the
 * library's table), against a handle and a disc this test plays. A file's
 * read is done in the call - the game's buffer filled with the disc's
 * bytes and nothing beside it, the handle left as the library's server
 * leaves it when the drive has done (its place moved on, the bytes read,
 * no request, the status done), the library's purge of the cache called
 * as after the drive's request, and the routine sent on past its request
 * with what it returns in place - from anywhere in a file, to its end,
 * across two files; and left to the game's own routine, the handle and
 * the buffer untouched and the register the instruction loads loaded:
 * with the option off, with no disc or a real one, a stream (an .ADX
 * file, an ADX piece of a sound archive: from the disc's list and the
 * archive's table), no sectors, sectors the disc does not have, a buffer
 * that is not main memory, a read that is not by DMA, and a handle that
 * has a function to call at the end. The tests' own value: the read made
 * and then left to the drive, and what the drive leaves compared. With
 * Expansion RAM Enhancements: what its cache keeps is served from there,
 * the disc not read; anything else from the disc, and not kept. */
#define FIO_SITE    0x8C28527Eu
#define FIO_DONE    0x8C2852A2u
#define FIO_CHECK   0x8C2836CCu
#define FIO_HEAD    0x8C171000u
#define FIO_WORK    0x8C0FD000u
#define FIO_TABLE   0x8C0FD100u
#define FIO_HANDLE  0x8C0FE000u
#define FIO_BUF     0x8C400000u
#define FIO_STAGE   459808u
#define FIO_STAGE_N 1463u
#define FIO_ENEMY   (FIO_STAGE + FIO_STAGE_N)
#define FIO_SND     245000u
static unsigned fio_reads;
static u32 fio_wrong;   /* a sector the disc gives wrongly to the drive's read (0: none) */

static int fio_disc(u8 *to, u32 fad, u32 n)
{
	u32 s, i, o;

	fio_reads++;
	for (s = 0; s < n; s++)
	{
		u8 *p = to + s * 2048u;
		const u32 f = fad + s;

		memset(p, 0, 2048);
		if (f == ISO_PVD)
		{
			p[0] = 1;
			memcpy(p + 1, "CD001", 5);
			iso_record(p + 156, "\0", 1, ISO_ROOT, 2048u, 1);
		}
		else if (f == ISO_ROOT + 150u)
		{
			o  = iso_record(p, "\0", 1, ISO_ROOT, 2048u, 1);
			o += iso_record(p + o, "\1", 1, ISO_ROOT, 2048u, 1);
			o += iso_record(p + o, "JETRADIO", 8, ISO_DIR, 2048u, 1);
		}
		else if (f == ISO_DIR + 150u)
		{
			o  = iso_record(p, "\0", 1, ISO_DIR, 2048u, 1);
			o += iso_record(p + o, "\1", 1, ISO_ROOT, 2048u, 1);
			o += iso_record(p + o, "STAGE3.AFS;1", 12, FIO_STAGE - 150u, FIO_STAGE_N * 2048u, 0);
			o += iso_record(p + o, "ENEMY.AFS;1", 11, FIO_ENEMY - 150u, 100u * 2048u, 0);
			o += iso_record(p + o, "HUM_M2.ADX;1", 12, ISO_ADX - 150u, ISO_ADX_N * 2048u, 0);
			o += iso_record(p + o, "E_SND_SE.AFS;1", 14, FIO_SND - 150u, 300u * 2048u, 0);
		}
		else if (f == FIO_SND)
		{
			/* the archive's table: a piece of sound, a piece of ADX, a piece of sound */
			static const u32 table[8] = { 0x00534641u, 3u, 2048u, 20480u, 22528u, 40960u, 63488u, 5000u };

			memcpy(p, table, sizeof(table));
		}
		else
		{
			for (i = 0; i < 2048u; i++)
				p[i] = (u8)xc_byte(f, i);
			if (f == FIO_SND + 11u)
			{
				p[0] = 0x80;
				p[1] = 0x00;
			}
			if (f == fio_wrong)
				p[77] ^= 1;
		}
	}
	return 1;
}

/* the handle before a read of @n sectors from sector @place of the file
 * at @first, to @buf */
static void fio_handle(u32 first, u32 place, u32 end)
{
	memset(at(FIO_HANDLE), 0, 128);
	wr(FIO_HANDLE, FIO_WORK);
	wr(FIO_HANDLE + 8, first);
	wr(FIO_HANDLE + 16, 100000u);
	wr(FIO_HANDLE + 20, place);
	wr(FIO_HANDLE + 24, 0x1234u);
	wr(FIO_HANDLE + 36, end);
	wr(FIO_HANDLE + 60, 0x55u);
	_vmem_WriteMem16(FIO_HANDLE + 72, 9);
	_vmem_WriteMem16(FIO_HANDLE + 74, 9);
	_vmem_WriteMem16(FIO_HANDLE + 78, 1);
	_vmem_WriteMem16(FIO_HANDLE + 80, 9);
	wr(FIO_WORK + 12, FIO_TABLE);
	wr(FIO_WORK + 28, 0);
	wr(FIO_TABLE + 4, 0x8C2830B6u);
}

/* gdFsReqRd32 at its request: 1 when the read was done in the call, 0
 * when it was left to the game's own routine; either way every check of
 * what that leaves */
static int fio_read(u32 first, u32 place, u32 n, u32 buf, u32 end, u32 dma)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const u32 fad = first + place;
	const int main_memory = (buf & 0x1FFFFFFFu) >= 0x0C000000u && (buf & 0x1FFFFFFFu) < 0x0C000000u + RAM_SIZE;
	Sh4Context c;
	u8 before[128];
	u32 i;

	fio_handle(first, place, end);
	memcpy(before, at(FIO_HANDLE), 128);
	if (main_memory)
		memset(at(buf | 0x80000000u) - 64, 0xEE, (n < 0x4000u ? n : 0) * 2048u + 128u);
	memset(&c, 0, sizeof(c));
	c.r[14] = FIO_HANDLE;
	c.r[13] = n;
	c.r[12] = fad;
	c.r[6]  = buf;
	c.r[7]  = dma;
	c.r[5]  = n;
	c.r[3]  = FIO_TABLE;
	c.r[2]  = FIO_WORK;
	c.r[15] = XC_STACK;
	c.pr    = 0x8C29A12Eu;
	c.pc    = FIO_SITE + 2;
	CHECK(title->trap(0, FIO_SITE, &c));
	CHECK(c.r[14] == FIO_HANDLE && c.r[13] == n && c.r[15] == XC_STACK && c.r[6] == buf && c.r[7] == dma);
	if (c.pc != FIO_SITE + 2)
	{
		/* done: the library's purge of the cache over the buffer, as after
		 * the drive's request (not of a buffer named past the cache), back
		 * to the routine where it has made its request (the BIOS's server
		 * called, r12 not zero: it returns r13, the sectors) */
		if ((buf >> 28 & 0xEu) == 0xAu)
			CHECK(c.pc == FIO_DONE && c.pr == 0x8C29A12Eu);
		else
			CHECK(c.pc == ((buf & 31u) ? 0x8C28BD8Eu : 0x8C28BB32u) && c.pr == FIO_DONE
					&& c.r[4] == buf && c.r[5] == n * 2048u);
		CHECK(c.r[12] != 0);
		CHECK(rd(FIO_HANDLE + 60) == 0 && rd(FIO_HANDLE + 28) == n && rd(FIO_HANDLE + 24) == n * 2048u
				&& rd(FIO_HANDLE + 20) == place + n);
		CHECK(_vmem_ReadMem16(FIO_HANDLE + 80) == 1 && _vmem_ReadMem16(FIO_HANDLE + 74) == 2
				&& _vmem_ReadMem16(FIO_HANDLE + 72) == 0 && _vmem_ReadMem16(FIO_HANDLE + 78) == 1);
		/* (nothing else of the handle, nor of the library's: no read is
		 * under way) */
		CHECK(rd(FIO_HANDLE) == FIO_WORK && rd(FIO_HANDLE + 8) == first && rd(FIO_HANDLE + 16) == 100000u
				&& rd(FIO_HANDLE + 36) == end && rd(FIO_WORK + 28) == 0);
		for (i = 84; i < 128; i++)
			CHECK(*at(FIO_HANDLE + i) == 0);
		/* the disc's bytes, every one, and none beside them */
		CHECK(main_memory);
		for (i = 0; main_memory && i < n; i++)
		{
			static u8 sector[2048];
			const unsigned reads = fio_reads;

			fio_disc(sector, fad + i, 1);
			fio_reads = reads;
			if (memcmp(at((buf | 0x80000000u) + i * 2048u), sector, 2048) != 0)
				break;
		}
		CHECK(!main_memory || i == n);
		for (i = 1; main_memory && i <= 64; i++)
			CHECK(*at((buf | 0x80000000u) - i) == 0xEE && *at((buf | 0x80000000u) + n * 2048u - 1 + i) == 0xEE);
		return 1;
	}
	/* the game's own: mov.l @(4,r3),r1, and on; nothing touched */
	CHECK(c.r[1] == 0x8C2830B6u && c.r[12] == fad && c.pr == 0x8C29A12Eu);
	CHECK(memcmp(before, at(FIO_HANDLE), 128) == 0);
	return 0;
}

/* (a read left to the game has written nothing to the buffer) */
static int fio_clean(u32 buf, u32 n)
{
	u32 i;

	for (i = 0; i < n * 2048u; i++)
		if (*at(buf + i) != 0xEE)
			return 0;
	return 1;
}

/* Fast I/O Enhancements, a read ended in the call: ADXF's handle, the one
 * below and the file library's, as a read just begun has them, and the
 * two servers' steps as the library's code makes them (0x8C298DA4,
 * 0x8C29A174), called here where the trap sends the SH4. */
#define FEND_SITE   0x8C298CE4u
#define FEND_CARD   0x8C02464Au
#define FEND_ADXF   0x8C345560u
#define FEND_GDCI   0x8C34B29Cu
#define FEND_GDFS   0x8C2BA2E8u
#define FEND_QUEUE  0x8C2FEFF0u
#define FEND_SCREEN 0x8C2E7140u
#define FEND_BUILD  0x8C2E7184u
#define FEND_BUSY   0x8C33C73Cu
static unsigned fend_stuck;   /* the step below makes no request */
static unsigned fend_drive;   /* its request is the drive's to end */

static void fend_begin(void)
{
	memset(at(FEND_ADXF), 0, 48);
	memset(at(FEND_GDCI), 0, 100);
	memset(at(FEND_GDFS), 0, 84);
	*at(FEND_ADXF)     = 1;
	*at(FEND_ADXF + 1) = 2;
	wr(FEND_ADXF + 4, FEND_GDCI);
	wr(FEND_ADXF + 8, FEND_QUEUE);
	*at(FEND_GDCI)     = 1;
	*at(FEND_GDCI + 1) = 2;
	wr(FEND_GDCI + 8, FEND_GDFS);
	wr(FEND_SCREEN, 0x8C48B7A0u);
	wr(FEND_BUILD, 0);
	wr(0x8C298DECu, 0x8C2977CCu);
	fend_stuck = fend_drive = 0;
}

/* One step, of the server the SH4 was sent to: 0 if it was sent to none */
static int fend_step(Sh4Context *c)
{
	if (c->pc == 0x8C29A174u && c->r[4] == FEND_GDCI && c->pr == FEND_SITE)
	{
		if (*at(FEND_GDCI + 1) != 2 || fend_stuck)
			return 1;
		if (!*at(FEND_GDCI + 2))
		{
			/* its request: done in the call, or the drive's */
			*at(FEND_GDCI + 2) = 1;
			_vmem_WriteMem16(FEND_GDFS + 80, fend_drive ? 2 : 1);
		}
		else if (_vmem_ReadMem16(FEND_GDFS + 80) == 1)
		{
			*at(FEND_GDCI + 2) = 0;
			*at(FEND_GDCI + 1) = 3;
		}
		return 1;
	}
	if (c->pc == 0x8C298DA4u && c->r[4] == FEND_ADXF && c->pr == FEND_SITE)
	{
		if (*at(FEND_ADXF + 1) == 2 && (*at(FEND_ADXF + 1) = *at(FEND_GDCI + 1)) != 2)
		{
			wr(FEND_ADXF + 4, 0);
			wr(FEND_ADXF + 8, 0);
		}
		return 1;
	}
	return 0;
}

/* The trap from a read's start to where it goes on: the steps called, or
 * -1 if the SH4 is sent anywhere else or a register it keeps is changed */
static int fend_run(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	Sh4Context c;
	int steps = 0;

	memset(&c, 0, sizeof(c));
	c.r[14] = FEND_ADXF;
	c.r[13] = FIO_BUF;
	c.r[12] = FEND_QUEUE;
	c.r[11] = 16;
	c.r[15] = XC_STACK;
	c.pr    = 0x8C0168A2u;
	for (;;)
	{
		c.pc = FEND_SITE + 2;
		if (!title->trap(0, FEND_SITE, &c) || c.r[14] != FEND_ADXF || c.r[13] != FIO_BUF
				|| c.r[12] != FEND_QUEUE || c.r[11] != 16 || c.r[15] != XC_STACK || steps > 200)
			return -1;
		if (c.pc == FEND_SITE + 2)
			return c.r[3] == 0x8C2977CCu && (steps || c.pr == 0x8C0168A2u) ? steps : -1;
		if (!fend_step(&c))
			return -1;
		steps++;
	}
}

static void fast_end_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	static u8 before[232];
	Sh4Context c;
	u32 ended;

	memset(mem, 0, MEM_SIZE);
	program();
	wr(0x8C024744u, 0x8C28E2E4u);
	disc_put(fio_disc);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_loaded() != 0);
	CHECK(_vmem_ReadMem16(FEND_SITE) == PDC_PATCH_TRAP && _vmem_ReadMem16(FEND_CARD) == PDC_PATCH_TRAP);

	/* the loading screen up: the one below twice (its request, what it
	 * read), then ADXF's, which ends the read and gives its handles back */
	fend_begin();
	CHECK(fend_run() == 3);
	CHECK(*at(FEND_ADXF + 1) == 3 && rd(FEND_ADXF + 4) == 0 && rd(FEND_ADXF + 8) == 0
			&& *at(FEND_GDCI + 1) == 3 && *at(FEND_GDCI + 2) == 0);
	CHECK(rd(FIO_HEAD + 44) == 0 && rd(FIO_HEAD + 48) == 1);
	/* (a read the one below had ended already: ADXF's alone) */
	fend_begin();
	*at(FEND_GDCI + 1) = 3;
	CHECK(fend_run() == 1 && *at(FEND_ADXF + 1) == 3 && rd(FIO_HEAD + 48) == 2);
	/* (and one that ended in an error is ended as one) */
	fend_begin();
	*at(FEND_GDCI + 1) = 4;
	CHECK(fend_run() == 1 && *at(FEND_ADXF + 1) == 4 && rd(FIO_HEAD + 48) == 3);
	ended = rd(FIO_HEAD + 48);

	/* left to the vertical blank, nothing called and nothing touched:
	 * no loading screen; a stage being built; a read that is not under
	 * way; a queue of the caller's; no queue; no handle below, or one
	 * that is no memory of the game's; no handle of the file library's */
#define FEND_LEFT(set) do { fend_begin(); set; \
		memcpy(before, at(FEND_ADXF), 48); memcpy(before + 48, at(FEND_GDCI), 100); \
		memcpy(before + 148, at(FEND_GDFS), 84); \
		CHECK(fend_run() == 0); \
		CHECK(!memcmp(before, at(FEND_ADXF), 48) && !memcmp(before + 48, at(FEND_GDCI), 100) \
				&& !memcmp(before + 148, at(FEND_GDFS), 84)); \
		CHECK(rd(FIO_HEAD + 44) == 0 && rd(FIO_HEAD + 48) == ended); } while (0)
	FEND_LEFT(wr(FEND_SCREEN, 0));
	FEND_LEFT(wr(FEND_BUILD, 0x8C48B8E0u));
	FEND_LEFT(*at(FEND_ADXF + 1) = 1);
	FEND_LEFT(*at(FEND_ADXF + 1) = 3);
	FEND_LEFT(*at(FEND_ADXF + 2) = 1);
	FEND_LEFT(wr(FEND_ADXF + 8, 0));
	FEND_LEFT(wr(FEND_ADXF + 4, 0));
	FEND_LEFT(wr(FEND_ADXF + 4, 0x00000010u));
	FEND_LEFT(wr(FEND_ADXF + 4, 0x8CFFFFF0u));
	FEND_LEFT(wr(FEND_GDCI + 8, 0));
	FEND_LEFT(wr(FEND_GDCI + 8, 0xA5000000u));
	/* (a request of the drive's already under way) */
	FEND_LEFT((*at(FEND_GDCI + 2) = 1, _vmem_WriteMem16(FEND_GDFS + 80, 2)));
	/* (ADXF's handle no memory of the game's) */
	memset(&c, 0, sizeof(c));
	c.r[14] = 0x00000020u;
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == FEND_SITE + 2 && c.r[3] == 0x8C2977CCu);

	/* a request the drive is to end (a stream's, a read the hook leaves):
	 * the one step that made it, and the rest is the vertical blank's */
	fend_begin();
	fend_drive = 1;
	CHECK(fend_run() == 1);
	CHECK(*at(FEND_ADXF + 1) == 2 && rd(FEND_ADXF + 4) == FEND_GDCI && *at(FEND_GDCI + 1) == 2
			&& *at(FEND_GDCI + 2) == 1);
	CHECK(rd(FIO_HEAD + 44) == 0 && rd(FIO_HEAD + 48) == ended);
	/* a step that makes no request is not called for ever */
	fend_begin();
	fend_stuck = 1;
	CHECK(fend_run() == 64 && *at(FEND_ADXF + 1) == 2 && rd(FIO_HEAD + 44) == 0 && rd(FIO_HEAD + 48) == ended);

	/* a state saved with a step under way: loaded with the option off the
	 * step comes back to the game's own instruction, and with it on to
	 * the trap, which goes on from what the handles say */
	fend_begin();
	memset(&c, 0, sizeof(c));
	c.r[14] = FEND_ADXF;
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == 0x8C29A174u && c.pr == FEND_SITE);
	CHECK(rd(FIO_HEAD + 44) == 1);
	CHECK(fend_step(&c));
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_loaded() != 0);
	CHECK(_vmem_ReadMem16(FEND_SITE) == 0xD341u && _vmem_ReadMem16(FEND_CARD) == 0xD03Eu);
	memcpy(before, at(FEND_ADXF), 48);
	memcpy(before + 48, at(FEND_GDCI), 100);
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == FEND_SITE + 2 && c.r[3] == 0x8C2977CCu);
	CHECK(!memcmp(before, at(FEND_ADXF), 48) && !memcmp(before + 48, at(FEND_GDCI), 100));
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	c.pc = FEND_SITE + 2;
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == 0x8C29A174u && fend_step(&c));
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == 0x8C298DA4u && fend_step(&c));
	CHECK(title->trap(0, FEND_SITE, &c) && c.pc == FEND_SITE + 2 && *at(FEND_ADXF + 1) == 3);
	CHECK(rd(FIO_HEAD + 44) == 0 && rd(FIO_HEAD + 48) == ended + 1);

	/* the memory card's notice: while a card is being read the game's
	 * question waits a turn; then, and with the option off, its own */
	wr(FEND_BUSY, 0);
	wr(FEND_BUSY + 64, 0);
	memset(&c, 0, sizeof(c));
	c.r[14] = 0x8C48B880u;
	CHECK(title->trap(0, FEND_CARD, &c) && c.pc == FEND_CARD + 2 && c.r[0] == 0x8C28E2E4u);
	wr(FEND_BUSY, 1);
	c.r[0] = 7;
	CHECK(title->trap(0, FEND_CARD, &c) && c.pc == 0x8C02473Au && c.r[0] == 7 && c.r[14] == 0x8C48B880u);
	wr(FEND_BUSY, 0);
	wr(FEND_BUSY + 64, 1);
	CHECK(title->trap(0, FEND_CARD, &c) && c.pc == 0x8C02473Au);
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	CHECK(title->trap(0, FEND_CARD, &c) && c.pc == FEND_CARD + 2 && c.r[0] == 0x8C28E2E4u);
	/* (and a read with the option off: the game's own, the screen up or not) */
	fend_begin();
	memcpy(before, at(FEND_ADXF), 48);
	CHECK(fend_run() == 0 && !memcmp(before, at(FEND_ADXF), 48));
	wr(FEND_BUSY + 64, 0);
	disc_put(NULL);
}

static void fast_io_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	const pdc_patch_write_t *on, *off, *own;
	size_t on_n = 0, off_n = 0, n = 0;
	Sh4Context c;
	unsigned reads;
	u32 k;

	CHECK(title->option_fast_io && !strcmp(title->option_fast_io, "patch_jgr_fast_io"));
	on  = title->fast_io(1, &on_n);
	off = title->fast_io(0, &off_n);
	own = title->fast_io(2, &n);
	CHECK(on && off && own && on_n == 4 && off_n == 4 && n == 4 && !title->fast_io(3, &n) && n == 0);
	CHECK(on[0].address == FIO_SITE && on[0].value == PDC_PATCH_TRAP && on[0].bits == 16
			&& off[0].address == FIO_SITE && off[0].value == 0x5131u && off[0].bits == 16);
	CHECK(on[1].address == FIO_CHECK && on[1].value == 0x63A2u && off[1].value == 0x63A2u
			&& own[0].value == PDC_PATCH_TRAP && own[1].address == FIO_CHECK && own[1].value == PDC_PATCH_TRAP);
	/* (ADXF's read and the memory card's notice: not with the tests' own
	 * value, whose reads the drive ends) */
	CHECK(on[2].address == FEND_SITE && on[2].value == PDC_PATCH_TRAP && on[2].bits == 16
			&& off[2].value == 0xD341u && own[2].address == FEND_SITE && own[2].value == 0xD341u);
	CHECK(on[3].address == FEND_CARD && on[3].value == PDC_PATCH_TRAP && on[3].bits == 16
			&& off[3].value == 0xD03Eu && own[3].address == FEND_CARD && own[3].value == 0xD03Eu);

	/* the option off; and on with no disc, and with a real one in a drive:
	 * the game's own routine */
	memset(mem, 0, MEM_SIZE);
	program();
	disc_put(fio_disc);
	pdc_patch_manager_set_fast_io(0);
	CHECK(pdc_patch_manager_start(0, 0) == 0);
	CHECK(fio_read(FIO_STAGE, 0, 16u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 16u));
	disc_put(NULL);
	pdc_patch_manager_set_fast_io(1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 0);
	CHECK(fio_read(FIO_STAGE, 0, 16u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 16u));
	disc_now            = fio_disc;
	pdc_patch_disc_read = fio_disc;
	pdc_patch_disc_opened(disc_one, NULL, 45150u, 549300u, 1);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 0);
	CHECK(fio_read(FIO_STAGE, 0, 16u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 16u));
	/* (nothing of the game's memory written by any of it, the counts'
	 * place included) */
	CHECK(rd(FIO_HEAD) == 0);

	/* on, with the disc an image: a whole file in one read, by one read
	 * of the disc */
	disc_put(fio_disc);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 1 && pdc_patch_fast_io());
	CHECK(pdc_patch_manager_loaded() != 0);
	CHECK(_vmem_ReadMem16(FIO_SITE) == PDC_PATCH_TRAP && _vmem_ReadMem16(FIO_CHECK) == 0x63A2u);
	reads = fio_reads;
	CHECK(fio_read(FIO_STAGE, 0, FIO_STAGE_N, FIO_BUF, 0, 1) == 1);
	CHECK(fio_reads == reads + 1);
	CHECK(rd(FIO_HEAD) == 0x4A475246u && rd(FIO_HEAD + 4) == 1 && rd(FIO_HEAD + 8) == FIO_STAGE_N);
	/* from the middle of it, one sector, its last; by another name of
	 * main memory; where a buffer the game aligned to 32 bytes is */
	CHECK(fio_read(FIO_STAGE, 100u, 40u, FIO_BUF, 0, 1) == 1);
	CHECK(fio_read(FIO_STAGE, 7u, 1u, 0x0C500000u, 0, 1) == 1);
	CHECK(fio_read(FIO_STAGE, FIO_STAGE_N - 1u, 1u, 0xAC500020u, 0, 1) == 1);
	CHECK(fio_read(FIO_STAGE, 3u, 2u, 0x8C500004u, 0, 1) == 1);
	/* across the end of a file into the next (the library does not ask:
	 * the disc's sectors all the same) */
	CHECK(fio_read(FIO_STAGE, FIO_STAGE_N - 10u, 15u, FIO_BUF, 0, 1) == 1);
	/* a sound archive's pieces that are not ADX, and a read that begins in
	 * one and goes on into the ADX piece */
	CHECK(fio_read(FIO_SND, 0, 1u, FIO_BUF, 0, 1) == 1);
	CHECK(fio_read(FIO_SND, 1u, 10u, FIO_BUF, 0, 1) == 1);
	CHECK(fio_read(FIO_SND, 31u, 3u, FIO_BUF, 0, 1) == 1);
	CHECK(fio_read(FIO_SND, 5u, 12u, FIO_BUF, 0, 1) == 1);
	CHECK(rd(FIO_HEAD + 4) == 10 && rd(FIO_HEAD + 12) == 0);

	/* the streams are the drive's: the music's file, anywhere in it, and
	 * the archive's ADX piece */
	reads = fio_reads;
	CHECK(fio_read(ISO_ADX, 0, 17u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 17u));
	CHECK(fio_read(ISO_ADX, ISO_ADX_N - 1u, 1u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 1u));
	CHECK(fio_read(FIO_SND, 11u, 20u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 20u));
	CHECK(fio_read(FIO_SND, 30u, 1u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 1u));
	CHECK(rd(FIO_HEAD + 12) == 4 && rd(FIO_HEAD + 16) == 39);
	/* (what is past the music's file is not music) */
	CHECK(fio_read(ISO_ADX, ISO_ADX_N, 2u, FIO_BUF, 0, 1) == 1);
	/* no sectors; sectors the disc does not have (past its end, from
	 * before its volume); more than a read ever is */
	CHECK(fio_read(FIO_STAGE, 0, 0, FIO_BUF, 0, 1) == 0);
	CHECK(fio_read(549290u, 0, 20u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 20u));
	CHECK(fio_read(549300u, 0, 1u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 1u));
	CHECK(fio_read(45000u, 0, 4u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 4u));
	CHECK(fio_read(FIO_STAGE, 0, 0x4001u, FIO_BUF, 0, 1) == 0);
	CHECK(fio_read(0xFFFFFFF0u, 0, 32u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 32u));
	/* a buffer that is not main memory, or not all in it */
	CHECK(fio_read(FIO_STAGE, 0, 4u, 0x8D000000u, 0, 1) == 0);
	CHECK(fio_read(FIO_STAGE, 0, 4u, 0xA5000000u, 0, 1) == 0);
	CHECK(fio_read(FIO_STAGE, 0, 4u, 0x8CFFF000u, 0, 1) == 0);
	CHECK(fio_read(FIO_STAGE, 0, 4u, 0x00200000u, 0, 1) == 0);
	/* a read that is not by DMA; a handle with a function for the end */
	CHECK(fio_read(FIO_STAGE, 0, 4u, FIO_BUF, 0, 0) == 0 && fio_clean(FIO_BUF, 4u));
	CHECK(fio_read(FIO_STAGE, 0, 4u, FIO_BUF, 0x8C010000u, 1) == 0 && fio_clean(FIO_BUF, 4u));
	/* (none of them read the disc) */
	CHECK(fio_reads == reads + 1);
	/* a handle that is no memory of the game's: the game's own routine */
	memset(&c, 0, sizeof(c));
	c.r[14] = 0x00000010u;
	c.r[13] = 4;
	c.r[12] = FIO_STAGE;
	c.r[6]  = FIO_BUF;
	c.r[7]  = 1;
	c.r[3]  = FIO_TABLE;
	CHECK(title->trap(0, FIO_SITE, &c) && c.pc == FIO_SITE + 2 && c.r[1] == 0x8C2830B6u);

	/* a state saved with the option on has no read under way: loaded with
	 * the option off, the game's own words are back at once, and a trap
	 * the SH4 was at is the game's own instruction */
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
	CHECK(fio_read(FIO_STAGE, 0, 16u, FIO_BUF, 0, 1) == 0 && fio_clean(FIO_BUF, 16u));
	CHECK(pdc_patch_manager_loaded() != 0);
	CHECK(_vmem_ReadMem16(FIO_SITE) == 0x5131u && _vmem_ReadMem16(FIO_CHECK) == 0x63A2u);

	/* the tests' own value: the read made, then left to the drive, and
	 * what the drive leaves compared with it when the library finds the
	 * drive has done */
	pdc_patch_manager_set_fast_io(2);
	pdc_patch_manager_start(0, 0);
	CHECK(pdc_patch_manager_fast_io() == 2);
	wr(FIO_HEAD, 0);
	for (k = 0; k < 2; k++)
	{
		u8 *p = at(FIO_BUF);
		u32 i;

		fio_handle(FIO_STAGE, 0, 0);
		memset(&c, 0, sizeof(c));
		c.r[14] = FIO_HANDLE;
		c.r[13] = 8;
		c.r[12] = FIO_STAGE;
		c.r[6]  = FIO_BUF;
		c.r[7]  = 1;
		c.r[3]  = FIO_TABLE;
		CHECK(title->trap(0, FIO_SITE, &c) && c.pc == FIO_SITE + 2 && c.r[1] == 0x8C2830B6u);
		for (i = 0; i < 8u * 2048u; i++)
			if (p[i] != (u8)xc_byte(FIO_STAGE + i / 2048u, i % 2048u))
				break;
		CHECK(i == 8u * 2048u && rd(FIO_HANDLE + 60) == 0x55u);
		/* (the drive: the same sectors, the second time one of them wrong) */
		fio_wrong = k ? FIO_STAGE + 3u : 0;
		fio_disc(p, FIO_STAGE, 8u);
		fio_wrong = 0;
		wr(0x8C0FF200u, 0x4000u);
		c.r[10] = 0x8C0FF200u;
		c.r[3]  = 0;
		CHECK(title->trap(0, FIO_CHECK, &c) && c.pc == FIO_CHECK + 2 && c.r[3] == 0x4000u);
		CHECK(rd(FIO_HEAD + 20) == k + 1 && rd(FIO_HEAD + 24) == k);
	}
	/* (a read done that was not noted: nothing to compare) */
	CHECK(title->trap(0, FIO_CHECK, &c) && rd(FIO_HEAD + 20) == 2 && rd(FIO_HEAD + 24) == 1);

	/* With Expansion RAM Enhancements: what its cache keeps is read from
	 * where it is kept, the disc not read; anything else from the disc,
	 * once, and not kept */
	vram.size = 16u * 1024u * 1024u;
	vram.data = (u8 *)calloc(1, vram.size);
	aica_ram.size = 8u * 1024u * 1024u;
	aica_ram.data = (u8 *)calloc(1, aica_ram.size);
	if (vram.data && aica_ram.data)
	{
		memset(mem, 0, MEM_SIZE);
		program();
		wr(0x8C0000BCu, XC_VECTOR);
		RAM_SIZE  = 32u * 1024u * 1024u;
		VRAM_SIZE = 16u * 1024u * 1024u;
		pdc_patch_manager_set_xram(1);
		pdc_patch_manager_set_fast_io(1);
		CHECK(pdc_patch_manager_start(0, 0) == 0);
		CHECK(pdc_patch_manager_xram() == 1 && pdc_patch_manager_fast_io() == 1);
		pdc_patch_manager_vblank();
		/* (kept by the cache: a read the drive made, as before the option) */
		CHECK(xc_read(FIO_ENEMY, 50u, XC_BUF) == 0);
		reads = fio_reads;
		CHECK(fio_read(FIO_ENEMY, 0, 50u, FIO_BUF, 0, 1) == 1);
		CHECK(fio_read(FIO_ENEMY, 10u, 20u, FIO_BUF, 0, 1) == 1);
		CHECK(fio_reads == reads);
		/* (not kept: from the disc, each time, and the cache's list as it was) */
		k = rd(0x8D800000u + 240u + 12u);
		CHECK(fio_read(FIO_STAGE, 0, 64u, FIO_BUF, 0, 1) == 1);
		CHECK(fio_read(FIO_STAGE, 0, 64u, FIO_BUF, 0, 1) == 1);
		CHECK(fio_reads == reads + 2 && rd(0x8D800000u + 240u + 12u) == k);
		/* (the music is the drive's, and the cache's to keep, as ever) */
		CHECK(fio_read(ISO_ADX, 0, 17u, FIO_BUF, 0, 1) == 0);
		CHECK(xc_read(ISO_ADX, 17u, XC_BUF) == 0);
		CHECK(xc_read(ISO_ADX, 17u, XC_BUF) == 1);
		/* (in the upper memory the machine has) */
		CHECK(fio_read(FIO_STAGE, 0, 4u, 0x8D400000u, 0, 1) == 1);
		pdc_patch_manager_set_xram(0);
		RAM_SIZE  = 16u * 1024u * 1024u;
		VRAM_SIZE = 8u * 1024u * 1024u;
	}
	else
		fails++;
	free(vram.data);
	free(aica_ram.data);
	vram.data = aica_ram.data = NULL;
	vram.size = aica_ram.size = 0;
	disc_put(NULL);
	pdc_patch_manager_set_fast_io(0);
	pdc_patch_manager_start(0, 0);
}

/* Expansion RAM Enhancements: the init's call of njInitVertexBuffer sent
 * to xram_vb, which is run here by its instructions against a library
 * that records how it is called: the allocation the library would have
 * made, made once and kept; the library given the buffer in the upper
 * 16 MB, large enough for what it is asked for and short of the disc
 * cache's list, through njSetVertexBuffer's two words; the call's
 * arguments the game's but for the larger lists; the stack and pr as the
 * game left them. Off, the game's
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
		else if (off[i].address == 0x8C030EDAu)
			/* (the end of Shibuya-cho's loop of blocks: a trap) */
			CHECK(off[i].bits == 16 && off[i].value == 0x7F0Cu && on[i].value == PDC_PATCH_TRAP);
		else if (off[i].address == 0x8C030F60u || off[i].address == 0x8C0392D8u
				|| off[i].address == 0x8C04833Cu || off[i].address == 0x8C05C25Cu
				|| off[i].address == 0x8C05C410u)
			/* (the drawing's calls of the cities' tests: to the traps) */
			CHECK((off[i].value == 0x8C05DA64u || off[i].value == 0x8C05DB8Cu || off[i].value == 0x8C096374u)
					&& on[i].value >= 0x8C1700C0u && on[i].value < 0x8C1700D4u);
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
	/* the arguments: four times the opaque list and punch-through, the
	 * modifiers' lists 400,000 each, the translucent the game's; the stack
	 * and pr the game's */
	CHECK(xram_init_r[0] == 1000000u && xram_init_r[1] == 400000u && xram_init_r[2] == (u32)-100000
			&& xram_init_r[3] == 400000u && xram_init_r[4] == 200000u);
	CHECK(xram_init_sp == 0x8C00F000u && xram_init_pr == 0x8C0141DAu);
	/* njSetVertexBuffer's words: the upper 16 MB, room for it all (the
	 * library wants its words and 224 bytes, the translucent list's 100) */
	size_need = (1000000u + 400000u + 100u + 400000u + 200000u) * 4u + 224u;
	CHECK(rd(0x8C2AD498u) == 0xAD000000u);
	CHECK(rd(0x8C2AD49Cu) >= size_need);
	/* (and ends before the disc cache's list, at 0x0D800000) */
	CHECK(0x0D000000u + rd(0x8C2AD49Cu) <= 0x0D800000u);
}

/* ---- Expansion RAM Enhancements: a city's sections kept ----
 *
 * The cities' tests of a part as the game's code has them (the halfwords
 * below, the disc's: jgr_disc.sh holds them to its boot file), run by a
 * small SH4 of the test's against every status of the sections: the
 * drawing's traps answer the same with nothing kept. Then a city of the
 * test's (Benten-cho's table, units of a disc the test plays): the disc's
 * directory read, the archives' tables, its units read to the top of
 * video memory 16 sectors a vertical blank, once, the textures' entries (a VQ texture, a small VQ one - its codebook 2 KB
 * from its indices - and a twiddled one), the section not loaded set to
 * them and the one loaded left the game's, the drawing's test saying 2
 * for a block kept, a load begun and stopped set again, a loaded section
 * the game's, a unit the disc does not have never drawn, the room of the
 * library's lists; and Shibuya-cho's: an entry two sections set to two
 * textures, set for a block of the section drawn and put back for one of
 * the game's, at the loop's end and before a state is saved, an object
 * left as without, and with the 1 MB lists a block kept drawn only where
 * the camera's list names it. */
#define SEC_STATUS  0x8C2C52A0u
#define SEC_FLAG    0x8C2C5280u
#define SEC_TABLEP  0x8C2C52B8u
#define SEC_REG     0x8C2C2A44u
#define SEC_HEAD    0x8D808800u
#define SEC_ENTRY   0x8D809000u
#define SEC_STUB    0x8C1700C0u
#define SEC_LISTS   0x8C32DEBCu
#define SEC_NEXT    0x8C32DEE4u
#define SEC_VRAM    0x00B80000u
#define SEC_WORLD   0x8C600000u
#define SEC_BACK    0x8C7F0000u

/* the game's tests (0x8C05DA64, 0x8C05DB8C, 0x8C096374), the status of a
 * section (0x8C05DE5C) and Benten-cho's sections of its parts
 * (0x8C09639C), with their literals */
static const struct { u32 at; u16 code[36]; size_t n; } sec_code[] =
{
	{0x8C05DA64u, {0x4F22u, 0x6043u, 0x8805u, 0x8901u, 0x2448u, 0x8B01u, 0xA003u, 0xE002u, 0xD002u,
		0x400Bu, 0x0009u, 0x4F26u, 0x000Bu, 0x0009u, 0xDE5Cu, 0x8C05u}, 16},
	{0x8C05DB8Cu, {0x4F22u, 0x6043u, 0x8805u, 0x8901u, 0x8801u, 0x8B01u, 0xA016u, 0xE002u, 0x2448u,
		0x8901u, 0x8803u, 0x8B0Eu, 0xD00Au, 0x400Bu, 0xE400u, 0x8802u, 0x890Cu, 0xD008u, 0x400Bu,
		0xE403u, 0x8802u, 0x8907u, 0xD005u, 0x400Bu, 0xE401u, 0xA003u, 0x0009u, 0xD003u, 0x400Bu,
		0x0009u, 0x4F26u, 0x000Bu, 0x0009u, 0x0000u, 0xDE5Cu, 0x8C05u}, 36},
	{0x8C05DE5Cu, {0xD001u, 0x4408u, 0x000Bu, 0x004Eu, 0x52A0u, 0x8C2Cu}, 6},
	{0x8C096374u, {0x4F22u, 0x6043u, 0x8805u, 0x8B01u, 0xA007u, 0xE002u, 0xD004u, 0x400Bu, 0x0009u,
		0x6403u, 0xD003u, 0x400Bu, 0x0009u, 0x4F26u, 0x000Bu, 0x0009u, 0x639Cu, 0x8C09u, 0xDE5Cu,
		0x8C05u}, 20},
	{0x8C09639Cu, {0xE004u, 0x3407u, 0x8914u, 0x4411u, 0x8B12u, 0x4408u, 0xC701u, 0x004Eu, 0x402Bu,
		0x0009u, 0x63C4u, 0x8C09u, 0x63C8u, 0x8C09u, 0x63C8u, 0x8C09u, 0x63C4u, 0x8C09u, 0x63C4u,
		0x8C09u, 0x000Bu, 0xE001u, 0x000Bu, 0xE000u, 0x000Bu, 0xE000u}, 26}
};
#define SEC_CODES (sizeof(sec_code) / sizeof(sec_code[0]))

static void sec_code_put(void)
{
	size_t k, i;

	for (k = 0; k < SEC_CODES; k++)
		for (i = 0; i < sec_code[k].n; i++)
			_vmem_WriteMem16(sec_code[k].at + (u32)i * 2, sec_code[k].code[i]);
}

/* the game's test @fn of @part, by its instructions (those it has) */
static u32 sec_game(u32 fn, u32 part)
{
	u32 r[16], pr = SEC_BACK, pc = fn, steps;
	int t = 0;

	memset(r, 0, sizeof(r));
	r[4] = part;
	r[15] = 0x8C00F000u;
	for (steps = 0; steps < 200 && pc != SEC_BACK; steps++)
	{
		const u16 op = _vmem_ReadMem16(pc);
		const u32 n = (op >> 8) & 15, m = (op >> 4) & 15;
		u32 next = pc + 2, to = 0;
		int slot = 0;

		if (op == 0x4F22u) { r[15] -= 4; wr(r[15], pr); }
		else if (op == 0x4F26u) { pr = rd(r[15]); r[15] += 4; }
		else if ((op & 0xF00Fu) == 0x6003u) r[n] = r[m];
		else if ((op & 0xFF00u) == 0x8800u) t = r[0] == (u32)(s32)(s8)(op & 0xFF);
		else if ((op & 0xFF00u) == 0x8900u) { if (t) next = pc + 4 + (u32)(s32)(s8)(op & 0xFF) * 2; }
		else if ((op & 0xFF00u) == 0x8B00u) { if (!t) next = pc + 4 + (u32)(s32)(s8)(op & 0xFF) * 2; }
		else if ((op & 0xF000u) == 0xA000u) { to = pc + 4 + (u32)((s32)((op & 0xFFFu) << 20) >> 19); slot = 1; }
		else if ((op & 0xF000u) == 0xE000u) r[n] = (u32)(s32)(s8)(op & 0xFF);
		else if ((op & 0xF000u) == 0xD000u) r[n] = rd(((pc + 4) & ~3u) + (op & 0xFF) * 4);
		else if (op == 0x400Bu) { to = r[0]; pr = pc + 4; slot = 1; }
		else if (op == 0x402Bu) { to = r[0]; slot = 1; }
		else if (op == 0x000Bu) { to = pr; slot = 1; }
		else if (op == 0x0009u) { }
		else if ((op & 0xF00Fu) == 0x2008u) t = (r[n] & r[m]) == 0;
		else if ((op & 0xF0FFu) == 0x4008u) r[n] <<= 2;
		else if ((op & 0xF00Fu) == 0x000Eu) r[n] = rd(r[0] + r[m]);
		else if ((op & 0xF00Fu) == 0x3007u) t = (s32)r[n] > (s32)r[m];
		else if ((op & 0xF0FFu) == 0x4011u) t = (s32)r[n] >= 0;
		else if ((op & 0xFF00u) == 0xC700u) r[0] = ((pc + 4) & ~3u) + (op & 0xFF) * 4;
		else
		{
			printf("sections: %08X: %04X not expected\n", pc, op);
			fails++;
			return 0xDEADu;
		}
		if (slot)
		{
			/* (its delay slot first: one of the kinds above, no branch) */
			const u16 d = _vmem_ReadMem16(pc + 2);
			const u32 dn = (d >> 8) & 15;

			if ((d & 0xF000u) == 0xE000u) r[dn] = (u32)(s32)(s8)(d & 0xFF);
			else if ((d & 0xF00Fu) == 0x000Eu) r[dn] = rd(r[0] + r[(d >> 4) & 15]);
			else if ((d & 0xF00Fu) == 0x2002u) wr(r[dn], r[(d >> 4) & 15]);
			else if (d != 0x0009u) { printf("sections: slot %04X\n", d); fails++; }
			next = to;
		}
		pc = next;
	}
	CHECK(pc == SEC_BACK);
	return r[0];
}

/* the drawing's trap @site with @part (and block @block in r14) */
static u32 sec_trap(unsigned site, u32 part, u32 block)
{
	Sh4Context c;

	memset(&c, 0, sizeof(c));
	c.r[4] = part;
	c.r[14] = block;
	c.r[15] = 0x8C00F000u;
	c.pr = 0x8C048308u;
	CHECK(pdc_patch_title_jgr.trap(0, SEC_STUB + site * 4u, &c));
	CHECK(c.pc == 0x8C048308u && c.r[15] == 0x8C00F000u);
	return c.r[0];
}

/* The disc the test plays: its directory (iso_sector) and four AFS
 * files, each a unit's piece at 512 KB */
#define SEC_FAD_A   462467u   /* 0x13, STAGE3TXP_ZONE1 */
#define SEC_FAD_B   463229u   /* 0x14, STAGE3TXP_ZONE2 */
#define SEC_FAD_C   453414u   /* 0x08, STAGE1TXP_AREA2 */
#define SEC_FAD_D   453897u   /* 0x09, STAGE1TXP_AREA3 */
#define SEC_PIECE   (64u * 1024u)
static u8 sec_files[4][2048 + SEC_PIECE];
static unsigned sec_reads;
static int sec_disc(u8 *to, u32 fad, u32 n)
{
	static const u32 fads[4] = { SEC_FAD_A, SEC_FAD_B, SEC_FAD_C, SEC_FAD_D };
	u32 f, s;

	sec_reads++;
	for (s = 0; s < n; s++)
	{
		u8 *p = to + s * 2048u;

		if (iso_sector(p, fad + s))
			continue;
		for (f = 0; f < 4; f++)
			if (fad + s == fads[f])
				memcpy(p, sec_files[f], 2048);
			else if (fad + s >= fads[f] + 256u && fad + s < fads[f] + 256u + SEC_PIECE / 2048u)
				memcpy(p, sec_files[f] + 2048 + (fad + s - fads[f] - 256u) * 2048u, 2048);
	}
	return 1;
}

/* a texture at @o of file @f: GBIX @gbix, PVRT (pixel format, data
 * format, side), @len bytes of data after the 32 of the headers */
static void sec_pvr(unsigned f, u32 o, u32 gbix, u8 pf, u8 df, u16 side, u32 len)
{
	u8 *p = sec_files[f] + 2048 + o;
	u32 i, v;

	memcpy(p, "GBIX", 4);
	p[4] = 8;
	memcpy(p + 8, &gbix, 4);
	memcpy(p + 16, "PVRT", 4);
	v = len + 8u;
	memcpy(p + 20, &v, 4);
	p[24] = pf;
	p[25] = df;
	memcpy(p + 28, &side, 2);
	memcpy(p + 30, &side, 2);
	for (i = 0; i < len; i++)
		p[32 + i] = (u8)(gbix * 3u + i * 7u + (i >> 9));
}

static void sec_afs(unsigned f, u32 pieces)
{
	u8 *h = sec_files[f];
	u32 off = 512u * 1024u, size = SEC_PIECE, k;

	memcpy(h, "AFS", 4);
	memcpy(h + 4, &pieces, 4);
	for (k = 0; k < pieces; k++)
	{
		memcpy(h + 8 + k * 8, &off, 4);
		memcpy(h + 12 + k * 8, &size, 4);
	}
}

/* A texture list of @n at @tl (its names at @tl + 8) */
static void sec_texlist(u32 tl, u32 n)
{
	u32 i;

	wr(tl, tl + 8);
	wr(tl + 4, n);
	for (i = 0; i < n; i++)
	{
		wr(tl + 8 + i * 12, 0);
		wr(tl + 12 + i * 12, 0x40000000u);
		wr(tl + 16 + i * 12, 0x8C2BE290u + i * 0x44u);
	}
}

static u32 sec_slot(u32 tl, u32 i) { return tl + 8 + i * 12 + 8; }

static void sec_vblanks(unsigned n)
{
	while (n--)
		pdc_patch_manager_vblank();
}

static void sections_check(void)
{
	/* the world: tables, entries, lists, descs and texture lists */
	const u32 table = 0x8C1C73F0u, shib = 0x8C1A4B08u;
	const u32 e0 = SEC_WORLD, e1 = SEC_WORLD + 0x100u;
	const u32 l0 = SEC_WORLD + 0x200u, l1 = SEC_WORLD + 0x300u;
	const u32 d0 = SEC_WORLD + 0x400u, d1 = SEC_WORLD + 0x500u;
	const u32 tla = SEC_WORLD + 0x1000u, tlb = SEC_WORLD + 0x1100u;
	const int states[3] = { 0, 1, 2 };
	u32 part, a, b, c2, d, s, v;
	unsigned site, k;
	u8 *vr;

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
	sec_code_put();
	RAM_SIZE  = 32u * 1024u * 1024u;
	VRAM_SIZE = 16u * 1024u * 1024u;
	pdc_patch_manager_set_xram(1);
	CHECK(pdc_patch_manager_start(0, 0) == 0);
	pdc_patch_manager_vblank();
	/* the traps are in the drawing's calls, the game's own words off */
	CHECK(rd(0x8C04833Cu) == SEC_STUB + 8u && rd(0x8C030F60u) == SEC_STUB);
	CHECK(_vmem_ReadMem16(SEC_STUB + 8u) == PDC_PATCH_TRAP);
	CHECK(_vmem_ReadMem16(0x8C030EDAu) == PDC_PATCH_TRAP);

	/* The tests, as the game's code has them, with nothing kept: the
	 * traps' answers its own, every status of four sections, every part */
	wr(SEC_FLAG, 1);
	wr(SEC_TABLEP, table);
	for (a = 0; a < 81; a++)
	{
		for (s = 0, v = a; s < 4; s++, v /= 3)
			wr(SEC_STATUS + s * 4, (u32)states[v % 3]);
		for (part = 0; part < 8; part++)
			for (site = 0; site < 3; site++)
			{
				static const u32 fns[3] = { 0x8C05DA64u, 0x8C05DB8Cu, 0x8C096374u };

				CHECK(sec_trap(site, part, 0) == sec_game(fns[site], part));
			}
	}
	CHECK(sec_trap(2, 0xFFFFFFFFu, 0) == sec_game(0x8C096374u, 0xFFFFFFFFu));

	/* Benten-cho of the test's: section 0 a unit (file 0x13, its piece 0:
	 * a VQ texture, a small VQ one and a twiddled one), section 1 another
	 * (0x14, piece 1: two) */
	memset(sec_files, 0, sizeof(sec_files));
	sec_afs(0, 1);
	sec_afs(1, 2);
	sec_pvr(0, 0x0000u, 0x7919u, 1, 4, 128, 0x1D60u);
	sec_pvr(0, 0x1D80u, 0x7931u, 1, 0x11, 32, 0x360u);
	sec_pvr(0, 0x2100u, 0x7944u, 2, 2, 64, 0x2AA0u);
	{
		/* (piece 1 of file 0x14 is at 512 KB + 64 KB: the test's disc
		 * has the first piece's sectors only, so it is put there) */
		u32 off2 = 512u * 1024u;

		memcpy(sec_files[1] + 16, &off2, 4);
	}
	sec_pvr(1, 0x0000u, 0x7D01u, 0, 3, 64, 0x0E00u);
	sec_pvr(1, 0x0E20u, 0x7D02u, 1, 4, 256, 0x5D60u);
	wr(table, e0);
	wr(table + 4, e1);
	wr(e0, 0x13u); wr(e0 + 4, 0); wr(e0 + 8, 0x8CF00000u); wr(e0 + 12, l0); wr(e0 + 16, 2);
	wr(e0 + 32, 82u);
	wr(e1, 0x14u); wr(e1 + 4, 1); wr(e1 + 8, 0x8CF00000u); wr(e1 + 12, l1); wr(e1 + 16, 3);
	wr(e1 + 32, 82u);
	/* the pairs: (the texture's list of entries, where it is) */
	wr(l0, d0);        wr(l0 + 4, 0x8CF00000u);
	wr(l0 + 8, d0 + 0x20u);  wr(l0 + 12, 0x8CF01D80u);
	wr(l0 + 16, d0 + 0x40u); wr(l0 + 20, 0x8CF02100u);
	wr(l0 + 24, 0);
	wr(l1, d1);        wr(l1 + 4, 0x8CF00000u);
	wr(l1 + 8, d1 + 0x20u);  wr(l1 + 12, 0x8CF00E20u);
	wr(l1 + 16, 0);
	/* the entries: texture list A's 0, 1 and 2 (the first in B's 0 too);
	 * B's 1 and 2 section 1's */
	wr(d0, tla); wr(d0 + 4, 0); wr(d0 + 8, tlb); wr(d0 + 12, 0); wr(d0 + 16, 0); wr(d0 + 20, 0xFFFFFFFFu);
	wr(d0 + 0x20u, tla); wr(d0 + 0x24u, 1); wr(d0 + 0x28u, 0); wr(d0 + 0x2Cu, 0xFFFFFFFFu);
	wr(d0 + 0x40u, tla); wr(d0 + 0x44u, 2); wr(d0 + 0x48u, 0); wr(d0 + 0x4Cu, 0xFFFFFFFFu);
	wr(d1, tlb); wr(d1 + 4, 1); wr(d1 + 8, 0); wr(d1 + 12, 0xFFFFFFFFu);
	wr(d1 + 0x20u, tlb); wr(d1 + 0x24u, 2); wr(d1 + 0x28u, 0); wr(d1 + 0x2Cu, 0xFFFFFFFFu);
	sec_texlist(tla, 3);
	sec_texlist(tlb, 3);
	/* (the game's entries of section 1's textures) */
	wr(0x8C2BE290u + 0x44u, 0x7D01u);
	wr(0x8C2BE290u + 0x88u, 0x7D02u);
	/* section 1 loaded (its unit in the registry), 0 not; the library's
	 * lists Expansion RAM's, empty */
	wr(SEC_STATUS, 0);
	wr(SEC_STATUS + 4, 2);
	wr(SEC_STATUS + 8, 0);
	wr(SEC_STATUS + 12, 0);
	wr(SEC_REG, 3); wr(SEC_REG + 4, l1); wr(SEC_REG + 8, 1);
	wr(SEC_LISTS, 0xAD000000u); wr(SEC_LISTS + 4, 0xAD3D0A00u); wr(SEC_LISTS + 8, 0x10000000u);
	wr(SEC_LISTS + 12, 0xAD5573E0u); wr(SEC_LISTS + 16, 0xAD6DDE20u);
	wr(SEC_NEXT, 0xAD000000u); wr(SEC_NEXT + 4, 0xAD3D0A00u); wr(SEC_NEXT + 8, 0x10000000u);
	wr(SEC_NEXT + 12, 0xAD5573E0u); wr(SEC_NEXT + 16, 0xAD6DDE20u);
	disc_put(sec_disc);
	sec_reads = 0;
	/* (the directory read anew: there was no disc at the first vertical
	 * blank) */
	wr(0x8D80F000u, 0);

	/* before its units are read: as without */
	CHECK(sec_trap(2, 1, 0) == 0);
	/* the disc's directory, from the list made when the disc was put in:
	 * the archives found (four of the seven: the test's disc has those) */
	sec_vblanks(1);
	CHECK(rd(0x8D80F004u) == 3 && rd(0x8D80F024u) == 0x63u);
	CHECK(rd(0x8D80F030u + 5u * 8u) == SEC_FAD_A && rd(0x8D80F030u + 6u * 8u) == SEC_FAD_B);
	/* the cities' units, an archive's table a vertical blank: a place
	 * each at the top of video memory */
	sec_vblanks(2);
	CHECK(rd(SEC_HEAD) == 0x4A475255u && rd(SEC_HEAD + 4) == 2 && rd(SEC_HEAD + 8) == 64);
	CHECK(rd(SEC_HEAD + 64) == l0 && rd(SEC_HEAD + 64 + 24) == SEC_FAD_A + 256u
			&& rd(SEC_HEAD + 64 + 28) == 32 && rd(SEC_HEAD + 64 + 32) == 0 && rd(SEC_HEAD + 64 + 40) == 1);
	CHECK(rd(SEC_HEAD + 128) == l1 && rd(SEC_HEAD + 128 + 24) == SEC_FAD_B + 256u
			&& rd(SEC_HEAD + 128 + 32) == 32 && rd(SEC_HEAD + 128 + 40) == 1);
	/* then read, 16 sectors a vertical blank, the section not loaded's
	 * first */
	sec_vblanks(2);
	CHECK(rd(SEC_HEAD + 64 + 36) == 32 && rd(SEC_HEAD + 64 + 40) == 2);
	CHECK(rd(SEC_HEAD + 128 + 36) == 0 && rd(SEC_HEAD + 128 + 40) == 1);
	sec_vblanks(2);
	CHECK(rd(SEC_HEAD + 128 + 40) == 2 && rd(SEC_HEAD + 40) == 5);
	/* (the directory's three sectors, two tables, the units' 64 sectors
	 * in four slices) */
	CHECK(rd(0x8D80F01Cu) == 66 && sec_reads == 6);
	/* nothing read again */
	sec_vblanks(4);
	CHECK(sec_reads == 6);
	/* the first unit's file in video memory as the disc has it */
	vr = vram.data + SEC_VRAM;
	CHECK(memcmp(vr, sec_files[0] + 2048, 0x2100u + 32u + 0x2AA0u) == 0);
	/* the entries: the VQ texture's, where its data is */
	CHECK(rd(SEC_ENTRY) == 0x7919u && rd(SEC_ENTRY + 4) == 0xFFFFFFFFu && rd(SEC_ENTRY + 8) == 0x24u);
	CHECK(rd(SEC_ENTRY + 12) == (0xC8000000u | ((SEC_VRAM + 32u) >> 3)));
	CHECK(rd(SEC_ENTRY + 24) >> 16 == 0x0401u && rd(SEC_ENTRY + 52) == SEC_VRAM + 32u);
	/* the small VQ one's: its codebook (64 entries) then its indices 2 KB
	 * on, in a block of its own after the file */
	b = rd(SEC_ENTRY + 68 + 12);
	CHECK((b & 0xFF000000u) == 0xC8000000u);
	c2 = (b & 0x1FFFFFu) << 3;
	CHECK(c2 >= SEC_VRAM + 2u * SEC_PIECE && c2 + 2048u < SEC_VRAM + 0x480000u);
	CHECK(memcmp(vram.data + c2, sec_files[0] + 2048 + 0x1D80u + 32u, 512) == 0);
	CHECK(memcmp(vram.data + c2 + 2048u, sec_files[0] + 2048 + 0x1D80u + 32u + 512u, 0x360u - 512u) == 0);
	CHECK(rd(SEC_ENTRY + 68 + 24) >> 16 == 0x1101u && rd(SEC_ENTRY + 68 + 8) == 0x12u);
	/* the twiddled one's: mipmapped, not VQ, 4444 */
	CHECK((rd(SEC_ENTRY + 136 + 12) & 0xF8000000u) == 0x90000000u && rd(SEC_ENTRY + 136 + 8) == 0x1Bu);
	/* section 0, not loaded: its entries set to them; section 1's the game's */
	CHECK(rd(sec_slot(tla, 0)) == SEC_ENTRY && rd(sec_slot(tlb, 0)) == SEC_ENTRY);
	CHECK(rd(sec_slot(tla, 1)) == SEC_ENTRY + 68u && rd(sec_slot(tla, 2)) == SEC_ENTRY + 136u);
	CHECK(rd(sec_slot(tlb, 1)) == 0x8C2BE290u + 0x44u && rd(sec_slot(tlb, 2)) == 0x8C2BE290u + 0x88u);
	/* the drawing's test: section 0's parts (1, 2) drawn, 1's as ever */
	CHECK(sec_trap(2, 1, 0) == 2 && sec_trap(2, 2, 0) == 2 && sec_trap(2, 0, 0) == 2);
	/* the game's own test, the logic's, is not the drawing's */
	CHECK(sec_game(0x8C096374u, 1) == 0);
	/* the game's status words are its own */
	CHECK(rd(SEC_STATUS) == 0 && rd(SEC_STATUS + 4) == 2);

	/* section 0 loading: drawn from what is kept while the loader sets
	 * its entries; the load stopped (0 again), what the loader set is set
	 * to the kept ones again */
	wr(SEC_STATUS, 1);
	CHECK(sec_trap(2, 1, 0) == 2);
	wr(sec_slot(tla, 1), 0x8C2BE400u);
	wr(SEC_STATUS, 0);
	CHECK(sec_trap(2, 1, 0) == 2);
	CHECK(rd(sec_slot(tla, 1)) == SEC_ENTRY + 68u);
	/* section 0 loaded and section 1 not (the game's swap): 1's entries
	 * set to the kept, 0's left the game's */
	wr(SEC_STATUS, 2);
	wr(SEC_STATUS + 4, 0);
	wr(SEC_REG + 4, l0);
	for (k = 0; k < 3; k++)
	{
		static const u32 g[3] = { 0x7919u, 0x7931u, 0x7944u };

		wr(sec_slot(tla, k), 0x8C2BE500u + k * 0x44u);
		wr(0x8C2BE500u + k * 0x44u, g[k]);
	}
	wr(sec_slot(tlb, 0), 0x8C2BE500u);
	CHECK(sec_trap(2, 0, 0) == 2 && sec_trap(2, 1, 0) == 2);
	CHECK(rd(sec_slot(tlb, 1)) == SEC_ENTRY + 3u * 68u && rd(sec_slot(tlb, 2)) == SEC_ENTRY + 4u * 68u);
	CHECK(rd(sec_slot(tla, 0)) == 0x8C2BE500u && rd(sec_slot(tla, 1)) == 0x8C2BE544u);
	/* no room in a list: a block kept is left out (and counted), the
	 * game's drawn */
	wr(SEC_NEXT + 12, 0xAD6DDE20u - 0x1000u);
	CHECK(sec_trap(2, 0, 0) == 0 && sec_trap(2, 1, 0) == 2);
	CHECK(rd(SEC_HEAD + 36) != 0);
	wr(SEC_NEXT + 12, 0xAD5573E0u);
	CHECK(sec_trap(2, 0, 0) == 2);
	/* between a sixth and an eighth of a list left: a block drawn when
	 * last asked still drawn, one left out then still left out */
	wr(SEC_NEXT + 12, 0xAD6DDE20u - 230000u);
	CHECK(sec_trap(2, 0, 0) == 2 && sec_trap(2, 0, 0) == 2);
	wr(SEC_NEXT + 12, 0xAD6DDE20u - 0x1000u);
	CHECK(sec_trap(2, 0, 0) == 0);
	wr(SEC_NEXT + 12, 0xAD6DDE20u - 230000u);
	CHECK(sec_trap(2, 0, 0) == 0 && sec_trap(2, 0, 0) == 0);
	wr(SEC_NEXT + 12, 0xAD5573E0u);
	CHECK(sec_trap(2, 0, 0) == 2);
	/* before a state is saved nothing is put back (nothing was set for a
	 * picture alone), and a state's load drops nothing of the game's */
	d = rd(sec_slot(tlb, 1));
	pdc_patch_title_jgr.settle();
	pdc_patch_title_jgr.loaded(0);
	CHECK(rd(sec_slot(tlb, 1)) == d && sec_trap(2, 0, 0) == 2);

	/* A unit the disc does not have (no AFS there): never drawn */
	memset(sec_files[1], 0, 2048);
	wr(SEC_HEAD, 0);
	sec_vblanks(4);
	CHECK(rd(SEC_HEAD + 64 + 40) == 2 && rd(SEC_HEAD + 128 + 40) == 3);
	CHECK(sec_trap(2, 0, 0) == 0);

	/* Shibuya-cho of the test's: section 0 always there, 1 (file 0x08)
	 * loaded and 2 (0x09) not; texture list C's entry 0 is 1's texture
	 * and 2's other one, its entry 1 is 2's alone */
	{
		const u32 f0 = SEC_WORLD + 0x2000u, f1 = SEC_WORLD + 0x2100u, f2 = SEC_WORLD + 0x2200u;
		const u32 m1 = SEC_WORLD + 0x2300u, m2 = SEC_WORLD + 0x2400u;
		const u32 g1 = SEC_WORLD + 0x2500u, g2 = SEC_WORLD + 0x2600u, tlc = SEC_WORLD + 0x3000u;
		const u32 blocks = SEC_WORLD + 0x4000u, nearby = SEC_WORLD + 0x4200u;
		Sh4Context c;

		sec_afs(2, 1);
		sec_afs(3, 1);
		sec_pvr(2, 0, 0x1001u, 1, 4, 128, 0x1D60u);
		sec_pvr(3, 0, 0x2001u, 1, 4, 128, 0x1D60u);
		sec_pvr(3, 0x1D80u, 0x2002u, 1, 3, 64, 0x0E00u);
		wr(shib, f0); wr(shib + 4, f1); wr(shib + 8, f2); wr(shib + 12, 0);
		wr(f0, 82u);
		wr(f1, 0x08u); wr(f1 + 4, 0); wr(f1 + 8, 0x8CF00000u); wr(f1 + 12, m1); wr(f1 + 16, 3); wr(f1 + 32, 82u);
		wr(f2, 0x09u); wr(f2 + 4, 0); wr(f2 + 8, 0x8CF00000u); wr(f2 + 12, m2); wr(f2 + 16, 4); wr(f2 + 32, 82u);
		wr(m1, g1); wr(m1 + 4, 0x8CF00000u); wr(m1 + 8, 0);
		wr(m2, g2); wr(m2 + 4, 0x8CF00000u); wr(m2 + 8, g2 + 0x20u); wr(m2 + 12, 0x8CF01D80u); wr(m2 + 16, 0);
		wr(g1, tlc); wr(g1 + 4, 0); wr(g1 + 8, 0); wr(g1 + 12, 0xFFFFFFFFu);
		wr(g2, tlc); wr(g2 + 4, 0); wr(g2 + 8, 0); wr(g2 + 12, 0xFFFFFFFFu);
		wr(g2 + 0x20u, tlc); wr(g2 + 0x24u, 1); wr(g2 + 0x28u, 0); wr(g2 + 0x2Cu, 0xFFFFFFFFu);
		sec_texlist(tlc, 2);
		wr(0x8C2BE290u, 0x1001u);
		wr(SEC_TABLEP, shib);
		wr(SEC_STATUS, 0); wr(SEC_STATUS + 4, 2); wr(SEC_STATUS + 8, 0); wr(SEC_STATUS + 12, 0);
		wr(SEC_REG, 3); wr(SEC_REG + 4, m1); wr(SEC_REG + 8, 1);
		wr(SEC_NEXT + 12, 0xAD5573E0u);
		/* (its units, and Benten-cho's, found again: an archive's table a
		 * vertical blank, then its two units read) */
		wr(SEC_HEAD, 0);
		sec_vblanks(8);
		CHECK(rd(SEC_HEAD + 4) == 4 && rd(SEC_HEAD + 64) == m1 && rd(SEC_HEAD + 128) == m2);
		CHECK(rd(SEC_HEAD + 64 + 40) == 2 && rd(SEC_HEAD + 128 + 40) == 2);
		/* the entry only 2 has is set; the shared one is the game's */
		CHECK(rd(sec_slot(tlc, 1)) == SEC_ENTRY + 2u * 68u);
		CHECK(rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
		/* a block of 2: the shared entry set to 2's texture for it; one of
		 * 1 (the game's): put back */
		CHECK(sec_trap(0, 2, 0) == 2 && rd(sec_slot(tlc, 0)) == SEC_ENTRY + 68u);
		CHECK(sec_trap(0, 1, 0) == 2 && rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
		CHECK(sec_trap(0, 2, 0) == 2 && rd(sec_slot(tlc, 0)) == SEC_ENTRY + 68u);
		/* the loop's end: put back, and its own add #12,r15 */
		memset(&c, 0, sizeof(c));
		c.r[15] = 0x8C00F000u;
		CHECK(pdc_patch_title_jgr.trap(0, 0x8C030EDAu, &c));
		CHECK(c.pc == 0x8C030EDCu && c.r[15] == 0x8C00F00Cu && rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
		/* and before a state is saved */
		CHECK(sec_trap(0, 2, 0) == 2 && rd(sec_slot(tlc, 0)) == SEC_ENTRY + 68u);
		pdc_patch_title_jgr.settle();
		CHECK(rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
		/* an object of 2: as without (the entries the game's) */
		CHECK(sec_trap(3, 2, 0) == 0 && rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
		/* with the Dreamcast's 1 MB lists: a block kept drawn only where the
		 * camera's block's list names it */
		wr(SEC_LISTS, 0xAC5E6B40u); wr(SEC_LISTS + 4, 0xAC6DAE00u);
		wr(SEC_LISTS + 12, 0xAC76D600u); wr(SEC_LISTS + 16, 0xAC7CF0A0u);
		wr(SEC_NEXT, 0xAC5E6B40u); wr(SEC_NEXT + 4, 0xAC6DAE00u);
		wr(SEC_NEXT + 12, 0xAC76D600u); wr(SEC_NEXT + 16, 0xAC7CF0A0u);
		wr(0x8C2E2DF4u, 5);
		wr(0x8C2E2DF8u, blocks);
		wr(blocks + 4 + 5 * 8, nearby);
		wr(nearby, 7); wr(nearby + 4, 9); wr(nearby + 8, 0x80000000u);
		CHECK(sec_trap(0, 2, 8) == 0 && sec_trap(0, 2, 9) == 2 && sec_trap(0, 2, 5) == 2);
		pdc_patch_title_jgr.settle();
		CHECK(rd(sec_slot(tlc, 0)) == 0x8C2BE290u);
	}

	/* Off (and the tests' values without the sections): the game's words
	 * where the traps are */
	for (v = 0; v < 4; v++)
	{
		const pdc_patch_write_t *t;
		size_t n = 0, i;
		int seen = 0;

		t = pdc_patch_title_jgr.xram(v, &n);
		for (i = 0; t && i < n; i++)
			if (t[i].address == 0x8C04833Cu)
			{
				CHECK(t[i].value == (v == 1 ? SEC_STUB + 8u : 0x8C096374u));
				seen = 1;
			}
			else if (t[i].address == 0x8C030EDAu)
				CHECK(t[i].bits == 16 && t[i].value == (v == 1 ? PDC_PATCH_TRAP : 0x7F0Cu));
		CHECK(seen);
	}

	disc_put(NULL);
	pdc_patch_manager_set_xram(0);
	pdc_patch_manager_start(0, 0);
	RAM_SIZE  = 16u * 1024u * 1024u;
	VRAM_SIZE = 8u * 1024u * 1024u;
	free(vram.data);
	free(aica_ram.data);
	vram.data = aica_ram.data = NULL;
	vram.size = aica_ram.size = 0;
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
#define GT_CNK_NEAR   0x8C232D60u
#define GT_CNK_VC     0x8C2335D4u
#define GT_CNK_VW     0x8C233934u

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
/* 0x8C232D60 to 0x8C2339A8: the chunk strips near the eye, the cut through the near plane, and two more kinds of chunk vertices */
static const u16 gt_near_code[1572] =
{
	0xD181, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0x2FE6, 0x2FD6, 0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86,
	0x4F22, 0x6243, 0x7206, 0x0283, 0x6363, 0x2319, 0xE2F2, 0x462D, 0xE203, 0x2629, 0x4600, 0xE100,
	0xE200, 0xD876, 0xD976, 0xF34C, 0xF29D, 0x6A45, 0x6B45, 0x4B08, 0x6045, 0x4B08, 0x405A, 0x3B5C,
	0x6045, 0x0B83, 0x4A11, 0x8900, 0x6AAB, 0x32AC, 0x7AFE, 0xEE00, 0xFA2D, 0xFA32, 0x405A, 0xFB2D,
	0xFB32, 0xE008, 0xF5B6, 0x6C45, 0x4C08, 0x6045, 0x4C08, 0x405A, 0x3C5C, 0x6045, 0x0C83, 0xFC2D,
	0xFC32, 0x405A, 0xFD2D, 0xFD32, 0xE008, 0xF7C6, 0x6D45, 0x4D08, 0x6045, 0x4D08, 0x405A, 0x3D5C,
	0x6045, 0xFE2D, 0x0D83, 0xFE32, 0xF08D, 0x405A, 0xF505, 0xFF2D, 0xE008, 0xFF32, 0x8F30, 0xF9D6,
	0xF705, 0x8B2D, 0xF905, 0x8B2B, 0xF525, 0x8929, 0xF725, 0x8927, 0xF925, 0x8925, 0x2EE8, 0x7720,
	0x8B10, 0x60B3, 0xF609, 0xF409, 0x7004, 0xF009, 0xF10C, 0xF3FD, 0xF121, 0xF70B, 0xF7AB, 0x7E01,
	0xF74B, 0xF3FD, 0xF76B, 0x2786, 0x0783, 0x7740, 0x60C3, 0xF409, 0xF609, 0x7004, 0xF009, 0xF10C,
	0xF3FD, 0xF121, 0xF70B, 0xF7CB, 0x7E01, 0xF76B, 0xF3FD, 0xF74B, 0x2786, 0x0783, 0xA023, 0x7720,
	0x2EE8, 0x8913, 0x60C3, 0xF409, 0xF609, 0x7004, 0xF009, 0x7720, 0xF10C, 0xF3FD, 0xF121, 0xF70B,
	0xF7CB, 0x31EC, 0xF76B, 0xEE00, 0xF3FD, 0x7101, 0xF74B, 0x2796, 0x0783, 0x7720, 0xF08D, 0xF505,
	0x8B01, 0xF255, 0x8944, 0xF705, 0x8B01, 0xF275, 0x8940, 0xF905, 0x8B01, 0xF295, 0x893C, 0x6BC3,
	0x346C, 0x6CD3, 0x7406, 0xF3FD, 0x0483, 0xFACC, 0x74FA, 0xFCEC, 0xF3FD, 0x4A10, 0xF57C, 0x8F8D,
	0xF79C, 0x2EE8, 0x8912, 0x60D3, 0xF409, 0xF809, 0x7004, 0xF009, 0x7720, 0xF10C, 0xF3FD, 0xF121,
	0xF70B, 0xF7EB, 0x31EC, 0xF78B, 0xF3FD, 0xF74B, 0x2796, 0x7101, 0x0783, 0x7720, 0x4310, 0x8901,
	0xAF4F, 0x0009, 0xD31D, 0xD41E, 0x6532, 0x6642, 0x351C, 0x362C, 0x2352, 0x2462, 0x6073, 0x4F26,
	0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x6EF6, 0xFCF9, 0xFDF9, 0xFEF9, 0x000B, 0xFFF9,
	0x2F66, 0x2F56, 0x2F46, 0x2F36, 0x2F26, 0x2F16, 0xFF3B, 0xFF7B, 0xFF9B, 0xD010, 0xF4AC, 0xF5BC,
	0xF6CC, 0xF7DC, 0xF8EC, 0xF9FC, 0x64B3, 0x65C3, 0x400B, 0x66D3, 0xF9F9, 0xF7F9, 0xF3F9, 0x61F6,
	0x62F6, 0x63F6, 0x64F6, 0x65F6, 0x66F6, 0xF29D, 0xAFA3, 0x6703, 0x3FFF, 0x0000, 0x0000, 0xE000,
	0x0000, 0xF000, 0xE170, 0x8C32, 0xE16C, 0x8C32, 0x2F84, 0x8C23, 0x000B, 0x0009, 0x2FE6, 0x2FD6,
	0x2FC6, 0x2FB6, 0x2FA6, 0x2F96, 0x2F86, 0xFFFB, 0xFFEB, 0x90A6, 0xFFDB, 0xFFCB, 0x3F0C, 0xD154,
	0xD352, 0x6212, 0x2238, 0x8901, 0xA263, 0x0009, 0xDE51, 0xE00C, 0xD351, 0xD252, 0xFAE8, 0xFEE6,
	0xE010, 0xF338, 0xFCE6, 0xE008, 0xF228, 0xFFAC, 0xFF32, 0xFDAC, 0xFD22, 0xF346, 0xE020, 0xF29D,
	0xF233, 0xFB9D, 0xFA9D, 0xFAF3, 0xFBD3, 0x9D85, 0x3DFC, 0x6ED3, 0xFE27, 0xE00C, 0xF346, 0xE008,
	0xFE3A, 0xFE47, 0xE004, 0xFE57, 0xE014, 0xF348, 0xFE37, 0xE004, 0xF346, 0xE010, 0xFE37, 0xE008,
	0xF346, 0xE00C, 0xFE37, 0xE020, 0xF348, 0xF2E6, 0xE018, 0xF3E1, 0xF322, 0xF3A2, 0xFE37, 0xE004,
	0xF346, 0xE020, 0xF2E6, 0x64E3, 0xF3C1, 0xE01C, 0x7424, 0xF322, 0xF3B2, 0xFE37, 0xE008, 0xF29D,
	0xF356, 0xE020, 0xF233, 0xF427, 0xE00C, 0xF356, 0xE008, 0xF43A, 0xF467, 0xE004, 0xF477, 0xE014,
	0xF358, 0xF437, 0xE004, 0xF356, 0xE010, 0xF437, 0xE008, 0xF356, 0xE00C, 0xF437, 0xE020, 0xF358,
	0xF246, 0xE018, 0xF3E1, 0xF322, 0xF3A2, 0xF437, 0xE004, 0xF356, 0xE020, 0xF246, 0xE01C, 0xF3C1,
	0xF322, 0xF29D, 0xF3B2, 0xF437, 0xE008, 0xF366, 0x64E3, 0xE020, 0xF233, 0x7448, 0xF427, 0xE00C,
	0xF366, 0xE008, 0xF43A, 0xF487, 0xE004, 0xF497, 0xE014, 0xF368, 0xF437, 0xE004, 0xF366, 0xE010,
	0xF437, 0xE008, 0xF366, 0xE00C, 0x68F3, 0xD913, 0xF437, 0xE020, 0xF368, 0x780C, 0xF246, 0xE018,
	0xF3E1, 0xF322, 0xF3A2, 0xF437, 0xE004, 0xF366, 0xE020, 0xF246, 0xE01C, 0xF3C1, 0xE600, 0x6E63,
	0x6563, 0xF322, 0xF3B2, 0xF437, 0xE402, 0xA159, 0xEA03, 0xFEF8, 0x009C, 0x0000, 0x0000, 0x0001,
	0xE140, 0x8C32, 0xE0F8, 0x8C32, 0xE12C, 0x8C32, 0xE130, 0x8C32, 0xEE28, 0x8C32, 0x6C43, 0x4C08,
	0x4C00, 0x6343, 0x3C3C, 0x6B53, 0x4C08, 0x6353, 0x4B08, 0xF39D, 0xE020, 0x3CDC, 0xF2C6, 0x4B00,
	0x3B3C, 0xF235, 0x4B08, 0xE120, 0x3BDC, 0x31BC, 0xF218, 0x0029, 0xCA01, 0xF235, 0x0229, 0x72FF,
	0x622B, 0x202A, 0x2008, 0x8B01, 0xA101, 0x0009, 0xE020, 0xF29D, 0xF4C6, 0x63E3, 0xF1B6, 0xE018,
	0xF34C, 0x66E3, 0xF34D, 0xF320, 0xF141, 0xF5C6, 0xF43C, 0xF413, 0xF3B6, 0xF15C, 0xE01C, 0xF351,
	0xF6C6, 0xF5EC, 0xF04C, 0xF13E, 0xF3B6, 0xF0FC, 0xF361, 0xF51E, 0xF16C, 0xF04C, 0xF6CC, 0xF13E,
	0xF0DC, 0xF61E, 0x4608, 0xF04C, 0x4600, 0x363C, 0x6343, 0x4608, 0x368C, 0x7618, 0xE008, 0xF65B,
	0xF66B, 0xF62B, 0xF5C6, 0xF3B6, 0xE004, 0xF25C, 0xF351, 0xF23E, 0xF62B, 0xF3B6, 0xF5C6, 0x6C43,
	0x4C08, 0xF351, 0xF25C, 0x4C00, 0x3C3C, 0x4C08, 0xF23E, 0xF62B, 0x6092, 0x8823, 0x8D10, 0x3CDC,
	0x6353, 0x4308, 0x6253, 0x4300, 0x332C, 0xF04C, 0x4308, 0x1FC1, 0x33DC, 0xF5C8, 0xF338, 0xF25C,
	0xF351, 0xF23E, 0xA0AE, 0xF62B, 0x64C2, 0xF28D, 0x6243, 0x4229, 0x4219, 0x622C, 0x425A, 0xF32D,
	0xF235, 0x8F03, 0xF53C, 0xC730, 0xF308, 0xF530, 0x6243, 0x4229, 0x622C, 0xF28D, 0x425A, 0xF32D,
	0xF235, 0x8F03, 0xF63C, 0xC72A, 0xF308, 0xF630, 0x6243, 0x4219, 0x622C, 0xF28D, 0x425A, 0xF32D,
	0xF235, 0x8F03, 0xF73C, 0xC724, 0xF308, 0xF730, 0x644C, 0xF28D, 0x445A, 0xF32D, 0xF235, 0x8F05,
	0xF83C, 0xC71F, 0xF98C, 0xF308, 0xA001, 0xF930, 0xF98C, 0x6453, 0x4408, 0x4400, 0x6353, 0x343C,
	0xF28D, 0x4408, 0x34DC, 0x6442, 0x6243, 0x4229, 0x4219, 0x622C, 0x425A, 0xF32D, 0xF235, 0x8F03,
	0xF83C, 0xC713, 0xF308, 0xF830, 0x6243, 0x4229, 0x622C, 0xF28D, 0x425A, 0xF32D, 0xF235, 0x8F03,
	0xFA3C, 0xC70D, 0xF308, 0xFA30, 0x6243, 0x4219, 0x622C, 0xF28D, 0x425A, 0xF32D, 0xF235, 0x8F03,
	0xFB3C, 0xC707, 0xF308, 0xFB30, 0x644C, 0xF38D, 0x445A, 0xF22D, 0xF325, 0x8F07, 0xFF2A, 0xC702,
	0xF3F8, 0xF208, 0xA003, 0xF320, 0x0000, 0x4F80, 0xF3F8, 0xF851, 0xF25C, 0xF04C, 0xE008, 0xFF37,
	0xF391, 0xD370, 0xFA61, 0xF28E, 0xF16C, 0x435A, 0xFB71, 0xF57C, 0xF1AE, 0xF82C, 0xF29C, 0xF23E,
	0xF38C, 0xF61C, 0xF42C, 0xF20D, 0xF235, 0x8D02, 0xF5BE, 0xF220, 0xF321, 0xF33D, 0xD265, 0x045A,
	0x425A, 0x4428, 0xF30D, 0xF365, 0x8D02, 0x4418, 0xF330, 0xF631, 0xF63D, 0xD260, 0x035A, 0x425A,
	0x4328, 0xF30D, 0xF355, 0x8D02, 0x243B, 0xF330, 0xF531, 0xF53D, 0xD25A, 0x035A, 0x425A, 0x4318,
	0xF30D, 0xF345, 0x8D02, 0x243B, 0xF330, 0xF431, 0xF43D, 0x035A, 0x243B, 0x2646, 0x7E01, 0x6653,
	0x4608, 0x4600, 0x6353, 0x363C, 0xF39D, 0x4608, 0xE020, 0x36DC, 0xF266, 0xF235, 0x8B1A, 0x64E3,
	0x4408, 0x4400, 0x63E3, 0x343C, 0x7614, 0x4408, 0xF268, 0x348C, 0x7418, 0x76FC, 0xF42B, 0xF268,
	0x76FC, 0x7E01, 0xF42B, 0xF268, 0x76FC, 0xF42B, 0xF268, 0x76FC, 0xF42B, 0xF268, 0x76FC, 0xF42B,
	0xF168, 0xF41B, 0x6453, 0x7501, 0x35A3, 0x8901, 0xAEB2, 0x0009, 0xD33D, 0x6232, 0x2228, 0x8907,
	0x64D3, 0x7448, 0xF348, 0xE048, 0xF837, 0xE06C, 0xF348, 0xF837, 0x6483, 0xF449, 0xF59D, 0x7720,
	0xF34C, 0xF54D, 0xF350, 0xD535, 0xF73B, 0xF74B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B,
	0xF349, 0xF73B, 0xF348, 0xF73B, 0x2756, 0x0783, 0x6483, 0x7424, 0xF449, 0x7740, 0xF34C, 0xF350,
	0xF73B, 0xF74B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B,
	0x2756, 0x0783, 0x60E3, 0x8803, 0x8D15, 0x7720, 0x6483, 0x746C, 0xF449, 0x7720, 0xF34C, 0xF350,
	0xF73B, 0xF74B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B,
	0x2756, 0x0783, 0x7720, 0x6483, 0x7448, 0xF449, 0x7720, 0xD316, 0xF34C, 0xF350, 0xF73B, 0xF74B,
	0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF349, 0xF73B, 0xF348, 0xF73B, 0x2736, 0x0783,
	0xD40E, 0x7720, 0x6242, 0x32EC, 0x2422, 0x910D, 0x6073, 0x3F1C, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9,
	0x68F6, 0x69F6, 0x6AF6, 0x6BF6, 0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0x0108, 0x0000, 0x0000, 0x4F00,
	0xD434, 0x8C2A, 0x0000, 0xE000, 0x0000, 0xF000, 0xE170, 0x8C32, 0x7414, 0x6146, 0x6346, 0x6746,
	0x0383, 0x6246, 0x6533, 0x7510, 0xF049, 0xF149, 0xF249, 0xF349, 0x0583, 0xE000, 0xE600, 0xFB9D,
	0xF99D, 0xF3FD, 0xF439, 0xF639, 0xF5FD, 0xF89D, 0x7510, 0xF863, 0x7210, 0x0583, 0xF3FD, 0xF29B,
	0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF582, 0xF28B, 0xF482, 0xF530, 0x7001, 0xF25B, 0xC801,
	0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283, 0x4110, 0x8FE0, 0x7210, 0xC801, 0x8901, 0x0793,
	0x0283, 0x000B, 0x6063, 0x0009, 0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49,
	0xFE49, 0xFF8D, 0xF3FD, 0xF01C, 0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED,
	0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC, 0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383,
	0x6246, 0x6533, 0xFE02, 0x7520, 0xF049, 0xF149, 0xF249, 0xF349, 0x0583, 0xE000, 0xE600, 0xF3FD,
	0xF439, 0xF639, 0xF5FD, 0xF839, 0xFA39, 0xFBED, 0xF79D, 0x7520, 0xF763, 0x0583, 0xF3FD, 0xFBF5,
	0x7210, 0x8900, 0xFBFC, 0xF2BB, 0xFB9D, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF572, 0xF27B,
	0xF472, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283, 0x4110,
	0x8FD9, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063,
	0x000B, 0x0009, 0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x750C, 0xF049, 0xF149,
	0xF249, 0xF349, 0x0583, 0xE000, 0xE600, 0xFB9D, 0xF99D, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD,
	0xF89D, 0x750C, 0xF863, 0x7210, 0x0583, 0xF29B, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF582,
	0xF28B, 0xF482, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283,
	0x4110, 0x8FE0, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x0009, 0x000B, 0x0009,
	0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x7510, 0xF049, 0xF149, 0xF249, 0xF349,
	0x0583, 0xE000, 0xE600, 0xFB9D, 0xF99D, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD, 0xF89D, 0x7510,
	0xF863, 0x7210, 0x0583, 0x7304, 0xF29B, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF582, 0xF28B,
	0xF482, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283, 0x4110,
	0x8FDF, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x000B, 0x0009, 0x7414, 0x6146,
	0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x7510, 0xF849, 0xF949, 0xFA49, 0xFB49, 0x0583, 0xE000,
	0xE600, 0xF439, 0xF539, 0x7510, 0xF639, 0xF79D, 0xF5FD, 0x0583, 0xF09D, 0xF063, 0xF19D, 0x7210,
	0xF615, 0xF139, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592, 0xF3FD, 0xF24E, 0x7001, 0xF35E,
	0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110, 0xF3FD, 0x8FDE, 0x7210, 0xC801,
	0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x0009, 0x000B, 0x0009, 0x7414, 0x6146, 0x6346, 0x6746,
	0x0383, 0x6246, 0x6533, 0x7510, 0xF049, 0xF149, 0xF249, 0xF349, 0xC718, 0xF908, 0x0583, 0xE000,
	0xE600, 0xFB9D, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD, 0x6436, 0xF89D, 0x7510, 0xF863, 0x7210,
	0x0583, 0x4429, 0x644F, 0x445A, 0xFA2D, 0xFA92, 0xF2AB, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402,
	0xF582, 0xF28B, 0xF482, 0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720,
	0x0283, 0x4110, 0x8FDA, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0xFFFF, 0x37FF,
	0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C,
	0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC,
	0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533, 0xFE02, 0x7518,
	0xF849, 0xF949, 0xFA49, 0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD,
	0xF039, 0xF139, 0xF239, 0xF39D, 0xF3ED, 0xF09D, 0x7518, 0xF063, 0x0583, 0xF19D, 0xF3F5, 0x7210,
	0x8900, 0xF3FC, 0xF615, 0xF13C, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC, 0xF592, 0xF3FD, 0xF24E,
	0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283, 0x4110, 0xF3FD, 0x8FD6,
	0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063, 0x0009,
	0x000B, 0x0009, 0xFFFB, 0xFFEB, 0xFFDB, 0xFFCB, 0xFC49, 0xFD49, 0xFE49, 0xFF8D, 0xF3FD, 0xF01C,
	0xF23C, 0xF3ED, 0xF45C, 0xF67C, 0xF7ED, 0xF89C, 0xFABC, 0xFBED, 0xF3FD, 0xFC3C, 0xFD7C, 0xFEBC,
	0xF049, 0xFF49, 0x6146, 0xFC02, 0x6346, 0xFD02, 0x6746, 0x0383, 0x6246, 0x6533, 0xFE02, 0x751C,
	0xF049, 0xF149, 0xF249, 0xF349, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0xF639, 0xF79D, 0xF5FD,
	0xF839, 0xF939, 0xFA39, 0xFB9D, 0xFBED, 0xF79D, 0x751C, 0xF763, 0x0583, 0x7304, 0xFBF5, 0x7210,
	0x8900, 0xFBFC, 0xF2BB, 0xFB9D, 0xF6B5, 0x8900, 0x7601, 0xF512, 0xF402, 0xF572, 0xF27B, 0xF472,
	0xF530, 0x7001, 0xF25B, 0xC801, 0xF420, 0x8F03, 0xF24B, 0x0793, 0x7720, 0x0283, 0x4110, 0x8FD6,
	0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0xFCF9, 0xFDF9, 0xFEF9, 0xFFF9, 0x000B, 0x6063, 0x0009,
	0x000B, 0x0009, 0x7414, 0x6146, 0x6346, 0x6746, 0x0383, 0x6246, 0x6533, 0x7510, 0xF849, 0xF949,
	0xFA49, 0xFB49, 0x0583, 0xE000, 0xE600, 0xF439, 0xF539, 0x751C, 0xF639, 0xF79D, 0xF5FD, 0x0583,
	0xF09D, 0x730C, 0xF063, 0xF29D, 0x7210, 0xF625, 0xF139, 0x8900, 0x7601, 0xF2AC, 0xF482, 0xF3BC,
	0xF592, 0xF3FD, 0xF24E, 0x7001, 0xF35E, 0xC801, 0xF20B, 0x8F03, 0xF22B, 0x0793, 0x7720, 0x0283,
	0x4110, 0xF3FD, 0x8FDD, 0x7210, 0xC801, 0x8901, 0x0793, 0x0283, 0x000B, 0x6063, 0x000B, 0x0009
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

#define GT_ROUTINES 12
#include "gt_sh4.h"

static const u32 gt_pcs[GT_ROUTINES] = { 0, GT_CNK_V, GT_CNK_VN, GT_CNK_STRIP, GT_VOL_V, GT_VOL_TRI, GT_CEL_V,
	GT_CEL_STRIP, GT_CEL_FLAT, GT_CNK_NEAR, GT_CNK_VC, GT_CNK_VW };
static const char *gt_names[GT_ROUTINES] = { "", "chunk vertices", "lit chunk vertices", "chunk strips",
	"volume vertices", "volume triangles", "cel vertices", "cel strips", "cel strips of a colour",
	"chunk strips near the eye", "chunk vertices of 12 bytes", "chunk vertices of 28 bytes" };
/* (the Ninja routines' kinds, by the test's numbers; and where this
 * game's Ninja keeps what they read and count) */
static const int gt_kinds[GT_ROUTINES] = { -1, PDC_NINJA_CNK_V, PDC_NINJA_CNK_VN, PDC_NINJA_CNK_STRIP, -1, -1, -1,
	-1, -1, PDC_NINJA_CNK_NEAR, PDC_NINJA_CNK_VC, PDC_NINJA_CNK_VW };
static const gt_ninja_at_t gt_at = { 0x8C32E170u, 0x8C32E16Cu, 0x8C32E140u, 0x8C32E0F8u, 0x8C32E12Cu, 0x8C32E130u,
	0x8C32EE28u, 0x8C2AD434u };

static void gt_case(gt_cpu_t *c, int k)
{
	u32 n, i;

	if (gt_kinds[k] >= 0)
	{
		/* Ninja's (gt_sh4.h) */
		gt_ninja_case(c, (unsigned)gt_kinds[k], gt_pcs[k], &gt_at);
		return;
	}
	gt_cpu(c, gt_pcs[k]);
	gt_touch = GT_STACK - 4;
	switch (k)
	{
	case 6: /* the cel-shaded vertices */
	{
		const u32 step = 24u;

		n = 1 + gt_rnd() % 100;
		for (i = 0; i < n * step / 4; i++)
			gt_putf(GT_TAB + i * 4, gt_float(i % (step / 4) < 3 ? 300.0f : 1.0f));
		gt_params(n, GT_TAB, gt_rnd() % 4 ? GT_SQ + (gt_rnd() % 64) * 16 : GT_OUT, 1);
		c->r[4] = GT_IN;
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
	for (i = 0; i < sizeof(gt_near_code) / 2; i++)
		_vmem_WriteMem16(0x8C232D60u + i * 2, gt_near_code[i]);
}

static void geo_check(void)
{
	const pdc_patch_title_t *title = &pdc_patch_title_jgr;
	gt_cpu_t c;
	int k, brk, took;
	u32 i, j;

	gt_title = title;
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
			CHECK(off == NULL || gt_kinds[k] < 0 || !found
					|| pdc_ninja_first((unsigned)gt_kinds[k]) == _vmem_ReadMem16(gt_pcs[k]));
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
			if (brk == GT_BREAK_SENT && k != 3 && k != 5 && k != 7 && k != 8 && k != 9)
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
					if (k == 1 || k == 2 || k == 6 || k == 10 || k == 11)
						wr(GT_IN + 24, 0x0C700000u);
					else if (k == 4)
						wr(GT_IN + 4, 0xA5700000u);
					else
						c.r[5] = 0x8F700000u;
					break;
				case 1: /* a count of 0 */
					if (k == 1 || k == 2 || k == 6 || k == 10 || k == 11)
						wr(GT_IN + 20, 0);
					else if (k == 4)
						wr(GT_IN, 0);
					else if (k == 3 || k == 5 || k == 9)
						c.r[6] &= ~0x3FFFu;
					else
						c.r[6] = 0;
					break;
				case 2: /* the strips to main memory, not the store queues */
					if (k == 3 || k == 5 || k == 7 || k == 8 || k == 9)
						c.r[7] = GT_OUT;
					else if (k == 4)
						wr(GT_IN + 12, 0x0C640000u);
					else
						wr(GT_IN + 32, 0x0C640000u);
					break;
				case 3: /* a strip of two, a cel vertex neither lit nor unlit */
					if (k == 3 || k == 7 || k == 8 || k == 9)
						_vmem_WriteMem16(GT_IN, gt_rnd() % 2 ? 2 : 0xFFFEu);
					if (k == 7)
					{
						_vmem_WriteMem16(GT_IN, 3);
						_vmem_WriteMem16(GT_IN + 2, 5);
						wr(GT_TAB + 5 * 32u, 2);
					}
					if (k != 3 && k != 7 && k != 8 && k != 9)
						continue;
					break;
				case 4: /* the store queues not there (the MMU in full) */
					pdc_patch_sq = NULL;
					if (k == 1 || k == 2 || k == 6 || k == 10 || k == 11)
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
		{ gt_celv_code, sizeof(gt_celv_code) / 2, 0x8C2956E0u },
		{ gt_near_code, sizeof(gt_near_code) / 2, 0x8C232D60u }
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
	printf("jgr_test boot: the models' routines %s the disc's\n", ok ? "are" : "are NOT");
	/* (and the cities' tests of a part, which the drawing's traps answer
	 * for: Expansion RAM Enhancements' sections) */
	for (p = 0, i = 0; f && p < SEC_CODES; p++)
	{
		int same = !fseek(f, (long)(sec_code[p].at - 0x8C010000u), SEEK_SET);

		for (i = 0; same && i < sec_code[p].n; i++)
		{
			const int lo = fgetc(f), hi = fgetc(f);

			same = lo != EOF && hi != EOF && (u16)(lo | hi << 8) == sec_code[p].code[i];
		}
		if (!same)
		{
			printf("jgr_test boot: the cities' test at %08X is NOT the disc's\n", sec_code[p].at);
			ok = 0;
		}
	}
	if (f)
		fclose(f);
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
	CHECK(find(off, off_count, PRINT) && find(off, off_count, PRINT)->value == 0x4F22u);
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
		/* the text's routine is a trap (text_check) */
		CHECK(on && find(on, on_count, PRINT) && find(on, on_count, PRINT)->value == PDC_PATCH_TRAP);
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
		text_check(rates[r]);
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
	fixture7_check();
	fixture6_check();
	gfx_check();
	gfx_wide_apart();
	gfx_fade_check();
	gfx_sign_check();
	wide_check();
	xram_check();
	xram_cache_check();
	fast_io_check();
	fast_end_check();
	sections_check();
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
