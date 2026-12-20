/* ir:USER: the Circle Pad Pro, the game's second stick (ir.c) */
#ifndef PWR_IR_H
#define PWR_IR_H
#include "kernel.h"
#include "state.h"
void ir_user_handle(KThread *t, uint32_t *cmd, KObject *s);
void ir_tick(double now);          /* each VBlank: the pad's report, as often as the game asked */
void ir_state_save(SBuf *b);
void ir_state_load(SRd *r);        /* NULL: the state has none */
#endif
