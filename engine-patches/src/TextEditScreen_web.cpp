// Patched TextEditScreen (Sign editor) for OldPE Web:
// Supports PC Up/Down arrow keys to switch lines, and Enter on line 4 saves & closes cleanly.
#include <gui/screens/TextEditScreen.hpp>
#include <Minecraft.hpp>
#include <level/Level.hpp>
#include <network/RakNetInstance.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <tile/entity/SignTileEntity.hpp>
#include <util/Util.hpp>

TextEditScreen::TextEditScreen(SignTileEntity* a2)
	: Screen()
	, doneButton(1, "") {
	this->field_54 = 0;
	this->signX = a2->posX;
	this->signY = a2->posY;
	this->signZ = a2->posZ;
	this->tickCounter = 0;
	this->currentLine = 0;
}
void TextEditScreen::failedToFindSignEntity() {
	this->minecraft->platform()->hideKeyboard();
	this->minecraft->setScreen(0);
}

TextEditScreen::~TextEditScreen() {
}
void TextEditScreen::render(int32_t a2, int32_t a3, float a4) {
	TileEntity* te = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	SignTileEntity* v9 = (SignTileEntity*)te;
	if(te && te->type == 4) {
		glDepthMask(0);
		this->renderBackground(0);
		glDepthMask(1u);
		glPushMatrix();
		glDisable(0xB44u);
		glLoadIdentity();
		glMatrixMode(0x1701u);
		glPushMatrix();
		glLoadIdentity();
#ifdef USEGLES
		glOrthof
#else
		glOrtho
#endif
			(0.0, (float)this->minecraft->width, (float)this->minecraft->height, 0.0, -1.0, 1.0);
		glMatrixMode(0x1700u);
		this->minecraft->texturesPtr->loadAndBindTexture("item/sign.png");
		glColor4f(1.0, 1.0, 1.0, 1.0);
		Minecraft* minecraft = this->minecraft;
		float v12 = (float)(minecraft->height / 64) * 0.9f;
		glTranslatef((float)minecraft->width * 0.5f, 5.0f, 0.0f);
		glScalef(v12, v12, 1.0f);
		Tesselator::instance.begin(4);
		Tesselator::instance.vertexUV(-32.0, 0.0, 0.0, 0.03126, 0.06249);
		Tesselator::instance.vertexUV(32.0, 0.0, 0.0, 0.39063, 0.06249);
		Tesselator::instance.vertexUV(32.0, 32.0, 0.0, 0.39063, 0.4374);
		Tesselator::instance.vertexUV(-32.0, 32.0, 0.0, 0.03126, 0.4374);
		Tesselator::instance.draw(1);
		v9->field_6C = this->currentLine;
		int32_t v13 = 0;
		glTranslatef(0.0f, 2.0f, 0.0f);
		glScalef(0.72727f, 0.72727f, 1.0f);
		do {
			std::string ss = v9->textLines[v13];
			if(v13 == v9->field_6C && Util::utf8len(ss) <= 13) {
				std::string v20 = "";
				v20 += "> ";
				v20 += ss;
				v20 += " <";
				int32_t v15 = this->font->width(v20);
				this->font->draw(v20, -(float)((float)v15 * 0.5f), (float)v13 * 10.0f, -16777216, 0);
			} else {
				int32_t v16 = this->font->width(ss);
				this->font->draw(ss, -(float)((float)v16 * 0.5f), (float)v13 * 10.0f, -16777216, 0);
			}
			++v13;
		} while(v13 != 4);
		v9->field_6C = -1;
		glPopMatrix();
		glMatrixMode(0x1701u);
		glPopMatrix();
		glMatrixMode(0x1700u);
		Screen::render(a2, a3, a4);
		glEnable(0xB44u);
	} else {
		this->failedToFindSignEntity();
	}
}
void TextEditScreen::init() {
	Screen::init();
	TileEntity* te = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	if(te && te->type == 4) {
		this->minecraft->platform()->showKeyboard(((SignTileEntity*)te)->textLines[this->currentLine], 15, 0);
	}
	this->field_54 = 1;
	ImageDef a2;
	a2.texture = "gui/spritesheet.png";
	a2.xOff = 0;
	a2.height = 18.0;
	a2.width = 18.0;
	a2.yOff = 1;
	a2.texXStart = 60;
	a2.initialized = 1;
	a2.texWidth = 18;
	a2.texHeight = 18;
	a2.texYStart = 0;

	this->doneButton.setImageDef(a2, 1);
	this->doneButton.field_64 = 0;
	this->buttons.push_back(&this->doneButton);
}
void TextEditScreen::setupPositions() {
	this->doneButton.height = 19;
	this->doneButton.width = 19;
	this->doneButton.posX = this->width - 19;
	this->doneButton.posY = 0;
}
bool_t TextEditScreen::handleBackEvent(bool_t a2) {
	TileEntity* tile = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	if(tile && tile->type == 4) {
		tile->setChanged();
		this->minecraft->rakNetInstance->send(tile->getUpdatePacket());
		this->minecraft->platform()->hideKeyboard();
		this->minecraft->setScreen(0);
	} else {
		this->failedToFindSignEntity();
	}
	return 1;
}
void TextEditScreen::tick() {
	++this->tickCounter;
}
void TextEditScreen::lostFocus() {
}
void TextEditScreen::setTextboxText(const std::string& a2) {
	TileEntity* te = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	if(te && te->type == 4) {
		((SignTileEntity*)te)->textLines[this->currentLine] = a2;
	}
}
void TextEditScreen::buttonClicked(Button* a2) {
	if(a2 == &this->doneButton) {
		this->handleBackEvent(1);
	}
}
void TextEditScreen::keyPressed(int32_t a2) {
	TileEntity* te = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	if(!te || te->type != 4) {
		this->failedToFindSignEntity();
		return;
	}

	SignTileEntity* v5 = (SignTileEntity*)te;
	if(a2 == 8) {
		int currentLine = this->currentLine;
		if(v5->textLines[currentLine].size() != 0) {
			int v8 = Util::utf8len(v5->textLines[currentLine]);
			v5->textLines[currentLine] = Util::utf8substring(v5->textLines[currentLine], 0, v8 - 1);
			return;
		}
		this->currentLine = (currentLine + 3) % 4;
		this->minecraft->platform()->updateTextBoxText(v5->textLines[this->currentLine]);
		return;
	}
	if(a2 == 38) { // ArrowUp
		this->currentLine = (this->currentLine + 3) % 4;
		this->minecraft->platform()->updateTextBoxText(v5->textLines[this->currentLine]);
		return;
	}
	if(a2 == 40) { // ArrowDown
		this->currentLine = (this->currentLine + 1) % 4;
		this->minecraft->platform()->updateTextBoxText(v5->textLines[this->currentLine]);
		return;
	}
	if(a2 == 13) { // Enter: advance lines 1->2->3->4, save & close on line 4
		if(this->currentLine >= 3) {
			this->handleBackEvent(1);
			return;
		}
		this->currentLine = this->currentLine + 1;
		this->minecraft->platform()->updateTextBoxText(v5->textLines[this->currentLine]);
		return;
	}
	Screen::keyPressed(a2);
}
void TextEditScreen::keyboardNewChar(const std::string& a2, bool_t a3) {
	TileEntity* te = this->minecraft->level->getTileEntity(this->signX, this->signY, this->signZ);
	if(te && te->type == 4) {
		SignTileEntity* ste = (SignTileEntity*)te;
		std::string src = ste->textLines[this->currentLine];
		src += a2;
		if(Util::utf8len(src) <= 15) {
			ste->textLines[this->currentLine] = src;
		}
	} else {
		this->failedToFindSignEntity();
	}
}
