#include "WebOverlayUI.hpp"

#include <NinecraftApp.hpp>
#include <Minecraft.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/gamemode/GameMode.hpp>
#include <level/Level.hpp>
#include <gui/Gui.hpp>
#include <gui/Screen.hpp>
#include <gui/NinePatchFactory.hpp>
#include <gui/NinePatchLayer.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <rendering/states/DisableState.hpp>
#include <sound/SoundEngine.hpp>
#include <util/IntRectangle.hpp>
#include <unigl.hpp>

#include <emscripten.h>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

extern bool oldpe_is_pointer_locked();
extern bool oldpe_get_virtual_cursor(float* outX, float* outY);
extern void oldpe_jukebox_stop_all();

namespace WebOverlayUI {

namespace {

struct RectF {
	float x, y, w, h;
	RectF() : x(0), y(0), w(0), h(0) {}
	RectF(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
	bool contains(float px, float py) const {
		return px >= x && px <= x + w && py >= y && py <= y + h;
	}
};

static bool s_showFps = true;
static bool s_showNet = true;
static bool s_isFullscreen = false;
static bool s_pausePressed = false;
static bool s_fsPressed = false;
static bool s_backPressed = false;
static bool s_chatSendPressed = false;
static bool s_chatBackPressed = false;
static bool s_updateBadgePressed = false;
static RectF s_updateBadgeRect;

// Client update notification state (guarded by s_updateMutex because VR VrUpdater writes from a worker thread)
static std::mutex s_updateMutex;
static bool s_updateAvailable = false;
static bool s_updateDataChanged = false;
static bool s_updatePromptShown = false;
static bool s_updatePromptActive = false;
static std::string s_currentVersion = "37";
static std::string s_latestVersion = "";

// Live network stats pushed from JS WebSocket bridge
static bool s_netConnected = false;
static int s_netPingMs = -1;
static int s_netRxBps = 0;
static int s_netTxBps = 0;

// FPS counter updated every 500ms via emscripten_get_now()
static int s_fpsFrames = 0;
static double s_fpsLastMs = 0.0;
static int s_fpsValue = 60;
static char s_fpsText[24] = "60 FPS";
static float s_portalOverlayAlpha = 0.0f;
static bool s_wasInPortal = false;
static double s_lastPortalTriggerMs = 0.0;
static double s_regenUntilMs = 0.0;
static double s_fireShieldUntilMs = 0.0;
static std::string s_nowPlayingText;
static double s_nowPlayingUntilMs = 0.0;

// Cached native MCPE NinePatchLayer for mobile-only Pause '||' button
static NinePatchLayer* s_trigNormal = nullptr;
static NinePatchLayer* s_trigPressed = nullptr;
static int s_voiceUiState = 0;

// Optional synchronous user-gesture hotspots for Fullscreen, PauseScreen "Back to game", & ChatScreen Send/Back
static Screen* s_fsHotspotOwner = nullptr;
static RectF s_fsHotspotRect;
static Screen* s_backHotspotOwner = nullptr;
static RectF s_backHotspotRect;
static Screen* s_chatHotspotOwner = nullptr;
static RectF s_chatSendRect;
static RectF s_chatBackRect;

struct Layout {
	float guiW = 320.0f;
	float guiH = 240.0f;
	bool inWorld = false;
	bool showHud = false;
	bool showMobilePause = false;
	float chatLeftGui = 300.0f;
	float chatTopGui = 2.0f;
	float chatSizeGui = 18.0f;
	RectF mobilePause;
	RectF mobileVoice;
};

static void ensurePatches(NinecraftApp* mc) {
	if(s_trigNormal || !mc || !mc->texturesPtr) return;
	NinePatchFactory npf(mc->texturesPtr, "gui/spritesheet.png");
	s_trigNormal = npf.createSymmetrical(IntRectangle(8, 32, 8, 8), 2, 2, 18.0f, 18.0f);
	s_trigPressed = npf.createSymmetrical(IntRectangle(0, 32, 8, 8), 2, 2, 18.0f, 18.0f);
}

static Layout computeLayout(NinecraftApp* mc) {
	Layout L;
	if(!mc || mc->width <= 0 || mc->height <= 0 || Gui::InvGuiScale <= 0.0f) return L;

	L.guiW = (float)mc->width * Gui::InvGuiScale;
	L.guiH = (float)mc->height * Gui::InvGuiScale;
	L.inWorld = (mc->level != nullptr && mc->player != nullptr && mc->currentScreen == nullptr);

	// Show FPS/Net HUD only while in-world or on the actual PauseScreen.
	// Screen::isPauseScreen() defaults to 1 on Inventory/Crafting/Chest/Furnace/Armor screens too,
	// so check the PauseScreen owner pointer directly to avoid overlapping top-right UI buttons.
	bool onPause = (mc->level != nullptr && mc->player != nullptr && mc->currentScreen != nullptr
		&& s_backHotspotOwner != nullptr && mc->currentScreen.get() == s_backHotspotOwner);
	L.showHud = (L.inWorld || onPause) && !mc->options.hideGUI;

	// Exact top-right official Chat button formula used by BOTH XperiaPlayInput and TouchscreenInput
	float chatBtnPx = Gui::GuiScale * 18.0f;
	if(mc->pixelsPerMillimeter > 0.0f) {
		float maxPx = mc->pixelsPerMillimeter * 10.0f;
		if(chatBtnPx > maxPx) chatBtnPx = maxPx;
	}
	L.chatSizeGui = chatBtnPx * Gui::InvGuiScale;
	L.chatTopGui = 4.0f * Gui::InvGuiScale;
	L.chatLeftGui = ((float)mc->width - (chatBtnPx + 4.0f)) * Gui::InvGuiScale;

	// Mobile touchscreens need a dedicated top-right Pause '||' button next to Chat (PC uses Esc).
	// On Web touch, reserve a same-sized icon slot right between [Pause ||] and [Chat] for the voice mic button.
	L.showMobilePause = L.inWorld && mc->useTouchscreen() && !mc->options.hideGUI;
	if(L.showMobilePause) {
		float pauseW = L.chatSizeGui;
		if(pauseW < 16.0f) pauseW = 16.0f;
		if(pauseW > 22.0f) pauseW = 22.0f;
#ifndef OLDPE_ANDROID
		L.mobileVoice = {L.chatLeftGui - pauseW - 3.0f, L.chatTopGui, pauseW, pauseW};
		L.mobilePause = {L.chatLeftGui - (pauseW + 3.0f) * 2.0f, L.chatTopGui, pauseW, pauseW};
#else
		L.mobilePause = {L.chatLeftGui - pauseW - 3.0f, L.chatTopGui, pauseW, pauseW};
#endif
	}
	return L;
}

static void fillRect(float x0, float y0, float x1, float y1, uint32_t argb) {
	float a = ((argb >> 24) & 0xFF) / 255.0f;
	float r = ((argb >> 16) & 0xFF) / 255.0f;
	float g = ((argb >> 8) & 0xFF) / 255.0f;
	float b = (argb & 0xFF) / 255.0f;
	glDisable(GL_TEXTURE_2D);
	glColor4f(r, g, b, a);
	Tesselator::instance.begin(4);
	Tesselator::instance.vertex(x0, y1, 0.0f);
	Tesselator::instance.vertex(x1, y1, 0.0f);
	Tesselator::instance.vertex(x1, y0, 0.0f);
	Tesselator::instance.vertex(x0, y0, 0.0f);
	Tesselator::instance.draw(1);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void drawNinePatchButton(NinePatchLayer* layer, const RectF& r, float alpha) {
	if(!layer) return;
	layer->setSize(r.w, r.h);
	glColor4f(1.0f, 1.0f, 1.0f, alpha);
	layer->draw(Tesselator::instance, r.x, r.y);
}

static void playClick(NinecraftApp* mc) {
	if(mc && mc->soundEngine) {
		mc->soundEngine->playUI("random.click", 1.0f, 1.0f);
	}
}

static void persistShowFps(bool show) {
	EM_ASM({
		if (window.OldPEUI && window.OldPEUI.setShowFps) {
			window.OldPEUI.setShowFps(!!$0);
		}
	}, show ? 1 : 0);
}

static void persistShowNet(bool show) {
	EM_ASM({
		if (window.OldPEUI && window.OldPEUI.setShowNet) {
			window.OldPEUI.setShowNet(!!$0);
		}
	}, show ? 1 : 0);
}

static int triggerFullscreenSync() {
	return EM_ASM_INT({
		if (window.OldPEUI && window.OldPEUI.toggleFullscreen) {
			return window.OldPEUI.toggleFullscreen() ? 1 : 0;
		}
		return 0;
	});
}

static void updateFps() {
	double now = emscripten_get_now();
	if(s_fpsLastMs <= 0.0) {
		s_fpsLastMs = now;
		s_fpsFrames = 0;
		return;
	}
	s_fpsFrames++;
	double dt = now - s_fpsLastMs;
	if(dt > 1500.0) {
		s_fpsFrames = 0;
		s_fpsLastMs = now;
		return;
	}
	if(dt >= 500.0) {
		s_fpsValue = (int)((s_fpsFrames * 1000.0) / dt + 0.5);
		std::snprintf(s_fpsText, sizeof(s_fpsText), "%d FPS", s_fpsValue);
		s_fpsFrames = 0;
		s_fpsLastMs = now;
	}
}

} // namespace

void init(NinecraftApp*, bool initialShowFps, bool initialShowNet) {
	s_showFps = initialShowFps;
	s_showNet = initialShowNet;
	s_fpsLastMs = emscripten_get_now();
	s_fpsFrames = 0;
}

void setShowFps(bool show) {
	s_showFps = show;
	persistShowFps(show);
}

bool getShowFps() {
	return s_showFps;
}

void setShowNet(bool show) {
	s_showNet = show;
	persistShowNet(show);
}

bool getShowNet() {
	return s_showNet;
}

void tickFps() {
	updateFps();
}

void getHudStats(int* outFps, bool* outNetConnected, int* outPingMs, int* outRxBps, int* outTxBps) {
	if(outFps) *outFps = s_fpsValue;
	if(outNetConnected) *outNetConnected = s_netConnected;
	if(outPingMs) *outPingMs = s_netPingMs;
	if(outRxBps) *outRxBps = s_netRxBps;
	if(outTxBps) *outTxBps = s_netTxBps;
}

void setNetStats(bool connected, int pingMs, int rxBps, int txBps) {
	s_netConnected = connected;
	s_netPingMs = pingMs;
	s_netRxBps = rxBps > 0 ? rxBps : 0;
	s_netTxBps = txBps > 0 ? txBps : 0;
}

void setRegenState(int regenTicks, int fireShieldTicks) {
	double now = emscripten_get_now();
	s_regenUntilMs = (regenTicks > 0) ? (now + (double)regenTicks * 50.0) : 0.0;
	s_fireShieldUntilMs = (fireShieldTicks > 0) ? (now + (double)fireShieldTicks * 50.0) : 0.0;
}

void setFullscreenState(bool fs) {
	s_isFullscreen = fs;
}

void setNowPlaying(const char* trackTitle) {
	if(!trackTitle || !trackTitle[0]) {
		s_nowPlayingText.clear();
		s_nowPlayingUntilMs = 0.0;
		return;
	}
	s_nowPlayingText = std::string("Now Playing: ") + trackTitle;
	s_nowPlayingUntilMs = emscripten_get_now() + 4500.0;
}

bool getNowPlaying(std::string* outText, float* outAlpha) {
	double nowMs = emscripten_get_now();
	if(s_nowPlayingText.empty() || s_nowPlayingUntilMs <= nowMs) {
		return false;
	}
	double remMs = s_nowPlayingUntilMs - nowMs;
	float alpha = (remMs < 1200.0) ? (float)(remMs / 1200.0) : 1.0f;
	if(alpha <= 0.05f) {
		return false;
	}
	if(outText) *outText = s_nowPlayingText;
	if(outAlpha) *outAlpha = alpha;
	return true;
}

bool getFullscreenState() {
	return s_isFullscreen;
}

bool toggleFullscreen(NinecraftApp* mc) {
#ifdef OLDPE_ANDROID
	(void)mc;
	return false;
#else
	int supported = triggerFullscreenSync();
	if(!supported && mc && mc->level && mc->player) {
		mc->gui.showTipMessage("Safari: Share -> Add to Home");
	}
	return supported != 0;
#endif
}

void requestSwitchAccount() {
	EM_ASM({
		if (window.OldPEUI && window.OldPEUI.requestSwitchAccount) {
			window.OldPEUI.requestSwitchAccount();
		}
	});
}

void setUpdateAvailable(const char* currentVer, const char* latestVer, bool dataChanged) {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	std::string cur = (currentVer && currentVer[0]) ? std::string(currentVer) : s_currentVersion;
	std::string lat = (latestVer && latestVer[0]) ? std::string(latestVer) : std::string();
	if(lat.empty()) return;
	if(!s_updateAvailable || s_latestVersion != lat) {
		s_updatePromptShown = false;
	}
	s_currentVersion = cur;
	s_latestVersion = lat;
	s_updateDataChanged = dataChanged;
	s_updateAvailable = true;
}

bool isUpdateAvailable() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	return s_updateAvailable;
}

std::string getCurrentVersion() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	return s_currentVersion;
}

std::string getLatestVersion() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	return s_latestVersion;
}

bool isDataUpdateIncluded() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	return s_updateDataChanged;
}

bool hasShownUpdatePrompt() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	return s_updatePromptShown;
}

void markUpdatePromptShown() {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	s_updatePromptShown = true;
}

void setUpdatePromptActive(bool active) {
	std::lock_guard<std::mutex> lk(s_updateMutex);
	s_updatePromptActive = active;
}

void requestReloadToUpdate() {
	EM_ASM({
		if (window.OldPEUI && window.OldPEUI.reloadToUpdate) {
			window.OldPEUI.reloadToUpdate();
		} else {
			window.location.reload();
		}
	});
}

bool isMenuOpen() {
	return false;
}

void closeMenu() {
	s_pausePressed = false;
	s_fsPressed = false;
	s_backPressed = false;
	s_chatSendPressed = false;
	s_chatBackPressed = false;
}

void setFullscreenButtonHotspot(Screen* owner, float x, float y, float w, float h) {
	s_fsHotspotOwner = owner;
	s_fsHotspotRect = RectF(x, y, w, h);
}

void clearFullscreenButtonHotspot(Screen* owner) {
	if(s_fsHotspotOwner == owner) {
		s_fsHotspotOwner = nullptr;
		s_fsHotspotRect = RectF();
		s_fsPressed = false;
	}
}

void setBackToGameHotspot(Screen* owner, float x, float y, float w, float h) {
	s_backHotspotOwner = owner;
	s_backHotspotRect = RectF(x, y, w, h);
}

void clearBackToGameHotspot(Screen* owner) {
	if(s_backHotspotOwner == owner) {
		s_backHotspotOwner = nullptr;
		s_backHotspotRect = RectF();
		s_backPressed = false;
	}
}

void setChatActionHotspots(Screen* owner, float sendX, float sendY, float sendW, float sendH,
	float backX, float backY, float backW, float backH) {
	s_chatHotspotOwner = owner;
	s_chatSendRect = RectF(sendX, sendY, sendW, sendH);
	s_chatBackRect = RectF(backX, backY, backW, backH);
}

void clearChatActionHotspots(Screen* owner) {
	if(s_chatHotspotOwner == owner) {
		s_chatHotspotOwner = nullptr;
		s_chatSendRect = RectF();
		s_chatBackRect = RectF();
		s_chatSendPressed = false;
		s_chatBackPressed = false;
	}
}

bool handleEscape() {
	return false;
}

bool handlePointerDown(NinecraftApp* mc, int16_t px, int16_t py) {
	if(!mc) return false;
	float gx = (float)px * Gui::InvGuiScale;
	float gy = (float)py * Gui::InvGuiScale;

	// Track synchronous press on WebSettingsScreen's Fullscreen button (let normal click visual also run)
	if(s_fsHotspotOwner && mc->currentScreen.get() == s_fsHotspotOwner && s_fsHotspotRect.contains(gx, gy)) {
		s_fsPressed = true;
		return false;
	}

#ifndef OLDPE_ANDROID
	// Track synchronous press on PauseScreen's "Back to game" button on desktop so mouseup locks pointer in 1 click
	if(!mc->useTouchscreen() && s_backHotspotOwner && mc->currentScreen.get() == s_backHotspotOwner && s_backHotspotRect.contains(gx, gy)) {
		s_backPressed = true;
		return false;
	}

	// Track synchronous press on ChatScreen's Send/Back buttons on desktop so mouseup sends/closes & locks pointer in 1 click
	if(!mc->useTouchscreen() && s_chatHotspotOwner && mc->currentScreen.get() == s_chatHotspotOwner) {
		if(s_chatSendRect.contains(gx, gy)) {
			s_chatSendPressed = true;
			return false;
		}
		if(s_chatBackRect.contains(gx, gy)) {
			s_chatBackPressed = true;
			return false;
		}
	}
#endif

	Layout L = computeLayout(mc);
	if(s_updateAvailable && !s_updatePromptActive && s_updateBadgeRect.w > 0.0f && s_updateBadgeRect.contains(gx, gy)) {
		s_updateBadgePressed = true;
		return true;
	}
	if(L.showMobilePause && L.mobilePause.contains(gx, gy)) {
		s_pausePressed = true;
		return true;
	}
	return false;
}

bool handlePointerMove(NinecraftApp*, int16_t, int16_t) {
	return s_pausePressed;
}

bool handlePointerUp(NinecraftApp* mc, int16_t px, int16_t py) {
	if(!mc) return false;
	float gx = (float)px * Gui::InvGuiScale;
	float gy = (float)py * Gui::InvGuiScale;

	if(s_fsPressed) {
		s_fsPressed = false;
		if(s_fsHotspotOwner && mc->currentScreen.get() == s_fsHotspotOwner && s_fsHotspotRect.contains(gx, gy)) {
			toggleFullscreen(mc);
		}
		return false;
	}

#ifndef OLDPE_ANDROID
	if(s_backPressed) {
		s_backPressed = false;
		if(!mc->useTouchscreen() && s_backHotspotOwner && mc->currentScreen.get() == s_backHotspotOwner && s_backHotspotRect.contains(gx, gy)) {
			playClick(mc);
			mc->setScreen(0);
			return true;
		}
		return false;
	}

	if(s_chatSendPressed) {
		s_chatSendPressed = false;
		if(!mc->useTouchscreen() && s_chatHotspotOwner && mc->currentScreen.get() == s_chatHotspotOwner && s_chatSendRect.contains(gx, gy)) {
			playClick(mc);
			mc->currentScreen->keyPressed(13);
			return true;
		}
		return false;
	}

	if(s_chatBackPressed) {
		s_chatBackPressed = false;
		if(!mc->useTouchscreen() && s_chatHotspotOwner && mc->currentScreen.get() == s_chatHotspotOwner && s_chatBackRect.contains(gx, gy)) {
			playClick(mc);
			mc->handleBack(0);
			return true;
		}
		return false;
	}
#endif

	if(s_updateBadgePressed) {
		s_updateBadgePressed = false;
		if(s_updateAvailable && !s_updatePromptActive && s_updateBadgeRect.w > 0.0f && s_updateBadgeRect.contains(gx, gy)) {
			playClick(mc);
			bool inWorld = (mc->level != nullptr && mc->levelGenerated != 0);
			s_updatePromptShown = true;
			mc->setScreen(oldpe_create_update_prompt_screen(inWorld));
		}
		return true;
	}

	if(s_pausePressed) {
		s_pausePressed = false;
		Layout L = computeLayout(mc);
		if(L.showMobilePause && L.mobilePause.contains(gx, gy)) {
			playClick(mc);
			mc->pauseGame(0);
		}
		return true;
	}
	return false;
}

void render(NinecraftApp* mc) {
	if(!mc || !mc->texturesPtr || !mc->font || mc->width <= 0 || mc->height <= 0) return;

	updateFps();
	Layout L = computeLayout(mc);

	// Smooth purple Nether Portal screen overlay while standing inside PortalTile (ID 90)
	bool inPortal = false;
	if(L.inWorld && mc->level && mc->player) {
		int px = (int)std::floor(mc->player->posX);
		int py = (int)std::floor(mc->player->posY - mc->player->ridingHeight);
		int pz = (int)std::floor(mc->player->posZ);
		if(mc->level->getTile(px, py, pz) == 90 || mc->level->getTile(px, py + 1, pz) == 90 || mc->level->getTile(px, py - 1, pz) == 90) {
			inPortal = true;
		}
	}
	if(inPortal) {
		if(!s_wasInPortal && mc->soundEngine) {
			double now = emscripten_get_now();
			if(now - s_lastPortalTriggerMs >= 3500.0) {
				s_lastPortalTriggerMs = now;
				mc->soundEngine->playUI("portal.trigger", 0.65f, 1.0f);
			}
		}
		s_portalOverlayAlpha += 0.025f;
		if(s_portalOverlayAlpha > 0.72f) s_portalOverlayAlpha = 0.72f;
	} else if(s_portalOverlayAlpha > 0.0f) {
		s_portalOverlayAlpha -= 0.045f;
		if(s_portalOverlayAlpha < 0.0f) s_portalOverlayAlpha = 0.0f;
	}
	s_wasInPortal = inPortal;

	bool showLockHint = !mc->useTouchscreen() && L.inWorld && !mc->currentScreen && mc->mouseGrabbed && !oldpe_is_pointer_locked();
	bool onMenuNoWorld = (mc->level == nullptr && mc->currentScreen != nullptr);
	bool showUpdateBadge = false;
	std::string latestVerSnap;
	{
		std::lock_guard<std::mutex> lk(s_updateMutex);
		showUpdateBadge = s_updateAvailable && !s_updatePromptActive && (L.inWorld || onMenuNoWorld);
		if(showUpdateBadge) {
			latestVerSnap = s_latestVersion;
		}
	}
	double nowMs = emscripten_get_now();
	if(!mc->level || !mc->player || mc->player->health <= 0) {
		s_regenUntilMs = 0.0;
		s_fireShieldUntilMs = 0.0;
	}
	if(!mc->level) {
		oldpe_jukebox_stop_all();
		s_nowPlayingUntilMs = 0.0;
	}
	int regenSecs = (s_regenUntilMs > nowMs) ? (int)std::ceil((s_regenUntilMs - nowMs) * 0.001) : 0;
	int fireSecs = (s_fireShieldUntilMs > nowMs) ? (int)std::ceil((s_fireShieldUntilMs - nowMs) * 0.001) : 0;
	bool showRegenHud = L.inWorld && !mc->options.hideGUI && (regenSecs > 0 || fireSecs > 0);
	bool showNowPlaying = L.inWorld && !mc->options.hideGUI && !s_nowPlayingText.empty() && (s_nowPlayingUntilMs > nowMs);
	float vcPxX = 0.0f, vcPxY = 0.0f;
	bool drawVirtualCursor = !mc->useTouchscreen() && oldpe_get_virtual_cursor(&vcPxX, &vcPxY);
	if(!showUpdateBadge) {
		s_updateBadgeRect = RectF();
	}
	if(!L.showHud && !L.showMobilePause && !showLockHint && !showUpdateBadge && !showRegenHud && !showNowPlaying && !drawVirtualCursor && s_portalOverlayAlpha <= 0.001f) return;

	if(L.showMobilePause) {
		ensurePatches(mc);
	}

	glViewport(0, 0, mc->width, mc->height);
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0.0, (double)L.guiW, (double)L.guiH, 0.0, -100.0, 100.0);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	DisableState noDepth(GL_DEPTH_TEST);
	DisableState noCull(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_TEXTURE_2D);
	glEnableClientState(GL_VERTEX_ARRAY);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

	// 0. Authentic translucent purple Nether Portal screen overlay when standing in a portal
	if(s_portalOverlayAlpha > 0.001f && L.inWorld) {
		float pulse = 0.90f + 0.10f * std::sin((float)(emscripten_get_now() * 0.008));
		float alpha = s_portalOverlayAlpha * pulse;
		uint32_t aByte = (uint32_t)(alpha * 255.0f);
		if(aByte > 210) aByte = 210;
		// Draw swirling portalBg.png tiled across screen + subtle purple tint
		mc->texturesPtr->loadAndBindTexture("portalBg.png");
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glEnable(GL_TEXTURE_2D);
		glColor4f(0.85f, 0.35f, 1.0f, alpha * 0.85f);
		float uOff = (float)std::fmod(emscripten_get_now() * 0.00015, 1.0);
		float vOff = (float)std::fmod(emscripten_get_now() * 0.00022, 1.0);
		float uSpan = L.guiW / 48.0f;
		float vSpan = L.guiH / 48.0f;
		Tesselator::instance.begin(4);
		Tesselator::instance.vertexUV(0.0f, L.guiH, 0.0f, uOff, vOff + vSpan);
		Tesselator::instance.vertexUV(L.guiW, L.guiH, 0.0f, uOff + uSpan, vOff + vSpan);
		Tesselator::instance.vertexUV(L.guiW, 0.0f, 0.0f, uOff + uSpan, vOff);
		Tesselator::instance.vertexUV(0.0f, 0.0f, 0.0f, uOff, vOff);
		Tesselator::instance.draw(1);
		fillRect(0.0f, 0.0f, L.guiW, L.guiH, ((aByte / 2) << 24) | 0x6A16B8u);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// 1. Mobile-only native MCPE '||' Pause button immediately left of the official top-right Chat button
	if(L.showMobilePause) {
		float alpha = s_pausePressed ? 0.85f : 0.55f;
		fillRect(L.mobilePause.x - 1.0f, L.mobilePause.y - 1.0f,
			L.mobilePause.x + L.mobilePause.w + 1.0f, L.mobilePause.y + L.mobilePause.h + 1.0f,
			((uint32_t)(alpha * 160.0f) << 24));
		drawNinePatchButton(s_pausePressed ? s_trigPressed : s_trigNormal, L.mobilePause, alpha);

		// Classic vertical '||' pause bars
		float barW = 2.0f;
		float barH = L.mobilePause.h * 0.44f;
		float barY = (float)(int)(L.mobilePause.y + (L.mobilePause.h - barH) * 0.5f);
		float cx = L.mobilePause.x + L.mobilePause.w * 0.5f;
		float lx = (float)(int)(cx - 3.0f);
		float rx = (float)(int)(cx + 1.0f);
		uint32_t aByte = (uint32_t)(alpha * 255.0f);
		uint32_t shCol = (aByte << 24) | 0x383838u;
		uint32_t fgCol = (aByte << 24) | 0xFFFFFFu;
		fillRect(lx + 0.75f, barY + 0.75f, lx + barW + 0.75f, barY + barH + 0.75f, shCol);
		fillRect(rx + 0.75f, barY + 0.75f, rx + barW + 0.75f, barY + barH + 0.75f, shCol);
		fillRect(lx, barY, lx + barW, barY + barH, fgCol);
		fillRect(rx, barY, rx + barW, barY + barH, fgCol);
#ifndef OLDPE_ANDROID
		// 1b. Native spritesheet pixel microphone icon button cleanly between [Pause ||] and [Chat]
		if(s_voiceUiState > 0 && L.mobileVoice.w > 0.0f) {
			bool vPressed = (s_voiceUiState == 2);
			float vAlpha = vPressed ? 0.85f : 0.55f;
			fillRect(L.mobileVoice.x - 1.0f, L.mobileVoice.y - 1.0f,
				L.mobileVoice.x + L.mobileVoice.w + 1.0f, L.mobileVoice.y + L.mobileVoice.h + 1.0f,
				((uint32_t)(vAlpha * 160.0f) << 24));
			drawNinePatchButton(vPressed ? s_trigPressed : s_trigNormal, L.mobileVoice, vAlpha);

			uint32_t vaByte = (uint32_t)((vPressed ? 0.96f : (s_voiceUiState == 3 ? 0.92f : 0.85f)) * 255.0f);
			uint32_t vSh = (vaByte << 24) | 0x383838u;
			uint32_t vFgRgb = 0xFFFFFFu;
			if(s_voiceUiState == 2) vFgRgb = 0xFF5555u;      // Recording: bright MC red
			else if(s_voiceUiState == 3) vFgRgb = 0x55FF55u; // Sending / live talking: bright MC green
			else if(s_voiceUiState == 4) vFgRgb = 0x8CFF8Cu; // Live mic armed: soft green
			else if(s_voiceUiState == 5) vFgRgb = 0xB8B8B8u; // Live mic muted: grey
			uint32_t vFg = (vaByte << 24) | vFgRgb;

			float bx = L.mobileVoice.x;
			float by = L.mobileVoice.y;
			float u = L.mobileVoice.w / 16.0f;
			auto drawMicRect = [&](float gx0, float gy0, float gx1, float gy1, uint32_t col, bool shadow) {
				float rx0 = bx + gx0 * u, ry0 = by + gy0 * u, rx1 = bx + gx1 * u, ry1 = by + gy1 * u;
				if(shadow) fillRect(rx0 + 0.65f, ry0 + 0.65f, rx1 + 0.65f, ry1 + 0.65f, vSh);
				fillRect(rx0, ry0, rx1, ry1, col);
			};
			// Crisp pixel microphone silhouette matching the exact weight of '||' and Chat icons
			drawMicRect(6.2f, 2.8f, 9.8f, 8.2f, vFg, true);   // Mic head
			drawMicRect(4.5f, 6.2f, 5.6f, 9.2f, vFg, true);   // Left cradle
			drawMicRect(10.4f, 6.2f, 11.5f, 9.2f, vFg, true); // Right cradle
			drawMicRect(4.8f, 8.8f, 11.2f, 9.9f, vFg, true);  // Bottom cradle
			drawMicRect(7.4f, 9.8f, 8.6f, 12.0f, vFg, true);  // Stand stem
			drawMicRect(5.5f, 11.8f, 10.5f, 12.9f, vFg, true);// Stand base
			if(s_voiceUiState == 5) {
				// Diagonal red mute slash
				uint32_t slashCol = (vaByte << 24) | 0xFF4444u;
				for(int k = 0; k < 6; ++k) {
					float t = 3.2f + (float)k * 1.55f;
					drawMicRect(t, t, t + 1.6f, t + 1.6f, slashCol, false);
				}
			}
		}
#endif
	}

	// 2. Read-only FPS & Network HUD right-aligned cleanly to the LEFT of the official top-right buttons
	const bool drawFps = L.showHud && s_showFps;
	const bool drawNet = L.showHud && s_showNet;
	if(drawFps || drawNet) {
		std::string fpsStr(s_fpsText);
		float fpsW = drawFps ? (float)mc->font->width(fpsStr) : 0.0f;

		char netBuf[48];
		uint32_t netCol = 0xFFAAAAAAu;
		int barsLit = 0;
		if(drawNet) {
			if(s_netConnected && s_netPingMs >= 0) {
				int totalBps = s_netRxBps + s_netTxBps;
				if(totalBps >= 1024) {
					int tenths = (totalBps * 10) / 1024;
					std::snprintf(netBuf, sizeof(netBuf), "%dms %d.%dK/s", s_netPingMs, tenths / 10, tenths % 10);
				} else if(totalBps > 0) {
					std::snprintf(netBuf, sizeof(netBuf), "%dms %dB/s", s_netPingMs, totalBps);
				} else {
					std::snprintf(netBuf, sizeof(netBuf), "%dms", s_netPingMs);
				}
				if(s_netPingMs < 100) {
					netCol = 0xFF55FF55u;
					barsLit = 4;
				} else if(s_netPingMs < 250) {
					netCol = 0xFFFFFF55u;
					barsLit = 3;
				} else {
					netCol = 0xFFFF5555u;
					barsLit = (s_netPingMs < 450) ? 2 : 1;
				}
			} else if(s_netConnected) {
				std::snprintf(netBuf, sizeof(netBuf), "PING...");
				netCol = 0xFFCCCCCCu;
				barsLit = 0;
			} else {
				std::snprintf(netBuf, sizeof(netBuf), "-- ms");
				netCol = 0xFFAAAAAAu;
				barsLit = 0;
			}
		}
		std::string netStr = drawNet ? std::string(netBuf) : std::string();
		const float iconW = 10.0f;
		float netW = drawNet ? (iconW + 2.0f + (float)mc->font->width(netStr)) : 0.0f;

		const float badgeGap = 7.0f;
		float totalW = 0.0f;
		if(drawFps) totalW += fpsW;
		if(drawNet) totalW += (drawFps ? badgeGap : 0.0f) + netW;

		// Desktop in-world: flush top-right (desktop uses T / '/' for chat, no top-right touch icons).
		// Mobile touchscreens in-world: sit cleanly to the left of [||][Chat].
		float rightEdge = L.guiW - 6.0f;
		float hudY = 6.0f;
		if(L.inWorld && mc->useTouchscreen()) {
			rightEdge = L.showMobilePause ? (L.mobilePause.x - 6.0f) : (L.chatLeftGui - 6.0f);
			hudY = (float)(int)(L.chatTopGui + (L.chatSizeGui - 8.0f) * 0.5f);
		}
		float hudX = rightEdge - totalW;

		// On narrow screens in survival mode, drop HUD below top-right buttons so it never touches armor bar (x<=167)
		bool survivalHud = L.inWorld && mc->gameMode && mc->gameMode->canHurtPlayer();
		if(survivalHud && hudX < 174.0f) {
			hudX = (L.guiW - 6.0f) - totalW;
			hudY = mc->useTouchscreen() ? (L.chatTopGui + L.chatSizeGui + 5.0f) : 16.0f;
		}
		if(hudX < 4.0f) hudX = 4.0f;

		if(drawFps) {
			fillRect(hudX - 2.0f, hudY - 2.0f, hudX + fpsW + 2.0f, hudY + 10.0f, 0x60000000u);
			uint32_t col = (s_fpsValue >= 50) ? 0xFF55FF55u : ((s_fpsValue >= 30) ? 0xFFFFFF55u : 0xFFFF5555u);
			mc->font->drawShadow(fpsStr, hudX, hudY, col);
			hudX += fpsW + badgeGap;
		}

		if(drawNet) {
			fillRect(hudX - 2.0f, hudY - 2.0f, hudX + netW + 2.0f, hudY + 10.0f, 0x60000000u);
			for(int b = 0; b < 4; ++b) {
				float bx = hudX + (float)b * 2.5f;
				float bh = 2.0f + (float)b * 2.0f;
				float by = hudY + 8.0f - bh;
				uint32_t barCol = (b < barsLit) ? netCol : 0x80444444u;
				fillRect(bx, by, bx + 1.8f, hudY + 8.0f, barCol);
			}
			mc->font->drawShadow(netStr, hudX + iconW + 2.0f, hudY, netCol);
		}
	}

	// 3. Desktop pointer-lock hint when returning from Esc/menu during browser's 1.2s pointer-lock cooldown
	if(showLockHint) {
		const std::string hint = "Click or move to lock mouse (Tip: E closes bag)";
		float hintW = (float)mc->font->width(hint);
		float hx = (float)(int)((L.guiW - hintW) * 0.5f);
		float hy = 6.0f;
		fillRect(hx - 4.0f, hy - 2.0f, hx + hintW + 4.0f, hy + 10.0f, 0x90000000u);
		mc->font->drawShadow(hint, hx, hy, 0xFFFFFF88u);
	}

	// 3b. Native MC pixel badge when a newer client version is available on the server
	if(showUpdateBadge) {
		std::string badge = "Update v" + latestVerSnap + "!";
		float bw = (float)mc->font->width(badge);
		float bx = L.guiW - bw - 8.0f;
		float by = (L.showHud ? 20.0f : 6.0f);
		if(L.inWorld && mc->useTouchscreen()) {
			by = L.chatTopGui + L.chatSizeGui + 6.0f;
		}
		if(bx < 4.0f) bx = 4.0f;
		float rx0 = bx - 3.0f, ry0 = by - 2.0f, rx1 = bx + bw + 3.0f, ry1 = by + 10.0f;
		s_updateBadgeRect = RectF(rx0, ry0, rx1 - rx0, ry1 - ry0);
		float pulse = 0.5f + 0.5f * std::sin((float)(emscripten_get_now() * 0.005));
		uint32_t borderCol = (pulse > 0.5f) ? 0xFFFFD84Au : 0xFFC89828u;
		uint32_t textCol = (pulse > 0.5f) ? 0xFFFFFF66u : 0xFFFFDD55u;
		fillRect(rx0 - 1.0f, ry0 - 1.0f, rx1 + 1.0f, ry1 + 1.0f, borderCol);
		fillRect(rx0, ry0, rx1, ry1, 0xCC1C1404u);
		mc->font->drawShadow(badge, bx, by, textCol);
	}

	// 3c. Compact MC pixel badge top-left (below hearts/armor) while Crimson Bloodfruit regen/fire-shield is active
	if(showRegenHud) {
		char buf[40];
		if(regenSecs > 0 && fireSecs > 0) {
			std::snprintf(buf, sizeof(buf), "+HP %ds  FIRE %ds", regenSecs, fireSecs);
		} else if(regenSecs > 0) {
			std::snprintf(buf, sizeof(buf), "+HP %ds", regenSecs);
		} else {
			std::snprintf(buf, sizeof(buf), "FIRE %ds", fireSecs);
		}
		std::string txt(buf);
		float tw = (float)mc->font->width(txt);
		float bx = 4.0f;
		float by = 24.0f;
		float pulse = 0.5f + 0.5f * std::sin((float)(nowMs * 0.008));
		uint32_t borderCol = (pulse > 0.5f) ? 0xFFE63846u : 0xFFAA1E2Cu;
		uint32_t textCol = (regenSecs > 0) ? 0xFFFF7A8Au : 0xFFFFB84Du;
		fillRect(bx - 2.0f, by - 2.0f, bx + tw + 3.0f, by + 10.0f, borderCol);
		fillRect(bx - 1.0f, by - 1.0f, bx + tw + 2.0f, by + 9.0f, 0xB818080Au);
		mc->font->drawShadow(txt, bx + 1.0f, by, textCol);
	}

	// 3d. Classic MC "Now Playing: C418 - xxx" rainbow-tinted pixel banner above the hotbar
	if(showNowPlaying) {
		double remMs = s_nowPlayingUntilMs - nowMs;
		float alpha = (remMs < 1200.0) ? (float)(remMs / 1200.0) : 1.0f;
		if(alpha > 0.05f) {
			float hue = std::fmod((float)(nowMs * 0.00045), 1.0f);
			float s = hue * 6.0f;
			int hi = (int)std::floor(s);
			float f = s - (float)hi;
			float q = 1.0f - f;
			float cr = 1.0f, cg = 1.0f, cb = 1.0f;
			switch(hi % 6) {
				case 0: cr = 1.0f; cg = 0.45f + 0.55f * f; cb = 0.45f; break;
				case 1: cr = 0.45f + 0.55f * q; cg = 1.0f; cb = 0.45f; break;
				case 2: cr = 0.45f; cg = 1.0f; cb = 0.45f + 0.55f * f; break;
				case 3: cr = 0.45f; cg = 0.45f + 0.55f * q; cb = 1.0f; break;
				case 4: cr = 0.45f + 0.55f * f; cg = 0.45f; cb = 1.0f; break;
				default: cr = 1.0f; cg = 0.45f; cb = 0.45f + 0.55f * q; break;
			}
			uint32_t a8 = (uint32_t)(alpha * 255.0f) & 0xFFu;
			uint32_t r8 = (uint32_t)(cr * 255.0f) & 0xFFu;
			uint32_t g8 = (uint32_t)(cg * 255.0f) & 0xFFu;
			uint32_t b8 = (uint32_t)(cb * 255.0f) & 0xFFu;
			uint32_t col = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
			uint32_t bgCol = (((uint32_t)(alpha * 115.0f) & 0xFFu) << 24);
			float nw = (float)mc->font->width(s_nowPlayingText);
			float nx = (float)(int)((L.guiW - nw) * 0.5f);
			float ny = L.guiH - (mc->useTouchscreen() ? 46.0f : 42.0f);
			if(ny < 26.0f) ny = 26.0f;
			fillRect(nx - 4.0f, ny - 2.0f, nx + nw + 4.0f, ny + 10.0f, bgCol);
			mc->font->drawShadow(s_nowPlayingText, nx, ny, col);
		}
	}

	// 4. Desktop centered virtual pixel cursor for in-game UIs (Inventory, Chest, Workbench, Furnace)
	// Keeps pointer lock active so cursor always starts dead-center and closing UI returns instantly.
	if(drawVirtualCursor) {
		static const char* const kCursorRows[13] = {
			"#        ",
			"##       ",
			"#.#      ",
			"#..#     ",
			"#...#    ",
			"#....#   ",
			"#.....#  ",
			"#......# ",
			"#...#####",
			"#.#..#   ",
			"## #..#  ",
			"   #..#  ",
			"    ##   "
		};
		float cx = vcPxX * Gui::InvGuiScale;
		float cy = vcPxY * Gui::InvGuiScale;
		float ps = (Gui::GuiScale >= 3.0f) ? 0.65f : 0.85f;
		for(int row = 0; row < 13; ++row) {
			const char* s = kCursorRows[row];
			for(int col = 0; col < 9; ++col) {
				char ch = s[col];
				if(ch == ' ') continue;
				uint32_t color = (ch == '#') ? 0xFF000000u : 0xFFFFFFFFu;
				float x0 = cx + (float)col * ps;
				float y0 = cy + (float)row * ps;
				fillRect(x0, y0, x0 + ps, y0 + ps, color);
			}
		}
	}

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glMatrixMode(GL_MODELVIEW);
	glPopMatrix();
	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
}

int getVoiceHudState(NinecraftApp* mc, float* out4) {
	if(out4) {
		out4[0] = 0.0f; out4[1] = 0.0f; out4[2] = 0.0f; out4[3] = 0.0f;
	}
	if(!mc || mc->width <= 0 || mc->height <= 0 || Gui::InvGuiScale <= 0.0f) return 0;
	bool inWorld = (mc->level != nullptr && mc->player != nullptr && mc->levelGenerated != 0
		&& mc->currentScreen == nullptr && !mc->options.hideGUI);
	bool isTouch = (mc->useTouchscreen() != 0);
	int flags = (inWorld ? 1 : 0) | (isTouch ? 2 : 0);
	if(inWorld && isTouch && out4) {
		Layout L = computeLayout(mc);
		if(L.guiW > 0.0f && L.guiH > 0.0f && L.mobileVoice.w > 0.0f) {
			out4[0] = L.mobileVoice.x / L.guiW;
			out4[1] = L.mobileVoice.y / L.guiH;
			out4[2] = L.mobileVoice.w / L.guiW;
			out4[3] = L.mobileVoice.h / L.guiH;
		}
	}
	return flags;
}

void setVoiceUiState(int state) {
	s_voiceUiState = state;
}

} // namespace WebOverlayUI
