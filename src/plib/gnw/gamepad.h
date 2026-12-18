#ifndef FALLOUT_PLIB_GNW_GAMEPAD_H_
#define FALLOUT_PLIB_GNW_GAMEPAD_H_

#include <SDL.h>

#include "plib/gnw/dxinput.h"

namespace fallout {

bool gamepad_init();
void gamepad_exit();
void gamepad_handle_event(const SDL_Event* event);
void gamepad_update();
void gamepad_update_mouse(MouseData* mouseState);

} // namespace fallout

#endif /* FALLOUT_PLIB_GNW_GAMEPAD_H_ */
