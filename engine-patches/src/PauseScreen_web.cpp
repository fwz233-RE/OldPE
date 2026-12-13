// Patched PauseScreen + native WebSettingsScreen for OldPE Web:
// Integrates Web Settings (FPS, Network Info, Fullscreen, Switch Account) cleanly into MCPE's
// official Game menu & Start menu using native Touch::TButton / Touch::THeader screens.
#include <gui/screens/PauseScreen.hpp>
#include <gui/screens/OptionsScreen.hpp>
#include <gui/Screen.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <gui/buttons/Touch_THeader.hpp>
#include <gui/elements/Label.hpp>
#include <gui/PackedScrollContainer.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/User.hpp>
#include <level/Level.hpp>
#include <level/chunk/LevelChunk.hpp>
#include <network/RakNetInstance.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <rendering/states/DisableState.hpp>
#include <util/IntRectangle.hpp>
#include <Minecraft.hpp>
#include <NinecraftApp.hpp>
#include <cpputils.hpp>
#include <unigl.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "WebOverlayUI.hpp"
#ifdef OLDPE_ANDROID
#include "VrUpdater.hpp"
#include "VrVoice.hpp"
#else
#include <emscripten.h>
#endif

extern bool g_oldpeNetherAtmosphere;
extern bool g_oldpeNetherHasBoss;
extern bool g_oldpeNetherBossDefeated;
extern int32_t g_oldpeNetherBossX;
extern int32_t g_oldpeNetherBossZ;
extern float oldpe_consume_wheel_y();

namespace {

#ifndef OLDPE_ANDROID
class WebVoiceSettingsScreen : public Screen {
public:
	bool inWorld;
	Touch::THeader* header = nullptr;
	Touch::TButton* backBtn = nullptr;
	Touch::TButton* modeBtn = nullptr;
	Touch::TButton* micBtn = nullptr;
	Touch::TButton* deafenBtn = nullptr;

	explicit WebVoiceSettingsScreen(bool inWorld_) : Screen(), inWorld(inWorld_) {}

	virtual ~WebVoiceSettingsScreen() {
		safeRemove<Touch::THeader>(header);
		safeRemove<Touch::TButton>(backBtn);
		safeRemove<Touch::TButton>(modeBtn);
		safeRemove<Touch::TButton>(micBtn);
		safeRemove<Touch::TButton>(deafenBtn);
	}

	void refreshLabels() {
		int isLive = EM_ASM_INT({ return (window.OldPEVoice && window.OldPEVoice.mode === 'live') ? 1 : 0; });
		int isMicMuted = EM_ASM_INT({ return (window.OldPEVoice && window.OldPEVoice.liveMuted) ? 1 : 0; });
		int isDeaf = EM_ASM_INT({ return (window.OldPEVoice && window.OldPEVoice.deafened) ? 1 : 0; });
		if(modeBtn) modeBtn->setMsg(isLive ? "Mode: Live Voice" : "Mode: Hold to Talk");
		if(micBtn) micBtn->setMsg(isMicMuted ? "Live Mic: MUTED" : "Live Mic: ON");
		if(deafenBtn) deafenBtn->setMsg(isDeaf ? "Voice Audio: MUTED" : "Voice Audio: ON");
	}

	virtual void init() override {
		header = new Touch::THeader(0, "Voice Chat Settings");
		backBtn = new Touch::TButton(1, "Back", 0);
		modeBtn = new Touch::TButton(2, "Mode", 0);
		micBtn = new Touch::TButton(4, "Mic", 0);
		deafenBtn = new Touch::TButton(5, "Audio", 0);

		backBtn->init(minecraft);
		modeBtn->init(minecraft);
		micBtn->init(minecraft);
		deafenBtn->init(minecraft);

		buttons.push_back(header);
		buttons.push_back(backBtn);
		buttons.push_back(modeBtn);
		buttons.push_back(micBtn);
		buttons.push_back(deafenBtn);

		field_2C.push_back(backBtn);
		field_2C.push_back(modeBtn);
		field_2C.push_back(micBtn);
		field_2C.push_back(deafenBtn);
		refreshLabels();
	}

	virtual void setupPositions() override {
		header->posX = 0;
		header->posY = 0;
		header->width = width;

		backBtn->width = 44;
		backBtn->height = 18;
		backBtn->posX = 4;
		backBtn->posY = 4;

		int32_t btnW = (width > 240) ? 196 : (width - 28);
		if(btnW < 130) btnW = 130;
		int32_t btnH = 26;
		int32_t gap = 6;
		int32_t bx = (width - btnW) / 2;
		int32_t totalH = btnH * 3 + gap * 2;
		int32_t startY = 30 + (height - 34 - totalH) / 2;
		if(startY < 34) startY = 34;

		Touch::TButton* rows[3] = {modeBtn, micBtn, deafenBtn};
		for(int i = 0; i < 3; ++i) {
			rows[i]->posX = bx;
			rows[i]->posY = startY + (btnH + gap) * i;
			rows[i]->width = btnW;
			rows[i]->height = btnH;
		}
	}

	virtual void render(int32_t a2, int32_t a3, float a4) override {
		renderBackground(0);
		Screen::render(a2, a3, a4);
	}

	virtual bool_t renderGameBehind() override { return inWorld ? 1 : 0; }
	virtual bool_t isPauseScreen() override { return inWorld ? 1 : 0; }

	void closeScreen() {
		minecraft->setScreen(oldpe_create_web_settings_screen(inWorld));
	}

	virtual bool_t handleBackEvent(bool_t a2) override {
		if(!a2) closeScreen();
		return 1;
	}

	virtual void buttonClicked(Button* b) override {
		if(!b) return;
		if(b == backBtn) {
			closeScreen();
		} else if(b == modeBtn) {
			EM_ASM({
				if(window.OldPEVoice) {
					window.OldPEVoice.setMode(window.OldPEVoice.mode === 'live' ? 'ptt' : 'live');
				}
			});
			refreshLabels();
		} else if(b == micBtn) {
			EM_ASM({
				if(window.OldPEVoice) {
					window.OldPEVoice.toggleLiveMute();
				}
			});
			refreshLabels();
		} else if(b == deafenBtn) {
			EM_ASM({
				if(window.OldPEVoice) {
					window.OldPEVoice.setDeafened(!window.OldPEVoice.deafened);
				}
			});
			refreshLabels();
		}
	}
};
#endif

class WebSettingsScreen : public Screen {
public:
	bool inWorld;
	Touch::THeader* header = nullptr;
	Touch::TButton* backButton = nullptr;
	Touch::TButton* fpsButton = nullptr;
	Touch::TButton* netButton = nullptr;
	Touch::TButton* fullscreenButton = nullptr;
	Touch::TButton* voiceButton = nullptr;
	Touch::TButton* updateButton = nullptr;
	Touch::TButton* switchAccountButton = nullptr;
	bool lastFsState = false;
	std::vector<Touch::TButton*> scrollItems;
	float scrollY = 0.0f;
	float maxScroll = 0.0f;
	int32_t contentTopY = 30;
	int32_t baseStartY = 34;
	int32_t rowPitch = 32;
	int32_t btnW = 180;
	int32_t btnH = 26;
	bool dragging = false;
	bool dragMoved = false;
	int32_t dragStartY = 0;
	float dragStartScroll = 0.0f;

	explicit WebSettingsScreen(bool inWorld_) : Screen(), inWorld(inWorld_) {}

	virtual ~WebSettingsScreen() {
		WebOverlayUI::clearFullscreenButtonHotspot(this);
		safeRemove<Touch::THeader>(this->header);
		safeRemove<Touch::TButton>(this->backButton);
		safeRemove<Touch::TButton>(this->fpsButton);
		safeRemove<Touch::TButton>(this->netButton);
		safeRemove<Touch::TButton>(this->fullscreenButton);
		safeRemove<Touch::TButton>(this->voiceButton);
		safeRemove<Touch::TButton>(this->updateButton);
		safeRemove<Touch::TButton>(this->switchAccountButton);
	}

	void refreshLabels() {
		if(this->fpsButton) {
			this->fpsButton->setMsg(WebOverlayUI::getShowFps() ? "Show FPS: ON" : "Show FPS: OFF");
		}
		if(this->netButton) {
			this->netButton->setMsg(WebOverlayUI::getShowNet() ? "Network Info: ON" : "Network Info: OFF");
		}
		if(this->fullscreenButton) {
			this->lastFsState = WebOverlayUI::getFullscreenState();
			this->fullscreenButton->setMsg(this->lastFsState ? "Fullscreen: ON" : "Fullscreen: OFF");
		}
	}

	virtual void init() override {
#ifdef OLDPE_ANDROID
		const char* baseTitle = "Account & HUD";
#else
		const char* baseTitle = "Web Settings";
#endif
		std::string title = baseTitle;
		if(this->minecraft && this->minecraft->user && !this->minecraft->user->username.empty()) {
			title = std::string(baseTitle) + " (" + this->minecraft->user->username + ")";
		}
		this->header = new Touch::THeader(0, title);
		this->backButton = new Touch::TButton(1, "Back", 0);
		this->fpsButton = new Touch::TButton(2, "Show FPS: ON", 0);
		this->netButton = new Touch::TButton(3, "Network Info: ON", 0);
#ifndef OLDPE_ANDROID
		this->fullscreenButton = new Touch::TButton(4, "Fullscreen: OFF", 0);
		{
			int isLive = EM_ASM_INT({ return (window.OldPEVoice && window.OldPEVoice.mode === 'live') ? 1 : 0; });
			this->voiceButton = new Touch::TButton(7, isLive ? "Voice Chat: Live" : "Voice Chat: Hold to Talk", 0);
		}
#else
		{
			std::string vlbl = (VrVoice::mode() == VrVoice::Mode::Live)
				? (VrVoice::isMicMuted() ? "Voice Chat: Live (Muted)" : "Voice Chat: Live")
				: "Voice Chat: Hold X";
			this->voiceButton = new Touch::TButton(7, vlbl, 0);
			std::string ulbl = WebOverlayUI::isUpdateAvailable()
				? ("Update Available (v" + WebOverlayUI::getLatestVersion() + ")")
				: ("Check Updates (v" + VrUpdater::currentVersion() + ")");
			this->updateButton = new Touch::TButton(6, ulbl, 0);
		}
#endif
#ifdef OLDPE_ANDROID
		this->switchAccountButton = new Touch::TButton(5, "Login / Register Account", 0);
#else
		this->switchAccountButton = new Touch::TButton(5, "Switch Account", 0);
#endif

		this->backButton->init(this->minecraft);
		this->fpsButton->init(this->minecraft);
		this->netButton->init(this->minecraft);
		if(this->fullscreenButton) this->fullscreenButton->init(this->minecraft);
		if(this->voiceButton) this->voiceButton->init(this->minecraft);
		if(this->updateButton) this->updateButton->init(this->minecraft);
		this->switchAccountButton->init(this->minecraft);

		this->buttons.push_back(this->header);
		this->buttons.push_back(this->backButton);
		this->buttons.push_back(this->fpsButton);
		this->buttons.push_back(this->netButton);
		if(this->fullscreenButton) this->buttons.push_back(this->fullscreenButton);
		if(this->voiceButton) this->buttons.push_back(this->voiceButton);
		if(this->updateButton) this->buttons.push_back(this->updateButton);
		this->buttons.push_back(this->switchAccountButton);

		this->field_2C.push_back(this->backButton);
		this->field_2C.push_back(this->fpsButton);
		this->field_2C.push_back(this->netButton);
		if(this->fullscreenButton) this->field_2C.push_back(this->fullscreenButton);
		if(this->voiceButton) this->field_2C.push_back(this->voiceButton);
		if(this->updateButton) this->field_2C.push_back(this->updateButton);
		this->field_2C.push_back(this->switchAccountButton);

		this->refreshLabels();
	}

	void applyScrollLayout() {
		if(this->scrollY < 0.0f) this->scrollY = 0.0f;
		if(this->scrollY > this->maxScroll) this->scrollY = this->maxScroll;
		int32_t bx = (this->width - this->btnW) / 2;
		int32_t sy = (int32_t)std::round(this->scrollY);
		for(size_t i = 0; i < this->scrollItems.size(); ++i) {
			Touch::TButton* b = this->scrollItems[i];
			b->posX = bx;
			b->posY = this->baseStartY + this->rowPitch * (int32_t)i - sy;
			b->width = this->btnW;
			b->height = this->btnH;
		}
		if(this->fullscreenButton) {
			bool vis = (this->fullscreenButton->posY + this->fullscreenButton->height > this->contentTopY
				&& this->fullscreenButton->posY < this->height);
			if(vis) {
				float topY = (float)std::max(this->fullscreenButton->posY, this->contentTopY);
				float botY = (float)std::min(this->fullscreenButton->posY + this->fullscreenButton->height, this->height);
				WebOverlayUI::setFullscreenButtonHotspot(
					this,
					(float)this->fullscreenButton->posX,
					topY,
					(float)this->fullscreenButton->width,
					botY - topY
				);
			} else {
				WebOverlayUI::clearFullscreenButtonHotspot(this);
			}
		}
	}

	virtual void setupPositions() override {
		this->header->posX = 0;
		this->header->posY = 0;
		this->header->width = this->width;

		this->backButton->width = 44;
		this->backButton->height = 18;
		this->backButton->posX = 4;
		this->backButton->posY = 4;

		this->scrollItems.clear();
		this->scrollItems.push_back(this->fpsButton);
		this->scrollItems.push_back(this->netButton);
		if(this->fullscreenButton) this->scrollItems.push_back(this->fullscreenButton);
		if(this->voiceButton) this->scrollItems.push_back(this->voiceButton);
		if(this->updateButton) this->scrollItems.push_back(this->updateButton);
		this->scrollItems.push_back(this->switchAccountButton);

		this->btnW = (this->width > 240) ? 186 : (this->width - 36);
		if(this->btnW < 120) this->btnW = 120;
		this->btnH = 26;
		int32_t gap = 6;
		this->rowPitch = this->btnH + gap;
		this->contentTopY = 28;
		int32_t padTop = 8;
		int32_t padBot = 10;
		int32_t numBtns = (int32_t)this->scrollItems.size();
		int32_t contentH = (numBtns > 0) ? (this->btnH * numBtns + gap * (numBtns - 1)) : 0;
		int32_t viewH = this->height - this->contentTopY;
		if(contentH + padTop + padBot <= viewH) {
			this->maxScroll = 0.0f;
			this->baseStartY = this->contentTopY + (viewH - contentH) / 2;
		} else {
			this->baseStartY = this->contentTopY + padTop;
			this->maxScroll = (float)(contentH + padTop + padBot - viewH);
		}
		this->applyScrollLayout();
	}

	virtual void tick() override {
		if(this->lastFsState != WebOverlayUI::getFullscreenState()) {
			this->refreshLabels();
		}
	}

	virtual void mouseClicked(int32_t x, int32_t y, int32_t btn) override {
		if(btn == 1 && y >= this->contentTopY && this->maxScroll > 0.0f) {
			this->dragging = true;
			this->dragMoved = false;
			this->dragStartY = y;
			this->dragStartScroll = this->scrollY;
		}
		// Don't click scrolled buttons that are hidden underneath the header bar
		if(y < this->contentTopY) {
			if(this->backButton && this->backButton->clicked(this->minecraft, x, y)) {
				this->lastPressedButton = this->backButton;
			}
			return;
		}
		Screen::mouseClicked(x, y, btn);
	}

	virtual void mouseReleased(int32_t x, int32_t y, int32_t btn) override {
		if(this->dragging) {
			bool wasDrag = this->dragMoved;
			this->dragging = false;
			this->dragMoved = false;
			if(wasDrag) {
				this->lastPressedButton = nullptr;
				return;
			}
		}
		if(y < this->contentTopY && this->lastPressedButton != this->backButton) {
			this->lastPressedButton = nullptr;
			return;
		}
		Screen::mouseReleased(x, y, btn);
	}

	virtual void render(int32_t mx, int32_t my, float pt) override {
		if(this->maxScroll > 0.0f) {
			float wy = oldpe_consume_wheel_y();
			if(wy != 0.0f) {
				this->scrollY += wy * 0.25f;
				this->applyScrollLayout();
			}
			if(this->dragging) {
				int32_t dy = my - this->dragStartY;
				if(std::abs(dy) >= 6) {
					this->dragMoved = true;
					this->lastPressedButton = nullptr;
				}
				if(this->dragMoved) {
					this->scrollY = this->dragStartScroll - (float)dy;
					this->applyScrollLayout();
				}
			}
		} else {
			oldpe_consume_wheel_y();
		}

		this->renderBackground(0);

		// Clip scrollable settings buttons cleanly beneath the header bar
		int32_t scY = 0;
		int32_t scH = this->minecraft ? this->minecraft->height : 0;
		if(this->minecraft && this->height > 0 && scH > 0) {
			float scaleY = (float)this->minecraft->height / (float)this->height;
			int32_t topPx = (int32_t)std::floor((float)this->contentTopY * scaleY);
			scY = 0;
			scH = this->minecraft->height - topPx;
			if(scH < 0) scH = 0;
			glEnable(GL_SCISSOR_TEST);
			glScissor(0, scY, this->minecraft->width, scH);
		}
		for(size_t i = 0; i < this->scrollItems.size(); ++i) {
			Touch::TButton* b = this->scrollItems[i];
			if(b->posY + b->height >= this->contentTopY && b->posY <= this->height) {
				b->render(this->minecraft, this->dragMoved ? -999 : mx, this->dragMoved ? -999 : my);
			}
		}
		if(this->minecraft && this->height > 0) {
			glDisable(GL_SCISSOR_TEST);
		}

		// Subtle MCPE pixel scrollbar indicator when content overflows vertically
		if(this->maxScroll > 0.0f) {
			int32_t trackX = this->width - 6;
			int32_t trackY = this->contentTopY + 3;
			int32_t trackH = this->height - trackY - 4;
			if(trackH > 16) {
				int32_t totalH = (this->height - this->contentTopY) + (int32_t)this->maxScroll;
				int32_t thumbH = std::max(14, (trackH * (this->height - this->contentTopY)) / std::max(1, totalH));
				int32_t thumbY = trackY + (int32_t)((float)(trackH - thumbH) * (this->scrollY / this->maxScroll));
				this->fill(trackX, trackY, trackX + 3, trackY + trackH, 0x55000000);
				this->fill(trackX, thumbY, trackX + 3, thumbY + thumbH, 0xCCDDDDDD);
			}
		}

		// Always draw Header & Back cleanly on top
		if(this->header) this->header->render(this->minecraft, mx, my);
		if(this->backButton) this->backButton->render(this->minecraft, mx, my);
	}

	virtual bool_t renderGameBehind() override {
		return this->inWorld ? 1 : 0;
	}

	virtual bool_t isPauseScreen() override {
		return this->inWorld ? 1 : 0;
	}

	void closeScreen() {
		WebOverlayUI::clearFullscreenButtonHotspot(this);
		if(this->inWorld) {
			this->minecraft->setScreen(new PauseScreen(0));
		} else {
			this->minecraft->screenChooser.setScreen(START_MENU_SCREEN);
		}
	}

	virtual bool_t handleBackEvent(bool_t a2) override {
		if(!a2) {
			this->closeScreen();
		}
		return 1;
	}

	virtual void buttonClicked(Button* a2) override {
		if(a2 == this->backButton) {
			this->closeScreen();
		} else if(a2 == this->fpsButton) {
			WebOverlayUI::setShowFps(!WebOverlayUI::getShowFps());
			this->refreshLabels();
		} else if(a2 == this->netButton) {
			WebOverlayUI::setShowNet(!WebOverlayUI::getShowNet());
			this->refreshLabels();
		} else if(a2 == this->fullscreenButton) {
			// Browser requestFullscreen() is already invoked synchronously on mouseup/touchend via hotspot.
			// Refresh label here in case fullscreen state changed synchronously.
			this->refreshLabels();
		} else if(a2 == this->voiceButton) {
#ifdef OLDPE_ANDROID
			this->minecraft->setScreen(VrVoice::createSettingsScreen(this->inWorld));
#else
			WebOverlayUI::clearFullscreenButtonHotspot(this);
			this->minecraft->setScreen(new WebVoiceSettingsScreen(this->inWorld));
#endif
		} else if(a2 == this->updateButton) {
#ifdef OLDPE_ANDROID
			VrUpdater::Snapshot st = VrUpdater::snapshot();
			if(st.state == VrUpdater::State::Idle || st.state == VrUpdater::State::UpToDate || st.state == VrUpdater::State::Error) {
				VrUpdater::checkForUpdates(true);
			}
			this->minecraft->setScreen(VrUpdater::createUpdateScreen(this->inWorld));
#endif
		} else if(a2 == this->switchAccountButton) {
			WebOverlayUI::clearFullscreenButtonHotspot(this);
			WebOverlayUI::requestSwitchAccount();
		}
	}
};

class UpdatePromptScreen : public Screen {
public:
	bool returnToWorld;
	Touch::THeader* header = nullptr;
	Touch::TButton* refreshBtn = nullptr;
	Touch::TButton* laterBtn = nullptr;

	explicit UpdatePromptScreen(bool returnToWorld_) : Screen(), returnToWorld(returnToWorld_) {}

	virtual ~UpdatePromptScreen() {
		WebOverlayUI::setUpdatePromptActive(false);
		safeRemove<Touch::THeader>(this->header);
		safeRemove<Touch::TButton>(this->refreshBtn);
		safeRemove<Touch::TButton>(this->laterBtn);
	}

	virtual void init() override {
		WebOverlayUI::setUpdatePromptActive(true);
		WebOverlayUI::markUpdatePromptShown();
		this->header = new Touch::THeader(0, "Update Available");
		this->refreshBtn = new Touch::TButton(1, "Refresh Now", 0);
		this->laterBtn = new Touch::TButton(2, "Later", 0);
		this->refreshBtn->init(this->minecraft);
		this->laterBtn->init(this->minecraft);
		this->buttons.push_back(this->header);
		this->buttons.push_back(this->refreshBtn);
		this->buttons.push_back(this->laterBtn);
		this->field_2C.push_back(this->refreshBtn);
		this->field_2C.push_back(this->laterBtn);
	}

	virtual void setupPositions() override {
		this->header->posX = 0;
		this->header->posY = 0;
		this->header->width = this->width;

		int32_t boxW = (this->width > 250) ? 226 : (this->width - 20);
		if(boxW < 156) boxW = 156;
		int32_t btnGap = 8;
		int32_t btnW = (boxW - 24 - btnGap) / 2;
		int32_t btnH = 24;
		int32_t boxH = 98;
		int32_t bx = (this->width - boxW) / 2;
		int32_t by = 26 + (this->height - 26 - boxH) / 2;
		if(by < 28) by = 28;
		int32_t btnY = by + boxH - btnH - 10;

		this->refreshBtn->posX = bx + 12;
		this->refreshBtn->posY = btnY;
		this->refreshBtn->width = btnW;
		this->refreshBtn->height = btnH;

		this->laterBtn->posX = bx + 12 + btnW + btnGap;
		this->laterBtn->posY = btnY;
		this->laterBtn->width = btnW;
		this->laterBtn->height = btnH;
	}

	virtual bool_t renderGameBehind() override {
		return this->returnToWorld ? 1 : 0;
	}

	virtual bool_t isPauseScreen() override {
		return this->returnToWorld ? 1 : 0;
	}

	void closeDialog() {
		WebOverlayUI::setUpdatePromptActive(false);
		if(this->returnToWorld && this->minecraft->level && this->minecraft->levelGenerated) {
			this->minecraft->setScreen(new PauseScreen(0));
		} else {
			this->minecraft->screenChooser.setScreen(START_MENU_SCREEN);
		}
	}

	virtual bool_t handleBackEvent(bool_t a2) override {
		if(!a2) {
			this->closeDialog();
		}
		return 1;
	}

	virtual void buttonClicked(Button* a2) override {
		if(a2 == this->refreshBtn) {
			WebOverlayUI::requestReloadToUpdate();
			return;
		}
		if(a2 == this->laterBtn) {
			this->closeDialog();
			return;
		}
	}

	virtual void render(int32_t a2, int32_t a3, float a4) override {
		this->renderBackground(0);
		int32_t boxW = (this->width > 250) ? 226 : (this->width - 20);
		if(boxW < 156) boxW = 156;
		int32_t boxH = 98;
		int32_t bx = (this->width - boxW) / 2;
		int32_t by = 26 + (this->height - 26 - boxH) / 2;
		if(by < 28) by = 28;

		glDisable(GL_TEXTURE_2D);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		auto fillBox = [](float x0, float y0, float x1, float y1, uint32_t argb) {
			float a = (float)((argb >> 24) & 0xFF) / 255.0f;
			float r = (float)((argb >> 16) & 0xFF) / 255.0f;
			float g = (float)((argb >> 8) & 0xFF) / 255.0f;
			float b = (float)(argb & 0xFF) / 255.0f;
			glColor4f(r, g, b, a);
			Tesselator& t = Tesselator::instance;
			t.begin(0);
			t.vertex(x0, y1, 0.0f);
			t.vertex(x1, y1, 0.0f);
			t.vertex(x1, y0, 0.0f);
			t.vertex(x0, y0, 0.0f);
			t.draw(1);
		};
		fillBox((float)(bx - 2), (float)(by - 2), (float)(bx + boxW + 2), (float)(by + boxH + 2), 0xFF0A0A0Au);
		fillBox((float)(bx - 1), (float)(by - 1), (float)(bx + boxW + 1), (float)(by + boxH + 1), 0xFFB89638u);
		fillBox((float)bx, (float)by, (float)(bx + boxW), (float)(by + boxH), 0xE6202020u);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glEnable(GL_TEXTURE_2D);

		if(this->minecraft && this->minecraft->font) {
			Font* f = this->minecraft->font;
			std::string l1 = "A new OldPE update is ready!";
			std::string l2 = "Current: v" + WebOverlayUI::getCurrentVersion() + "  ->  Latest: v" + WebOverlayUI::getLatestVersion();
			std::string l3 = WebOverlayUI::isDataUpdateIncluded()
				? "Includes updated textures & assets"
				: "Fast refresh (assets stay cached)";
			std::string l4 = "Click Refresh Now to apply.";

			f->drawShadow(l1, (float)(bx + (boxW - f->width(l1)) / 2), (float)(by + 10), 0xFFFFFF55u);
			f->drawShadow(l2, (float)(bx + (boxW - f->width(l2)) / 2), (float)(by + 24), 0xFFFFFFFFu);
			f->drawShadow(l3, (float)(bx + (boxW - f->width(l3)) / 2), (float)(by + 37),
				WebOverlayUI::isDataUpdateIncluded() ? 0xFF7CE8FFu : 0xFFCCCCCCu);
			f->drawShadow(l4, (float)(bx + (boxW - f->width(l4)) / 2), (float)(by + 50), 0xFFBBBBBBu);
		}

		Screen::render(a2, a3, a4);

		if(this->refreshBtn) {
			glDisable(GL_TEXTURE_2D);
			glColor4f(1.0f, 0.85f, 0.28f, 1.0f);
			Tesselator& t = Tesselator::instance;
			float rx0 = (float)this->refreshBtn->posX + 1.0f;
			float rx1 = (float)(this->refreshBtn->posX + this->refreshBtn->width) - 1.0f;
			float ry1 = (float)(this->refreshBtn->posY + this->refreshBtn->height);
			t.begin(0);
			t.vertex(rx0, ry1, 0.0f);
			t.vertex(rx1, ry1, 0.0f);
			t.vertex(rx1, ry1 - 2.0f, 0.0f);
			t.vertex(rx0, ry1 - 2.0f, 0.0f);
			t.draw(1);
			glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
			glEnable(GL_TEXTURE_2D);
		}
	}
};

} // namespace

Screen* oldpe_create_web_settings_screen(bool inWorld) {
	return new WebSettingsScreen(inWorld);
}

Screen* oldpe_create_update_prompt_screen(bool returnToWorld) {
#ifdef OLDPE_ANDROID
	return VrUpdater::createUpdateScreen(returnToWorld);
#else
	return new UpdatePromptScreen(returnToWorld);
#endif
}

// ---- Official PauseScreen with native "Web Settings" button + Players / Live World Map tabs ----
namespace {

enum class PauseRightTab { Players = 0, Map = 1 };

static PauseRightTab s_pauseTab = PauseRightTab::Players;
static bool s_mapZoom2x = false;
static PauseScreen* s_pauseOwner = nullptr;
static Touch::TButton* s_tabPlayersBtn = nullptr;
static Touch::TButton* s_tabMapBtn = nullptr;
static Touch::TButton* s_mapZoomBtn = nullptr;
static Touch::TButton* s_updateNowBtn = nullptr;
static int32_t s_panelX = 0;
static int32_t s_panelY = 0;
static int32_t s_panelW = 0;
static int32_t s_panelH = 0;

static GLuint s_mapTexId = 0;
static bool s_mapTexAllocated = false;
static uint8_t s_mapPixels[256 * 256 * 4];
static uint8_t s_mapTopY[256 * 256];
static uint8_t s_mapIsWater[256 * 256];
static int32_t s_mapLastRefreshTick = -999;
static Level* s_mapLastLevel = nullptr;
static bool s_mapLastNether = false;
static std::vector<uint8_t> s_playerWorlds;
static bool s_lastPauseNether = false;
static int32_t s_lastPlayerListW = 0;

static bool isPlayerInNether(Player* p, Minecraft* mc) {
	if(!p) return g_oldpeNetherAtmosphere;
	if(mc && mc->player && (p == mc->player || p->username == mc->player->username)) {
		return g_oldpeNetherAtmosphere;
	}
	// NostalgiaCore hides players in another dimension at (-256, 128, -256)
	bool otherWorld = (p->posX < -64.0f || p->posZ < -64.0f);
	return otherWorld ? !g_oldpeNetherAtmosphere : g_oldpeNetherAtmosphere;
}

static inline uint32_t getTileMapColor(uint8_t id, uint8_t meta) {
	// Returns 0xRRGGBB for classic MCPE 0.8.1 top-down map rendering
	static const uint32_t kWoolColors[16] = {
		0xE8E8E8, 0xD87F33, 0xB24CD8, 0x6699D8,
		0xE5E533, 0x7FCC19, 0xF27FA5, 0x4C4C4C,
		0x999999, 0x4C7F99, 0x7F3FB2, 0x334CB2,
		0x664C33, 0x667F33, 0x993333, 0x191919
	};
	switch(id) {
		case 1: return 0x7E7E7E; // Stone
		case 2: return 0x5EA834; // Grass
		case 3: return 0x8A6140; // Dirt
		case 4: return 0x6B6B6B; // Cobblestone
		case 5: return 0xAD8750; // Wood planks
		case 6: return 0x488228; // Sapling
		case 7: return 0x424242; // Bedrock
		case 8: case 9: return 0x3668D6; // Water
		case 10: case 11: return 0xE65C18; // Lava
		case 12: return 0xDDD196; // Sand
		case 13: return 0x857F7B; // Gravel
		case 14: return 0xA89B54; // Gold ore
		case 15: return 0x8E837B; // Iron ore
		case 16: return 0x5C5C5C; // Coal ore
		case 17: return ((meta & 3) == 2) ? 0xD4D0C4 : (((meta & 3) == 1) ? 0x4A3420 : 0x6B4E30); // Wood log
		case 18: return ((meta & 3) == 1) ? 0x2F5E34 : (((meta & 3) == 2) ? 0x528836 : 0x3C7C24); // Leaves
		case 19: return 0xC8BE42; // Sponge
		case 20: return 0xA8D4E6; // Glass
		case 21: return 0x52649E; // Lapis ore
		case 22: return 0x2B4DA6; // Lapis block
		case 24: return 0xD6C888; // Sandstone
		case 26: return 0xB83232; // Bed
		case 35: return kWoolColors[meta & 15]; // Wool
		case 41: return 0xF2D43C; // Gold block
		case 42: return 0xD8D8D8; // Iron block
		case 43: case 44: return 0x8C8C8C; // Slabs
		case 45: return 0x9E4B3B; // Bricks
		case 46: return 0xC83C2C; // TNT
		case 47: return 0x9A7646; // Bookshelf
		case 48: return 0x5C7852; // Moss stone
		case 49: return 0x2A1E3B; // Obsidian
		case 53: return 0xA8824D; // Wood stairs
		case 54: return 0xAC7C2C; // Chest
		case 56: return 0x62B8BC; // Diamond ore
		case 57: return 0x54D8D2; // Diamond block
		case 58: return 0x90623A; // Crafting table
		case 59: return 0xC6A832; // Wheat
		case 60: return 0x66442A; // Farmland
		case 61: case 62: return 0x646464; // Furnace
		case 64: return 0x987442; // Door
		case 67: return 0x6E6E6E; // Cobble stairs
		case 73: case 74: return 0x8E5E5E; // Redstone ore
		case 78: case 80: return 0xEFF2F8; // Snow
		case 79: return 0x8EC4F5; // Ice
		case 81: return 0x1E6C22; // Cactus
		case 82: return 0x9CA4B2; // Clay
		case 83: return 0x6EA83C; // Sugar cane
		case 52: return 0x323F4D; // Monster spawner
		case 85: case 107: return 0xA47E4A; // Fence / gate
		case 86: case 91: return 0xD47A1E; // Pumpkin
		case 87: return 0x703030; // Netherrack
		case 88: return 0x564133; // Soul sand
		case 89: return 0xEAD268; // Glowstone
		case 90: return 0xA838F0; // Nether portal
		case 95: return 0x525252; // Invisible bedrock
		case 98: return 0x787878; // Stone brick
		case 103: return 0x7DA82C; // Melon
		case 108: return 0x9E4B3B; // Brick stairs
		case 109: return 0x787878; // Stone brick stairs
		case 112: return 0x48242B; // Nether brick
		case 114: return 0x48242B; // Nether brick stairs
		case 128: return 0xD6C888; // Sandstone stairs
		case 155: case 156: return 0xECE8E0; // Quartz
		case 170: return 0xC4A02E; // Hay bale
		case 171: return kWoolColors[meta & 15]; // Carpet
		case 173: return 0x242424; // Coal block
		case 243: return 0x6E4E34; // Podzol / dirt variant
		case 244: return 0x66922E; // Beetroot
		case 245: return 0x727272; // Stonecutter
		case 246: return 0xA82424; // Glowing obsidian
		case 247: return 0x3C86A4; // Nether reactor
		default: return 0x787878;
	}
}

static inline bool isIgnoredTopTile(uint8_t id) {
	return id == 0 || id == 30 || id == 31 || id == 37 || id == 38 || id == 39 || id == 40
		|| id == 50 || id == 51 || id == 63 || id == 65 || id == 66 || id == 27 || id == 68 || id == 102 || id == 101;
}

static void refreshWorldMapTexture(Minecraft* mc) {
	if(!mc || !mc->level) return;
	Level* level = mc->level;
	if(!s_mapTexId) {
		glGenTextures(1, &s_mapTexId);
		s_mapTexAllocated = false;
	}

	std::memset(s_mapTopY, 0, sizeof(s_mapTopY));
	std::memset(s_mapIsWater, 0, sizeof(s_mapIsWater));

	// Pass 1: scan all 16x16 chunks (256x256 blocks)
	for(int cz = 0; cz < 16; ++cz) {
		for(int cx = 0; cx < 16; ++cx) {
			LevelChunk* chunk = level->getChunk(cx, cz);
			bool ok = (chunk && chunk->loaded && chunk->tiles && !chunk->isEmpty());
			int baseX = cx * 16;
			int baseZ = cz * 16;
			if(!ok) {
				for(int lz = 0; lz < 16; ++lz) {
					int wz = baseZ + lz;
					for(int lx = 0; lx < 16; ++lx) {
						int wx = baseX + lx;
						int idx = (wz * 256 + wx) * 4;
						bool chk = (((wx >> 2) ^ (wz >> 2)) & 1) != 0;
						uint8_t v = chk ? 34 : 26;
						s_mapPixels[idx + 0] = v;
						s_mapPixels[idx + 1] = v + 2;
						s_mapPixels[idx + 2] = v + 6;
						s_mapPixels[idx + 3] = 255;
					}
				}
				continue;
			}
			const uint8_t* tiles = chunk->tiles;
			for(int lz = 0; lz < 16; ++lz) {
				int wz = baseZ + lz;
				int zOff = lz << 7;
				for(int lx = 0; lx < 16; ++lx) {
					int wx = baseX + lx;
					int colOff = (lx << 11) | zOff;
					int topY = 0;
					uint8_t tileId = 0;
					for(int y = 127; y >= 0; --y) {
						uint8_t tid = tiles[colOff | y];
						if(!isIgnoredTopTile(tid)) {
							tileId = tid;
							topY = y;
							break;
						}
					}
					int pIndex = wz * 256 + wx;
					s_mapTopY[pIndex] = (uint8_t)topY;
					int idx = pIndex * 4;
					if(tileId == 0) {
						s_mapPixels[idx + 0] = 24;
						s_mapPixels[idx + 1] = 26;
						s_mapPixels[idx + 2] = 32;
						s_mapPixels[idx + 3] = 255;
						continue;
					}
					if(tileId == 8 || tileId == 9) {
						s_mapIsWater[pIndex] = 1;
						int depth = 1;
						for(int dy = 1; dy <= 10 && topY - dy >= 0; ++dy) {
							uint8_t below = tiles[colOff | (topY - dy)];
							if(below == 8 || below == 9) ++depth;
							else break;
						}
						// Shallow cyan-blue to deep ocean blue
						float shade = 1.12f - (float)depth * 0.045f;
						int r = (int)(54.0f * shade);
						int g = (int)(114.0f * shade);
						int b = (int)(224.0f * shade);
						s_mapPixels[idx + 0] = (uint8_t)(r < 18 ? 18 : (r > 255 ? 255 : r));
						s_mapPixels[idx + 1] = (uint8_t)(g < 40 ? 40 : (g > 255 ? 255 : g));
						s_mapPixels[idx + 2] = (uint8_t)(b < 110 ? 110 : (b > 255 ? 255 : b));
						s_mapPixels[idx + 3] = 255;
						continue;
					}
					uint8_t meta = 0;
					if(tileId == 17 || tileId == 18 || tileId == 35 || tileId == 171) {
						meta = (uint8_t)chunk->getData(lx, topY, lz);
					}
					uint32_t rgb = getTileMapColor(tileId, meta);
					s_mapPixels[idx + 0] = (uint8_t)((rgb >> 16) & 0xFF);
					s_mapPixels[idx + 1] = (uint8_t)((rgb >> 8) & 0xFF);
					s_mapPixels[idx + 2] = (uint8_t)(rgb & 0xFF);
					s_mapPixels[idx + 3] = 255;
				}
			}
		}
	}

	// Pass 2: north-edge hill shading so terrain elevation & buildings pop clearly
	for(int wz = 1; wz < 256; ++wz) {
		for(int wx = 0; wx < 256; ++wx) {
			int pIndex = wz * 256 + wx;
			if(s_mapIsWater[pIndex] || s_mapTopY[pIndex] == 0) continue;
			int northY = (int)s_mapTopY[(wz - 1) * 256 + wx];
			if(northY == 0) continue;
			int dy = (int)s_mapTopY[pIndex] - northY;
			if(dy == 0) continue;
			float mul = (dy > 0) ? 1.13f : 0.84f;
			int idx = pIndex * 4;
			int r = (int)((float)s_mapPixels[idx + 0] * mul);
			int g = (int)((float)s_mapPixels[idx + 1] * mul);
			int b = (int)((float)s_mapPixels[idx + 2] * mul);
			s_mapPixels[idx + 0] = (uint8_t)(r > 255 ? 255 : r);
			s_mapPixels[idx + 1] = (uint8_t)(g > 255 ? 255 : g);
			s_mapPixels[idx + 2] = (uint8_t)(b > 255 ? 255 : b);
		}
	}

	glBindTexture(GL_TEXTURE_2D, s_mapTexId);
	if(mc->texturesPtr) {
		mc->texturesPtr->currentTexture = (int32_t)s_mapTexId;
	}
	if(!s_mapTexAllocated) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_mapPixels);
		s_mapTexAllocated = true;
	} else {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, s_mapPixels);
	}
	s_mapLastLevel = level;
	s_mapLastNether = g_oldpeNetherAtmosphere;
}

static void drawSolidQuad(float x0, float y0, float x1, float y1, uint32_t argb) {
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

static void drawDiamondMarker(float cx, float cy, float radius, uint32_t argb) {
	float a = ((argb >> 24) & 0xFF) / 255.0f;
	float r = ((argb >> 16) & 0xFF) / 255.0f;
	float g = ((argb >> 8) & 0xFF) / 255.0f;
	float b = (argb & 0xFF) / 255.0f;
	glDisable(GL_TEXTURE_2D);
	glColor4f(r, g, b, a);
	Tesselator::instance.begin(4);
	Tesselator::instance.vertex(cx, cy - radius, 0.0f);
	Tesselator::instance.vertex(cx - radius, cy, 0.0f);
	Tesselator::instance.vertex(cx, cy + radius, 0.0f);
	Tesselator::instance.vertex(cx + radius, cy, 0.0f);
	Tesselator::instance.draw(1);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void drawChevronMarker(float cx, float cy, float fx, float fy, float radius, uint32_t argb) {
	float a = ((argb >> 24) & 0xFF) / 255.0f;
	float r = ((argb >> 16) & 0xFF) / 255.0f;
	float g = ((argb >> 8) & 0xFF) / 255.0f;
	float b = (argb & 0xFF) / 255.0f;
	float tipX = cx + fx * radius;
	float tipY = cy + fy * radius;
	float leftX = cx - fx * (radius * 0.65f) - fy * (radius * 0.72f);
	float leftY = cy - fy * (radius * 0.65f) + fx * (radius * 0.72f);
	float tailX = cx - fx * (radius * 0.20f);
	float tailY = cy - fy * (radius * 0.20f);
	float rightX = cx - fx * (radius * 0.65f) + fy * (radius * 0.72f);
	float rightY = cy - fy * (radius * 0.65f) - fx * (radius * 0.72f);
	glDisable(GL_TEXTURE_2D);
	glColor4f(r, g, b, a);
	Tesselator::instance.begin(4);
	Tesselator::instance.vertex(tipX, tipY, 0.0f);
	Tesselator::instance.vertex(leftX, leftY, 0.0f);
	Tesselator::instance.vertex(tailX, tailY, 0.0f);
	Tesselator::instance.vertex(rightX, rightY, 0.0f);
	Tesselator::instance.draw(1);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void syncPauseTabState(PauseScreen* self) {
	if(!self) return;
	bool isMap = (s_pauseTab == PauseRightTab::Map);
	if(self->field_74) {
		self->field_74->setActiveAndVisibility(isMap ? 0 : 1, isMap ? 0 : 1);
		auto it = std::find(self->elements.begin(), self->elements.end(), self->field_74);
		if(isMap) {
			if(it != self->elements.end()) {
				self->elements.erase(it);
			}
		} else {
			if(it == self->elements.end()) {
				self->elements.push_back(self->field_74);
			}
		}
	}
	if(s_mapZoomBtn) {
		s_mapZoomBtn->setActiveAndVisibility(isMap ? 1 : 0, isMap ? 1 : 0);
		s_mapZoomBtn->setMsg(s_mapZoom2x ? "2x" : "1x");
	}
	if(s_tabPlayersBtn) {
		int n = (self->minecraft && self->minecraft->level) ? (int)self->minecraft->level->players.size() : 0;
		char buf[32];
		std::snprintf(buf, sizeof(buf), "Players (%d)", n);
		s_tabPlayersBtn->setMsg(buf);
	}
	if(s_tabMapBtn) {
		s_tabMapBtn->setMsg("Map");
	}
}

static void renderWorldMapPanel(PauseScreen* self) {
	if(!self || !self->minecraft || !self->minecraft->level || s_panelW < 24 || s_panelH < 32) return;
	Minecraft* mc = self->minecraft;
	Level* level = mc->level;
	if(!s_mapTexAllocated || s_mapLastLevel != level || s_mapLastNether != g_oldpeNetherAtmosphere) {
		refreshWorldMapTexture(mc);
		s_mapLastRefreshTick = self->tickCounter;
	}

	DisableState noCull(GL_CULL_FACE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	// Panel backdrop & pixel bevel frame matching native MCPE dark containers
	float px0 = (float)s_panelX;
	float py0 = (float)s_panelY;
	float px1 = (float)(s_panelX + s_panelW);
	float py1 = (float)(s_panelY + s_panelH);
	drawSolidQuad(px0, py0, px1, py1, 0xCC181818u);
	drawSolidQuad(px0, py0, px1, py0 + 1.0f, 0xFF000000u);
	drawSolidQuad(px0, py1 - 1.0f, px1, py1, 0xFF484848u);
	drawSolidQuad(px0, py0, px0 + 1.0f, py1, 0xFF000000u);
	drawSolidQuad(px1 - 1.0f, py0, px1, py1, 0xFF484848u);

	Font* font = mc->font;
	const float headerH = 13.0f;
	if(font) {
		const char* prefix = "World: ";
		const char* worldLabel = g_oldpeNetherAtmosphere ? "Nether" : "Overworld";
		uint32_t worldColor = g_oldpeNetherAtmosphere ? 0xFFFF7755u : 0xFF77EE77u;
		float prefixW = (float)font->width(prefix);
		float worldW = (float)font->width(worldLabel);
		font->drawShadow(prefix, px0 + 4.0f, py0 + 3.0f, 0xFFB8B8B8u);
		font->drawShadow(worldLabel, px0 + 4.0f + prefixW, py0 + 3.0f, worldColor);

		int totalPlayers = (int)level->players.size();
		if(totalPlayers > 1) {
			int hereCount = 0;
			for(auto* p : level->players) {
				if(p && isPlayerInNether(p, mc) == g_oldpeNetherAtmosphere) {
					++hereCount;
				}
			}
			char cntBuf[24];
			std::snprintf(cntBuf, sizeof(cntBuf), "%d/%d", hereCount, totalPlayers);
			float cntW = (float)font->width(cntBuf);
			float cntX = px1 - cntW - 4.0f;
			if(cntX > px0 + 4.0f + prefixW + worldW + 4.0f) {
				font->drawShadow(cntBuf, cntX, py0 + 3.0f, 0xFFA8A8A8u);
			}
		}
	}

	const float footerH = 16.0f;
	float availW = (float)s_panelW - 10.0f;
	float availH = (float)s_panelH - headerH - footerH - 6.0f;
	float mapSize = (availW < availH) ? availW : availH;
	if(mapSize < 24.0f) mapSize = 24.0f;
	float mapX = (float)(int)(px0 + ((float)s_panelW - mapSize) * 0.5f);
	float mapY = (float)(int)(py0 + headerH + 2.0f + (availH - mapSize) * 0.5f);

	// Viewport UVs in [0, 1] over the 256x256 world
	float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
	if(s_mapZoom2x && mc->player) {
		float cx = mc->player->posX / 256.0f;
		float cz = mc->player->posZ / 256.0f;
		const float span = 0.5f; // 128x128 blocks
		u0 = cx - span * 0.5f;
		v0 = cz - span * 0.5f;
		if(u0 < 0.0f) u0 = 0.0f;
		if(v0 < 0.0f) v0 = 0.0f;
		if(u0 > 1.0f - span) u0 = 1.0f - span;
		if(v0 > 1.0f - span) v0 = 1.0f - span;
		u1 = u0 + span;
		v1 = v0 + span;
	}

	// Crisp border behind map
	drawSolidQuad(mapX - 1.0f, mapY - 1.0f, mapX + mapSize + 1.0f, mapY + mapSize + 1.0f, 0xFF000000u);

	// Draw 256x256 terrain texture
	if(s_mapTexId && mc->texturesPtr) {
		mc->texturesPtr->bind(s_mapTexId);
		glEnable(GL_TEXTURE_2D);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		Tesselator::instance.begin(4);
		Tesselator::instance.vertexUV(mapX, mapY + mapSize, 0.0f, u0, v1);
		Tesselator::instance.vertexUV(mapX + mapSize, mapY + mapSize, 0.0f, u1, v1);
		Tesselator::instance.vertexUV(mapX + mapSize, mapY, 0.0f, u1, v0);
		Tesselator::instance.vertexUV(mapX, mapY, 0.0f, u0, v0);
		Tesselator::instance.draw(1);
	}

	auto worldToMap = [&](float wx, float wz, float& outX, float& outY) -> bool {
		float nu = wx / 256.0f;
		float nv = wz / 256.0f;
		if(nu < u0 || nu > u1 || nv < v0 || nv > v1) return false;
		outX = mapX + ((nu - u0) / (u1 - u0)) * mapSize;
		outY = mapY + ((nv - v0) / (v1 - v0)) * mapSize;
		return true;
	};

	// World spawn / Entrance shrine marker (purple-rimmed gold in Nether, gold square in Overworld)
	TilePos spawn = level->getSharedSpawnPos();
	float spX = 0.0f, spY = 0.0f;
	if(worldToMap((float)spawn.x + 0.5f, (float)spawn.z + 0.5f, spX, spY)) {
		drawSolidQuad(spX - 2.5f, spY - 2.5f, spX + 2.5f, spY + 2.5f, 0xFF000000u);
		drawSolidQuad(spX - 1.5f, spY - 1.5f, spX + 1.5f, spY + 1.5f, g_oldpeNetherAtmosphere ? 0xFFC058FFu : 0xFFFFD840u);
	}

	// Nether Boss Arena emblem (pulsing crimson crown-diamond when alive, purple-gold EXIT emblem when defeated)
	if(g_oldpeNetherAtmosphere && g_oldpeNetherHasBoss) {
		float bwx = (float)g_oldpeNetherBossX + 0.5f;
		float bwz = (float)g_oldpeNetherBossZ + 0.5f;
		float bx = 0.0f, by = 0.0f;
		bool inView = worldToMap(bwx, bwz, bx, by);
		if(!inView) {
			// Clamp onto map border when zoomed 2x so player still sees Boss direction!
			float nu = bwx / 256.0f;
			float nv = bwz / 256.0f;
			if(nu < u0) nu = u0;
			if(nu > u1) nu = u1;
			if(nv < v0) nv = v0;
			if(nv > v1) nv = v1;
			bx = mapX + ((nu - u0) / (u1 - u0)) * mapSize;
			by = mapY + ((nv - v0) / (v1 - v0)) * mapSize;
			if(bx < mapX + 5.0f) bx = mapX + 5.0f;
			if(bx > mapX + mapSize - 5.0f) bx = mapX + mapSize - 5.0f;
			if(by < mapY + 5.0f) by = mapY + 5.0f;
			if(by > mapY + mapSize - 5.0f) by = mapY + mapSize - 5.0f;
		}
		float pulse = 0.5f + 0.5f * std::sin((float)self->tickCounter * 0.25f);
		if(!g_oldpeNetherBossDefeated) {
			float outerR = 5.4f + pulse * 1.0f;
			drawDiamondMarker(bx, by, outerR, 0xFF000000u);
			drawDiamondMarker(bx, by, outerR - 1.2f, 0xFFFF3828u);
			drawDiamondMarker(bx, by, 2.0f, 0xFFFFD84Au);
		} else {
			drawDiamondMarker(bx, by, 5.2f, 0xFF000000u);
			drawDiamondMarker(bx, by, 4.0f, 0xFFC85CFFu);
			drawDiamondMarker(bx, by, 1.8f, 0xFFFFE066u);
		}
		if(font) {
			const char* bTag = g_oldpeNetherBossDefeated ? "EXIT" : "BOSS";
			uint32_t bCol = g_oldpeNetherBossDefeated ? 0xFFE098FFu : 0xFFFF6650u;
			float tw = (float)font->width(bTag);
			float tx = bx - tw * 0.5f;
			float ty = by - 13.0f;
			if(tx < mapX + 2.0f) tx = mapX + 2.0f;
			if(tx + tw > mapX + mapSize - 2.0f) tx = mapX + mapSize - 2.0f - tw;
			if(ty < mapY + 2.0f) ty = by + 6.0f;
			drawSolidQuad(tx - 1.5f, ty - 1.0f, tx + tw + 1.5f, ty + 8.5f, 0xB8000000u);
			font->drawShadow(bTag, tx, ty, bCol);
		}
	}

	// Other online players in current world (cyan dot + clamped nametag)
	for(auto* p : level->players) {
		if(!p || p == mc->player) continue;
		float ox = 0.0f, oy = 0.0f;
		if(!worldToMap(p->posX, p->posZ, ox, oy)) continue;
		drawSolidQuad(ox - 2.5f, oy - 2.5f, ox + 2.5f, oy + 2.5f, 0xFF000000u);
		drawSolidQuad(ox - 1.5f, oy - 1.5f, ox + 1.5f, oy + 1.5f, 0xFF40E8FFu);
		if(font && !p->username.empty()) {
			float tw = (float)font->width(p->username);
			float tx = ox - tw * 0.5f;
			float ty = oy - 11.0f;
			if(tx < mapX + 2.0f) tx = mapX + 2.0f;
			if(tx + tw > mapX + mapSize - 2.0f) tx = mapX + mapSize - 2.0f - tw;
			if(ty < mapY + 2.0f) ty = oy + 4.0f;
			drawSolidQuad(tx - 1.5f, ty - 1.0f, tx + tw + 1.5f, ty + 8.5f, 0xA8000000u);
			font->drawShadow(p->username, tx, ty, 0xFFFFFFFFu);
		}
	}

	// Local player directional chevron marker (always on top)
	if(mc->player) {
		float mx = 0.0f, my = 0.0f;
		if(worldToMap(mc->player->posX, mc->player->posZ, mx, my)) {
			float rad = mc->player->yaw * 0.0174532925f;
			float fx = -std::sin(rad);
			float fy = std::cos(rad);
			drawChevronMarker(mx, my, fx, fy, 5.2f, 0xFF000000u);
			drawChevronMarker(mx, my, fx, fy, 3.8f, 0xFF55FF55u);
		}
	}

	// Compass labels (N / S / W / E)
	if(font && mapSize >= 56.0f) {
		float nw = (float)font->width("N");
		float sw = (float)font->width("S");
		float ew = (float)font->width("E");
		font->drawShadow("N", mapX + (mapSize - nw) * 0.5f, mapY + 2.0f, 0xCCFFFFFFu);
		font->drawShadow("S", mapX + (mapSize - sw) * 0.5f, mapY + mapSize - 9.0f, 0xAAFFFFFFu);
		font->drawShadow("W", mapX + 2.5f, mapY + (mapSize - 8.0f) * 0.5f, 0xAAFFFFFFu);
		font->drawShadow("E", mapX + mapSize - ew - 2.0f, mapY + (mapSize - 8.0f) * 0.5f, 0xAAFFFFFFu);
	}

	// Footer: local player coordinates (X / Y / Z)
	if(font && mc->player) {
		char coordBuf[48];
		std::snprintf(coordBuf, sizeof(coordBuf), "X:%d Y:%d Z:%d",
			(int)std::floor(mc->player->posX),
			(int)std::floor(mc->player->posY),
			(int)std::floor(mc->player->posZ));
		font->drawShadow(coordBuf, px0 + 4.0f, py1 - 12.0f, 0xFFE8E8E8u);
	}
}

} // namespace

PauseScreen::PauseScreen(bool_t a2)
	: Screen() {
	this->field_5C = a2;
	this->field_54 = 0;
	this->tickCounter = 0;
	this->backToGameButton = 0;
	this->quitToTitleButton = 0;
	this->quitAndCopyMapButton = 0;
	this->optionsButton = 0;
	this->field_74 = 0;
}

bool_t PauseScreen::playerListChanged(std::vector<Player*>& a2) {
	if(s_lastPauseNether != g_oldpeNetherAtmosphere) return 1;
	if(s_lastPlayerListW != s_panelW) return 1;
	int32_t sz = (int32_t)this->players.size();
	if(sz != (int32_t)a2.size() || (int32_t)s_playerWorlds.size() != sz) return 1;
	for(int32_t i = 0; i != sz; ++i) {
		if(this->players[i] != a2[i]) return 1;
		uint8_t curWorld = isPlayerInNether(a2[i], this->minecraft) ? 1 : 0;
		if(s_playerWorlds[i] != curWorld) return 1;
	}
	return 0;
}

void PauseScreen::rebuildPlayerList(std::vector<Player*>& a2) {
	this->field_74->clearAll();
	s_playerWorlds.clear();
	s_lastPauseNether = g_oldpeNetherAtmosphere;
	s_lastPlayerListW = s_panelW;

	int32_t rowW = (this->field_74->width > 12) ? (this->field_74->width - 2 * this->field_74->field_40) : s_panelW;
	Font* font = this->minecraft ? this->minecraft->font : nullptr;

	for(auto& p: a2) {
		bool inNether = isPlayerInNether(p, this->minecraft);
		s_playerWorlds.push_back(inNether ? 1 : 0);

		std::shared_ptr<GuiElementContainer> ptr(new GuiElementContainer(0, 1, 0, 0, 0, 15));
		ptr->setBackground(this->minecraft, "gui/spritesheet.png", IntRectangle{0, 54, 3, 3}, 1, 1);

		std::string tag = inNether ? "[Nether]" : ((rowW > 0 && rowW < 120) ? "[World]" : "[Overworld]");
		int32_t tagColor = inNether ? (int32_t)0xFFFF7755u : (int32_t)0xFF77EE77u;
		int32_t tagW = font ? font->width(tag) : (int32_t)(tag.size() * 6);

		std::string displayName = p ? p->username : "";
		if(font && rowW > 0) {
			int32_t maxNameW = rowW - tagW - 12;
			if(maxNameW > 18 && font->width(displayName) > maxNameW) {
				while(displayName.size() > 2 && font->width(displayName + "..") > maxNameW) {
					displayName.pop_back();
				}
				displayName += "..";
			}
		}

		int32_t nameColor = (int32_t)0xFFD0D0D0u;
		if(p && this->minecraft && this->minecraft->player && p->username == this->minecraft->player->username) {
			nameColor = (int32_t)0xFFFFFFFFu;
		}
		std::shared_ptr<Label> nameLabel(new Label(displayName, this->minecraft, nameColor, 0, 0, 0, 1));
		nameLabel->posX = 4;
		nameLabel->posY = 4;
		nameLabel->height = 12;
		ptr->addChild(nameLabel);

		std::shared_ptr<Label> worldLabel(new Label(tag, this->minecraft, tagColor, 0, 0, 0, 1));
		int32_t tagX = (rowW > tagW + 8) ? (rowW - tagW - 4) : (font ? (font->width(displayName) + 8) : 64);
		worldLabel->posX = tagX;
		worldLabel->posY = 4;
		worldLabel->height = 12;
		ptr->addChild(worldLabel);

		this->field_74->addChild(ptr);
	}
	this->field_74->setupPositions();
}

PauseScreen::~PauseScreen() {
	WebOverlayUI::clearBackToGameHotspot(this);
	if(s_pauseOwner == this) {
		safeRemove<Touch::TButton>(s_tabPlayersBtn);
		safeRemove<Touch::TButton>(s_tabMapBtn);
		safeRemove<Touch::TButton>(s_mapZoomBtn);
		safeRemove<Touch::TButton>(s_updateNowBtn);
		s_pauseOwner = nullptr;
	}
	safeRemove<Button>(this->backToGameButton);
	safeRemove<Button>(this->quitToTitleButton);
	safeRemove<Button>(this->quitAndCopyMapButton);
	safeRemove<Button>(this->optionsButton);
	safeRemove<PackedScrollContainer>(this->field_74);
	safeRemove<Label>(this->gameMenuLabel);
}

void PauseScreen::render(int32_t a2, int32_t a3, float a4) {
	this->renderBackground(0);
	if(s_pauseTab == PauseRightTab::Map) {
		renderWorldMapPanel(this);
	}
	Screen::render(a2, a3, a4);

	// Highlight active right-panel tab with a bright pixel underline bar
	Touch::TButton* activeTab = (s_pauseTab == PauseRightTab::Map) ? s_tabMapBtn : s_tabPlayersBtn;
	if(activeTab) {
		float ax0 = (float)activeTab->posX + 1.0f;
		float ax1 = (float)(activeTab->posX + activeTab->width) - 1.0f;
		float ay1 = (float)(activeTab->posY + activeTab->height);
		drawSolidQuad(ax0, ay1 - 2.0f, ax1, ay1, 0xFF55FF55u);
	}
	if(s_updateNowBtn && s_updateNowBtn->visible) {
		float ux0 = (float)s_updateNowBtn->posX + 1.0f;
		float ux1 = (float)(s_updateNowBtn->posX + s_updateNowBtn->width) - 1.0f;
		float uy1 = (float)(s_updateNowBtn->posY + s_updateNowBtn->height);
		drawSolidQuad(ux0, uy1 - 2.0f, ux1, uy1, 0xFFFFD84Au);
	}
}

void PauseScreen::init() {
	if(s_pauseOwner != nullptr && s_pauseOwner != this) {
		safeRemove<Touch::TButton>(s_tabPlayersBtn);
		safeRemove<Touch::TButton>(s_tabMapBtn);
		safeRemove<Touch::TButton>(s_mapZoomBtn);
		safeRemove<Touch::TButton>(s_updateNowBtn);
	}
	s_pauseOwner = this;
	s_mapLastRefreshTick = -999;
	s_playerWorlds.clear();
	s_lastPlayerListW = 0;

	this->backToGameButton = new Touch::TButton(1, "Back to game", 0);
	this->quitToTitleButton = new Touch::TButton(2, "Quit to title", 0);
#ifdef OLDPE_ANDROID
	this->quitAndCopyMapButton = new Touch::TButton(3, "Account & HUD", 0);
#else
	this->quitAndCopyMapButton = new Touch::TButton(3, "Web Settings", 0);
#endif
	this->optionsButton = new Touch::TButton(4, "Options", 0);
	((Touch::TButton*)this->backToGameButton)->init(this->minecraft);
	((Touch::TButton*)this->quitToTitleButton)->init(this->minecraft);
	((Touch::TButton*)this->quitAndCopyMapButton)->init(this->minecraft);
	((Touch::TButton*)this->optionsButton)->init(this->minecraft);

	s_tabPlayersBtn = new Touch::TButton(10, "Players", 0);
	s_tabMapBtn = new Touch::TButton(11, "Map", 0);
	s_mapZoomBtn = new Touch::TButton(12, s_mapZoom2x ? "2x" : "1x", 0);
	s_updateNowBtn = new Touch::TButton(13, "Update Now", 0);
	s_tabPlayersBtn->init(this->minecraft);
	s_tabMapBtn->init(this->minecraft);
	s_mapZoomBtn->init(this->minecraft);
	s_updateNowBtn->init(this->minecraft);
	{
		bool avail = WebOverlayUI::isUpdateAvailable();
		s_updateNowBtn->visible = avail ? 1 : 0;
		s_updateNowBtn->active = avail ? 1 : 0;
		if(avail) {
			s_updateNowBtn->setMsg("Update Now (v" + WebOverlayUI::getLatestVersion() + ")");
		}
	}

	this->gameMenuLabel = new Label("Game menu", this->minecraft, -1, 0, 0, 0, 1);
	this->field_74 = new PackedScrollContainer(1, 0, 1);
	this->field_74->setBackground(this->minecraft, "gui/spritesheet.png", IntRectangle{0, 53, 3, 4}, 1, 1);
	this->buttons.push_back(this->backToGameButton);
	this->buttons.push_back(this->optionsButton);
	this->buttons.push_back(this->quitAndCopyMapButton);
	this->buttons.push_back(this->quitToTitleButton);
	this->buttons.push_back(s_updateNowBtn);
	this->buttons.push_back(s_tabPlayersBtn);
	this->buttons.push_back(s_tabMapBtn);
	this->buttons.push_back(s_mapZoomBtn);
	this->elements.push_back(this->field_74);
	this->elements.push_back(this->gameMenuLabel);
	if(this->minecraft->rakNetInstance) {
		this->minecraft->rakNetInstance->isServer();
	}
	syncPauseTabState(this);
}

void PauseScreen::setupPositions() {
	int32_t v2 = this->width / 20;
	int32_t v3 = this->height / 10;
	this->field_54 = 0;

	int32_t btnW = 8 * v2;
	this->backToGameButton->width = btnW;
	this->optionsButton->width = btnW;
	this->quitAndCopyMapButton->width = btnW;
	this->quitToTitleButton->width = btnW;

	int32_t baseY = (this->height < 190) ? 30 : 40;
	int32_t stepY = (this->height < 190) ? 26 : 29;
	this->backToGameButton->posX = v2;
	this->backToGameButton->posY = baseY;
	this->optionsButton->posX = v2;
	this->optionsButton->posY = baseY + stepY;
	this->quitAndCopyMapButton->posX = v2;
	this->quitAndCopyMapButton->posY = baseY + stepY * 2;
	this->quitToTitleButton->posX = v2;
	this->quitToTitleButton->posY = baseY + stepY * 3;
	if(s_updateNowBtn) {
		bool avail = WebOverlayUI::isUpdateAvailable();
		s_updateNowBtn->width = btnW;
		s_updateNowBtn->posX = v2;
		s_updateNowBtn->posY = baseY + stepY * 4;
		s_updateNowBtn->visible = avail ? 1 : 0;
		s_updateNowBtn->active = avail ? 1 : 0;
		if(avail) {
			s_updateNowBtn->setMsg("Update Now (v" + WebOverlayUI::getLatestVersion() + ")");
		}
	}

	this->gameMenuLabel->posX = this->backToGameButton->posX + this->backToGameButton->width / 2 - this->gameMenuLabel->width / 2;
	this->gameMenuLabel->posY = this->backToGameButton->posY - 17;

	// Right-side tabbed panel (Players | Map), clear of top-right FPS/Net HUD
	int32_t rightW = 8 * v2;
	int32_t rightX = this->width - rightW - v2;
	int32_t rightY = (v3 < 20) ? 20 : v3;
	int32_t rightH = this->height - rightY - v3;
	if(rightH < 84) rightH = this->height - rightY - 6;

	const int32_t tabH = 18;
	const int32_t tabGap = 2;
	int32_t leftTabW = (rightW - tabGap) / 2;
	int32_t rightTabW = rightW - leftTabW - tabGap;
	if(s_tabPlayersBtn) {
		s_tabPlayersBtn->posX = rightX;
		s_tabPlayersBtn->posY = rightY;
		s_tabPlayersBtn->width = leftTabW;
		s_tabPlayersBtn->height = tabH;
	}
	if(s_tabMapBtn) {
		s_tabMapBtn->posX = rightX + leftTabW + tabGap;
		s_tabMapBtn->posY = rightY;
		s_tabMapBtn->width = rightTabW;
		s_tabMapBtn->height = tabH;
	}

	s_panelX = rightX;
	s_panelY = rightY + tabH + 2;
	s_panelW = rightW;
	s_panelH = rightH - tabH - 2;
	if(s_panelH < 48) s_panelH = 48;

	this->field_74->posX = s_panelX;
	this->field_74->posY = s_panelY;
	this->field_74->width = s_panelW;
	this->field_74->height = s_panelH;

	if(s_mapZoomBtn) {
		s_mapZoomBtn->width = 24;
		s_mapZoomBtn->height = 13;
		s_mapZoomBtn->posX = s_panelX + s_panelW - s_mapZoomBtn->width - 2;
		s_mapZoomBtn->posY = s_panelY + s_panelH - s_mapZoomBtn->height - 2;
	}
	syncPauseTabState(this);

	if(this->backToGameButton) {
		WebOverlayUI::setBackToGameHotspot(
			this,
			(float)this->backToGameButton->posX,
			(float)this->backToGameButton->posY,
			(float)this->backToGameButton->width,
			(float)this->backToGameButton->height
		);
	}
}

void PauseScreen::tick() {
	if(this->minecraft && this->minecraft->level) {
		if(this->playerListChanged(this->minecraft->level->players)) {
			this->rebuildPlayerList(this->minecraft->level->players);
			this->players = this->minecraft->level->players;
			syncPauseTabState(this);
		}
		if(s_pauseTab == PauseRightTab::Map) {
			if(this->tickCounter - s_mapLastRefreshTick >= 10 || s_mapLastLevel != this->minecraft->level) {
				refreshWorldMapTexture(this->minecraft);
				s_mapLastRefreshTick = this->tickCounter;
			}
		}
	}
	if(s_updateNowBtn) {
		bool avail = WebOverlayUI::isUpdateAvailable();
		if((s_updateNowBtn->visible != 0) != avail || (s_updateNowBtn->active != 0) != avail) {
			s_updateNowBtn->visible = avail ? 1 : 0;
			s_updateNowBtn->active = avail ? 1 : 0;
			if(avail) {
				s_updateNowBtn->setMsg("Update Now (v" + WebOverlayUI::getLatestVersion() + ")");
			}
		}
	}
	++this->tickCounter;
}

void PauseScreen::buttonClicked(Button* a2) {
	if(!a2) return;
	if(s_updateNowBtn && s_updateNowBtn->visible && s_updateNowBtn->active && WebOverlayUI::isUpdateAvailable() && a2->buttonID == s_updateNowBtn->buttonID) {
#ifdef OLDPE_ANDROID
		this->minecraft->setScreen(oldpe_create_update_prompt_screen(true));
#else
		WebOverlayUI::requestReloadToUpdate();
#endif
		return;
	}
	if(a2->buttonID == this->backToGameButton->buttonID) {
		this->minecraft->setScreen(0);
		return;
	}
	if(a2->buttonID == this->quitToTitleButton->buttonID) {
		this->minecraft->leaveGame(0, 1);
		return;
	}
	if(a2->buttonID == this->quitAndCopyMapButton->buttonID) {
		this->minecraft->setScreen(oldpe_create_web_settings_screen(true));
		return;
	}
	if(a2->buttonID == this->optionsButton->buttonID) {
		this->minecraft->setScreen(new OptionsScreen(1));
		return;
	}
	if(s_tabPlayersBtn && a2->buttonID == s_tabPlayersBtn->buttonID) {
		s_pauseTab = PauseRightTab::Players;
		syncPauseTabState(this);
		return;
	}
	if(s_tabMapBtn && a2->buttonID == s_tabMapBtn->buttonID) {
		s_pauseTab = PauseRightTab::Map;
		syncPauseTabState(this);
		refreshWorldMapTexture(this->minecraft);
		s_mapLastRefreshTick = this->tickCounter;
		return;
	}
	if(s_mapZoomBtn && a2->buttonID == s_mapZoomBtn->buttonID) {
		s_mapZoom2x = !s_mapZoom2x;
		syncPauseTabState(this);
	}
}
