/*
 * Provisional main screen of stage E1.1: the measurements the motherBoard
 * sends, the state of the link and the versions. It is not the user interface
 * of the product, which is ported later.
 */
#pragma once

// Builds the screen and loads it. Call from the UI task, after LVGL is set up.
void MainScreen_Create(void);
