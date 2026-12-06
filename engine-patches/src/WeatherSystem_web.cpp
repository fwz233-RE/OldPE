#include "WeatherSystem_web.hpp"
#include <Minecraft.hpp>
#include <Options.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/Mob.hpp>
#include <entity/particles/ParticleType.hpp>
#include <level/BiomeSource.hpp>
#include <level/Level.hpp>
#include <level/chunk/LevelChunk.hpp>
#include <level/biome/Biome.hpp>
#include <level/dimension/Dimension.hpp>
#include <math/Mth.hpp>
#include <rendering/Tesselator.hpp>
#include <rendering/Textures.hpp>
#include <rendering/states/BlendFunctionState.hpp>
#include <rendering/states/DisableState.hpp>
#include <rendering/states/EnableClientState.hpp>
#include <rendering/states/EnableState.hpp>
#include <sound/SoundDesc.hpp>
#include <tile/Tile.hpp>
#include <tile/material/Material.hpp>
#include <unigl.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern bool g_oldpeNetherAtmosphere;
extern void oldpe_load_custom_sound_wav(const char* name, char_t** bufptr, SoundDesc* desc);
extern bool oldpe_sound_weather_upload_rain(int variant, const SoundDesc* outdoorDesc, const SoundDesc* indoorDesc);
extern void oldpe_sound_weather_play_rain_layer(int variant, bool indoor, float layerGain, float baseGain, float pitch, float posX, float posY, float posZ);
extern void oldpe_sound_weather_update_rain_gains(float outdoorGain, float indoorGain);
extern void oldpe_sound_weather_stop_all_rain();
extern void oldpe_sound_weather_play_thunder(int variant, const SoundDesc* desc, float gain, float pitch, float posX, float posY, float posZ);

namespace {

static bool s_targetRaining = false;
static bool s_targetThundering = false;
static float s_prevRainLevel = 0.0f;
static float s_rainLevel = 0.0f;
static float s_prevThunderLevel = 0.0f;
static float s_thunderLevel = 0.0f;
static uint32_t s_weatherTicks = 0;

static float s_prevFlash = 0.0f;
static float s_flash = 0.0f;

// Cached 256x256 precipitation map for the active world seed:
// 0 = dry (desert/nether), 1 = rain, 2 = snow
static bool s_precipCached = false;
static int32_t s_precipSeed = 0;
static uint8_t s_precipMap[256 * 256];

// Precomputed vanilla-style radial plane offsets for 32x32 grid around camera
static bool s_rainTablesInit = false;
static float s_rainSizeX[1024];
static float s_rainSizeZ[1024];

// Official 0.16.2 weather audio buffers (all 4 rain variants + muffled indoor copies + 3 thunder variants)
static constexpr int RAIN_VARIANTS = 4;
static bool s_weatherSoundsLoaded = false;
static bool s_weatherRainUploaded = false;
static char_t* s_rainOutPcm[RAIN_VARIANTS] = {nullptr, nullptr, nullptr, nullptr};
static SoundDesc s_rainOutDesc[RAIN_VARIANTS];
static char_t* s_rainInPcm[RAIN_VARIANTS] = {nullptr, nullptr, nullptr, nullptr};
static SoundDesc s_rainInDesc[RAIN_VARIANTS];
static int s_rainVariantCount = 0;
static char_t* s_thunderPcm[3] = {nullptr, nullptr, nullptr};
static SoundDesc s_thunderDesc[3];
static int s_thunderCount = 0;

static float s_curOutdoorRainGain = 0.0f;
static float s_curIndoorRainGain = 0.0f;
static int s_nextOutRainTicks = 0;
static int s_nextInRainTicks = 0;
static int s_lastRainVariant = -1;
static int s_lastThunderVariant = -1;
static int s_ambientThunderCooldown = 260;

// Delayed thunder queue (simulates speed of sound after lightning flash)
struct PendingThunder {
	bool active = false;
	int ticksLeft = 0;
	float gain = 0.8f;
	float pitch = 1.0f;
	int variant = 0;
	float posX = 0.0f;
	float posY = 0.0f;
	float posZ = 0.0f;
};
static constexpr int MAX_PENDING_THUNDER = 8;
static PendingThunder s_pendingThunder[MAX_PENDING_THUNDER];

// Active 3D lightning bolts (Overworld blue-white & Nether Boss crimson)
struct ActiveLightning {
	bool active = false;
	bool crimson = false;
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	uint32_t seed = 1;
	int age = 0;
	int maxAge = 9;
};
static constexpr int MAX_BOLTS = 12;
static ActiveLightning s_bolts[MAX_BOLTS];

// Boss crimson lightning ground telegraph rings
struct BossTelegraph {
	bool active = false;
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float radius = 2.4f;
	int age = 0;
	int maxAge = 24;
};
static constexpr int MAX_TELEGRAPHS = 12;
static BossTelegraph s_telegraphs[MAX_TELEGRAPHS];

// Boss molten slam expanding shockwave rings
struct BossShockwave {
	bool active = false;
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float maxRadius = 7.5f;
	int age = 0;
	int maxAge = 14;
};
static constexpr int MAX_SHOCKWAVES = 4;
static BossShockwave s_shockwaves[MAX_SHOCKWAVES];

// Lightweight pooled rain splash droplets (works on dry ground & water alike)
struct SplashDrop {
	bool active = false;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float px = 0.0f, py = 0.0f, pz = 0.0f;
	float vx = 0.0f, vy = 0.0f, vz = 0.0f;
	int age = 0;
	int maxAge = 6;
};
static constexpr int MAX_SPLASHES = 64;
static SplashDrop s_splashes[MAX_SPLASHES];
static int s_splashCursor = 0;
static uint32_t s_rngState = 0x51A7F3C9u;
static bool s_prevNetherMode = false;
static GLuint s_bloodRainTex = 0;

static GLuint ensureBloodRainTexture(Textures* textures) {
	if(s_bloodRainTex != 0) return s_bloodRainTex;
	static constexpr int W = 64;
	static constexpr int H = 256;
	uint8_t pixels[W * H * 4];
	memset(pixels, 0, sizeof(pixels));

	// Deterministic subtle dark-crimson pixel-art blood rain streaks wrapping seamlessly at H=256
	uint32_t rng = 0xB100D7A1u;
	auto nextU32 = [&rng]() -> uint32_t {
		rng = rng * 1664525u + 1013904223u;
		return rng;
	};
	for(int i = 0; i < 18; ++i) {
		// Spread streaks horizontally across the 64px wrap so they don't clump
		int x = ((i * 11 + (int)(nextU32() % 5u)) & (W - 1));
		int y0 = (int)(nextU32() % (uint32_t)H);
		int len = 7 + (int)(nextU32() % 9u);
		bool heavyTip = ((nextU32() % 6u) == 0);
		for(int dy = 0; dy < len; ++dy) {
			int y = (y0 + dy) & (H - 1);
			// Bottom tip (dy == len-1) is deeper blood crimson droplet, fading softly upward
			float frac = (float)(dy + 1) / (float)len;
			uint8_t r = (uint8_t)(108.0f + 108.0f * frac);
			uint8_t g = (uint8_t)(6.0f + 14.0f * frac * frac);
			uint8_t b = (uint8_t)(10.0f + 18.0f * frac * frac);
			uint8_t a = (uint8_t)(42.0f + 138.0f * frac);
			int width = (heavyTip && dy >= len - 2) ? 2 : 1;
			for(int dx = 0; dx < width; ++dx) {
				int px = (x + dx) & (W - 1);
				int idx = (y * W + px) * 4;
				if(a > pixels[idx + 3]) {
					pixels[idx + 0] = r;
					pixels[idx + 1] = g;
					pixels[idx + 2] = b;
					pixels[idx + 3] = a;
				}
			}
		}
	}

	glGenTextures(1, &s_bloodRainTex);
	if(textures) {
		textures->bind(s_bloodRainTex);
	} else {
		glBindTexture(GL_TEXTURE_2D, s_bloodRainTex);
	}
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	return s_bloodRainTex;
}

static inline uint32_t nextRand() {
	uint32_t x = s_rngState;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	s_rngState = x ? x : 0x9E3779B9u;
	return s_rngState;
}

static inline float nextRandFloat() {
	return (float)(nextRand() & 0xFFFFu) / 65536.0f;
}

static inline uint32_t hashCoord(int32_t x, int32_t z) {
	uint32_t h = (uint32_t)(x * 3121 + z * 45238971 + x * x * 45238971 + z * z * 418711);
	h ^= (h >> 16);
	return h;
}

static void initRainTables() {
	if(s_rainTablesInit) return;
	s_rainTablesInit = true;
	for(int rz = 0; rz < 32; ++rz) {
		for(int rx = 0; rx < 32; ++rx) {
			float dx = (float)(rx - 16);
			float dz = (float)(rz - 16);
			float d = sqrtf(dx * dx + dz * dz);
			if(d < 0.0001f) {
				s_rainSizeX[rz * 32 + rx] = 0.5f;
				s_rainSizeZ[rz * 32 + rx] = 0.0f;
			} else {
				s_rainSizeX[rz * 32 + rx] = (-dz / d) * 0.5f;
				s_rainSizeZ[rz * 32 + rx] = (dx / d) * 0.5f;
			}
		}
	}
}

// Load all 4 official weather_rain1..4.wav clips, RMS-balance them, apply clean raised-cosine
// edge envelopes for seamless multi-voice overlap, and pre-build warm low-pass filtered indoor copies.
static void buildRainVariants() {
	const char* rainNames[RAIN_VARIANTS] = {"weather_rain1", "weather_rain2", "weather_rain3", "weather_rain4"};
	s_rainVariantCount = 0;

	for(int v = 0; v < RAIN_VARIANTS; ++v) {
		char_t* raw = nullptr;
		SoundDesc rawDesc;
		oldpe_load_custom_sound_wav(rainNames[v], &raw, &rawDesc);
		if(!raw || !rawDesc.field_0 || rawDesc.channels != 1 || rawDesc.bytesPerSample != 2 || rawDesc.length < 4096) {
			if(raw) free(raw);
			continue;
		}

		const int32_t n = rawDesc.length;
		const int32_t rate = rawDesc.sampleRate;
		const int16_t* src = (const int16_t*)rawDesc.field_0;

		// Measure middle-body RMS so all 4 variants blend seamlessly with consistent loudness
		int32_t mStart = n / 5;
		int32_t mEnd = n - mStart;
		double sumSq = 0.0;
		for(int32_t i = mStart; i < mEnd; ++i) {
			double s = (double)src[i] / 32768.0;
			sumSq += s * s;
		}
		float rms = (mEnd > mStart) ? (float)sqrt(sumSq / (double)(mEnd - mStart)) : 0.14f;
		float normGain = (rms > 0.01f) ? (0.145f / rms) : 1.0f;
		if(normGain < 0.7f) normGain = 0.7f;
		if(normGain > 1.75f) normGain = 1.75f;

		int32_t fadeLen = (int32_t)(rate * 0.28f);
		if(fadeLen > n / 3) fadeLen = n / 3;

		size_t pcmBytes = (size_t)n * 2;
		char_t* outBuf = (char_t*)malloc(pcmBytes + 16);
		char_t* inBuf = (char_t*)malloc(pcmBytes + 16);
		if(!outBuf || !inBuf) {
			if(outBuf) free(outBuf);
			if(inBuf) free(inBuf);
			free(raw);
			continue;
		}

		auto writeHeader = [&](char_t* buf) {
			((int32_t*)buf)[0] = 1;
			((int32_t*)buf)[1] = 2;
			((int32_t*)buf)[2] = rate;
			((int32_t*)buf)[3] = n;
		};
		writeHeader(outBuf);
		writeHeader(inBuf);

		int16_t* dstOut = (int16_t*)(outBuf + 16);
		int16_t* dstIn = (int16_t*)(inBuf + 16);

		// Two-stage 1-pole low-pass filter (~950 Hz cutoff) for warm muffled indoor roof rain
		const float dt = 1.0f / (float)(rate > 0 ? rate : 22050);
		const float rc = 1.0f / (2.0f * 3.14159265f * 950.0f);
		const float lpAlpha = dt / (rc + dt);
		float lp1 = 0.0f;
		float lp2 = 0.0f;

		for(int32_t i = 0; i < n; ++i) {
			float env = 1.0f;
			if(i < fadeLen) {
				float t = (float)i / (float)fadeLen;
				env = 0.5f - 0.5f * cosf(t * 3.14159265f);
			} else if(i >= n - fadeLen) {
				float t = (float)(n - 1 - i) / (float)fadeLen;
				env = 0.5f - 0.5f * cosf(t * 3.14159265f);
			}

			float s = (float)src[i] * normGain;
			float sOut = s * env;
			int32_t qOut = (int32_t)sOut;
			if(qOut < -32768) qOut = -32768;
			else if(qOut > 32767) qOut = 32767;
			dstOut[i] = (int16_t)qOut;

			lp1 += lpAlpha * (s - lp1);
			lp2 += lpAlpha * (lp1 - lp2);
			float sIn = lp2 * 1.45f * env;
			int32_t qIn = (int32_t)sIn;
			if(qIn < -32768) qIn = -32768;
			else if(qIn > 32767) qIn = 32767;
			dstIn[i] = (int16_t)qIn;
		}

		int idx = s_rainVariantCount++;
		s_rainOutPcm[idx] = outBuf;
		s_rainOutDesc[idx] = SoundDesc(outBuf);
		s_rainInPcm[idx] = inBuf;
		s_rainInDesc[idx] = SoundDesc(inBuf);
		free(raw);
	}
}

static void ensurePrecipCache(Level* level) {
	if(!level) return;
	int32_t seed = level->getSeed();
	if(s_precipCached && s_precipSeed == seed) return;

	s_precipSeed = seed;
	s_precipCached = true;
	memset(s_precipMap, 1, sizeof(s_precipMap));

	BiomeSource* bs = level->getBiomeSource();
	if(!bs) return;

	// Query in square 16x16 blocks so BiomeSource::getBiomeBlock(xSize, zSize)
	// avoids its decomp bug where xSize was passed for both axes.
	for(int32_t cx = 0; cx < 16; ++cx) {
		for(int32_t cz = 0; cz < 16; ++cz) {
			Biome** block = bs->getBiomeBlock(cx << 4, cz << 4, 16, 16);
			if(!block) continue;
			int idx = 0;
			for(int32_t lx = 0; lx < 16; ++lx) {
				int32_t wx = (cx << 4) + lx;
				for(int32_t lz = 0; lz < 16; ++lz) {
					int32_t wz = (cz << 4) + lz;
					Biome* b = block[idx++];
					uint8_t p = 1;
					if(b == Biome::desert) {
						p = 0;
					} else if(b == Biome::taiga || b == Biome::tundra || b == Biome::iceDesert) {
						p = 2;
					}
					s_precipMap[(wx << 8) | wz] = p;
				}
			}
		}
	}
}

static inline uint8_t getPrecipAt(Level* level, int32_t x, int32_t z) {
	if(g_oldpeNetherAtmosphere || !level) return 0;
	int32_t cx = x < 0 ? 0 : (x > 255 ? 255 : x);
	int32_t cz = z < 0 ? 0 : (z > 255 ? 255 : z);
	ensurePrecipCache(level);
	return s_precipMap[(cx << 8) | cz];
}

static inline int32_t getPrecipitationHeight(Level* level, int32_t x, int32_t z) {
	if(x < 0 || x > 255 || z < 0 || z > 255) return 64;
	if(!level->hasChunk(x >> 4, z >> 4)) return 0;
	LevelChunk* chunk = level->getChunk(x >> 4, z >> 4);
	if(!chunk || chunk->isEmpty() || !chunk->tiles) return 0;
	int32_t lx = x & 15;
	int32_t lz = z & 15;
	int32_t hm = chunk->getHeightmap(lx, lz);
	if(hm < 0) hm = 0;
	if(hm > 127) hm = 127;
	// Also stop rain/snow at transparent blocking blocks above heightmap (glass, panes, slabs, etc.)
	const uint8_t* col = chunk->tiles + ((lx << 11) | (lz << 7));
	for(int32_t y = 127; y >= hm; --y) {
		uint8_t tid = col[y];
		if(tid == 0) continue;
		Tile* t = Tile::tiles[tid];
		if(!t || !t->material) continue;
		if(t->material->blocksMotion() || t->material->isLiquid()) {
			return y + 1;
		}
	}
	return hm;
}

static void spawnSplashDrop(float x, float y, float z) {
	SplashDrop& d = s_splashes[s_splashCursor];
	s_splashCursor = (s_splashCursor + 1) % MAX_SPLASHES;
	d.active = true;
	d.x = d.px = x;
	d.y = d.py = y;
	d.z = d.pz = z;
	d.vx = (nextRandFloat() - 0.5f) * 0.10f;
	d.vy = 0.06f + nextRandFloat() * 0.06f;
	d.vz = (nextRandFloat() - 0.5f) * 0.10f;
	d.age = 0;
	d.maxAge = 4 + (int)(nextRand() % 4);
}

static void emitLightningSegment(Tesselator& t, float x0, float y0, float z0, float w0, float x1, float y1, float z1, float w1) {
	t.vertex(x0 - w0, y0, z0 - w0);
	t.vertex(x0 + w0, y0, z0 - w0);
	t.vertex(x1 + w1, y1, z1 - w1);
	t.vertex(x1 - w1, y1, z1 - w1);

	t.vertex(x0 + w0, y0, z0 - w0);
	t.vertex(x0 + w0, y0, z0 + w0);
	t.vertex(x1 + w1, y1, z1 + w1);
	t.vertex(x1 + w1, y1, z1 - w1);

	t.vertex(x0 + w0, y0, z0 + w0);
	t.vertex(x0 - w0, y0, z0 + w0);
	t.vertex(x1 - w1, y1, z1 + w1);
	t.vertex(x1 + w1, y1, z1 + w1);

	t.vertex(x0 - w0, y0, z0 + w0);
	t.vertex(x0 - w0, y0, z0 - w0);
	t.vertex(x1 - w1, y1, z1 - w1);
	t.vertex(x1 - w1, y1, z1 + w1);
}

static void renderLightningBolts(float camX, float camY, float camZ, float pt) {
	bool anyBolt = false;
	for(int i = 0; i < MAX_BOLTS; ++i) {
		if(s_bolts[i].active) {
			anyBolt = true;
			break;
		}
	}
	if(!anyBolt) return;

	// MCPE baseline after ParticleEngine::render():
	// GL_TEXTURE_2D=ON, GL_CULL_FACE=ON, GL_BLEND=ON, GL_FOG=OFF, GL_VERTEX_ARRAY=ON.
	// Never wrap already-enabled states in EnableState (its dtor unconditionally disables them),
	// and never wrap already-disabled GL_FOG in DisableState (its dtor unconditionally enables it).
	DisableState noTex(GL_TEXTURE_2D);
	DisableState noCull(GL_CULL_FACE);
	glEnable(GL_BLEND);
	BlendFunctionState blendFunc(GL_SRC_ALPHA, GL_ONE);
	glDepthMask(GL_FALSE);

	Tesselator& t = Tesselator::instance;
	t.begin(0);

	for(int b = 0; b < MAX_BOLTS; ++b) {
		const ActiveLightning& bolt = s_bolts[b];
		if(!bolt.active) continue;

		float life = ((float)bolt.age + pt) / (float)bolt.maxAge;
		if(life > 1.0f) continue;
		// Crisp double-flicker fade
		float alpha = 1.0f - life;
		if(bolt.age == 3) alpha *= 0.45f;

		// Deterministic jagged segments from ground (bolt.y) up to y=128
		static constexpr int SEGS = 9;
		float sx[SEGS + 1], sy[SEGS + 1], sz[SEGS + 1];
		uint32_t rng = bolt.seed ^ 0xA3C59AC3u;
		auto stepRng = [&rng]() -> float {
			rng = rng * 1664525u + 1013904223u;
			return (float)((rng >> 16) & 0xFFFFu) / 65536.0f - 0.5f;
		};

		float topY = bolt.crimson ? (bolt.y + 52.0f) : 128.0f;
		float botY = bolt.y;
		if(topY < botY + 12.0f) topY = botY + 32.0f;

		sx[0] = bolt.x + 0.5f;
		sy[0] = botY;
		sz[0] = bolt.z + 0.5f;
		for(int i = 1; i <= SEGS; ++i) {
			float frac = (float)i / (float)SEGS;
			float jitter = (i == SEGS) ? 2.5f : (3.2f * sinf(frac * 3.14159f) + 1.0f);
			float spread = bolt.crimson ? 1.85f : 2.2f;
			sx[i] = sx[i - 1] + stepRng() * jitter * spread;
			sz[i] = sz[i - 1] + stepRng() * jitter * spread;
			sy[i] = botY + (topY - botY) * frac;
		}

		// Precompute 2 subtle jagged fork branches for authentic Minecraft lightning silhouette
		float fx[2][4], fy[2][4], fz[2][4];
		int forkStart[2] = {4, 6};
		for(int f = 0; f < 2; ++f) {
			int idx = forkStart[f];
			fx[f][0] = sx[idx];
			fy[f][0] = sy[idx];
			fz[f][0] = sz[idx];
			float dirX = stepRng() * 5.0f;
			float dirZ = stepRng() * 5.0f;
			for(int k = 1; k <= 3; ++k) {
				fx[f][k] = fx[f][k - 1] + dirX * 0.55f + stepRng() * 2.4f;
				fz[f][k] = fz[f][k - 1] + dirZ * 0.55f + stepRng() * 2.4f;
				fy[f][k] = fy[f][k - 1] - (topY - botY) * 0.085f;
			}
		}

		// Render 2 layers: outer halo + inner scorching core
		for(int layer = 0; layer < 2; ++layer) {
			float halfW, cr, cg, cb, ca;
			if(bolt.crimson) {
				halfW = (layer == 0) ? 0.80f : 0.30f;
				cr = (layer == 0) ? 1.00f : 1.00f;
				cg = (layer == 0) ? 0.06f : 0.78f;
				cb = (layer == 0) ? 0.12f : 0.65f;
				ca = alpha * ((layer == 0) ? 0.56f : 0.98f);
			} else {
				halfW = (layer == 0) ? 0.58f : 0.22f;
				cr = (layer == 0) ? 0.55f : 0.96f;
				cg = (layer == 0) ? 0.68f : 0.98f;
				cb = 1.0f;
				ca = alpha * ((layer == 0) ? 0.38f : 0.92f);
			}
			t.color(cr, cg, cb, ca);

			for(int i = 0; i < SEGS; ++i) {
				float x0 = sx[i] - camX, y0 = sy[i] - camY, z0 = sz[i] - camZ;
				float x1 = sx[i + 1] - camX, y1 = sy[i + 1] - camY, z1 = sz[i + 1] - camZ;
				float w0 = halfW * (0.85f + 0.35f * (float)i / (float)SEGS);
				float w1 = halfW * (0.85f + 0.35f * (float)(i + 1) / (float)SEGS);
				emitLightningSegment(t, x0, y0, z0, w0, x1, y1, z1, w1);
			}

			for(int f = 0; f < 2; ++f) {
				for(int k = 0; k < 3; ++k) {
					float w0 = halfW * (0.55f - 0.14f * (float)k);
					float w1 = halfW * (0.55f - 0.14f * (float)(k + 1));
					if(w1 < 0.04f) w1 = 0.04f;
					emitLightningSegment(t,
						fx[f][k] - camX, fy[f][k] - camY, fz[f][k] - camZ, w0,
						fx[f][k + 1] - camX, fy[f][k + 1] - camY, fz[f][k + 1] - camZ, w1);
				}
			}
		}
	}

	t.draw(1);
	glDepthMask(GL_TRUE);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void emitGroundRing(Tesselator& t, float cx, float cy, float cz, float rInner, float rOuter, int segs) {
	const float twoPi = 6.2831853f;
	for(int i = 0; i < segs; ++i) {
		float a0 = twoPi * (float)i / (float)segs;
		float a1 = twoPi * (float)(i + 1) / (float)segs;
		float c0 = cosf(a0), s0 = sinf(a0);
		float c1 = cosf(a1), s1 = sinf(a1);
		t.vertex(cx + c0 * rInner, cy, cz + s0 * rInner);
		t.vertex(cx + c0 * rOuter, cy, cz + s0 * rOuter);
		t.vertex(cx + c1 * rOuter, cy, cz + s1 * rOuter);
		t.vertex(cx + c1 * rInner, cy, cz + s1 * rInner);
	}
}

static void renderBossTelegraphs(float camX, float camY, float camZ, float pt) {
	bool any = false;
	for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
		if(s_telegraphs[i].active) { any = true; break; }
	}
	if(!any) return;

	DisableState noTex(GL_TEXTURE_2D);
	DisableState noCull(GL_CULL_FACE);
	glEnable(GL_BLEND);
	BlendFunctionState blendFunc(GL_SRC_ALPHA, GL_ONE);
	glDepthMask(GL_FALSE);

	Tesselator& t = Tesselator::instance;
	t.begin(0);
	for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
		const BossTelegraph& tg = s_telegraphs[i];
		if(!tg.active) continue;
		float life = ((float)tg.age + pt) / (float)tg.maxAge;
		if(life > 1.0f) continue;

		float cx = tg.x + 0.5f - camX;
		float cy = tg.y + 0.12f - camY;
		float cz = tg.z + 0.5f - camZ;
		float pulse = 0.65f + 0.35f * sinf(life * 22.0f);
		float ramp = 0.52f + 0.48f * life;

		// Outer danger boundary ring
		t.color(1.0f, 0.10f, 0.14f, 0.72f * pulse * ramp);
		emitGroundRing(t, cx, cy, cz, tg.radius - 0.28f, tg.radius, 20);

		// Contracting countdown ring closing toward the strike center
		float rCur = tg.radius * (1.0f - life * 0.88f);
		if(rCur > 0.18f) {
			t.color(1.0f, 0.62f, 0.24f, 0.86f * ramp);
			emitGroundRing(t, cx, cy + 0.03f, cz, rCur - 0.18f > 0.0f ? rCur - 0.18f : 0.0f, rCur, 18);
		}

		// Thin vertical crimson sky-tether beam warning the bolt path
		float bw = 0.09f + 0.08f * life;
		t.color(0.95f, 0.10f, 0.15f, 0.26f * pulse * ramp);
		emitLightningSegment(t, cx, cy, cz, bw, cx, cy + 16.0f, cz, bw * 0.4f);
	}
	t.draw(1);
	glDepthMask(GL_TRUE);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void renderBossShockwaves(float camX, float camY, float camZ, float pt) {
	bool any = false;
	for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
		if(s_shockwaves[i].active) { any = true; break; }
	}
	if(!any) return;

	DisableState noTex(GL_TEXTURE_2D);
	DisableState noCull(GL_CULL_FACE);
	glEnable(GL_BLEND);
	BlendFunctionState blendFunc(GL_SRC_ALPHA, GL_ONE);
	glDepthMask(GL_FALSE);

	Tesselator& t = Tesselator::instance;
	t.begin(0);
	const float twoPi = 6.2831853f;
	for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
		const BossShockwave& sw = s_shockwaves[i];
		if(!sw.active) continue;
		float life = ((float)sw.age + pt) / (float)sw.maxAge;
		if(life > 1.0f) continue;

		float ease = 1.0f - (1.0f - life) * (1.0f - life);
		float r = 0.8f + (sw.maxRadius - 0.8f) * ease;
		float fade = 1.0f - life;
		float cx = sw.x + 0.5f - camX;
		float cy = sw.y + 0.12f - camY;
		float cz = sw.z + 0.5f - camZ;

		// Expanding glowing lava ring on ground
		t.color(1.0f, 0.30f, 0.05f, 0.72f * fade);
		emitGroundRing(t, cx, cy, cz, r - 0.85f > 0.0f ? r - 0.85f : 0.0f, r, 28);
		t.color(1.0f, 0.78f, 0.25f, 0.85f * fade);
		emitGroundRing(t, cx, cy + 0.04f, cz, r - 0.28f > 0.0f ? r - 0.28f : 0.0f, r, 28);

		// Rising fiery shockwave wall curtain
		float h = 0.75f * (0.35f + 0.65f * fade);
		t.color(1.0f, 0.22f, 0.04f, 0.56f * fade);
		const int segs = 28;
		for(int s = 0; s < segs; ++s) {
			float a0 = twoPi * (float)s / (float)segs;
			float a1 = twoPi * (float)(s + 1) / (float)segs;
			float x0 = cx + cosf(a0) * r, z0 = cz + sinf(a0) * r;
			float x1 = cx + cosf(a1) * r, z1 = cz + sinf(a1) * r;
			t.vertex(x0, cy, z0);
			t.vertex(x1, cy, z1);
			t.vertex(x1, cy + h, z1);
			t.vertex(x0, cy + h, z0);
		}
	}
	t.draw(1);
	glDepthMask(GL_TRUE);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static void renderSplashDrops(Mob* ve, float camX, float camY, float camZ, float pt, float rainAlpha) {
	if(rainAlpha <= 0.05f) return;
	bool any = false;
	for(int i = 0; i < MAX_SPLASHES; ++i) {
		if(s_splashes[i].active) {
			any = true;
			break;
		}
	}
	if(!any) return;

	float yawRad = (ve->prevYaw + (ve->yaw - ve->prevYaw) * pt) * (3.14159265f / 180.0f);
	float rx = cosf(yawRad) * 0.055f;
	float rz = sinf(yawRad) * 0.055f;
	float ry = 0.055f;

	DisableState noTex(GL_TEXTURE_2D);
	DisableState noCull(GL_CULL_FACE);
	glEnable(GL_BLEND);
	BlendFunctionState blendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);

	Tesselator& t = Tesselator::instance;
	t.begin(0);
	bool isBloodRain = g_oldpeNetherAtmosphere;
	for(int i = 0; i < MAX_SPLASHES; ++i) {
		const SplashDrop& d = s_splashes[i];
		if(!d.active) continue;
		float dx = (d.px + (d.x - d.px) * pt) - camX;
		float dy = (d.py + (d.y - d.py) * pt) - camY;
		float dz = (d.pz + (d.z - d.pz) * pt) - camZ;
		float fade = 1.0f - ((float)d.age + pt) / (float)d.maxAge;
		if(fade <= 0.0f) continue;

		if(isBloodRain) {
			t.color(0.76f, 0.06f, 0.09f, fade * rainAlpha * 0.68f);
		} else {
			t.color(0.76f, 0.88f, 1.0f, fade * rainAlpha * 0.72f);
		}
		t.vertex(dx - rx, dy - ry, dz - rz);
		t.vertex(dx + rx, dy - ry, dz + rz);
		t.vertex(dx + rx, dy + ry, dz + rz);
		t.vertex(dx - rx, dy + ry, dz - rz);
	}
	t.draw(1);
	glDepthMask(GL_TRUE);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

static int pickNextRainVariant() {
	if(s_rainVariantCount <= 1) return 0;
	int v = (int)(nextRand() % (uint32_t)s_rainVariantCount);
	if(v == s_lastRainVariant) {
		v = (v + 1 + (int)(nextRand() % (uint32_t)(s_rainVariantCount - 1))) % s_rainVariantCount;
	}
	s_lastRainVariant = v;
	return v;
}

static int pickNextThunderVariant() {
	if(s_thunderCount <= 1) return 0;
	int v = (int)(nextRand() % 3u);
	if(v == s_lastThunderVariant) {
		v = (v + 1) % 3;
	}
	s_lastThunderVariant = v;
	return v;
}

} // namespace

void oldpe_init_weather_support() {
	initRainTables();
	if(s_weatherSoundsLoaded) return;
	s_weatherSoundsLoaded = true;
	s_weatherRainUploaded = false;

	buildRainVariants();

	const char* thunderNames[3] = {"weather_thunder1", "weather_thunder2", "weather_thunder3"};
	s_thunderCount = 0;
	for(int i = 0; i < 3; ++i) {
		oldpe_load_custom_sound_wav(thunderNames[i], &s_thunderPcm[i], &s_thunderDesc[i]);
		if(s_thunderPcm[i] && s_thunderDesc[i].field_0) {
			++s_thunderCount;
		}
	}
	printf("[OldPE] Weather assets ready (rainVariants=%d, thunderVariants=%d)\n",
		s_rainVariantCount, s_thunderCount);
}

void oldpe_weather_reset() {
	s_targetRaining = false;
	s_targetThundering = false;
	s_prevRainLevel = 0.0f;
	s_rainLevel = 0.0f;
	s_prevThunderLevel = 0.0f;
	s_thunderLevel = 0.0f;
	s_prevFlash = 0.0f;
	s_flash = 0.0f;
	s_precipCached = false;
	s_curOutdoorRainGain = 0.0f;
	s_curIndoorRainGain = 0.0f;
	s_nextOutRainTicks = 0;
	s_nextInRainTicks = 0;
	s_ambientThunderCooldown = 240;
	for(int i = 0; i < MAX_BOLTS; ++i) {
		s_bolts[i].active = false;
	}
	for(int i = 0; i < MAX_PENDING_THUNDER; ++i) {
		s_pendingThunder[i].active = false;
	}
	for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
		s_telegraphs[i].active = false;
	}
	for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
		s_shockwaves[i].active = false;
	}
	for(int i = 0; i < MAX_SPLASHES; ++i) {
		s_splashes[i].active = false;
	}
	s_prevNetherMode = false;
	oldpe_sound_weather_stop_all_rain();
}

void oldpe_weather_set_server_state(bool isRaining, bool isThundering, bool isNether) {
	if(isNether) {
		// Clear Overworld weather targets only; permanent Nether Blood Rain audio & splashes
		// and active Nether Boss crimson lightning/effects must NOT be wiped by periodic SetTimePacket!
		s_targetRaining = false;
		s_targetThundering = false;
		s_prevRainLevel = 0.0f;
		s_rainLevel = 0.0f;
		s_prevThunderLevel = 0.0f;
		s_thunderLevel = 0.0f;
		s_prevFlash = 0.0f;
		s_flash = 0.0f;
		return;
	}
	s_targetRaining = isRaining;
	s_targetThundering = isRaining && isThundering;
}

static void spawnLightningInternal(int32_t x, int32_t y, int32_t z, int32_t seed, Minecraft* mc, bool crimson) {
	if(!crimson && g_oldpeNetherAtmosphere) return;

	// Pick free or oldest bolt slot
	int slot = 0;
	int oldest = -1;
	for(int i = 0; i < MAX_BOLTS; ++i) {
		if(!s_bolts[i].active) {
			slot = i;
			break;
		}
		if(s_bolts[i].age > oldest) {
			oldest = s_bolts[i].age;
			slot = i;
		}
	}
	s_bolts[slot].active = true;
	s_bolts[slot].crimson = crimson;
	s_bolts[slot].x = (float)x;
	s_bolts[slot].y = (float)y;
	s_bolts[slot].z = (float)z;
	s_bolts[slot].seed = (uint32_t)(seed ? seed : nextRand());
	s_bolts[slot].age = 0;
	s_bolts[slot].maxAge = crimson ? 12 : 8;

	if(crimson && mc && mc->level) {
		// Burst of lava & flame sparks at the crimson lightning strike ground point
		for(int p = 0; p < 12; ++p) {
			float ang = nextRandFloat() * 6.283185f;
			float spd = 0.10f + nextRandFloat() * 0.24f;
			mc->level->addParticle((p & 1) ? PT_LAVA : PT_FLAME,
				(float)x + 0.5f, (float)y + 0.3f, (float)z + 0.5f,
				cosf(ang) * spd, 0.14f + nextRandFloat() * 0.22f, sinf(ang) * spd, 0);
		}
	} else {
		// Trigger bright Overworld lightning flash & reset distant ambient thunder timer
		s_flash = 1.0f;
		s_prevFlash = 1.0f;
		s_ambientThunderCooldown = 280 + (int)(nextRand() % 220u);
	}

	// Queue official thunder rumble with realistic distance-based delay, pitch & spatial direction
	float dist = 24.0f;
	float relX = 0.0f, relZ = 0.0f;
	if(mc && mc->player) {
		float dx = ((float)x + 0.5f) - mc->player->posX;
		float dy = (float)y - mc->player->posY;
		float dz = ((float)z + 0.5f) - mc->player->posZ;
		dist = sqrtf(dx * dx + dy * dy + dz * dz);
		float horiz = sqrtf(dx * dx + dz * dz);
		if(horiz > 0.5f) {
#ifdef OLDPE_ANDROID
			// On Android/VR, SoundSystemAL::setListenerAngle updates AL_ORIENTATION in world space every frame.
			float nx = dx / horiz, nz = dz / horiz;
			relX = nx * 3.0f;
			relZ = nz * 3.0f;
#else
			// On Web, OpenAL listener stays fixed facing +X with up +Y (+Z = right)
			float yawRad = mc->player->yaw * (3.14159265f / 180.0f);
			float fwdX = -sinf(yawRad), fwdZ = cosf(yawRad);
			float rightX = -fwdZ, rightZ = fwdX;
			float nx = dx / horiz, nz = dz / horiz;
			relX = (nx * fwdX + nz * fwdZ) * 3.0f;
			relZ = (nx * rightX + nz * rightZ) * 3.0f;
#endif
		}
	}
	int delayTicks = crimson ? 1 : (int)(dist * 0.18f);
	if(delayTicks < 1) delayTicks = 1;
	if(delayTicks > 14) delayTicks = 14;

	float gain = 1.0f - (dist / 120.0f);
	if(gain < 0.34f) gain = 0.34f;
	if(gain > 1.0f) gain = 1.0f;
	if(crimson) gain *= 0.78f;

	// Close strikes sound punchier; Boss crimson lightning sounds deeper & more ominous
	float distFactor = dist / 80.0f;
	if(distFactor > 1.0f) distFactor = 1.0f;
	float pitch = (0.94f - distFactor * 0.14f) + nextRandFloat() * 0.14f;
	if(crimson) pitch *= 0.78f;

	for(int i = 0; i < MAX_PENDING_THUNDER; ++i) {
		if(!s_pendingThunder[i].active) {
			s_pendingThunder[i].active = true;
			s_pendingThunder[i].ticksLeft = delayTicks;
			s_pendingThunder[i].gain = gain;
			s_pendingThunder[i].pitch = pitch;
			s_pendingThunder[i].variant = pickNextThunderVariant();
			s_pendingThunder[i].posX = relX;
			s_pendingThunder[i].posY = 1.5f;
			s_pendingThunder[i].posZ = relZ;
			break;
		}
	}
}

void oldpe_weather_spawn_lightning(int32_t x, int32_t y, int32_t z, int32_t seed, Minecraft* mc) {
	spawnLightningInternal(x, y, z, seed, mc, false);
}

void oldpe_weather_spawn_crimson_lightning(int32_t x, int32_t y, int32_t z, int32_t seed, Minecraft* mc) {
	spawnLightningInternal(x, y, z, seed, mc, true);
}

void oldpe_weather_spawn_boss_telegraph(int32_t x, int32_t y, int32_t z, int32_t durationTicks, Minecraft* mc) {
	int slot = 0;
	int oldest = -1;
	for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
		if(!s_telegraphs[i].active) {
			slot = i;
			break;
		}
		if(s_telegraphs[i].age > oldest) {
			oldest = s_telegraphs[i].age;
			slot = i;
		}
	}
	int maxAge = (durationTicks >= 8 && durationTicks <= 80) ? durationTicks : 24;
	s_telegraphs[slot].active = true;
	s_telegraphs[slot].x = (float)x;
	s_telegraphs[slot].y = (float)y;
	s_telegraphs[slot].z = (float)z;
	s_telegraphs[slot].radius = 2.5f;
	s_telegraphs[slot].age = 0;
	s_telegraphs[slot].maxAge = maxAge;

	if(mc && mc->level) {
		for(int p = 0; p < 6; ++p) {
			float ang = (float)p * 1.0472f;
			mc->level->addParticle(PT_FLAME,
				(float)x + 0.5f + cosf(ang) * 1.1f, (float)y + 0.15f, (float)z + 0.5f + sinf(ang) * 1.1f,
				0.0f, 0.08f, 0.0f, 0);
		}
	}
}

void oldpe_weather_spawn_boss_shockwave(int32_t x, int32_t y, int32_t z, int32_t radiusTenths, Minecraft* mc) {
	int slot = 0;
	int oldest = -1;
	for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
		if(!s_shockwaves[i].active) {
			slot = i;
			break;
		}
		if(s_shockwaves[i].age > oldest) {
			oldest = s_shockwaves[i].age;
			slot = i;
		}
	}
	float maxR = (radiusTenths >= 20 && radiusTenths <= 160) ? ((float)radiusTenths * 0.1f) : 7.5f;
	s_shockwaves[slot].active = true;
	s_shockwaves[slot].x = (float)x;
	s_shockwaves[slot].y = (float)y;
	s_shockwaves[slot].z = (float)z;
	s_shockwaves[slot].maxRadius = maxR;
	s_shockwaves[slot].age = 0;
	s_shockwaves[slot].maxAge = 14;

	if(mc && mc->level) {
		mc->level->playSound((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f, "random.explode", 1.15f, 0.72f);
		for(int p = 0; p < 24; ++p) {
			float ang = (float)p * (6.2831853f / 24.0f);
			float spd = 0.25f + nextRandFloat() * 0.30f;
			ParticleType pt = (p % 3 == 0) ? PT_LAVA : ((p % 3 == 1) ? PT_FLAME : PT_SMOKE);
			mc->level->addParticle(pt,
				(float)x + 0.5f + cosf(ang) * 1.0f, (float)y + 0.3f, (float)z + 0.5f + sinf(ang) * 1.0f,
				cosf(ang) * spd, 0.12f + nextRandFloat() * 0.18f, sinf(ang) * spd, 0);
		}
	}
}

void oldpe_weather_spawn_bloodfruit_drop(int32_t x, int32_t y, int32_t z, Minecraft* mc) {
	if(!mc || !mc->level) return;
	mc->level->playSound((float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f, "random.pop", 0.9f, 1.35f);
	for(int p = 0; p < 10; ++p) {
		float ang = (float)p * (6.2831853f / 10.0f);
		float spd = 0.06f + nextRandFloat() * 0.10f;
		mc->level->addParticle((p & 1) ? PT_LAVA : PT_FLAME,
			(float)x + 0.5f, (float)y + 0.45f, (float)z + 0.5f,
			cosf(ang) * spd, 0.12f + nextRandFloat() * 0.14f, sinf(ang) * spd, 0);
	}
}

float oldpe_weather_get_rain_level(float partialTick) {
	if(g_oldpeNetherAtmosphere) return 0.0f;
	return s_prevRainLevel + (s_rainLevel - s_prevRainLevel) * partialTick;
}

float oldpe_weather_get_thunder_level(float partialTick) {
	if(g_oldpeNetherAtmosphere) return 0.0f;
	return s_prevThunderLevel + (s_thunderLevel - s_prevThunderLevel) * partialTick;
}

float oldpe_weather_get_lightning_flash(float partialTick) {
	if(g_oldpeNetherAtmosphere) return 0.0f;
	float f = s_prevFlash + (s_flash - s_prevFlash) * partialTick;
	return f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
}

void oldpe_weather_tick(Minecraft* mc) {
	++s_weatherTicks;

	if(!mc || !mc->level) {
		s_prevRainLevel = s_rainLevel = 0.0f;
		s_prevThunderLevel = s_thunderLevel = 0.0f;
		s_prevFlash = s_flash = 0.0f;
		s_prevNetherMode = false;
		if(s_curOutdoorRainGain > 0.0f || s_curIndoorRainGain > 0.0f) {
			s_curOutdoorRainGain = 0.0f;
			s_curIndoorRainGain = 0.0f;
			oldpe_sound_weather_stop_all_rain();
		}
		return;
	}

	bool isNether = g_oldpeNetherAtmosphere;
	if(isNether != s_prevNetherMode) {
		s_prevNetherMode = isNether;
		for(int i = 0; i < MAX_SPLASHES; ++i) {
			s_splashes[i].active = false;
		}
		for(int i = 0; i < MAX_BOLTS; ++i) {
			s_bolts[i].active = false;
		}
		for(int i = 0; i < MAX_PENDING_THUNDER; ++i) {
			s_pendingThunder[i].active = false;
		}
		for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
			s_telegraphs[i].active = false;
		}
		for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
			s_shockwaves[i].active = false;
		}
		s_prevFlash = s_flash = 0.0f;
	}

	if(!s_weatherRainUploaded && s_rainVariantCount > 0) {
		bool allOk = true;
		for(int i = 0; i < s_rainVariantCount; ++i) {
			if(!oldpe_sound_weather_upload_rain(i, &s_rainOutDesc[i], &s_rainInDesc[i])) {
				allOk = false;
			}
		}
		if(allOk) {
			s_weatherRainUploaded = true;
		}
	}

	float masterVol = mc->options.soundVolume;

	if(isNether) {
		// Nether has permanent Blood Rain (no Overworld weather cycle; Boss crimson lightning still ticks below)
		s_prevRainLevel = s_rainLevel = 0.0f;
		s_prevThunderLevel = s_thunderLevel = 0.0f;
		s_prevFlash = s_flash = 0.0f;
	} else {
		s_prevRainLevel = s_rainLevel;
		s_prevThunderLevel = s_thunderLevel;
		s_prevFlash = s_flash;

		// Smooth 4-second weather ramp
		const float rainStep = 0.012f;
		if(s_targetRaining) {
			s_rainLevel += rainStep;
			if(s_rainLevel > 1.0f) s_rainLevel = 1.0f;
		} else {
			s_rainLevel -= rainStep;
			if(s_rainLevel < 0.0f) s_rainLevel = 0.0f;
		}

		if(s_targetThundering) {
			s_thunderLevel += rainStep;
			if(s_thunderLevel > 1.0f) s_thunderLevel = 1.0f;
		} else {
			s_thunderLevel -= rainStep;
			if(s_thunderLevel < 0.0f) s_thunderLevel = 0.0f;
		}

		if(s_flash > 0.0f) {
			s_flash -= 0.16f;
			if(s_flash < 0.0f) s_flash = 0.0f;
		}

		// Occasional distant rolling thunder ambience during active thunderstorms
		if(s_thunderLevel > 0.65f && masterVol > 0.01f && s_thunderCount > 0) {
			if(--s_ambientThunderCooldown <= 0) {
				s_ambientThunderCooldown = 320 + (int)(nextRand() % 240u); // 16-28s between ambient rolls
				int v = pickNextThunderVariant();
				for(int tries = 0; tries < 3; ++tries) {
					int idx = (v + tries) % 3;
					if(s_thunderPcm[idx] && s_thunderDesc[idx].field_0) {
						float ang = nextRandFloat() * 6.283185f;
						oldpe_sound_weather_play_thunder(idx, &s_thunderDesc[idx],
							(0.24f + nextRandFloat() * 0.14f) * masterVol * s_thunderLevel,
							0.74f + nextRandFloat() * 0.12f,
							cosf(ang) * 4.0f, 2.0f, sinf(ang) * 4.0f);
						break;
					}
				}
			}
		} else {
			if(s_ambientThunderCooldown < 120) s_ambientThunderCooldown = 160;
		}
	}

	// Update active lightning bolts (Overworld storm + Nether Boss crimson lightning)
	for(int i = 0; i < MAX_BOLTS; ++i) {
		if(s_bolts[i].active) {
			++s_bolts[i].age;
			if(s_bolts[i].age >= s_bolts[i].maxAge) {
				s_bolts[i].active = false;
			}
		}
	}

	// Update Boss ground telegraphs & shockwave rings
	for(int i = 0; i < MAX_TELEGRAPHS; ++i) {
		if(s_telegraphs[i].active) {
			++s_telegraphs[i].age;
			if((s_telegraphs[i].age & 3) == 0 && mc->level) {
				float ang = nextRandFloat() * 6.283185f;
				float rr = nextRandFloat() * (s_telegraphs[i].radius * 0.65f);
				mc->level->addParticle(PT_FLAME,
					s_telegraphs[i].x + 0.5f + cosf(ang) * rr,
					s_telegraphs[i].y + 0.12f,
					s_telegraphs[i].z + 0.5f + sinf(ang) * rr,
					0.0f, 0.09f, 0.0f, 0);
			}
			if(s_telegraphs[i].age >= s_telegraphs[i].maxAge) {
				s_telegraphs[i].active = false;
			}
		}
	}
	for(int i = 0; i < MAX_SHOCKWAVES; ++i) {
		if(s_shockwaves[i].active) {
			++s_shockwaves[i].age;
			if(s_shockwaves[i].age >= s_shockwaves[i].maxAge) {
				s_shockwaves[i].active = false;
			}
		}
	}

	// Fire delayed official thunder audio (Overworld storms + Nether Boss crimson lightning)
	for(int i = 0; i < MAX_PENDING_THUNDER; ++i) {
		if(s_pendingThunder[i].active) {
			if(--s_pendingThunder[i].ticksLeft <= 0) {
				s_pendingThunder[i].active = false;
				if(masterVol > 0.01f && s_thunderCount > 0) {
					int v = s_pendingThunder[i].variant;
					for(int tries = 0; tries < 3; ++tries) {
						int idx = (v + tries) % 3;
						if(s_thunderPcm[idx] && s_thunderDesc[idx].field_0) {
							oldpe_sound_weather_play_thunder(idx, &s_thunderDesc[idx],
								s_pendingThunder[i].gain * masterVol * 0.95f,
								s_pendingThunder[i].pitch,
								s_pendingThunder[i].posX,
								s_pendingThunder[i].posY,
								s_pendingThunder[i].posZ);
							break;
						}
					}
				}
			}
		}
	}

	// Update pooled rain / blood-rain splash drops
	for(int i = 0; i < MAX_SPLASHES; ++i) {
		SplashDrop& d = s_splashes[i];
		if(!d.active) continue;
		d.px = d.x;
		d.py = d.y;
		d.pz = d.z;
		d.x += d.vx;
		d.y += d.vy;
		d.z += d.vz;
		d.vy -= 0.022f;
		if(++d.age >= d.maxAge) {
			d.active = false;
		}
	}

	Mob* ve = mc->viewEntity ? mc->viewEntity : (Mob*)mc->player;
	Level* level = mc->level;
	if(!ve) return;

	int32_t px = Mth::floor(ve->posX);
	int32_t py = Mth::floor(ve->posY);
	int32_t pz = Mth::floor(ve->posZ);

	float activeRain = isNether ? 1.0f : s_rainLevel;

	// Spawn rain / blood-rain ground splashes & steam on lava/fire nearby
	if(activeRain > 0.15f) {
		int spawnTries = (int)(activeRain * (mc->options.graphics ? (isNether ? 4.0f : 9.0f) : (isNether ? 3.0f : 5.0f)));
		for(int i = 0; i < spawnTries; ++i) {
			int32_t rx = px + (int32_t)(nextRand() % 19u) - 9;
			int32_t rz = pz + (int32_t)(nextRand() % 19u) - 9;
			if(!isNether && getPrecipAt(level, rx, rz) != 1) continue;
			int32_t topY = getPrecipitationHeight(level, rx, rz);
			if(topY <= 0 || topY > 127) continue;
			if(abs(topY - py) > 12) continue;

			int32_t tileBelow = level->getTile(rx, topY - 1, rz);
			if(tileBelow <= 0) continue;
			float sx = (float)rx + nextRandFloat();
			float sy = (float)topY + 0.04f;
			float sz = (float)rz + nextRandFloat();
			if(tileBelow == 10 || tileBelow == 11 || tileBelow == 51) {
				// Rain or blood rain hitting lava/fire produces steam smoke
				level->addParticle(PT_SMOKE, sx, sy, sz, 0.0f, 0.05f, 0.0f, 0);
			} else {
				spawnSplashDrop(sx, sy, sz);
			}
		}
	}

	// Compute target outdoor & indoor-muffled rain volume
	// (silent in Overworld snow biomes, deserts, and deep underground caves; permanent deeper rain in Nether)
	float targetOutdoorGain = 0.0f;
	float targetIndoorGain = 0.0f;
	if(activeRain > 0.01f && masterVol > 0.01f && s_rainVariantCount > 0) {
		float eyeY = (ve == (Mob*)mc->player) ? ve->posY : (ve->posY + 1.5f);
		int rainCols = 0;
		int exposedCols = 0;
		for(int dx = -4; dx <= 4; dx += 2) {
			for(int dz = -4; dz <= 4; dz += 2) {
				int32_t sx = px + dx;
				int32_t sz = pz + dz;
				if(isNether || getPrecipAt(level, sx, sz) == 1) {
					++rainCols;
					int32_t hm = getPrecipitationHeight(level, sx, sz);
					if((float)hm <= eyeY + 0.4f) {
						++exposedCols;
					}
				}
			}
		}
		if(rainCols > 0) {
			float biomeFactor = (float)rainCols / 25.0f;
			float playerHm = (float)getPrecipitationHeight(level, px, pz);
			float thunderBoost = isNether ? 1.0f : (1.0f + s_thunderLevel * 0.25f);
			float gainScale = isNether ? 0.13f : 0.22f;
			float baseVol = activeRain * biomeFactor * thunderBoost * masterVol * gainScale;

			if(playerHm <= eyeY + 0.4f) {
				targetOutdoorGain = baseVol;
				targetIndoorGain = 0.0f;
			} else {
				float depth = playerHm - eyeY;
				if(depth <= 18.0f) {
					float openRatio = (float)exposedCols / (float)rainCols;
					float depthFade = (depth > 6.0f) ? ((18.0f - depth) / 12.0f) : 1.0f;
					targetIndoorGain = baseVol * (0.48f + (1.0f - openRatio) * 0.16f) * depthFade;
					targetOutdoorGain = baseVol * (openRatio * 0.34f) * depthFade;
				}
			}
		}
	}

	// Smooth gain ramp so stepping indoors/outdoors never pops
	float prevOutGain = s_curOutdoorRainGain;
	float prevInGain = s_curIndoorRainGain;
	s_curOutdoorRainGain += (targetOutdoorGain - s_curOutdoorRainGain) * 0.18f;
	s_curIndoorRainGain += (targetIndoorGain - s_curIndoorRainGain) * 0.18f;
	if(s_curOutdoorRainGain < 0.002f && targetOutdoorGain <= 0.001f) s_curOutdoorRainGain = 0.0f;
	if(s_curIndoorRainGain < 0.002f && targetIndoorGain <= 0.001f) s_curIndoorRainGain = 0.0f;

	oldpe_sound_weather_update_rain_gains(s_curOutdoorRainGain, s_curIndoorRainGain);

	float pitchMul = isNether ? 0.82f : 1.0f;

	// Vanilla-style organic overlapping rain scheduler across all 4 official weather_rain1..4 clips
	if(s_curOutdoorRainGain > 0.003f && s_rainVariantCount > 0) {
		if(prevOutGain <= 0.003f) {
			s_nextOutRainTicks = 0;
		}
		if(--s_nextOutRainTicks <= 0) {
			int minInterval = (!isNether && s_thunderLevel > 0.4f) ? 9 : 11;
			int span = (!isNether && s_thunderLevel > 0.4f) ? 6 : 7;
			s_nextOutRainTicks = minInterval + (int)(nextRand() % (uint32_t)span);
			int v = pickNextRainVariant();
			float ang = nextRandFloat() * 6.283185f;
			float rad = 1.0f + nextRandFloat() * 1.3f;
			float pitch = (0.93f + nextRandFloat() * 0.14f) * pitchMul;
			float baseVar = 0.90f + nextRandFloat() * 0.20f;
			oldpe_sound_weather_play_rain_layer(v, false, s_curOutdoorRainGain, baseVar, pitch,
				cosf(ang) * rad, (nextRandFloat() - 0.3f) * 0.6f, sinf(ang) * rad);
		}
	} else {
		s_nextOutRainTicks = 0;
	}

	if(s_curIndoorRainGain > 0.003f && s_rainVariantCount > 0) {
		if(prevInGain <= 0.003f) {
			s_nextInRainTicks = 0;
		}
		if(--s_nextInRainTicks <= 0) {
			s_nextInRainTicks = 12 + (int)(nextRand() % 7u);
			int v = pickNextRainVariant();
			float ang = nextRandFloat() * 6.283185f;
			float rad = 0.8f + nextRandFloat() * 1.1f;
			float pitch = (0.78f + nextRandFloat() * 0.13f) * pitchMul;
			float baseVar = 0.92f + nextRandFloat() * 0.16f;
			oldpe_sound_weather_play_rain_layer(v, true, s_curIndoorRainGain, baseVar, pitch,
				cosf(ang) * rad, 1.5f, sinf(ang) * rad);
		}
	} else {
		s_nextInRainTicks = 0;
	}
}

void oldpe_weather_render(Minecraft* mc, float pt) {
	if(!mc || !mc->level) return;
	Mob* ve = mc->viewEntity ? mc->viewEntity : (Mob*)mc->player;
	if(!ve) return;

	bool isNether = g_oldpeNetherAtmosphere;
	float camX = ve->prevPosX + (ve->posX - ve->prevPosX) * pt;
	float camY = ve->prevPosY + (ve->posY - ve->prevPosY) * pt;
	float camZ = ve->prevPosZ + (ve->posZ - ve->prevPosZ) * pt;

	// Always draw active lightning bolts (Overworld storm + Nether Boss crimson lightning) & Boss AoE FX
	renderBossTelegraphs(camX, camY, camZ, pt);
	renderBossShockwaves(camX, camY, camZ, pt);
	renderLightningBolts(camX, camY, camZ, pt);

	float rainLevel = isNether ? 1.0f : oldpe_weather_get_rain_level(pt);
	if(rainLevel <= 0.01f) return;

	// Draw ground rain / blood-rain splashes
	renderSplashDrops(ve, camX, camY, camZ, pt, rainLevel);

	initRainTables();
	Level* level = mc->level;
	int32_t camIX = Mth::floor(camX);
	int32_t camIY = Mth::floor(camY);
	int32_t camIZ = Mth::floor(camZ);

	int32_t radius = mc->options.graphics ? 9 : 6;
	int32_t minX = camIX - radius;
	int32_t maxX = camIX + radius;
	int32_t minZ = camIZ - radius;
	int32_t maxZ = camIZ + radius;

	float timeAnim = (float)s_weatherTicks + pt;
	float thunderLevel = isNether ? 0.0f : oldpe_weather_get_thunder_level(pt);
	float flashBoost = isNether ? 0.0f : (oldpe_weather_get_lightning_flash(pt) * 0.38f);

	// Preserve MCPE's global GL state invariants (GL_BLEND=ON, GL_TEXTURE_2D=ON, GL_VERTEX_ARRAY=ON).
	glEnable(GL_BLEND);
	glEnable(GL_TEXTURE_2D);
	glEnableClientState(GL_VERTEX_ARRAY);
	BlendFunctionState blendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	DisableState disableCull(GL_CULL_FACE);
	EnableState enableFog(GL_FOG);
	glDepthMask(GL_FALSE);

	Tesselator& t = Tesselator::instance;

	// Pass 1: Overworld Rain (precip == 1) or Nether Permanent Blood Rain; Pass 2: Overworld Snow (precip == 2)
	int maxPass = isNether ? 1 : 2;
	for(int pass = 1; pass <= maxPass; ++pass) {
		bool started = false;
		const float invRadius = 1.0f / (float)(radius + 1);

		for(int32_t z = minZ; z <= maxZ; ++z) {
			if(z < 0 || z > 255) continue;
			int32_t rz = z - camIZ + 16;
			for(int32_t x = minX; x <= maxX; ++x) {
				if(x < 0 || x > 255) continue;
				if(!isNether && getPrecipAt(level, x, z) != (uint8_t)pass) continue;
				uint32_t h = hashCoord(x, z);
				// Thin out Nether blood rain columns (~45% skipped) for cleaner visibility
				if(isNether && (h % 9u) >= 5u) continue;

				int32_t topY = getPrecipitationHeight(level, x, z);
				int32_t yMin = camIY - radius;
				int32_t yMax = camIY + radius;
				if(yMin < topY) yMin = topY;
				if(yMax > 128) yMax = 128;
				if(yMin >= yMax) continue;

				if(!started) {
					started = true;
					if(isNether) {
						GLuint bloodTex = ensureBloodRainTexture(mc->texturesPtr);
						mc->texturesPtr->bind(bloodTex);
					} else {
						mc->texturesPtr->loadAndBindTexture(pass == 1 ? "environment/rain.png" : "environment/snow.png");
					}
					t.begin(0);
				}

				int32_t rx = x - camIX + 16;
				int32_t tIdx = (rz & 31) * 32 + (rx & 31);
				float ox = s_rainSizeX[tIdx];
				float oz = s_rainSizeZ[tIdx];

				int32_t lightY = (camIY > topY) ? camIY : topY;
				if(lightY > 127) lightY = 127;
				float br = level->getBrightness(x, lightY, z) + flashBoost;
				if(isNether) {
					if(br < 0.72f) br = 0.72f;
				} else {
					if(br < 0.24f) br = 0.24f;
				}
				if(br > 1.0f) br = 1.0f;

				float dx = (float)x + 0.5f - camX;
				float dz = (float)z + 0.5f - camZ;
				float dist = sqrtf(dx * dx + dz * dz);
				float distFrac = dist * invRadius;
				float alpha = ((1.0f - distFrac * distFrac) * 0.65f + 0.35f) * rainLevel;
				if(isNether && dist < 1.8f) {
					alpha *= (0.45f + 0.55f * (dist / 1.8f));
				}
				if(alpha <= 0.01f) continue;

				float cx = (float)x + 0.5f - camX;
				float cz = (float)z + 0.5f - camZ;
				float fy0 = (float)yMin - camY;
				float fy1 = (float)yMax - camY;

				if(pass == 1) {
					float phase = (float)(h & 31u) / 32.0f;
					float colSpeed = isNether
						? (0.082f + (float)((h >> 5) & 7u) * 0.006f)
						: ((0.115f + (float)((h >> 5) & 7u) * 0.008f) * (1.0f + thunderLevel * 0.18f));
					float scroll = fmodf(timeAnim * colSpeed + phase, 1.0f);
					float v0 = -(float)yMin * 0.25f - scroll;
					float v1 = -(float)yMax * 0.25f - scroll;
					float rainAlpha = alpha * (isNether ? 0.68f : (0.88f + thunderLevel * 0.10f));
					if(rainAlpha > 1.0f) rainAlpha = 1.0f;

					t.color(br, br, br, rainAlpha);
					t.vertexUV(cx - ox, fy0, cz - oz, 0.0f, v0);
					t.vertexUV(cx + ox, fy0, cz + oz, 1.0f, v0);
					t.vertexUV(cx + ox, fy1, cz + oz, 1.0f, v1);
					t.vertexUV(cx - ox, fy1, cz - oz, 0.0f, v1);
				} else {
					// Official 64x256 snow.png: gentle snowfall with per-column speed & soft horizontal sway
					float phase = (float)(h & 63u) / 64.0f;
					float snowSpeed = 0.016f + (float)((h >> 6) & 7u) * 0.0018f;
					float vScroll = fmodf(timeAnim * snowSpeed + phase, 1.0f);
					float driftDir = ((h >> 12) & 1u) ? 1.0f : -1.0f;
					float uDrift = sinf(timeAnim * 0.042f + phase * 6.28318f) * 0.20f * driftDir
						+ (float)((h >> 8) & 15u) * 0.0625f;
					float v0 = -(float)yMin * 0.25f - vScroll;
					float v1 = -(float)yMax * 0.25f - vScroll;

					t.color(br, br, br, alpha * 0.95f);
					t.vertexUV(cx - ox, fy0, cz - oz, uDrift, v0);
					t.vertexUV(cx + ox, fy0, cz + oz, uDrift + 1.0f, v0);
					t.vertexUV(cx + ox, fy1, cz + oz, uDrift + 1.0f, v1);
					t.vertexUV(cx - ox, fy1, cz - oz, uDrift, v1);
				}
			}
		}

		if(started) {
			t.draw(1);
		}
	}

	glDepthMask(GL_TRUE);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}
