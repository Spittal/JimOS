/* The drum channel's expression page (ADR 0020, section 3; E283): T2 in drum mode. It shows the expression the core
 * keeps for the channel (the expression service, jim/module.h: the dynamic envelope's attack, middle and release
 * levels and the middle's region) and asks for a change when an encoder turns. It keeps no setting itself and makes
 * no sound: another module of its type (JIM_MODULE_DRUM_EXPRESSION) can take its place (shift + T2). */
#ifndef JIM_ENGINES_DRUMSTYLE_H
#define JIM_ENGINES_DRUMSTYLE_H

#include "jim/module.h"

extern const jim_module jim_engine_drumstyle;

#endif
