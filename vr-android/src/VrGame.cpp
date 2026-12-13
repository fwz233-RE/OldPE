// OldPE VR game loop: OpenXR head/controller tracking -> MCPE player, stereo world rendering through the
// GameRenderer hooks, the native MCPE GUI on a floating panel (laser pointer), and Quest controller bindings.
#include "VrGame.hpp"
#include "VrVoice.hpp"
#include "VrRuntime.hpp"
#include "VrState.hpp"
#include "PlatformShared.hpp"
#include "VirtualKeyboard.hpp"
#include "WebOverlayUI.hpp"

#include <NinecraftApp.hpp>
#include <Minecraft.hpp>
#include <Options.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/gamemode/GameMode.hpp>
#include <gui/Gui.hpp>
#include <gui/Screen.hpp>
#include <gui/ScreenChooser.hpp>
#include <input/BuildActionIntention.hpp>
#include <input/IMoveInput.hpp>
#include <input/Keyboard.hpp>
#include <input/Mouse.hpp>
#include <input/Multitouch.hpp>
#include <input/TouchscreenInput.hpp>
#include <inventory/Inventory.hpp>
#include <item/Item.hpp>
#include <item/ItemInstance.hpp>
#include <level/Level.hpp>
#include <level/dimension/Dimension.hpp>
#include <math/AABB.hpp>
#include <math/HitResult.hpp>
#include <math/Vec3.hpp>
#include <network/RakNetInstance.hpp>
#include <network/mco/MojangConnector.hpp>
#include <perf/Stopwatch.hpp>
#include <rendering/Font.hpp>
#include <rendering/GameRenderer.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <sound/SoundEngine.hpp>
#include <util/CMutex.hpp>
#include <util/Color4.hpp>
#include <unigl.hpp>

#include <android/log.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define VLOG(...) __android_log_print(ANDROID_LOG_INFO, "OldPE-VR", __VA_ARGS__)

extern void oldpe_set_next_chat_initial_text(const char* text);
extern bool oldpe_client_is_player_chunk_ready(Minecraft* mc);
extern void oldpe_unstuck_player_if_embedded(Minecraft* mc);

using namespace VrMath;

namespace {

const float PI = 3.14159265f;
const float RAD2DEG = 180.0f / PI;
const float DEG2RAD = PI / 180.0f;

bool g_active = false;
bool g_wasFocused = false;
NinecraftApp* g_mc = nullptr;

// Tracking -> world mapping: world direction = yawRot(g_worldYaw, tracking direction).
float g_worldYaw = 0.0f;
bool g_mappingReady = false;
Level* g_mappedLevel = nullptr;
V3 g_prevHmd = {0, 0, 0};
float g_standingEyeHeight = 1.62f;
bool g_heightCalibrated = false;
bool g_physicalSneak = false;
V3 g_prevRightGrip = {0, 0, 0};
bool g_hasPrevRightGrip = false;
double g_nextSwingAttack = 0.0;
double g_swingMineHoldUntil = 0.0;
bool g_destroyKeyHeld = false;
float g_lastPosX = 0, g_lastPosY = 0, g_lastPosZ = 0;
bool g_snapLatched = false;
float g_headYawDeg = 0.0f;
float g_bodyYaw = 0.0f;
int g_lastHealth = -1;

// Buttons (previous state for edge detection)
struct Edge {
	bool cur = false, prev = false;
	void set(bool v) {
		prev = cur;
		cur = v;
	}
	bool pressed() const {
		return cur && !prev;
	}
	bool released() const {
		return !cur && prev;
	}
};
Edge e_rTrigger, e_lTrigger, e_rGrip, e_lGrip, e_a, e_b, e_x, e_y, e_menu, e_lStickClick, e_rStickClick;
double g_nextUseRepeat = 0.0;
double g_nextUiScroll = 0.0;
double g_xHoldStart = 0.0;
bool g_xPttHolding = false;

// UI panel
VrRt::UiPlacement g_ui;
bool g_uiPlaced = false;
Screen* g_uiScreen = nullptr;
bool g_hadLevelUi = false;
int g_pointerHand = 1;
bool g_pointerValid = false;
bool g_pointerDown = false;
int g_ptrX = 0, g_ptrY = 0;
bool g_ptrSmoothValid = false;
float g_smoothPtrX = 0.0f, g_smoothPtrY = 0.0f;
int g_ptrDownX = 0, g_ptrDownY = 0;
bool g_ptrDragUnlocked = false;
float g_uiRayLen[2] = {1.8f, 1.8f};
bool g_uiRayHit[2] = {false, false};

struct VrMoveInput : IMoveInput {
	float lx = 0.0f, ly = 0.0f;
	bool jump = false, sneak = false;
	VrMoveInput() {
		strafeInput = forwardInput = 0.0f;
		idkWhatIsThis = jumping = sneaking = flyUpPressed = flyDownPressed = idkWhatIsThis2 = false;
	}
	virtual void tick(Player* player) override {
		float dz = 0.18f;
		float x = std::fabs(lx) < dz ? 0.0f : lx;
		float y = std::fabs(ly) < dz ? 0.0f : ly;
		float s = -x;
		float f = y;
		if(player) {
			// Keep left-stick locomotion head-relative even when player->yaw tracks right-hand bow aim.
			float dyaw = (g_headYawDeg - player->yaw) * DEG2RAD;
			if(std::fabs(dyaw) > 1e-3f) {
				float cd = std::cos(dyaw), sd = std::sin(dyaw);
				float rs = s * cd - f * sd;
				float rf = s * sd + f * cd;
				s = rs;
				f = rf;
			}
		}
		strafeInput = s;
		forwardInput = f;
		jumping = jump;
		sneaking = sneak;
		if(player && player->abilities.flying) {
			flyUpPressed = jump;
			flyDownPressed = sneak;
		} else {
			flyUpPressed = false;
			flyDownPressed = false;
			if(sneaking) {
				strafeInput *= 0.3f;
				forwardInput *= 0.3f;
			}
		}
	}
	virtual void releaseAllKeys() override {
		lx = ly = 0.0f;
		jump = sneak = false;
		strafeInput = forwardInput = 0.0f;
		jumping = sneaking = flyUpPressed = flyDownPressed = false;
	}
};
VrMoveInput* g_moveInput = nullptr;

V3 toV3(const VrRt::Vec3& v) {
	return v3(v.x, v.y, v.z);
}
Q toQ(const VrRt::Quat& q) {
	Q r = {q.x, q.y, q.z, q.w};
	return r;
}

float mcYawOf(V3 dir) {
	return std::atan2(-dir.x, dir.z) * RAD2DEG;
}

double nowS() {
	return getTimeS();
}

void cycleHotbar(Minecraft* mc, int delta) {
	if(!mc->player || !mc->player->inventory) return;
	int maxSlot = mc->gui.getNumSlots() - 1;
	if(maxSlot < 1) maxSlot = 1;
	int s = mc->player->inventory->selectedSlot + delta;
	if(s < 0) s = maxSlot - 1;
	if(s >= maxSlot) s = 0;
	mc->player->inventory->selectSlot(s);
	mc->gui.resetItemNameOverlay();
}

void releaseGameKeys(Minecraft* mc) {
	int kd = mc->options.keyDestroy.keyCode, ku = mc->options.keyUse.keyCode;
	g_swingMineHoldUntil = 0.0;
	g_destroyKeyHeld = false;
	if(Keyboard::_states[kd]) Keyboard::feed((uint8_t)kd, 0);
	if(Keyboard::_states[ku]) Keyboard::feed((uint8_t)ku, 0);
	if(g_moveInput) g_moveInput->releaseAllKeys();
}

// Same game update as Minecraft::update(), minus GameRenderer::render (done per eye / on the UI panel).
void gameUpdateNoRender(Minecraft* mc) {
	Multitouch::commit();
	mc->cmutex->lock();
	if(mc->field_16C && mc->level) {
		float keep = mc->timer.field_8;
		mc->timer.advanceTime();
		mc->timer.field_8 = keep;
	} else {
		mc->timer.advanceTime();
	}
	if(mc->rakNetInstance) mc->rakNetInstance->runEvents(mc->serverSideNetworkHandler);
	for(int32_t i = 0; i < mc->timer.ticks; ++i) {
		mc->tick(i, mc->timer.ticks - 1);
		++mc->field_D10;
	}
	if(mc->level && !mc->field_CF4) mc->level->updateLights();
	if(mc->gameMode) mc->gameMode->render(mc->timer.field_8);
	if(mc->soundEngine) {
		mc->soundEngine->update(mc->player, mc->timer.field_8);
		mc->soundEngine->soundSystem.setListenerAngle(g_headYawDeg);
	}
	mc->cmutex->unlock();
	Mouse::reset2();
	if(mc->mojangConnector) mc->mojangConnector->updateUIThread();
	double r = getTimeS();
	mc->field_D34 = r - mc->timeStartedAtMaybe;
	mc->timeStartedAtMaybe = r;
}

// Controller-ray picking (replaces GameRenderer::pick's head ray).
void vrPick(Minecraft* mc, V3 origin, V3 dir, float* outLen, bool updateSelection = true) {
	*outLen = 4.0f;
	if(!mc->level || !mc->player || !mc->gameMode) return;
	float range = mc->gameMode->getPickRange();
	if(mc->gameMode->isCreativeType() && range < 7.0f) range = 7.0f;
	ItemInstance* sel = mc->player->getSelectedItem();
	bool liquid = sel && sel->isLiquidClipItem();
	Vec3 from(origin.x, origin.y, origin.z);
	Vec3 to(origin.x + dir.x * range, origin.y + dir.y * range, origin.z + dir.z * range);
	HitResult hr = mc->level->clip(from, to, liquid, 0);
	float blockDist = (hr.hitType != 2) ? hr.hitVec.distanceTo(from) : range;

	float minX = std::fmin(from.x, to.x) - 1, minY = std::fmin(from.y, to.y) - 1, minZ = std::fmin(from.z, to.z) - 1;
	float maxX = std::fmax(from.x, to.x) + 1, maxY = std::fmax(from.y, to.y) + 1, maxZ = std::fmax(from.z, to.z) + 1;
	std::vector<Entity*>* ents = mc->level->getEntities(mc->player, AABB(minX, minY, minZ, maxX, maxY, maxZ));
	Entity* best = nullptr;
	float bestDist = blockDist;
	if(ents) {
		for(size_t i = 0; i < ents->size(); ++i) {
			Entity* e = (*ents)[i];
			if(!e || !e->isPickable()) continue;
			if(e == mc->player->ridingAt) continue;
			float r = e->getPickRadius();
			AABB bb(e->boundingBox.minX - r, e->boundingBox.minY - r, e->boundingBox.minZ - r,
					e->boundingBox.maxX + r, e->boundingBox.maxY + r, e->boundingBox.maxZ + r);
			bool inside = from.x > bb.minX && from.x < bb.maxX && from.y > bb.minY && from.y < bb.maxY && from.z > bb.minZ && from.z < bb.maxZ;
			if(inside) {
				best = e;
				bestDist = 0.0f;
				break;
			}
			HitResult eh = bb.clip(from, to);
			if(eh.hitType != 2) {
				float d = from.distanceTo(eh.hitVec);
				if(d < bestDist) {
					bestDist = d;
					best = e;
				}
			}
		}
	}
	if(best && bestDist <= 3.5f) {
		if(updateSelection) mc->selectedObject = HitResult(best);
		*outLen = bestDist;
	} else {
		if(updateSelection) mc->selectedObject = hr;
		*outLen = (hr.hitType != 2) ? blockDist : 4.0f;
	}
}

void placeUiPanel(const VrRt::FrameState& fs) {
	V3 hp = toV3(fs.head.p);
	V3 f = qrot(toQ(fs.head.q), v3(0, 0, -1));
	f.y = 0.0f;
	f = norm(f);
	float dist = 1.25f;
	float alpha = std::atan2(-f.x, -f.z);
	Q q = qyaw(alpha);
	g_ui.mode = VrRt::UiMode::World;
	g_ui.pose.q = {q.x, q.y, q.z, q.w};
	g_ui.pose.p = {hp.x + f.x * dist, hp.y - 0.12f, hp.z + f.z * dist};
	g_ui.width = 1.5f;
	g_ui.height = 1.5f * 720.0f / 1280.0f;
	g_uiPlaced = true;
}

bool panelFacingAway(const VrRt::FrameState& fs) {
	V3 hp = toV3(fs.head.p);
	V3 c = toV3(g_ui.pose.p);
	V3 f = qrot(toQ(fs.head.q), v3(0, 0, -1));
	V3 toPanel = norm(sub(c, hp));
	return dot(norm(f), toPanel) < 0.35f;
}

// Ray vs UI panel -> GUI pixel coordinates and 3D hit distance.
bool pointerRayVsPanel(V3 o, V3 d, const VrRt::FrameState& fs, int* px, int* py, float* outDist) {
	if(outDist) *outDist = 2.0f;
	if(g_ui.mode == VrRt::UiMode::Hidden) return false;
	Q pq = toQ(g_ui.pose.q);
	V3 c = toV3(g_ui.pose.p);
	if(g_ui.mode == VrRt::UiMode::Head && fs.headValid) {
		Q hq = toQ(fs.head.q);
		c = add(toV3(fs.head.p), qrot(hq, c));
		pq = qmul(hq, pq);
	}
	V3 n = qrot(pq, v3(0, 0, 1));
	float denom = dot(d, n);
	if(std::fabs(denom) < 1e-4f) return false;
	float t = dot(sub(c, o), n) / denom;
	if(t <= 0.02f || t > 8.0f) return false;
	V3 h = add(o, mul(d, t));
	V3 local = qrot(qconj(pq), sub(h, c));
	float u = local.x / g_ui.width + 0.5f;
	float v = 0.5f - local.y / g_ui.height;
	if(u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return false;
	if(outDist) *outDist = t;
	*px = (int)(u * VrRt::uiWidth());
	*py = (int)(v * VrRt::uiHeight());
	return true;
}

bool pointerOnPanel(const VrRt::HandInput& hand, const VrRt::FrameState& fs, int* px, int* py, float* outDist) {
	if(!hand.active) return false;
	V3 o = toV3(hand.aim.p);
	V3 d = norm(qrot(toQ(hand.aim.q), v3(0, 0, -1)));
	return pointerRayVsPanel(o, d, fs, px, py, outDist);
}

void renderHud(Minecraft* mc, float a) {
	Gui& g = mc->gui;
	glDisable(GL_DEPTH_TEST);
	int w = (int)((float)mc->width * Gui::InvGuiScale);
	int h = (int)((float)mc->height * Gui::InvGuiScale);
	g.zLayer = -90.0f;
	glColor4f(1, 1, 1, 1);
	if(mc->gameMode && mc->gameMode->canHurtPlayer()) {
		mc->texturesPtr->loadAndBindTexture("gui/icons.png");
		Tesselator::instance.beginOverride();
		Tesselator::instance.colorABGR(-1);
		g.renderHearts();
		g.renderBubbles();
		Tesselator::instance.endOverrideAndDraw();
	}
	if(mc->player && mc->player->getSleepTimer() > 0) {
		g.renderSleepAnimation(w, h);
	}
	g.renderToolBar(a, 1.0f);
	if(g.tipTimeLeft > 0.0f) {
		float fade = g.tipTimeLeft / 20.0f;
		if(fade > 1.0f) fade = 1.0f;
		int32_t col = Color4(1.0f, 1.0f, 1.0f, fade * 0.85f).toARGB();
		mc->font->drawShadow(g.tipMessage, (float)w * 0.5f - (float)g.tipMessageLength * 0.5f, (float)h * 0.5f + 20.0f, col);
	}
	g.renderChatMessages(w, h, 10u, g.field_A94, mc->font);
	g.renderOnSelectItemNameText(w, mc->font, h - 19);
}

void drawPointerDot(Minecraft* mc, int px, int py, bool down) {
	(void)mc;
	float gx = px * Gui::InvGuiScale, gy = py * Gui::InvGuiScale;
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	float arm = down ? 4.2f : 5.5f;
	float th = 1.1f;
	float core = down ? 2.6f : 2.0f;
	glBegin(GL_QUADS);
	// Crisp dark pixel outline (crosshair + center)
	glColor4f(0.0f, 0.0f, 0.0f, 0.92f);
	glVertex3f(gx - arm - 0.8f, gy - th - 0.8f, 0);
	glVertex3f(gx + arm + 0.8f, gy - th - 0.8f, 0);
	glVertex3f(gx + arm + 0.8f, gy + th + 0.8f, 0);
	glVertex3f(gx - arm - 0.8f, gy + th + 0.8f, 0);
	glVertex3f(gx - th - 0.8f, gy - arm - 0.8f, 0);
	glVertex3f(gx + th + 0.8f, gy - arm - 0.8f, 0);
	glVertex3f(gx + th + 0.8f, gy + arm + 0.8f, 0);
	glVertex3f(gx - th - 0.8f, gy + arm + 0.8f, 0);
	// Bright MCPE emerald/white inner crosshair
	if(down) glColor4f(0.35f, 1.0f, 0.50f, 1.0f);
	else glColor4f(0.75f, 1.0f, 0.88f, 1.0f);
	glVertex3f(gx - arm, gy - th * 0.65f, 0);
	glVertex3f(gx + arm, gy - th * 0.65f, 0);
	glVertex3f(gx + arm, gy + th * 0.65f, 0);
	glVertex3f(gx - arm, gy + th * 0.65f, 0);
	glVertex3f(gx - th * 0.65f, gy - arm, 0);
	glVertex3f(gx + th * 0.65f, gy - arm, 0);
	glVertex3f(gx + th * 0.65f, gy + arm, 0);
	glVertex3f(gx - th * 0.65f, gy + arm, 0);
	// Bright center square
	if(down) glColor4f(0.45f, 1.0f, 0.55f, 1.0f);
	else glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glVertex3f(gx - core, gy - core, 0);
	glVertex3f(gx + core, gy - core, 0);
	glVertex3f(gx + core, gy + core, 0);
	glVertex3f(gx - core, gy + core, 0);
	glEnd();
	glColor4f(1, 1, 1, 1);
	glEnable(GL_TEXTURE_2D);
}

static V3 crossV3(V3 a, V3 b) {
	return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

// Shaded solid untextured box (alpha = 1.0) for the 3D voxel Quest Touch Plus controller & buttons.
static void drawShadedBox(float cx, float cy, float cz, float hx, float hy, float hz, float r, float g, float b) {
	float x0 = cx - hx, x1 = cx + hx;
	float y0 = cy - hy, y1 = cy + hy;
	float z0 = cz - hz, z1 = cz + hz;
	glBegin(GL_QUADS);
	// Top (+Y) - brightest
	glColor4f(r * 1.12f > 1.0f ? 1.0f : r * 1.12f, g * 1.12f > 1.0f ? 1.0f : g * 1.12f, b * 1.12f > 1.0f ? 1.0f : b * 1.12f, 1.0f);
	glVertex3f(x0, y1, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y1, z1); glVertex3f(x0, y1, z1);
	// Bottom (-Y) - darkest
	glColor4f(r * 0.58f, g * 0.58f, b * 0.58f, 1.0f);
	glVertex3f(x0, y0, z1); glVertex3f(x1, y0, z1); glVertex3f(x1, y0, z0); glVertex3f(x0, y0, z0);
	// Front (-Z)
	glColor4f(r * 0.92f, g * 0.92f, b * 0.92f, 1.0f);
	glVertex3f(x0, y1, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y0, z0); glVertex3f(x0, y0, z0);
	// Back (+Z)
	glColor4f(r * 0.86f, g * 0.86f, b * 0.86f, 1.0f);
	glVertex3f(x1, y1, z1); glVertex3f(x0, y1, z1); glVertex3f(x0, y0, z1); glVertex3f(x1, y0, z1);
	// Left (-X)
	glColor4f(r * 0.74f, g * 0.74f, b * 0.74f, 1.0f);
	glVertex3f(x0, y1, z1); glVertex3f(x0, y1, z0); glVertex3f(x0, y0, z0); glVertex3f(x0, y0, z1);
	// Right (+X)
	glColor4f(r * 0.78f, g * 0.78f, b * 0.78f, 1.0f);
	glVertex3f(x1, y1, z0); glVertex3f(x1, y1, z1); glVertex3f(x1, y0, z1); glVertex3f(x1, y0, z0);
	glEnd();
}

static void draw3DControllerModel(const VrRt::HandInput& hi, int handIdx, bool isActivePointer) {
	float m[16];
	fromQT(m, toQ(hi.grip.q), toV3(hi.grip.p));
	glPushMatrix();
	glMultMatrixf(m);

	float sign = (handIdx == 1) ? 1.0f : -1.0f; // +1 right hand, -1 left hand
	float bodyR = isActivePointer ? 0.24f : 0.19f;
	float bodyG = isActivePointer ? 0.27f : 0.21f;
	float bodyB = isActivePointer ? 0.32f : 0.25f;

	// Ergonomic tilted handle
	glPushMatrix();
	glTranslatef(0.0f, -0.032f, 0.028f);
	glRotatef(-24.0f, 1.0f, 0.0f, 0.0f);
	drawShadedBox(0.0f, 0.0f, 0.0f, 0.017f, 0.052f, 0.019f, bodyR, bodyG, bodyB);
	// Side Grip button (inner side of handle, squeezes inward & glows cyan)
	float sq = hi.squeeze;
	float gripShift = sq * 0.0035f;
	drawShadedBox(-sign * (0.0175f - gripShift), 0.006f, -0.002f, 0.0035f, 0.022f, 0.010f,
				  0.25f + 0.20f * sq, 0.45f + 0.50f * sq, 0.62f + 0.38f * sq);
	glPopMatrix();

	// Top circular/voxel face deck
	drawShadedBox(0.0f, 0.008f, -0.014f, 0.027f, 0.008f, 0.028f, 0.15f, 0.17f, 0.20f);
	// Active pointer accent trim along front nose
	if(isActivePointer) {
		drawShadedBox(0.0f, 0.010f, -0.043f, 0.018f, 0.003f, 0.003f, 0.30f, 0.95f, 0.62f);
	}

	// Front Index Trigger (underneath deck, rotates inward & glows emerald when pulled)
	float tr = hi.trigger;
	glPushMatrix();
	glTranslatef(0.0f, -0.006f, -0.030f);
	glRotatef(tr * 24.0f, 1.0f, 0.0f, 0.0f);
	drawShadedBox(0.0f, -0.010f, 0.0f, 0.009f, 0.013f, 0.006f,
				  0.28f + 0.10f * tr, 0.58f + 0.42f * tr, 0.45f + 0.20f * tr);
	glPopMatrix();

	// 3D Thumbstick (outer half of deck, tilts live with stickX/stickY)
	bool stickMoved = (std::fabs(hi.stickX) > 0.18f || std::fabs(hi.stickY) > 0.18f || hi.stickClick);
	glPushMatrix();
	glTranslatef(sign * 0.011f, 0.016f, -0.016f);
	glRotatef(-hi.stickY * 22.0f, 1.0f, 0.0f, 0.0f);
	glRotatef(-hi.stickX * 22.0f, 0.0f, 0.0f, 1.0f);
	drawShadedBox(0.0f, 0.006f, 0.0f, 0.0035f, 0.006f, 0.0035f, 0.35f, 0.38f, 0.42f);
	drawShadedBox(0.0f, 0.012f - (hi.stickClick ? 0.002f : 0.0f), 0.0f, 0.0085f, 0.0025f, 0.0085f,
				  stickMoved ? 0.95f : 0.32f, stickMoved ? 0.85f : 0.35f, stickMoved ? 0.30f : 0.40f);
	glPopMatrix();

	// Primary button (A on Right / X on Left — emerald highlight, confirms/clicks UI!)
	float pDown = hi.primary ? 0.0025f : 0.0f;
	drawShadedBox(-sign * 0.010f, 0.018f - pDown, -0.005f, 0.0052f, 0.0030f, 0.0052f,
				  hi.primary ? 0.35f : 0.26f, hi.primary ? 1.0f : 0.78f, hi.primary ? 0.52f : 0.42f);

	// Secondary button (B on Right / Y on Left — warmcoral/amber highlight, Back!)
	float sDown = hi.secondary ? 0.0025f : 0.0f;
	drawShadedBox(-sign * 0.013f, 0.018f - sDown, -0.020f, 0.0052f, 0.0030f, 0.0052f,
				  hi.secondary ? 1.0f : 0.82f, hi.secondary ? 0.55f : 0.42f, hi.secondary ? 0.35f : 0.32f);

	// Menu button on Left controller
	if(handIdx == 0) {
		float mDown = hi.menu ? 0.002f : 0.0f;
		drawShadedBox(0.002f, 0.017f - mDown, 0.004f, 0.0038f, 0.0022f, 0.0038f,
					  hi.menu ? 0.95f : 0.50f, hi.menu ? 0.95f : 0.52f, hi.menu ? 0.95f : 0.56f);
	}

	glPopMatrix();
}

static void draw3DLaserBeam(V3 o, V3 d, float len, float r, float g, float b, float halfW, bool hitDot) {
	V3 t = add(o, mul(d, len));
	V3 upRef = (std::fabs(d.y) < 0.9f) ? v3(0.0f, 1.0f, 0.0f) : v3(1.0f, 0.0f, 0.0f);
	V3 s1 = mul(norm(crossV3(d, upRef)), halfW);
	V3 s2 = mul(norm(crossV3(d, s1)), halfW);
	glBegin(GL_QUADS);
	for(int pass = 0; pass < 2; ++pass) {
		V3 s = (pass == 0) ? s1 : s2;
		V3 ts = mul(s, 0.7f);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glVertex3f(o.x - s.x, o.y - s.y, o.z - s.z);
		glVertex3f(o.x + s.x, o.y + s.y, o.z + s.z);
		glColor4f(r, g, b, 1.0f);
		glVertex3f(t.x + ts.x, t.y + ts.y, t.z + ts.z);
		glVertex3f(t.x - ts.x, t.y - ts.y, t.z - ts.z);
	}
	if(hitDot) {
		V3 hs1 = mul(s1, 3.0f);
		V3 hs2 = mul(s2, 3.0f);
		V3 hc = sub(t, mul(d, 0.004f));
		glColor4f(r, g, b, 1.0f);
		glVertex3f(hc.x - hs1.x - hs2.x, hc.y - hs1.y - hs2.y, hc.z - hs1.z - hs2.z);
		glVertex3f(hc.x + hs1.x - hs2.x, hc.y + hs1.y - hs2.y, hc.z + hs1.z - hs2.z);
		glVertex3f(hc.x + hs1.x + hs2.x, hc.y + hs1.y + hs2.y, hc.z + hs1.z + hs2.z);
		glVertex3f(hc.x - hs1.x + hs2.x, hc.y - hs1.y + hs2.y, hc.z - hs1.z + hs2.z);
	}
	glEnd();
}

static void draw3DBillboardText(Minecraft* mc, V3 pos, V3 eyePos, float scale, const std::string& line1, uint32_t col1, const std::string& line2, uint32_t col2) {
	if(!mc || !mc->font) return;
	float w1 = line1.empty() ? 0.0f : (float)mc->font->width(line1);
	float w2 = line2.empty() ? 0.0f : (float)mc->font->width(line2);
	float maxW = (w1 > w2) ? w1 : w2;
	if(maxW <= 0.0f) return;

	V3 toEye = sub(eyePos, pos);
	float yawRad = std::atan2(toEye.x, toEye.z);
	Q bq = qyaw(yawRad);
	float bm[16];
	fromQT(bm, bq, pos);
	glPushMatrix();
	glMultMatrixf(bm);
	glScalef(scale, -scale, scale);

	// Crisp MCPE dark tooltip backing card (alpha = 1.0, glDepthMask = FALSE so shadow + text never Z-fight)
	float halfW = maxW * 0.5f + 4.5f;
	float topY = line1.empty() ? -2.0f : -12.5f;
	float botY = line2.empty() ? 0.5f : 11.5f;
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_ALPHA_TEST);
	glBegin(GL_QUADS);
	glColor4f(0.24f, 0.32f, 0.44f, 1.0f);
	glVertex3f(-halfW - 1.0f, topY - 1.0f, 0.0f);
	glVertex3f( halfW + 1.0f, topY - 1.0f, 0.0f);
	glVertex3f( halfW + 1.0f, botY + 1.0f, 0.0f);
	glVertex3f(-halfW - 1.0f, botY + 1.0f, 0.0f);
	glColor4f(0.07f, 0.08f, 0.12f, 1.0f);
	glVertex3f(-halfW, topY, 0.0f);
	glVertex3f( halfW, topY, 0.0f);
	glVertex3f( halfW, botY, 0.0f);
	glVertex3f(-halfW, botY, 0.0f);
	glEnd();

	glEnable(GL_TEXTURE_2D);
	glEnable(GL_ALPHA_TEST);
	glAlphaFunc(GL_GREATER, 0.12f);
	if(!line1.empty()) {
		mc->font->drawShadow(line1, -w1 * 0.5f, -10.0f, col1);
	}
	if(!line2.empty()) {
		mc->font->drawShadow(line2, -w2 * 0.5f, 1.0f, col2);
	}
	glPopMatrix();
}

// Renders the 3D menu environment, UI depth/alpha window, 3D Quest controllers + live button highlights,
// 3D volumetric laser rays, and floating button callouts in OpenXR tracking space.
static void renderUi3DScene(Minecraft* mc, const VrRt::FrameState& fs, int eye, bool inWorld, bool punchUiWindow) {
	float proj[16], trackView[16];
	projectionFov(proj, g_vrRender.tanL[eye], g_vrRender.tanR[eye], g_vrRender.tanU[eye], g_vrRender.tanD[eye], 0.03f, 30.0f);
	V3 eyePos = toV3(fs.eye[eye].p);
	viewFrom(trackView, toQ(fs.eye[eye].q), eyePos);

	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(proj);
	glMatrixMode(GL_MODELVIEW);
	glLoadMatrixf(trackView);

	glDisable(GL_FOG);
	glDisable(GL_LIGHTING);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LEQUAL);
	glDepthRange(0.0, 1.0);
	glEnableClientState(GL_VERTEX_ARRAY);

	if(!inWorld) {
		glClearColor(0.055f, 0.070f, 0.105f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		// Subtle 3D voxel floor platform at y = 0 so the player feels grounded in 3D space
		glDisable(GL_TEXTURE_2D);
		glBegin(GL_QUADS);
		for(int gx = -5; gx < 5; ++gx) {
			for(int gz = -5; gz < 5; ++gz) {
				bool odd = ((gx + gz) & 1) != 0;
				float dist2 = (float)(gx * gx + gz * gz);
				float fade = 1.0f - dist2 / 36.0f;
				if(fade <= 0.05f) continue;
				float base = odd ? 0.125f : 0.102f;
				float c = base * fade + 0.045f * (1.0f - fade);
				glColor4f(c * 0.85f, c * 0.95f, c * 1.25f, 1.0f);
				float x0 = (float)gx * 0.6f, x1 = x0 + 0.585f;
				float z0 = (float)gz * 0.6f, z1 = z0 + 0.585f;
				glVertex3f(x0, 0.0f, z0);
				glVertex3f(x1, 0.0f, z0);
				glVertex3f(x1, 0.0f, z1);
				glVertex3f(x0, 0.0f, z1);
			}
		}
		glEnd();
	} else {
		// Force background alpha = 1.0 over the rendered world before punching the UI window, and reset depth for tracking-space UI.
		glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClear(GL_DEPTH_BUFFER_BIT);
	}

	// Punch an alpha=0 + exact-depth window for the 1920x1080 XrCompositionLayerQuad underneath, framed by a pixel-stone bezel.
	if(punchUiWindow && g_ui.mode == VrRt::UiMode::World) {
		float pm[16];
		fromQT(pm, toQ(g_ui.pose.q), toV3(g_ui.pose.p));
		float hw = g_ui.width * 0.5f, hh = g_ui.height * 0.5f;
		float bw = hw + 0.020f, bh = hh + 0.020f;
		glDisable(GL_TEXTURE_2D);
		glDisable(GL_BLEND);
		glPushMatrix();
		glMultMatrixf(pm);
		// Outer stone bezel just behind panel plane
		glDepthFunc(GL_LEQUAL);
		glBegin(GL_QUADS);
		glColor4f(0.22f, 0.23f, 0.26f, 1.0f);
		glVertex3f(-bw, -bh, -0.003f);
		glVertex3f( bw, -bh, -0.003f);
		glVertex3f( bw,  bh, -0.003f);
		glVertex3f(-bw,  bh, -0.003f);
		glEnd();
		// Transparent punch-out window writing exact panel depth into Z-buffer so 3D controllers & lasers in front are never occluded!
		glDepthFunc(GL_ALWAYS);
		glBegin(GL_QUADS);
		glColor4f(0.0f, 0.0f, 0.0f, 0.0f);
		glVertex3f(-hw, -hh, 0.0f);
		glVertex3f( hw, -hh, 0.0f);
		glVertex3f( hw,  hh, 0.0f);
		glVertex3f(-hw,  hh, 0.0f);
		glEnd();
		glDepthFunc(GL_LEQUAL);
		glPopMatrix();
	}

	// Draw 3D Controllers & Volumetric Laser Beams
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_BLEND);
	bool anyHandActive = false;
	for(int h = 0; h < 2; ++h) {
		const VrRt::HandInput& hi = fs.hand[h];
		if(!hi.active) continue;
		anyHandActive = true;
		bool isPtr = (h == g_pointerHand);
		draw3DControllerModel(hi, h, isPtr);

		V3 ao = toV3(hi.aim.p);
		V3 ad = norm(qrot(toQ(hi.aim.q), v3(0, 0, -1)));
		if(isPtr) {
			bool hit = g_uiRayHit[h];
			float len = hit ? (g_uiRayLen[h] - 0.003f) : 2.0f;
			if(len < 0.04f) len = 0.04f;
			float lr = g_pointerDown ? 0.30f : (hit ? 0.35f : 0.45f);
			float lg = 1.0f;
			float lb = g_pointerDown ? 0.50f : (hit ? 0.68f : 1.0f);
			draw3DLaserBeam(ao, ad, len, lr, lg, lb, 0.0030f, hit);
		} else {
			draw3DLaserBeam(ao, ad, 0.32f, 0.45f, 0.68f, 0.90f, 0.0018f, false);
		}
	}

	// Crisp cutout 3D pixel-font callouts above controllers + control legend bar below the UI panel
	if(mc && mc->font) {
		glDisable(GL_BLEND);
		glDepthMask(GL_FALSE); // test against panel/controller Z without shadow-vs-glyph Z-fighting

		for(int h = 0; h < 2; ++h) {
			const VrRt::HandInput& hi = fs.hand[h];
			if(!hi.active) continue;
			V3 labelPos = add(toV3(hi.grip.p), v3(0.0f, 0.078f, 0.0f));
			if(h == g_pointerHand) {
				const char* l1 = (h == 1) ? "[Trigger / A] Click" : "[Trigger / X] Click";
				const char* l2 = (h == 1) ? "[Stick] Scroll  [B] Back" : "[Stick] Scroll  [Y] Back";
				draw3DBillboardText(mc, labelPos, eyePos, 0.0017f, l1, 0xFF7CFF88u, l2, 0xFFE0ECFFu);
			} else {
				const char* l1 = (h == 1) ? "[R-Trigger / A] Switch Hand" : "[L-Trigger / X] Switch Hand";
				draw3DBillboardText(mc, labelPos, eyePos, 0.0014f, "", 0u, l1, 0xFFA8B8CCu);
			}
		}

		if(g_ui.mode == VrRt::UiMode::World) {
			float pm[16];
			fromQT(pm, toQ(g_ui.pose.q), toV3(g_ui.pose.p));
			glPushMatrix();
			glMultMatrixf(pm);
			glTranslatef(0.0f, -g_ui.height * 0.5f - 0.055f, 0.01f);
			glScalef(0.0022f, -0.0022f, 0.0022f);
			std::string bar1 = anyHandActive
				? "VR UI:  [Trigger / A] Click    [Stick] Scroll    [B / Y / Menu] Back    [R-Stick Press] Recenter"
				: "Press [Trigger] or [A] to wake VR controllers  (or raise hands into view)";
			std::string bar2 = inWorld
				? "In-Game:  [R-Trig] Mine  [R-Grip] Place  [A/R-Stick Up] Jump/Fly  [B/R-Stick Down] Sneak/Descend  [Y] Bag  [X] Chat"
				: "";
			float bw1 = (float)mc->font->width(bar1);
			float bw2 = bar2.empty() ? 0.0f : (float)mc->font->width(bar2);
			float bHalf = ((bw1 > bw2 ? bw1 : bw2) * 0.5f) + 6.0f;
			float bBot = inWorld ? 21.5f : 10.5f;
			glDisable(GL_TEXTURE_2D);
			glDisable(GL_ALPHA_TEST);
			glBegin(GL_QUADS);
			glColor4f(0.22f, 0.28f, 0.36f, 1.0f);
			glVertex3f(-bHalf - 1.0f, -3.5f, 0.0f);
			glVertex3f( bHalf + 1.0f, -3.5f, 0.0f);
			glVertex3f( bHalf + 1.0f, bBot + 1.0f, 0.0f);
			glVertex3f(-bHalf - 1.0f, bBot + 1.0f, 0.0f);
			glColor4f(0.07f, 0.08f, 0.11f, 1.0f);
			glVertex3f(-bHalf, -2.5f, 0.0f);
			glVertex3f( bHalf, -2.5f, 0.0f);
			glVertex3f( bHalf, bBot, 0.0f);
			glVertex3f(-bHalf, bBot, 0.0f);
			glEnd();

			glEnable(GL_TEXTURE_2D);
			glEnable(GL_ALPHA_TEST);
			glAlphaFunc(GL_GREATER, 0.12f);
			uint32_t col1 = anyHandActive ? 0xFFE8F4FFu : 0xFFFFE066u;
			mc->font->drawShadow(bar1, -bw1 * 0.5f, 0.0f, col1);
			if(inWorld) {
				mc->font->drawShadow(bar2, -bw2 * 0.5f, 11.0f, 0xFFB8D4ECu);
			}
			glPopMatrix();
		}

		glDepthMask(GL_TRUE);
		glDisable(GL_ALPHA_TEST);
	}

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glEnable(GL_CULL_FACE);
}

} // namespace

namespace VrGame {

bool init(android_app* app, EGLDisplay display, EGLConfig config, EGLContext context) {
	g_active = VrRt::create(app, display, config, context);
	if(!g_active) VrRt::destroy();
	return g_active;
}

bool isActive() {
	return g_active;
}

void attachGame(NinecraftApp* mc) {
	g_mc = mc;
	if(!g_moveInput) g_moveInput = new VrMoveInput();
	// VR comfort defaults: no view bobbing, first person, non-touch HUD, hide flat-screen-only options.
	mc->options.viewBobbing = 0;
	mc->options.thirdPerson = 0;
	mc->options.useTouchscreen = 0;
	std::vector<const Options::Option*> vrHidden = {
		&Options::Option::THIRD_PERSON,
		&Options::Option::VIEW_BOBBING,
		&Options::Option::USE_TOUCHSCREEN,
		&Options::Option::USE_TOUCH_JOYPAD,
		&Options::Option::PIXELS_PER_MILLIMETER,
		&Options::Option::INVERT_MOUSE,
		&Options::Option::LEFT_HANDED,
	};
	mc->options.setAdditionalHiddenOptions(vrHidden);
	// Apply device-appropriate VR visual defaults once:
	// - XR2 Gen 2 headsets (Quest 3 / Quest 3S / Pico 4 Ultra): Far (192 blocks)
	// - XR2 Gen 1 headsets (Pico 4 / Pico Neo 3 / Quest 2 / Quest Pro): Normal (128 blocks)
	std::string marker = oldpe_android_data_dir() + "/.vr_ultra_defaults_v2";
	FILE* f = fopen(marker.c_str(), "rb");
	if(!f) {
		mc->options.renderDistance = VrRt::isHighTierDevice() ? 0 : 1; // Far (192) on XR2 Gen 2, Normal (128) on XR2 Gen 1
		mc->options.graphics = 1;       // Fancy leaves, stencil shadows, dynamic lighting
		mc->options.fancySkies = 1;     // 3D clouds, sun/moon phases, stars
		mc->options.animateTextures = 1;// Smooth animated water/lava/fire
		f = fopen(marker.c_str(), "wb");
		if(f) fputs("1\n", f);
	}
	if(f) fclose(f);
	mc->options.save();
}

bool pollEvents() {
	return VrRt::pollEvents();
}

bool shouldRender() {
	return g_active && VrRt::isSessionRunning();
}

void onPause() {
	if(g_mc) releaseGameKeys(g_mc);
}

void onResume() {
}

void shutdown() {
	VrRt::destroy();
	g_active = false;
}

static void updateTracking(Minecraft* mc, const VrRt::FrameState& fs) {
	LocalPlayer* p = mc->player;
	bool inWorld = mc->level && p && mc->isLevelGenerated();
	V3 hmd = toV3(fs.head.p);
	Q hq = toQ(fs.head.q);
	V3 trackFwd = qrot(hq, v3(0, 0, -1));

	if(!g_heightCalibrated && hmd.y > 0.45f) {
		g_standingEyeHeight = hmd.y < 0.85f ? 0.85f : (hmd.y > 2.10f ? 2.10f : hmd.y);
		g_heightCalibrated = true;
		VLOG("calibrated eye height %.2f m", g_standingEyeHeight);
	}

	if(!inWorld) {
		g_mappingReady = false;
		g_mappedLevel = nullptr;
		g_prevHmd = hmd;
		g_physicalSneak = false;
		g_vrRender.sneaking = false;
		return;
	}
	if(!g_mappingReady || g_mappedLevel != mc->level) {
		V3 flat = norm(v3(trackFwd.x, 0, trackFwd.z));
		float phiTrack = std::atan2(-flat.x, flat.z);
		g_worldYaw = phiTrack - p->yaw * DEG2RAD;
		if(hmd.y > 0.45f) {
			g_standingEyeHeight = hmd.y < 0.85f ? 0.85f : (hmd.y > 2.10f ? 2.10f : hmd.y);
			g_heightCalibrated = true;
		}
		g_mappingReady = true;
		g_mappedLevel = mc->level;
		g_prevHmd = hmd;
		g_lastPosX = p->posX;
		g_lastPosY = p->posY;
		g_lastPosZ = p->posZ;
		g_bodyYaw = p->yaw;
		mc->gui.showTipMessage("[R-Trig] Mine  [R-Grip] Place  [A/R-Stick] Fly Up/Down  [B] Sneak  [Y] Bag  [X] Chat");
		VLOG("tracking mapped, worldYaw=%.1f eyeH=%.2f", g_worldYaw * RAD2DEG, g_standingEyeHeight);
	}

	// Physical crouch detection with hysteresis so players don't flicker between standing and sneaking.
	float crouchDelta = g_standingEyeHeight - hmd.y;
	if(!g_physicalSneak && crouchDelta > 0.28f) g_physicalSneak = true;
	else if(g_physicalSneak && crouchDelta < 0.20f) g_physicalSneak = false;

	if(p->moveInput != g_moveInput && g_moveInput) p->moveInput = g_moveInput;

	// Snap turn (right stick X) only while playing.
	const VrRt::HandInput& rh = fs.hand[1];
	if(!mc->currentScreen) {
		if(!g_snapLatched && std::fabs(rh.stickX) > 0.7f) {
			g_worldYaw -= (rh.stickX > 0 ? 30.0f : -30.0f) * DEG2RAD;
			g_snapLatched = true;
		} else if(std::fabs(rh.stickX) < 0.3f) {
			g_snapLatched = false;
		}
	}

	// Room-scale walking: move the player by the real head displacement (with collisions).
	// Use Entity::move directly and preserve onGround/ySize/motion/fallDistance because calling
	// LocalPlayer::move(dx, 0, dz) at 90-120 Hz wipes onGround to 0 every frame (breaking jumping,
	// ground traction, step-up, and sneak edge protection) and triggers spurious autojump.
	V3 dHmd = sub(hmd, g_prevHmd);
	g_prevHmd = hmd;
	dHmd.y = 0.0f;
	float dl = len(dHmd);
	bool chunkReady = oldpe_client_is_player_chunk_ready(mc);
	if(!mc->currentScreen && chunkReady && dl > 0.002f && dl < 0.35f && !p->ridingAt && !p->isSleeping() && p->health > 0) {
		V3 w = yawRot(g_worldYaw, dHmd);
		float beforeX = p->posX, beforeY = p->posY, beforeZ = p->posZ;
		bool_t savedOnGround = p->onGround;
		float savedYSize = p->ySize;
		float savedFall = p->fallDistance;
		float savedMx = p->motionX, savedMy = p->motionY, savedMz = p->motionZ;
		p->Entity::move(w.x, 0.0f, w.z);
		p->onGround = savedOnGround;
		p->ySize = savedYSize;
		p->fallDistance = savedFall;
		p->motionX = savedMx;
		p->motionY = savedMy;
		p->motionZ = savedMz;
		float actualDx = p->posX - beforeX;
		float actualDy = p->posY - beforeY;
		float actualDz = p->posZ - beforeZ;
		p->prevPosX += actualDx;
		p->prevPosY += actualDy;
		p->prevPosZ += actualDz;
		p->prevX += actualDx;
		p->prevY += actualDy;
		p->prevZ += actualDz;
	}

	// Head orientation drives look direction & crosshair aiming for mining, placing, combat, and bow/projectiles.
	V3 wf = yawRot(g_worldYaw, trackFwd);
	float headYaw = mcYawOf(wf);
	float fy = wf.y;
	if(fy > 1.0f) fy = 1.0f;
	if(fy < -1.0f) fy = -1.0f;
	float headPitch = -std::asin(fy) * RAD2DEG;
	g_headYawDeg = headYaw;

	p->yaw = headYaw;
	p->prevYaw = headYaw;
	p->pitch = headPitch;
	p->prevPitch = headPitch;
	p->headYaw = headYaw;
	p->prevHeadYaw = headYaw;

	// Body yaw follows the head lazily (first-person torso).
	float diff = headYaw - g_bodyYaw;
	while(diff > 180.0f) diff -= 360.0f;
	while(diff < -180.0f) diff += 360.0f;
	if(std::fabs(diff) > 35.0f) g_bodyYaw += diff - (diff > 0 ? 35.0f : -35.0f);
	float mv = std::fabs(g_moveInput ? g_moveInput->forwardInput : 0.0f) + std::fabs(g_moveInput ? g_moveInput->strafeInput : 0.0f);
	if(mv > 0.1f) g_bodyYaw += diff * 0.15f;
	g_vrRender.bodyYawDeg = g_bodyYaw;

	// Haptic pulse when hurt.
	if(g_lastHealth >= 0 && p->health < g_lastHealth) {
		VrRt::vibrate(0, 0.7f, 0.12f);
		VrRt::vibrate(1, 0.7f, 0.12f);
	}
	g_lastHealth = p->health;
}

static void computeRenderSpace(Minecraft* mc, const VrRt::FrameState& fs) {
	(void)mc;
	V3 hmd = toV3(fs.head.p);
	Q yawQ = qyaw(g_worldYaw);
	float eyeRef = g_heightCalibrated ? g_standingEyeHeight : 1.62f;
	float headDy = hmd.y - eyeRef;
	if(headDy < -0.65f) headDy = -0.65f;
	if(headDy > 0.45f) headDy = 0.45f;
	g_vrRender.headY = headDy;
	g_vrRender.headPos = v3(0.0f, headDy, 0.0f);
	Q headWorldQ = qmul(yawQ, toQ(fs.head.q));
	g_vrRender.headQuat = headWorldQ;
	g_vrRender.headFwd = norm(qrot(headWorldQ, v3(0.0f, 0.0f, -1.0f)));

	for(int e = 0; e < 2; ++e) {
		V3 ep = toV3(fs.eye[e].p);
		V3 off = yawRot(g_worldYaw, v3(ep.x - hmd.x, 0, ep.z - hmd.z));
		float ey = ep.y - eyeRef;
		if(ey < -0.65f) ey = -0.65f;
		if(ey > 0.45f) ey = 0.45f;
		V3 c = v3(off.x, ey, off.z);
		Q q = qmul(yawQ, toQ(fs.eye[e].q));
		g_vrRender.eyePos[e] = c;
		viewFrom(g_vrRender.view[e], q, c);
		g_vrRender.tanL[e] = std::tan(fs.fov[e].left);
		g_vrRender.tanR[e] = std::tan(fs.fov[e].right);
		g_vrRender.tanU[e] = std::tan(fs.fov[e].up);
		g_vrRender.tanD[e] = std::tan(fs.fov[e].down);
	}
	// Build a stereo-union frustum enclosing both canted Quest 3 eye frustums so chunk culling runs once per frame.
	{
		Q qHead = qmul(yawQ, toQ(fs.head.q));
		Q qHeadInv = qconj(qHead);
		V3 headBack = qrot(qHead, v3(0.0f, 0.0f, 0.08f));
		viewFrom(g_vrRender.cullView, qHead, v3(headBack.x, headDy + headBack.y, headBack.z));
		float minTx = -1.2f, maxTx = 1.2f, minTy = -1.2f, maxTy = 1.2f;
		bool hasCorner = false;
		for(int e = 0; e < 2; ++e) {
			Q qEye = qmul(yawQ, toQ(fs.eye[e].q));
			float xs[2] = {g_vrRender.tanL[e], g_vrRender.tanR[e]};
			float ys[2] = {g_vrRender.tanD[e], g_vrRender.tanU[e]};
			for(int ix = 0; ix < 2; ++ix) {
				for(int iy = 0; iy < 2; ++iy) {
					V3 rayHead = qrot(qHeadInv, qrot(qEye, v3(xs[ix], ys[iy], -1.0f)));
					if(rayHead.z < -0.15f) {
						float tx = rayHead.x / (-rayHead.z);
						float ty = rayHead.y / (-rayHead.z);
						if(!hasCorner) {
							minTx = maxTx = tx;
							minTy = maxTy = ty;
							hasCorner = true;
						} else {
							if(tx < minTx) minTx = tx;
							if(tx > maxTx) maxTx = tx;
							if(ty < minTy) minTy = ty;
							if(ty > maxTy) maxTy = ty;
						}
					}
				}
			}
		}
		g_vrRender.cullTanL = minTx - 0.12f;
		g_vrRender.cullTanR = maxTx + 0.12f;
		g_vrRender.cullTanD = minTy - 0.10f;
		g_vrRender.cullTanU = maxTy + 0.10f;
	}
	for(int h = 0; h < 2; ++h) {
		const VrRt::HandInput& hi = fs.hand[h];
		g_vrRender.handActive[h] = hi.active;
		if(!hi.active) continue;
		V3 gp = toV3(hi.grip.p);
		V3 goff = yawRot(g_worldYaw, v3(gp.x - hmd.x, 0, gp.z - hmd.z));
		V3 hpos = v3(goff.x, gp.y - eyeRef, goff.z);
		Q hq = qmul(yawQ, toQ(hi.grip.q));
		g_vrRender.handPos[h] = hpos;
		g_vrRender.handUp[h] = qrot(hq, v3(0, 1, 0));
		fromQT(g_vrRender.handModel[h], hq, hpos);
		V3 ap = toV3(hi.aim.p);
		V3 aoff = yawRot(g_worldYaw, v3(ap.x - hmd.x, 0, ap.z - hmd.z));
		g_vrRender.aimOrigin[h] = v3(aoff.x, ap.y - eyeRef, aoff.z);
		g_vrRender.aimDir[h] = norm(yawRot(g_worldYaw, qrot(toQ(hi.aim.q), v3(0, 0, -1))));
	}
}

static void handleGameplayInput(Minecraft* mc, const VrRt::FrameState& fs) {
	const VrRt::HandInput& L = fs.hand[0];
	const VrRt::HandInput& R = fs.hand[1];
	int kd = mc->options.keyDestroy.keyCode, ku = mc->options.keyUse.keyCode;
	bool isFlying = (mc->player && mc->player->abilities.flying != 0);
	bool sneakNow = R.secondary || g_physicalSneak;
	g_vrRender.sneaking = isFlying ? false : sneakNow;

	if(g_moveInput) {
		g_moveInput->lx = L.stickX;
		g_moveInput->ly = L.stickY;
		g_moveInput->jump = R.primary || R.stickY > 0.60f;
		g_moveInput->sneak = sneakNow || (isFlying && R.stickY < -0.60f);
	}
	if(e_rTrigger.pressed()) {
		VrRt::vibrate(1, 0.25f, 0.03f);
	}

	// Physical right-controller swing -> melee attack on entities, or sustained block mining across swings.
	if(R.active) {
		V3 curGrip = sub(toV3(R.grip.p), toV3(fs.head.p)); // head-relative so walking doesn't trigger swing
		if(g_hasPrevRightGrip && fs.deltaSeconds > 0.002f) {
			float speed = len(sub(curGrip, g_prevRightGrip)) / fs.deltaSeconds;
			if(speed > 2.05f && !e_rTrigger.cur && nowS() >= g_nextSwingAttack) {
				g_nextSwingAttack = nowS() + 0.22;
				VrRt::vibrate(1, 0.45f, 0.04f);
				if(mc->selectedObject.hitType == 0) {
					if(g_destroyKeyHeld && mc->player) mc->player->swing();
					g_swingMineHoldUntil = nowS() + 0.38;
				} else {
					BuildActionIntention act{10};
					mc->handleBuildAction(&act);
				}
			}
		}
		g_prevRightGrip = curGrip;
		g_hasPrevRightGrip = true;
	} else {
		g_hasPrevRightGrip = false;
	}

	bool wantDestroy = e_rTrigger.cur || (nowS() < g_swingMineHoldUntil && mc->selectedObject.hitType == 0);
	if(wantDestroy && !g_destroyKeyHeld) {
		g_destroyKeyHeld = true;
		Keyboard::feed((uint8_t)kd, 1);
	} else if(!wantDestroy && g_destroyKeyHeld) {
		g_destroyKeyHeld = false;
		g_swingMineHoldUntil = 0.0;
		if(Keyboard::_states[kd]) Keyboard::feed((uint8_t)kd, 0);
	}

	if(e_rGrip.pressed()) {
		Keyboard::feed((uint8_t)ku, 1);
		g_nextUseRepeat = nowS() + 0.25;
	} else if(e_rGrip.cur) {
		if(!mc->player->isUsingItem() && nowS() >= g_nextUseRepeat) {
			g_nextUseRepeat = nowS() + 0.22;
			Keyboard::feed((uint8_t)ku, 0);
			Keyboard::feed((uint8_t)ku, 1);
		}
	} else if(e_rGrip.released() && Keyboard::_states[ku]) {
		if(mc->player && mc->player->isUsingItem() && mc->isOnline()) {
			mc->player->sendPosition();
		}
		Keyboard::feed((uint8_t)ku, 0);
	}
	if(e_lTrigger.pressed()) {
		cycleHotbar(mc, 1);
		VrRt::vibrate(0, 0.14f, 0.015f);
	}
	if(e_lGrip.pressed()) {
		cycleHotbar(mc, -1);
		VrRt::vibrate(0, 0.14f, 0.015f);
	}
	// Y opens Inventory (bag); pressing Y again inside Inventory closes it cleanly.
	if(e_y.pressed()) {
		releaseGameKeys(mc);
		mc->screenChooser.setScreen(ScreenId::INVENTORY_SCREEN);
	}
	// X opens Chat on short tap; when VR Voice is in PTT mode, holding X >= 0.25s triggers push-to-talk
	// so every original controller button (including L-Stick item drop) stays 100% functional!
	if(!VrVoice::isPttMode()) {
		g_xPttHolding = false;
		if(e_x.pressed()) {
			releaseGameKeys(mc);
			oldpe_set_next_chat_initial_text("");
			mc->screenChooser.setScreen(CHAT_SCREEN);
		}
	} else {
		if(e_x.pressed()) {
			g_xHoldStart = nowS();
			g_xPttHolding = false;
		} else if(e_x.cur) {
			if(!g_xPttHolding && g_xHoldStart > 0.0 && (nowS() - g_xHoldStart) >= 0.25) {
				g_xPttHolding = true;
				VrRt::vibrate(0, 0.22f, 0.03f);
			}
		} else if(e_x.released()) {
			if(!g_xPttHolding) {
				releaseGameKeys(mc);
				oldpe_set_next_chat_initial_text("");
				mc->screenChooser.setScreen(CHAT_SCREEN);
			}
			g_xPttHolding = false;
			g_xHoldStart = 0.0;
		}
	}
	// L-Stick Click always drops the currently selected hotbar item in Survival mode.
	if(e_lStickClick.pressed()) {
		if(mc->player && mc->player->inventory && !mc->isCreativeMode()) {
			int slot = mc->player->inventory->selectedSlot;
			ItemInstance* sel = mc->player->inventory->getItem(slot);
			if(sel && !sel->isNull() && sel->count > 0) {
				mc->player->inventory->dropSlot(slot, 0, 0);
				if(mc->level) mc->level->playSound(mc->player, "random.pop", 0.35f, 1.0f);
				VrRt::vibrate(0, 0.20f, 0.025f);
			}
		}
	}
	if(e_rStickClick.pressed() && fs.headValid) {
		float hy = fs.head.p.y;
		if(hy > 0.45f) {
			g_standingEyeHeight = hy < 0.85f ? 0.85f : (hy > 2.10f ? 2.10f : hy);
			g_heightCalibrated = true;
		}
		placeUiPanel(fs);
		mc->gui.showTipMessage("VR height & view recentered");
		VrRt::vibrate(1, 0.3f, 0.04f);
	}
	// Left controller Menu button opens the Pause menu.
	if(e_menu.pressed()) {
		releaseGameKeys(mc);
		oldpe_android_back();
	}
}

static void handleUiInput(Minecraft* mc, const VrRt::FrameState& fs) {
	(void)mc;
	// Auto-select whichever hand is active, and switch pointer hand on trigger or primary button (A/X).
	int prevHand = g_pointerHand;
	if(!fs.hand[g_pointerHand].active) {
		if(fs.hand[1].active) g_pointerHand = 1;
		else if(fs.hand[0].active) g_pointerHand = 0;
	}
	if(e_lTrigger.pressed() || e_x.pressed()) g_pointerHand = 0;
	if(e_rTrigger.pressed() || e_a.pressed()) g_pointerHand = 1;
	if(g_pointerHand != prevHand) {
		g_ptrSmoothValid = false;
		if(g_pointerDown) {
			int upX = g_ptrDragUnlocked ? g_ptrX : g_ptrDownX;
			int upY = g_ptrDragUnlocked ? g_ptrY : g_ptrDownY;
			g_pointerDown = false;
			g_ptrDragUnlocked = false;
			oldpe_android_pointer(2, 0, upX, upY);
		}
	}

	g_uiRayHit[0] = g_uiRayHit[1] = false;
	g_uiRayLen[0] = g_uiRayLen[1] = 2.0f;
	int dummyX = 0, dummyY = 0;
	for(int h = 0; h < 2; ++h) {
		if(fs.hand[h].active) {
			g_uiRayHit[h] = pointerOnPanel(fs.hand[h], fs, &dummyX, &dummyY, &g_uiRayLen[h]);
		}
	}

	const VrRt::HandInput& hand = fs.hand[g_pointerHand];
	bool clickCur = (g_pointerHand == 0) ? (e_lTrigger.cur || e_x.cur) : (e_rTrigger.cur || e_a.cur);
	bool clickPressed = (g_pointerHand == 0) ? (e_lTrigger.pressed() || e_x.pressed()) : (e_rTrigger.pressed() || e_a.pressed());

	int rawPx = 0, rawPy = 0;
	bool onPanel = false;
	if(hand.active) {
		onPanel = pointerOnPanel(hand, fs, &rawPx, &rawPy, &g_uiRayLen[g_pointerHand]);
		g_uiRayHit[g_pointerHand] = onPanel;
	} else if(!fs.hand[0].active && !fs.hand[1].active && fs.headValid) {
		// Head-gaze cursor fallback if both controllers are asleep
		V3 ho = toV3(fs.head.p);
		V3 hd = norm(qrot(toQ(fs.head.q), v3(0, 0, -1)));
		onPanel = pointerRayVsPanel(ho, hd, fs, &rawPx, &rawPy, nullptr);
	}
	g_pointerValid = onPanel;
	if(onPanel) {
		// Adaptive wrist-jitter filter: steady on small buttons/keys, snappy on wide hand sweeps.
		if(!g_ptrSmoothValid) {
			g_smoothPtrX = (float)rawPx;
			g_smoothPtrY = (float)rawPy;
			g_ptrSmoothValid = true;
		} else {
			float dist = std::hypot((float)rawPx - g_smoothPtrX, (float)rawPy - g_smoothPtrY);
			float baseAlpha = (dist < 8.0f) ? 0.34f : ((dist > 42.0f) ? 0.88f : (0.34f + (dist - 8.0f) * (0.54f / 34.0f)));
			float dtScale = fs.deltaSeconds * 90.0f;
			if(dtScale < 0.4f) dtScale = 0.4f;
			if(dtScale > 2.0f) dtScale = 2.0f;
			float alpha = 1.0f - std::pow(1.0f - baseAlpha, dtScale);
			g_smoothPtrX += ((float)rawPx - g_smoothPtrX) * alpha;
			g_smoothPtrY += ((float)rawPy - g_smoothPtrY) * alpha;
		}
		int px = (int)(g_smoothPtrX + 0.5f);
		int py = (int)(g_smoothPtrY + 0.5f);
		g_ptrX = px;
		g_ptrY = py;

		if(clickPressed && !g_pointerDown) {
			g_pointerDown = true;
			g_ptrDownX = px;
			g_ptrDownY = py;
			g_ptrDragUnlocked = false;
			VirtualKeyboard::setHover(px, py);
			oldpe_android_pointer(0, 0, px, py);
			if(hand.active) VrRt::vibrate(g_pointerHand, 0.2f, 0.02f);
		} else if(g_pointerDown) {
			// Hold click-down coordinates within a 22px (~3.6 GUI-px) anti-jitter deadzone so trigger-pull
			// wrist twitch never slips off buttons or turns a tap into a ScrollingPane drag.
			if(!g_ptrDragUnlocked && std::hypot((float)(px - g_ptrDownX), (float)(py - g_ptrDownY)) >= 22.0f) {
				g_ptrDragUnlocked = true;
			}
			int effX = g_ptrDragUnlocked ? px : g_ptrDownX;
			int effY = g_ptrDragUnlocked ? py : g_ptrDownY;
			g_ptrX = effX;
			g_ptrY = effY;
			VirtualKeyboard::setHover(effX, effY);
			if(!clickCur) {
				g_pointerDown = false;
				g_ptrDragUnlocked = false;
				oldpe_android_pointer(2, 0, effX, effY);
			} else {
				oldpe_android_pointer(1, 0, effX, effY);
			}
		} else {
			VirtualKeyboard::setHover(px, py);
			oldpe_android_pointer(1, 0, px, py);
		}
	} else {
		g_ptrSmoothValid = false;
		VirtualKeyboard::setHover(-1, -1);
		if(g_pointerDown && !clickCur) {
			int upX = g_ptrDragUnlocked ? g_ptrX : g_ptrDownX;
			int upY = g_ptrDragUnlocked ? g_ptrY : g_ptrDownY;
			g_pointerDown = false;
			g_ptrDragUnlocked = false;
			oldpe_android_pointer(2, 0, upX, upY);
		}
	}
	// Either thumbstick Y scrolls UI lists smoothly
	float sy = (std::fabs(fs.hand[1].stickY) >= std::fabs(fs.hand[0].stickY)) ? fs.hand[1].stickY : fs.hand[0].stickY;
	float asy = std::fabs(sy);
	if(asy > 0.3f) {
		double t = nowS();
		if(t >= g_nextUiScroll) {
			oldpe_android_add_wheel(-sy * 30.0f);
			float normTilt = (asy - 0.3f) / 0.7f;
			if(normTilt > 1.0f) normTilt = 1.0f;
			g_nextUiScroll = t + (0.21 - 0.12 * normTilt);
		}
	} else {
		g_nextUiScroll = 0.0;
	}
	if(e_b.pressed() || e_y.pressed() || e_menu.pressed()) oldpe_android_back();
	if(e_rStickClick.pressed() && fs.headValid) {
		float hy = fs.head.p.y;
		if(hy > 0.45f) {
			g_standingEyeHeight = hy < 0.85f ? 0.85f : (hy > 2.10f ? 2.10f : hy);
			g_heightCalibrated = true;
		}
		placeUiPanel(fs);
	}
}

void frame(NinecraftApp* nmc) {
	Minecraft* mc = (Minecraft*)nmc;
	VrRt::FrameState fs;
	if(!VrRt::beginFrame(fs)) return;

	mc->options.thirdPerson = 0;
	mc->options.viewBobbing = 0;
	mc->options.useTouchscreen = 0;

	const VrRt::HandInput& L = fs.hand[0];
	const VrRt::HandInput& R = fs.hand[1];
	e_rTrigger.set(R.trigger > (e_rTrigger.cur ? 0.22f : 0.42f));
	e_lTrigger.set(L.trigger > (e_lTrigger.cur ? 0.22f : 0.42f));
	e_rGrip.set(R.squeeze > (e_rGrip.cur ? 0.25f : 0.50f));
	e_lGrip.set(L.squeeze > (e_lGrip.cur ? 0.25f : 0.50f));
	e_a.set(R.primary);
	e_b.set(R.secondary);
	e_x.set(L.primary);
	e_y.set(L.secondary);
	e_menu.set(L.menu);
	e_lStickClick.set(L.stickClick);
	e_rStickClick.set(R.stickClick);

	bool focused = VrRt::isFocused();
	bool inWorld = mc->level && mc->player && mc->isLevelGenerated();
	bool uiMode = mc->currentScreen != nullptr || !inWorld || VirtualKeyboard::isVisible();

	if(fs.headValid) updateTracking(mc, fs);
	computeRenderSpace(mc, fs);
	if(uiMode) {
		g_xPttHolding = false;
		g_xHoldStart = 0.0;
	}
	VrVoice::tick(mc, !uiMode && g_xPttHolding);

	WebOverlayUI::tickFps();
	{
		int rxBps = 0, txBps = 0;
		WebOverlayUI::getHudStats(&g_vrRender.hudFps, &g_vrRender.hudNetConnected, &g_vrRender.hudPingMs, &rxBps, &txBps);
		g_vrRender.hudNetBps = rxBps + txBps;
	}

	// UI panel is ONLY shown in menu / login / inventory / chat / virtual keyboard mode (with laser pointer).
	// During normal gameplay, hide the floating rectangle completely — HUD is rendered pure-transparent on the
	// left hand (chat + hotbar) & right hand (hearts/armor/oxygen + FPS + network ping), with a head-gaze crosshair.
	if(uiMode) {
		Screen* cur = mc->currentScreen.get();
		bool newContext = !g_uiPlaced || g_ui.mode != VrRt::UiMode::World || (cur != g_uiScreen && panelFacingAway(fs));
		if(newContext && fs.headValid) {
			placeUiPanel(fs);
		} else if(!g_uiPlaced && g_ui.mode == VrRt::UiMode::Hidden) {
			g_ui.mode = VrRt::UiMode::Head;
			g_ui.pose.q = {0.0f, 0.0f, 0.0f, 1.0f};
			g_ui.pose.p = {0.0f, -0.05f, -1.25f};
			g_ui.width = 1.5f;
			g_ui.height = 1.5f * 720.0f / 1280.0f;
		}
		g_uiScreen = cur;
	} else {
		g_uiScreen = nullptr;
		g_ui.mode = VrRt::UiMode::Hidden;
		g_ptrSmoothValid = false;
		VirtualKeyboard::setHover(-1, -1);
		if(g_pointerDown) {
			int upX = g_ptrDragUnlocked ? g_ptrX : g_ptrDownX;
			int upY = g_ptrDragUnlocked ? g_ptrY : g_ptrDownY;
			g_pointerDown = false;
			g_ptrDragUnlocked = false;
			oldpe_android_pointer(2, 0, upX, upY);
		}
	}

	// Head-gaze center crosshair picking during normal gameplay (laser is reserved for UI/keyboard screens).
	g_vrRender.showLaser[0] = g_vrRender.showLaser[1] = false;
	g_vrRender.showCrosshair = false;
	g_vrRender.crosshairHit = false;
	g_vrRender.inGameHud = (inWorld && !uiMode && !mc->options.hideGUI);
	if(inWorld && !uiMode && fs.headValid) {
		V3 wf = g_vrRender.headFwd;
		V3 world = v3(mc->player->posX + g_vrRender.headPos.x,
					  mc->player->posY + g_vrRender.headPos.y,
					  mc->player->posZ + g_vrRender.headPos.z);
		float l = 4.0f;
		vrPick(mc, world, wf, &l);
		mc->player->field_174 = Vec3(wf.x, wf.y, wf.z);
		g_vrRender.showCrosshair = !mc->options.hideGUI;
		bool hit = (mc->selectedObject.hitType != 2);
		g_vrRender.crosshairHit = hit;
		float cd = hit ? (l - 0.04f) : 2.8f;
		if(cd < 0.70f) cd = 0.70f;
		if(cd > 5.5f) cd = 5.5f;
		g_vrRender.crosshairDist = cd;
	}

	if(focused && g_wasFocused) {
		if(uiMode) {
			if(inWorld) releaseGameKeys(mc);
			handleUiInput(mc, fs);
		} else if(inWorld) {
			handleGameplayInput(mc, fs);
		}
	} else if(!focused) {
		if(inWorld) releaseGameKeys(mc);
		if(g_pointerDown) {
			int upX = g_ptrDragUnlocked ? g_ptrX : g_ptrDownX;
			int upY = g_ptrDragUnlocked ? g_ptrY : g_ptrDownY;
			g_pointerDown = false;
			g_ptrDragUnlocked = false;
			oldpe_android_pointer(2, 0, upX, upY);
		}
	}
	g_wasFocused = focused;

	oldpe_android_frame_begin();
	gameUpdateNoRender(mc);
	inWorld = mc->level && mc->player && mc->isLevelGenerated();
	if(inWorld) oldpe_unstuck_player_if_embedded(mc);
	g_vrRender.inGameHud = (inWorld && !uiMode && !mc->options.hideGUI);
	float a = mc->timer.field_8;
	if(inWorld && !uiMode && fs.shouldRender && fs.headValid) {
		LocalPlayer* p = mc->player;
		V3 renderWorld = v3(
			p->prevPosX + (p->posX - p->prevPosX) * a + g_vrRender.headPos.x,
			p->prevPosY + (p->posY - p->prevPosY) * a + g_vrRender.headPos.y,
			p->prevPosZ + (p->posZ - p->prevPosZ) * a + g_vrRender.headPos.z);
		float l = 4.0f;
		vrPick(mc, renderWorld, g_vrRender.headFwd, &l, !g_destroyKeyHeld);
		bool hit = (mc->selectedObject.hitType != 2);
		g_vrRender.showCrosshair = !mc->options.hideGUI;
		g_vrRender.crosshairHit = hit;
		float cd = hit ? (l - 0.04f) : 2.8f;
		if(cd < 0.70f) cd = 0.70f;
		if(cd > 5.5f) cd = 5.5f;
		g_vrRender.crosshairDist = cd;
	}

	bool uiRendered = false;
	bool uiUnderProjection = (uiMode && g_ui.mode == VrRt::UiMode::World);
	if(fs.shouldRender) {
		GameRenderer* gr = mc->gameRenderer;
		for(int e = 0; e < 2; ++e) {
			uint32_t fbo = 0;
			int w = 0, h = 0;
			if(!VrRt::acquireEye(e, &fbo, &w, &h)) continue;
			g_vrRender.eyePass = true;
			g_vrRender.eye = e;
			g_vrRender.vpW = w;
			g_vrRender.vpH = h;
			// Normalize full 3D GL state before EACH eye so 2D screens (Chest/Workbench/Furnace/UI)
			// that disable GL_DEPTH_TEST or alter cull/color/array states can never corrupt the left eye.
			glDisable(GL_SCISSOR_TEST);
			glViewport(0, 0, w, h);
			glEnable(GL_DEPTH_TEST);
			glDepthMask(GL_TRUE);
			glDepthFunc(GL_LEQUAL);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glEnable(GL_CULL_FACE);
			glCullFace(GL_BACK);
			glDisable(GL_LIGHTING);
			glDisable(GL_ALPHA_TEST);
			glEnable(GL_TEXTURE_2D);
			glEnableClientState(GL_VERTEX_ARRAY);
			glDisableClientState(GL_COLOR_ARRAY);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			glDisableClientState(GL_NORMAL_ARRAY);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			// Spherical radial fog (GL_FOG_DISTANCE_MODE_NV = GL_EYE_RADIAL_NV) so clouds & terrain fog
			// never change opacity/brightness as the headset rotates or across canted left/right lenses.
			glFogi(0x855Au, 0x855Bu);
			if(inWorld && gr) {
				if(!mc->viewEntity) mc->viewEntity = mc->player;
				bool belowClouds = mc->options.fancySkies && mc->level && mc->level->dimensionPtr &&
								   ((mc->level->dimensionPtr->getCloudHeight() - mc->player->posY) + 0.33f > 1.0f);
				glDepthRange(0.0, belowClouds ? 0.7 : 1.0);
				gr->enableScissorTest = 0;
				gr->renderLevel(a);
			} else {
				glDepthRange(0.0, 1.0);
			}
			if(uiMode) {
				renderUi3DScene(mc, fs, e, inWorld, uiUnderProjection);
			} else if(!inWorld) {
				glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			}
			g_vrRender.eyePass = false;
			glDisable(GL_SCISSOR_TEST);
			VrRt::releaseEye(e);
		}

		uint32_t ufbo = 0;
		int uw = 0, uh = 0;
		if(g_ui.mode != VrRt::UiMode::Hidden && VrRt::acquireUi(&ufbo, &uw, &uh)) {
			glDisable(GL_SCISSOR_TEST);
			glViewport(0, 0, uw, uh);
			glDepthRange(0.0, 1.0);
			glEnableClientState(GL_VERTEX_ARRAY);
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			bool opaque = uiMode;
			glClearColor(opaque ? 0.05f : 0.0f, opaque ? 0.05f : 0.0f, opaque ? 0.06f : 0.0f, opaque ? 1.0f : 0.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			int mx = (int)(g_ptrX * Gui::InvGuiScale), my = (int)(g_ptrY * Gui::InvGuiScale);
			if(!g_pointerValid) mx = my = -9999;
			if(gr) {
				if(inWorld && !mc->options.hideGUI) {
					gr->setupGuiScreen(0);
					if(mc->currentScreen) mc->gui.render(a, 1, mx, my);
					else renderHud(mc, a);
				} else {
					gr->setupGuiScreen(1);
				}
				glDisable(GL_DEPTH_TEST);
				if(mc->currentScreen) mc->currentScreen->render(mx, my, a);
				oldpe_android_render_overlays();
				if(uiMode && g_pointerValid) {
					gr->setupGuiScreen(1);
					drawPointerDot(mc, g_ptrX, g_ptrY, g_pointerDown);
				}
			}
			// Restore 3D defaults after 2D UI pass.
			glEnable(GL_DEPTH_TEST);
			glDepthMask(GL_TRUE);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
			glDisable(GL_SCISSOR_TEST);
			VrRt::releaseUi();
			uiRendered = true;
		}
		VrRt::bindDefaultFramebuffer();
	}
	VrRt::endFrame(fs, g_ui, uiRendered, uiUnderProjection);
	oldpe_android_frame_end();
}

} // namespace VrGame
