/* Shared between the ball screen (main.c) and the arm screen (arm.c). */
#ifndef DEMO_H
#define DEMO_H
extern const u16 col[4];        /* backdrop, dark, mid, light */
extern u16 pal2[2][16];         /* 2-palette layout: show A, show B */
extern u16 pal4[4][16];         /* 4-palette layout: show frame k */
void arm_screen(void);
void hybrid_screen(void);
#endif
