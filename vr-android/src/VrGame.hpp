#pragma once
// Bridge between the Android platform layer and the OpenXR VR mode.
#include <EGL/egl.h>

struct android_app;
struct NinecraftApp;

namespace VrGame {

// Tries to create an OpenXR instance/session on the given (already current) EGL context.
// Returns false on devices without an OpenXR runtime (phones): the app then runs in flat mode.
bool init(android_app* app, EGLDisplay display, EGLConfig config, EGLContext context);
bool isActive();
// Called once the game object exists (sets VR-friendly options/input).
void attachGame(NinecraftApp* mc);
// Pumps OpenXR events. Returns false when the runtime asks the app to exit.
bool pollEvents();
// Whether the session is running and frames should be rendered.
bool shouldRender();
// Runs one complete game update + stereo render + UI layer + submit.
void frame(NinecraftApp* mc);
void onPause();
void onResume();
void shutdown();

} // namespace VrGame
