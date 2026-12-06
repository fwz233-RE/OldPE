#pragma once
// Small column-major matrix / quaternion helpers for the VR layer (OpenGL conventions).
#include <cmath>
#include <cstring>

namespace VrMath {

struct V3 {
	float x, y, z;
};
struct Q {
	float x, y, z, w;
};

inline V3 v3(float x, float y, float z) {
	V3 r = {x, y, z};
	return r;
}
inline V3 add(V3 a, V3 b) {
	return v3(a.x + b.x, a.y + b.y, a.z + b.z);
}
inline V3 sub(V3 a, V3 b) {
	return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}
inline V3 mul(V3 a, float s) {
	return v3(a.x * s, a.y * s, a.z * s);
}
inline float dot(V3 a, V3 b) {
	return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float len(V3 a) {
	return std::sqrt(dot(a, a));
}
inline V3 norm(V3 a) {
	float l = len(a);
	return l > 1e-6f ? mul(a, 1.0f / l) : v3(0, 0, -1);
}

inline Q qmul(Q a, Q b) {
	Q r;
	r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
	r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
	r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
	r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
	return r;
}
inline Q qconj(Q a) {
	Q r = {-a.x, -a.y, -a.z, a.w};
	return r;
}
inline Q qyaw(float radians) {
	Q r = {0.0f, std::sin(radians * 0.5f), 0.0f, std::cos(radians * 0.5f)};
	return r;
}
inline V3 qrot(Q q, V3 v) {
	// v' = q * v * q^-1
	V3 u = v3(q.x, q.y, q.z);
	float s = q.w;
	V3 c1 = v3(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
	V3 r = add(mul(u, 2.0f * dot(u, v)), mul(v, s * s - dot(u, u)));
	return add(r, mul(c1, 2.0f * s));
}
// Yaw rotation of a vector about +Y (same sense as qyaw).
inline V3 yawRot(float radians, V3 v) {
	float c = std::cos(radians), s = std::sin(radians);
	return v3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

inline void identity(float* m) {
	memset(m, 0, sizeof(float) * 16);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}
// m = rotation(q) with translation t
inline void fromQT(float* m, Q q, V3 t) {
	float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
	float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
	float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
	m[0] = 1 - 2 * (yy + zz);
	m[1] = 2 * (xy + wz);
	m[2] = 2 * (xz - wy);
	m[3] = 0;
	m[4] = 2 * (xy - wz);
	m[5] = 1 - 2 * (xx + zz);
	m[6] = 2 * (yz + wx);
	m[7] = 0;
	m[8] = 2 * (xz + wy);
	m[9] = 2 * (yz - wx);
	m[10] = 1 - 2 * (xx + yy);
	m[11] = 0;
	m[12] = t.x;
	m[13] = t.y;
	m[14] = t.z;
	m[15] = 1;
}
// View matrix for a camera at position c with orientation q: R(q)^T * T(-c)
inline void viewFrom(float* m, Q q, V3 c) {
	Q inv = qconj(q);
	V3 t = qrot(inv, mul(c, -1.0f));
	fromQT(m, inv, t);
}
inline void projectionFov(float* m, float tanL, float tanR, float tanU, float tanD, float n, float f) {
	float w = tanR - tanL, h = tanU - tanD;
	memset(m, 0, sizeof(float) * 16);
	m[0] = 2.0f / w;
	m[5] = 2.0f / h;
	m[8] = (tanR + tanL) / w;
	m[9] = (tanU + tanD) / h;
	m[10] = -(f + n) / (f - n);
	m[11] = -1.0f;
	m[14] = -(2.0f * f * n) / (f - n);
}

} // namespace VrMath
