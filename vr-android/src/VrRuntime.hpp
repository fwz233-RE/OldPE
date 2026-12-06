#pragma once
// Raw OpenXR + GLES3 session management for OldPE VR (no gl4es / MCPE headers here).
#include <EGL/egl.h>
#include <cstdint>

struct android_app;

namespace VrRt {

struct Vec3 {
	float x = 0.0f, y = 0.0f, z = 0.0f;
};
struct Quat {
	float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};
struct Pose {
	Quat q;
	Vec3 p;
};
struct Fov {
	float left, right, up, down; // radians (left/down negative)
};

struct HandInput {
	bool active = false;     // pose tracked
	Pose grip{};
	Pose aim{};
	float trigger = 0.0f;
	float squeeze = 0.0f;
	float stickX = 0.0f, stickY = 0.0f;
	bool stickClick = false;
	bool primary = false;    // A / X
	bool secondary = false;  // B / Y
	bool menu = false;       // left menu button
};

struct FrameState {
	bool shouldRender = false;
	int64_t displayTime = 0;
	bool headValid = false;
	Pose head{};
	Pose eye[2]{};
	Fov fov[2]{};
	HandInput hand[2]; // 0 left, 1 right
	float deltaSeconds = 0.0f;
};

enum class UiMode { Hidden, World, Head };

struct UiPlacement {
	UiMode mode = UiMode::Hidden;
	Pose pose{};      // in tracking (stage) space for World, view space for Head
	float width = 1.6f;
	float height = 0.9f;
};

bool create(android_app* app, EGLDisplay display, EGLConfig config, EGLContext context);
void destroy();
// Returns false if the runtime requested exit.
bool pollEvents();
bool isSessionRunning();
bool isFocused();

bool beginFrame(FrameState& fs);
// Binds (raw GLES) the FBO for this eye's current swapchain image. Returns false on failure.
bool acquireEye(int eye, uint32_t* fbo, int* width, int* height);
void releaseEye(int eye);
bool acquireUi(uint32_t* fbo, int* width, int* height);
void releaseUi();
void endFrame(const FrameState& fs, const UiPlacement& ui, bool uiRendered, bool uiUnderProjection = false);
// Restore the default framebuffer binding (raw) after VR passes.
void bindDefaultFramebuffer();

void vibrate(int hand, float amplitude, float seconds);
int uiWidth();
int uiHeight();
const char* runtimeName();
bool isHighTierDevice();

} // namespace VrRt
