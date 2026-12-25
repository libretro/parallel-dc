/* SPDX-License-Identifier: GPL-2.0-or-later */
/* deko3d without a console (after parallel-gx1's Tools/deko3d): the functions of deko3d.h this core's backend
 * calls, drawing in software. Command lists are recorded and run late, as a
 * GPU would: when a fence of theirs is waited for. Shaders run on the Maxwell
 * interpreter (gm20b.h) out of the memory they were put in.
 *
 * What deko3d or the GPU asks of its user is checked as it goes: alignments,
 * bounds and flags, memory still there, the barriers between drawing, copies
 * and sampling, the CPU's cache for what it reads back. Each breach is
 * reported and counted. */

#ifndef DK_MOCK_H
#define DK_MOCK_H

#include <deko3d.h>

/* Draws left out (0) or run (1, as it starts) from the lists submitted from
 * now on: to get on to a late frame */
void mock_draws(int on);
/* Breaches so far */
unsigned mock_errors(void);
/* Memory blocks made so far */
unsigned mock_blocks_made(void);
/* Notes what was drawn, copied and waited for so far, on one line */
void mock_print_counts(void);
/* The first layer and level of an RGBA8 image, w by h, top row first as
 * stored; what a queue still has to draw is drawn first if the fence is its.
 * 0, or -1 for an image that is not one */
int mock_read_image(const DkImage *image, DkFence *fence, unsigned w, unsigned h,
      unsigned char *out);

#endif
