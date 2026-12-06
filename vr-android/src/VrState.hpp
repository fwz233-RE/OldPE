#pragma once
// Per-frame VR render state shared between VrGame (producer) and the GameRenderer hooks.
#include "VrMath.hpp"

struct VrRenderState {
	bool eyePass = false;      // true while GameRenderer::renderLevel runs for one eye
	int eye = 0;
	int vpW = 0, vpH = 0;
	float tanL[2], tanR[2], tanU[2], tanD[2];
	float view[2][16];         // render space (world axes, origin at view entity eye) -> eye space
	VrMath::V3 eyePos[2] = {{0, 0, 0}, {0, 0, 0}};
	VrMath::V3 headPos = {0, 0, 0};
	VrMath::V3 headFwd = {0, 0, -1};
	VrMath::Q headQuat = {0, 0, 0, 1};
	float cullTanL = -1.3f, cullTanR = 1.3f, cullTanU = 1.3f, cullTanD = -1.3f;
	float cullView[16];        // stereo-union culling camera so chunk culling runs once per VR frame
	bool handActive[2] = {false, false};
	float handModel[2][16];    // grip pose in render space
	VrMath::V3 handPos[2];     // grip position in render space
	VrMath::V3 handUp[2];      // grip +Y vector in render space (for wrist roll IK)
	VrMath::V3 aimOrigin[2];   // render space
	VrMath::V3 aimDir[2];
	float laserLength[2] = {0.0f, 0.0f};
	bool showLaser[2] = {false, false};
	bool showCrosshair = false;
	float crosshairDist = 2.8f;
	bool crosshairHit = false;
	bool inGameHud = false;
	int hudFps = 0;
	bool hudNetConnected = false;
	int hudPingMs = -1;
	int hudNetBps = 0;
	bool drawBody = true;
	bool sneaking = false;
	float headY = 0.0f;        // head height relative to the view entity eye
	float bodyYawDeg = 0.0f;   // yaw for the first-person torso
};

extern VrRenderState g_vrRender;
