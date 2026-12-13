// GameRenderer hooks for OldPE VR: per-eye camera/projection, full 6-part VR body IK (shoulder-to-hand
// arms with wrist roll, torso, walking/sneaking legs, armor overlays), held item rendering, and aiming laser.
#include "VrState.hpp"
#include "VrVoice.hpp"
#include "../../engine-patches/src/WebOverlayUI.hpp"
#include <emscripten.h>

#include <Minecraft.hpp>
#include <entity/LocalPlayer.hpp>
#include <entity/player/gamemode/GameMode.hpp>
#include <gui/Gui.hpp>
#include <inventory/Inventory.hpp>
#include <item/ArmorItem.hpp>
#include <item/Item.hpp>
#include <item/ItemInstance.hpp>
#include <level/Level.hpp>
#include <math/Mth.hpp>
#include <rendering/Font.hpp>
#include <rendering/GameRenderer.hpp>
#include <rendering/ItemInHandRenderer.hpp>
#include <rendering/Textures.hpp>
#include <rendering/TileRenderer.hpp>
#include <rendering/entity/ItemRenderer.hpp>
#include <rendering/states/DisableState.hpp>
#include <rendering/states/EnableClientState.hpp>
#include <rendering/states/EnableState.hpp>
#include <tile/Tile.hpp>
#include <tile/material/Material.hpp>
#include <util/Color4.hpp>
#include <unigl.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

VrRenderState g_vrRender;

bool oldpe_vr_eye_pass() {
	return g_vrRender.eyePass;
}

bool oldpe_vr_is_right_eye() {
	return g_vrRender.eyePass && g_vrRender.eye == 1;
}

static void loadProjection(float n, float f, bool multiply) {
	float m[16];
	int e = g_vrRender.eye;
	VrMath::projectionFov(m, g_vrRender.tanL[e], g_vrRender.tanR[e], g_vrRender.tanU[e], g_vrRender.tanD[e], n, f);
	if(multiply) glMultMatrixf(m);
	else glLoadMatrixf(m);
}

bool oldpe_vr_setup_camera(float zNear, float zFar) {
	if(!g_vrRender.eyePass) return false;
	glMatrixMode(GL_PROJECTION);
	loadProjection(zNear, zFar, false);
	glMatrixMode(GL_MODELVIEW);
	glLoadMatrixf(g_vrRender.view[g_vrRender.eye]);
	return true;
}

bool oldpe_vr_setup_cull_camera(float zNear, float zFar) {
	if(!g_vrRender.eyePass) return false;
	float m[16];
	VrMath::projectionFov(m, g_vrRender.cullTanL, g_vrRender.cullTanR, g_vrRender.cullTanU, g_vrRender.cullTanD, zNear, zFar);
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(m);
	glMatrixMode(GL_MODELVIEW);
	glLoadMatrixf(g_vrRender.cullView);
	return true;
}

bool oldpe_vr_load_projection(float zNear, float zFar) {
	if(!g_vrRender.eyePass) return false;
	loadProjection(zNear, zFar, true);
	return true;
}

bool oldpe_vr_apply_viewport() {
	if(!g_vrRender.eyePass) return false;
	glViewport(0, 0, g_vrRender.vpW, g_vrRender.vpH);
	return true;
}

// ---- textured cuboid using the 64x32 player/armor skin layout ----
struct SkinBox {
	int u, v;      // texture origin
	int w, h, d;   // pixel size (h is the long axis along Y; +hy = top/shoulder/hip, -hy = bottom/hand/foot)
	bool mirror;
};

static void quad(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2, float z2, float x3, float y3, float z3,
				 float u0, float v0, float u1, float v1) {
	glTexCoord2f(u0, v0);
	glVertex3f(x0, y0, z0);
	glTexCoord2f(u1, v0);
	glVertex3f(x1, y1, z1);
	glTexCoord2f(u1, v1);
	glVertex3f(x2, y2, z2);
	glTexCoord2f(u0, v1);
	glVertex3f(x3, y3, z3);
}

static void drawSkinBox(const SkinBox& b, float hx, float hy, float hz) {
	const float tw = 64.0f, th = 32.0f;
	auto U = [&](int px) { return px / tw; };
	auto V = [&](int py) { return py / th; };
	int u = b.u, v = b.v, w = b.w, h = b.h, d = b.d;
	auto mu0 = [&](float a, float c) { return b.mirror ? c : a; };
	auto mu1 = [&](float a, float c) { return b.mirror ? a : c; };
	glBegin(GL_QUADS);
	// top (y+)
	quad(-hx, hy, -hz, hx, hy, -hz, hx, hy, hz, -hx, hy, hz, mu0(U(u + d), U(u + d + w)), V(v), mu1(U(u + d), U(u + d + w)), V(v + d));
	// bottom (y-)
	quad(-hx, -hy, hz, hx, -hy, hz, hx, -hy, -hz, -hx, -hy, -hz, mu0(U(u + d + w), U(u + d + w + w)), V(v), mu1(U(u + d + w), U(u + d + w + w)), V(v + d));
	// front (z-)
	quad(-hx, hy, -hz, hx, hy, -hz, hx, -hy, -hz, -hx, -hy, -hz, mu0(U(u + d), U(u + d + w)), V(v + d), mu1(U(u + d), U(u + d + w)), V(v + d + h));
	// back (z+)
	quad(hx, hy, hz, -hx, hy, hz, -hx, -hy, hz, hx, -hy, hz, mu0(U(u + d + w + d), U(u + d + w + d + w)), V(v + d), mu1(U(u + d + w + d), U(u + d + w + d + w)), V(v + d + h));
	// right (x-)
	quad(-hx, hy, hz, -hx, hy, -hz, -hx, -hy, -hz, -hx, -hy, hz,
		 b.mirror ? U(u + d + w + d) : U(u), V(v + d), b.mirror ? U(u + d + w) : U(u + d), V(v + d + h));
	// left (x+)
	quad(hx, hy, -hz, hx, hy, hz, hx, -hy, hz, hx, -hy, -hz,
		 b.mirror ? U(u + d) : U(u + d + w), V(v + d), b.mirror ? U(u) : U(u + d + w + d), V(v + d + h));
	glEnd();
}

static VrMath::V3 cross3(VrMath::V3 a, VrMath::V3 b) {
	return VrMath::v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

// Builds a column-major transform placing a skin box with its +hy top at `shoulder` and -hy bottom at `hand`,
// rolling around the arm axis using `upHint` (controller +Y) so wrist twists map naturally onto the pixel arm.
static void buildArmIKMatrix(float* m, VrMath::V3 shoulder, VrMath::V3 hand, VrMath::V3 upHint, float* outHalfLen) {
	using namespace VrMath;
	V3 shToHand = sub(hand, shoulder);
	float dist = len(shToHand);
	if(dist < 0.22f) dist = 0.22f;
	if(dist > 0.80f) {
		shToHand = mul(shToHand, 0.80f / dist);
		dist = 0.80f;
	}
	V3 yAxis = mul(norm(shToHand), -1.0f); // +Y points from hand back to shoulder
	// Controller +Y points roughly out of the back of the hand -> maps to skin -Z ("front" face of arm)
	V3 negZ = sub(upHint, mul(yAxis, dot(upHint, yAxis)));
	if(len(negZ) < 1e-3f) negZ = v3(0.0f, 0.0f, -1.0f);
	V3 zAxis = mul(norm(negZ), -1.0f);
	V3 xAxis = norm(cross3(yAxis, zAxis));
	zAxis = cross3(xAxis, yAxis);

	V3 center = sub(shoulder, mul(yAxis, dist * 0.5f));
	*outHalfLen = dist * 0.5f + 0.025f;
	m[0] = xAxis.x; m[1] = xAxis.y; m[2] = xAxis.z; m[3] = 0.0f;
	m[4] = yAxis.x; m[5] = yAxis.y; m[6] = yAxis.z; m[7] = 0.0f;
	m[8] = zAxis.x; m[9] = zAxis.y; m[10] = zAxis.z; m[11] = 0.0f;
	m[12] = center.x; m[13] = center.y; m[14] = center.z; m[15] = 1.0f;
}

static const char* armorTexFor(LocalPlayer* p, int slot) {
	static const char* kArmorTex[] = {
		"armor/cloth_1.png", "armor/cloth_2.png",
		"armor/chain_1.png", "armor/chain_2.png",
		"armor/iron_1.png", "armor/iron_2.png",
		"armor/diamond_1.png", "armor/diamond_2.png",
		"armor/gold_1.png", "armor/gold_2.png"
	};
	ItemInstance* it = p->getArmor(slot);
	if(!ItemInstance::isArmorItem(it) || !it->itemClass) return nullptr;
	int mat = ((ArmorItem*)it->itemClass)->field_50;
	if(mat < 0 || mat > 4) return nullptr;
	return kArmorTex[2 * mat + (slot == 2 ? 1 : 0)];
}

static float worldBrightness(Minecraft* mc, float pt) {
	if(!mc->player) return 1.0f;
	float b = mc->player->getBrightness(pt);
	if(b < 0.18f) b = 0.18f;
	if(b > 1.0f) b = 1.0f;
	return b;
}

// Level-horizon billboard facing `viewer` from `anchor`, scaled into MC GUI pixel space (+X right, +Y down).
static void loadWristBillboard(VrMath::V3 anchor, VrMath::V3 viewer, float pxScale) {
	using namespace VrMath;
	V3 zAxis = norm(sub(viewer, anchor)); // +Z points from HUD toward player's eyes
	V3 upRef = (std::fabs(zAxis.y) < 0.94f) ? v3(0.0f, 1.0f, 0.0f) : v3(0.0f, 0.0f, -1.0f);
	V3 xAxis = norm(cross3(upRef, zAxis));
	V3 yAxis = cross3(zAxis, xAxis);
	float m[16] = {
		xAxis.x, xAxis.y, xAxis.z, 0.0f,
		yAxis.x, yAxis.y, yAxis.z, 0.0f,
		zAxis.x, zAxis.y, zAxis.z, 0.0f,
		anchor.x, anchor.y, anchor.z, 1.0f
	};
	glMultMatrixf(m);
	glScalef(pxScale, -pxScale, pxScale);
}

static void drawIcon256(float x, float y, float u, float v, float w, float h) {
	const float inv = 1.0f / 256.0f;
	float u0 = u * inv, v0 = v * inv;
	float u1 = (u + w) * inv, v1 = (v + h) * inv;
	glBegin(GL_QUADS);
	glTexCoord2f(u0, v0); glVertex3f(x, y, 0.0f);
	glTexCoord2f(u1, v0); glVertex3f(x + w, y, 0.0f);
	glTexCoord2f(u1, v1); glVertex3f(x + w, y + h, 0.0f);
	glTexCoord2f(u0, v1); glVertex3f(x, y + h, 0.0f);
	glEnd();
}

static void drawPixelRectOutline(float x, float y, float w, float h, float t, float r, float g, float b, float a) {
	glDisable(GL_TEXTURE_2D);
	glColor4f(r, g, b, a);
	glBegin(GL_QUADS);
	// top
	glVertex3f(x, y, 0.0f); glVertex3f(x + w, y, 0.0f); glVertex3f(x + w, y + t, 0.0f); glVertex3f(x, y + t, 0.0f);
	// bottom
	glVertex3f(x, y + h - t, 0.0f); glVertex3f(x + w, y + h - t, 0.0f); glVertex3f(x + w, y + h, 0.0f); glVertex3f(x, y + h, 0.0f);
	// left
	glVertex3f(x, y + t, 0.0f); glVertex3f(x + t, y + t, 0.0f); glVertex3f(x + t, y + h - t, 0.0f); glVertex3f(x, y + h - t, 0.0f);
	// right
	glVertex3f(x + w - t, y + t, 0.0f); glVertex3f(x + w, y + t, 0.0f); glVertex3f(x + w, y + h - t, 0.0f); glVertex3f(x + w - t, y + h - t, 0.0f);
	glEnd();
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glEnable(GL_TEXTURE_2D);
}

static void wrapUtf8Lines(Font* font, const std::string& full, int32_t maxW, std::vector<std::string>& out) {
	bool_t hasUni = font->containsUnicodeChar(full);
	std::string cur;
	int32_t curW = 0;
	size_t idx = 0;
	while(idx < full.size()) {
		unsigned char c0 = (unsigned char)full[idx];
		size_t step = 1;
		int32_t cp = c0;
		if(c0 >= 0xF0 && idx + 3 < full.size()) {
			step = 4;
			cp = ((c0 & 0x07) << 18) | (((unsigned char)full[idx + 1] & 0x3F) << 12) | (((unsigned char)full[idx + 2] & 0x3F) << 6) | ((unsigned char)full[idx + 3] & 0x3F);
		} else if(c0 >= 0xE0 && idx + 2 < full.size()) {
			step = 3;
			cp = ((c0 & 0x0F) << 12) | (((unsigned char)full[idx + 1] & 0x3F) << 6) | ((unsigned char)full[idx + 2] & 0x3F);
		} else if(c0 >= 0xC0 && idx + 1 < full.size()) {
			step = 2;
			cp = ((c0 & 0x1F) << 6) | ((unsigned char)full[idx + 1] & 0x3F);
		}
		if(cp == '\n') {
			out.push_back(cur);
			cur.clear();
			curW = 0;
			idx += step;
			continue;
		}
		int32_t cw = font->charWidth(cp, hasUni);
		if(!cur.empty() && curW + cw > maxW) {
			out.push_back(cur);
			cur.clear();
			curW = 0;
		}
		cur.append(full, idx, step);
		curW += cw;
		idx += step;
	}
	if(!cur.empty() || out.empty()) out.push_back(cur);
}

static void renderVrCrosshair(int eye) {
	if(!g_vrRender.showCrosshair) return;
	using namespace VrMath;
	float dist = g_vrRender.crosshairDist;
	V3 cPos = add(g_vrRender.headPos, mul(g_vrRender.headFwd, dist));
	float m[16];
	fromQT(m, g_vrRender.headQuat, cPos);
	float s = dist * 0.014f;

	glLoadMatrixf(g_vrRender.view[eye]);
	glMultMatrixf(m);
	glScalef(s, s, s);

	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_TEXTURE_2D);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_CULL_FACE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	float arm = g_vrRender.crosshairHit ? 1.05f : 0.92f;
	float th = 0.16f;
	float pad = 0.11f;
	glBegin(GL_QUADS);
	// Subtle dark outline so the crosshair stays crisp over bright sky & snow
	glColor4f(0.0f, 0.0f, 0.0f, 0.68f);
	glVertex3f(-arm - pad, -th - pad, 0.0f);
	glVertex3f( arm + pad, -th - pad, 0.0f);
	glVertex3f( arm + pad,  th + pad, 0.0f);
	glVertex3f(-arm - pad,  th + pad, 0.0f);
	glVertex3f(-th - pad, -arm - pad, 0.0f);
	glVertex3f( th + pad, -arm - pad, 0.0f);
	glVertex3f( th + pad,  arm + pad, 0.0f);
	glVertex3f(-th - pad,  arm + pad, 0.0f);
	// Crisp classic white Minecraft cross (slight bright highlight when targeting a block/mob)
	if(g_vrRender.crosshairHit) glColor4f(1.0f, 1.0f, 1.0f, 0.96f);
	else glColor4f(0.95f, 0.95f, 0.95f, 0.85f);
	glVertex3f(-arm, -th, 0.0f);
	glVertex3f( arm, -th, 0.0f);
	glVertex3f( arm,  th, 0.0f);
	glVertex3f(-arm,  th, 0.0f);
	glVertex3f(-th, -arm, 0.0f);
	glVertex3f( th, -arm, 0.0f);
	glVertex3f( th,  arm, 0.0f);
	glVertex3f(-th,  arm, 0.0f);
	glEnd();

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
}

// Left-hand pure-transparent 3D HUD: live chat messages (zero gray background!) + compact borderless hotbar.
static void renderLeftHandHud(Minecraft* mc, int eye) {
	if(!g_vrRender.inGameHud || !g_vrRender.handActive[0] || !mc || !mc->player || !mc->font) return;
	using namespace VrMath;
	V3 anchor = add(g_vrRender.handPos[0], v3(0.0f, 0.088f, 0.0f));

	glLoadMatrixf(g_vrRender.view[eye]);
	loadWristBillboard(anchor, g_vrRender.headPos, 0.00142f);

	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_CULL_FACE);
	glDisable(GL_ALPHA_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

	// 1. Borderless Hotbar icons right along the left wrist (no opaque/gray slab!)
	Inventory* inv = mc->player->inventory;
	int numSlots = mc->gui.getNumSlots() - 1;
	if(numSlots < 1) numSlots = 1;
	if(numSlots > 9) numSlots = 9;
	float slotStep = 19.0f;
	float barW = numSlots * slotStep;
	float startX = -barW * 0.5f;
	float barY = -2.0f;
	if(inv) {
		int selSlot = inv->selectedSlot;
		for(int s = 0; s < numSlots; ++s) {
			float sx = startX + s * slotStep;
			int invIdx = mc->player->abilities.instabuild ? (s + 9) : s;
			ItemInstance* it = inv->getItem(invIdx);
			if(it && !it->isNull() && it->itemClass && it->count > 0) {
				int anim = it->itemClass->field_10 ? it->itemClass->getAnimationFrameFor(mc->player) : 0;
				ItemRenderer::renderGuiItemNew(mc->texturesPtr, it, anim, sx + 1.5f, barY + 1.0f, 1.0f, 1.0f, 1.0f);
				if(!mc->player->abilities.instabuild && it->isDamaged()) {
					int32_t maxDmg = it->getMaxDamage();
					if(maxDmg > 0) {
						int32_t dmg = it->getDamageValue();
						if(dmg < 0) dmg = 0;
						else if(dmg > maxDmg) dmg = maxDmg;
						float frac = 1.0f - (float)dmg / (float)maxDmg;
						if(frac < 0.0f) frac = 0.0f;
						else if(frac > 1.0f) frac = 1.0f;
						float bx = sx + 2.5f;
						float by = barY + 14.5f;
						float bw = 13.0f;
						float fillW = std::floor(frac * bw + 0.5f);
						float gr = frac;
						float rr = 1.0f - frac;
						glDisable(GL_TEXTURE_2D);
						glBegin(GL_QUADS);
						glColor4f(0.0f, 0.0f, 0.0f, 0.95f);
						glVertex3f(bx, by, 0.0f); glVertex3f(bx + bw, by, 0.0f);
						glVertex3f(bx + bw, by + 2.0f, 0.0f); glVertex3f(bx, by + 2.0f, 0.0f);
						glColor4f(rr * 0.25f, 0.25f, 0.0f, 1.0f);
						glVertex3f(bx, by, 0.0f); glVertex3f(bx + bw - 1.0f, by, 0.0f);
						glVertex3f(bx + bw - 1.0f, by + 1.1f, 0.0f); glVertex3f(bx, by + 1.1f, 0.0f);
						if(fillW > 0.0f) {
							glColor4f(rr, gr, 0.0f, 1.0f);
							glVertex3f(bx, by, 0.0f); glVertex3f(bx + fillW, by, 0.0f);
							glVertex3f(bx + fillW, by + 1.1f, 0.0f); glVertex3f(bx, by + 1.1f, 0.0f);
						}
						glEnd();
						glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
						glEnable(GL_TEXTURE_2D);
					}
				}
				if(!mc->player->abilities.instabuild && it->count > 1) {
					char cntBuf[16];
					std::snprintf(cntBuf, sizeof(cntBuf), "%d", it->count);
					float cw = (float)mc->font->width(cntBuf);
					glPushMatrix();
					glTranslatef(sx + 17.5f - cw * 0.72f, barY + 11.0f, 0.0f);
					glScalef(0.72f, 0.72f, 1.0f);
					mc->font->drawShadow(cntBuf, 0.0f, 0.0f, 0xFFFFFFFFu);
					glPopMatrix();
				}
			}
			// Pure transparent crisp selection frame around active slot only (subtle corner dot for others)
			if(s == selSlot) {
				drawPixelRectOutline(sx - 0.5f, barY - 0.5f, 19.0f, 19.0f, 1.2f, 1.0f, 1.0f, 1.0f, 0.95f);
			} else {
				drawPixelRectOutline(sx + 0.5f, barY + 0.5f, 17.0f, 17.0f, 0.6f, 0.85f, 0.90f, 0.95f, 0.25f);
			}
		}
	}

	// 2. Active tip message & Jukebox Now Playing banner (pure transparent shadow text above hotbar)
	float chatBottomY = barY - 11.0f;
	std::string nowPlayingTxt;
	float npAlpha = 0.0f;
	if(WebOverlayUI::getNowPlaying(&nowPlayingTxt, &npAlpha)) {
		float hue = std::fmod((float)(emscripten_get_now() * 0.00045), 1.0f);
		float s = hue * 6.0f;
		int hi = (int)std::floor(s);
		float f = s - (float)hi;
		float q = 1.0f - f;
		float cr = 1.0f, cg = 1.0f, cb = 1.0f;
		switch(hi % 6) {
			case 0: cr = 1.0f; cg = 0.45f + 0.55f * f; cb = 0.45f; break;
			case 1: cr = 0.45f + 0.55f * q; cg = 1.0f; cb = 0.45f; break;
			case 2: cr = 0.45f; cg = 1.0f; cb = 0.45f + 0.55f * f; break;
			case 3: cr = 0.45f; cg = 0.45f + 0.55f * q; cb = 1.0f; break;
			case 4: cr = 0.45f + 0.55f * f; cg = 0.45f; cb = 1.0f; break;
			default: cr = 1.0f; cg = 0.45f; cb = 0.45f + 0.55f * q; break;
		}
		uint32_t a8 = (uint32_t)(npAlpha * 255.0f) & 0xFFu;
		if(a8 > 8) {
			uint32_t r8 = (uint32_t)(cr * 255.0f) & 0xFFu;
			uint32_t g8 = (uint32_t)(cg * 255.0f) & 0xFFu;
			uint32_t b8 = (uint32_t)(cb * 255.0f) & 0xFFu;
			uint32_t col = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
			float nw = (float)mc->font->width(nowPlayingTxt);
			mc->font->drawShadow(nowPlayingTxt, -nw * 0.5f, chatBottomY, col);
			chatBottomY -= 11.0f;
		}
	}
	if(mc->gui.tipTimeLeft > 0.0f && !mc->gui.tipMessage.empty()) {
		float fade = mc->gui.tipTimeLeft / 20.0f;
		if(fade > 1.0f) fade = 1.0f;
		uint32_t alpha = (uint32_t)(fade * 240.0f);
		if(alpha > 4) {
			float tw = (float)mc->font->width(mc->gui.tipMessage);
			mc->font->drawShadow(mc->gui.tipMessage, -tw * 0.5f, chatBottomY, (alpha << 24) | 0xFFE888u);
			chatBottomY -= 11.0f;
		}
	}

	// 3. Live Chat Messages directly above left hand — 100% pure transparent (ZERO gray box!)
	struct ChatLine {
		std::string text;
		uint32_t color;
	};
	std::vector<ChatLine> lines;
	const auto& msgs = mc->gui.chatMessages;
	int kept = 0;
	for(size_t i = 0; i < msgs.size() && kept < 6; ++i) {
		const GuiMessage& m = msgs[i];
		if(m.tickCounter >= m.ticksShown) continue;
		float remain = (1.0f - (float)m.tickCounter / (float)m.ticksShown) * 10.0f;
		if(remain < 0.0f) remain = 0.0f;
		if(remain > 1.0f) remain = 1.0f;
		uint32_t aByte = (uint32_t)(remain * remain * 255.0f);
		if(aByte < 8) continue;
		uint32_t rgb = (!m.message.empty() && m.message[0] == '/') ? 0xCCCCCCu : 0xFFFFFFu;
		std::vector<std::string> wrapped;
		wrapUtf8Lines(mc->font, m.fullMessage, 196, wrapped);
		// Push in reverse so newest line sits right above the left wrist
		for(int wi = (int)wrapped.size() - 1; wi >= 0; --wi) {
			lines.push_back({wrapped[wi], (aByte << 24) | rgb});
		}
		++kept;
	}
	float cy = chatBottomY;
	int maxLines = 7;
	for(size_t i = 0; i < lines.size() && (int)i < maxLines; ++i) {
		mc->font->drawShadow(lines[i].text, -98.0f, cy, lines[i].color);
		cy -= 10.0f;
	}

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
}

// Right-hand pure-transparent 3D HUD: native MC hearts, armor, underwater bubbles + FPS & Network Ping/Speed + XYZ.
static void renderRightHandHud(Minecraft* mc, int eye) {
	if(!g_vrRender.inGameHud || !g_vrRender.handActive[1] || !mc || !mc->player || !mc->font) return;
	using namespace VrMath;
	LocalPlayer* player = mc->player;
	V3 anchor = add(g_vrRender.handPos[1], v3(0.0f, 0.112f, 0.0f));

	glLoadMatrixf(g_vrRender.view[eye]);
	loadWristBillboard(anchor, g_vrRender.headPos, 0.00148f);

	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_CULL_FACE);
	glDisable(GL_ALPHA_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_TEXTURE_2D);
	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

	float leftX = -42.0f;
	bool survivalHearts = (mc->gameMode && mc->gameMode->canHurtPlayer());
	bool underwater = (player->isUnderLiquid(Material::water) != 0);

	// 1. Native MC Armor + Hearts + Underwater Bubbles (gui/icons.png, pure alpha cutout, zero background box!)
	if(survivalHearts) {
		mc->texturesPtr->loadAndBindTexture("gui/icons.png");
		int armor = player->getArmorValue();
		if(armor > 0) {
			for(int i = 0; i < 10; ++i) {
				int v = i * 2 + 1;
				float ax = leftX + i * 8.0f;
				float u = (v < armor) ? 34.0f : ((v == armor) ? 52.0f : 16.0f);
				drawIcon256(ax, -24.0f, u, 9.0f, 9.0f, 9.0f);
			}
		}

		int hurtFlash = (player->field_DC > 9) ? ((player->field_DC / 3) & 1) : 0;
		int health = player->health;
		int prevHealth = player->prevHealthMaybe;
		for(int i = 0; i < 10; ++i) {
			int v = i * 2 + 1;
			float hx = leftX + i * 8.0f;
			float hy = -13.0f;
			if(health <= 4 && (((mc->gui.field_9FC + i) & 1) != 0)) hy -= 1.0f;
			drawIcon256(hx, hy, (float)(9 * hurtFlash + 16), 0.0f, 9.0f, 9.0f);
			if(hurtFlash) {
				if(v < prevHealth) drawIcon256(hx, hy, 70.0f, 0.0f, 9.0f, 9.0f);
				else if(v == prevHealth) drawIcon256(hx, hy, 79.0f, 0.0f, 9.0f, 9.0f);
			}
			if(v < health) drawIcon256(hx, hy, 52.0f, 0.0f, 9.0f, 9.0f);
			else if(v == health) drawIcon256(hx, hy, 61.0f, 0.0f, 9.0f, 9.0f);
		}

		if(underwater) {
			int fullB = (int)std::ceil(((player->air - 2) * 10.0f) / 300.0f);
			int totalB = (int)std::ceil((player->air * 10.0f) / 300.0f);
			if(totalB > 10) totalB = 10;
			for(int i = 0; i < totalB; ++i) {
				float u = (i < fullB) ? 16.0f : 25.0f;
				drawIcon256(leftX + i * 8.0f, -2.0f, u, 18.0f, 9.0f, 9.0f);
			}
		}
	} else {
		mc->font->drawShadow("Creative", leftX, -13.0f, 0xFF7CE8FFu);
	}

	// 2. FPS + Network Latency / Speed (always shown by default, pure transparent!)
	float infoY = underwater ? 9.0f : -1.0f;
	int fps = g_vrRender.hudFps;
	char fpsBuf[24];
	std::snprintf(fpsBuf, sizeof(fpsBuf), "%d FPS", fps > 0 ? fps : 0);
	uint32_t fpsCol = (fps >= 70) ? 0xFF55FF55u : ((fps >= 45) ? 0xFFFFFF55u : 0xFFFF5555u);
	mc->font->drawShadow(fpsBuf, leftX, infoY, fpsCol);

	float netX = leftX + (float)mc->font->width(fpsBuf) + 6.0f;
	char netBuf[48];
	uint32_t netCol = 0xFF9AD8FFu;
	if(mc->isOnlineClient() || g_vrRender.hudNetConnected) {
		int ping = g_vrRender.hudPingMs;
		int bps = g_vrRender.hudNetBps;
		if(ping >= 0) {
			if(bps >= 1024) {
				int tenths = (bps * 10) / 1024;
				std::snprintf(netBuf, sizeof(netBuf), "%dms %d.%dK/s", ping, tenths / 10, tenths % 10);
			} else if(bps > 0) {
				std::snprintf(netBuf, sizeof(netBuf), "%dms %dB/s", ping, bps);
			} else {
				std::snprintf(netBuf, sizeof(netBuf), "%dms", ping);
			}
			netCol = (ping < 100) ? 0xFF55FF55u : ((ping < 250) ? 0xFFFFFF55u : 0xFFFF5555u);
		} else {
			std::snprintf(netBuf, sizeof(netBuf), "...ms");
			netCol = 0xFFCCCCCCu;
		}
	} else {
		std::snprintf(netBuf, sizeof(netBuf), "Local");
	}
	mc->font->drawShadow(netBuf, netX, infoY, netCol);

	// 3. Compact XYZ coordinates + selected item name (pure transparent!)
	char posBuf[64];
	int px = Mth::floor(player->posX);
	int py = Mth::floor(player->posY - player->ridingHeight);
	int pz = Mth::floor(player->posZ);
	ItemInstance* sel = player->getSelectedItem();
	if(sel && sel->itemClass && !sel->isNull() && sel->count > 0) {
		std::string name = sel->getName();
		if(name.size() > 14) name.resize(14);
		if(!player->abilities.instabuild && sel->isDamageableItem() && sel->getMaxDamage() > 0) {
			int32_t maxD = sel->getMaxDamage();
			int32_t rem = maxD - sel->getDamageValue();
			if(rem < 0) rem = 0;
			else if(rem > maxD) rem = maxD;
			std::snprintf(posBuf, sizeof(posBuf), "%d,%d,%d %s %d/%d", px, py, pz, name.c_str(), rem, maxD);
		} else {
			std::snprintf(posBuf, sizeof(posBuf), "%d,%d,%d  %s", px, py, pz, name.c_str());
		}
	} else {
		std::snprintf(posBuf, sizeof(posBuf), "XYZ %d %d %d", px, py, pz);
	}
	mc->font->drawShadow(posBuf, leftX, infoY + 10.0f, 0xFFE8F0FFu);

	// 4. Live voice chat indicator (active remote speaker or local mic transmitting)
	{
		std::string vLine = VrVoice::hudStatusLine();
		if(!vLine.empty()) {
			uint32_t vCol = (vLine.compare(0, 6, "Voice:") == 0) ? 0xFF55FF55u : 0xFFFFE675u;
			mc->font->drawShadow(vLine, leftX, infoY + 20.0f, vCol);
		}
	}

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
}

void oldpe_vr_render_hands(GameRenderer* gr, float pt) {
	Minecraft* mc = gr->minecraft;
	if(!mc || !mc->player || !mc->texturesPtr) return;
	LocalPlayer* player = mc->player;
	int e = g_vrRender.eye;
	const float PI = 3.14159265f;

	glMatrixMode(GL_PROJECTION);
	loadProjection(0.02f, 64.0f, false);
	glMatrixMode(GL_MODELVIEW);
	glDisable(GL_FOG);
	glDisable(GL_BLEND);
	glDisable(GL_LIGHTING);
	glDisable(GL_CULL_FACE);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glEnable(GL_TEXTURE_2D);
	glEnable(GL_ALPHA_TEST);

	float br = worldBrightness(mc, pt);
	const char* chestArmor = armorTexFor(player, 1);
	const char* legArmor = armorTexFor(player, 2);
	const char* bootArmor = armorTexFor(player, 3);

	// Walk animation parameters from Mob (matches MobRenderer::render)
	float walkAmp = player->field_168 + (player->field_16C - player->field_168) * pt;
	if(walkAmp > 1.0f) walkAmp = 1.0f;
	float walkDist = player->field_170 - (1.0f - pt) * player->field_16C;
	float legSwingDeg = Mth::cos(walkDist * 0.6662f) * walkAmp * 52.0f;

	float feetY = -player->ridingHeight + player->ySize; // -1.62 standing, tracks sneak/step ySize
	float neckY = g_vrRender.headY - 0.24f;
	if(neckY < feetY + 0.72f) neckY = feetY + 0.72f;
	if(neckY > feetY + 1.42f) neckY = feetY + 1.42f;
	float hipY = feetY + 0.74f;
	bool sneak = g_vrRender.sneaking;
	float bodyRad = (180.0f - g_vrRender.bodyYawDeg) * (PI / 180.0f);
	float cs = std::cos(bodyRad), sn = std::sin(bodyRad);
	auto bodyToRender = [&](float bx, float by, float bz) -> VrMath::V3 {
		return VrMath::v3(cs * bx + sn * bz, by, -sn * bx + cs * bz);
	};

	// ---- 1. First-person torso + animated legs + armor (head hidden to never clip camera) ----
	if(g_vrRender.drawBody && !player->isSleeping()) {
		glLoadMatrixf(g_vrRender.view[e]);
		glRotatef(180.0f - g_vrRender.bodyYawDeg, 0.0f, 1.0f, 0.0f); // body forward = -Z
		glTranslatef(0.0f, 0.0f, 0.11f); // slight back offset so looking straight down shows chest cleanly
		glColor4f(br, br, br, 1.0f);

		SkinBox torsoBox = {16, 16, 8, 12, 4, false};
		SkinBox rLegBox = {0, 16, 4, 12, 4, false};
		SkinBox lLegBox = {0, 16, 4, 12, 4, true};
		float torsoHalfH = (neckY - hipY) * 0.5f;
		float legHalfH = (hipY - feetY) * 0.5f;
		float hipZ = sneak ? 0.14f : 0.0f;

		// Torso
		glPushMatrix();
		glTranslatef(0.0f, neckY, 0.0f);
		if(sneak) glRotatef(16.0f, 1.0f, 0.0f, 0.0f);
		glTranslatef(0.0f, -torsoHalfH, 0.0f);
		mc->texturesPtr->loadAndBindTexture("mob/char.png");
		drawSkinBox(torsoBox, 0.24f, torsoHalfH, 0.12f);
		if(legArmor) {
			mc->texturesPtr->loadAndBindTexture(legArmor);
			drawSkinBox(torsoBox, 0.248f, torsoHalfH + 0.005f, 0.128f);
		}
		if(chestArmor) {
			mc->texturesPtr->loadAndBindTexture(chestArmor);
			drawSkinBox(torsoBox, 0.256f, torsoHalfH + 0.010f, 0.136f);
		}
		glPopMatrix();

		// Legs (right = -X in body space? Wait: body forward is -Z, +Y is up -> right is +X, left is -X!)
		for(int side = 0; side < 2; ++side) {
			bool isRight = (side == 1);
			float lx = isRight ? 0.12f : -0.12f;
			float swing = isRight ? -legSwingDeg : legSwingDeg;
			if(sneak) swing += 12.0f;
			const SkinBox& lb = isRight ? rLegBox : lLegBox;

			glPushMatrix();
			glTranslatef(lx, hipY, hipZ);
			glRotatef(swing, 1.0f, 0.0f, 0.0f);
			glTranslatef(0.0f, -legHalfH, 0.0f);
			mc->texturesPtr->loadAndBindTexture("mob/char.png");
			drawSkinBox(lb, 0.118f, legHalfH, 0.118f);
			if(legArmor) {
				mc->texturesPtr->loadAndBindTexture(legArmor);
				drawSkinBox(lb, 0.126f, legHalfH + 0.004f, 0.126f);
			}
			if(bootArmor) {
				mc->texturesPtr->loadAndBindTexture(bootArmor);
				drawSkinBox(lb, 0.134f, legHalfH + 0.010f, 0.134f);
			}
			glPopMatrix();
		}
	}

	// ---- 2. Full Shoulder-to-Hand IK Arms (connected to shoulders, wrist-rolled to controllers) ----
	for(int h = 0; h < 2; ++h) {
		bool isRight = (h == 1);
		float sxBody = isRight ? 0.31f : -0.31f;
		VrMath::V3 shoulder = bodyToRender(sxBody, neckY - 0.07f, 0.11f);
		VrMath::V3 handPos;
		VrMath::V3 upHint;
		if(g_vrRender.handActive[h]) {
			handPos = g_vrRender.handPos[h];
			upHint = g_vrRender.handUp[h];
		} else {
			float fallbackSwing = (isRight ? legSwingDeg : -legSwingDeg) * (PI / 180.0f) * 0.6f;
			handPos = bodyToRender(sxBody * 1.05f, neckY - 0.62f, 0.11f - std::sin(fallbackSwing) * 0.25f);
			upHint = bodyToRender(0.0f, 0.0f, -1.0f);
		}
		float armMat[16];
		float armHalfLen = 0.28f;
		buildArmIKMatrix(armMat, shoulder, handPos, upHint, &armHalfLen);

		SkinBox armBox = {40, 16, 4, 12, 4, !isRight};
		glLoadMatrixf(g_vrRender.view[e]);
		glMultMatrixf(armMat);
		glColor4f(br, br, br, 1.0f);
		mc->texturesPtr->loadAndBindTexture("mob/char.png");
		drawSkinBox(armBox, 0.088f, armHalfLen, 0.088f);
		if(chestArmor) {
			mc->texturesPtr->loadAndBindTexture(chestArmor);
			drawSkinBox(armBox, 0.098f, armHalfLen + 0.006f, 0.098f);
		}
	}

	// ---- 3. Held Item / Block / Tool in Right Hand ----
	if(g_vrRender.handActive[1]) {
		ItemInstance* item = player->getSelectedItem();
		if(item && item->itemClass && !item->isNull() && item->count > 0 && gr->itemInHandRenderer) {
			glLoadMatrixf(g_vrRender.view[e]);
			glMultMatrixf(g_vrRender.handModel[1]);

			float atk = player->getAttackAnim(pt);
			float swingDeg = Mth::sin(std::sqrt(atk) * PI) * 42.0f;

			bool is3dBlock = item->tileClass && TileRenderer::canRender(item->tileClass->getRenderShape());
			if(is3dBlock) {
				glTranslatef(0.0f, 0.01f, -0.11f);
				glRotatef(-swingDeg * 0.6f, 1.0f, 0.0f, 0.0f);
				glRotatef(45.0f, 0.0f, 1.0f, 0.0f);
				glScalef(0.24f, 0.24f, 0.24f);
			} else {
				glTranslatef(0.0f, 0.03f, -0.09f);
				glRotatef(-58.0f - swingDeg, 1.0f, 0.0f, 0.0f);
				glRotatef(45.0f, 0.0f, 1.0f, 0.0f);
				if(item->itemClass && item->itemClass->isMirroredArt()) {
					glRotatef(180.0f, 0.0f, 1.0f, 0.0f);
				}
				glScalef(0.36f, 0.36f, 0.36f);
			}

			player->setupLighting(mc->options.graphics, pt);
			glColor4f(br, br, br, 1.0f);
			// Keep GL_VERTEX_ARRAY enabled globally (MCPE expects initGLStates's vertex array to stay on;
			// wrapping it in EnableClientState disables it in the destructor before the Right Eye renders!).
			glEnableClientState(GL_VERTEX_ARRAY);
			EnableClientState vTex(GL_TEXTURE_COORD_ARRAY);
			EnableClientState vCol(GL_COLOR_ARRAY);
			if(mc->options.graphics) {
				EnableState vLit(GL_LIGHTING);
				EnableState vL0(GL_LIGHT0);
				EnableState vNorm(GL_NORMALIZE);
				EnableClientState vNormArr(GL_NORMAL_ARRAY);
				gr->itemInHandRenderer->renderItem(player, item);
			} else {
				gr->itemInHandRenderer->renderItem(player, item);
			}
			glDisable(GL_LIGHTING);
		}
	}

	// ---- 4. Center Head-Gaze Crosshair & Pure-Transparent Left/Right Hand 3D HUDs ----
	renderVrCrosshair(e);
	renderLeftHandHud(mc, e);
	renderRightHandHud(mc, e);

	// ---- 5. Comfort Blackout when Head Enters Solid Block (prevents wall X-ray & nausea) ----
	if(player->isInWall()) {
		glDisable(GL_DEPTH_TEST);
		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		glMatrixMode(GL_MODELVIEW);
		glLoadIdentity();
		glColor4f(0.04f, 0.04f, 0.05f, 0.94f);
		glBegin(GL_QUADS);
		glVertex3f(-1.0f, -1.0f, 0.0f);
		glVertex3f(1.0f, -1.0f, 0.0f);
		glVertex3f(1.0f, 1.0f, 0.0f);
		glVertex3f(-1.0f, 1.0f, 0.0f);
		glEnd();
		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
		glEnable(GL_DEPTH_TEST);
	}

	glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
	glEnableClientState(GL_VERTEX_ARRAY);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glEnable(GL_TEXTURE_2D);
	glEnable(GL_CULL_FACE);
}
