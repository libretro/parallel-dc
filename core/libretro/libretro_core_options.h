#ifndef LIBRETRO_CORE_OPTIONS_H__
#define LIBRETRO_CORE_OPTIONS_H__

#include <stdlib.h>
#include <string.h>

#include <libretro.h>
#include <retro_inline.h>

#ifndef HAVE_NO_LANGEXTRA
#include "libretro_core_options_intl.h"
#endif

/*
 ********************************
 * VERSION: 2.0
 ********************************
 *
 * - 2.0: Add support for core options v2 interface
 * - 1.3: Move translations to libretro_core_options_intl.h
 *        - libretro_core_options_intl.h includes BOM and utf-8
 *          fix for MSVC 2010-2013
 *        - Added HAVE_NO_LANGEXTRA flag to disable translations
 *          on platforms/compilers without BOM support
 * - 1.2: Use core options v1 interface when
 *        RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION is >= 1
 *        (previously required RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION == 1)
 * - 1.1: Support generation of core options v0 retro_core_option_value
 *        arrays containing options with a single value
 * - 1.0: First commit
*/

#ifdef __cplusplus
extern "C" {
#endif

/*
 ********************************
 * Core Option Definitions
 ********************************
*/

/* RETRO_LANGUAGE_ENGLISH */

/* Default language:
 * - All other languages must include the same keys and values
 * - Will be used as a fallback in the event that frontend language
 *   is not available
 * - Will be used as a fallback for any missing entries in
 *   frontend language definition */


struct retro_core_option_v2_category option_cats_us[] = {
   {
      "system",
      "System",
      "Configure system options."
   },
   {
      "video",
      "Video",
      "Configure visual buffers & effects and display/rendering/texture parameters."
   },
   {
      "input",
      "Input",
      "Configure controller & light gun options."
   },
   {
      "vmu",
      "VMU",
      "Configure Visual Memory Units/Systems."
   },
   {
      "hacks",
      "Emulation Hacks",
      "Configure emulation hack options."
   },
   {
      "patch_manager",
      "Patch Manager",
      "Built-in enhancement patches for the running game."
   },
   { NULL, NULL, NULL },
};

struct retro_core_option_v2_definition option_defs_us[] = {
   {
      CORE_OPTION_NAME "_system",
      "System Type",
      NULL,
      "Restart Required.",
      NULL,
      "system",
      {
         { "auto",       "Auto" },
         { "dreamcast",  "Dreamcast" },
         { "naomi",      "NAOMI" },
         { "atomiswave", "Atomiswave" },
         { NULL, NULL },
      },
      "auto",
   },
   {
      CORE_OPTION_NAME "_region",
      "Region",
      NULL,
      "System region.",
      NULL,
      "system",
      {
         { "Default", NULL },
         { "Japan",   NULL },
         { "USA",     NULL },
         { "Europe",  NULL },
         { NULL, NULL },
      },
      "Default",
   },
   {
      CORE_OPTION_NAME "_language",
      "Language",
      NULL,
      "System language.",
      NULL,
      "system",
      {
         { "Default",  NULL },
         { "Japanese", NULL },
         { "English",  NULL },
         { "German",   NULL },
         { "French",   NULL },
         { "Spanish",  NULL },
         { "Italian",  NULL },
         { NULL, NULL },
      },
      "Default",
   },
   {
      CORE_OPTION_NAME "_use_real_bios",
      "Use Real BIOS",
      NULL,
      "Boot with the BIOS from the system directory (dc or naomi.zip/naomi2.zip). Otherwise the less compatible built-in HLE BIOS is used. 'Boot to BIOS' and Atomiswave need the real BIOS. Restart required.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL},
      },
      "enabled",
   },
   {
      CORE_OPTION_NAME "_boot_to_bios",
      "Boot to BIOS",
      NULL,
      "Boot directly into the Dreamcast BIOS menu. Restart Required.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
#if !defined(TARGET_NO_THREADS)
   {
      CORE_OPTION_NAME "_threaded_rendering",
      "Threaded Rendering",
      NULL,
      "Runs the GPU and CPU on different threads. Highly recommended.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled",
   },
#endif
#ifdef ENABLE_MODEM
   {
      CORE_OPTION_NAME "_network_device",
      "Expansion Port Device",
      NULL,
      "The device in the Dreamcast's expansion port, for online games: the modem it came with, the Broadband Adapter (Ethernet), or none. Restart required.",
      NULL,
      "system",
      {
         { "none",  "disabled" },
         { "modem", "Modem" },
         { "bba",   "Broadband Adapter" },
         { NULL, NULL },
      },
      "none",
   },
   {
      CORE_OPTION_NAME "_dcnet",
      "Use DCNet",
      NULL,
      "Go online through the DCNet relay (dcnet.flyca.st) instead of the built-in network stack. Taken at the next connection.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
#endif
   {
      CORE_OPTION_NAME "_force_wince",
      "Force Windows CE Mode",
      NULL,
      "Enable full MMU (Memory Management Unit) emulation and other settings for Windows CE games.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_allow_service_buttons",
      "Allow NAOMI Service Buttons",
      NULL,
      "Enables SERVICE button for NAOMI, to enter cabinet settings.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_enable_naomi_15khz_dipswitch",
      "Enable NAOMI 15KHz DIP Switch",
      NULL,
      "This can force display in 240p, 480i or have no effect at all depending on the game.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_naomi_card_readers",
      "NAOMI Card Readers",
      NULL,
      "Connect the card reader of games that have one (Initial D, Club Kart, Derby Owners Club, Mushiking, Virtua Fighter 4). L inserts a card. Takes effect on the next start or hard reset.",
      NULL,
      "system",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_widescreen_hack",
      "Widescreen Hack",
      NULL,
      "Force 16:9 when the game does not support widescreen.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_widescreen_cheats",
      "Widescreen Cheats",
      NULL,
      "Activates cheats that allow certain games to display in widescreen format.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_gdrom_fast_loading",
      "GD-ROM Fast Loading",
      NULL,
      "Speeds up GD-ROM loading. Can cause compatibility issues.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
#ifdef LOW_END
      "enabled",
#else
      "disabled",
#endif
   },
   {
      CORE_OPTION_NAME "_div_matching",
      "DIV Matching",
      NULL,
      "Optimize integer division.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "auto",     "Auto" },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_hle_emulation",
      "HLE Emulation",
      NULL,
      "Run recognised Katana SDK routines as native code instead of emulated SH4 code. Same results, less host time.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_precompile_fpcb",
      "Reduce Recompiler Stalls (High Memory)",
      NULL,
      "Allocate the recompiler's block table up front to reduce stalls when new code is first reached. Uses up to 64 MB (128 MB with expanded RAM).",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_sh4_timing",
      "SH4 Timing",
      NULL,
      "'Legacy' is this core's old cycle estimate. 'Accurate' counts cycles as the SH4 issues them (as upstream Flycast); try it if a game's speed is off. NAOMI 2 always uses 'Accurate'. Restart required.",
      NULL,
      "hacks",
      {
         { "legacy",   "Legacy" },
         { "accurate", "Accurate" },
         { NULL, NULL },
      },
      "legacy",
   },
#ifdef FEAT_AREC_SELECTABLE
   {
      CORE_OPTION_NAME "_arm7_recompiler",
      "Sound CPU Recompiler",
      NULL,
      "Run the sound chip's ARM7 processor through the recompiler. Disable to run it through the slower interpreter instead, to find out whether a sound problem comes from the recompiler. Takes effect at once.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled",
   },
#endif
   {
      CORE_OPTION_NAME "_custom_textures",
      "Load Custom Textures",
      NULL,
      "Use custom textures if available.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_dump_textures",
      "Dump Textures",
      NULL,
      "Save textures for customization.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_texture_debug",
      "Texture Debug Log (Vulkan)",
      NULL,
      "Every 10 seconds, logs each texture of the last frame with checksums of what was uploaded and read back. Slow; for debugging only.",
      NULL,
      "hacks",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_internal_resolution",
      "Internal Resolution",
      NULL,
      "Modify rendering resolution: a multiple of the console's 640x480.",
      NULL,
      "video",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "4x", NULL },
         { "8x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_ssaa",
      "SSAA",
      NULL,
      "Supersample each pixel of the Internal Resolution with 2, 4 or 8 samples. Sprites and HUD are unchanged. Vulkan, Direct3D 12 and Metal only.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "2x", NULL },
         { "4x", NULL },
         { "8x", NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_cable_type",
      "Cable Type",
      NULL,
      "'TV (Composite)' is the most widely supported signal type.",
      NULL,
      "video",
      {
         { "TV (RGB)",       NULL },
         { "TV (Composite)", NULL },
         { "VGA (RGB)",      NULL },
         { NULL, NULL },
      },
#ifdef LOW_END
      "VGA (RGB)",
#else
      "TV (Composite)",
#endif
   },
   {
      CORE_OPTION_NAME "_broadcast",
      "Broadcast Standard",
      NULL,
      "Force video standard. 'Default' is the region's: PAL for Europe, NTSC for the others.",
      NULL,
      "video",
      {
         { "Default", NULL },
         { "NTSC",    NULL },
         { "PAL",     "PAL (World)" },
         { "PAL_M",   "PAL-M (Brazil)" },
         { "PAL_N",   "PAL-N (Argentina, Paraguay, Uruguay)" },
         { NULL, NULL },
      },
      "Default",
   },
   {
      CORE_OPTION_NAME "_screen_rotation",
      "Screen Orientation",
      NULL,
      "Force screen rotation. Vertical disables widescreen mode. Restart required.",
      NULL,
      "video",
      {
         { "horizontal", "Horizontal" },
         { "vertical",   "Vertical" },
         { NULL, NULL },
      },
      "horizontal",
   },
   {
      CORE_OPTION_NAME "_alpha_sorting",
      "Alpha Sorting",
      NULL,
      "Order-independent transparency (OIT) emulation mode.",
      NULL,
      "video",
      {
         { "per-strip (fast, least accurate)", "Per-Strip (Fast)" },
         { "per-triangle (normal)",            "Per-Triangle (Normal)" },
#if defined(HAVE_GL4) || defined(HAVE_VULKAN)
         { "per-pixel (accurate)",             "Per-Pixel (Accurate)" },
#endif
         { NULL, NULL },
      },
#if defined(LOW_END)
      "per-strip (fast, least accurate)",
#else
      "per-triangle (normal)",
#endif
   },
   {
      CORE_OPTION_NAME "_anisotropic_filtering",
      "Anisotropic Filtering",
      NULL,
      "Enhance the quality of textures on surfaces that are at oblique viewing angles with respect to the camera.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "2",  NULL },
         { "4",  NULL },
         { "8",  NULL },
         { "16",  NULL },
         { NULL, NULL },
      },
      "4",
   },
   {
      CORE_OPTION_NAME "_force_texture_lod0",
      "Force Texture LOD0",
      NULL,
      "Disable this for traditional hardware mipmapping. Enabling this will bypass mipmapping and always use texture LOD0 instead. The result is better image quality.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_gpu_texture_decode",
      "GPU Texture Decoding",
      NULL,
      "Convert textures from Dreamcast formats on the GPU instead of the CPU, with identical results. Vulkan, Direct3D 11/12, Metal, OpenGL 3+, and Direct3D 9 when chosen. Upscaled or dumped textures use the CPU.",
      NULL,
      "video",
      {
         { "enabled",  NULL },
         { "enabled_d3d9", "Enabled, Direct3D 9 too" },
         { "disabled", NULL },
         { NULL, NULL },
      },
      "enabled",
   },
#if defined(HAVE_VULKAN) || defined(HAVE_GL4) || defined(HAVE_D3D12) || defined(HAVE_METAL)
   {
      CORE_OPTION_NAME "_rendering_method",
      "Rendering Method",
      NULL,
      "'Rasterizer' uses the GPU's rasterizer. 'Compute' draws tile by tile with compute shaders like the Dreamcast, with exact per-pixel sorting. Vulkan and Direct3D 12 only; experimental.",
      NULL,
      "video",
      {
         { "rasterizer", "Rasterizer" },
         { "compute", "Compute" },
         { NULL, NULL },
      },
      "rasterizer",
   },
   {
      CORE_OPTION_NAME "_ta_processing",
      "TA Processing",
      NULL,
      "Where the game's tile accelerator lists are turned into vertices. 'GPU' uses compute shaders. Vulkan, Direct3D 12, Metal (not with per-pixel sorting), OpenGL 4.3+ with buffer storage, and Direct3D 11 on NVIDIA only.",
      NULL,
      "video",
      {
         { "cpu", "CPU" },
         { "gpu", "GPU" },
         { NULL, NULL },
      },
      "cpu",
   },
   {
      CORE_OPTION_NAME "_color_format",
      "Color Format",
      NULL,
      "Output color depth. 30-bit is HDR10 (PQ Rec.2020), 64-bit is scRGB; both fall back to 24-bit without HDR support. Vulkan, Direct3D 11, Direct3D 12 and Metal only. Restart required.",
      NULL,
      "video",
      {
         { "24bit",       "24-bit (Standard)" },
         { "30bit_hdr",   "30-bit Color (HDR)" },
         { "64bit_scrgb", "64-bit Color (HDR, scRGB)" },
         { NULL, NULL },
      },
      "24bit"
   },
   {
      CORE_OPTION_NAME "_hdr_display_transform",
      "Display Transform (Tone Curve)",
      NULL,
      "Tone curve that maps the picture onto the HDR display. 'Reinhard' keeps the picture exact up to paper white. The others reshape the whole range. HDR color formats only.",
      NULL,
      "video",
      {
         { "reinhard",  "Reinhard (Soft Knee)" },
         { "knee_exp",  "Exponential Knee" },
         { "rplain",    "Reinhard (Plain)" },
         { "rext",      "Reinhard (Extended, White 4)" },
         { "jodie",     "Reinhard-Jodie (Hue-Preserving)" },
         { "devlin",    "Reinhard-Devlin (Classic)" },
         { "aces",      "ACES (Narkowicz)" },
         { "acesfit",   "ACES Fitted (Hill)" },
         { "aces2",     "ACES 2.0 Tone Scale" },
         { "aces2full", "ACES 2.0 (Full Output Transform)" },
         { "hejl",      "Hejl (Filmic)" },
         { "filmicalu", "Filmic ALU (Hejl 2015)" },
         { "filmiclog", "Filmic (Sobotka)" },
         { "hable",     "Hable (Uncharted 2)" },
         { "hable2017", "Hable (2017 Piecewise)" },
         { "lottes",    "Lottes (AMD)" },
         { "gt",        "GT (Uchimura)" },
         { "unreal",    "Unreal" },
         { "neutral",   "Khronos PBR Neutral" },
         { "agx",       "AgX" },
         { "drago",     "Drago (Logarithmic)" },
         { "expo",      "Exponential" },
         { "tumblin",   "Tumblin-Rushmeier (Classic)" },
         { "ward",      "Ward (Classic, Linear)" },
         { "schlick",   "Schlick (Classic)" },
         { NULL, NULL },
      },
      "reinhard"
   },
   {
      CORE_OPTION_NAME "_hdr_expansion",
      "HDR Expansion",
      NULL,
      "Lift the top of the standard-range picture into the HDR headroom. 'Hue-Preserving' keeps highlight colors; 'Inverse Tonemap' saturates them. HDR color formats only.",
      NULL,
      "video",
      {
         { "disabled", "None" },
         { "inverse",  "Inverse Tonemap (Basic Expansion)" },
         { "hue",      "Hue-Preserving Expansion" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_peak",
      "HDR Display Peak Luminance",
      NULL,
      "Peak brightness highlights are mapped to, instead of the value the frontend reports. Leave on Auto unless the reported peak is wrong. HDR color formats only.",
      NULL,
      "video",
      {
         { "auto",    "Auto (ask the frontend)" },
         { "display", "Display (the panel's reported peak)" },
         { "400",     "400 nits" },
         { "600",     "600 nits" },
         { "1000",    "1000 nits" },
         { "1500",    "1500 nits" },
         { "2000",    "2000 nits" },
         { "4000",    "4000 nits" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      CORE_OPTION_NAME "_hdr_highlight_hue",
      "Highlight Hue Preservation",
      NULL,
      "Keep the hue of saturated highlights with per-channel tone curves, instead of shifting toward the channel that clips last. HDR color formats only.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_sdr_gamma",
      "HDR Reference Display Gamma",
      NULL,
      "Gamma used to decode the picture before HDR placement. 2.4 for a TV, 2.2 for a PC monitor, sRGB to match Windows (lifts shadows). HDR color formats only.",
      NULL,
      "video",
      {
         { "2.4",  "2.4 (BT.1886)" },
         { "2.2",  "2.2" },
         { "srgb", "sRGB" },
         { NULL, NULL },
      },
      "2.4"
   },
   {
      CORE_OPTION_NAME "_hdr_aces2_surround",
      "ACES 2.0: Surround",
      NULL,
      "The viewing-environment compensation of the full ACES 2.0 transform: dim is the reference, dark suits a room with the lights off, average a bright one. Only with 'ACES 2.0 (Full Output Transform)'.",
      NULL,
      "video",
      {
         { "dark",    NULL },
         { "dim",     NULL },
         { "average", NULL },
         { NULL, NULL },
      },
      "dim"
   },
   {
      CORE_OPTION_NAME "_hdr_aces2_gamut",
      "ACES 2.0: Limiting Gamut",
      NULL,
      "Gamut the full ACES 2.0 transform compresses toward. 'Auto' uses the display's reported primaries, else P3-D65.",
      NULL,
      "video",
      {
         { "auto",    "Auto (the display's, else P3-D65)" },
         { "rec2020", "Rec.2020 (widest)" },
         { "p3",      "P3-D65 (most HDR displays)" },
         { "rec709",  "Rec.709 (SDR gamut)" },
         { NULL, NULL },
      },
      "auto"
   },
   {
      CORE_OPTION_NAME "_hdr_agx_look",
      "AgX: Look",
      NULL,
      "A grade on the AgX Display Transform's output. Punchy is the official higher-contrast, higher-saturation look (contrast 1.35, saturation 1.4). Only with AgX.",
      NULL,
      "video",
      {
         { "default", NULL },
         { "punchy",  NULL },
         { NULL, NULL },
      },
      "default"
   },
   {
      CORE_OPTION_NAME "_hdr_gt_toe",
      "GT: Toe",
      NULL,
      "Where the GT (Uchimura) curve's linear section starts; a larger value gives a longer, softer approach out of black. Only with GT.",
      NULL,
      "video",
      {
         { "0.10", "0.10 (short toe)" },
         { "0.16", NULL },
         { "0.22", "0.22 (default)" },
         { "0.30", NULL },
         { "0.40", "0.40 (long toe)" },
         { NULL, NULL },
      },
      "0.22"
   },
   {
      CORE_OPTION_NAME "_hdr_gt_linear",
      "GT: Linear Length",
      NULL,
      "How long the GT (Uchimura) curve's straight middle section runs before its shoulder begins. Only with GT.",
      NULL,
      "video",
      {
         { "0.20", "0.20 (early shoulder)" },
         { "0.30", NULL },
         { "0.40", "0.40 (default)" },
         { "0.50", NULL },
         { "0.70", "0.70 (late shoulder)" },
         { NULL, NULL },
      },
      "0.40"
   },
   {
      CORE_OPTION_NAME "_hdr_filmiclog_contrast",
      "Filmic: Contrast",
      NULL,
      "Which of Troy Sobotka's seven Filmic contrast curves 'Filmic (Sobotka)' uses, from lifted shadows to crushed ones. Only with Filmic (Sobotka).",
      NULL,
      "video",
      {
         { "verylow",  "Very Low (most shadow detail)" },
         { "low",      "Low" },
         { "medium",   "Medium" },
         { "base",     "Base (default)" },
         { "medhigh",  "Medium High" },
         { "high",     "High" },
         { "veryhigh", "Very High (most crushed)" },
         { NULL, NULL },
      },
      "base"
   },
   {
      CORE_OPTION_NAME "_hdr_filmiclog_range",
      "Filmic: Highlight Range",
      NULL,
      "How many stops above mid grey the 'Filmic (Sobotka)' log encode reaches before it saturates. Only with Filmic (Sobotka).",
      NULL,
      "video",
      {
         { "4",  "4 stops (Blender default)" },
         { "6",  "6 stops" },
         { "8",  "8 stops" },
         { "10", "10 stops" },
         { NULL, NULL },
      },
      "4"
   },
   {
      CORE_OPTION_NAME "_hdr_bloom",
      "HDR Bloom",
      NULL,
      "Glow around bright areas, added before the tone curve so it reaches into the HDR headroom. HDR color formats only.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "standard", "Standard" },
         { "intense",  "Intense" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_bloom_select",
      "HDR Bloom: Selection",
      NULL,
      "What counts as a highlight for HDR Bloom. 'Classic' uses a fixed threshold; 'Curve Knee' uses where the tone curve starts compressing.",
      NULL,
      "video",
      {
         { "classic", "Classic" },
         { "knee",    "Curve Knee" },
         { NULL, NULL },
      },
      "classic"
   },
   {
      CORE_OPTION_NAME "_hdr_bloom_range",
      "HDR Bloom: Range",
      NULL,
      "How bright the bloom extraction may get. 'Standard' caps it; 'Wide' and 'Widest' let brighter sources bloom brighter.",
      NULL,
      "video",
      {
         { "standard", "Standard (clamped)" },
         { "wide",     "Wide (4x)" },
         { "widest",   "Widest (16x)" },
         { NULL, NULL },
      },
      "standard"
   },
   {
      CORE_OPTION_NAME "_hdr_bloom_convolution",
      "HDR Bloom: Convolution",
      NULL,
      "Use a wider, smoother six-level blur for HDR Bloom. Same total glow, spread further. Needs HDR Bloom.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_halation",
      "HDR Halation",
      NULL,
      "Tint the bloom red-orange around bright areas, like film. Needs HDR Bloom.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "strong",   "Strong" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_chromatic",
      "HDR Chromatic Aberration",
      NULL,
      "Split red and blue slightly toward the frame's edges, like a lens. HDR color formats only.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "subtle",   "Subtle" },
         { "strong",   "Strong" },
         { "heavy",    "Heavy" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_hdr_post_compact",
      "HDR Post: Compact Intermediates",
      NULL,
      "Store HDR post effect images as 32-bit packed floats instead of 64-bit, halving their memory traffic. Helps integrated and mobile GPUs; tiny precision loss.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled"
   },
#endif
   {
      CORE_OPTION_NAME "_pvr2_scaler",
      "PowerVR2 Scaler, Flicker Filter and Dither",
      NULL,
      "Apply the PowerVR2's flicker filter, 16-bit dithering and horizontal scaling as the game requests. Not on OpenGL ES, OpenGL 3 or Direct3D 9.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
#ifdef HAVE_TEXUPSCALE
   {
      CORE_OPTION_NAME "_texupscale",
      "Texture Upscaling (xBRZ)",
      NULL,
      "Enhance hand-drawn 2D pixel art graphics. Should only be used with 2D pixelated games.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "2x",  NULL },
         { "4x",  NULL },
         { "6x",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_texupscale_max_filtered_texture_size",
      "Texture Upscaling Max. Filtered Size",
      NULL,
      "Texture filtering not applied to textures bigger than this size.",
      NULL,
      "video",
      {
         { "256",  NULL },
         { "512",  NULL },
         { "1024", NULL },
         { NULL, NULL },
      },
      "256",
   },
#endif
   {
      CORE_OPTION_NAME "_render_to_texture_upscaling",
      "Render To Texture Upscaling",
      NULL,
      "Upscale GPU to VRAM rendered textures.",
      NULL,
      "video",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "3x", NULL },
         { "4x", NULL },
         { "8x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_ta_header_check",
      "TA Header Pass Check (Debug)",
      NULL,
      "For development: puts every frame through the header pass of GPU-side TA processing as well as the usual parse, logs any difference between the two and the time each takes. Slower when on.",
      NULL,
      "video",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_frame_skipping",
      "Frame Skipping",
      NULL,
      "Sets the number of frames to skip between each displayed frame.",
      NULL,
      "video",
      {
         { "disabled",  NULL },
         { "1",         NULL },
         { "2",         NULL },
         { "3",         NULL },
         { "4",         NULL },
         { "5",         NULL },
         { "6",         NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_analog_stick_deadzone",
      "Analog Stick Deadzone",
      NULL,
      "How far the analog stick must be pushed for the input to register.",
      NULL,
      "input",
      {
         { "0%",  NULL },
         { "5%",  NULL },
         { "10%", NULL },
         { "15%", NULL },
         { "20%", NULL },
         { "25%", NULL },
         { "30%", NULL },
         { NULL, NULL },
      },
      "15%",
   },
   {
      CORE_OPTION_NAME "_trigger_deadzone",
      "Trigger Deadzone",
      NULL,
      "How far the triggers must be pushed for the input to register.",
      NULL,
      "input",
      {
         { "0%",  NULL },
         { "5%",  NULL },
         { "10%", NULL },
         { "15%", NULL },
         { "20%", NULL },
         { "25%", NULL },
         { "30%", NULL },
         { NULL, NULL },
      },
      "0%",
   },
   {
      CORE_OPTION_NAME "_digital_triggers",
      "Digital Triggers",
      NULL,
      "Treat triggers as buttons.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_enable_purupuru",
      "Purupuru Pack/Vibration Pack",
      NULL,
      "Enable controller force feedback.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "enabled",
   },
   {
      CORE_OPTION_NAME "_naomi_wheel_ffb",
      "NAOMI Wheel Force Feedback",
      NULL,
      "Rumble the first controller with the steering wheel's force feedback: Initial D, Club Kart, The King of Route 66, F355 Challenge, Tokyo Bus Guide, 18 Wheeler.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_show_lightgun_settings",
      "Show Light Gun Settings",
      NULL,
      "Enable configuration of light gun crosshair display options. NOTE: Quick Menu must be toggled for this setting to take effect.",
      NULL,
      "input",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_lightgun1_crosshair",
      "Gun Crosshair 1 Display",
      NULL,
      "Draw light gun crosshair for port 1.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "White",    NULL },
         { "Red",      NULL },
         { "Green",    NULL },
         { "Blue",     NULL },
         { NULL,       NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_lightgun2_crosshair",
      "Gun Crosshair 2 Display",
      NULL,
      "Draw light gun crosshair for port 2.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "White",    NULL },
         { "Red",      NULL },
         { "Green",    NULL },
         { "Blue",     NULL },
         { NULL,       NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_lightgun3_crosshair",
      "Gun Crosshair 3 Display",
      NULL,
      "Draw light gun crosshair for port 3.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "White",    NULL },
         { "Red",      NULL },
         { "Green",    NULL },
         { "Blue",     NULL },
         { NULL,       NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_lightgun4_crosshair",
      "Gun Crosshair 4 Display",
      NULL,
      "Draw lightgun crosshair for port 4.",
      NULL,
      "input",
      {
         { "disabled", NULL },
         { "White",    NULL },
         { "Red",      NULL },
         { "Green",    NULL },
         { "Blue",     NULL },
         { NULL,       NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_per_content_vmus",
      "Per-Game VMUs",
      NULL,
      "'VMU A1' gives each game its own A1 VMU file; 'All VMUs' gives each game all four. Disabled shares four VMUs between all games.",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "VMU A1",   NULL },
         { "All VMUs", NULL },
         { NULL, NULL},
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_vmu_sound",
      "VMU Sounds",
      NULL,
      "Play the beeps games make on the Visual Memory Units.",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_show_vmu_screen_settings",
      "Show VMU Display Settings",
      NULL,
      "Enable configuration of emulated VMU LCD screen visibility, size, position and color. NOTE: Quick Menu must be toggled for this setting to take effect.",
      NULL,
      "vmu",
      {
         { "enabled",  NULL },
         { "disabled", NULL },
         { NULL, NULL},
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_vmu1_screen_display",
      "VMU Screen 1 Display",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_vmu1_screen_position",
      "VMU Screen 1 Position",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "Upper Left",  NULL },
         { "Upper Right", NULL },
         { "Lower Left",  NULL },
         { "Lower Right", NULL },
         { NULL, NULL },
      },
      "Upper Left",
   },
   {
      CORE_OPTION_NAME "_vmu1_screen_size_mult",
      "VMU Screen 1 Size",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "3x", NULL },
         { "4x", NULL },
         { "5x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_vmu1_pixel_on_color",
      "VMU Screen 1 Pixel On Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_ON 00",  "Default ON" },
         { "DEFAULT_OFF 01", "Default OFF" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_ON 00",
   },
   {
      CORE_OPTION_NAME "_vmu1_pixel_off_color",
      "VMU Screen 1 Pixel Off Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_OFF 01", "Default OFF" },
         { "DEFAULT_ON 00",  "Default ON" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_OFF 01",
   },
   {
      CORE_OPTION_NAME "_vmu1_screen_opacity",
      "VMU Screen 1 Opacity",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "10%",  NULL },
         { "20%",  NULL },
         { "30%",  NULL },
         { "40%",  NULL },
         { "50%",  NULL },
         { "60%",  NULL },
         { "70%",  NULL },
         { "80%",  NULL },
         { "90%",  NULL },
         { "100%", NULL },
         { NULL,   NULL },
      },
      "100%",
   },
   {
      CORE_OPTION_NAME "_vmu2_screen_display",
      "VMU Screen 2 Display",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_vmu2_screen_position",
      "VMU Screen 2 Position",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "Upper Left",  NULL },
         { "Upper Right", NULL },
         { "Lower Left",  NULL },
         { "Lower Right", NULL },
         { NULL, NULL },
      },
      "Upper Left",
   },
   {
      CORE_OPTION_NAME "_vmu2_screen_size_mult",
      "VMU Screen 2 Size",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "3x", NULL },
         { "4x", NULL },
         { "5x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_vmu2_pixel_on_color",
      "VMU Screen 2 Pixel On Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_ON 00",  "Default ON" },
         { "DEFAULT_OFF 01", "Default OFF" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_ON 00",
   },
   {
      CORE_OPTION_NAME "_vmu2_pixel_off_color",
      "VMU Screen 2 Pixel Off Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_OFF 01", "Default OFF" },
         { "DEFAULT_ON 00",  "Default ON" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_OFF 01",
   },
   {
      CORE_OPTION_NAME "_vmu2_screen_opacity",
      "VMU Screen 2 Opacity",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "10%",  NULL },
         { "20%",  NULL },
         { "30%",  NULL },
         { "40%",  NULL },
         { "50%",  NULL },
         { "60%",  NULL },
         { "70%",  NULL },
         { "80%",  NULL },
         { "90%",  NULL },
         { "100%", NULL },
         { NULL,   NULL },
      },
      "100%",
   },
   {
      CORE_OPTION_NAME "_vmu3_screen_display",
      "VMU Screen 3 Display",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_vmu3_screen_position",
      "VMU Screen 3 Position",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "Upper Left",  NULL },
         { "Upper Right", NULL },
         { "Lower Left",  NULL },
         { "Lower Right", NULL },
         { NULL, NULL },
      },
      "Upper Left",
   },
   {
      CORE_OPTION_NAME "_vmu3_screen_size_mult",
      "VMU Screen 3 Size",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "3x", NULL },
         { "4x", NULL },
         { "5x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_vmu3_pixel_on_color",
      "VMU Screen 3 Pixel On Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_ON 00",  "Default ON" },
         { "DEFAULT_OFF 01", "Default OFF" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_ON 00",
   },
   {
      CORE_OPTION_NAME "_vmu3_pixel_off_color",
      "VMU Screen 3 Pixel Off Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_OFF 01", "Default OFF" },
         { "DEFAULT_ON 00",  "Default ON" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_OFF 01",
   },
   {
      CORE_OPTION_NAME "_vmu3_screen_opacity",
      "VMU Screen 3 Opacity",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "10%",  NULL },
         { "20%",  NULL },
         { "30%",  NULL },
         { "40%",  NULL },
         { "50%",  NULL },
         { "60%",  NULL },
         { "70%",  NULL },
         { "80%",  NULL },
         { "90%",  NULL },
         { "100%", NULL },
         { NULL,   NULL },
      },
      "100%",
   },
   {
      CORE_OPTION_NAME "_vmu4_screen_display",
      "VMU Screen 4 Display",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "disabled", NULL },
         { "enabled",  NULL },
         { NULL, NULL },
      },
      "disabled",
   },
   {
      CORE_OPTION_NAME "_vmu4_screen_position",
      "VMU Screen 4 Position",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "Upper Left",  NULL },
         { "Upper Right", NULL },
         { "Lower Left",  NULL },
         { "Lower Right", NULL },
         { NULL, NULL },
      },
      "Upper Left",
   },
   {
      CORE_OPTION_NAME "_vmu4_screen_size_mult",
      "VMU Screen 4 Size",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "1x", NULL },
         { "2x", NULL },
         { "3x", NULL },
         { "4x", NULL },
         { "5x", NULL },
         { NULL, NULL },
      },
      "1x",
   },
   {
      CORE_OPTION_NAME "_vmu4_pixel_on_color",
      "VMU Screen 4 Pixel On Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_ON 00",  "Default ON" },
         { "DEFAULT_OFF 01", "Default OFF" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_ON 00",
   },
   {
      CORE_OPTION_NAME "_vmu4_pixel_off_color",
      "VMU Screen 4 Pixel Off Color",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "DEFAULT_OFF 01", "Default OFF" },
         { "DEFAULT_ON 00",  "Default ON" },
         { "BLACK 02",          "Black" },
         { "BLUE 03",           "Blue" },
         { "LIGHT_BLUE 04",     "Light Blue" },
         { "GREEN 05",          "Green" },
         { "CYAN 06",           "Cyan" },
         { "CYAN_BLUE 07",      "Cyan Blue" },
         { "LIGHT_GREEN 08",    "Light Green" },
         { "CYAN_GREEN 09",     "Cyan Green" },
         { "LIGHT_CYAN 10",     "Light Cyan" },
         { "RED 11",            "Red" },
         { "PURPLE 12",         "Purple" },
         { "LIGHT_PURPLE 13",   "Light Purple" },
         { "YELLOW 14",         "Yellow" },
         { "GRAY 15",           "Gray" },
         { "LIGHT_PURPLE_2 16", "Light Purple (2)" },
         { "LIGHT_GREEN_2 17",  "Light Green (2)" },
         { "LIGHT_GREEN_3 18",  "Light Green (3)" },
         { "LIGHT_CYAN_2 19",   "Light Cyan (2)" },
         { "LIGHT_RED_2 20",    "Light Red (2)" },
         { "MAGENTA 21",        "Magenta" },
         { "LIGHT_PURPLE_3 22",   "Light Purple (3)" },
         { "LIGHT_ORANGE 23",   "Light Orange" },
         { "ORANGE 24",         "Orange" },
         { "LIGHT_PURPLE_4 25", "Light Purple (4)" },
         { "LIGHT_YELLOW 26",   "Light Yellow" },
         { "LIGHT_YELLOW_2 27", "Light Yellow (2)" },
         { "WHITE 28",          "White" },
         { NULL, NULL },
      },
      "DEFAULT_OFF 01",
   },
   {
      CORE_OPTION_NAME "_vmu4_screen_opacity",
      "VMU Screen 4 Opacity",
      NULL,
      "",
      NULL,
      "vmu",
      {
         { "10%",  NULL },
         { "20%",  NULL },
         { "30%",  NULL },
         { "40%",  NULL },
         { "50%",  NULL },
         { "60%",  NULL },
         { "70%",  NULL },
         { "80%",  NULL },
         { "90%",  NULL },
         { "100%", NULL },
         { NULL,   NULL },
      },
      "100%",
   },
   {
      CORE_OPTION_NAME "_patch_jgr_fps_unlock",
      "Patch Manager > Jet Grind Radio - FPS Unlock",
      "FPS Unlock",
      "Draw at 60, 90 or 120 fps by blending between the game's 30 Hz logic steps. Gameplay is unchanged. Includes Code Optimizations. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "60", "60fps" },
         { "90", "90fps" },
         { "120", "120fps" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_jgr_code_opt",
      "Patch Manager > Jet Grind Radio - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's display waits instead of spinning, and run its hot drawing routines as native code. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_jgr_gfx",
      "Patch Manager > Jet Grind Radio - Graphics Enhancements",
      "Graphics Enhancements",
      "Draw the city twice as far and/or always use detailed models, removing LOD pop-in. Gameplay is unchanged. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "2x", "2x draw distance" },
         { "2x_nolod", "2x draw distance + no LOD pop-in" },
         { "nolod", "no LOD pop-in" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_jgr_widescreen",
      "Patch Manager > Jet Grind Radio - Widescreen",
      "Widescreen",
      "Draw the 3D view at the chosen aspect ratio, with the HUD kept 4:3 in the middle. Gameplay is unchanged. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "16:9", NULL },
         { "21:9", NULL },
         { "32:9", NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_jgr_xram",
      "Patch Manager > Jet Grind Radio - Expansion RAM Enhancements",
      "Expansion RAM Enhancements",
      "NAOMI 1 memory (32/16/8 MB) and graphics chip: a 4x polygon buffer, far city textures kept, disc files and music cached (fewer disc reads). States saved with it on need it on. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_jgr_fast_io",
      "Patch Manager > Jet Grind Radio - Fast I/O Enhancements",
      "Fast I/O Enhancements",
      "Finish the game's disc loads at once instead of at the drive's speed. Same data. States and netplay need the same setting. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_sc_fps_unlock",
      "Patch Manager > Soulcalibur - FPS Unlock",
      "FPS Unlock",
      "Draw at 90 or 120 fps by blending between the game's 60 Hz steps; '60' is an exact 60 Hz. Gameplay and timing are unchanged. Includes Code Optimizations. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "60", "60fps" },
         { "90", "90fps" },
         { "120", "120fps" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_sc_code_opt",
      "Patch Manager > Soulcalibur - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's waits instead of spinning, and run its data decoder and geometry routines as native code. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_sc_widescreen",
      "Patch Manager > Soulcalibur - Widescreen",
      "Widescreen",
      "Draw the 3D view at the chosen aspect ratio, with the HUD and menus kept 4:3. Gameplay is unchanged. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "16:9", NULL },
         { "21:9", NULL },
         { "32:9", NULL },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_sc_fast_io",
      "Patch Manager > Soulcalibur - Fast I/O Enhancements",
      "Fast I/O Enhancements",
      "Finish the game's disc loads at once instead of at the drive's speed. Same data. States and netplay need the same setting. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_ika_fps_unlock",
      "Patch Manager > Ikaruga - FPS Unlock",
      "FPS Unlock",
      "Draw at 90 or 120 fps by blending between the game's 60 Hz steps; '60' is an exact 60 Hz. Gameplay and replays are unchanged. Includes Code Optimizations. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "60", "60fps" },
         { "90", "90fps" },
         { "120", "120fps" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_ika_code_opt",
      "Patch Manager > Ikaruga - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's vertical blank wait instead of spinning, and run its hot drawing routines as native code. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_ika_fast_io",
      "Patch Manager > Ikaruga - Fast I/O Enhancements",
      "Fast I/O Enhancements",
      "Finish the game's disc loads at once instead of at the drive's speed. Same data. States and netplay need the same setting. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_ct_code_opt",
      "Patch Manager > Crazy Taxi - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's display waits instead of spinning, and run its hot drawing routine as native code. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_ct_fast_io",
      "Patch Manager > Crazy Taxi - Fast I/O Enhancements",
      "Fast I/O Enhancements",
      "Finish the game's disc loads at once instead of at the drive's speed. Same data. States and netplay need the same setting. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   {
      CORE_OPTION_NAME "_patch_chu_code_opt",
      "Patch Manager > ChuChu Rocket! - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's display waits instead of spinning, and run its hot drawing routines as native code. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_doa2_code_opt",
      "Patch Manager > Dead or Alive 2 - Code Optimizations",
      "Code Optimizations",
      "Halt the SH4 in the game's display waits instead of spinning. Same results, less host time. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", NULL },
         { "enabled", NULL },
         { NULL, NULL },
      },
      "enabled"
   },
   {
      CORE_OPTION_NAME "_patch_doa2_fast_io",
      "Patch Manager > Dead or Alive 2 - Fast I/O Enhancements",
      "Fast I/O Enhancements",
      "Finish the game's disc loads at once instead of at the drive's speed. Same data. States and netplay need the same setting. Restart required.",
      NULL,
      "patch_manager",
      {
         { "disabled", "OFF" },
         { "enabled", "ON" },
         { NULL, NULL },
      },
      "disabled"
   },
   { NULL, NULL, NULL, NULL, NULL, NULL, {{0}}, NULL },
};

struct retro_core_options_v2 options_us = {
   option_cats_us,
   option_defs_us
};

/*
 ********************************
 * Language Mapping
 ********************************
*/

#ifndef HAVE_NO_LANGEXTRA
struct retro_core_options_v2 *options_intl[RETRO_LANGUAGE_LAST] = {
   &options_us, /* RETRO_LANGUAGE_ENGLISH */
   &options_ja,      /* RETRO_LANGUAGE_JAPANESE */
   &options_fr,      /* RETRO_LANGUAGE_FRENCH */
   &options_es,      /* RETRO_LANGUAGE_SPANISH */
   &options_de,      /* RETRO_LANGUAGE_GERMAN */
   &options_it,      /* RETRO_LANGUAGE_ITALIAN */
   &options_nl,      /* RETRO_LANGUAGE_DUTCH */
   &options_pt_br,   /* RETRO_LANGUAGE_PORTUGUESE_BRAZIL */
   &options_pt_pt,   /* RETRO_LANGUAGE_PORTUGUESE_PORTUGAL */
   &options_ru,      /* RETRO_LANGUAGE_RUSSIAN */
   &options_ko,      /* RETRO_LANGUAGE_KOREAN */
   &options_cht,     /* RETRO_LANGUAGE_CHINESE_TRADITIONAL */
   &options_chs,     /* RETRO_LANGUAGE_CHINESE_SIMPLIFIED */
   &options_eo,      /* RETRO_LANGUAGE_ESPERANTO */
   &options_pl,      /* RETRO_LANGUAGE_POLISH */
   &options_vn,      /* RETRO_LANGUAGE_VIETNAMESE */
   &options_ar,      /* RETRO_LANGUAGE_ARABIC */
   &options_el,      /* RETRO_LANGUAGE_GREEK */
   &options_tr,      /* RETRO_LANGUAGE_TURKISH */
   &options_sv,      /* RETRO_LANGUAGE_SLOVAK */
   &options_fa,      /* RETRO_LANGUAGE_PERSIAN */
   &options_he,      /* RETRO_LANGUAGE_HEBREW */
   &options_ast,     /* RETRO_LANGUAGE_ASTURIAN */
   &options_fi,      /* RETRO_LANGUAGE_FINNISH */
};
#endif

/*
 ********************************
 * Functions
 ********************************
*/

/* Handles configuration/setting of core options.
 * Should be called as early as possible - ideally inside
 * retro_set_environment(), and no later than retro_load_game()
 * > We place the function body in the header to avoid the
 *   necessity of adding more .c files (i.e. want this to
 *   be as painless as possible for core devs)
 */

static INLINE void libretro_set_core_options(retro_environment_t environ_cb,
      bool *categories_supported)
{
   unsigned version  = 0;
#ifndef HAVE_NO_LANGEXTRA
   unsigned language = 0;
#endif
   /* The definitions options_us has, which are not always the table of
    * that name: libretro.cpp puts an option of its own making among them
    * for a merged romset (merged_set_option()). */
   struct retro_core_option_v2_definition *option_defs_us = options_us.definitions;

   if (!environ_cb || !categories_supported)
      return;

   *categories_supported = false;

   if (!environ_cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version))
      version = 0;

   if (version >= 2)
   {
#ifndef HAVE_NO_LANGEXTRA
      struct retro_core_options_v2_intl core_options_intl;

      core_options_intl.us    = &options_us;
      core_options_intl.local = NULL;

      if (environ_cb(RETRO_ENVIRONMENT_GET_LANGUAGE, &language) &&
          (language < RETRO_LANGUAGE_LAST) && (language != RETRO_LANGUAGE_ENGLISH))
         core_options_intl.local = options_intl[language];

      *categories_supported = environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL,
            &core_options_intl);
#else
      *categories_supported = environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,
            &options_us);
#endif
   }
   else
   {
      size_t i, j;
      size_t option_index              = 0;
      size_t num_options               = 0;
      struct retro_core_option_definition
            *option_v1_defs_us         = NULL;
#ifndef HAVE_NO_LANGEXTRA
      size_t num_options_intl          = 0;
      struct retro_core_option_v2_definition
            *option_defs_intl          = NULL;
      struct retro_core_option_definition
            *option_v1_defs_intl       = NULL;
      struct retro_core_options_intl
            core_options_v1_intl;
#endif
      struct retro_variable *variables = NULL;
      char **values_buf                = NULL;

      /* Determine total number of options */
      while (true)
      {
         if (option_defs_us[num_options].key)
            num_options++;
         else
            break;
      }

      if (version >= 1)
      {
         /* Allocate US array */
         option_v1_defs_us = (struct retro_core_option_definition *)
               calloc(num_options + 1, sizeof(struct retro_core_option_definition));

         /* Copy parameters from option_defs_us array */
         for (i = 0; i < num_options; i++)
         {
            struct retro_core_option_v2_definition *option_def_us = &option_defs_us[i];
            struct retro_core_option_value *option_values         = option_def_us->values;
            struct retro_core_option_definition *option_v1_def_us = &option_v1_defs_us[i];
            struct retro_core_option_value *option_v1_values      = option_v1_def_us->values;

            option_v1_def_us->key           = option_def_us->key;
            option_v1_def_us->desc          = option_def_us->desc;
            option_v1_def_us->info          = option_def_us->info;
            option_v1_def_us->default_value = option_def_us->default_value;

            /* Values must be copied individually... */
            while (option_values->value)
            {
               option_v1_values->value = option_values->value;
               option_v1_values->label = option_values->label;

               option_values++;
               option_v1_values++;
            }
         }

#ifndef HAVE_NO_LANGEXTRA
         if (environ_cb(RETRO_ENVIRONMENT_GET_LANGUAGE, &language) &&
             (language < RETRO_LANGUAGE_LAST) && (language != RETRO_LANGUAGE_ENGLISH) &&
             options_intl[language])
            option_defs_intl = options_intl[language]->definitions;

         if (option_defs_intl)
         {
            /* Determine number of intl options */
            while (true)
            {
               if (option_defs_intl[num_options_intl].key)
                  num_options_intl++;
               else
                  break;
            }

            /* Allocate intl array */
            option_v1_defs_intl = (struct retro_core_option_definition *)
                  calloc(num_options_intl + 1, sizeof(struct retro_core_option_definition));

            /* Copy parameters from option_defs_intl array */
            for (i = 0; i < num_options_intl; i++)
            {
               struct retro_core_option_v2_definition *option_def_intl = &option_defs_intl[i];
               struct retro_core_option_value *option_values           = option_def_intl->values;
               struct retro_core_option_definition *option_v1_def_intl = &option_v1_defs_intl[i];
               struct retro_core_option_value *option_v1_values        = option_v1_def_intl->values;

               option_v1_def_intl->key           = option_def_intl->key;
               option_v1_def_intl->desc          = option_def_intl->desc;
               option_v1_def_intl->info          = option_def_intl->info;
               option_v1_def_intl->default_value = option_def_intl->default_value;

               /* Values must be copied individually... */
               while (option_values->value)
               {
                  option_v1_values->value = option_values->value;
                  option_v1_values->label = option_values->label;

                  option_values++;
                  option_v1_values++;
               }
            }
         }

         core_options_v1_intl.us    = option_v1_defs_us;
         core_options_v1_intl.local = option_v1_defs_intl;

         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, &core_options_v1_intl);
#else
         environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, option_v1_defs_us);
#endif
      }
      else
      {
         /* Allocate arrays */
         variables  = (struct retro_variable *)calloc(num_options + 1,
               sizeof(struct retro_variable));
         values_buf = (char **)calloc(num_options, sizeof(char *));

         if (!variables || !values_buf)
            goto error;

         /* Copy parameters from option_defs_us array */
         for (i = 0; i < num_options; i++)
         {
            const char *key                        = option_defs_us[i].key;
            const char *desc                       = option_defs_us[i].desc;
            const char *default_value              = option_defs_us[i].default_value;
            struct retro_core_option_value *values = option_defs_us[i].values;
            size_t buf_len                         = 3;
            size_t default_index                   = 0;

            values_buf[i] = NULL;

            if (desc)
            {
               size_t num_values = 0;

               /* Determine number of values */
               while (true)
               {
                  if (values[num_values].value)
                  {
                     /* Check if this is the default value */
                     if (default_value)
                        if (strcmp(values[num_values].value, default_value) == 0)
                           default_index = num_values;

                     buf_len += strlen(values[num_values].value);
                     num_values++;
                  }
                  else
                     break;
               }

               /* Build values string */
               if (num_values > 0)
               {
                  buf_len += num_values - 1;
                  buf_len += strlen(desc);

                  values_buf[i] = (char *)calloc(buf_len, sizeof(char));
                  if (!values_buf[i])
                     goto error;

                  strcpy(values_buf[i], desc);
                  strcat(values_buf[i], "; ");

                  /* Default value goes first */
                  strcat(values_buf[i], values[default_index].value);

                  /* Add remaining values */
                  for (j = 0; j < num_values; j++)
                  {
                     if (j != default_index)
                     {
                        strcat(values_buf[i], "|");
                        strcat(values_buf[i], values[j].value);
                     }
                  }
               }
            }

            variables[option_index].key   = key;
            variables[option_index].value = values_buf[i];
            option_index++;
         }

         /* Set variables */
         environ_cb(RETRO_ENVIRONMENT_SET_VARIABLES, variables);
      }

error:
      /* Clean up */

      if (option_v1_defs_us)
      {
         free(option_v1_defs_us);
         option_v1_defs_us = NULL;
      }

#ifndef HAVE_NO_LANGEXTRA
      if (option_v1_defs_intl)
      {
         free(option_v1_defs_intl);
         option_v1_defs_intl = NULL;
      }
#endif

      if (values_buf)
      {
         for (i = 0; i < num_options; i++)
         {
            if (values_buf[i])
            {
               free(values_buf[i]);
               values_buf[i] = NULL;
            }
         }

         free(values_buf);
         values_buf = NULL;
      }

      if (variables)
      {
         free(variables);
         variables = NULL;
      }
   }
}

#ifdef __cplusplus
}
#endif

#endif
