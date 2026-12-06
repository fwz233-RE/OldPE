// Custom Nether Portal Tile (ID 90) + 32-frame animated PortalTexture from MCPE 0.16.2
#include <tile/Tile.hpp>
#include <tile/material/Material.hpp>
#include <item/TileItem.hpp>
#include <item/AuxDataTileItem.hpp>
#include <item/Item.hpp>
#include <item/FoodItem.hpp>
#include <entity/Entity.hpp>
#include <level/Level.hpp>
#include <level/LevelSource.hpp>
#include <rendering/textures/DynamicTexture.hpp>
#include <rendering/Textures.hpp>
#include <rendering/EntityRenderDispatcher.hpp>
#include <rendering/model/ZombieModel.hpp>
#include <rendering/model/SkeletonModel.hpp>
#include <rendering/model/SpiderModel.hpp>
#include <rendering/model/CreeperModel.hpp>
#include <rendering/model/PigModel.hpp>
#include <rendering/states/DisableState.hpp>
#include <sound/SoundDesc.hpp>
#include <sound/SoundEngine.hpp>
#include <NinecraftApp.hpp>
#include <unigl.hpp>
#include <emscripten.h>
#include <stb_image.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

extern void oldpe_load_custom_sound_wav(const char* name, char_t** bufptr, SoundDesc* desc);

bool g_oldpeNetherAtmosphere = false;
bool g_oldpeNetherHasBoss = false;
bool g_oldpeNetherBossDefeated = false;
int32_t g_oldpeNetherBossX = 128;
int32_t g_oldpeNetherBossZ = 128;

namespace {

static char_t* s_portalAmbientPcm = nullptr;
static SoundDesc s_portalAmbientDesc;
static char_t* s_portalTriggerPcm = nullptr;
static SoundDesc s_portalTriggerDesc;
static bool s_portalSoundsLoaded = false;
static double s_lastPortalAmbientMs = 0.0;

class PortalTexture : public DynamicTexture {
public:
	std::vector<uint8_t> framesRgba;
	int frameCount = 0;
	int curFrame = 0;

	explicit PortalTexture(const TextureUVCoordinateSet& uv_)
		: DynamicTexture(uv_, 1) {
		// Reallocate with 1 extra safety row (16x17x4) because Textures::tick uploads (h + 1) rows
		delete[] this->data;
		this->dataLength = 16 * 17 * 4;
		this->data = new uint8_t[this->dataLength];
		std::memset(this->data, 0, this->dataLength);

		int w = 0, h = 0, ch = 0;
		uint8_t* pixels = stbi_load("/assets/images/portal.png", &w, &h, &ch, STBI_rgb_alpha);
		if(pixels && w == 16 && h >= 16) {
			this->frameCount = h / 16;
			this->framesRgba.assign(pixels, pixels + (size_t)w * (size_t)h * 4);
			stbi_image_free(pixels);
			this->copyFrame(0);
		} else {
			if(pixels) stbi_image_free(pixels);
			// Fallback solid translucent purple if asset missing
			for(int i = 0; i < 16 * 17; ++i) {
				this->data[i * 4 + 0] = 148;
				this->data[i * 4 + 1] = 44;
				this->data[i * 4 + 2] = 235;
				this->data[i * 4 + 3] = 200;
			}
		}
	}

	void copyFrame(int idx) {
		if(this->frameCount <= 0) return;
		idx = idx % this->frameCount;
		const uint8_t* src = this->framesRgba.data() + (size_t)idx * 16 * 16 * 4;
		std::memcpy(this->data, src, 16 * 16 * 4);
		// Duplicate bottom row into 17th safety row
		std::memcpy(this->data + 16 * 16 * 4, src + 15 * 16 * 4, 16 * 4);
	}

	virtual void tick() override {
		if(this->frameCount > 0) {
			this->copyFrame(this->curFrame);
			this->curFrame = (this->curFrame + 1) % this->frameCount;
		}
	}
};

class PortalTile : public Tile {
public:
	PortalTile(int32_t id, const std::string& tex)
		: Tile(id, tex, Material::portal) {
		this->setShape(0.0f, 0.0f, 0.375f, 1.0f, 1.0f, 0.625f);
	}

	virtual bool_t isSolidRender() override {
		return 0;
	}

	virtual bool_t isCubeShaped() override {
		return 0;
	}

	virtual int32_t getRenderLayer() override {
		return 2; // Translucent alpha-blended layer (same as water/ice)
	}

	virtual AABB* getAABB(Level*, int32_t, int32_t, int32_t) override {
		return nullptr; // Players walk smoothly inside the portal
	}

	virtual int32_t getResourceCount(Random*) override {
		return 0;
	}

	virtual void updateShape(LevelSource* src, int32_t x, int32_t y, int32_t z) override {
		int32_t meta = src ? src->getData(x, y, z) : 1;
		if(meta == 2) {
			// Z-axis portal (thin along X)
			this->setShape(0.375f, 0.0f, 0.0f, 0.625f, 1.0f, 1.0f);
		} else {
			// X-axis portal (thin along Z)
			this->setShape(0.0f, 0.0f, 0.375f, 1.0f, 1.0f, 0.625f);
		}
	}

	virtual bool_t shouldRenderFace(LevelSource* src, int32_t x, int32_t y, int32_t z, int32_t face) override {
		if(src && src->getTile(x, y, z) == this->blockID) {
			return 0; // Merge adjacent portal blocks into one seamless purple sheet
		}
		// Render inset broad faces even when built flush against a solid wall
		// (also avoids vanilla 0.8.1 Tile::shouldRenderFace face==2 minX/minZ typo)
		if(face == 2 && this->minZ > 0.0f) return 1;
		if(face == 3 && this->maxZ < 1.0f) return 1;
		if(face == 4 && this->minX > 0.0f) return 1;
		if(face == 5 && this->maxX < 1.0f) return 1;
		return Tile::shouldRenderFace(src, x, y, z, face);
	}

	virtual void animateTick(Level* level, int32_t x, int32_t y, int32_t z, Random* rng) override {
		if(!level || !rng) return;
		if((rng->genrand_int32() % 90) == 0) {
			double now = emscripten_get_now();
			if(now - s_lastPortalAmbientMs >= 3600.0) {
				s_lastPortalAmbientMs = now;
				float pitch = 0.8f + ((float)(rng->genrand_int32() & 0xFF) / 255.0f) * 0.4f;
				level->playSound((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f, "portal.portal", 0.5f, pitch);
			}
		}
		if((rng->genrand_int32() & 3) == 0) {
			float px = (float)x + ((float)(rng->genrand_int32() & 0xFF) / 255.0f);
			float py = (float)y + ((float)(rng->genrand_int32() & 0xFF) / 255.0f);
			float pz = (float)z + ((float)(rng->genrand_int32() & 0xFF) / 255.0f);
			float vx = (((float)(rng->genrand_int32() & 0xFF) / 255.0f) - 0.5f) * 0.2f;
			float vy = (((float)(rng->genrand_int32() & 0xFF) / 255.0f) - 0.5f) * 0.2f;
			float vz = (((float)(rng->genrand_int32() & 0xFF) / 255.0f) - 0.5f) * 0.2f;
			level->addParticle(PT_CRIT, px, py, pz, vx, vy, vz, 0);
		}
	}
};

class SoulSandTile : public Tile {
public:
	SoulSandTile(int32_t id, const std::string& tex)
		: Tile(id, tex, Material::sand) {
	}

	virtual AABB* getAABB(Level*, int32_t x, int32_t y, int32_t z) override {
		this->aabb = AABB((float)x, (float)y, (float)z, (float)x + 1.0f, (float)y + 0.875f, (float)z + 1.0f);
		return &this->aabb;
	}

	virtual void entityInside(Level*, int32_t, int32_t, int32_t, Entity* e) override {
		if(e) {
			e->motionX *= 0.4f;
			e->motionZ *= 0.4f;
		}
	}
};

struct SoulSandTileItem : TileItem {
	explicit SoulSandTileItem(int32_t id) : TileItem(id) {}
	virtual std::string getName(const ItemInstance*) const override {
		return "Soul Sand";
	}
};

class MobSpawnerTile : public Tile {
public:
	MobSpawnerTile(int32_t id, const std::string& tex)
		: Tile(id, tex, Material::stone) {
	}

	virtual bool_t isSolidRender() override {
		return 0;
	}

	virtual bool_t isCubeShaped() override {
		return 1;
	}

	virtual int32_t getRenderLayer() override {
		return 1; // Cutout alpha-tested hollow iron cage
	}

	virtual int32_t getResourceCount(Random*) override {
		return 0;
	}

	virtual void animateTick(Level* level, int32_t x, int32_t y, int32_t z, Random* rng) override {
		if(!level || !rng) return;
		// Classic swirling smoke + flame embers inside the spawner cage
		for(int i = 0; i < 2; ++i) {
			if((rng->genrand_int32() & 1) == 0) {
				float px = (float)x + 0.15f + ((float)(rng->genrand_int32() & 0xFF) / 255.0f) * 0.70f;
				float py = (float)y + 0.15f + ((float)(rng->genrand_int32() & 0xFF) / 255.0f) * 0.70f;
				float pz = (float)z + 0.15f + ((float)(rng->genrand_int32() & 0xFF) / 255.0f) * 0.70f;
				level->addParticle(PT_SMOKE, px, py, pz, 0.0f, 0.02f, 0.0f, 0);
				if((rng->genrand_int32() & 1) == 0) {
					level->addParticle(PT_FLAME, px, py, pz, 0.0f, 0.01f, 0.0f, 0);
				}
			}
		}
	}
};

struct SpawnerTileItem : AuxDataTileItem {
	SpawnerTileItem(int32_t id, Tile* t) : AuxDataTileItem(id, t) {}
	virtual std::string getName(const ItemInstance* a2) const override {
		int32_t m = a2 ? (a2->getAuxValue() & 7) : 0;
		switch(m) {
			case 1: return "Skeleton Spawner";
			case 2: return "Spider Spawner";
			case 3: return "Creeper Spawner";
			case 4: return "Pigman Spawner";
			case 5: return "Pig Spawner";
			default: return "Zombie Spawner";
		}
	}
};

// Custom Nether healing consumable (ID 322 = 66 + 256): fast-eat Crimson Bloodfruit
struct BloodfruitItem : FoodItem {
	BloodfruitItem(int32_t id) : FoodItem(id, 4, 0.8f, 0) {}
	virtual std::string getName(const ItemInstance*) const override {
		return "Crimson Bloodfruit";
	}
	virtual int32_t getMaxUseDuration() const override {
		return 16; // 0.8s fast combat eat (2x faster than vanilla 32 ticks)
	}
	virtual ItemInstance* use(ItemInstance* a2, Level*, Player* a4) override {
		if(a4 && !a4->abilities.invulnerable && (a4->isHurt() || a4->isOnFire())) {
			a4->startUsingItem(ItemInstance(*a2), this->getMaxUseDuration());
		}
		return a2;
	}
	virtual ItemInstance useTimeDepleted(ItemInstance* a2, Level* level, Player* player) override {
		--a2->count;
		if(player) {
			player->heal(this->healAmount);
			player->fire = 0;
		}
		if(level && player) {
			level->playSound(player, "random.burp", 0.55f, 1.15f + level->random.nextFloat() * 0.12f);
			for(int i = 0; i < 8; ++i) {
				float ang = (float)i * 0.785398f;
				level->addParticle(PT_FLAME,
					player->posX + std::cos(ang) * 0.45f,
					player->posY - 0.6f + (float)(i & 1) * 0.35f,
					player->posZ + std::sin(ang) * 0.45f,
					std::cos(ang) * 0.05f, 0.09f, std::sin(ang) * 0.05f, 0);
			}
		}
		return ItemInstance(*a2);
	}
};

struct CachedSpawnerPos {
	int32_t x, y, z, meta;
};
static std::vector<CachedSpawnerPos> s_nearbySpawners;
static double s_lastSpawnerScanMs = -1000.0;
static int32_t s_lastScanCamX = -9999, s_lastScanCamY = -9999, s_lastScanCamZ = -9999;

} // namespace

void oldpe_render_spawner_mobs(Level* level, Textures* textures, float partialTick, bool fancyGraphics) {
	if(!level || !textures) return;
	(void)partialTick;
	double nowMs = emscripten_get_now();
	int32_t camX = (int32_t)std::floor(EntityRenderDispatcher::xOff);
	int32_t camY = (int32_t)std::floor(EntityRenderDispatcher::yOff);
	int32_t camZ = (int32_t)std::floor(EntityRenderDispatcher::zOff);

	if(nowMs - s_lastSpawnerScanMs >= 160.0 ||
		std::abs(camX - s_lastScanCamX) >= 2 ||
		std::abs(camY - s_lastScanCamY) >= 2 ||
		std::abs(camZ - s_lastScanCamZ) >= 2) {
		s_lastSpawnerScanMs = nowMs;
		s_lastScanCamX = camX;
		s_lastScanCamY = camY;
		s_lastScanCamZ = camZ;
		s_nearbySpawners.clear();
		int32_t minX = camX - 14, maxX = camX + 14;
		int32_t minZ = camZ - 14, maxZ = camZ + 14;
		int32_t minY = camY - 8; if(minY < 1) minY = 1;
		int32_t maxY = camY + 8; if(maxY > 126) maxY = 126;
		for(int32_t x = minX; x <= maxX; ++x) {
			for(int32_t z = minZ; z <= maxZ; ++z) {
				for(int32_t y = minY; y <= maxY; ++y) {
					if(level->getTile(x, y, z) == 52) {
						s_nearbySpawners.push_back({x, y, z, level->getData(x, y, z) & 7});
					}
				}
			}
		}
	}

	if(s_nearbySpawners.empty()) return;

	static ZombieModel* s_zombieModel = nullptr;
	static SkeletonModel* s_skelModel = nullptr;
	static SpiderModel* s_spiderModel = nullptr;
	static CreeperModel* s_creeperModel = nullptr;
	static PigModel* s_pigModel = nullptr;
	if(!s_zombieModel) {
		s_zombieModel = new ZombieModel();
		s_skelModel = new SkeletonModel();
		s_spiderModel = new SpiderModel();
		s_creeperModel = new CreeperModel(0.0f);
		s_pigModel = new PigModel(0.0f);
		s_pigModel->field_14 = 0; // adult pig
	}

	DisableState noLight(fancyGraphics ? GL_LIGHTING : 0);
	glEnable(GL_TEXTURE_2D);

	for(const auto& sp : s_nearbySpawners) {
		// Re-verify block wasn't just mined this frame
		if(level->getTile(sp.x, sp.y, sp.z) != 52) continue;

		float rx = (float)sp.x + 0.5f - EntityRenderDispatcher::xOff;
		float ry = (float)sp.y + 0.5f - EntityRenderDispatcher::yOff;
		float rz = (float)sp.z + 0.5f - EntityRenderDispatcher::zOff;
		float distSq = rx * rx + ry * ry + rz * rz;
		if(distSq > 16.0f * 16.0f) continue;

		// Spin faster when player gets close, just like classic Minecraft Mob Spawners!
		float proximity = 1.0f - std::min(1.0f, std::sqrt(distSq) / 16.0f);
		float phase = (float)(nowMs * (0.001 * (2.2 + proximity * 4.5))) + (float)((sp.x * 13 + sp.z * 29) & 63);
		float spinDeg = std::fmod(phase * 57.2958f, 360.0f);
		float bob = std::sin(phase * 1.4f) * 0.045f;

		Model* mdl = s_zombieModel;
		const char* tex = "mob/zombie.png";
		float mobScale = 0.34f;
		float yLift = 0.16f;
		float r = 1.0f, g = 1.0f, b = 1.0f;

		switch(sp.meta) {
			case 1:
				mdl = s_skelModel;
				tex = "mob/skeleton.png";
				mobScale = 0.33f;
				if(g_oldpeNetherAtmosphere) { r = 0.36f; g = 0.32f; b = 0.32f; }
				break;
			case 2:
				mdl = s_spiderModel;
				tex = "mob/spider.png";
				mobScale = 0.30f;
				yLift = 0.28f;
				break;
			case 3:
				mdl = s_creeperModel;
				tex = "mob/creeper.png";
				mobScale = 0.36f;
				if(g_oldpeNetherAtmosphere) { r = 1.0f; g = 0.38f; b = 0.22f; }
				break;
			case 4:
				mdl = s_zombieModel;
				tex = "mob/pigzombie.png";
				mobScale = 0.34f;
				break;
			case 5:
				mdl = s_pigModel;
				tex = "mob/pig.png";
				mobScale = 0.36f;
				yLift = 0.24f;
				break;
			default:
				mdl = s_zombieModel;
				tex = "mob/zombie.png";
				mobScale = 0.34f;
				break;
		}

		textures->loadAndBindTexture(tex);
		glPushMatrix();
		glTranslatef((float)sp.x + 0.5f - EntityRenderDispatcher::xOff,
			(float)sp.y + yLift + bob - EntityRenderDispatcher::yOff,
			(float)sp.z + 0.5f - EntityRenderDispatcher::zOff);
		glRotatef(spinDeg, 0.0f, 1.0f, 0.0f);
		glRotatef(-18.0f, 1.0f, 0.0f, 0.0f);
		glScalef(-mobScale, -mobScale, mobScale);
		glTranslatef(0.0f, -24.0f * 0.0625f, 0.0f);
		glColor4f(r, g, b, 1.0f);
		mdl->render(nullptr, phase * 1.5f, 0.45f, phase * 10.0f, 0.0f, 0.0f, 0.0625f);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glPopMatrix();
	}
}

void oldpe_init_portal_support(NinecraftApp* mc) {
	if(!mc) return;
	if(!s_portalSoundsLoaded && mc->soundEngine) {
		s_portalSoundsLoaded = true;
		oldpe_load_custom_sound_wav("portal_ambient", &s_portalAmbientPcm, &s_portalAmbientDesc);
		if(s_portalAmbientPcm) {
			mc->soundEngine->sounds.add("portal.portal", s_portalAmbientDesc);
		}
		oldpe_load_custom_sound_wav("portal_trigger", &s_portalTriggerPcm, &s_portalTriggerDesc);
		if(s_portalTriggerPcm) {
			mc->soundEngine->sounds.add("portal.trigger", s_portalTriggerDesc);
		}
	}
	if(!Tile::tiles[90]) {
		Tile* portal = (new PortalTile(90, "portal"))
			->init()
			->setCategory(2, 1)
			->setDestroyTime(-1.0f)
			->setLightEmission(0.75f)
			->setSoundType(Tile::SOUND_GLASS)
			->setDescriptionId("portal");
		Tile::translucent[90] = true;
		Tile::solid[90] = false;
		Tile::lightBlock[90] = 0;
		if(!Item::items[90]) {
			Item::items[90] = (new TileItem(90 - 256))->setCategory(2, 1)->setDescriptionId("portal");
		}
		if(mc->texturesPtr && portal) {
			mc->texturesPtr->addDynamicTexture(new PortalTexture(portal->textureUV));
		}
		printf("[OldPE] Registered animated Nether Portal tile (ID 90)\n");
	}
	if(!Tile::tiles[88]) {
		Tile* soulSand = (new SoulSandTile(88, "soul_sand"))
			->init()
			->setCategory(1, 1)
			->setDestroyTime(0.5f)
			->setSoundType(Tile::SOUND_SAND)
			->setDescriptionId("hellsand");
		Tile::solid[88] = true;
		Tile::translucent[88] = false;
		Tile::lightBlock[88] = 255;
		if(!Item::items[88]) {
			Item::items[88] = (new SoulSandTileItem(88 - 256))->setCategory(1, 1)->setDescriptionId("hellsand");
		}
		(void)soulSand;
		printf("[OldPE] Registered Soul Sand tile (ID 88)\n");
	}
	if(!Tile::tiles[52]) {
		Tile* spawner = (new MobSpawnerTile(52, "mob_spawner"))
			->init()
			->setCategory(2, 1)
			->setDestroyTime(5.0f)
			->setExplodeable(10.0f)
			->setSoundType(Tile::SOUND_METAL)
			->setDescriptionId("mobSpawner");
		Tile::solid[52] = true;
		Tile::translucent[52] = true;
		Tile::lightBlock[52] = 0;
		if(!Item::items[52]) {
			Item::items[52] = (new SpawnerTileItem(52 - 256, spawner))->setCategory(2, 1)->setDescriptionId("mobSpawner");
		}
		printf("[OldPE] Registered Monster Spawner tile (ID 52)\n");
	}
	if(!Item::items[322]) {
		Item* bf = (new BloodfruitItem(322 - 256))
			->setIcon("crimson_bloodfruit", 0)
			->setMaxStackSize(8)
			->setCategory(4, 4)
			->setDescriptionId("bloodfruit");
		(void)bf;
		printf("[OldPE] Registered Crimson Bloodfruit item (ID 322, maxStack=8, eatTicks=16)\n");
	}
}
