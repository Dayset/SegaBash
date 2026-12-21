/* Renders the demo's first frames as PPM on stdout:
 *   cc -I. -o preview preview.c && ./preview 600 | ffmpeg -f image2pipe ... */
#define main demo_main
#include "../src/main.c"
#undef main
static void report(void) { fprintf(stderr, "tile uploads: 2 pal %u, 4 pal %u\n", up2, up4); }
int main(int argc, char **argv)
{
    atexit(report);
    if (argc > 1) frames_left = atol(argv[1]);
    if (argc > 2) speed = (s16)atoi(argv[2]);
    return demo_main(TRUE);
}
