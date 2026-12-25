#ifndef PRG32_WEB_H
#define PRG32_WEB_H

/* Web requests of cartridges (docs/software/abi.md#web-requests). The calls a
 * cartridge makes are in prg32.h; this one is the firmware's own. */

/* Forget the running cartridge's request. The loader calls it when the
 * cartridge is replaced or unloaded; it does not wait for the network. */
void prg32_web_cancel(void);

#endif
