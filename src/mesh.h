/* Atlas: a look's models (meshes/<name>.obj), read into what the graphics card
 * draws. A model stands in the same box a block does: x and z from -0.5 to 0.5,
 * y from 0 up (1 is the block's height; a model may rise above it); Atlas
 * stretches it to each file's size. */
#ifndef ATLAS_MESH_H
#define ATLAS_MESH_H
#include <stddef.h>

/* Each vertex: position (3), normal (3), where the symbol goes (2: 0..1 across
 * the symbol, or -1 off it), and how far in from its face's outline (1: 0 on
 * the outline, 1 at the face's middle) for shaders that ink the edges. */
#define MESH_FLOATS 9

/* The faces of an .obj ("v x y z", "vt u v", "vn x y z", "f a/ta/na b/tb/nb ..."):
 * any polygon, each made into a fan round its middle, with a flat normal from
 * its corners (anticlockwise seen from outside), or, when every corner names
 * one (vn), each corner's own, so a rounded thing is shaded smooth. A face
 * with texture coordinates carries the symbol there; one without carries none.
 * Returns the vertices (free them) and their number, or NULL with why in err. */
float *mesh_load_obj(const char *path, int *nverts, char *err, size_t errlen);

#endif
