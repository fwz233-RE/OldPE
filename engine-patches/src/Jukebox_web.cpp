// Custom Jukebox Tile (ID 84), 12 Classic Music Discs (IDs 460..471),
// Web Audio 3D distance playback bridge, and 3D pixel music note particles.
#include <tile/Tile.hpp>
#include <tile/material/Material.hpp>
#include <item/TileItem.hpp>
#include <item/Item.hpp>
#include <item/ItemInstance.hpp>
#include <entity/Player.hpp>
#include <entity/LocalPlayer.hpp>
#include <inventory/Inventory.hpp>
#include <level/Level.hpp>
#include <Minecraft.hpp>
#include <NinecraftApp.hpp>
#include <rendering/EntityRenderDispatcher.hpp>
#include <rendering/states/DisableState.hpp>
#include <unigl.hpp>
#include <emscripten.h>

#include "WebOverlayUI.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern bool g_oldpeNetherAtmosphere;

#ifdef OLDPE_ANDROID
extern void oldpe_android_jukebox_play(int32_t x, int32_t y, int32_t z, const char* slug, int32_t offsetSec);
extern void oldpe_android_jukebox_stop(int32_t x, int32_t y, int32_t z);
extern void oldpe_android_jukebox_stop_all();
extern void oldpe_android_jukebox_update_listener(float px, float py, float pz, float yawDeg, float masterVol);
#endif

namespace {

struct DiscMeta {
	int32_t itemId;
	const char* slug;
	const char* iconName;
	const char* itemName;
	const char* nowPlaying;
	double durationSec;
};

static const DiscMeta kDiscs[12] = {
	{460, "13",      "record_13",      "Music Disc - 13",      "C418 - 13",      179.0},
	{461, "cat",     "record_cat",     "Music Disc - cat",     "C418 - cat",     186.0},
	{462, "blocks",  "record_blocks",  "Music Disc - blocks",  "C418 - blocks",  346.0},
	{463, "chirp",   "record_chirp",   "Music Disc - chirp",   "C418 - chirp",   186.0},
	{464, "far",     "record_far",     "Music Disc - far",     "C418 - far",     175.0},
	{465, "mall",    "record_mall",    "Music Disc - mall",    "C418 - mall",    198.0},
	{466, "mellohi", "record_mellohi", "Music Disc - mellohi", "C418 - mellohi",  97.0},
	{467, "stal",    "record_stal",    "Music Disc - stal",    "C418 - stal",    151.0},
	{468, "strad",   "record_strad",   "Music Disc - strad",   "C418 - strad",   189.0},
	{469, "ward",    "record_ward",    "Music Disc - ward",    "C418 - ward",    252.0},
	{470, "11",      "record_11",      "Music Disc - 11",      "C418 - 11",       72.0},
	{471, "wait",    "record_wait",    "Music Disc - wait",    "C418 - wait",    238.0},
};

static bool isMusicDiscId(int32_t id) {
	return id >= 460 && id <= 471;
}

class JukeboxTile : public Tile {
public:
	TextureUVCoordinateSet topUV;
	TextureUVCoordinateSet sideUV;

	explicit JukeboxTile(int32_t id)
		: Tile(id, "jukebox_side", Material::wood) {
		this->sideUV = this->getTextureUVCoordinateSet("jukebox_side", 0);
		this->topUV = this->getTextureUVCoordinateSet("jukebox_top", 0);
		this->textureUV = this->sideUV;
	}

	virtual const TextureUVCoordinateSet* getTexture(int32_t face) override {
		return (face == 1) ? &this->topUV : &this->sideUV;
	}

	virtual const TextureUVCoordinateSet* getTexture(int32_t face, int32_t /*meta*/) override {
		return (face == 1) ? &this->topUV : &this->sideUV;
	}

	virtual const TextureUVCoordinateSet* getCarriedTexture(int32_t face, int32_t /*meta*/) override {
		return (face == 1) ? &this->topUV : &this->sideUV;
	}

	virtual bool_t use(Level* level, int32_t x, int32_t y, int32_t z, Player* player) override {
		if(!level || !player) return 0;
		// If jukebox already has a disc (meta 1..12), consume tap so server ejects it cleanly
		int32_t meta = level->getData(x, y, z) & 0x0F;
		if(meta >= 1 && meta <= 12) {
			return 1;
		}
		// If player is holding a music disc, consume tap so server inserts & plays it cleanly
		if(player->inventory) {
			ItemInstance* held = player->inventory->getSelected();
			if(held && held->count > 0 && isMusicDiscId(held->getId())) {
				return 1;
			}
		}
		return 0;
	}

	virtual int32_t getSpawnResourcesAuxValue(int32_t /*meta*/) override {
		return 0;
	}

	virtual std::string getName() const override {
		return "Jukebox";
	}
};

class MusicDiscItem : public Item {
public:
	std::string displayName;

	MusicDiscItem(int32_t itemIdOffset, const char* name)
		: Item(itemIdOffset), displayName(name ? name : "Music Disc") {
		this->setMaxStackSize(1);
	}

	virtual std::string getName(const ItemInstance*) const override {
		return this->displayName;
	}

	virtual std::string getDescription(void) const override {
		return this->displayName;
	}

	virtual std::string getDescription(const ItemInstance*) const override {
		return this->displayName;
	}
};

struct ActiveJukebox {
	int32_t x = 0;
	int32_t y = 0;
	int32_t z = 0;
	int32_t discIdx = 0; // 1..12
	bool isNether = false;
	double endMs = 0.0;
	int32_t noteCooldown = 0;
	int32_t ageTicks = 0;
	bool seenBlock84 = false;
	bool shownBanner = false;
};

struct JukeboxSeqRecord {
	bool isNether = false;
	int32_t x = 0;
	int32_t y = 0;
	int32_t z = 0;
	int32_t lastSeq = 0;
	double updatedMs = 0.0;
};

struct NoteParticle {
	bool active = false;
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float prevX = 0.0f;
	float prevY = 0.0f;
	float prevZ = 0.0f;
	float vy = 0.045f;
	float vx = 0.0f;
	float vz = 0.0f;
	float r = 1.0f;
	float g = 1.0f;
	float b = 1.0f;
	int32_t age = 0;
	int32_t maxAge = 24;
	bool doubleNote = false;
};

static std::vector<ActiveJukebox> s_activeJukeboxes;
static std::vector<JukeboxSeqRecord> s_seqRecords;
static constexpr int MAX_NOTES = 48;
static NoteParticle s_notes[MAX_NOTES];
static uint32_t s_rngState = 0x517CC1B7u;
static bool s_prevNether = false;
static int32_t s_listenerTickDiv = 0;

static bool acceptJukeboxSeq(bool isNether, int32_t x, int32_t y, int32_t z, int32_t seq) {
	if(seq <= 0) return true; // Sync / unsequenced packet
	double nowMs = emscripten_get_now();
	for(auto& rec : s_seqRecords) {
		if(rec.isNether == isNether && rec.x == x && rec.y == y && rec.z == z) {
			if(nowMs - rec.updatedMs > 15000.0) {
				rec.lastSeq = seq;
				rec.updatedMs = nowMs;
				return true;
			}
			int32_t diff = (seq - rec.lastSeq) & 0x7F;
			if(diff == 0 || diff >= 64) {
				// Duplicate or stale out-of-order retransmission from dataPacketAlwaysRecover
				return false;
			}
			rec.lastSeq = seq;
			rec.updatedMs = nowMs;
			return true;
		}
	}
	if(s_seqRecords.size() > 64) {
		s_seqRecords.erase(s_seqRecords.begin());
	}
	JukeboxSeqRecord rec;
	rec.isNether = isNether;
	rec.x = x;
	rec.y = y;
	rec.z = z;
	rec.lastSeq = seq;
	rec.updatedMs = nowMs;
	s_seqRecords.push_back(rec);
	return true;
}

static uint32_t nextNoteRand() {
	s_rngState ^= s_rngState << 13;
	s_rngState ^= s_rngState >> 17;
	s_rngState ^= s_rngState << 5;
	return s_rngState;
}

static void hueToRgb(float h, float& r, float& g, float& b) {
	h = h - std::floor(h);
	float s = h * 6.0f;
	int i = (int)std::floor(s);
	float f = s - (float)i;
	float q = 1.0f - f;
	switch(i % 6) {
		case 0: r = 1.0f; g = f;    b = 0.15f; break;
		case 1: r = q;    g = 1.0f; b = 0.15f; break;
		case 2: r = 0.15f; g = 1.0f; b = f;    break;
		case 3: r = 0.15f; g = q;    b = 1.0f; break;
		case 4: r = f;    g = 0.15f; b = 1.0f; break;
		default: r = 1.0f; g = 0.15f; b = q;   break;
	}
}

static void spawnNoteParticle(int32_t bx, int32_t by, int32_t bz) {
	int slot = -1;
	for(int i = 0; i < MAX_NOTES; ++i) {
		if(!s_notes[i].active) {
			slot = i;
			break;
		}
	}
	if(slot < 0) slot = (int)(nextNoteRand() % (uint32_t)MAX_NOTES);

	NoteParticle& n = s_notes[slot];
	float ox = ((float)(nextNoteRand() % 100u) / 100.0f - 0.5f) * 0.55f;
	float oz = ((float)(nextNoteRand() % 100u) / 100.0f - 0.5f) * 0.55f;
	n.active = true;
	n.x = n.prevX = (float)bx + 0.5f + ox;
	n.y = n.prevY = (float)by + 1.12f;
	n.z = n.prevZ = (float)bz + 0.5f + oz;
	n.vx = (((float)(nextNoteRand() % 100u) / 100.0f) - 0.5f) * 0.012f;
	n.vy = 0.042f + ((float)(nextNoteRand() % 50u) / 100.0f) * 0.02f;
	n.vz = (((float)(nextNoteRand() % 100u) / 100.0f) - 0.5f) * 0.012f;
	float hue = (float)(nextNoteRand() % 360u) / 360.0f;
	hueToRgb(hue, n.r, n.g, n.b);
	n.age = 0;
	n.maxAge = 22 + (int32_t)(nextNoteRand() % 10u);
	n.doubleNote = ((nextNoteRand() & 1u) != 0u);
}

static void jsPlayJukebox(int32_t x, int32_t y, int32_t z, const char* slug, int32_t offsetSec) {
#ifdef OLDPE_ANDROID
	oldpe_android_jukebox_play(x, y, z, slug, offsetSec);
#else
	EM_ASM({
		if (window.OldPEJukebox && window.OldPEJukebox.play) {
			window.OldPEJukebox.play($0, $1, $2, UTF8ToString($3), $4);
		}
	}, x, y, z, slug, offsetSec);
#endif
}

static void jsStopJukebox(int32_t x, int32_t y, int32_t z) {
#ifdef OLDPE_ANDROID
	oldpe_android_jukebox_stop(x, y, z);
#else
	EM_ASM({
		if (window.OldPEJukebox && window.OldPEJukebox.stop) {
			window.OldPEJukebox.stop($0, $1, $2);
		}
	}, x, y, z);
#endif
}

static void jsStopAllJukeboxes() {
#ifdef OLDPE_ANDROID
	oldpe_android_jukebox_stop_all();
#else
	EM_ASM({
		if (window.OldPEJukebox && window.OldPEJukebox.stopAll) {
			window.OldPEJukebox.stopAll();
		}
	});
#endif
}

static void jsUpdateListener(float px, float py, float pz, float yawDeg, float masterVol) {
#ifdef OLDPE_ANDROID
	oldpe_android_jukebox_update_listener(px, py, pz, yawDeg, masterVol);
#else
	EM_ASM({
		if (window.OldPEJukebox && window.OldPEJukebox.updateListener) {
			window.OldPEJukebox.updateListener($0, $1, $2, $3, $4);
		}
	}, px, py, pz, yawDeg, masterVol);
#endif
}

} // namespace

void oldpe_init_jukebox_support(NinecraftApp* mc) {
	(void)mc;
	if(!Tile::tiles[84]) {
		Tile* jb = (new JukeboxTile(84))
			->init()
			->setCategory(2, 1)
			->setDestroyTime(2.0f)
			->setExplodeable(10.0f)
			->setSoundType(Tile::SOUND_WOOD)
			->setDescriptionId("jukebox");
		Tile::solid[84] = true;
		Tile::translucent[84] = false;
		Tile::lightBlock[84] = 255;
		if(!Item::items[84]) {
			Item::items[84] = (new TileItem(84 - 256))->setCategory(2, 1)->setDescriptionId("jukebox");
		}
		(void)jb;
		printf("[OldPE] Registered Jukebox tile (ID 84)\n");
	}
	for(int i = 0; i < 12; ++i) {
		const DiscMeta& d = kDiscs[i];
		if(!Item::items[d.itemId]) {
			Item* it = (new MusicDiscItem(d.itemId - 256, d.itemName))
				->setIcon(d.iconName, 0)
				->setMaxStackSize(1)
				->setCategory(4, 1)
				->setDescriptionId(d.iconName);
			(void)it;
		}
	}
	printf("[OldPE] Registered 12 classic Music Discs (IDs 460..471)\n");
}

void oldpe_jukebox_stop_all() {
	if(!s_activeJukeboxes.empty()) {
		s_activeJukeboxes.clear();
		jsStopAllJukeboxes();
	}
	s_seqRecords.clear();
	for(int i = 0; i < MAX_NOTES; ++i) {
		s_notes[i].active = false;
	}
}

static void purgeOtherDimensionJukeboxes(bool keepNether) {
	for(auto it = s_activeJukeboxes.begin(); it != s_activeJukeboxes.end(); ) {
		if(it->isNether != keepNether) {
			jsStopJukebox(it->x, it->y, it->z);
			it = s_activeJukeboxes.erase(it);
		} else {
			++it;
		}
	}
}

void oldpe_jukebox_handle_event(int32_t x, int32_t y, int32_t z, int32_t data, Minecraft* mc) {
	int32_t discIdx = data & 0xFF;
	int32_t offsetSec = (data >> 8) & 0x7FFF;
	bool pktIsNether = ((data >> 23) & 0x01) != 0;
	int32_t seq = (data >> 24) & 0x7F;

	// Special sentinel 254: server dimension sync — stop any jukeboxes not belonging to pktIsNether
	if(discIdx == 254) {
		purgeOtherDimensionJukeboxes(pktIsNether);
		return;
	}

	if(!acceptJukeboxSeq(pktIsNether, x, y, z, seq)) {
		return;
	}

	if(discIdx < 1 || discIdx > 12) {
		for(auto it = s_activeJukeboxes.begin(); it != s_activeJukeboxes.end(); ) {
			if(it->x == x && it->y == y && it->z == z) {
				it = s_activeJukeboxes.erase(it);
			} else {
				++it;
			}
		}
		jsStopJukebox(x, y, z);
		return;
	}

	const DiscMeta& d = kDiscs[discIdx - 1];
	double nowMs = emscripten_get_now();
	double remainingSec = d.durationSec - (double)offsetSec;
	if(remainingSec <= 0.5) {
		for(auto it = s_activeJukeboxes.begin(); it != s_activeJukeboxes.end(); ) {
			if(it->x == x && it->y == y && it->z == z) {
				it = s_activeJukeboxes.erase(it);
			} else {
				++it;
			}
		}
		jsStopJukebox(x, y, z);
		return;
	}

	// If an unsequenced sync packet arrives for a jukebox we are already playing at roughly the same offset,
	// keep the current stream seamless instead of stopping and restarting it.
	if(seq == 0 && offsetSec > 0) {
		for(auto& existing : s_activeJukeboxes) {
			if(existing.x == x && existing.y == y && existing.z == z &&
			   existing.discIdx == discIdx && existing.isNether == pktIsNether) {
				double curRemSec = (existing.endMs - nowMs) * 0.001;
				if(std::fabs(curRemSec - remainingSec) < 3.0) {
					existing.endMs = nowMs + remainingSec * 1000.0;
					return;
				}
				break;
			}
		}
	}

	// Remove any existing entry for this position
	for(auto it = s_activeJukeboxes.begin(); it != s_activeJukeboxes.end(); ) {
		if(it->x == x && it->y == y && it->z == z) {
			it = s_activeJukeboxes.erase(it);
		} else {
			++it;
		}
	}

	ActiveJukebox aj;
	aj.x = x;
	aj.y = y;
	aj.z = z;
	aj.discIdx = discIdx;
	aj.isNether = pktIsNether;
	aj.endMs = nowMs + remainingSec * 1000.0;
	aj.noteCooldown = 2;
	aj.ageTicks = 0;
	aj.shownBanner = false;

	// Update listener pose BEFORE starting playback so initial distance attenuation is immediately accurate
	if(mc && mc->player) {
		jsUpdateListener(mc->player->posX, mc->player->posY, mc->player->posZ, mc->player->yaw, mc->options.soundVolume);
		float dx = mc->player->posX - ((float)x + 0.5f);
		float dy = mc->player->posY - ((float)y + 0.5f);
		float dz = mc->player->posZ - ((float)z + 0.5f);
		if(dx * dx + dy * dy + dz * dz <= 64.0f * 64.0f) {
			WebOverlayUI::setNowPlaying(d.nowPlaying);
			aj.shownBanner = true;
		}
	}

	s_activeJukeboxes.push_back(aj);
	jsPlayJukebox(x, y, z, d.slug, offsetSec);
}

void oldpe_jukebox_tick(Minecraft* mc) {
	if(!mc || !mc->level) {
		oldpe_jukebox_stop_all();
		return;
	}
	if(!mc->player) {
		return;
	}

	bool isNether = g_oldpeNetherAtmosphere;
	if(isNether != s_prevNether) {
		s_prevNether = isNether;
		purgeOtherDimensionJukeboxes(isNether);
	}

	double nowMs = emscripten_get_now();
	for(auto it = s_activeJukeboxes.begin(); it != s_activeJukeboxes.end(); ) {
		it->ageTicks++;
		bool expired = (nowMs >= it->endMs);
		bool wrongDim = (it->ageTicks >= 40 && it->isNether != isNether);
		bool missingBlock = false;
		if(!expired && !wrongDim && mc->level->hasChunkAt(it->x, it->y, it->z)) {
			float dx = mc->player->posX - (float)it->x;
			float dz = mc->player->posZ - (float)it->z;
			if(dx * dx + dz * dz < 64.0f * 64.0f) {
				int32_t tid = mc->level->getTile(it->x, it->y, it->z);
				if(tid == 84) {
					it->seenBlock84 = true;
				} else if(it->seenBlock84 && it->ageTicks >= 20) {
					missingBlock = true;
				}
			}
		}
		if(expired || wrongDim || missingBlock) {
			jsStopJukebox(it->x, it->y, it->z);
			it = s_activeJukeboxes.erase(it);
		} else {
			float dx = mc->player->posX - ((float)it->x + 0.5f);
			float dy = mc->player->posY - ((float)it->y + 0.5f);
			float dz = mc->player->posZ - ((float)it->z + 0.5f);
			float distSq = dx * dx + dy * dy + dz * dz;
			if(!it->shownBanner && distSq <= 64.0f * 64.0f && it->discIdx >= 1 && it->discIdx <= 12) {
				WebOverlayUI::setNowPlaying(kDiscs[it->discIdx - 1].nowPlaying);
				it->shownBanner = true;
			}
			if(--it->noteCooldown <= 0) {
				it->noteCooldown = 11 + (int32_t)(nextNoteRand() % 8u);
				if(distSq <= 48.0f * 48.0f) {
					spawnNoteParticle(it->x, it->y, it->z);
				}
			}
			++it;
		}
	}

	// Update 3D music note particles
	for(int i = 0; i < MAX_NOTES; ++i) {
		NoteParticle& n = s_notes[i];
		if(!n.active) continue;
		n.prevX = n.x;
		n.prevY = n.y;
		n.prevZ = n.z;
		n.x += n.vx;
		n.y += n.vy;
		n.z += n.vz;
		n.vy *= 0.965f;
		if(++n.age >= n.maxAge) {
			n.active = false;
		}
	}

	// Sync listener pose to Web Audio player at ~10Hz while any jukebox is playing
	if(!s_activeJukeboxes.empty()) {
		if(++s_listenerTickDiv >= 2) {
			s_listenerTickDiv = 0;
			jsUpdateListener(mc->player->posX, mc->player->posY, mc->player->posZ, mc->player->yaw, mc->options.soundVolume);
		}
	}
}

void oldpe_jukebox_render_notes(Minecraft* mc, float pt) {
	if(!mc || !mc->level || !mc->player) return;
	bool any = false;
	for(int i = 0; i < MAX_NOTES; ++i) {
		if(s_notes[i].active) { any = true; break; }
	}
	if(!any) return;

	static const char* const kSingleNote[7] = {
		"  ###",
		"  # #",
		"  #  ",
		"  #  ",
		"###  ",
		"###  ",
		" #   "
	};
	static const char* const kDoubleNote[7] = {
		"  #####",
		"  #   #",
		"  #   #",
		"  #   #",
		"### ###",
		"### ###",
		" #   # "
	};

	float yawRad = mc->player->yaw * 0.0174532925f;
	float rx = std::cos(yawRad);
	float rz = std::sin(yawRad);

	glPushMatrix();
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_CULL_FACE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);

	glBegin(GL_QUADS);
	for(int i = 0; i < MAX_NOTES; ++i) {
		const NoteParticle& n = s_notes[i];
		if(!n.active) continue;

		float life = ((float)n.age + pt) / (float)n.maxAge;
		if(life > 1.0f) continue;
		float alpha = (life < 0.7f) ? 0.95f : (1.0f - (life - 0.7f) / 0.3f) * 0.95f;
		float px = n.prevX + (n.x - n.prevX) * pt - EntityRenderDispatcher::xOff;
		float py = n.prevY + (n.y - n.prevY) * pt - EntityRenderDispatcher::yOff;
		float pz = n.prevZ + (n.z - n.prevZ) * pt - EntityRenderDispatcher::zOff;

		const char* const* glyph = n.doubleNote ? kDoubleNote : kSingleNote;
		const int cols = n.doubleNote ? 7 : 5;
		const float cell = 0.042f;
		const float halfW = (float)cols * 0.5f * cell;
		const float halfH = 3.5f * cell;

		glColor4f(n.r, n.g, n.b, alpha);
		for(int row = 0; row < 7; ++row) {
			const char* line = glyph[row];
			for(int col = 0; col < cols; ++col) {
				if(line[col] != '#') continue;
				float u0 = (float)col * cell - halfW;
				float u1 = u0 + cell;
				float v1 = halfH - (float)row * cell;
				float v0 = v1 - cell;
				glVertex3f(px + rx * u0, py + v0, pz + rz * u0);
				glVertex3f(px + rx * u1, py + v0, pz + rz * u1);
				glVertex3f(px + rx * u1, py + v1, pz + rz * u1);
				glVertex3f(px + rx * u0, py + v1, pz + rz * u0);
			}
		}
	}
	glEnd();

	glDepthMask(GL_TRUE);
	glEnable(GL_CULL_FACE);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glPopMatrix();
}
