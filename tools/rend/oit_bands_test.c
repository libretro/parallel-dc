/* The per-pixel renderers' bands (core/rend/oit_bands.h), with the frame
 * slots of the renderers and the counts the GPU hands back simulated:
 * each render takes the next slot, reads what the render drawn there
 * before counted, draws its translucent fragments in the bands it is
 * given (a band holding the fragments of its rows, each of its render
 * passes counted) and leaves its own counts in the slot.
 *
 * Renders to a texture and the screen's frames take turns at the slots,
 * any number of renders to a texture a frame, over every count of slots
 * the command pool has. Checked, for each:
 *  - a kind whose fragments do not fit is drawn in enough bands within a
 *    few rounds of the slots, and none of its renders drops any after
 *    that, whatever the other kind needs;
 *  - a kind that fits is never drawn in more than one band because of the
 *    other;
 *  - when a kind needs less again, it goes back to fewer bands after
 *    OIT_BANDS_ROOMY of its renders would have fitted, and not before.
 * And with the fragments in part of the picture (an explosion: a quarter
 * of the rows with most of them):
 *  - the frame settles in no more than one band over the fewest that hold
 *    every band's fragments with a quarter more room, cut where the
 *    fragments are; the bands of one height that each band's fullest
 *    count asks for are twice as many;
 *  - with the fragments growing from half the room to eight rooms, by up
 *    to twice as many a frame, from one band to many: no more than four
 *    frames drop fragments on the way for each frame drawn ahead of the
 *    counts, and one;
 *  - a picture of another size (64 times the fragments and the room) is
 *    not taken for fragments that grew: no more bands than before.
 *
 *   sh tools/rend/oit_bands_test.sh
 *
 * C89. */
#include <stdio.h>
#include <stdlib.h>
#include "../../core/rend/oit_bands.h"

#define ROOM 100000u
#define HEIGHT 480u
#define RTT_HEIGHT 256u
#define PASSES 2u
#define MAX_WORDS (OIT_BANDS_MAX * PASSES)

/* the room the renders have (ROOM, or another size of picture's) */
static unsigned room = ROOM;
/* ...and the screen's rows */
static unsigned screen_height = HEIGHT;

typedef struct sim
{
   oit_bands_t b;
   unsigned counts[OIT_BANDS_SLOTS][MAX_WORDS];
   unsigned written[OIT_BANDS_SLOTS];
   unsigned slot;
   unsigned slots;
} sim_t;

/* What a render draws: @base fragments spread over its rows, and @spot
 * more over rows @from to @to (of HEIGHT, scaled to the render's) */
typedef struct scene
{
   double base;
   double spot;
   unsigned from, to;
} scene_t;

static int failures;

static void sim_init(sim_t *s, unsigned slots)
{
   memset(s, 0, sizeof(*s));
   oit_bands_init(&s->b);
   s->slots = slots;
}

/* The fragments of rows @a to @z of a render of @height rows of @sc */
static double scene_rows(const scene_t *sc, unsigned height, unsigned a, unsigned z)
{
   double from = (double)sc->from * height / HEIGHT, to = (double)sc->to * height / HEIGHT;
   double lo = a > from ? a : from, hi = z < to ? z : to;
   double f = sc->base * (z - a) / height;
   if (hi > lo)
      f += sc->spot * (hi - lo) / (to - from);
   return f;
}

/* A render of @sc: the bands it was drawn in, and in @dropped whether a
 * render pass of a band had more fragments than there is room for */
static unsigned sim_render(sim_t *s, int rtt, const scene_t *sc, int *dropped)
{
   const unsigned height = rtt ? RTT_HEIGHT : screen_height;
   unsigned bands, i, p;

   s->slot = (s->slot + 1) % s->slots;
   if (s->written[s->slot])
      oit_bands_count(&s->b, s->slot, s->counts[s->slot], s->written[s->slot], room);
   bands = oit_bands_begin(&s->b, s->slot, rtt, height, PASSES);
   *dropped = 0;
   for (i = 0; i < bands; i++)
   {
      const double f = scene_rows(sc, height, oit_bands_top(&s->b, s->slot, i), oit_bands_top(&s->b, s->slot, i + 1));
      for (p = 0; p < PASSES; p++)
      {
         /* (the passes before the last with part of them) */
         const unsigned c = (unsigned)(f * (p + 1) / PASSES + 0.5);
         s->counts[s->slot][i * PASSES + p] = c;
         if (c > room)
            *dropped = 1;
      }
   }
   s->written[s->slot] = bands * PASSES;
   return bands;
}

/* What the game draws each frame: @rtts renders to a texture of @rtt_need
 * fragments, then the screen's of @screen_need; @frames of them. Fails if
 * a render drops fragments after @settle frames, or, with @fit, a render
 * to a texture that fits is drawn in bands then. The bands each kind was
 * last drawn in, in @last. */
static void run(sim_t *s, const char *what, unsigned frames, unsigned settle, int fit, unsigned rtts,
      unsigned rtt_need, unsigned screen_need, unsigned last[2])
{
   unsigned f, r;
   int dropped;
   scene_t rs, ss;

   memset(&rs, 0, sizeof(rs));
   memset(&ss, 0, sizeof(ss));
   rs.base = rtt_need;
   ss.base = screen_need;
   for (f = 0; f < frames; f++)
   {
      for (r = 0; r < rtts; r++)
      {
         last[1] = sim_render(s, 1, &rs, &dropped);
         if (dropped && f >= settle)
         {
            printf("oit_bands_test: FAIL: %s, %u slots, %u renders to a texture a frame: frame %u, a render to a texture of %u fragments dropped some in %u band(s)\n",
                  what, s->slots, rtts, f, rtt_need, last[1]);
            failures++;
            return;
         }
         if (fit && rtt_need <= ROOM && last[1] != 1 && f >= settle)
         {
            printf("oit_bands_test: FAIL: %s, %u slots: a render to a texture that fits drawn in %u bands\n",
                  what, s->slots, last[1]);
            failures++;
            return;
         }
      }
      last[0] = sim_render(s, 0, &ss, &dropped);
      if (dropped && f >= settle)
      {
         printf("oit_bands_test: FAIL: %s, %u slots, %u renders to a texture a frame: frame %u, the screen's %u fragments dropped some in %u band(s)\n",
               what, s->slots, rtts, f, screen_need, last[0]);
         failures++;
         return;
      }
   }
}

/* The fewest bands of whole rows of @sc, each with no more than @most */
static unsigned fewest(const scene_t *sc, double most)
{
   unsigned top = 0, n = 0;
   while (top < HEIGHT)
   {
      unsigned end = top + 1;
      while (end < HEIGHT && scene_rows(sc, HEIGHT, top, end + 1) <= most)
         end++;
      top = end;
      n++;
   }
   return n;
}

/* An explosion over the second quarter of the rows */
static void concentrated(void)
{
   static const double spots[] = { 3.0, 5.0, 8.0 };
   unsigned slots, n;
   for (n = 0; n < sizeof(spots) / sizeof(spots[0]); n++)
      for (slots = 1; slots <= 4; slots++)
      {
         sim_t s;
         scene_t sc;
         unsigned f, bands = 0, best, worst;
         int dropped;
         sc.base = ROOM / 5;
         sc.spot = spots[n] * ROOM;
         sc.from = HEIGHT / 4;
         sc.to = HEIGHT / 2;
         best = fewest(&sc, ROOM - ROOM / 5);
         worst = fewest(&sc, ROOM);
         sim_init(&s, slots);
         for (f = 0; f < 200; f++)
         {
            bands = sim_render(&s, 0, &sc, &dropped);
            if (f >= 8 * slots && dropped)
            {
               printf("oit_bands_test: FAIL: an explosion of %.0f rooms, %u slots: frame %u dropped fragments in %u bands\n",
                     spots[n], slots, f, bands);
               failures++;
               return;
            }
         }
         if (bands > best + 1 || bands < worst)
         {
            printf("oit_bands_test: FAIL: an explosion of %.0f rooms, %u slots: %u bands, where %u to %u hold it\n",
                  spots[n], slots, bands, worst, best + 1);
            failures++;
            return;
         }
         printf("oit_bands_test: an explosion of %.0f rooms, %u slots: %u bands (%u to %u hold it)\n",
               spots[n], slots, bands, worst, best);
      }
}

/* The explosion growing by a part of itself each frame, from half the
 * room to eight rooms, with one to four frames drawn ahead of the counts:
 * no more than four frames drop fragments for each frame drawn ahead, and
 * one */
static void growing(void)
{
   static const double rates[] = { 1.05, 1.1, 1.25, 1.5, 2.0 };
   unsigned slots, r;
   for (slots = 1; slots <= 4; slots++)
      for (r = 0; r < sizeof(rates) / sizeof(rates[0]); r++)
      {
         sim_t s;
         scene_t sc;
         unsigned f, drops = 0, bands = 0;
         int dropped;
         sc.base = ROOM / 5;
         sc.spot = ROOM / 2;
         sc.from = HEIGHT / 4;
         sc.to = HEIGHT / 2;
         sim_init(&s, slots);
         for (f = 0; f < 150; f++)
         {
            bands = sim_render(&s, 0, &sc, &dropped);
            drops += dropped;
            if (sc.spot < 8.0 * ROOM)
               sc.spot *= rates[r];
         }
         if (drops > 4 * slots + 1)
         {
            printf("oit_bands_test: FAIL: an explosion growing %.2f times a frame, %u slots: %u frames dropped fragments (%u bands at the end)\n",
                  rates[r], slots, drops, bands);
            failures++;
            return;
         }
         printf("oit_bands_test: an explosion growing %.2f times a frame, %u slots: %u frames dropped fragments, %u bands at the end\n",
               rates[r], slots, drops, bands);
      }
}

/* A picture of 64 times the pixels (another resolution): 64 times the
 * fragments and the room. Its fragments are not taken to have grown from
 * the smaller picture's: the bands are those of the smaller one, not twice
 * as many. */
static void resized(void)
{
   sim_t s;
   scene_t sc;
   unsigned f, before = 0, after = 0;
   int dropped;
   sc.base = ROOM / 5;
   sc.spot = 2.0 * ROOM;
   sc.from = HEIGHT / 4;
   sc.to = HEIGHT / 2;
   sim_init(&s, 3);
   for (f = 0; f < 100; f++)
      before = sim_render(&s, 0, &sc, &dropped);
   room = ROOM * 64;
   screen_height = HEIGHT * 8;
   sc.base *= 64;
   sc.spot *= 64;
   for (f = 0; f < 8; f++)
   {
      after = sim_render(&s, 0, &sc, &dropped);
      if (after > before + 1)
      {
         printf("oit_bands_test: FAIL: the picture 64 times larger, frame %u: %u bands, where %u held the smaller one\n",
               f, after, before);
         failures++;
         break;
      }
   }
   room = ROOM;
   screen_height = HEIGHT;
   printf("oit_bands_test: the picture 64 times larger: %u bands, %u before\n", after, before);
}

int main(void)
{
   static const unsigned needs[][2] = {
      /* render to a texture, screen */
      { ROOM / 5, ROOM * 7 / 2 },
      { ROOM * 5 / 2, ROOM / 5 },
      { ROOM * 3, ROOM * 9 / 2 },
      { ROOM / 2, ROOM / 2 },
   };
   unsigned slots, rtts, n, cases = 0;

   for (slots = 1; slots <= OIT_BANDS_SLOTS; slots++)
      for (rtts = 0; rtts <= 3; rtts++)
         for (n = 0; n < sizeof(needs) / sizeof(needs[0]); n++)
         {
            static sim_t s;
            unsigned last[2] = { 1, 1 };
            /* a few rounds of the slots, renders of either kind */
            const unsigned settle = 4 * OIT_BANDS_SLOTS;
            const int before = failures;

            if (rtts == 0 && needs[n][1] <= ROOM)
               continue;
            sim_init(&s, slots);
            run(&s, "overflow", 300, settle, 1, rtts, needs[n][0], needs[n][1], last);
            if (failures != before)
               continue;
            if (needs[n][1] <= ROOM && last[0] != 1)
            {
               printf("oit_bands_test: FAIL: %u slots, %u renders to a texture: the screen fits and is drawn in %u bands\n",
                     slots, rtts, last[0]);
               failures++;
               continue;
            }
            if (rtts != 0 && needs[n][0] <= ROOM && last[1] != 1)
            {
               printf("oit_bands_test: FAIL: %u slots: renders to a texture fit and are drawn in %u bands\n",
                     slots, last[1]);
               failures++;
               continue;
            }
            /* the same frames needing little: fewer bands, not at once */
            if (needs[n][1] > ROOM)
            {
               const unsigned was = last[0];
               run(&s, "after", OIT_BANDS_ROOMY / 2, 0, 0, rtts, ROOM / 5, ROOM / 5, last);
               if (failures != before)
                  continue;
               if (last[0] != was)
               {
                  printf("oit_bands_test: FAIL: %u slots, %u renders to a texture: %u bands down to %u after %u frames that fit, fewer than %u\n",
                        slots, rtts, was, last[0], OIT_BANDS_ROOMY / 2, OIT_BANDS_ROOMY);
                  failures++;
                  continue;
               }
               run(&s, "after", 2 * OIT_BANDS_ROOMY, 0, 0, rtts, ROOM / 5, ROOM / 5, last);
               if (failures != before)
                  continue;
               if (last[0] != 1)
               {
                  printf("oit_bands_test: FAIL: %u slots, %u renders to a texture: still %u bands after %u frames that fit\n",
                        slots, rtts, last[0], 3 * OIT_BANDS_ROOMY / 2);
                  failures++;
                  continue;
               }
            }
            cases++;
         }
   concentrated();
   growing();
   resized();
   if (failures != 0)
   {
      printf("oit_bands_test: FAIL (%d)\n", failures);
      return 1;
   }
   printf("oit_bands_test: PASS (%u cases)\n", cases);
   return 0;
}
