// A 3D scene for trying out and testing the renderer: a lit, textured crate
// that turns above a meadow, its shadow, and trees that face the camera.
// Left and right move the camera.
#include <cmath>

#include "asm.h"
#include "demo.h"
#include "gfx3d.h"

namespace mpx {
namespace {

using A = Asm;

constexpr u32 fixed(double v) { return u32(s32(v * 16384 + (v < 0 ? -0.5 : 0.5))); }

struct Data { // builds tables for the data section
    Bytes b;
    Data& u16s(std::initializer_list<int> v) { for (int x : v) b.push_back(u8(x)), b.push_back(u8(x >> 8)); return *this; }
    Data& u32s(std::initializer_list<u32> v) { for (u32 x : v) u16s({int(x & 0xFFFF), int(x >> 16)}); return *this; }
    Data& vec(Vec3 v) { return u32s({fixed(v.x), fixed(v.y), fixed(v.z)}); }
    Data& uv(double u, double v) { return u16s({int(u * 1024), int(v * 1024)}); }
};

} // namespace

Bytes buildScene3D() {
    Asm a;
    a.resources.push_back(Asm::meta({{"Title", "3D scene"}, {"Vendor", "Mophoenix"}, {"Program version", "1.0"}}));
    enum : u32 { Camera = 0, Light = 64, Vars = 128, Caps = 160 };
    const u32 vars = a.space(192), title = a.string("3D scene");

    // Meadow: a strip of two triangles, texture repeated six times
    Data pos, uv, normals, index, colors;
    for (Vec3 v : {Vec3{-6, 0, 6}, Vec3{6, 0, 6}, Vec3{-6, 0, -6}, Vec3{6, 0, -6}}) pos.vec(v), uv.uv(v.x > 0 ? 6 : 0, v.z > 0 ? 0 : 6);
    const u32 groundPos = a.bytes(pos.b), groundUv = a.bytes(uv.b);
    Data checks, palette;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x += 2) checks.b.push_back((x < 8) == (y < 8) ? (x + y) % 5 == 0 ? 0x21 : 0x11 : 0x22);
    palette.u32s({0, 0x3C8C3C, 0x50A850});
    const u32 checksAt = a.bytes(checks.b), paletteAt = a.bytes(palette.b);
    const u32 groundTexture = a.bytes(Data().u32s({16, 4, 4, 0, 3, 0, 0, 0}).b);

    // Crate: six faces with their own corners and normals
    pos = uv = Data();
    int corner = 0;
    for (Vec3 n : {Vec3{0, 0, -1}, Vec3{0, 0, 1}, Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}}) {
        const Vec3 up = n.y != 0 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, right = cross(up, n * -1);
        for (Vec3 v : {up - right, up + right, right - up, (up + right) * -1}) pos.vec((v + n) * 0.8f), normals.vec(n);
        uv.uv(0, 0).uv(1, 0).uv(1, 1).uv(0, 1);
        for (int i : {0, 1, 2, 0, 2, 3}) index.u16s({corner + i});
        corner += 4;
    }
    const u32 cratePos = a.bytes(pos.b), crateUv = a.bytes(uv.b), crateNormals = a.bytes(normals.b), crateIndex = a.bytes(index.b);
    Data wood;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const bool frame = x < 2 || y < 2 || x > 13 || y > 13, brace = std::abs(x - y) < 2;
            wood.u16s({frame ? 0x8A65 : brace ? 0xA327 : y % 4 == 0 ? 0xB3E8 : 0xDD2D});
        }
    const u32 woodAt = a.bytes(wood.b);

    // Shadow: a fan in half transparent black
    pos = colors = Data();
    pos.vec({});
    colors.u32s({0xA0000000u});
    for (int i = 0; i <= 12; i++) pos.vec({float(std::sin(i * 0.5235988)) * 1.2f, 0, float(std::cos(i * 0.5235988)) * 1.2f}), colors.u32s({0x30000000u});
    const u32 shadowPos = a.bytes(pos.b), shadowColors = a.bytes(colors.b);

    // Tree: RGB332, value 0 is see-through
    Data tree;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            const double dx = x - 7.5, r = y < 12 ? 1 + (y % 6) * 0.9 + y * 0.12 : 0;
            tree.b.push_back(std::fabs(dx) < r ? (x + y) % 3 ? 0x10 : 0x14 : y >= 12 && std::fabs(dx) < 1.5 ? 0x88 : 0);
        }
    const u32 treeAt = a.bytes(tree.b);
    std::vector<u32> trees;
    for (Vec3 v : {Vec3{-4, 0, 3}, Vec3{3.5f, 0, 4}, Vec3{4, 0, -3}, Vec3{-3, 0, -4}, Vec3{0, 0, 5}})
        trees.push_back(a.bytes(Data().vec(v).u32s({fixed(2.2), fixed(2.8)}).uv(0, 0).uv(1, 0).uv(1, 1).uv(0, 1)
                                    .u32s({~0u, ~0u, ~0u, ~0u}).u16s({0, 2}).b)); // stands on its bottom edge

    const u32 up = a.bytes(Data().vec({0, 1, 0}).b), target = a.bytes(Data().vec({0, 0.8f, 0}).b), eye = a.bytes(Data().vec({0, 3, -7}).b);
    const u32 sun = a.bytes(Data().vec({}).vec({0.5f, -1, 0.7f}).u16s({2}).b);
    a.bytes({0xFF, 0xF0, 0xE0, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}); // colors, range, exponent, cutoff
    // Lights have no gap between the type and the colors.
    a.data.erase(a.data.begin() + ptrdiff_t(sun) + 26, a.data.begin() + ptrdiff_t(sun) + 28);
    const u32 material = a.bytes({0xFF, 0xFF, 0xFF, 0xFF, 0x60, 0x60, 0x60, 0});
    const u32 mesh[3] = {a.space(24), a.space(24), a.space(24)};

    auto fillMesh = [&](u32 at, u32 count, std::initializer_list<u32> lists) {
        a.address(A::S1, at);
        u32 i = 0;
        for (u32 list : lists) {
            if (list) a.address(A::G0, list), a.store(A::G0, A::S1, i * 4);
            i++;
        }
        a.set(A::G0, count);
        a.store(A::G0, A::S1, 20);
    };
    auto state = [&](u32 which, u32 value) { a.call("vSetRenderState", which, value); };
    using R = Renderer3D;

    a.address(A::S0, vars);
    fillMesh(mesh[0], 4, {groundPos, groundUv});
    fillMesh(mesh[1], 24, {cratePos, crateUv, 0, 0, crateNormals});
    fillMesh(mesh[2], 14, {shadowPos, 0, shadowColors});
    a.address(A::S1, groundTexture);
    a.address(A::G0, paletteAt), a.store(A::G0, A::S1, 24);
    a.address(A::G0, checksAt), a.store(A::G0, A::S1, 28);

    a.call("vInit3D");
    a.op(A::Add, A::P1, A::S0, Caps);
    a.call("vGetCaps", A::ZERO);
    a.loadHalf(A::S6, A::S0, Caps + 4); // width
    a.loadHalf(A::S7, A::S0, Caps + 6); // height
    a.call("vSetViewport", 0u, 0u, A::S6, A::S7);
    a.op(A::Shl, A::P0, A::S6, 14);
    a.op(A::Div, A::P0, A::P0, A::S7);
    a.call("vMatrixPerspective", A::P0, fixed(1), fixed(1), fixed(40));
    a.call("vMatrixSetProjection", 0u);
    a.call("vSetAmbientLight", 0x606070u);
    a.address(A::P1, sun);
    a.call("vSetLight", 0u);
    a.address(A::P0, material);
    a.call("vSetMaterial");
    a.address(A::P0, groundTexture);
    a.call("vCreateTexture");
    a.store(A::R0, A::S0, Vars);
    state(R::ZEnable, 1);
    a.set(A::S4, 0);   // time
    a.set(A::S5, 300); // camera angle

    a.label("loop");
    a.call("vClearScreen", 0x80000000u | (14 << 10) | (22 << 5) | 30);
    a.call("vSetZBuffer", 0xFFFFu);

    // Camera on a circle around the crate
    a.address(A::S1, eye);
    a.call("vSin", A::S5);
    a.op(A::Mul, A::G0, A::R0, 7);
    a.store(A::G0, A::S1, 0);
    a.call("vCos", A::S5);
    a.op(A::Mul, A::G0, A::R0, u32(-7));
    a.store(A::G0, A::S1, 8);
    a.call("vMatrixIdentity");
    a.mov(A::P0, A::S1);
    a.address(A::P1, target);
    a.address(A::P2, up);
    a.call("vMatrixLookAt");
    a.call("vMatrixGetCurrent", A::S0);

    state(R::TextureEnable, 1);
    a.load(A::P0, A::S0, Vars);
    a.call("vSetActiveTexture");
    a.address(A::P0, mesh[0]);
    a.call("vRenderPrimitive", A::P0, 0x10u);

    state(R::AlphaEnable, 1);
    a.address(A::P0, mesh[2]);
    a.call("vRenderPrimitive", A::P0, 0x20u);
    state(R::AlphaEnable, 0);

    // The light matrix is the inverse of the crate's own.
    auto placeCrate = [&] {
        a.call("vMatrixTranslate", 0u, fixed(1.6), 0u);
        a.call("vMatrixRotateY", A::S4);
        a.op(A::Shr, A::P0, A::S4, 1);
        a.call("vMatrixRotateX");
    };
    a.call("vMatrixIdentity");
    placeCrate();
    a.call("vMatrixInvert");
    a.call("vMatrixSetLight", 0u);
    a.call("vMatrixSetCurrent", A::S0);
    placeCrate();
    state(R::LightingEnable, 1);
    state(R::SpecularEnable, 1);
    a.address(A::P0, woodAt);
    a.call("vSetTexture", A::P0, u32(Rgb565), 0x0404u, 0u);
    a.address(A::P0, crateIndex);
    a.address(A::P2, mesh[1]);
    a.set(A::P1, 36);
    a.set(A::P3, 0);
    a.call("vRenderPrimitiveIndexed");
    state(R::LightingEnable, 0);
    state(R::SpecularEnable, 0);

    a.call("vMatrixSetCurrent", A::S0);
    a.address(A::P0, treeAt);
    a.call("vSetTexture", A::P0, u32(Rgb332), 0x0404u, 0u);
    for (u32 t : trees) a.address(A::P0, t), a.call("vDrawBillboard");

    a.call("vSetTransferMode", 1u);
    a.call("vSetForeColor", 0xFFFFFFFFu);
    a.address(A::P2, title);
    a.call("vTextOut", 4u, 4u, A::P2);
    a.call("vFlipScreen", 1u);

    a.op(A::Add, A::S4, A::S4, 40);
    a.call("vGetButtonData");
    for (auto side : {std::make_pair(4u, 48u), std::make_pair(8u, u32(-48))}) {
        const std::string skip = "skip" + std::to_string(side.first);
        a.op(A::And, A::G0, A::R0, side.first);
        a.jumpIf(A::Eq, A::G0, A::ZERO, skip);
        a.op(A::Add, A::S5, A::S5, side.second);
        a.label(skip);
    }
    a.jump("loop");
    return a.build();
}

} // namespace mpx
