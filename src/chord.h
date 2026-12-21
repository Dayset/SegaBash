#ifndef SB_CHORD_H
#define SB_CHORD_H

/* A+B prediction toggle, bits A=1 B=2 C=4. The toggle fires when
 * A or B is released while the chord is armed, so a staggered
 * A+B+C menu press cancels it instead of flipping prediction:
 * C joining returns CHORD_MENU and never toggles. A plain A or B
 * tap never arms, so joint edits are untouched. */
enum { CHORD_NONE, CHORD_SWALLOW, CHORD_TOGGLE, CHORD_MENU };

static int ab_chord(int *armed, unsigned pad, unsigned pressed,
                    unsigned released)
{
    if (*armed) {
        if ((pressed & 4) || (pad & 7) == 7) {
            *armed = 0;
            return CHORD_MENU;
        }
        if (released & 3) {
            *armed = 0;
            return CHORD_TOGGLE;
        }
        if (!(pad & 3)) {
            *armed = 0;
            return CHORD_NONE;
        }
        return CHORD_SWALLOW;
    }
    if ((pad & 7) == 3) {
        *armed = 1;
        return CHORD_SWALLOW;
    }
    return CHORD_NONE;
}

#endif
