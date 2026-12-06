#pragma once
#include <cstdint>
#include <string>

struct NinecraftApp;

// Pixel-style on-screen keyboard (MCPE look) used for every text field on Android/VR, since an
// immersive VR app has no system IME. Text is delivered through MCPE's own Keyboard text queue.
namespace VirtualKeyboard {

void show(int32_t maxLen, bool numbersOnly, bool closeSendsBack = true);
void setCloseSendsBack(bool closeSendsBack);
uint32_t showEpoch();
void hide();
bool isVisible();
// Fraction of the screen height covered by the keyboard (for ChatScreen's keyboard inset).
float heightRatio();
void render(NinecraftApp* mc);
// Pixel coordinates (same space as Mouse::feed). Pass negative coords to clear hover.
void setHover(int px, int py);
// Pixel coordinates (same space as Mouse::feed). Return true when consumed.
bool pointerDown(NinecraftApp* mc, int px, int py);
bool pointerMove(NinecraftApp* mc, int px, int py);
bool pointerUp(NinecraftApp* mc, int px, int py);

} // namespace VirtualKeyboard
