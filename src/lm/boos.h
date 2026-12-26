// The BOOS tab (src/lm/overlay.cpp): the game's 50 Boos, caught or not, in the file being played (native/runtime/lm/boos.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LM_BOO_ROWS = 36 };   // the mansion's 35, then Boolossus (15 Boos in one)

typedef struct {
    char name[64];    // the game's name for it ("Boolivia"), in the game's language
    char floor[16];   // "2F"
    char room[64];    // "Sitting Room"
    int caught;       // how many of it are caught (Boolossus: up to 15)
    int of;           // 1, Boolossus 15
} LmBoo;

// 1 and the rows (LM_BOO_ROWS) while a file is loaded in the game (the mansion, the lab); 0 on the title, its files, the
// launcher. *caught: the Boos caught of the 50.
int lm_boos_get(LmBoo* rows, int* caught);
void lm_boos_frame(int loaded);   // the game's thread, each frame (ui.cpp): a file loaded or not

#ifdef __cplusplus
}
#endif
