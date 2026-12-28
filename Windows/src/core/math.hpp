#pragma once

#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <limits>

namespace dws {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kGravity = 9.81f;

inline float clampf(float x, float a, float b) {
    return x < a ? a : (x > b ? b : x);
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float sstep(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct V2 {
    float x = 0.0f, y = 0.0f;
    constexpr V2() = default;
    constexpr V2(float x_, float y_) : x(x_), y(y_) {}
    static constexpr V2 splat(float v) { return {v, v}; }

    V2 operator+(const V2& o) const { return {x + o.x, y + o.y}; }
    V2 operator-(const V2& o) const { return {x - o.x, y - o.y}; }
    V2 operator-() const { return {-x, -y}; }
    V2 operator*(float s) const { return {x * s, y * s}; }
    V2 operator/(float s) const { return {x / s, y / s}; }
    V2 operator*(const V2& o) const { return {x * o.x, y * o.y}; }
    V2& operator+=(const V2& o) { x += o.x; y += o.y; return *this; }
    V2& operator-=(const V2& o) { x -= o.x; y -= o.y; return *this; }
    V2& operator*=(float s) { x *= s; y *= s; return *this; }
    V2& operator/=(float s) { x /= s; y /= s; return *this; }
    bool operator==(const V2& o) const { return x == o.x && y == o.y; }
    bool operator!=(const V2& o) const { return !(*this == o); }
};

inline V2 operator*(float s, const V2& v) { return v * s; }
inline float dot(const V2& a, const V2& b) { return a.x * b.x + a.y * b.y; }
inline float length(const V2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
inline float distance(const V2& a, const V2& b) { return length(a - b); }
inline V2 normalize(const V2& v) {
    float l = length(v);
    return l > 0.0f ? v / l : V2{0.0f, 0.0f};
}
inline V2 clamp(const V2& v, const V2& lo, const V2& hi) {
    return {clampf(v.x, lo.x, hi.x), clampf(v.y, lo.y, hi.y)};
}

struct V3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    constexpr V3() = default;
    constexpr V3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    static constexpr V3 splat(float v) { return {v, v, v}; }

    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }

    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator-() const { return {-x, -y, -z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    V3 operator/(float s) const { return {x / s, y / s, z / s}; }
    V3 operator*(const V3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    V3& operator+=(const V3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    V3& operator-=(const V3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    V3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    V3& operator/=(float s) { x /= s; y /= s; z /= s; return *this; }
    V3& operator*=(const V3& o) { x *= o.x; y *= o.y; z *= o.z; return *this; }
};

inline V3 operator*(float s, const V3& v) { return v * s; }
inline float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float lengthSq(const V3& v) { return dot(v, v); }
inline float length(const V3& v) { return std::sqrt(dot(v, v)); }
inline float distance(const V3& a, const V3& b) { return length(a - b); }
inline float flatLength(const V3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }
inline V3 normalize(const V3& v) {
    float l = length(v);
    return l > 0.0f ? v / l : V3{0.0f, 0.0f, 0.0f};
}
inline V3 mix(const V3& a, const V3& b, float t) {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}
inline V3 vmin(const V3& a, const V3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline V3 vmax(const V3& a, const V3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline V3 vabs(const V3& a) { return {std::fabs(a.x), std::fabs(a.y), std::fabs(a.z)}; }

struct V4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
    constexpr V4() = default;
    constexpr V4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr V4(const V3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    V4 operator*(float s) const { return {x * s, y * s, z * s, w * s}; }
    V4& operator*=(float s) { x *= s; y *= s; z *= s; w *= s; return *this; }
};

// Column-major 3x3 matrix (matching Apple simd_float3x3)
struct Mat3 {
    V3 c[3];
    Mat3() : c{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}} {}
    Mat3(const V3& c0, const V3& c1, const V3& c2) : c{c0, c1, c2} {}
};

// Quaternion matching Apple simd_quatf
struct Quat {
    float ix = 0.0f, iy = 0.0f, iz = 0.0f, r = 1.0f;
    constexpr Quat() = default;
    constexpr Quat(float ix_, float iy_, float iz_, float r_) : ix(ix_), iy(iy_), iz(iz_), r(r_) {}

    static Quat identity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    static Quat fromAngleAxis(float angle, const V3& axis) {
        V3 a = normalize(axis);
        float half = angle * 0.5f;
        float s = std::sin(half);
        return {a.x * s, a.y * s, a.z * s, std::cos(half)};
    }

    static Quat fromTo(const V3& from, const V3& to) {
        V3 f = normalize(from);
        V3 t = normalize(to);
        float d = dot(f, t);
        if (d >= 1.0f - 1e-6f) return identity();
        if (d <= -1.0f + 1e-6f) {
            V3 axis = cross(V3{1.0f, 0.0f, 0.0f}, f);
            if (lengthSq(axis) < 1e-6f) axis = cross(V3{0.0f, 1.0f, 0.0f}, f);
            return fromAngleAxis(kPi, normalize(axis));
        }
        V3 c = cross(f, t);
        float s = std::sqrt((1.0f + d) * 2.0f);
        float invS = 1.0f / s;
        return Quat{c.x * invS, c.y * invS, c.z * invS, s * 0.5f}.normalized();
    }

    static Quat fromMat3(const Mat3& m) {
        // m.c[col][row]
        float m00 = m.c[0].x, m01 = m.c[1].x, m02 = m.c[2].x;
        float m10 = m.c[0].y, m11 = m.c[1].y, m12 = m.c[2].y;
        float m20 = m.c[0].z, m21 = m.c[1].z, m22 = m.c[2].z;
        float tr = m00 + m11 + m22;
        Quat q;
        if (tr > 0.0f) {
            float s = std::sqrt(tr + 1.0f) * 2.0f;
            q.r = 0.25f * s;
            q.ix = (m21 - m12) / s;
            q.iy = (m02 - m20) / s;
            q.iz = (m10 - m01) / s;
        } else if (m00 > m11 && m00 > m22) {
            float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q.r = (m21 - m12) / s;
            q.ix = 0.25f * s;
            q.iy = (m01 + m10) / s;
            q.iz = (m02 + m20) / s;
        } else if (m11 > m22) {
            float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q.r = (m02 - m20) / s;
            q.ix = (m01 + m10) / s;
            q.iy = 0.25f * s;
            q.iz = (m12 + m21) / s;
        } else {
            float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q.r = (m10 - m01) / s;
            q.ix = (m02 + m20) / s;
            q.iy = (m12 + m21) / s;
            q.iz = 0.25f * s;
        }
        return q.normalized();
    }

    Quat normalized() const {
        float l = std::sqrt(ix * ix + iy * iy + iz * iz + r * r);
        if (l <= 0.0f) return identity();
        float inv = 1.0f / l;
        return {ix * inv, iy * inv, iz * inv, r * inv};
    }

    Quat inverse() const {
        float l2 = ix * ix + iy * iy + iz * iz + r * r;
        if (l2 <= 0.0f) return identity();
        float inv = 1.0f / l2;
        return {-ix * inv, -iy * inv, -iz * inv, r * inv};
    }

    Quat operator*(const Quat& b) const {
        return {
            r * b.ix + ix * b.r + iy * b.iz - iz * b.iy,
            r * b.iy - ix * b.iz + iy * b.r + iz * b.ix,
            r * b.iz + ix * b.iy - iy * b.ix + iz * b.r,
            r * b.r - ix * b.ix - iy * b.iy - iz * b.iz
        };
    }

    V3 act(const V3& v) const {
        V3 u{ix, iy, iz};
        V3 t = cross(u, v) * 2.0f;
        return v + t * r + cross(u, t);
    }
};

inline Quat slerp(const Quat& a, const Quat& b, float t) {
    float cosTheta = a.ix * b.ix + a.iy * b.iy + a.iz * b.iz + a.r * b.r;
    Quat end = b;
    if (cosTheta < 0.0f) {
        cosTheta = -cosTheta;
        end = {-b.ix, -b.iy, -b.iz, -b.r};
    }
    if (cosTheta > 0.9995f) {
        return Quat{
            lerpf(a.ix, end.ix, t),
            lerpf(a.iy, end.iy, t),
            lerpf(a.iz, end.iz, t),
            lerpf(a.r, end.r, t)
        }.normalized();
    }
    float angle = std::acos(clampf(cosTheta, -1.0f, 1.0f));
    float sinAngle = std::sin(angle);
    float w1 = std::sin((1.0f - t) * angle) / sinAngle;
    float w2 = std::sin(t * angle) / sinAngle;
    return {
        a.ix * w1 + end.ix * w2,
        a.iy * w1 + end.iy * w2,
        a.iz * w1 + end.iz * w2,
        a.r * w1 + end.r * w2
    };
}

// Column-major 4x4 matrix (matching simd_float4x4 and HLSL default column_major)
struct Mat4 {
    V4 c[4];

    Mat4() : c{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}} {}
    Mat4(const V4& c0, const V4& c1, const V4& c2, const V4& c3) : c{c0, c1, c2, c3} {}

    static Mat4 identity() { return Mat4(); }

    static Mat4 fromQuat(const Quat& q) {
        float xx = q.ix * q.ix, yy = q.iy * q.iy, zz = q.iz * q.iz;
        float xy = q.ix * q.iy, xz = q.ix * q.iz, yz = q.iy * q.iz;
        float wx = q.r * q.ix, wy = q.r * q.iy, wz = q.r * q.iz;
        return {
            {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy), 0.0f},
            {2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx), 0.0f},
            {2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy), 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}
        };
    }

    Mat4 operator*(const Mat4& b) const {
        Mat4 out;
        for (int col = 0; col < 4; ++col) {
            const V4& bc = b.c[col];
            out.c[col] = {
                c[0].x * bc.x + c[1].x * bc.y + c[2].x * bc.z + c[3].x * bc.w,
                c[0].y * bc.x + c[1].y * bc.y + c[2].y * bc.z + c[3].y * bc.w,
                c[0].z * bc.x + c[1].z * bc.y + c[2].z * bc.z + c[3].z * bc.w,
                c[0].w * bc.x + c[1].w * bc.y + c[2].w * bc.z + c[3].w * bc.w
            };
        }
        return out;
    }
};

// Small deterministic generator matching Swift RNG exactly.
struct RNG {
    uint64_t s;
    explicit RNG(int64_t seed) {
        s = (static_cast<uint64_t>(seed) * 0x9E3779B97F4A7C15ULL) | 1ULL;
    }
    uint64_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s * 0x2545F4914F6CDD1DULL;
    }
    float f(float a = 0.0f, float b = 1.0f) {
        float u = static_cast<float>(next() >> 40) * (1.0f / 16777216.0f);
        return a + (b - a) * u;
    }
    int nextInt(int bound) {
        return static_cast<int>(next() % static_cast<uint64_t>(bound));
    }
};

} // namespace dws
