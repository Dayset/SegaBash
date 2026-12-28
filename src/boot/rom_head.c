#include "genesis.h"

/* Cartridge header. Emulators and flash carts show the name. No licence and
 * no serial number: this is a fan project. "SEGA" at the start is what later
 * consoles check before they boot. Saves need the "RA" fields as they are.
 * tools/build.sh fills in the checksum and the end address. */
__attribute__((externally_visible))
const ROMHeader rom_header = {
    "SEGA MEGA DRIVE ",
    "UNOFFICIAL 2026 ",
    "SEGABASH                                        ",
    "SEGABASH                                        ",
    "GM 00000000-00",
    0x000,
    "J6              ",             /* 3 and 6 button pads */
    0x00000000,
    0x00000000,
    0xE0FF0000,
    0xE0FFFFFF,
    "RA",
    0xF820,
    0x00200000,
    0x0020FFFF,
    "            ",
    "UNOFFICIAL FAN PROJECT                  ",
    "JUE             "
};
