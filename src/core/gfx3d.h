// Software renderer for mophun's 3D module: transform, light, clip and fill
// triangles into the phone's screen, with a depth buffer.
//
// Conventions: matrices are row-major and multiply column vectors, the camera
// looks along +z, and clip space depth runs from 0 (near) to w (far).
#pragma once
#include <array>
#include <map>

#include "cpu.h"
#include "gfx.h"

namespace mpx {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 normalize(Vec3 v); // zero stays zero

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 1;
};

struct Mat4 {
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    Vec4 apply(Vec4 v) const;
    Vec3 point(Vec3 v) const;     // rotation, scale and translation
    Vec3 direction(Vec3 v) const; // without translation
    Mat4 transposed() const;
    bool invert(Mat4& out) const;

    static Mat4 translation(Vec3 v);
    static Mat4 scaling(Vec3 v);
    static Mat4 rotation(Vec3 axis, float radians);
    // Width and height are those of the near plane.
    static Mat4 perspective(float width, float height, float nearZ, float farZ);
    static Mat4 orthographic(float width, float height, float nearZ, float farZ);
    static bool lookAt(Vec3 eye, Vec3 at, Vec3 up, Mat4& out);
};
Mat4 operator*(const Mat4& a, const Mat4& b);

struct Rgbf { // 0..255 per channel
    float r = 0, g = 0, b = 0;
};
inline Rgbf operator+(Rgbf a, Rgbf b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline Rgbf operator*(Rgbf a, float s) { return {a.r * s, a.g * s, a.b * s}; }
inline Rgbf modulate(Rgbf a, Rgbf b) { return {a.r * b.r / 255, a.g * b.g / 255, a.b * b.b / 255}; }

struct Light3D {
    enum Type : u32 { Off = 0, Point = 1, Directional = 2, Spot = 3 };
    u32 type = Off;
    Vec3 position, direction;
    Rgbf diffuse, specular;
    float inverseRange = 0, exponent = 0, cutoff = 0; // cutoff in radians from the axis
};

struct Material3D {
    Rgbf ambient{255, 255, 255}, diffuse{255, 255, 255}, specular, emission;
    float shininess = 4;
    bool ambientFollowsDiffuse = true; // the material has no ambient color of its own
};

struct Vertex3D {
    Vec4 position; // clip space
    Rgbf color{255, 255, 255};
    float alpha = 255;
    Rgbf highlight; // added after texturing
    float u = 0, v = 0;
};

class Renderer3D {
public:
    Renderer3D(Screen& screen, Memory& memory) : screen_(screen), mem_(memory) { reset(); }

    enum RenderState : u32 {
        ZEnable = 4, ZFunction = 5, CullMode = 6, ShadeMode = 7, FogEnable = 8, TextureEnable = 9,
        TextureBlend = 11, AlphaEnable = 12, FilterMode = 13, WrapMode = 14, TransparentEnable = 15,
        SpecularEnable = 16, LightingEnable = 17, ColorBlend = 20, FogColor = 21, FogMode = 22,
        FogStart = 23, FogEnd = 24, FogDensity = 25,
    };
    static constexpr u32 kMaxLights = 8;

    void reset(); // default states, no textures lost
    void setState(u32 state, u32 value);
    static bool knowsState(u32 state);

    // Everything here is plain data, so it can go to save states as it is.
    struct State {
        Mat4 current, projection, light;
        bool rowMajorMemory = true; // layout of matrices in the game's memory
        s32 left = 0, top = 0, width = 0, height = 0;
        bool zEnable = true, fog = false, textured = false, alpha = false, keyed = false, specular = false, lighting = false;
        u32 zFunction = 2, cull = 2, shade = 2, textureBlend = 2, filter = 1, wrap = 1, colorBlend = 0, fogMode = 1;
        Rgbf fogColor;
        float fogStart = 0, fogEnd = 0, fogDensity = 0;
        Rgbf ambient;
        Light3D lights[kMaxLights];
        Material3D material;
        bool cameraSet = false;
        Vec3 camera;
        // The texture in use: a managed one, or data in the game's memory.
        s32 textureHandle = 0;
        u32 textureAddress = 0, textureFormat = 0, textureWidth = 0, textureHeight = 0;
    } s;

    // Textures. The first kind reads the game's memory while drawing.
    bool setTexture(u32 address, u32 format, u32 log2Width, u32 log2Height);
    s32 createTexture(u32 address, u32 format, u32 log2Width, u32 log2Height, u32 palette, u32 colors);
    void useTexture(s32 handle);
    void deleteTexture(s32 handle);
    void deleteTextures();

    void clearDepth(u32 value = 0xFFFF);
    u32 depthAt(int x, int y) const;

    // Lighting of one vertex, in object space. `base` is the vertex color, or
    // null to use the material.
    void shade(Vec3 position, Vec3 normal, const Rgbf* base, Rgbf& color, Rgbf& highlight) const;

    void begin(); // looks up the texture; call before a series of triangles
    void triangle(const Vertex3D& a, const Vertex3D& b, const Vertex3D& c);

    void state(Archive& ar);

private:
    struct Texture {
        u32 format = 0, width = 0, height = 0;
        Bytes data;
        std::vector<Color> palette; // alpha 0 = see-through; empty: the screen's palette
    };
    void fill(const Vertex3D* v[3]);
    Color texel(int x, int y) const;
    Color sample(float u, float v) const;
    int wrapped(int c, int size) const;
    bool depthPasses(float z, float old, bool blended) const;

    Screen& screen_;
    Memory& mem_;
    std::vector<float> depth_;
    std::map<s32, Texture> textures_;
    s32 nextTexture_ = 1;

    // Set by begin()
    const u8* pixels_ = nullptr;
    const std::vector<Color>* palette_ = nullptr;
    u32 format_ = 0;
    int texWidth_ = 0, texHeight_ = 0;
};

} // namespace mpx
