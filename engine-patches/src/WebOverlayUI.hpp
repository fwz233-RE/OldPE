#pragma once
#include <_types.h>
#include <string>

struct NinecraftApp;
struct Screen;

namespace WebOverlayUI {

void init(NinecraftApp* mc, bool initialShowFps, bool initialShowNet);
void setShowFps(bool show);
bool getShowFps();
void setShowNet(bool show);
bool getShowNet();
void setNetStats(bool connected, int pingMs, int rxBps, int txBps);
void tickFps();
void getHudStats(int* outFps, bool* outNetConnected, int* outPingMs, int* outRxBps, int* outTxBps);
void setRegenState(int regenTicks, int fireShieldTicks);
void setNowPlaying(const char* trackTitle);
bool getNowPlaying(std::string* outText, float* outAlpha);
void setFullscreenState(bool fs);
bool getFullscreenState();
bool toggleFullscreen(NinecraftApp* mc);
void requestSwitchAccount();

// Client version update notification state (rendered with native MCPE UI)
void setUpdateAvailable(const char* currentVer, const char* latestVer, bool dataChanged);
bool isUpdateAvailable();
std::string getCurrentVersion();
std::string getLatestVersion();
bool isDataUpdateIncluded();
bool hasShownUpdatePrompt();
void markUpdatePromptShown();
void setUpdatePromptActive(bool active);
void requestReloadToUpdate();

// Keep API compatibility; overlay no longer opens a separate floating popup over official menus.
bool isMenuOpen();
void closeMenu();

// Register the active WebSettingsScreen's Fullscreen button rect (in GUI coords) so DOM mouseup/touchend
// can invoke browser requestFullscreen() synchronously inside the user gesture.
void setFullscreenButtonHotspot(Screen* owner, float x, float y, float w, float h);
void clearFullscreenButtonHotspot(Screen* owner);

// Register PauseScreen's "Back to game" button rect so desktop mouseup can close the menu and
// request pointer lock synchronously inside the same browser click gesture.
void setBackToGameHotspot(Screen* owner, float x, float y, float w, float h);
void clearBackToGameHotspot(Screen* owner);

// Register ChatScreen's Send & Back button rects so desktop clicks send/close and lock pointer in 1 click.
void setChatActionHotspots(Screen* owner, float sendX, float sendY, float sendW, float sendH,
	float backX, float backY, float backW, float backH);
void clearChatActionHotspots(Screen* owner);

// Call synchronously inside DOM pointer/touch callbacks (pixel coordinates in canvas backing store).
// Returns true if the overlay consumed the event so it shouldn't pass through to the game.
bool handlePointerDown(NinecraftApp* mc, int16_t px, int16_t py);
bool handlePointerMove(NinecraftApp* mc, int16_t px, int16_t py);
bool handlePointerUp(NinecraftApp* mc, int16_t px, int16_t py);

// Returns true if Escape was consumed.
bool handleEscape();

// Render read-only FPS/Network HUD (clear of official Chat button) and mobile-only native Pause button.
void render(NinecraftApp* mc);

// Returns bitmask (bit0=inWorld && levelGenerated && !hideGUI, bit1=touchscreen) and fills out4 with
// normalized [x, y, w, h] (0..1 of canvas) of the top-right touch mic icon slot between [Pause ||] and [Chat].
int getVoiceHudState(NinecraftApp* mc, float* out4);
// Visual state of the native spritesheet touch mic icon: 0=hidden, 1=idle, 2=recording(pressed+red), 3=sending/talking(green), 4=live_on, 5=live_muted
void setVoiceUiState(int state);

} // namespace WebOverlayUI

// Native MCPE Screen for web-specific settings (Show FPS, Network Info, Fullscreen, Switch Account)
Screen* oldpe_create_web_settings_screen(bool inWorld);
// Native MCPE dialog prompting player to refresh when a newer client version is deployed
Screen* oldpe_create_update_prompt_screen(bool returnToWorld);
