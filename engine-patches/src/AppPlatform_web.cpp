#include <AppPlatform.hpp>
#include <AppContext.hpp>
#include <NinecraftApp.hpp>
#include <Options.hpp>
#include <unigl.hpp>
#include <gl4esinit.h>
#include <stb_image.h>
#include <input/Mouse.hpp>
#include <input/Keyboard.hpp>
#include <input/Multitouch.hpp>
#include <input/KeyboardInput.hpp>
#include <input/TouchscreenInput.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/User.hpp>
#include <inventory/Inventory.hpp>
#include <item/ItemInstance.hpp>
#include <level/Level.hpp>
#include <level/gen/ChunkSource.hpp>
#include <gui/Screen.hpp>
#include <gui/screens/ProgressScreen.hpp>
#include <network/PingedCompatibleServer.hpp>
#include <network/mco/LoginInformation.hpp>
#include <sound/SoundDesc.hpp>
#include <sound/SoundEngine.hpp>
#include <sounddata.hpp>
#include <pcm_data.h>
#include "WebOverlayUI.hpp"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

// ---- Minimal zero-dependency RIFF WAV loader (replaces SDL_LoadWAV) ----
static void loadSoundWav(const char* name, char_t** bufptr, SoundDesc* desc) {
	std::string path = std::string("/sounds/") + name + ".wav";
	FILE* f = fopen(path.c_str(), "rb");
	if(!f) {
		return;
	}
	fseek(f, 0, SEEK_END);
	long fileSize = ftell(f);
	fseek(f, 0, SEEK_SET);
	if(fileSize < 44) {
		fclose(f);
		return;
	}
	uint8_t* raw = (uint8_t*)malloc(fileSize);
	if(!raw) {
		fclose(f);
		return;
	}
	fread(raw, 1, fileSize, f);
	fclose(f);

	if(memcmp(raw, "RIFF", 4) != 0 || memcmp(raw + 8, "WAVE", 4) != 0) {
		free(raw);
		return;
	}

	uint16_t channels = 1;
	uint32_t sampleRate = 22050;
	uint16_t bitsPerSample = 16;
	const uint8_t* pcmPtr = nullptr;
	uint32_t pcmLen = 0;

	long pos = 12;
	while(pos + 8 <= fileSize) {
		const uint8_t* ch = raw + pos;
		uint32_t chunkSize = (uint32_t)ch[4] | ((uint32_t)ch[5] << 8) | ((uint32_t)ch[6] << 16) | ((uint32_t)ch[7] << 24);
		if(pos + 8 + (long)chunkSize > fileSize) break;
		if(memcmp(ch, "fmt ", 4) == 0 && chunkSize >= 16) {
			channels = (uint16_t)ch[10] | ((uint16_t)ch[11] << 8);
			sampleRate = (uint32_t)ch[12] | ((uint32_t)ch[13] << 8) | ((uint32_t)ch[14] << 16) | ((uint32_t)ch[15] << 24);
			bitsPerSample = (uint16_t)ch[22] | ((uint16_t)ch[23] << 8);
		} else if(memcmp(ch, "data", 4) == 0) {
			pcmPtr = ch + 8;
			pcmLen = chunkSize;
			break;
		}
		pos += 8 + chunkSize + (chunkSize & 1);
	}

	if(!pcmPtr || pcmLen == 0) {
		free(raw);
		return;
	}

	int bps = (bitsPerSample <= 8) ? 1 : 2;
	*bufptr = (char_t*)malloc(pcmLen + sizeof(int32_t) * 4);
	((int32_t*)*bufptr)[0] = channels;
	((int32_t*)*bufptr)[1] = bps;
	((int32_t*)*bufptr)[2] = (int32_t)sampleRate;
	((int32_t*)*bufptr)[3] = (int32_t)(pcmLen / (bps * channels));
	memcpy(*bufptr + 16, pcmPtr, pcmLen);
	*desc = SoundDesc(*bufptr);
	free(raw);
}

void oldpe_load_custom_sound_wav(const char* name, char_t** bufptr, SoundDesc* desc) {
	loadSoundWav(name, bufptr, desc);
}

static void loadAllDynamicSounds() {
#ifdef DYNAMICSOUNDS
	loadSoundWav("fuse", &PCM_fuse, &SA_fuse);
	loadSoundWav("eat3", &PCM_eat3, &SA_eat3);
	loadSoundWav("eat2", &PCM_eat2, &SA_eat2);
	loadSoundWav("eat1", &PCM_eat1, &SA_eat1);
	loadSoundWav("creeperdeath", &PCM_creeperdeath, &SA_creeperdeath);
	loadSoundWav("creeper4", &PCM_creeper4, &SA_creeper4);
	loadSoundWav("creeper3", &PCM_creeper3, &SA_creeper3);
	loadSoundWav("creeper2", &PCM_creeper2, &SA_creeper2);
	loadSoundWav("creeper1", &PCM_creeper1, &SA_creeper1);
	loadSoundWav("spiderdeath", &PCM_spiderdeath, &SA_spiderdeath);
	loadSoundWav("spider4", &PCM_spider4, &SA_spider4);
	loadSoundWav("spider3", &PCM_spider3, &SA_spider3);
	loadSoundWav("spider2", &PCM_spider2, &SA_spider2);
	loadSoundWav("spider1", &PCM_spider1, &SA_spider1);
	loadSoundWav("skeletonhurt4", &PCM_skeletonhurt4, &SA_skeletonhurt4);
	loadSoundWav("skeletonhurt3", &PCM_skeletonhurt3, &SA_skeletonhurt3);
	loadSoundWav("skeletonhurt2", &PCM_skeletonhurt2, &SA_skeletonhurt2);
	loadSoundWav("skeletonhurt1", &PCM_skeletonhurt1, &SA_skeletonhurt1);
	loadSoundWav("skeletondeath", &PCM_skeletondeath, &SA_skeletondeath);
	loadSoundWav("skeleton3", &PCM_skeleton3, &SA_skeleton3);
	loadSoundWav("skeleton2", &PCM_skeleton2, &SA_skeleton2);
	loadSoundWav("skeleton1", &PCM_skeleton1, &SA_skeleton1);
	loadSoundWav("fallsmall", &PCM_fallsmall, &SA_fallsmall);
	loadSoundWav("fallbig2", &PCM_fallbig2, &SA_fallbig2);
	loadSoundWav("fallbig1", &PCM_fallbig1, &SA_fallbig1);
	loadSoundWav("bowhit4", &PCM_bowhit4, &SA_bowhit4);
	loadSoundWav("bowhit3", &PCM_bowhit3, &SA_bowhit3);
	loadSoundWav("bowhit2", &PCM_bowhit2, &SA_bowhit2);
	loadSoundWav("bowhit1", &PCM_bowhit1, &SA_bowhit1);
	loadSoundWav("bow", &PCM_bow, &SA_bow);
	loadSoundWav("zpighurt2", &PCM_zpighurt2, &SA_zpighurt2);
	loadSoundWav("zpighurt1", &PCM_zpighurt1, &SA_zpighurt1);
	loadSoundWav("zpigdeath", &PCM_zpigdeath, &SA_zpigdeath);
	loadSoundWav("zpigangry4", &PCM_zpigangry4, &SA_zpigangry4);
	loadSoundWav("zpigangry3", &PCM_zpigangry3, &SA_zpigangry3);
	loadSoundWav("zpigangry2", &PCM_zpigangry2, &SA_zpigangry2);
	loadSoundWav("zpigangry1", &PCM_zpigangry1, &SA_zpigangry1);
	loadSoundWav("zpig4", &PCM_zpig4, &SA_zpig4);
	loadSoundWav("zpig3", &PCM_zpig3, &SA_zpig3);
	loadSoundWav("zpig2", &PCM_zpig2, &SA_zpig2);
	loadSoundWav("zpig1", &PCM_zpig1, &SA_zpig1);
	loadSoundWav("zombiehurt2", &PCM_zombiehurt2, &SA_zombiehurt2);
	loadSoundWav("zombiehurt1", &PCM_zombiehurt1, &SA_zombiehurt1);
	loadSoundWav("zombiedeath", &PCM_zombiedeath, &SA_zombiedeath);
	loadSoundWav("zombie3", &PCM_zombie3, &SA_zombie3);
	loadSoundWav("zombie2", &PCM_zombie2, &SA_zombie2);
	loadSoundWav("zombie1", &PCM_zombie1, &SA_zombie1);
	loadSoundWav("cowhurt3", &PCM_cowhurt3, &SA_cowhurt3);
	loadSoundWav("cowhurt2", &PCM_cowhurt2, &SA_cowhurt2);
	loadSoundWav("cowhurt1", &PCM_cowhurt1, &SA_cowhurt1);
	loadSoundWav("cow4", &PCM_cow4, &SA_cow4);
	loadSoundWav("cow3", &PCM_cow3, &SA_cow3);
	loadSoundWav("cow2", &PCM_cow2, &SA_cow2);
	loadSoundWav("cow1", &PCM_cow1, &SA_cow1);
	loadSoundWav("chickenhurt2", &PCM_chickenhurt2, &SA_chickenhurt2);
	loadSoundWav("chickenhurt1", &PCM_chickenhurt1, &SA_chickenhurt1);
	loadSoundWav("chicken3", &PCM_chicken3, &SA_chicken3);
	loadSoundWav("chicken2", &PCM_chicken2, &SA_chicken2);
	loadSoundWav("pigdeath", &PCM_pigdeath, &SA_pigdeath);
	loadSoundWav("pig3", &PCM_pig3, &SA_pig3);
	loadSoundWav("pig2", &PCM_pig2, &SA_pig2);
	loadSoundWav("pig1", &PCM_pig1, &SA_pig1);
	loadSoundWav("sheep3", &PCM_sheep3, &SA_sheep3);
	loadSoundWav("sheep2", &PCM_sheep2, &SA_sheep2);
	loadSoundWav("sheep1", &PCM_sheep1, &SA_sheep1);
	loadSoundWav("ignite", &PCM_ignite, &SA_ignite);
	loadSoundWav("fire", &PCM_fire, &SA_fire);
	loadSoundWav("burp", &PCM_burp, &SA_burp);
	loadSoundWav("break", &PCM_break, &SA_break);
	loadSoundWav("glass3", &PCM_glass3, &SA_glass3);
	loadSoundWav("glass2", &PCM_glass2, &SA_glass2);
	loadSoundWav("glass1", &PCM_glass1, &SA_glass1);
	loadSoundWav("chestopen", &PCM_chestopen, &SA_chestopen);
	loadSoundWav("chestclosed", &PCM_chestclosed, &SA_chestclosed);
	loadSoundWav("door_close", &PCM_door_close, &SA_door_close);
	loadSoundWav("door_open", &PCM_door_open, &SA_door_open);
	loadSoundWav("hurt", &PCM_hurt, &SA_hurt);
	loadSoundWav("pop2", &PCM_pop2, &SA_pop2);
	loadSoundWav("pop", &PCM_pop, &SA_pop);
	loadSoundWav("splash", &PCM_splash, &SA_splash);
	loadSoundWav("explode", &PCM_explode, &SA_explode);
	loadSoundWav("click", &PCM_click, &SA_click);
	loadSoundWav("wood4", &PCM_wood4, &SA_wood4);
	loadSoundWav("wood3", &PCM_wood3, &SA_wood3);
	loadSoundWav("wood2", &PCM_wood2, &SA_wood2);
	loadSoundWav("wood1", &PCM_wood1, &SA_wood1);
	loadSoundWav("stone4", &PCM_stone4, &SA_stone4);
	loadSoundWav("stone3", &PCM_stone3, &SA_stone3);
	loadSoundWav("stone2", &PCM_stone2, &SA_stone2);
	loadSoundWav("stone1", &PCM_stone1, &SA_stone1);
	loadSoundWav("sand4", &PCM_sand4, &SA_sand4);
	loadSoundWav("sand3", &PCM_sand3, &SA_sand3);
	loadSoundWav("sand2", &PCM_sand2, &SA_sand2);
	loadSoundWav("sand1", &PCM_sand1, &SA_sand1);
	loadSoundWav("gravel4", &PCM_gravel4, &SA_gravel4);
	loadSoundWav("gravel3", &PCM_gravel3, &SA_gravel3);
	loadSoundWav("gravel2", &PCM_gravel2, &SA_gravel2);
	loadSoundWav("gravel1", &PCM_gravel1, &SA_gravel1);
	loadSoundWav("grass4", &PCM_grass4, &SA_grass4);
	loadSoundWav("grass3", &PCM_grass3, &SA_grass3);
	loadSoundWav("grass2", &PCM_grass2, &SA_grass2);
	loadSoundWav("grass1", &PCM_grass1, &SA_grass1);
	loadSoundWav("cloth4", &PCM_cloth4, &SA_cloth4);
	loadSoundWav("cloth3", &PCM_cloth3, &SA_cloth3);
	loadSoundWav("cloth2", &PCM_cloth2, &SA_cloth2);
	loadSoundWav("cloth1", &PCM_cloth1, &SA_cloth1);
#endif
}

struct AppPlatform_web : AppPlatform {
	int32_t screenWidth = 854;
	int32_t screenHeight = 480;
	bool touchMode = false;

	virtual std::string getImagePath(const std::string& name, bool_t) override {
		return "/assets/images/" + name;
	}

	virtual AssetFile readAssetFile(const std::string& path) override {
		return AppPlatform::readAssetFile("/assets/" + path);
	}

	virtual void loadPNG(ImageData& data, const std::string& path, bool_t) override {
		int32_t channels = 0;
		uint8_t* pixels = stbi_load(path.c_str(), &data.width, &data.height, &channels, STBI_rgb_alpha);
		if(!pixels) {
			printf("[OldPE] failed to load image: %s\n", path.c_str());
			data.pixels = nullptr;
			data.width = 0;
			data.height = 0;
			return;
		}
		data.field_C = 0; // RGBA
		data.pixels = pixels;
	}

	virtual int32_t getScreenWidth(void) override {
		return screenWidth;
	}

	virtual int32_t getScreenHeight(void) override {
		return screenHeight;
	}

	virtual bool supportsTouchscreen() override {
		return touchMode;
	}

	virtual float getPixelsPerMillimeter(void) override {
		return (touchMode && screenWidth < 1100) ? 6.5f : 10.0f;
	}

	virtual LoginInformation getLoginInformation(void) override {
		return LoginInformation();
	}

	virtual void showKeyboard(const std::string& initialText, int32_t maxLen, bool_t numbersOnly) override {
		this->keyboardShown = 1;
		EM_ASM({
			if (window.OldPEIME && window.OldPEIME.show) {
				window.OldPEIME.show(UTF8ToString($0), $1, !!$2);
			}
		}, initialText.c_str(), maxLen, numbersOnly ? 1 : 0);
	}

	virtual void hideKeyboard(void) override {
		this->keyboardShown = 0;
		EM_ASM({
			if (window.OldPEIME && window.OldPEIME.hide) {
				window.OldPEIME.hide();
			}
		});
	}

	virtual void updateTextBoxText(const std::string& text) override {
		EM_ASM({
			if (window.OldPEIME && window.OldPEIME.syncText) {
				window.OldPEIME.syncText(UTF8ToString($0));
			}
		}, text.c_str());
	}
};

static AppPlatform_web g_platform;
static NinecraftApp* g_mc = nullptr;
static EMSCRIPTEN_WEBGL_CONTEXT_HANDLE g_glCtx = 0;
static bool g_pointerLocked = false;
static bool g_started = false;
static bool g_expectInvScreen = false;
static Screen* g_invScreenPtr = nullptr;
static float g_keyboardInsetRatio = 0.0f;
static double g_lastPointerLockReqMs = 0.0;
static float g_pendingWheelY = 0.0f;
static int g_ignoreLockMoveEvents = 0;
static bool g_rightMouseHeld = false;
static double g_nextRightRepeatMs = 0.0;
static bool g_virtualCursorActive = false;
static float g_vCursorX = 0.0f;
static float g_vCursorY = 0.0f;
static double g_suppressEscPauseUntilMs = 0.0;
static double g_lastPointerUnlockMs = -10000.0;
static bool g_escKeyLocked = false;

static void setEscapeKeyboardLock(bool enable) {
	if(enable == g_escKeyLocked) return;
	g_escKeyLocked = enable;
	EM_ASM({
		try {
			const kb = navigator.keyboard;
			if (!kb) return;
			if ($0) {
				if (document.fullscreenElement && typeof kb.lock === 'function') {
					const p = kb.lock(['Escape']);
					if (p && typeof p.catch === 'function') p.catch(() => {});
				}
			} else if (typeof kb.unlock === 'function') {
				kb.unlock();
			}
		} catch {}
	}, enable ? 1 : 0);
}

bool oldpe_is_pointer_locked() {
	return g_pointerLocked;
}

bool oldpe_get_virtual_cursor(float* outX, float* outY) {
	if(!g_virtualCursorActive || !g_pointerLocked) return false;
	if(outX) *outX = g_vCursorX;
	if(outY) *outY = g_vCursorY;
	return true;
}

void oldpe_notify_chat_closed() {
	g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
}

static bool shouldUseVirtualCursorScreen() {
	if(!g_mc || g_mc->useTouchscreen()) return false;
	if(!g_mc->level || !g_mc->levelGenerated) return false;
	if(!g_mc->currentScreen) return false;
	if(g_platform.keyboardShown) return false;
	return g_mc->currentScreen->wantsVirtualCursor() != 0;
}

static void resetStaleMousePosition() {
	Mouse::_instance.mouseX = -1000;
	Mouse::_instance.mouseY = -1000;
	Mouse::_instance.prevMouseX = -1000;
	Mouse::_instance.prevMouseY = -1000;
}

float oldpe_peek_wheel_y() {
	return g_pendingWheelY;
}

float oldpe_consume_wheel_y() {
	float v = g_pendingWheelY;
	g_pendingWheelY = 0.0f;
	return v;
}

static void requestPointerLockNow(bool force = false) {
	if(!g_mc || g_mc->useTouchscreen() || g_pointerLocked || WebOverlayUI::isMenuOpen()) return;
	if(!g_mc->mouseGrabbed || g_mc->currentScreen) return;
	double now = emscripten_get_now();
	if(!force && (now - g_lastPointerLockReqMs < 120.0)) return;
	g_lastPointerLockReqMs = now;
	EM_ASM({
		const c = document.getElementById('canvas');
		if (!c || document.pointerLockElement === c) return;
		try {
			const req = c.requestPointerLock || c.mozRequestPointerLock || c.webkitRequestPointerLock;
			if (req) {
				const p = req.call(c);
				if (p && typeof p.catch === 'function') p.catch(() => {});
			}
		} catch {}
	});
}

float oldpe_get_keyboard_inset_ratio() {
	return g_keyboardInsetRatio;
}
extern void oldpe_set_next_chat_initial_text(const char* text);
static constexpr int LB_KEY = 102;
static constexpr int RB_KEY = 103;

static void APIENTRY_GL4ES web_getMainFBSize(int* width, int* height) {
	if(width) *width = g_platform.screenWidth;
	if(height) *height = g_platform.screenHeight;
}

static void* APIENTRY_GL4ES web_getProcAddress(const char* name) {
	return (void*)emscripten_webgl_get_proc_address(name);
}

static void releaseAllHeldKeys();

static int mapKeyCode(const char* code, Minecraft* mc) {
	if(!code || !mc) return 0;
	if(strcmp(code, "KeyW") == 0 || strcmp(code, "ArrowUp") == 0) return mc->options.keyForward.keyCode;
	if(strcmp(code, "KeyS") == 0 || strcmp(code, "ArrowDown") == 0) return mc->options.keyBack.keyCode;
	if(strcmp(code, "KeyA") == 0 || strcmp(code, "ArrowLeft") == 0) return mc->options.keyLeft.keyCode;
	if(strcmp(code, "KeyD") == 0 || strcmp(code, "ArrowRight") == 0) return mc->options.keyRight.keyCode;
	if(strcmp(code, "Space") == 0) return mc->options.keyJump.keyCode;
	if(strcmp(code, "ShiftLeft") == 0 || strcmp(code, "ShiftRight") == 0) return mc->options.keySneak.keyCode;
	if(strcmp(code, "KeyE") == 0) return 100;
	if(strcmp(code, "Backspace") == 0) return 8;
	if(strcmp(code, "Enter") == 0) return 13;
	return 0;
}

static EM_BOOL onKeyEvent(int eventType, const EmscriptenKeyboardEvent* e, void*) {
	if(!g_mc) return EM_FALSE;
	if(EM_ASM_INT({
		const el = document.activeElement;
		return (el && (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA')) ? 1 : 0;
	})) {
		return EM_FALSE;
	}
	bool pressed = (eventType == EMSCRIPTEN_EVENT_KEYDOWN);
	bool isRepeat = (e->repeat != 0);

	// Text entry mode when keyboardShown is true (world name, seed, chat, signs)
	if(pressed && g_platform.keyboardShown && e->key[0] != 0 && e->key[1] == 0 && !e->ctrlKey && !e->metaKey && !e->altKey) {
		Keyboard::feedText(e->key, 0);
		return EM_TRUE;
	}

	if(strcmp(e->code, "Tab") == 0) {
		return EM_TRUE;
	}
	if(strcmp(e->code, "Escape") == 0) {
		if(pressed && !isRepeat) {
			if(WebOverlayUI::handleEscape()) {
				return EM_TRUE;
			}
			bool hadScreen = (g_mc->currentScreen != nullptr);
			if(!hadScreen && emscripten_get_now() < g_suppressEscPauseUntilMs) {
				return EM_TRUE;
			}
			bool wasVirtual = g_virtualCursorActive;
			g_mc->handleBack(0);
			if(hadScreen && !g_mc->currentScreen) {
				g_virtualCursorActive = false;
				setEscapeKeyboardLock(false);
				g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
				if(wasVirtual && g_pointerLocked) {
					// Fullscreen Keyboard Lock preserved pointer lock: resume look instantly
					g_ignoreLockMoveEvents = 2;
				} else if(g_mc->mouseGrabbed && !g_mc->useTouchscreen() && !g_pointerLocked && !WebOverlayUI::isMenuOpen()) {
					// Re-lock immediately when closing Pause/Menu/Inventory with Esc
					// (if within browser's ~1.25s post-Esc cooldown, the promise silently rejects
					// and the next movement keypress or click auto-locks seamlessly).
					requestPointerLockNow(true);
				}
			}
		}
		return EM_TRUE;
	}
	if(strcmp(e->code, "F3") == 0) {
		if(pressed && !isRepeat) WebOverlayUI::setShowFps(!WebOverlayUI::getShowFps());
		return EM_TRUE;
	}

	// Block gameplay keys while the native OldPE popup menu is open
	if(WebOverlayUI::isMenuOpen()) {
		return EM_TRUE;
	}

	// If player returned to gameplay (e.g. after pressing Esc in Inventory/Pause) and browser
	// had released pointer lock, automatically re-lock on any gameplay keypress once cooldown passes.
	if(pressed && !g_mc->currentScreen && g_mc->mouseGrabbed && !g_mc->useTouchscreen() && !g_pointerLocked
		&& strcmp(e->code, "KeyT") != 0 && strcmp(e->code, "KeyE") != 0 && strcmp(e->code, "Slash") != 0
		&& strcmp(e->code, "NumpadDivide") != 0 && strcmp(e->key, "/") != 0) {
		double now = emscripten_get_now();
		if(!isRepeat || (now - g_lastPointerUnlockMs >= 1150.0 && now - g_lastPointerLockReqMs >= 250.0)) {
			requestPointerLockNow(!isRepeat);
		}
	}

	if(strcmp(e->code, "F5") == 0 && g_mc->player && !g_mc->currentScreen) {
		if(pressed && !isRepeat) g_mc->options.toggle(&Options::Option::THIRD_PERSON, 0);
		return EM_TRUE;
	}
	if(strcmp(e->code, "KeyT") == 0 && !g_mc->currentScreen && g_mc->player && pressed && !isRepeat && !e->ctrlKey && !e->metaKey && !e->altKey) {
		releaseAllHeldKeys();
		g_virtualCursorActive = false;
		oldpe_set_next_chat_initial_text("");
		g_mc->screenChooser.setScreen(CHAT_SCREEN);
		if(g_pointerLocked) emscripten_exit_pointerlock();
		return EM_TRUE;
	}
	if((((strcmp(e->code, "Slash") == 0 && !e->shiftKey) || strcmp(e->code, "NumpadDivide") == 0 || strcmp(e->key, "/") == 0))
		&& !g_mc->currentScreen && g_mc->player && pressed && !isRepeat && !e->ctrlKey && !e->metaKey && !e->altKey) {
		releaseAllHeldKeys();
		g_virtualCursorActive = false;
		oldpe_set_next_chat_initial_text("/");
		g_mc->screenChooser.setScreen(CHAT_SCREEN);
		if(g_pointerLocked) emscripten_exit_pointerlock();
		return EM_TRUE;
	}
	if(strcmp(e->code, "KeyQ") == 0 && !g_mc->currentScreen && g_mc->player && pressed && !isRepeat) {
		if(g_mc->isCreativeMode()) {
			return EM_TRUE;
		}
		Inventory* inv = g_mc->player->inventory;
		if(inv) {
			int32_t selSlot = inv->selectedSlot;
			if(e->ctrlKey || e->metaKey) {
				inv->dropSlot(selSlot, 0, 0);
			} else {
				int32_t realSlot = (selSlot >= 0 && selSlot < inv->getLinkedSlotsCount()) ? inv->linkedSlots[selSlot].field_0 : selSlot;
				ItemInstance* item = inv->getItem(realSlot);
				if(item && !item->isNull() && item->count > 0) {
					if(item->count <= 1) {
						inv->dropSlot(selSlot, 0, 0);
					} else {
						ItemInstance one(*item);
						one.count = 1;
						g_mc->player->drop(&one, 0);
						item->count -= 1;
					}
				}
			}
		}
		return EM_TRUE;
	}
	if(strcmp(e->code, "KeyE") == 0 && pressed && !isRepeat && g_mc->level && !g_platform.keyboardShown) {
		if(g_mc->currentScreen) {
			bool canCloseWithE = (g_mc->currentScreen.get() == g_invScreenPtr)
				|| (g_mc->player && g_mc->player->currentContainer != nullptr)
				|| (g_mc->currentScreen->wantsVirtualCursor() != 0);
			if(canCloseWithE) {
				g_invScreenPtr = nullptr;
				g_mc->handleBack(0);
				if(!g_mc->currentScreen) {
					if(g_virtualCursorActive) {
						g_virtualCursorActive = false;
						setEscapeKeyboardLock(false);
						g_ignoreLockMoveEvents = 2;
					} else {
						requestPointerLockNow(true);
					}
				}
				return EM_TRUE;
			}
		} else {
			releaseAllHeldKeys();
			g_expectInvScreen = true;
		}
	}
	if((strcmp(e->code, "ShiftLeft") == 0 || strcmp(e->code, "ShiftRight") == 0) && g_mc->player) {
		if(!g_mc->currentScreen || !pressed) {
			if(!isRepeat || !pressed) {
				Keyboard::feed(g_mc->options.keySneak.keyCode, pressed ? 1 : 0);
			}
		}
		return EM_TRUE;
	}
	if(strncmp(e->code, "Digit", 5) == 0 && e->code[5] >= '1' && e->code[5] <= '8' && pressed && !isRepeat) {
		if(g_mc->player && !g_platform.keyboardShown && (!g_mc->currentScreen || g_mc->currentScreen->hasHotbar())) {
			int slot = e->code[5] - '1';
			int maxSlot = g_mc->gui.getNumSlots() - 1;
			if(maxSlot < 1) maxSlot = 1;
			if(slot < maxSlot) {
				g_mc->player->inventory->selectSlot(slot);
				g_mc->gui.resetItemNameOverlay();
			}
			return EM_TRUE;
		}
	}

	int k = mapKeyCode(e->code, g_mc);
	if(k) {
		if(pressed && isRepeat && k != 8) {
			return EM_TRUE;
		}
		Keyboard::feed(k, pressed ? 1 : 0);
		return EM_TRUE;
	}
	return EM_FALSE;
}

static double g_cssWidth = 0;
static double g_cssHeight = 0;

static void refreshCanvasCssSize() {
	double cssW = 0, cssH = 0;
	emscripten_get_element_css_size("#canvas", &cssW, &cssH);
	if(cssW > 0 && cssH > 0) {
		g_cssWidth = cssW;
		g_cssHeight = cssH;
	}
}

static void canvasCoordsFromClient(double targetX, double targetY, int16_t& outX, int16_t& outY) {
	if(g_cssWidth <= 0 || g_cssHeight <= 0) {
		refreshCanvasCssSize();
	}
	double cssW = (g_cssWidth > 0) ? g_cssWidth : (double)g_platform.screenWidth;
	double cssH = (g_cssHeight > 0) ? g_cssHeight : (double)g_platform.screenHeight;
	int x = (int)(targetX * ((double)g_platform.screenWidth / cssW));
	int y = (int)(targetY * ((double)g_platform.screenHeight / cssH));
	if(x < 0) x = 0;
	if(y < 0) y = 0;
	if(x >= g_platform.screenWidth) x = g_platform.screenWidth - 1;
	if(y >= g_platform.screenHeight) y = g_platform.screenHeight - 1;
	outX = (int16_t)x;
	outY = (int16_t)y;
}

static EM_BOOL onMouseMove(int, const EmscriptenMouseEvent* e, void*) {
	if(!g_mc) return EM_FALSE;
	if(g_pointerLocked && g_virtualCursorActive) {
		long rx = e->movementX;
		long ry = e->movementY;
		if(rx >= -220 && rx <= 220 && ry >= -220 && ry <= 220) {
			if(g_cssWidth <= 0 || g_cssHeight <= 0) refreshCanvasCssSize();
			float sx = (g_cssWidth > 0) ? ((float)g_platform.screenWidth / (float)g_cssWidth) : 1.0f;
			float sy = (g_cssHeight > 0) ? ((float)g_platform.screenHeight / (float)g_cssHeight) : 1.0f;
			if(sx < 1.0f) sx = 1.0f;
			if(sx > 2.0f) sx = 2.0f;
			if(sy < 1.0f) sy = 1.0f;
			if(sy > 2.0f) sy = 2.0f;
			g_vCursorX += (float)rx * sx;
			g_vCursorY += (float)ry * sy;
			float maxX = (float)(g_platform.screenWidth > 1 ? g_platform.screenWidth - 1 : 0);
			float maxY = (float)(g_platform.screenHeight > 1 ? g_platform.screenHeight - 1 : 0);
			if(g_vCursorX < 0.0f) g_vCursorX = 0.0f;
			if(g_vCursorY < 0.0f) g_vCursorY = 0.0f;
			if(g_vCursorX > maxX) g_vCursorX = maxX;
			if(g_vCursorY > maxY) g_vCursorY = maxY;
		}
		Mouse::feed(0, 0, (int16_t)g_vCursorX, (int16_t)g_vCursorY, 0, 0);
		return EM_TRUE;
	}
	int16_t mx = 0, my = 0;
	if(g_pointerLocked) {
		// While pointer-locked for 3D look, do not feed frozen pre-lock targetX/Y into Mouse::mouseX/Y
		mx = (int16_t)(g_platform.screenWidth / 2);
		my = (int16_t)(g_platform.screenHeight / 2);
	} else {
		canvasCoordsFromClient(e->targetX, e->targetY, mx, my);
		if(WebOverlayUI::handlePointerMove(g_mc, mx, my)) {
			return EM_TRUE;
		}
	}
	int16_t dx = 0;
	int16_t dy = 0;
	if(g_pointerLocked) {
		if(g_ignoreLockMoveEvents > 0) {
			--g_ignoreLockMoveEvents;
		} else {
			long rx = e->movementX;
			long ry = e->movementY;
			// Discard Chrome/Edge pointer-lock single-frame spike glitches (e.g. +/-1000px jumps)
			if(rx >= -220 && rx <= 220 && ry >= -220 && ry <= 220) {
				if(rx < -180) rx = -180;
				if(rx > 180) rx = 180;
				if(ry < -180) ry = -180;
				if(ry > 180) ry = 180;
				dx = (int16_t)rx;
				dy = (int16_t)ry;
			}
		}
	}
	Mouse::feed(0, 0, mx, my, dx, dy);
	return EM_TRUE;
}

static EM_BOOL onMouseButton(int eventType, const EmscriptenMouseEvent* e, void*) {
	if(!g_mc) return EM_FALSE;
	bool down = (eventType == EMSCRIPTEN_EVENT_MOUSEDOWN);
	int16_t mx = 0, my = 0;
	if(g_pointerLocked && g_virtualCursorActive) {
		mx = (int16_t)g_vCursorX;
		my = (int16_t)g_vCursorY;
	} else {
		canvasCoordsFromClient(e->targetX, e->targetY, mx, my);
	}

	// Let native top-left menu trigger & popup consume clicks when cursor isn't pointer-locked.
	// Running handlePointerUp synchronously here preserves browser user-gesture activation for Fullscreen!
	if(!g_pointerLocked && e->button == 0) {
		if(down) {
			if(WebOverlayUI::handlePointerDown(g_mc, mx, my)) return EM_TRUE;
		} else {
			bool wasMenuOpen = WebOverlayUI::isMenuOpen();
			bool hadScreen = (g_mc->currentScreen != nullptr);
			if(WebOverlayUI::handlePointerUp(g_mc, mx, my)) {
				if((wasMenuOpen && !WebOverlayUI::isMenuOpen()) || (hadScreen && !g_mc->currentScreen)) {
					g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
					requestPointerLockNow(true);
				}
				return EM_TRUE;
			}
		}
	}

	// Request pointer lock when clicking inside an active world
	if(down && g_mc->mouseGrabbed && !g_mc->useTouchscreen() && !g_pointerLocked && !WebOverlayUI::isMenuOpen()) {
		requestPointerLockNow(true);
		return EM_TRUE;
	}

	if(!g_virtualCursorActive && g_mc->mouseGrabbed && !g_mc->useTouchscreen() && (e->button == 0 || e->button == 2)) {
		int key = (e->button == 0) ? LB_KEY : RB_KEY;
		if(e->button == 2) {
			g_rightMouseHeld = down;
			g_nextRightRepeatMs = down ? (emscripten_get_now() + 220.0) : 0.0;
		}
		if(down && !Keyboard::_states[key]) {
			Keyboard::feed(key, 1);
		} else if(!down && Keyboard::_states[key]) {
			Keyboard::feed(key, 0);
		}
		return EM_TRUE;
	}
	if(!down && e->button == 2) {
		g_rightMouseHeld = false;
	}

	if(e->button == 0 || e->button == 2) {
		Mouse::feed(e->button == 0 ? 1 : 2, down ? 1 : 0, mx, my);
		return EM_TRUE;
	}
	return EM_FALSE;
}

static void cycleHotbarSlot(int delta) {
	if(!g_mc || !g_mc->player || !g_mc->player->inventory) return;
	int maxSlot = g_mc->gui.getNumSlots() - 1;
	if(maxSlot < 1) maxSlot = 1;
	int newslot = g_mc->player->inventory->selectedSlot + delta;
	if(newslot < 0) newslot = maxSlot - 1;
	if(newslot >= maxSlot) newslot = 0;
	g_mc->player->inventory->selectSlot(newslot);
	g_mc->gui.resetItemNameOverlay();
}

static EM_BOOL onWheel(int, const EmscriptenWheelEvent* e, void*) {
	if(!g_mc) return EM_FALSE;
	if(WebOverlayUI::isMenuOpen()) return EM_TRUE;
	if(e->deltaY == 0.0) return EM_TRUE;
	if(g_mc->currentScreen) {
		g_pendingWheelY += (float)e->deltaY;
		return EM_TRUE;
	}
	if(!g_mc->player) return EM_FALSE;
	cycleHotbarSlot((e->deltaY > 0.0) ? 1 : -1);
	return EM_TRUE;
}

static void releaseAllHeldKeys() {
	g_rightMouseHeld = false;
	g_nextRightRepeatMs = 0.0;
	if(!g_mc) return;
	if(g_mc->player && g_mc->player->moveInput) {
		g_mc->player->moveInput->releaseAllKeys();
	}
	if(Keyboard::_states[LB_KEY]) Keyboard::feed(LB_KEY, 0);
	if(Keyboard::_states[RB_KEY]) Keyboard::feed(RB_KEY, 0);
	if(Mouse::isButtonDown(1)) Mouse::feed(1, 0, Mouse::getX(), Mouse::getY());
	if(Mouse::isButtonDown(2)) Mouse::feed(2, 0, Mouse::getX(), Mouse::getY());
}

static EM_BOOL onPointerLockChange(int, const EmscriptenPointerlockChangeEvent* e, void*) {
	bool wasLocked = g_pointerLocked;
	g_pointerLocked = e->isActive != 0;
	if(!wasLocked && g_pointerLocked) {
		g_ignoreLockMoveEvents = 2;
		if(g_virtualCursorActive) {
			setEscapeKeyboardLock(true);
		}
	}
	if(wasLocked && !g_pointerLocked && g_mc) {
		g_lastPointerUnlockMs = emscripten_get_now();
		setEscapeKeyboardLock(false);
		releaseAllHeldKeys();
		if(g_virtualCursorActive) {
			g_virtualCursorActive = false;
			if(g_mc->currentScreen && g_mc->currentScreen->wantsVirtualCursor()) {
				g_invScreenPtr = nullptr;
				g_mc->handleBack(0);
			}
			g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
		} else if(!g_mc->currentScreen && !g_mc->useTouchscreen() && !WebOverlayUI::isMenuOpen()) {
			if(emscripten_get_now() >= g_suppressEscPauseUntilMs) {
				g_mc->pauseGame(1);
			}
		}
	}
	return EM_TRUE;
}

static bool g_touchSlotUsed[12] = {false};
static long g_touchSlotId[12] = {0};

static char mapTouchSlot(long identifier, bool allocate, bool release) {
	for(int i = 0; i < 12; ++i) {
		if(g_touchSlotUsed[i] && g_touchSlotId[i] == identifier) {
			if(release) g_touchSlotUsed[i] = false;
			return (char)i;
		}
	}
	if(allocate) {
		for(int i = 0; i < 12; ++i) {
			if(!g_touchSlotUsed[i]) {
				g_touchSlotUsed[i] = true;
				g_touchSlotId[i] = identifier;
				return (char)i;
			}
		}
	}
	return (char)(((unsigned long)identifier) % 12);
}

static bool g_overlayTouchActive = false;
static long g_overlayTouchId = 0;

static EM_BOOL onTouchEvent(int eventType, const EmscriptenTouchEvent* e, void*) {
	if(!g_mc) return EM_FALSE;
	bool isStart = (eventType == EMSCRIPTEN_EVENT_TOUCHSTART);
	bool isMove = (eventType == EMSCRIPTEN_EVENT_TOUCHMOVE);
	bool isEnd = (!isStart && !isMove);

	for(int i = 0; i < e->numTouches; ++i) {
		const EmscriptenTouchPoint& t = e->touches[i];
		if(!t.isChanged) continue;
		int16_t tx = 0, ty = 0;
		canvasCoordsFromClient(t.targetX, t.targetY, tx, ty);

		// Intercept native top-left menu button & popup touches synchronously inside DOM gesture
		if(isStart && !g_overlayTouchActive) {
			if(WebOverlayUI::handlePointerDown(g_mc, tx, ty)) {
				g_overlayTouchActive = true;
				g_overlayTouchId = t.identifier;
				continue;
			}
		} else if(g_overlayTouchActive && t.identifier == g_overlayTouchId) {
			if(isMove) {
				WebOverlayUI::handlePointerMove(g_mc, tx, ty);
			} else if(isEnd) {
				WebOverlayUI::handlePointerUp(g_mc, tx, ty);
				g_overlayTouchActive = false;
			}
			continue;
		} else if(WebOverlayUI::isMenuOpen()) {
			continue;
		}

		char pid = mapTouchSlot(t.identifier, isStart, isEnd);
		if(isStart) {
			Mouse::feed(1, 1, tx, ty);
			Multitouch::feed(1, 1, tx, ty, pid);
		} else if(isMove) {
			Mouse::feed(0, 0, tx, ty);
			Multitouch::feed(0, 0, tx, ty, pid);
		} else {
			// Also notify WebOverlayUI on touch release so non-consuming hotspots (e.g. Fullscreen button) fire inside DOM gesture
			WebOverlayUI::handlePointerUp(g_mc, tx, ty);
			// On mobile touchend over MC's top-right chat icon, open ChatScreen synchronously
			// inside the DOM user gesture so iOS/Android immediately wake the soft keyboard!
			if(!g_mc->currentScreen && g_mc->player && g_mc->useTouchscreen() && g_mc->player->moveInput) {
				TouchscreenInput* ti = (TouchscreenInput*)g_mc->player->moveInput;
				if(ti->chatButton && ti->chatButton->isInside((float)tx, (float)ty)) {
					Mouse::feed(1, 0, tx, ty);
					Multitouch::feed(1, 0, tx, ty, pid);
					releaseAllHeldKeys();
					if(g_mc->soundEngine) {
						g_mc->soundEngine->playUI("random.click", 1.0f, 1.0f);
					}
					g_mc->screenChooser.setScreen(CHAT_SCREEN);
					return EM_FALSE;
				}
			}
			Mouse::feed(1, 0, tx, ty);
			Multitouch::feed(1, 0, tx, ty, pid);
		}
	}
	return EM_TRUE;
}

extern void oldpe_tesselator_begin_frame();
extern void oldpe_init_portal_support(NinecraftApp* mc);
extern void oldpe_init_jukebox_support(NinecraftApp* mc);
extern void oldpe_init_weather_support();
extern void oldpe_weather_reset();

static bool g_prevGrabbed = false;
static bool g_wasInWorld = false;
static Screen* g_prevScreen = nullptr;

static void flushWorldToMemfs() {
	if(!g_mc) return;
	if(g_mc->level && g_mc->levelGenerated && !g_mc->level->isClient) {
		ChunkSource* cs = g_mc->level->getChunkSource();
		if(cs) cs->saveAll(1);
		g_mc->level->savePlayers();
		g_mc->level->saveGame();
	}
}

static void triggerJsSaveSync(const char* reason) {
	EM_ASM({
		if (window.OldPESave && window.OldPESave.sync) {
			window.OldPESave.sync(UTF8ToString($0), false);
		}
	}, reason);
}

static void webMainLoop() {
	if(!g_mc) return;
	oldpe_tesselator_begin_frame();
	bool wantLockBefore = !g_mc->useTouchscreen() && !WebOverlayUI::isMenuOpen()
		&& (g_mc->mouseGrabbed || (g_pointerLocked && shouldUseVirtualCursorScreen()));
	if(!wantLockBefore && g_prevGrabbed && g_pointerLocked) {
		g_virtualCursorActive = false;
		emscripten_exit_pointerlock();
	}

	// Screens that return renderGameBehind() == 0 (Crafting, Chest, Furnace, Armor) skip
	// GameRenderer::renderLevel(), so explicitly reset scissor/viewport/clear buffers here
	// to prevent WebGL flicker or stale state artifacts across frames.
	if(g_mc->currentScreen && !g_mc->currentScreen->renderGameBehind()) {
		glDisable(GL_SCISSOR_TEST);
		glViewport(0, 0, g_mc->width, g_mc->height);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// Hold right-click continuous block placement on PC (200ms = 4 ticks, disabled while eating/drawing bow)
	if(g_rightMouseHeld) {
		if(!g_pointerLocked || g_virtualCursorActive || g_mc->currentScreen || !g_mc->player || g_mc->useTouchscreen() || WebOverlayUI::isMenuOpen()) {
			g_rightMouseHeld = false;
		} else if(!g_mc->player->isUsingItem()) {
			double now = emscripten_get_now();
			if(now >= g_nextRightRepeatMs) {
				g_nextRightRepeatMs = now + 200.0;
				Keyboard::feed(RB_KEY, 0);
				Keyboard::feed(RB_KEY, 1);
			}
		}
	}

	g_mc->update();
	if(g_pendingWheelY != 0.0f && g_mc->currentScreen && g_mc->currentScreen->hasHotbar()
		&& !WebOverlayUI::isMenuOpen() && g_mc->player && g_mc->player->inventory) {
		cycleHotbarSlot((g_pendingWheelY > 0.0f) ? 1 : -1);
	}
	g_pendingWheelY = 0.0f;

	bool wantVirtualCursor = g_pointerLocked && shouldUseVirtualCursorScreen();
	if(wantVirtualCursor && !g_virtualCursorActive) {
		g_virtualCursorActive = true;
		setEscapeKeyboardLock(true);
		g_vCursorX = (float)g_platform.screenWidth * 0.5f;
		g_vCursorY = (float)g_platform.screenHeight * 0.5f;
		releaseAllHeldKeys();
		Mouse::feed(0, 0, (int16_t)g_vCursorX, (int16_t)g_vCursorY, 0, 0);
	} else if(!wantVirtualCursor && g_virtualCursorActive) {
		g_virtualCursorActive = false;
		setEscapeKeyboardLock(false);
		g_ignoreLockMoveEvents = 2;
	}

	bool wantLockAfter = !g_mc->useTouchscreen() && !WebOverlayUI::isMenuOpen()
		&& (g_mc->mouseGrabbed || wantVirtualCursor);
	if(!wantLockAfter && g_pointerLocked) {
		emscripten_exit_pointerlock();
	} else if(g_mc->mouseGrabbed && !g_mc->useTouchscreen() && !WebOverlayUI::isMenuOpen() && !g_prevGrabbed && !g_pointerLocked) {
		requestPointerLockNow();
	}
	g_prevGrabbed = wantLockAfter;

	// Smart auto-save on Pause, Quit to Title, and menu transitions
	bool inWorld = (g_mc->level != nullptr && g_mc->levelGenerated != 0);
	Screen* curScreen = g_mc->currentScreen.get();
	if(g_prevScreen == nullptr && curScreen != nullptr && !g_virtualCursorActive) {
		resetStaleMousePosition();
	}
	if(g_expectInvScreen) {
		if(curScreen != nullptr) {
			g_invScreenPtr = curScreen;
			g_expectInvScreen = false;
		}
	} else if(curScreen != g_invScreenPtr) {
		g_invScreenPtr = nullptr;
	}
	if(inWorld && g_prevScreen == nullptr && curScreen != nullptr && curScreen->isPauseScreen()) {
		flushWorldToMemfs();
		triggerJsSaveSync("pause");
	} else if(g_wasInWorld && !inWorld) {
		// Minecraft::leaveGame() just wrote all chunks + level.dat + players to /data
		triggerJsSaveSync("quit");
	} else if(!inWorld && curScreen != g_prevScreen) {
		triggerJsSaveSync("menu");
	}
	g_wasInWorld = inWorld;
	g_prevScreen = curScreen;

	// When sitting on the Title / Disconnection screen (not inside a world), show the native MC
	// UpdatePromptScreen automatically once so players never accidentally reconnect with an old Wasm build.
	if(!inWorld && g_mc->level == nullptr && g_mc->serverSideNetworkHandler == nullptr && curScreen != nullptr
		&& WebOverlayUI::isUpdateAvailable() && !WebOverlayUI::hasShownUpdatePrompt()) {
		WebOverlayUI::markUpdatePromptShown();
		g_mc->setScreen(oldpe_create_update_prompt_screen(false));
	}

	WebOverlayUI::render(g_mc);
}

extern "C" {

EMSCRIPTEN_KEEPALIVE
void oldpe_set_textbox_text(const char* text) {
	if(!g_mc) return;
	g_mc->setTextboxText(text ? std::string(text) : std::string());
}

EMSCRIPTEN_KEEPALIVE
void oldpe_ime_submit() {
	if(!g_mc) return;
	if(g_mc->currentScreen) {
		g_mc->currentScreen->keyPressed(13);
		if(!g_mc->currentScreen) {
			g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
			requestPointerLockNow(true);
		}
		return;
	}
	Keyboard::feed(13, 1);
	Keyboard::feed(13, 0);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_ime_close() {
	if(!g_mc) return;
	g_platform.hideKeyboard();
	if(g_mc->currentScreen) {
		g_mc->handleBack(0);
	}
	g_suppressEscPauseUntilMs = emscripten_get_now() + 450.0;
	if(!g_mc->currentScreen && g_mc->mouseGrabbed && !g_mc->useTouchscreen() && !g_pointerLocked && !WebOverlayUI::isMenuOpen()) {
		requestPointerLockNow(true);
	}
}

EMSCRIPTEN_KEEPALIVE
void oldpe_ime_key(int keyCode) {
	if(!g_mc || keyCode <= 0) return;
	if(g_mc->currentScreen) {
		g_mc->currentScreen->keyPressed(keyCode);
		return;
	}
	Keyboard::feed(keyCode, 1);
	Keyboard::feed(keyCode, 0);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_keyboard_inset(float ratio) {
	if(ratio < 0.0f) ratio = 0.0f;
	if(ratio > 0.65f) ratio = 0.65f;
	g_keyboardInsetRatio = ratio;
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_username(const char* name) {
	if(!g_mc || !name || !name[0]) return;
	std::string uname(name);
	g_mc->options.username = uname;
	if(g_mc->user) {
		g_mc->user->username = uname;
	}
	g_mc->options.save();
}

EMSCRIPTEN_KEEPALIVE
void oldpe_join_default_server() {
	if(!g_mc) return;
	WebOverlayUI::closeMenu();
	if(g_mc->user && !g_mc->options.username.empty()) {
		g_mc->user->username = g_mc->options.username;
	}
	g_mc->locateMultiplayer();
	PingedCompatibleServer srv;
	srv.field_4.FromStringExplicitPort("127.0.0.1", 19132, 0);
	srv.field_0 = RakNet::RakString("OldPE Survival Server");
	g_mc->joinMultiplayer(srv, 0);
	g_mc->setScreen(new ProgressScreen());
}

EMSCRIPTEN_KEEPALIVE
void oldpe_leave_to_title() {
	if(!g_mc) return;
	WebOverlayUI::closeMenu();
	releaseAllHeldKeys();
	g_virtualCursorActive = false;
	if(g_pointerLocked) {
		emscripten_exit_pointerlock();
	}
	if(g_mc->level) {
		g_mc->leaveGame(0, 1);
	} else {
		g_mc->cancelLocateMultiplayer();
		g_mc->screenChooser.setScreen(START_MENU_SCREEN);
	}
}

EMSCRIPTEN_KEEPALIVE
void oldpe_release_keys() {
	releaseAllHeldKeys();
}

EMSCRIPTEN_KEEPALIVE
void oldpe_flush_world() {
	flushWorldToMemfs();
}

EMSCRIPTEN_KEEPALIVE
int oldpe_get_listener_pose(float* out4) {
	if(!out4 || !g_mc || !g_mc->level || !g_mc->player) return 0;
	out4[0] = g_mc->player->posX;
	out4[1] = g_mc->player->posY;
	out4[2] = g_mc->player->posZ;
	out4[3] = g_mc->player->yaw;
	return 1;
}

EMSCRIPTEN_KEEPALIVE
int oldpe_get_voice_hud_state(float* out4) {
	return WebOverlayUI::getVoiceHudState(g_mc, out4);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_voice_ui_state(int state) {
	WebOverlayUI::setVoiceUiState(state);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_local_chat(const char* msg) {
	if(!g_mc || !g_mc->level || !msg || !msg[0]) return;
	g_mc->gui.addMessage("", std::string(msg), 180);
}

EMSCRIPTEN_KEEPALIVE
int oldpe_is_typing_or_menu() {
	if(!g_mc || !g_mc->level || !g_mc->player) return 1;
	if(g_platform.keyboardShown) return 1;
	if(WebOverlayUI::isMenuOpen()) return 1;
	if(g_mc->currentScreen != nullptr) return 1;
	return 0;
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_fullscreen_state(int isFs) {
	WebOverlayUI::setFullscreenState(isFs != 0);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_show_fps(int show) {
	WebOverlayUI::setShowFps(show != 0);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_show_net(int show) {
	WebOverlayUI::setShowNet(show != 0);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_net_stats(int connected, int pingMs, int rxBps, int txBps) {
	WebOverlayUI::setNetStats(connected != 0, pingMs, rxBps, txBps);
}

EMSCRIPTEN_KEEPALIVE
void oldpe_set_update_available(const char* currentVer, const char* latestVer, int dataChanged) {
	bool wasAvail = WebOverlayUI::isUpdateAvailable();
	std::string prevLatest = WebOverlayUI::getLatestVersion();
	WebOverlayUI::setUpdateAvailable(currentVer, latestVer, dataChanged != 0);
	std::string lat = WebOverlayUI::getLatestVersion();
	if(g_mc && !lat.empty() && (!wasAvail || prevLatest != lat)) {
		bool inWorld = (g_mc->level != nullptr && g_mc->levelGenerated != 0);
		if(inWorld) {
			g_mc->gui.addMessage("", "Update v" + lat + " available! Open Pause Menu to refresh.", 240);
			g_mc->gui.showTipMessage("New update v" + lat + " ready!");
		}
	}
}

EMSCRIPTEN_KEEPALIVE
void oldpe_back() {
	if(WebOverlayUI::handleEscape()) return;
	if(g_mc) {
		g_mc->handleBack(0);
	}
}

EMSCRIPTEN_KEEPALIVE
void oldpe_resize(int width, int height) {
	if(width <= 0 || height <= 0) return;
	g_platform.screenWidth = width;
	g_platform.screenHeight = height;
	if(g_vCursorX >= (float)width) g_vCursorX = (float)(width - 1);
	if(g_vCursorY >= (float)height) g_vCursorY = (float)(height - 1);
	emscripten_set_canvas_element_size("#canvas", width, height);
	refreshCanvasCssSize();
	if(g_mc) {
		g_mc->setSize(width, height);
	}
}

EMSCRIPTEN_KEEPALIVE
int oldpe_start(int width, int height, int touchMode) {
	if(g_started) return 0;
	g_started = true;

	g_platform.screenWidth = (width > 0) ? width : 854;
	g_platform.screenHeight = (height > 0) ? height : 480;
	g_platform.touchMode = (touchMode != 0);

	emscripten_set_canvas_element_size("#canvas", g_platform.screenWidth, g_platform.screenHeight);
	refreshCanvasCssSize();

	EmscriptenWebGLContextAttributes attrs;
	emscripten_webgl_init_context_attributes(&attrs);
	attrs.alpha = 0;
	attrs.depth = 1;
	attrs.stencil = 1;
	attrs.antialias = 0;
	attrs.preserveDrawingBuffer = 0;
	attrs.powerPreference = EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
	attrs.majorVersion = 2;
	attrs.minorVersion = 0;

	g_glCtx = emscripten_webgl_create_context("#canvas", &attrs);
	if(g_glCtx <= 0) {
		attrs.majorVersion = 1;
		g_glCtx = emscripten_webgl_create_context("#canvas", &attrs);
	}
	if(g_glCtx <= 0) {
		printf("[OldPE] Failed to create WebGL context!\n");
		return -1;
	}
	emscripten_webgl_make_context_current(g_glCtx);

	// Avoid synchronous WebGL gl.getError() stalls during chunk/mesh uploads
	setenv("LIBGL_NOERROR", "1", 1);
	setenv("LIBGL_NOBANNER", "1", 1);
	set_getprocaddress(web_getProcAddress);
	set_getmainfbsize(web_getMainFBSize);
	initialize_gl4es();

	// gl4es ignores GL_TEXTURE_MAX_LEVEL on GLES2/WebGL; disable custom mipmaps so
	// terrain-atlas.tga stays WebGL-complete on strict mobile GPUs.
	AppPlatform::TEXTURE_MAX_LEVEL = 0;
	AppPlatform::ANISOTROPIC_MAX_LEVEL = 0;

	loadAllDynamicSounds();

	g_mc = new NinecraftApp();
	AppContext ctx;
	ctx.platform = &g_platform;
	g_mc->context = ctx;
	g_mc->dataPathMaybe = "/data";
	g_mc->init();
	oldpe_init_portal_support(g_mc);
	oldpe_init_jukebox_support(g_mc);
	oldpe_init_weather_support();
	if(!g_platform.touchMode) {
		g_mc->options.useTouchscreen = 0;
		g_mc->_reloadInput();
		g_mc->options.save();
	} else if(g_platform.screenWidth < 1100 && g_mc->options.pixelDensity > 7.5f) {
		g_mc->options.pixelDensity = 6.5f;
	}
	g_mc->setSize(g_platform.screenWidth, g_platform.screenHeight);
	int initShowFps = EM_ASM_INT({
		return (window.OldPEUI && window.OldPEUI.getShowFps) ? (window.OldPEUI.getShowFps() ? 1 : 0) : 1;
	});
	int initShowNet = EM_ASM_INT({
		return (window.OldPEUI && window.OldPEUI.getShowNet) ? (window.OldPEUI.getShowNet() ? 1 : 0) : 1;
	});
	WebOverlayUI::init(g_mc, initShowFps != 0, initShowNet != 0);

	// Register browser input handlers
	emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKeyEvent);
	emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onKeyEvent);
	emscripten_set_mousemove_callback("#canvas", nullptr, EM_TRUE, onMouseMove);
	emscripten_set_mousedown_callback("#canvas", nullptr, EM_TRUE, onMouseButton);
	emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_TRUE, onMouseButton);
	emscripten_set_wheel_callback("#canvas", nullptr, EM_TRUE, onWheel);
	emscripten_set_pointerlockchange_callback(EMSCRIPTEN_EVENT_TARGET_DOCUMENT, nullptr, EM_TRUE, onPointerLockChange);
	emscripten_set_touchstart_callback("#canvas", nullptr, EM_TRUE, onTouchEvent);
	emscripten_set_touchmove_callback("#canvas", nullptr, EM_TRUE, onTouchEvent);
	emscripten_set_touchend_callback("#canvas", nullptr, EM_TRUE, onTouchEvent);
	emscripten_set_touchcancel_callback("#canvas", nullptr, EM_TRUE, onTouchEvent);

	printf("[OldPE] Started! Viewport %dx%d, touch=%d\n", g_platform.screenWidth, g_platform.screenHeight, (int)g_platform.touchMode);
	emscripten_set_main_loop(webMainLoop, 0, 0);
	return 0;
}

} // extern "C"

int main() {
	printf("[OldPE] Wasm runtime ready; waiting for frontend oldpe_start().\n");
	return 0;
}
