/* Atlas: the network underground, when the look says so ([look] network =
 * underground). Layouts put the network's places up in the sky (SKY_Y); this
 * takes them from there down into a dig of their own, each on a rock in the
 * middle of a terraced pit, reached from the computer by a shaft and a tunnel. */
#ifndef ATLAS_BURY_H
#define ATLAS_BURY_H
#include "layout.h"

#define DIG_NET    -5.0f    /* where the network's places stand, underground */
#define DIG_FLOOR  -9.0f    /* the bottom of their digs, and of the shaft */
#define DIG_RIM     0.03f   /* an opening: just over the ground */

int   bury_on(void);        /* the network's underground now (as of the last relayout) */
float net_y(void);          /* where the network's places stand: up in the sky, or down there */

/* after the layout: down they go (if the look says so), with their beams
 * turned into ropes down the shaft and out of the tunnel */
void  bury(Scene *s, Island *isl, int nisl);

/* the digs, for the renderer: boxes drawn from inside, a = 248; r says what:
 * 0 a terrace, 1 the shaft, 2..5 the inmost terrace with the tunnel's mouth in
 * its wall (-x, +x, -z, +z), g where along that wall (0..255) */
const Box *bury_digs(uint32_t *n);

/* a network island's way to the computer, from where its road meets its rope,
 * out through the tunnel and up the shaft: up to 6 points, the last at the
 * computer, each a folder's top over the ground (as routes go). 0: not buried */
int   bury_path(int k, float P[][3]);

#endif
