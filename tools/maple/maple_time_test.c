/* How long a maple transfer takes (core/hw/maple/maple_if.c), by itself,
 * with a machine of the test's own: the frames of a transfer are put in the
 * test's memory, the transfer is made as the display's vertical blank makes
 * one, and what the controller is asked to wake it at is its length in
 * cycles.
 *
 * What is held here: the figures upstream came to through Silent Scope (the
 * console sends at 2 Mbit/s, a device answers at 740 kbit/s) for every
 * device and every disc; and, with Fast I/O Enhancements in force for the
 * disc in the drive, a memory card's answers at the bus's own speed, which
 * is the least the wire can carry them in. A controller's answers, a
 * microphone's, and everything of a disc that is no title's or of a real
 * disc in a drive, are the figures above whatever Fast I/O says.
 *
 * Why it matters: a card answers a block read with 512 bytes, and the file
 * libraries of the games ask every port at once while they look for their
 * file. Four such answers outlast a vertical blank at the card's own speed,
 * and the library, which sends one command a vertical blank at the most,
 * then takes two of them for every command. At the bus's speed they fit,
 * and a command is one vertical blank - the library's own floor. */
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "hw/maple/maple_if.h"
#include "hw/maple/maple_devs.h"
#include "hw/holly/sb.h"
#include "hw/sh4/sh4_sched.h"

static int fails;

static void fail(const char *what, u64 got, u64 want)
{
	printf("maple_time_test: FAIL: %s: %lu, not %lu\n", what,
			(unsigned long)got, (unsigned long)want);
	fails++;
}

/* ---- the machine the transfer is made on ---- */

settings_t settings;
RegisterStruct sb_regs[SB_REGS];

/* the table of frames is read from here on */
#define RAM_BASE 0x0C000000u
#define RAM_BYTES (64 * 1024)

static u8 ram[RAM_BYTES];
unsigned RAM_SIZE = RAM_BYTES;
unsigned RAM_MASK = RAM_BYTES - 1;

u8 *GetMemPtr(u32 addr, u32 size)
{
	const u32 at = addr & (RAM_BYTES - 1);
	if (((addr >> 26) & 7) != 3 || at + size > RAM_BYTES)
		return NULL;
	return &ram[at];
}

u32 _vmem_ReadMem32(u32 addr)
{
	u32 v = 0;
	const u8 *p = GetMemPtr(addr, 4);
	if (p)
		memcpy(&v, p, 4);
	return v;
}

/* what the controller was asked to wake the transfer at */
static int asked;
static int scheduled;

int sh4_sched_register(int tag, sh4_sched_callback *cb) { (void)tag; (void)cb; return 1; }
u64 sh4_sched_now64(void) { return 0; }
bool sh4_sched_is_scheduled(int id) { (void)id; return scheduled != 0; }

void sh4_sched_request(int id, int cycles)
{
	(void)id;
	asked = cycles;
	scheduled = cycles >= 0;
}

void asic_RaiseInterrupt(HollyInterruptID id) { (void)id; }
void sb_rio_register(u32 addr, RegIO flags, RegReadAddrFP *rf, RegWriteAddrFP *wf)
{
	(void)addr; (void)flags; (void)rf; (void)wf;
}
void spg_gun_occupy_cancel(void) {}
bool spg_gun_pending(void) { return false; }
bool spg_maple_defer(void) { return false; }
void maple_jvs_firmware_reset(void) {}
void maple_jvs_serialize_v21(void **d, unsigned int *s) { (void)d; (void)s; }
void maple_jvs_unserialize_v21(void **d, unsigned int *s) { (void)d; (void)s; }
void maple_jvs_state_before_v21(void) {}
void mcfg_CreateDevices(void) {}
void mcfg_DestroyDevices(void) {}
void mcfg_ReconcileDevices(bool full) { (void)full; }
bool mcfg_DevicesAsSettingsSay(void) { return true; }
void maple_dev_flush_save(maple_device *dev) { (void)dev; }
bool ra_serialize(const void *src, unsigned int size, void **data, unsigned int *total)
{
	(void)src; (void)size; (void)data; (void)total;
	return true;
}
bool ra_unserialize(void *dst, unsigned int size, void **data, unsigned int *total)
{
	(void)dst; (void)size; (void)data; (void)total;
	return true;
}

/* Fast I/O Enhancements, as the Patch Manager answers for the disc in the
 * drive (core/patch/patch_manager.c): whether a load may be done at once
 * now, and the value in force - 1 is the option's ON, and 2 and up are a
 * title's own for its tests. */
static unsigned fast_io;
int pdc_patch_fast_io(void) { return fast_io != 0; }
unsigned pdc_patch_manager_fast_io(void) { return fast_io; }

/* ---- the devices ---- */

/* what each device answers with, the frame's own header included */
static u32 answer_bytes;

static maple_device devices[4][6];

u32 maple_dev_dma(maple_device *dev, u32 *in, u32 in_len, u32 *out)
{
	(void)dev; (void)in; (void)in_len;
	memset(out, 0, answer_bytes);
	return answer_bytes;
}

bool maple_dev_has_slots(maple_device *dev) { return dev->type == MDT_SegaController; }
bool maple_dev_lightgun_pos(maple_device *dev) { (void)dev; return false; }

static void plug(int bus, MapleDeviceType slot)
{
	devices[bus][5].type = MDT_SegaController;
	devices[bus][5].bus_id = (u8)bus;
	devices[bus][5].bus_port = 5;
	MapleDevices[bus][5] = &devices[bus][5];
	if (slot == MDT_None)
		return;
	devices[bus][0].type = slot;
	devices[bus][0].bus_id = (u8)bus;
	devices[bus][0].bus_port = 0;
	MapleDevices[bus][0] = &devices[bus][0];
}

static void unplug_all(void)
{
	int bus, port;
	for (bus = 0; bus < 4; bus++)
		for (port = 0; port < 6; port++)
			MapleDevices[bus][port] = NULL;
}

/* ---- the transfer ---- */

/* The cycles a transfer takes whose table is @count frames of @words words,
 * one for every bus in turn, each addressed to the first slot of its bus
 * (to_slot) or to the controller itself, and each answered with
 * answer_bytes. The answers go to the end of memory. */
static int transfer(int count, u32 words, int to_slot)
{
	u32 at = 0, v;
	int n;

	memset(ram, 0, sizeof(ram));
	for (n = 0; n < count; n++)
	{
		/* pattern 0 (START), the bus in bits 16-17, the last frame marked */
		v = (words - 1) | ((u32)(n & 3) << 16) | (n == count - 1 ? 0x80000000u : 0);
		memcpy(&ram[at], &v, 4);
		v = RAM_BASE + RAM_BYTES - 4096;
		memcpy(&ram[at + 4], &v, 4);
		/* the frame: the command, who it is for, who it is from, its words */
		v = MDCF_BlockRead | ((u32)(to_slot ? 0x01 : 0x20) << 8) | ((words - 1) << 24);
		memcpy(&ram[at + 8], &v, 4);
		at += 8 + words * 4;
	}
	asked = 0;
	scheduled = 0;
	SB_MDSTAR = RAM_BASE;
	SB_MMSEL = 1;		/* the frames are read as they are, not swapped */
	SB_MSYS = 0x3A980000;	/* the trigger is not reset by hand */
	SB_MDEN = 1;
	SB_MDTSEL = 1;		/* the display's vertical blank makes the transfer */
	maple_vblank();
	return asked;
}

/* What upstream's figures make of a transfer of @in bytes from the console
 * and @out from the devices */
static u64 wire(u32 in, u32 out)
{
	u64 cycles = (u64)SH4_MAIN_CLOCK * in / (2000000 / 8)
		+ (u64)SH4_MAIN_CLOCK * out / (740000 / 8);
	return cycles > (u64)SH4_MAIN_CLOCK ? (u64)SH4_MAIN_CLOCK : cycles;
}

/* The same with the cards' answers at the bus's own speed */
static u64 at_bus(u32 in, u32 out, u32 card)
{
	u64 cycles = (u64)SH4_MAIN_CLOCK * (in + card) / (2000000 / 8)
		+ (u64)SH4_MAIN_CLOCK * out / (740000 / 8);
	return cycles > (u64)SH4_MAIN_CLOCK ? (u64)SH4_MAIN_CLOCK : cycles;
}

/* a frame of @words words, and what a device answers it with, on the wire */
#define SENT(words) ((words) * 4 + 3)
#define BACK(bytes) ((bytes) + 3)

/* a card's answer to a block read: the frame's header, the function, the
 * block, and the block's 512 bytes */
#define CARD_BLOCK (4 + 4 + 4 + 512)
/* a controller's answer to a look at its buttons */
#define PAD_STATE (4 + 4 + 8)

/* A vertical blank of the display, in cycles: what decides how many of them
 * the game's library takes for one command of its own */
#define VBLANK_60 (SH4_MAIN_CLOCK / 60)
#define VBLANK_120 (SH4_MAIN_CLOCK / 120)

static void one_card(void)
{
	const u32 in = SENT(2), out = BACK(CARD_BLOCK);

	unplug_all();
	plug(0, MDT_SegaVMU);
	answer_bytes = CARD_BLOCK;

	fast_io = 0;
	if ((u64)transfer(1, 2, 1) != wire(in, out))
		fail("a card's block, Fast I/O off", (u64)asked, wire(in, out));
	fast_io = 1;
	if ((u64)transfer(1, 2, 1) != at_bus(in, 0, out))
		fail("a card's block, Fast I/O on", (u64)asked, at_bus(in, 0, out));
	/* either way it is over before the next vertical blank, at 60 and at
	 * 120: one card at a time is a command a vertical blank as it is, and
	 * the option has nothing to take there */
	if (wire(in, out) >= VBLANK_120)
		fail("one card outlasts a vertical blank at 120", wire(in, out), VBLANK_120 - 1);
}

static void four_cards(void)
{
	/* the file libraries ask every port at once while they look for their
	 * file */
	const u32 in = 4 * SENT(2), out = 4 * BACK(CARD_BLOCK);
	int b;

	unplug_all();
	for (b = 0; b < 4; b++)
		plug(b, MDT_SegaVMU);
	answer_bytes = CARD_BLOCK;

	fast_io = 0;
	if ((u64)transfer(4, 2, 1) != wire(in, out))
		fail("four cards' blocks, Fast I/O off", (u64)asked, wire(in, out));
	/* and that is what makes the library take two vertical blanks a
	 * command with the option off */
	if (wire(in, out) <= VBLANK_60)
		fail("four cards' blocks fit a vertical blank with Fast I/O off",
				wire(in, out), (u64)VBLANK_60 + 1);

	fast_io = 1;
	if ((u64)transfer(4, 2, 1) != at_bus(in, 0, out))
		fail("four cards' blocks, Fast I/O on", (u64)asked, at_bus(in, 0, out));
	/* with the option the transfer is over inside the vertical blank it
	 * began in, at 60, so the library takes one of them a command */
	if (at_bus(in, 0, out) >= VBLANK_60)
		fail("four cards' blocks do not fit a vertical blank with Fast I/O on",
				at_bus(in, 0, out), (u64)VBLANK_60 - 1);
}

static void controllers(void)
{
	/* a controller's answer is the controller's, whatever Fast I/O says */
	const u32 in = 4 * SENT(2), out = 4 * BACK(PAD_STATE);
	int b;

	unplug_all();
	for (b = 0; b < 4; b++)
		plug(b, MDT_None);
	answer_bytes = PAD_STATE;

	fast_io = 0;
	if ((u64)transfer(4, 2, 0) != wire(in, out))
		fail("the controllers, Fast I/O off", (u64)asked, wire(in, out));
	fast_io = 1;
	if ((u64)transfer(4, 2, 0) != wire(in, out))
		fail("the controllers, Fast I/O on", (u64)asked, wire(in, out));
}

static void others(void)
{
	/* a microphone in the slot a card would be in is not a card */
	const u32 in = SENT(2), out = BACK(CARD_BLOCK);

	unplug_all();
	plug(0, MDT_Microphone);
	answer_bytes = CARD_BLOCK;
	fast_io = 1;
	if ((u64)transfer(1, 2, 1) != wire(in, out))
		fail("a microphone with Fast I/O on", (u64)asked, wire(in, out));
}

static void mixed(void)
{
	/* cards and controllers answering in one transfer: the cards' answers
	 * at the bus's speed, the controllers' at the controllers'. The test's
	 * devices answer with one length, so what is read here is which rate
	 * each was taken at, not how much each said. */
	const u32 in = 2 * SENT(2), out = 2 * BACK(CARD_BLOCK);
	int got;

	unplug_all();
	plug(0, MDT_SegaVMU);
	plug(1, MDT_SegaVMU);
	answer_bytes = CARD_BLOCK;
	fast_io = 1;
	got = transfer(2, 2, 1);
	if ((u64)got != at_bus(in, 0, out))
		fail("two cards' frames with Fast I/O on", (u64)got, at_bus(in, 0, out));
	/* the same frames answered by the controllers themselves */
	MapleDevices[0][0] = NULL;
	MapleDevices[1][0] = NULL;
	got = transfer(2, 2, 0);
	if ((u64)got != wire(in, out))
		fail("the controllers' own frames with Fast I/O on", (u64)got, wire(in, out));
}

static void tests_own_value(void)
{
	/* "verify" and up are a title's own for its tests, where a read is made
	 * at once and by the drive as well and the two are compared: the
	 * machine's timing is the option off's there, the card's answers with
	 * it */
	const u32 in = 4 * SENT(2), out = 4 * BACK(CARD_BLOCK);
	int b;

	unplug_all();
	for (b = 0; b < 4; b++)
		plug(b, MDT_SegaVMU);
	answer_bytes = CARD_BLOCK;
	for (fast_io = 2; fast_io <= 4; fast_io++)
		if ((u64)transfer(4, 2, 1) != wire(in, out))
			fail("four cards' blocks at a title's own value", (u64)asked, wire(in, out));
}

static void capped(void)
{
	/* more than a second's worth of answers is a second, as it always was */
	int b, n;

	unplug_all();
	for (b = 0; b < 4; b++)
		plug(b, MDT_SegaVMU);
	answer_bytes = CARD_BLOCK;
	for (n = 0; n < 2; n++)
	{
		fast_io = n;
		/* 500 frames of a card's block: 262 KB from the cards, which is
		 * more than a second either way */
		if (transfer(500, 2, 1) != SH4_MAIN_CLOCK)
			fail(n ? "the cap, Fast I/O on" : "the cap, Fast I/O off",
					(u64)asked, (u64)SH4_MAIN_CLOCK);
	}
}

int main(void)
{
	settings.System = DC_PLATFORM_DREAMCAST;
	maple_Init();
	one_card();
	four_cards();
	controllers();
	others();
	mixed();
	tests_own_value();
	capped();
	if (fails)
	{
		printf("maple_time_test: %d FAILED\n", fails);
		return 1;
	}
	printf("maple_time_test: ok\n");
	return 0;
}
