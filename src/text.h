/* Atlas: on-screen text. Queue text and panels, then text_flush() draws them all. */
#ifndef FS_TEXT_H
#define FS_TEXT_H
#include <stdint.h>

int   text_init(void);
void  text_look(void);                 /* the look changed: its font */
float text_draw(float x, float y, int px, const char *s, const uint8_t rgba[4]);  /* y = baseline */
float text_width(int px, const char *s);
void  text_rect(float x, float y, float w, float h, const uint8_t rgba[4]);
void  text_flush(int w, int h);
void  text_turn(float ox, float oy, float rad);   /* what's queued from now on: turned rad round (ox, oy), + clockwise on screen; 0: square again */

#endif
