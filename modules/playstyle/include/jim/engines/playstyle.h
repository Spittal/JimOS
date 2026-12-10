/* The synth channel's expression page (ADR 0020, section 3; E283): T2 in synth mode. It shows the expression the
 * core keeps for the channel (the expression service, jim/module.h: attack, decay, sustain, release; with shift play
 * mode, glide, unison, bend range) and asks for a change when an encoder turns. It keeps no setting itself and makes
 * no sound: another module of its type (JIM_MODULE_SYNTH_EXPRESSION) can take its place (shift + T2). */
#ifndef JIM_ENGINES_PLAYSTYLE_H
#define JIM_ENGINES_PLAYSTYLE_H

#include "jim/module.h"

extern const jim_module jim_engine_playstyle;

#endif
