#include "LoginScreen.hpp"
#include "OldPEAccount.hpp"
#include "OldPENet.hpp"
#include "VirtualKeyboard.hpp"

#include <gui/Screen.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <gui/ScreenChooser.hpp>
#include <Minecraft.hpp>
#include <NinecraftApp.hpp>
#include <AppPlatform.hpp>
#include <Options.hpp>
#include <entity/player/User.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <cpputils.hpp>
#include <unigl.hpp>

extern "C" void oldpe_join_default_server();

namespace {

class OldPELoginScreen : public Screen {
public:
	bool joinAfter;
	Touch::TButton* loginBtn = nullptr;
	Touch::TButton* registerBtn = nullptr;
	Touch::TButton* backBtn = nullptr;
	std::string user;
	std::string pass;
	int focus = 0; // 0 user, 1 password
	int tickCount = 0;
	bool waiting = false;
	bool registerMode = false;
	float fieldX = 0, fieldW = 0, userY = 0, passY = 0, fieldH = 16;

	explicit OldPELoginScreen(bool joinAfter_) : Screen(), joinAfter(joinAfter_) {
		user = OldPEAccount::username();
	}

	virtual ~OldPELoginScreen() {
		safeRemove<Touch::TButton>(this->loginBtn);
		safeRemove<Touch::TButton>(this->registerBtn);
		safeRemove<Touch::TButton>(this->backBtn);
	}

	virtual void init() override {
		this->loginBtn = new Touch::TButton(1, "Login", 0);
		this->registerBtn = new Touch::TButton(2, "Register", 0);
		this->backBtn = new Touch::TButton(3, "Back", 0);
		this->loginBtn->init(this->minecraft);
		this->registerBtn->init(this->minecraft);
		this->backBtn->init(this->minecraft);
		this->buttons.push_back(this->loginBtn);
		this->buttons.push_back(this->registerBtn);
		this->buttons.push_back(this->backBtn);
		this->field_2C.push_back(this->loginBtn);
		this->field_2C.push_back(this->registerBtn);
		this->field_2C.push_back(this->backBtn);
		if(this->minecraft && this->minecraft->platform()) this->minecraft->platform()->showKeyboard(user, 16, 0);
		VirtualKeyboard::show(64, false, false);
		focus = user.empty() ? 0 : 1;
	}

	virtual void removed() override {
		VirtualKeyboard::hide();
		if(this->minecraft && this->minecraft->platform()) this->minecraft->platform()->hideKeyboard();
	}

	virtual void setupPositions() override {
		float top = (float)this->height * (1.0f - VirtualKeyboard::heightRatio());
		fieldW = (float)(this->width > 300 ? 200 : this->width - 90);
		fieldX = ((float)this->width - fieldW) * 0.5f + 24.0f;
		fieldH = 15.0f;
		userY = 16.0f;
		passY = userY + fieldH + 4.0f;
		int btnY = (int)(passY + fieldH + 5.0f);
		int btnH = 18;
		if(btnY + btnH > (int)top - 12) btnY = (int)top - 12 - btnH;
		int btnW = 70;
		int gap = 6;
		int total = btnW * 3 + gap * 2;
		int bx = (this->width - total) / 2;
		this->loginBtn->posX = bx;
		this->loginBtn->posY = btnY;
		this->loginBtn->width = btnW;
		this->loginBtn->height = btnH;
		this->registerBtn->posX = bx + btnW + gap;
		this->registerBtn->posY = btnY;
		this->registerBtn->width = btnW;
		this->registerBtn->height = btnH;
		this->backBtn->posX = bx + (btnW + gap) * 2;
		this->backBtn->posY = btnY;
		this->backBtn->width = btnW;
		this->backBtn->height = btnH;
	}

	virtual bool_t renderGameBehind() override {
		return 0;
	}

	void fillBox(float x0, float y0, float x1, float y1, uint32_t argb) {
		glDisable(GL_TEXTURE_2D);
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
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

	void drawField(const std::string& label, const std::string& value, float y, bool focused, bool secret) {
		Font* f = this->minecraft->font;
		f->drawShadow(label, fieldX - 6.0f - (float)f->width(label), y + 4.0f, 0xFFE0E0E0);
		fillBox(fieldX - 1, y - 1, fieldX + fieldW + 1, y + fieldH + 1, focused ? 0xFFFFFFFFu : 0xFFA0A0A0u);
		fillBox(fieldX, y, fieldX + fieldW, y + fieldH, 0xFF000000u);
		std::string shown = secret ? std::string(value.size(), '*') : value;
		while(f->width(shown) > (int)fieldW - 10 && !shown.empty()) shown.erase(0, 1);
		if(focused && (tickCount / 6) % 2 == 0) shown += "_";
		f->drawShadow(shown, fieldX + 4.0f, y + 4.0f, 0xFFFFFFFF);
	}

	virtual void render(int32_t mx, int32_t my, float pt) override {
		this->renderBackground(0);
		Font* f = this->minecraft->font;
		std::string title = registerMode ? "OldPE Account - Register New" : "OldPE Account - Login / Register";
		f->drawShadow(title, (float)(this->width - f->width(title)) / 2.0f, 4.0f, registerMode ? 0xFF55FF55u : 0xFFFFFF55u);
		drawField("Username", user, userY, focus == 0, false);
		drawField("Password", pass, passY, focus == 1, true);
		Screen::render(mx, my, pt);

		// Highlight active action button so Login vs Register is unmistakable in VR
		Touch::TButton* hiBtn = registerMode ? this->registerBtn : this->loginBtn;
		if(hiBtn) {
			uint32_t colHi = registerMode ? 0xFF55FF55u : 0xFFFFEE66u;
			float x0 = (float)hiBtn->posX - 1.0f;
			float y0 = (float)hiBtn->posY - 1.0f;
			float x1 = (float)(hiBtn->posX + hiBtn->width) + 1.0f;
			float y1 = (float)(hiBtn->posY + hiBtn->height) + 1.0f;
			fillBox(x0, y0, x1, y0 + 1.2f, colHi);
			fillBox(x0, y1 - 1.2f, x1, y1, colHi);
			fillBox(x0, y0, x0 + 1.2f, y1, colHi);
			fillBox(x1 - 1.2f, y0, x1, y1, colHi);
		}

		float top = (float)this->height * (1.0f - VirtualKeyboard::heightRatio());
		std::string status;
		uint32_t col = 0xFFFF7070;
		OldPEAccount::State st = OldPEAccount::state();
		if(st == OldPEAccount::State::LoggingIn || st == OldPEAccount::State::Checking) {
			status = (registerMode ? "Registering on " : "Connecting to ") + OldPENet::server().host + " ...";
			col = 0xFFCCCCCC;
		} else if(!OldPEAccount::lastError().empty()) {
			status = OldPEAccount::lastError();
		} else if(registerMode) {
			status = "New account: enter Username + Password, tap Register or Done.";
			col = 0xFF88FF88;
		} else {
			status = "Tap [Login] to sign in, or [Register] to create a new account.";
			col = 0xFFC8D8E8;
		}
		f->drawShadow(status, (float)(this->width - f->width(status)) / 2.0f, top - 10.0f, col);
	}

	virtual void tick() override {
		++tickCount;
		if(waiting && OldPEAccount::state() == OldPEAccount::State::LoggedIn) {
			waiting = false;
			onLoggedIn();
		} else if(waiting && OldPEAccount::state() == OldPEAccount::State::LoggedOut) {
			waiting = false;
			if(OldPEAccount::lastError().find("Account not found") != std::string::npos) {
				registerMode = true;
			}
		}
	}

	void onLoggedIn() {
		std::string u = OldPEAccount::username();
		if(!u.empty()) {
			this->minecraft->options.username = u;
			if(this->minecraft->user) this->minecraft->user->username = u;
			this->minecraft->options.save();
		}
		VirtualKeyboard::hide();
		if(this->minecraft->platform()) this->minecraft->platform()->hideKeyboard();
		if(joinAfter) {
			oldpe_join_default_server();
		} else {
			this->minecraft->screenChooser.setScreen(START_MENU_SCREEN);
		}
	}

	bool validUser() const {
		if(user.size() < 3 || user.size() > 16) return false;
		for(char c : user) {
			if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
		}
		return true;
	}

	void submit(bool reg) {
		if(waiting) return;
		if(!validUser()) {
			OldPEAccount::setError("Username: 3-16 letters, digits or _");
			focus = 0;
			return;
		}
		if(pass.size() < 4) {
			OldPEAccount::setError("Password must be 4-64 characters.");
			focus = 1;
			return;
		}
		waiting = true;
		OldPEAccount::login(user, pass, reg);
	}

	virtual void buttonClicked(Button* b) override {
		if(b == this->loginBtn) {
			registerMode = false;
			if(user.empty() && pass.empty()) {
				OldPEAccount::setError("");
				focus = 0;
			} else {
				submit(false);
			}
		} else if(b == this->registerBtn) {
			registerMode = true;
			if(user.empty() && pass.empty()) {
				OldPEAccount::setError("");
				focus = 0;
			} else {
				submit(true);
			}
		} else if(b == this->backBtn) {
			handleBackEvent(0);
		}
	}

	virtual void mouseClicked(int32_t x, int32_t y, int32_t btn) override {
		if((float)x >= fieldX - 60 && (float)x <= fieldX + fieldW) {
			if((float)y >= userY - 2 && (float)y <= userY + fieldH + 2) {
				focus = 0;
				VirtualKeyboard::show(16, false, false);
				return;
			}
			if((float)y >= passY - 2 && (float)y <= passY + fieldH + 2) {
				focus = 1;
				VirtualKeyboard::show(64, false, false);
				return;
			}
		}
		Screen::mouseClicked(x, y, btn);
	}

	virtual void keyPressed(int32_t key) override {
		std::string& s = focus == 0 ? user : pass;
		if(key == 8) {
			if(!s.empty()) s.pop_back();
			return;
		}
		if(key == 13) {
			if(focus == 0) focus = 1;
			else submit(registerMode);
			return;
		}
		Screen::keyPressed(key);
	}

	virtual void keyboardNewChar(const std::string& str, bool_t) override {
		std::string& s = focus == 0 ? user : pass;
		size_t maxLen = focus == 0 ? 16 : 64;
		for(char c : str) {
			if((unsigned char)c < 0x20 || (unsigned char)c > 0x7E) continue;
			if(focus == 0 && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) continue;
			if(s.size() < maxLen) s += c;
		}
	}

	virtual void setTextboxText(const std::string&) override {
	}

	virtual bool_t handleBackEvent(bool_t down) override {
		if(down) return 1;
		VirtualKeyboard::hide();
		if(this->minecraft->platform()) this->minecraft->platform()->hideKeyboard();
		this->minecraft->screenChooser.setScreen(START_MENU_SCREEN);
		return 1;
	}
};

} // namespace

Screen* oldpe_create_login_screen(bool joinAfterLogin) {
	return new OldPELoginScreen(joinAfterLogin);
}
