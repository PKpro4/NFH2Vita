#ifndef NFH2_INPUT_H
#define NFH2_INPUT_H
#include "java.h"
void input_init(jobj *player);
/* Reads touch and buttons and injects Android events. Render thread. */
void input_poll(void);
#endif
