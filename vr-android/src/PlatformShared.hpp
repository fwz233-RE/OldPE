#pragma once
#include <string>

struct NinecraftApp;

// Shared platform helpers used by both the flat (phone) loop and the VR loop.
NinecraftApp* oldpe_android_mc();
void oldpe_android_frame_begin();
void oldpe_android_frame_end();
void oldpe_android_render_overlays();
// action: 0 down, 1 move, 2 up. Pixel coordinates in GUI framebuffer space.
void oldpe_android_pointer(int action, int pointerId, int x, int y);
void oldpe_android_back();
void oldpe_android_add_wheel(float dy);
void oldpe_android_resize(int w, int h);
const std::string& oldpe_android_data_dir();
