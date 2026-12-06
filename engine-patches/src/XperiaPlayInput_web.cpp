// Patched XperiaPlayInput for OldPE Web: standard PC creative flight (Space = ascend, Shift = descend)
#include <input/XperiaPlayInput.hpp>
#include <Config.hpp>
#include <Minecraft.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <entity/Player.hpp>
#include <input/Mouse.hpp>
#include <sound/SoundEngine.hpp>
#include <input/Controller.hpp>

static int32_t _col_D6E06628 = 0;
static int32_t _col_D6E0662C = 0;

XperiaPlayInput::XperiaPlayInput(Minecraft* a2, Options* a3)
	: KeyboardInput(a3)
	, field_28(1, 0, 0, 0, 0)
	, field_40(1, 0, 0, 0, 0) {
	this->sneakTouched = 0;
	this->mc = a2;
	this->chatScreenPressed = 0;
	Tesselator::instance.color(0xC0C0C0, 128);
	_col_D6E06628 = Tesselator::instance.getColor();
	Tesselator::instance.color(0xFFFFFF, 128);
	_col_D6E0662C = Tesselator::instance.getColor();
	this->onConfigChanged(createConfig(a2));
}

void XperiaPlayInput::tick(Player* player) {
	KeyboardInput::tick(player);

	bool sneakTouched = Controller::isTouched(1);
	if(sneakTouched) {
		if(!this->sneakTouched) {
			this->sneaking = !this->sneaking;
		}
	}
	this->sneakTouched = sneakTouched;

	if(player && player->abilities.flying) {
		// PC-style creative flight: Space ascends, Shift descends, WASD flies at full speed
		if(this->sneaking) {
			this->strafeInput /= 0.3f;
			this->forwardInput /= 0.3f;
		}
		this->flyUpPressed = this->jumping;
		this->flyDownPressed = this->sneaking;
	} else {
		this->flyUpPressed = 0;
		this->flyDownPressed = 0;
	}

	this->chatScreenPressed = 0;
}

void XperiaPlayInput::render(float) {
	// Desktop uses keyboard T / '/' for chat while pointer-locked; hide legacy Xperia touch chat icon.
}

void XperiaPlayInput::onConfigChanged(const Config& a2) {
	int32_t v2 = a2.width;
	float field_C84 = this->mc->pixelsPerMillimeter;
	float v4 = Gui::GuiScale;
	this->field_28.field_4 = 1;
	this->field_40.field_4 = 1;
	float v5 = field_C84 * 10.0f;
	float v6 = v4 * 18.0f;
	this->field_28.minY = 4.0f;
	if(v6 > v5) {
		v6 = v5;
	}
	float v7 = v6 + 4.0f;
	this->field_28.maxY = v7;
	float v8 = (float)v2 - v7;
	this->field_28.minX = v8;
	float v9 = v8 + v6;
	float v10 = v6 * 0.25f;
	this->field_28.maxX = v9;
	this->field_40.minX = v8 - v10;
	this->field_40.minY = 4.0f - v10;
	this->field_40.maxX = v9 + v10;
	this->field_40.maxY = v7 + v10;
}
