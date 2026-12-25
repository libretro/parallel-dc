/* nullDC.c : Makes magic cookies */


/* initialse Emu */
#include <retro_atomic.h>
#include "types.h"
#include "emulator.h"
#include <compat/strl.h>
#include "hw/mem/_vmem.h"
#include "paths.h"
#include <string.h>
#include <stdio.h>

#include "types.h"
#include "hw/flashrom/flashrom.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/sh4_sched.h"
#include "imgread/common.h"	/* (GetFile) */
#include "hw/pvr/spg.h"
#include "hw/maple/maple_if.h"
#include "hw/arm7/arm7.h"

#include "hw/naomi/naomi_cart.h"

#include "reios/reios.h"
#include "reios/gdrom_hle.h"
#include "hw/sh4/sh4_opcode_list.h"

#include <libretro.h>

unsigned FLASH_SIZE;
unsigned BBSRAM_SIZE;
unsigned BIOS_SIZE;
unsigned RAM_SIZE;
unsigned ARAM_SIZE;
unsigned VRAM_SIZE;
unsigned RAM_MASK;
unsigned ARAM_MASK;
unsigned VRAM_MASK;

settings_t settings;


/*
	libndc

	//initialise (and parse the command line)
	ndc_init(argc,argv);

	...
	//run a dreamcast slice
	//either a frame, or up to 25 ms of emulation
	//returns 1 if the frame is ready (fb needs to be flipped -- i'm looking at you android)
	ndc_step();

	...
	//terminate (and free everything)
	ndc_term()
*/

int GetFile(char *szFileName, char *szParse, u32 flags)
{
   /* No disc image when the content is an ELF: the drive stays empty */
   if (!boot_to_bios && game_data)
   {
      strcpy(szFileName, game_data);
      strcpy(settings.imgread.DefaultImage, szFileName);
   }

	return 1; 
}


/* On failure nothing stays initialised: each plugin brought up before the
 * failing one is terminated again, so the caller sees the same state it
 * started from. */
s32 plugins_Init(void)
{
   s32 rv;

   if ((rv = libPvr_Init()))
      return rv;

   if ((rv = libGDR_Init()))
      goto fail_pvr;

   if (settings.System != DC_PLATFORM_DREAMCAST)
   {
      if (!naomi_cart_SelectFile())
      {
         rv = -1;
         goto fail_gdr;
      }
   }

   if ((rv = libAICA_Init()))
      goto fail_gdr;

   if ((rv = libARM_Init()))
      goto fail_aica;

   return 0;

fail_aica:
   libAICA_Term();
fail_gdr:
   naomi_cart_Close();
   libGDR_Term();
fail_pvr:
   libPvr_Term();
   return rv;
}

void plugins_Term(void)
{
   /* term all plugins */
   /* libExtDevice_Term(); */
   
	/* arm7_Term ? */
   libAICA_Term();

   libGDR_Term();
   libPvr_Term();
}

void plugins_Reset(bool hard)
{
	libPvr_Reset(hard);
	libGDR_Reset(hard);
	libAICA_Reset(hard);
   libARM_Reset(hard);

	/* libExtDevice_Reset(Manual); */
}

#include "rom_luts.h"

/* What a game's own settings put in place of the options': the options
 * are read again on a reset and whenever one of them is changed, and these
 * are put back after them (dc_apply_game_settings()) for as long as the
 * game is loaded. -1: the option's. */
static int game_cable = -1;
static int game_alpha_sort_mode = -1;

/* A broadcast standard a game is started in is written to the flash's
 * factory settings for as long as it runs; what was there is put back
 * before the flash is saved, for the games that come after. */
static int game_broadcast = -1;
static u8 flash_broadcast[2];
/* The same for a language, which is also in the user's settings in the
 * flash: -1 there when the flash had none to put back. */
static int game_language = -1;
static u8 flash_language[2];
static int flash_user_language = -1;

static void forget_game_settings(void)
{
   game_cable           = -1;
   game_alpha_sort_mode = -1;
   game_broadcast       = -1;
   game_language        = -1;
   flash_user_language  = -1;
}

void dc_apply_game_settings(void)
{
   if (game_cable >= 0)
      settings.dreamcast.cable = game_cable;
   if (game_alpha_sort_mode >= 0)
      settings.pvr.Emulation.AlphaSortMode = game_alpha_sort_mode;
   /* (what the flash says until the game is unloaded) */
   if (game_broadcast >= 0)
      settings.dreamcast.broadcast = (u32)game_broadcast;
}

static void LoadSpecialSettingsCPU(void)
{
#if FEAT_SHREC != DYNAREC_NONE
#ifdef REC_ASKS_FOR_CODE
	/* (no memory for code: a frontend without the JIT entitlement, a loader
	 * that has none for the program) */
	if (settings.dynarec.Enable && !recSh4_HaveCodeCache())
		settings.dynarec.Enable = 0;
#endif
	if(settings.dynarec.Enable)
	{
		Get_Sh4Recompiler(&sh4_cpu);
		INFO_LOG(DYNAREC, "Using Recompiler\n");
	}
	else
#endif
	{
		Get_Sh4Interpreter(&sh4_cpu);
		INFO_LOG(INTERPRETER, "Using Interpreter\n");
	}
   sh4_cpu.Reset(false);
}

static void LoadSpecialSettings(void)
{
   unsigned i;
   char prod_id[sizeof(ip_meta.product_number) + 1];
   char id[sizeof(ip_meta.product_number) + 1];
   const u32 cable_option      = settings.dreamcast.cable;
   const u32 alpha_sort_option = settings.pvr.Emulation.AlphaSortMode;
   bool region_usa, region_eu, region_japan;

   ip_meta_product_id(&ip_meta, id, prod_id);

   NOTICE_LOG(BOOT, "[LUT]: Product number: %s.\n", prod_id);
	if (ip_meta_is_wince(&ip_meta) || settings.dreamcast.ForceWinCE
			|| !strncmp("T26702N", prod_id, 7)) /* PBA Tour Bowling 2001 */
	{
		NOTICE_LOG(BOOT, "Enabling Full MMU and Extra depth scaling for Windows CE game\n");
		settings.rend.ExtraDepthScale = 0.1;
		settings.dreamcast.FullMMU = true;
	}
   for (i = 0; i < sizeof(lut_games)/sizeof(lut_games[0]); i++)
   {
      if (!strncmp(lut_games[i].product_number, prod_id, sizeof(prod_id) - 1))
      {
      	INFO_LOG(BOOT, "[LUT]: Found game in LUT database..\n");

         if (lut_games[i].alpha_sort_mode != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying alpha sort hack.\n");
            settings.pvr.Emulation.AlphaSortMode = lut_games[i].alpha_sort_mode;
         }


         if (lut_games[i].translucentPolygonDepthMask != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying translucent polygon depth mask hack.\n");
            settings.rend.TranslucentPolygonDepthMask = lut_games[i].translucentPolygonDepthMask;
         }


         if (lut_games[i].disable_div != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying Disable DIV hack.\n");
         	settings.dynarec.ForceDisableDivMatching = settings.dynarec.DisableDivMatching = lut_games[i].disable_div;
         }
         if (lut_games[i].extra_depth_scale != 1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying auto extra depth scale.\n");
         	settings.rend.ExtraDepthScale = lut_games[i].extra_depth_scale;
         }
         /* (with the RGB cable only: what VGA or TV gives such a game is its own) */
         if (lut_games[i].no_rgb_component == 1 && settings.dreamcast.cable == 2)
         {
         	NOTICE_LOG(BOOT, "Disabling RGB component output\n");
            settings.dreamcast.cable = 3;		/* TV composite */
         }

         break;
      }
   }
	region_usa = ip_meta_has_area(&ip_meta, 'U');
	region_eu = ip_meta_has_area(&ip_meta, 'E');
	region_japan = ip_meta_has_area(&ip_meta, 'J');
	if (region_usa || region_eu || region_japan)
	{
		switch (settings.dreamcast.region)
		{
		case 0: /* Japan */
			if (!region_japan)
			{
				NOTICE_LOG(BOOT, "Japan region not supported. Using %s instead\n", region_usa ? "USA" : "Europe");
				settings.dreamcast.region = region_usa ? 1 : 2;
			}
			break;
		case 1: /* USA */
			if (!region_usa)
			{
				NOTICE_LOG(BOOT, "USA region not supported. Using %s instead\n", region_eu ? "Europe" : "Japan");
				settings.dreamcast.region = region_eu ? 2 : 0;
			}
			break;
		case 2: /* Europe */
			if (!region_eu)
			{
				NOTICE_LOG(BOOT, "Europe region not supported. Using %s instead\n", region_usa ? "USA" : "Japan");
				settings.dreamcast.region = region_usa ? 1 : 0;
			}
			break;
		case 3: /* Default */
			if (region_usa)
				settings.dreamcast.region = 1;
			else if (region_eu)
				settings.dreamcast.region = 2;
			else
				settings.dreamcast.region = 0;
			break;
		}
	}
	else
		WARN_LOG(BOOT, "No region specified in IP.BIN\n");
	if (settings.dreamcast.cable <= 1 && (!ip_meta_supports_vga(&ip_meta)
			|| !strcmp(id, "T-12504N")		/* Caesar's Palace 2000 (US) */
			|| !strcmp(id, "12502D-50")))		/* Caesar's Palace 2000 (EU) */
	{
		NOTICE_LOG(BOOT, "Game doesn't support VGA. Using TV Composite instead\n");
		settings.dreamcast.cable = 3;
	}
	if (settings.dreamcast.cable == 2
			&& (!strcmp(id, "T22901N")		/* Roadsters (US) */
			|| !strcmp(id, "T28202M")		/* Shin Nihon Pro Wrestling 4: stops with RGB */
			|| !strcmp(id, "T9512N")))		/* The Grinch (US) */
	{
		NOTICE_LOG(BOOT, "Game doesn't support RGB. Using TV Composite instead\n");
		settings.dreamcast.cable = 3;
	}
	if (!strcmp(id, "T-9707N")			/* San Francisco Rush 2049 (US) */
			|| !strcmp(id, "MK-51146")		/* Sega Smash Pack - Volume 1 */
			|| !strcmp(id, "T-9702D-50")		/* Hydro Thunder (PAL) */
			|| !strcmp(id, "T41601N")		/* Elemental Gimmick Gear (US) */
			|| !strcmp(id, "T-8116N")		/* South Park Rally (US) */
			|| !strcmp(id, "T1206N"))		/* JoJo's Bizarre Adventure (US) */
		game_broadcast = 0;
	else if (!strcmp(id, "T-9709D-50")		/* San Francisco Rush 2049 (EU) */
			|| !strcmp(id, "T-8112D-50")		/* South Park Rally (EU) */
			|| !strcmp(id, "T7014D  50")		/* Super Runabout (EU) */
			|| !strcmp(id, "T10001D 50")		/* MTV Sports - Skateboarding (PAL) */
			|| !strcmp(id, "MK-5101050")		/* Snow Surfers */
			|| !strcmp(id, "12502D-50")		/* Caesar's Palace 2000 (EU) */
			|| !strcmp(id, "T46605D 80"))		/* Evil Twin - Cyprien's Chronicles */
		game_broadcast = 1;
	/* Left at Default, the standard is the region's, as a console made for
	 * it has in its flash: PAL for Europe, NTSC for the others. (The flash
	 * kept whatever the last explicit choice had written there.) */
	else if (settings.dreamcast.broadcast > 3)
		game_broadcast = settings.dreamcast.region == 2 ? 1 : 0;
	if (game_broadcast >= 0)
	{
		NOTICE_LOG(BOOT, "Forcing %s broadcasting\n", game_broadcast == 0 ? "NTSC" : "PAL");
		settings.dreamcast.broadcast = game_broadcast;
		flash_broadcast[0] = sys_nvmem_flash.data[0x1a004];
		flash_broadcast[1] = sys_nvmem_flash.data[0x1a0a4];
	}
	if (!strcmp(id, "T-8102N"))			/* TrickStyle (US) */
	{
		flash_syscfg_block syscfg;
		NOTICE_LOG(BOOT, "Forcing English language\n");
		game_language = 1;
		settings.dreamcast.language = game_language;
		flash_language[0] = sys_nvmem_flash.data[0x1a003];
		flash_language[1] = sys_nvmem_flash.data[0x1a0a3];
		if (flash_read_block(&sys_nvmem_flash, FLASH_PT_USER, FLASH_USER_SYSCFG, &syscfg))
			flash_user_language = syscfg.lang;
	}
	if (settings.dreamcast.cable != cable_option)
		game_cable = settings.dreamcast.cable;
	if (settings.pvr.Emulation.AlphaSortMode != alpha_sort_option)
		game_alpha_sort_mode = settings.pvr.Emulation.AlphaSortMode;
}

/* The games that do not start, or do not work, with one of the two BIOSes:
 * the real one when its file is there, the HLE one. The ROM is put in place
 * of the other after the reset, before anything has run. */
static void ChooseGameBios(const char *system_dir, bool hle_bios)
{
   char id[sizeof(ip_meta.product_number) + 1];
   ip_meta_product_id(&ip_meta, id, NULL);

   if (hle_bios
         && (!strcmp(id, "T7001D  50")     /* Jimmy White's 2: Cueball */
         || !strcmp(id, "T40505D 50")      /* Railroad Tycoon II (EU) */
         || !strcmp(id, "T18702M")         /* Miss Moonlight */
         || !strcmp(id, "T0019M")          /* KenJu (Atomiswave conversion) */
         || !strcmp(id, "T0020M")          /* Force Five (Atomiswave conversion) */
         || !strcmp(id, "HDR-0187")        /* Fushigi no Dungeon: Fuurai no Shiren Gaiden */
         || !strcmp(id, "T15104D 50")      /* Slave Zero (PAL) */
         || !strcmp(id, "MK-51152")        /* World Series Baseball 2K2 */
         || ip_meta_is_milcd(&ip_meta)))     /* a MIL-CD: the HLE BIOS cannot start one */
   {
      if (LoadRomFiles(system_dir))
      {
         NOTICE_LOG(BOOT, "Forcing real BIOS\n");
         settings.bios.UseReios = false;
      }
      else
      {
         /* (a file that was there and could not be read whole may have
          * been read in part over the HLE BIOS) */
         WARN_LOG(BOOT, "This game needs the real BIOS, which was not found: using reios\n");
         LoadHle(system_dir);
      }
   }
   else if (!hle_bios
         && (!strcmp(id, "T17708N")        /* Stupid Invaders (US) */
         || !strcmp(id, "T17711D")         /* Stupid Invaders (EU) */
         || !strcmp(id, "T46509M")         /* Suika (JP) */
         || !strcmp(id, "T36901M")))       /* Cool Boarders Burrrn (JP) */
   {
      NOTICE_LOG(BOOT, "Forcing HLE BIOS\n");
      LoadHle(system_dir);
      settings.bios.UseReios = true;
   }
}

static void LoadSpecialSettingsNaomi(const char *name)
{
   unsigned i;

   NOTICE_LOG(BOOT, "[LUT]: Naomi ROM name is: %s.\n", name);
   for (i = 0; i < sizeof(lut_games_naomi)/sizeof(lut_games_naomi[0]); i++)
   {
      /* (the whole name: one that is part of another game's is not that game) */
      if (!strcmp(lut_games_naomi[i].product_number, name))
      {
      	INFO_LOG(BOOT, "[LUT]: Found game in LUT database..\n");

         if (lut_games_naomi[i].alpha_sort_mode != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying alpha sort hack.\n");
            settings.pvr.Emulation.AlphaSortMode = lut_games_naomi[i].alpha_sort_mode;
         }


         if (lut_games_naomi[i].translucentPolygonDepthMask != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying translucent polygon depth mask hack.\n");
            settings.rend.TranslucentPolygonDepthMask = lut_games_naomi[i].translucentPolygonDepthMask;
         }


         if (lut_games_naomi[i].disable_div != -1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying Disable DIV hack.\n");
         	settings.dynarec.ForceDisableDivMatching = settings.dynarec.DisableDivMatching = lut_games_naomi[i].disable_div;
         }

         if (lut_games_naomi[i].jamma_setup != JVS_Default)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying alternate Jamma I/O board setup.\n");
            settings.mapping.JammaSetup = lut_games_naomi[i].jamma_setup;
         }

         if (lut_games_naomi[i].extra_depth_scale != 1)
         {
         	NOTICE_LOG(BOOT, "[Hack]: Applying auto extra depth scale.\n");
            settings.rend.ExtraDepthScale = lut_games_naomi[i].extra_depth_scale;
         }

         if (lut_games_naomi[i].game_inputs != NULL)
         {
         	NOTICE_LOG(BOOT, "Setting custom input descriptors\n");
         	naomi_game_inputs = lut_games_naomi[i].game_inputs;
         }

         break;
      }
   }
   if (!strcmp(name, "MONKEY BALL JAPAN VERSION"))	/* the map's depth */
   {
      NOTICE_LOG(BOOT, "[Hack]: Applying translucent polygon depth mask hack.\n");
      settings.rend.TranslucentPolygonDepthMask = true;
   }
}

void dc_prepare_system(void)
{
   BBSRAM_SIZE             = (32*1024);

   switch (settings.System)
   {
      case DC_PLATFORM_DREAMCAST:
         /* DC : 16 mb ram, 8 mb vram, 2 mb aram, 2 mb bios, 128k flash;
          * with Expansion RAM a NAOMI's 32 mb ram, 16 mb vram, 8 mb aram */
         FLASH_SIZE        = (128*1024);
         BIOS_SIZE         = (2*1024*1024);
         RAM_SIZE          = settings.dreamcast.ExpansionRam ? (32*1024*1024) : (16*1024*1024);
         ARAM_SIZE         = settings.dreamcast.ExpansionRam ? (8*1024*1024) : (2*1024*1024);
         VRAM_SIZE         = settings.dreamcast.ExpansionRam ? (16*1024*1024) : (8*1024*1024);
         memchip_allocate(&sys_nvmem_flash, FLASH_SIZE);
         memchip_allocate(&sys_rom, BIOS_SIZE);
         break;
      case DC_PLATFORM_DEV_UNIT:
         /* Devkit : 32 mb ram, 8? mb vram, 2? mb aram, 2? mb bios, ? flash */
         FLASH_SIZE        = (128*1024);
         BIOS_SIZE         = (2*1024*1024);
         RAM_SIZE          = (32*1024*1024);
         ARAM_SIZE         = (2*1024*1024);
         VRAM_SIZE         = (8*1024*1024);
         memchip_allocate(&sys_nvmem_flash, FLASH_SIZE);
         memchip_allocate(&sys_rom, BIOS_SIZE);
         break;
      case DC_PLATFORM_NAOMI:
         /* Naomi : 32 mb ram, 16 mb vram, 8 mb aram, 2 mb bios, ? flash */
         BIOS_SIZE         = (2*1024*1024);
         RAM_SIZE          = (32*1024*1024);
         ARAM_SIZE         = (8*1024*1024);
         VRAM_SIZE         = (16*1024*1024);
         memchip_allocate(&sys_nvmem_sram, BBSRAM_SIZE);
         memchip_allocate(&sys_rom, BIOS_SIZE);
         break;
      case DC_PLATFORM_NAOMI2:
         /* Naomi2 : 32 mb ram, 16 mb vram, 8 mb aram, 2 mb bios, ? flash */
         BIOS_SIZE         = (2*1024*1024);
         RAM_SIZE          = (32*1024*1024);
         ARAM_SIZE         = (8*1024*1024);
         VRAM_SIZE         = (16*1024*1024);
         memchip_allocate(&sys_nvmem_sram, BBSRAM_SIZE);
         memchip_allocate(&sys_rom, BIOS_SIZE);
         break;
      case DC_PLATFORM_ATOMISWAVE:
         /* Atomiswave : 16 mb ram, 8 mb vram, 8 mb aram, 128kb bios+flash, 128k BBSRAM */
         FLASH_SIZE        = 0;
         BIOS_SIZE         = (128*1024);
         RAM_SIZE          = (16*1024*1024);
         ARAM_SIZE         = (8*1024*1024);
         VRAM_SIZE         = (8*1024*1024);
         BBSRAM_SIZE       = (128*1024);
         memchip_allocate(&sys_nvmem_flash, BIOS_SIZE);
         sys_nvmem_flash.write_protect_size = BIOS_SIZE / 2;
         memchip_allocate(&sys_nvmem_sram, BBSRAM_SIZE);
         break;
   }

   RAM_MASK         = (RAM_SIZE-1);
   ARAM_MASK        = (ARAM_SIZE-1);
   VRAM_MASK        = (VRAM_SIZE-1);
}

void dc_reset(bool hard)
{
	plugins_Reset(hard);
	gdrom_hle_reset();
	mem_Reset(hard);

	sh4_cpu.Reset(hard);
}

/* Stages of dc_init() that must be undone when a later one fails. */
enum
{
   DC_INIT_SETUP,    /* exception handlers installed */
   DC_INIT_VMEM,     /* + address space reserved */
   DC_INIT_CPU,      /* + sh4, memory map, unwind table */
   DC_INIT_PLUGINS   /* + plugins, cartridge */
};

static void dc_init_unwind(int stage)
{
   switch (stage)
   {
      case DC_INIT_PLUGINS:
         naomi_cart_Close();
         plugins_Term();
         /* fall through */
      case DC_INIT_CPU:
         sh4_cpu.Term();
         mem_Term();
         /* fall through */
      case DC_INIT_VMEM:
         _vmem_release();
         /* fall through */
      case DC_INIT_SETUP:
         common_libretro_cleanup();
         break;
   }
}

int dc_init(void)
{
   char new_system_dir[1024];
   /* the HLE BIOS is the one in the ROM */
   bool hle_bios = false;

   setbuf(stdin,0);
   setbuf(stdout,0);
   setbuf(stderr,0);
   common_libretro_setup();
   BuildOpcodeTables();

   if (!_vmem_reserve())
   {
      ERROR_LOG(VMEM, "Failed to alloc mem\n");
      dc_init_unwind(DC_INIT_SETUP);
      return -1;
   }
   reios_init();

   LoadSettings();

#ifdef _WIN32
   sprintf(new_system_dir, "%s\\", game_dir_no_slash);
#else
   sprintf(new_system_dir, "%s/", game_dir_no_slash);
#endif

   if (settings.System == DC_PLATFORM_DREAMCAST)
   {
      if (settings.bios.UseReios || !LoadRomFiles(new_system_dir))
      {
         /* Booting the BIOS requires a BIOS file */
         if (boot_to_bios || !LoadHle(new_system_dir))
         {
            dc_init_unwind(DC_INIT_VMEM);
            return -3;
         }
         WARN_LOG(COMMON, "Did not load bios, using reios\n");
         hle_bios = true;
      }
   }
   else
   {
      LoadRomFiles(new_system_dir);
   }
   LoadSpecialSettingsCPU();

   sh4_cpu.Init();
   mem_Init();

#ifdef _WIN64
   setup_seh();
#endif

   if (plugins_Init())
   {
      dc_init_unwind(DC_INIT_CPU);
      return -4;
   }

   if (SYSTEM_IS_NAOMI() && !bios_loaded)
   {
      /* A NAOMI game with no BIOS to start it (a flat image is let
       * through without one): the boot ROM is reios's, which does what
       * the BIOS does to hand over to the game. */
      LoadHle(new_system_dir);
      WARN_LOG(COMMON, "No NAOMI BIOS, using reios\n");
   }

   mem_map_default();

   dc_reset(true);

   switch (settings.System)
   {
      case DC_PLATFORM_DREAMCAST:
         if (libGDR_GetDiscType() == NoDisk && (settings.reios.ElfFile[0] == 0))
         {
            /* Content loading failed so force HLE off and boot the BIOS */
            settings.bios.UseReios = false;
            if (!LoadRomFiles(new_system_dir))
            {
               dc_init_unwind(DC_INIT_PLUGINS);
               return -3;
            }
            settings.imgread.DefaultImage[0] = '\0';
         }
         reios_disk_id();
         if (libGDR_GetDiscType() != NoDisk && (settings.reios.ElfFile[0] == 0))
            ChooseGameBios(new_system_dir, hle_bios);
         LoadSpecialSettings();
         break;
      case DC_PLATFORM_ATOMISWAVE:
      case DC_PLATFORM_NAOMI:
      case DC_PLATFORM_NAOMI2:
         LoadSpecialSettingsNaomi(naomi_game_id);
         break;
   }
   FixUpFlash();

   mcfg_CreateDevices();

   return 0;
}


/*
 * Hard backstop guaranteeing dc_run() returns within a bounded emulated-cycle
 * budget so retro_run() can never be starved of control.
 *
 * Control normally returns once a frame (os_DoEvents), on whichever thread runs
 * the machine. That
 * relies on the SPG raising vblank, which needs valid video timing; before the
 * BIOS programs it, or if a title misprograms vstart, vblank may not fire and
 * dc_run() would otherwise run unbounded. This scheduler event forces a stop
 * after at most FRAME_DEADLINE_CYCLES and is re-armed at every dc_run() entry,
 * so under normal operation vblank always fires first (well inside the budget)
 * and it never triggers.
 */
#define FRAME_DEADLINE_CYCLES (SH4_MAIN_CLOCK / 20)	/* >= ~2.5 frames; catches a stalled vblank */

static int frame_deadline_schid = -1;

static int frame_deadline_sched(int tag, int c, int j)
{
	spg_frame_cut();
	dc_stop();
	return 0;	/* one-shot; re-armed by dc_run() */
}

void dc_run(void)
{
	if (frame_deadline_schid == -1)
		frame_deadline_schid = sh4_sched_register(0, &frame_deadline_sched);
	sh4_sched_request(frame_deadline_schid, FRAME_DEADLINE_CYCLES);
	/* (where it ends: hw/pvr/spg.cpp) */
	spg_frame_begin();
	maple_start_deferred();

	sh4_cpu.Run();
}

void dc_term(void)
{
	/* Remove the exception handler and dynarec unwind table before freeing the
	 * code cache and vmem they reference, so a stale handler can't fire during
	 * or after teardown. */
	common_libretro_cleanup();

	if (game_broadcast >= 0 && settings.System == DC_PLATFORM_DREAMCAST)
	{
		sys_nvmem_flash.data[0x1a004] = flash_broadcast[0];
		sys_nvmem_flash.data[0x1a0a4] = flash_broadcast[1];
	}
	if (game_language >= 0 && settings.System == DC_PLATFORM_DREAMCAST)
	{
		flash_syscfg_block syscfg;
		sys_nvmem_flash.data[0x1a003] = flash_language[0];
		sys_nvmem_flash.data[0x1a0a3] = flash_language[1];
		if (flash_user_language >= 0
				&& flash_read_block(&sys_nvmem_flash, FLASH_PT_USER, FLASH_USER_SYSCFG, &syscfg))
		{
			syscfg.lang = (u8)flash_user_language;
			flash_write_block(&sys_nvmem_flash, FLASH_PT_USER, FLASH_USER_SYSCFG, &syscfg);
		}
	}
	forget_game_settings();
	{
		char data_dir[1024];
		writable_data_path(data_dir, sizeof(data_dir), "");
		SaveRomFiles(data_dir);
	}
	sh4_cpu.Term();
	naomi_cart_Close();
	plugins_Term();
	mem_Term();
	_vmem_release();
	memchip_free(&sys_rom);
	memchip_free(&sys_nvmem_sram);
	memchip_free(&sys_nvmem_flash);
}

void dc_stop(void)
{
	sh4_cpu.Stop();
}


bool dc_is_running(void)
{
	return sh4_cpu.IsCpuRunning();
}

/* Called on the emulator thread for soft reset */
void dc_request_reset(void)
{
	retro_atomic_store_release_int(&reset_requested, 1);
	dc_stop();
}

void LoadSettings(void)
{
	settings.dynarec.Enable			= 1;
	/* what the game loaded before this one had of its own */
	forget_game_settings();
	settings.mapping.JammaSetup = JVS_Default;
	naomi_game_inputs = NULL;
	/* settings.dynarec.DisableDivMatching       = 0; */
	/* disable_nvmem can't be loaded, because nvmem init is before cfg load */
	settings.dreamcast.FullMMU		= false;
	/* settings.pvr.Emulation.AlphaSortMode= 0; */
	settings.rend.ExtraDepthScale        = 1.f;


	settings.rend.TranslucentPolygonDepthMask = false;

	settings.network.ActAsServer = false;
	strlcpy(settings.network.dns, "46.101.91.123", sizeof(settings.network.dns));		/* Dreamcast Live DNS */
	settings.network.server[0] = 0;
	settings.network.EmulateBBA = false;
}
