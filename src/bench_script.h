/* Scripted benchmark (debug build only, make EXTRA_FLAGS=-DSB_SCRIPT).
 * Plays fixed pad input from boot and logs one line per scene through
 * the KDebug port, so BlastEm can run it headless (blastem -b FRAMES)
 * and a Genesis Plus GX host can read script_d from RAM. Work is the
 * loop body in scanlines, without the VBlank wait and DMA. */
typedef struct { u16 frames, pad; const char *name; } script_step;
#define PAD_L BUTTON_LEFT
#define PAD_R BUTTON_RIGHT
#define PAD_S BUTTON_START
#define PAD_U BUTTON_UP
#define PAD_D BUTTON_DOWN
#define PAD_A BUTTON_A
#define PAD_B BUTTON_B
static const script_step script[] = {
    /* Rope Hit */
    { 90, 0, 0 }, { 4, PAD_S, 0 }, { 60, 0, 0 },
    { 120, 0, "rope still" },
    { 240, PAD_R, "rope turning" },
    { 60, 0, 0 },
    { 40, PAD_A | PAD_U, "rope tilting" },
    { 60, 0, 0 },
    { 4, PAD_B, 0 }, { 10, 0, 0 },
    { 4, PAD_S, 0 }, { 50, 0, "turn at once" }, { 70, 0, 0 },
    { 4, PAD_S, 0 }, { 50, 0, "turn 1" }, { 70, 0, 0 },
    { 4, PAD_S, 0 }, { 50, 0, "turn 2" }, { 70, 0, 0 },
    { 4, PAD_S, 0 }, { 50, 0, "turn 3" },
    /* Finish & play: menu Y, first item */
    { 4, BUTTON_Y, 0 }, { 20, 0, 0 }, { 4, PAD_A, 0 }, { 60, 0, 0 },
    { 180, 0, "replay" },
    { 120, PAD_R, "replay turning" },
    { 4, PAD_B, 0 }, { 30, 0, 0 },
};
#define SCRIPT_N (sizeof script / sizeof script[0])
#define SCRIPT_SCENES 16
typedef struct { u16 vblanks, loops, floors, work_max; u32 work; } script_scene;
__attribute__((used, externally_visible)) struct {
    u32 magic;               /* 0x534F4B21 when the script has ended */
    u16 scenes, pad;
    script_scene s[SCRIPT_SCENES];
} script_d;
static u16 script_at;
static u32 script_t0;

static u16 script_pad(void)
{
    if (script_at >= SCRIPT_N) return 0;
#ifdef SCRIPT_MODE
    if (!script_at) mode = SCRIPT_MODE;
#endif
    if (vtimer - script_t0 >= script[script_at].frames)
    {
        if (script[script_at].name)
        {
            script_scene *s = &script_d.s[script_d.scenes++];
            char b[120];
            u16 n = s->loops ? s->loops : 1;
            s->vblanks = vtimer - script_t0;
            sprintf(b, "%s: vbl %u loops %u floors %u work/loop %u max %u in %u dr %u ln %u hd %u",
                    script[script_at].name, s->vblanks, s->loops, s->floors,
                    (u16)(s->work / n), s->work_max,
                    (u16)(script_phase[PH_IN] / n), (u16)(script_phase[PH_DR] / n),
                    (u16)(script_phase[PH_LN] / n), (u16)(script_phase[PH_HD] / n));
            KDebug_Alert(b);
        }
        memset(script_phase, 0, sizeof script_phase);
        memset(&script_d.s[script_d.scenes], 0, sizeof(script_scene));
        script_t0 = vtimer;
        if (++script_at == SCRIPT_N)
        {
            script_d.magic = 0x534F4B21;
            KDebug_Alert("script end");
            return 0;
        }
    }
    return script[script_at].pad;
}

/* End of one loop: t is its start. */
static void script_loop(u32 t)
{
    static u16 floors;
    script_scene *s = &script_d.s[script_d.scenes];
    u16 d = (u16)(prof_now() - t);
    s->loops++;
    s->floors += (u16)(floor_total - floors);
    floors = floor_total;
    s->work += d;
    if (d > s->work_max) s->work_max = d;
}
