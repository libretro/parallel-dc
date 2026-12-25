/* deko3d.h for tools/c89/c89_check.sh: C89 has no "inline", which deko3d's
 * header uses (the renderer's files have none of it). */
#define inline __inline__
#include "../include/deko3d.h"
#undef inline
