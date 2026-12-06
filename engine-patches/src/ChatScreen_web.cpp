// Patched ChatScreen for OldPE Web:
// 100% authentic MCPE 0.8.1 native chat UI rendered inside the game canvas
// (black MC input bar + blinking '_' cursor + MC spritesheet stone Send & Back buttons),
// auto-focusing an invisible browser IME input for desktop CJK/English and mobile soft keyboards.
#include <gui/screens/ChatScreen.hpp>
#include <Minecraft.hpp>
#include <cpputils.hpp>
#include <entity/LocalPlayer.hpp>
#include <gui/buttons/BlankButton.hpp>
#include <gui/buttons/Button.hpp>
#include <gui/buttons/ImageWithBackground.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <network/RakNetInstance.hpp>
#include <network/packet/MessagePacket.hpp>
#include <rendering/Font.hpp>
#include <util/Util.hpp>
#include <emscripten.h>
#include "WebOverlayUI.hpp"

extern float oldpe_get_keyboard_inset_ratio();
extern void oldpe_notify_chat_closed();

static int s_chatBlinkTick = 0;
static float s_lastSendRatio = -1.0f;
static float s_lastBarHRatio = -1.0f;
static std::string s_nextChatInitialText;
static std::vector<std::string> s_chatHistory;

void oldpe_set_next_chat_initial_text(const char* text) {
	s_nextChatInitialText = text ? text : "";
}

ChatScreen::ChatScreen()
	: Screen(), field_54(), keyboardVisible(1), field_59(0), closeButton(0), field_60(0), field_64(0), sendChatMessageButton(0) {
}

void ChatScreen::closeWindow() {
	WebOverlayUI::clearChatActionHotspots(this);
	this->keyboardVisible = 0;
	this->minecraft->platform()->hideKeyboard();
	oldpe_notify_chat_closed();
	this->minecraft->setScreen(0);
}

void ChatScreen::drawChatMessages(int32_t a2) {
	int32_t v20 = a2;
	int32_t wrapW = (this->width > 8) ? (this->width - 4) : this->width;
	for(auto& msg: this->chatMessages) {
		if(this->font->containsUnicodeChar(msg.fullMessage)) {
			v20 -= this->font->height(msg.fullMessage, wrapW);
		} else {
			Util::stringSplit(msg.fullMessage, wrapW, this->font->charLength, [&v20, this](const std::string&, float) {
				v20 -= this->font->field_C;
			});
		}

		if(msg.message[0] == '/') {
			this->font->drawWordWrap(msg.fullMessage, 2.0f, (float)v20, (float)wrapW, Color4::GREY.toARGB(), 1, 0);
		} else {
			this->font->drawWordWrap(msg.fullMessage, 2.0f, (float)v20, (float)wrapW, Color4::WHITE.toARGB(), 1, 0);
		}
	}
}

bool_t ChatScreen::guiMessagesUpdated() {
	int32_t sz = this->chatMessages.size();
	if(sz != this->minecraft->gui.chatMessages.size()) {
		return 1;
	}
	for(int32_t i = 0; i != sz; ++i) {
		if(!(this->minecraft->gui.chatMessages[i].fullMessage == this->chatMessages[i].fullMessage)) {
			return 1;
		}
	}
	return 0;
}

void ChatScreen::sendChatMessage() {
	if(this->field_54.size()) {
		MessagePacket v7(this->field_54, this->minecraft->player->username);
		this->minecraft->rakNetInstance->send(v7);
		if(!this->minecraft->isOnlineClient()) {
			this->minecraft->gui.addMessage(this->minecraft->player->username, this->field_54, 200);
		}
		this->field_78.push_back(this->field_54);
		if(s_chatHistory.empty() || s_chatHistory.back() != this->field_54) {
			s_chatHistory.push_back(this->field_54);
			if(s_chatHistory.size() > 64) {
				s_chatHistory.erase(s_chatHistory.begin());
			}
		}
		this->field_84 = (int32_t)this->field_78.size();
		this->field_54 = "";
		this->minecraft->platform()->updateTextBoxText(this->field_54);
	}
	this->closeWindow();
}

void ChatScreen::updateGuiMessages() {
	this->chatMessages = this->minecraft->gui.chatMessages;
}

#ifdef OLDPE_ANDROID
extern void oldpe_android_set_keyboard_close_sends_back(bool closeSendsBack);
#endif

void ChatScreen::updateKeyboardVisibility() {
	if(this->keyboardVisible) {
		this->minecraft->platform()->showKeyboard(this->field_54, 160, 0);
#ifdef OLDPE_ANDROID
		oldpe_android_set_keyboard_close_sends_back(false);
#endif
		this->updateToggleKeyboardButton();
		this->sendChatMessageButton->setActiveAndVisibility(1, 1);
		this->field_60->active = 1;
	} else {
		this->minecraft->platform()->hideKeyboard();
		this->updateToggleKeyboardButton();
		this->sendChatMessageButton->setActiveAndVisibility(1, 1);
		this->field_60->active = 1;
	}
}

void ChatScreen::updateToggleKeyboardButton() {
	ImageDef v12;
	v12.texture = "gui/spritesheet.png";
	v12.texXStart = 36;
	v12.initialized = 1;
	v12.texYStart = this->keyboardVisible ? 9 : 0;
	v12.width = this->keyboardVisible ? 12.0f : 13.0f;
	v12.height = this->keyboardVisible ? 8.0f : 11.0f;
	v12.texWidth = (int32_t)v12.width;
	v12.texHeight = (int32_t)v12.height;
	this->field_64->setImageDef(v12, 0);
	this->field_64->posY = this->height - this->field_64->height;
}

ChatScreen::~ChatScreen() {
	WebOverlayUI::clearChatActionHotspots(this);
	safeRemove<Button>(this->closeButton);
	safeRemove<Button>(this->field_60);
	safeRemove<ImageWithBackground>(this->field_64);
	safeRemove<ImageWithBackground>(this->sendChatMessageButton);
}

void ChatScreen::render(int32_t a2, int32_t a3, float a4) {
	this->renderBackground(0);

	int kbInset = (int)((float)this->height * oldpe_get_keyboard_inset_ratio());
	int usableHeight = this->height - kbInset;
	if(usableHeight < 44) usableHeight = 44;

	int sendW = 20;
	int sendH = 20;
	int inputW = this->width - sendW;
	if(inputW < 40) inputW = 40;

	int textH = this->font->height(this->field_54 + "_", inputW - 8);
	int inputH = textH + 10;
	if(inputH < sendH) inputH = sendH;

	int barTop = usableHeight - inputH;

	// Sync interactive rects to dynamic height (tracks mobile keyboard & multi-line text)
	this->field_60->posX = 0;
	this->field_60->posY = barTop;
	this->field_60->width = inputW;
	this->field_60->height = inputH;
	this->field_60->active = 1;

	this->sendChatMessageButton->posX = inputW;
	this->sendChatMessageButton->posY = usableHeight - sendH;
	this->sendChatMessageButton->width = sendW;
	this->sendChatMessageButton->height = sendH;

	if(this->closeButton) {
		WebOverlayUI::setChatActionHotspots(
			this,
			(float)this->sendChatMessageButton->posX,
			(float)this->sendChatMessageButton->posY,
			(float)this->sendChatMessageButton->width,
			(float)this->sendChatMessageButton->height,
			(float)this->closeButton->posX,
			(float)this->closeButton->posY,
			(float)this->closeButton->width,
			(float)this->closeButton->height
		);
	}

	if(this->width > 0 && this->height > 0) {
		float sendRatio = (float)sendW / (float)this->width;
		float barHRatio = (float)inputH / (float)this->height;
		if(sendRatio != s_lastSendRatio || barHRatio != s_lastBarHRatio) {
			s_lastSendRatio = sendRatio;
			s_lastBarHRatio = barHRatio;
			EM_ASM({
				if (window.OldPEIME && window.OldPEIME.setBarMetrics) {
					window.OldPEIME.setBarMetrics($0, $1);
				}
			}, (double)sendRatio, (double)barHRatio);
		}
	}

	// Chat history right above MC's bottom input bar
	this->drawChatMessages(barTop - 2);

	// Native MC translucent black input box (classic MCPE / MC look, no half-screen black block)
	this->fill(0, barTop, inputW, usableHeight, 0xCC000000);
	this->fill(0, barTop, inputW, barTop + 1, 0x90404040);

	// Render native MC stone buttons (Back at top-right, Send arrow at bottom-right)
	Screen::render(a2, a3, a4);

	// Render live text in native MC bitmap/unicode font with classic blinking '_' cursor
	std::string ss = this->field_54;
	if(((s_chatBlinkTick / 10) & 1) == 0) {
		ss += '_';
	}
	this->font->drawWordWrap(ss, 4.0f, (float)(barTop + 6), (float)(inputW - 8), 0xFFFFFFFF, 1, 0);
}

void ChatScreen::init() {
	s_chatBlinkTick = 0;
	s_lastSendRatio = -1.0f;
	s_lastBarHRatio = -1.0f;
	AppPlatform* v2 = this->minecraft->platform();
	v2->showDialog(2);
	v2->createUserInput();
	this->field_60 = new BlankButton(1);
	this->field_64 = new ImageWithBackground(10);
	this->field_64->init(this->minecraft->texturesPtr, 32, 32, {112, 0, 8, 67}, {120, 0, 8, 67}, 2, 2, "gui/spritesheet.png");
	this->sendChatMessageButton = new ImageWithBackground(2);
	this->sendChatMessageButton->init(this->minecraft->texturesPtr, 32, 32, {112, 0, 8, 67}, {120, 0, 8, 67}, 2, 2, "gui/spritesheet.png");
	ImageDef v27;
	v27.texture = "gui/spritesheet.png";
	v27.initialized = 1;
	v27.width = 12.0;
	v27.height = 12.0;
	v27.texXStart = 48;
	v27.texYStart = 4;
	v27.texWidth = 12;
	v27.texHeight = 12;
	this->sendChatMessageButton->setImageDef(v27, 0);
	this->closeButton = new Touch::TButton(2, "Back", 0);
	this->closeButton->width = 38;
	this->closeButton->height = 18;
	((Touch::TButton*)this->closeButton)->init(this->minecraft);
	this->buttons.push_back(this->closeButton);
	this->buttons.push_back(this->field_60);
	this->buttons.push_back(this->sendChatMessageButton);

	// Pre-fill initial text (e.g. "/" when opened via Slash key for commands)
	if(!s_nextChatInitialText.empty()) {
		this->field_54 = s_nextChatInitialText;
		s_nextChatInitialText.clear();
	}

	// Restore persistent sent-message history so Up Arrow recalls previous messages/commands
	this->field_78 = s_chatHistory;
	this->field_84 = (int32_t)this->field_78.size();

	// Auto-focus invisible browser IME input immediately upon entering ChatScreen
	this->keyboardVisible = 1;
	this->updateKeyboardVisibility();
}

void ChatScreen::setupPositions() {
	this->closeButton->posX = this->width - this->closeButton->width - 4;
	this->closeButton->posY = 8;

	this->field_64->width = 0;
	this->field_64->height = 0;
	this->field_64->visible = 0;

	this->sendChatMessageButton->width = 20;
	this->sendChatMessageButton->height = 20;
	this->sendChatMessageButton->posX = this->width - 20;
	this->sendChatMessageButton->posY = this->height - 20;
	this->sendChatMessageButton->setSize(20.0f, 20.0f);
	this->sendChatMessageButton->setActiveAndVisibility(1, 1);

	this->updateToggleKeyboardButton();
	this->minecraft->gui.field_A94 = 1;
}

bool_t ChatScreen::handleBackEvent(bool_t a2) {
	if(!a2) {
		this->closeWindow();
	}
	return 1;
}

void ChatScreen::tick() {
	++s_chatBlinkTick;
	Screen::tick();
	if(this->guiMessagesUpdated()) {
		this->updateGuiMessages();
	}
}

void ChatScreen::removed() {
	WebOverlayUI::clearChatActionHotspots(this);
	this->minecraft->gui.field_A94 = 0;
	this->keyboardVisible = 0;
	this->minecraft->platform()->hideKeyboard();
	oldpe_notify_chat_closed();
}

void ChatScreen::setTextboxText(const std::string& a2) {
	this->field_54 = a2;
	s_chatBlinkTick = 0;
}

void ChatScreen::buttonClicked(Button* a2) {
	if(a2 == this->closeButton) {
		this->closeWindow();
	} else if(a2 == this->field_60 || a2 == (Button*)this->field_64) {
		// Re-focus hidden IME input (also pops up mobile keyboard if dismissed)
		this->keyboardVisible = 1;
		this->updateKeyboardVisibility();
	} else if(a2 == (Button*)this->sendChatMessageButton) {
		this->sendChatMessage();
	}
}

void ChatScreen::keyPressed(int32_t a2) {
	int32_t v7, sz, v9, v11;
	switch(a2) {
		case 8:
			if(!this->field_54.size()) {
				return;
			}
			this->field_54 = Util::utf8substring(this->field_54, 0, Util::utf8len(this->field_54) - 1);
			goto LABEL_17;
		case 13:
			this->sendChatMessage();
			return;
		case 38:
			v7 = (this->field_84 - 1);
			sz = this->field_78.size();
			v9 = sz - 1;
			if(v9 >= v7) {
				v9 = v7;
			}
			this->field_84 = v9 & ~(v9 >> 31);
			goto LABEL_15;
		case 40:
			v11 = this->field_84 + 1;
			sz = this->field_78.size();
			if(sz < v11) {
				v11 = this->field_78.size();
			}
			this->field_84 = v11 & ~(v11 >> 31);
			if(this->field_84 == sz) {
				this->field_54 = "";
LABEL_17:
				this->minecraft->platform()->updateTextBoxText(this->field_54);
				return;
			}
LABEL_15:
			if(!sz) {
				return;
			}
			this->field_54 = this->field_78[this->field_84];
			goto LABEL_17;
	}
	Screen::keyPressed(a2);
}

void ChatScreen::keyboardNewChar(const std::string& a2, bool_t a3) {
	std::string v8(this->field_54);
	if(this->field_59) {
		v8 = Util::utf8substring(v8, 0, Util::utf8len(v8) - 1);
	}
	v8 += a2;
	this->field_59 = a3;
	if(Util::utf8len(v8) <= 160) {
		this->field_54 = v8;
	}
}
