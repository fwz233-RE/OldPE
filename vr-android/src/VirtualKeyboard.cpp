#include "VirtualKeyboard.hpp"

#include <NinecraftApp.hpp>
#include <Minecraft.hpp>
#include <gui/Gui.hpp>
#include <gui/Screen.hpp>
#include <input/Keyboard.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/states/DisableState.hpp>
#include <sound/SoundEngine.hpp>
#include <AppPlatform.hpp>
#include <cpputils.hpp>
#include <unigl.hpp>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace VirtualKeyboard {
namespace {

enum KeyKind { K_CHAR, K_BACK, K_SHIFT, K_SYM, K_SPACE, K_ENTER, K_CLOSE };

struct Key {
	KeyKind kind;
	std::string lower, upper, sym;
	float x, y, w, h; // GUI coords, filled by layout
};

bool s_visible = false;
bool s_shift = false;
bool s_symbols = false;
bool s_numbersOnly = false;
bool s_closeSendsBack = true;
uint32_t s_showEpoch = 0;
int s_pressed = -1;
bool s_pressedInBounds = false;
int s_hover = -1;
double s_pressedSince = 0.0;
double s_nextBackRepeat = 0.0;
bool s_backRepeated = false;
std::vector<Key> s_keys;
float s_top = 0.0f;
float s_guiW = 0.0f, s_guiH = 0.0f;

const char* ROWS_LOWER[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
const char* ROWS_SYM[] = {"1234567890", "!@#$%^&*()", "-_=+[]{};", ":'\",.?/"};

void build(float guiW, float guiH) {
	s_keys.clear();
	s_guiW = guiW;
	s_guiH = guiH;
	float kbH = guiH * heightRatio();
	s_top = guiH - kbH;
	float pad = 2.0f;
	float rowH = (kbH - pad * 6.0f) / 5.0f;
	float maxKeyW = 30.0f;
	float keyW = (guiW - pad * 11.0f) / 10.0f;
	if(keyW > maxKeyW) keyW = maxKeyW;
	float rowWFull = keyW * 10.0f + pad * 9.0f;
	float x0 = (guiW - rowWFull) * 0.5f;
	for(int r = 0; r < 4; ++r) {
		const char* lo = ROWS_LOWER[r];
		const char* sy = ROWS_SYM[r];
		int n = (int)strlen(lo);
		int ns = (int)strlen(sy);
		int cnt = n > ns ? n : ns;
		float rowW = keyW * cnt + pad * (cnt - 1);
		float rx = (guiW - rowW) * 0.5f;
		if(r == 3) rx = x0 + keyW * 1.5f + pad; // leave room for shift
		float y = s_top + pad + r * (rowH + pad);
		for(int i = 0; i < cnt; ++i) {
			Key k;
			k.kind = K_CHAR;
			k.lower = i < n ? std::string(1, lo[i]) : std::string();
			k.upper = k.lower;
			if(!k.upper.empty() && k.upper[0] >= 'a' && k.upper[0] <= 'z') k.upper[0] = (char)(k.upper[0] - 32);
			k.sym = i < ns ? std::string(1, sy[i]) : std::string();
			k.x = rx + i * (keyW + pad);
			k.y = y;
			k.w = keyW;
			k.h = rowH;
			s_keys.push_back(k);
		}
		if(r == 3) {
			Key sh{K_SHIFT, "Shift", "SHIFT", "Shift", x0, y, keyW * 1.5f, rowH};
			s_keys.push_back(sh);
			float bx = rx + cnt * (keyW + pad);
			Key bk{K_BACK, "Del", "Del", "Del", bx, y, x0 + rowWFull - bx, rowH};
			s_keys.push_back(bk);
		}
	}
	float y = s_top + pad + 4 * (rowH + pad);
	float w1 = keyW * 2.0f + pad;
	Key sym{K_SYM, "?123", "?123", "ABC", x0, y, w1, rowH};
	s_keys.push_back(sym);
	Key close{K_CLOSE, "Close", "Close", "Close", x0 + w1 + pad, y, w1, rowH};
	s_keys.push_back(close);
	float enterW = keyW * 2.5f + pad;
	Key enter{K_ENTER, "Done", "Done", "Done", x0 + rowWFull - enterW, y, enterW, rowH};
	s_keys.push_back(enter);
	float spX = x0 + (w1 + pad) * 2.0f;
	Key space{K_SPACE, "Space", "Space", "Space", spX, y, (x0 + rowWFull - enterW - pad) - spX, rowH};
	s_keys.push_back(space);
}

void fillRect(float x0, float y0, float x1, float y1, uint32_t argb) {
	glDisable(GL_TEXTURE_2D);
	glColor4f(((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f, ((argb >> 24) & 255) / 255.0f);
	Tesselator& t = Tesselator::instance;
	t.begin(0);
	t.vertex(x0, y1, 0.0f);
	t.vertex(x1, y1, 0.0f);
	t.vertex(x1, y0, 0.0f);
	t.vertex(x0, y0, 0.0f);
	t.draw(1);
	glColor4f(1, 1, 1, 1);
	glEnable(GL_TEXTURE_2D);
}

std::string labelOf(const Key& k) {
	if(k.kind == K_CHAR) {
		if(s_symbols) return k.sym;
		return s_shift ? k.upper : k.lower;
	}
	if(k.kind == K_SYM) return s_symbols ? "ABC" : "?123";
	return k.lower;
}

int hit(float gx, float gy, float slop = 0.0f) {
	for(size_t i = 0; i < s_keys.size(); ++i) {
		const Key& k = s_keys[i];
		if(gx >= k.x && gx < k.x + k.w && gy >= k.y && gy < k.y + k.h) return (int)i;
	}
	if(slop > 0.0f) {
		int best = -1;
		float bestD2 = 1e9f;
		for(size_t i = 0; i < s_keys.size(); ++i) {
			const Key& k = s_keys[i];
			if(gx < k.x - slop || gx > k.x + k.w + slop || gy < k.y - slop || gy > k.y + k.h + slop) continue;
			float cx = k.x + k.w * 0.5f;
			float cy = k.y + k.h * 0.5f;
			float dx = gx - cx, dy = gy - cy;
			float d2 = dx * dx + dy * dy;
			if(d2 < bestD2) {
				bestD2 = d2;
				best = (int)i;
			}
		}
		return best;
	}
	return -1;
}

bool withinKeyMargin(int idx, float gx, float gy, float margin) {
	if(idx < 0 || idx >= (int)s_keys.size()) return false;
	const Key& k = s_keys[idx];
	return gx >= k.x - margin && gx <= k.x + k.w + margin && gy >= k.y - margin && gy <= k.y + k.h + margin;
}

void click(NinecraftApp* mc) {
	if(mc && mc->soundEngine) mc->soundEngine->playUI("random.click", 1.0f, 1.0f);
}

void activate(NinecraftApp* mc, const Key& k) {
	switch(k.kind) {
		case K_CHAR: {
			std::string s = labelOf(k);
			if(s.empty()) return;
			if(s_numbersOnly && !(s[0] >= '0' && s[0] <= '9')) return;
			Keyboard::feedText(s, 0);
			if(s_shift && !s_symbols) s_shift = false;
			break;
		}
		case K_SPACE:
			if(!s_numbersOnly) Keyboard::feedText(" ", 0);
			break;
		case K_BACK:
			if(mc && mc->currentScreen) mc->currentScreen->keyPressed(8);
			else {
				Keyboard::feed(8, 1);
				Keyboard::feed(8, 0);
			}
			break;
		case K_SHIFT:
			s_shift = !s_shift;
			break;
		case K_SYM:
			s_symbols = !s_symbols;
			break;
		case K_ENTER:
			if(mc && mc->currentScreen) mc->currentScreen->keyPressed(13);
			else {
				Keyboard::feed(13, 1);
				Keyboard::feed(13, 0);
			}
			break;
		case K_CLOSE:
			if(mc) {
				bool sendBack = s_closeSendsBack;
				Screen* before = mc->currentScreen.get();
				hide();
				if(mc->platform()) mc->platform()->hideKeyboard();
				if(sendBack && before) mc->handleBack(0);
			}
			break;
	}
}

} // namespace

void show(int32_t, bool numbersOnly, bool closeSendsBack) {
	s_visible = true;
	s_numbersOnly = numbersOnly;
	s_symbols = numbersOnly;
	s_closeSendsBack = closeSendsBack;
	++s_showEpoch;
	s_shift = false;
	s_pressed = -1;
	s_pressedInBounds = false;
	s_hover = -1;
	s_backRepeated = false;
}

void setCloseSendsBack(bool closeSendsBack) {
	s_closeSendsBack = closeSendsBack;
}

uint32_t showEpoch() {
	return s_showEpoch;
}

void hide() {
	s_visible = false;
	s_pressed = -1;
	s_pressedInBounds = false;
	s_hover = -1;
	s_backRepeated = false;
}

bool isVisible() {
	return s_visible;
}

float heightRatio() {
	return 0.46f;
}

void render(NinecraftApp* mc) {
	if(!s_visible || !mc || !mc->font || mc->width <= 0) return;
	float guiW = (float)mc->width * Gui::InvGuiScale;
	float guiH = (float)mc->height * Gui::InvGuiScale;
	if(s_keys.empty() || guiW != s_guiW || guiH != s_guiH) build(guiW, guiH);

	// Hold-to-repeat for Backspace (Del) so mistyped passwords/text can be cleared quickly in VR.
	if(s_pressed >= 0 && s_pressed < (int)s_keys.size() && s_pressedInBounds && s_keys[s_pressed].kind == K_BACK) {
		double now = getTimeS();
		if(now >= s_nextBackRepeat) {
			s_backRepeated = true;
			s_nextBackRepeat = now + 0.085;
			click(mc);
			activate(mc, s_keys[s_pressed]);
		}
	}

	glViewport(0, 0, mc->width, mc->height);
	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glOrtho(0.0, (double)guiW, (double)guiH, 0.0, -100.0, 100.0);
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();
	DisableState noDepth(GL_DEPTH_TEST);
	DisableState noCull(GL_CULL_FACE);
	glDisable(GL_FOG);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	fillRect(0.0f, s_top, guiW, guiH, 0xE0101010u);
	fillRect(0.0f, s_top, guiW, s_top + 1.0f, 0xFF6B6B6Bu);
	for(size_t i = 0; i < s_keys.size(); ++i) {
		const Key& k = s_keys[i];
		bool down = ((int)i == s_pressed && s_pressedInBounds);
		bool hovered = ((int)i == s_hover && !down);
		bool toggled = (k.kind == K_SHIFT && s_shift) || (k.kind == K_SYM && s_symbols);
		uint32_t border = down ? 0xFF7CFF88u : (hovered ? 0xFFD8F6C8u : 0xFF000000u);
		uint32_t face = down
			? 0xFF5A8A3Au
			: (k.kind == K_ENTER
				? (hovered ? 0xFF529A3Bu : 0xFF3F7A2Cu)
				: (toggled
					? (hovered ? 0xFF5E84AAu : 0xFF4A6A8Au)
					: (hovered ? 0xFF8C9298u : 0xFF6F6F6Fu)));
		fillRect(k.x, k.y, k.x + k.w, k.y + k.h, border);
		fillRect(k.x + 1, k.y + 1, k.x + k.w - 1, k.y + k.h - 1, face);
		fillRect(k.x + 1, k.y + 1, k.x + k.w - 1, k.y + 2, hovered ? 0x90FFFFFFu : 0x60FFFFFFu);
		fillRect(k.x + 1, k.y + k.h - 2, k.x + k.w - 1, k.y + k.h - 1, 0x60000000u);
		std::string lbl = labelOf(k);
		int tw = mc->font->width(lbl);
		mc->font->drawShadow(lbl, k.x + (k.w - tw) * 0.5f, k.y + (k.h - 8.0f) * 0.5f, 0xFFFFFFFF);
	}

	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
	glMatrixMode(GL_MODELVIEW);
	glPopMatrix();
}

void setHover(int px, int py) {
	if(!s_visible || px < 0 || py < 0 || s_keys.empty()) {
		s_hover = -1;
		return;
	}
	float gx = px * Gui::InvGuiScale, gy = py * Gui::InvGuiScale;
	if(gy < s_top) {
		s_hover = -1;
		return;
	}
	s_hover = hit(gx, gy, 1.5f);
}

bool pointerDown(NinecraftApp* mc, int px, int py) {
	(void)mc;
	if(!s_visible) return false;
	float gx = px * Gui::InvGuiScale, gy = py * Gui::InvGuiScale;
	if(gy < s_top) return false;
	s_pressed = hit(gx, gy, 1.5f);
	s_pressedInBounds = (s_pressed >= 0);
	s_hover = s_pressed;
	s_backRepeated = false;
	if(s_pressed >= 0) {
		s_pressedSince = getTimeS();
		s_nextBackRepeat = s_pressedSince + 0.42;
	}
	return true;
}

bool pointerMove(NinecraftApp*, int px, int py) {
	if(!s_visible) return false;
	float gx = px * Gui::InvGuiScale, gy = py * Gui::InvGuiScale;
	s_hover = (gy >= s_top) ? hit(gx, gy, 1.5f) : -1;
	if(s_pressed >= 0) {
		// Forgiving 6 GUI-px margin prevents VR trigger-pull micro-jitter from swallowing keystrokes,
		// while still letting the player deliberately slide far off a key to cancel it.
		s_pressedInBounds = withinKeyMargin(s_pressed, gx, gy, 6.0f);
		return true;
	}
	return gy >= s_top;
}

bool pointerUp(NinecraftApp* mc, int px, int py) {
	if(!s_visible) return false;
	float gx = px * Gui::InvGuiScale, gy = py * Gui::InvGuiScale;
	bool consumed = (s_pressed >= 0) || gy >= s_top;
	if(s_pressed >= 0 && s_pressed < (int)s_keys.size() && withinKeyMargin(s_pressed, gx, gy, 6.0f)) {
		Key k = s_keys[s_pressed];
		bool alreadyRepeated = (k.kind == K_BACK && s_backRepeated);
		s_pressed = -1;
		s_pressedInBounds = false;
		s_backRepeated = false;
		if(!alreadyRepeated) {
			click(mc);
			activate(mc, k);
		}
	} else {
		s_pressed = -1;
		s_pressedInBounds = false;
		s_backRepeated = false;
	}
	s_hover = (gy >= s_top) ? hit(gx, gy, 1.5f) : -1;
	return consumed;
}

} // namespace VirtualKeyboard
