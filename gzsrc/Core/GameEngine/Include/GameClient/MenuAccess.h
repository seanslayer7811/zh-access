// FILE: MenuAccess.h /////////////////////////////////////////////////////////////////////////////
// Accessibility mod: speaks the menus and lets them be used from the keyboard.
//
// While a menu is up (the shell, a popup, or the in-game quit menu):
//   Up / Down            previous / next item (in a list: previous / next row)
//   Tab / Shift+Tab      next / previous control, skipping plain text
//   Home / End           first / last item
//   Left / Right         change a slider, drop-down or radio group
//   Enter / Space        press the button, tick the box, choose the row
//   Escape               the screen's own Escape, else its Back or Cancel button
//   F1                   where am I: screen name and current item
//   F2                   read all text on the screen
// Moving the mouse over an item speaks it too.
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Lib/BaseType.h"

class GameWindow;

namespace MenuAccess
{
	/// once per frame, from GameWindowManager::update()
	void update();
	/// a raw key event before the window system sees it; TRUE = used, hide it from the game
	Bool preKey( UnsignedByte key, Int state );
	/// a raw key event the window system and game did not use; TRUE = used
	Bool postKey( UnsignedByte key, Int state );
	/// the mouse moved onto this window
	void mouseEntered( GameWindow *window, Int mouseX, Int mouseY );
}
