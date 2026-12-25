// Test builds only (-DGRINCH_TRACE=ON): counts what every module does and runs a test script.
#pragma once
#ifdef GRINCH_TRACE
#include "core/interop/mcapi.h"
#include "core/behaviors.h"
namespace grinch::trace {
InternalGame& game();          // the adapter, with every action counted for the module that asked
void step();                   // runs the script named by GRINCH_TEST_SCRIPT, once per frame
void countDraws(DrawList& dl); // counts draw calls while a case runs
}
#endif
