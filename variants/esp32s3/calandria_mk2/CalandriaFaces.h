#pragma once

// Calandria MK2 OLED UI: one full-screen BaseUI frame that shows a set of faces ("caratulas").
// Turning the encoder moves between faces, a press opens the face's options, a long press goes back to the first face.
// Screen.cpp builds this frame instead of the stock ones (#ifdef CALANDRIA_MK2) and hands it the input events.

#include <OLEDDisplay.h>
#include <OLEDDisplayUi.h>

#include "input/InputBroker.h"

namespace calandria
{
/// Draws the current face. Registered as a BaseUI frame callback.
void drawFaces(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y);

/// Called while the faces frame is on screen. True if the event was used.
bool handleFacesInput(const InputEvent *event);

/// Boot screen: the Calandria logo, with "Powered by Meshtastic" in the yellow strip.
void drawBoot(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y);

/// Trace route in progress: the nodes of the Calandria mark, joined by a line that keeps drawing the figure.
void drawTracing(OLEDDisplay *display, int16_t x, int16_t y, uint32_t node, uint32_t elapsedMs);

/// True while an animation is on screen, so Screen keeps a fast frame rate.
bool wantsFastFrames();
} // namespace calandria
