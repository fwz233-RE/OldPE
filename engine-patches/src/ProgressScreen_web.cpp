// Patched ProgressScreen for OldPE Web:
// Holds the native MCPE dirt loading screen until NostalgiaCore finishes streaming the real
// spawn-area chunks (~37 chunks in circular radius 3), preventing the brief flash of locally
// pre-generated mismatched seed terrain (e.g., snow turning into grass/trees).
// Also removes sleepMs(50) so Emscripten processes incoming ChunkDataPackets at full 60 FPS.
#include <gui/screens/ProgressScreen.hpp>
#include <Minecraft.hpp>
#include <entity/LocalPlayer.hpp>
#include <gui/buttons/Touch_TButton.hpp>
#include <gui/screens/DisconnectionScreen.hpp>
#include <gui/screens/Touch_StartMenuScreen.hpp>
#include <math/Mth.hpp>
#include <network/ClientSideNetworkHandler.hpp>
#include <rendering/Font.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <cpputils.hpp>
#include <cstdio>

static double s_chunkWaitStartS = 0.0;
static int s_readyMeshFrames = 0;

ProgressScreen::ProgressScreen() {
	this->tickCounter = 0;
	this->cancelButton = 0;
	s_chunkWaitStartS = 0.0;
	s_readyMeshFrames = 0;
}

void ProgressScreen::exitScreen() {
	this->minecraft->setScreen(new Touch::StartMenuScreen());
}

ProgressScreen::~ProgressScreen() {
	if(this->cancelButton) {
		delete this->cancelButton;
		this->cancelButton = 0;
	}
}

static void countNearbyServerChunks(Minecraft* mc, int& outLoaded, int& outTotal) {
	outLoaded = 0;
	outTotal = 0;
	if(!mc || !mc->isOnlineClient() || !mc->serverSideNetworkHandler) {
		return;
	}
	ClientSideNetworkHandler* net = (ClientSideNetworkHandler*)mc->serverSideNetworkHandler;
	int pcx = 8;
	int pcz = 8;
	if(mc->player) {
		pcx = Mth::floor(mc->player->posX * 0.0625f);
		pcz = Mth::floor(mc->player->posZ * 0.0625f);
		if(pcx < 0) pcx = 0;
		if(pcx > 15) pcx = 15;
		if(pcz < 0) pcz = 0;
		if(pcz > 15) pcz = 15;
	}
	// Circular radius ~2.24 chunks around spawn (~21 chunks, 36+ blocks every direction)
	// Matches NostalgiaCore's Euclidean orderChunks so spawn view loads to 100% in ~1s without stalling.
	for(int dx = -2; dx <= 2; ++dx) {
		for(int dz = -2; dz <= 2; ++dz) {
			if(dx * dx + dz * dz > 5) continue;
			int cx = pcx + dx;
			int cz = pcz + dz;
			if(cx < 0 || cx > 15 || cz < 0 || cz > 15) continue;
			++outTotal;
			if(net->chunksLoaded[16 * cx + cz]) {
				++outLoaded;
			}
		}
	}
}

void ProgressScreen::render(int32_t a2, int32_t a3, float a4) {
	this->cancelButton->visible = this->minecraft->getProgressStageStatus() == 4;

	bool waitingServerChunks = false;
	int chunkProgressPct = -1;

	if(this->minecraft->isLevelGenerated()) {
		if(this->minecraft->isOnlineClient() && this->minecraft->serverSideNetworkHandler) {
			if(s_chunkWaitStartS <= 0.0) {
				s_chunkWaitStartS = getTimeS();
				s_readyMeshFrames = 0;
			}
			int loadedNear = 0;
			int totalNear = 0;
			countNearbyServerChunks(this->minecraft, loadedNear, totalNear);
			double elapsed = getTimeS() - s_chunkWaitStartS;

			// Wait until spawn-area server chunks arrive (or 4.5s safety timeout) + 2 frames for chunk mesh rebuild
			if(totalNear > 0 && loadedNear < totalNear && elapsed < 4.5) {
				waitingServerChunks = true;
				chunkProgressPct = (loadedNear * 100) / totalNear;
				s_readyMeshFrames = 0;
			} else if(s_readyMeshFrames < 2 && elapsed < 5.0) {
				waitingServerChunks = true;
				chunkProgressPct = 100;
				++s_readyMeshFrames;
			} else {
				this->minecraft->setScreen(0);
				return;
			}
		} else {
			this->minecraft->setScreen(0);
			return;
		}
	}

	this->renderBackground(0);

	this->minecraft->texturesPtr->loadAndBindTexture("gui/background.png");
	Tesselator::instance.begin(4);
	Tesselator::instance.color(0x404040);
	Tesselator::instance.vertexUV(0.0, (float)this->height, 0.0, 0.0, (float)this->height * 0.03125);
	Tesselator::instance.vertexUV((float)this->width, (float)this->height, 0.0, (float)this->width * 0.03125, (float)this->height * 0.03125);
	Tesselator::instance.vertexUV((float)this->width, 0.0, 0.0, (float)this->width * 0.03125, 0.0);
	Tesselator::instance.vertexUV(0.0, 0.0, 0.0, 0.0, 0.0);
	Tesselator::instance.draw(1);

	int barPct = waitingServerChunks ? chunkProgressPct : this->minecraft->field_CBC;
	if(barPct >= 0) {
		if(barPct > 100) barPct = 100;
		int32_t cx = this->width / 2;
		int32_t cy = this->height / 2;
		glDisable(GL_TEXTURE_2D);
		Tesselator::instance.begin(8);
		Tesselator::instance.color(0x808080);
		int32_t y0 = cy + 16;
		int32_t y1 = cy + 18;
		Tesselator::instance.vertex((float)(cx - 50), (float)y0, 0.0);
		Tesselator::instance.vertex((float)(cx - 50), (float)y1, 0.0);
		Tesselator::instance.vertex((float)(cx + 50), (float)y1, 0.0);
		Tesselator::instance.vertex((float)(cx + 50), (float)y0, 0.0);
		Tesselator::instance.color(0x80FF80);
		Tesselator::instance.vertex((float)(cx - 50), (float)y0, 0.0);
		Tesselator::instance.vertex((float)(cx - 50), (float)y1, 0.0);
		int32_t xFill = barPct + cx - 50;
		Tesselator::instance.vertex((float)xFill, (float)y1, 0.0);
		Tesselator::instance.vertex((float)xFill, (float)y0, 0.0);
		Tesselator::instance.draw(1);
		glEnable(GL_TEXTURE_2D);
	}

	Font* font = this->minecraft->font;
	const char* title = waitingServerChunks ? "Loading server world" : "Generating world";
	int32_t titleW = font->width(title);
	font->drawShadow(title, (float)((this->width - titleW) / 2), (float)(this->height / 2 - 20), 0xFFFFFF);

	char subBuf[64];
	const char_t* subMsg = this->minecraft->getProgressMessage();
	if(waitingServerChunks) {
		snprintf(subBuf, sizeof(subBuf), "Downloading terrain... %d%%", chunkProgressPct < 0 ? 0 : chunkProgressPct);
		subMsg = subBuf;
	}
	int32_t subW = font->width(subMsg);
	int32_t subY = this->height / 2 + 4;
	int32_t subX = (this->width - subW) / 2;
	font->drawShadow(subMsg, (float)subX, (float)subY, 0xFFFFFF);

	if(!waitingServerChunks && (!this->minecraft->getProgressStatusId() || this->minecraft->getProgressStatusId() == 4)) {
		this->drawCenteredString(font, std::string(1, "-\\|/"[(int32_t)(getTimeS() * 5.5) % 4]), subX + subW + 6, subY, -1);
	}
	Screen::render(a2, a3, a4);
}

void ProgressScreen::init() {
	this->cancelButton = new Touch::TButton(0, "Cancel", 0);
	this->cancelButton->init(this->minecraft);
	this->buttons.push_back(this->cancelButton);
}

void ProgressScreen::setupPositions() {
	this->cancelButton->posX = this->width / 2 - this->cancelButton->width / 2;
	this->cancelButton->posY = this->height / 2 + 42;
}

bool_t ProgressScreen::handleBackEvent(bool_t a2) {
	if(!a2 && this->minecraft->getProgressStageStatus() == 4) {
		this->exitScreen();
	}
	return 1;
}

void ProgressScreen::tick() {
	int32_t v2 = this->tickCounter + 1;
	this->tickCounter = v2;
	if(v2 == 200 && !this->minecraft->getProgressStatusId()) {
		this->minecraft->setScreen(new DisconnectionScreen("Could not connect to server. Try again."));
	}
}

bool_t ProgressScreen::isInGameScreen() {
	return 0;
}

void ProgressScreen::feedMCOEvent(MCOEvent) {
}

void ProgressScreen::buttonClicked(Button* a2) {
	if(this->cancelButton == a2 && this->minecraft->getProgressStageStatus() == 4) {
		this->exitScreen();
	}
}
