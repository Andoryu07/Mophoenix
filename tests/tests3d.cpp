// Tests of the 3D module, against results worked out by hand.
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <thread>

#include "asm.h"
#include "check.h"
#include "demo.h"
#include "gfx3d.h"
#include "machine.h"

using namespace mpx;
using A = Asm;
using R = Renderer3D;

static constexpr u32 fx(double v) { return u32(s32(v * 16384)); }
static bool near(float a, float b, float tolerance = 1e-3f) { return std::fabs(a - b) <= tolerance; }

// Runs calls once and leaves the data section for inspection.
struct Program {
    Asm a;
    std::unique_ptr<Machine> m;
    u32 dataAt = 0;
    void run(int device = 2) {
        a.address(A::S7, 0);
        a.word(0x46);
        MachineConfig c;
        c.device = device;
        m = std::make_unique<Machine>(std::make_shared<Executable>(a.build()), c);
        for (int i = 0; i < 100 && m->run(100000) != Machine::Stop::Ended; i++) {}
        CHECK(m->missingFunctions().empty());
        dataAt = m->cpu().reg[A::S7];
    }
    s32 word(u32 at, u32 i = 0) { return s32(m->memory().r32(dataAt + at + i * 4)); }
    float value(u32 at, u32 i = 0) { return float(word(at, i)) / 16384; }
    u32 vec(double x, double y, double z) {
        Bytes b(12);
        wr32(&b[0], fx(x)), wr32(&b[4], fx(y)), wr32(&b[8], fx(z));
        return a.bytes(b);
    }
    void keep(u32 at) { a.address(A::G5, at), a.store(A::R0, A::G5); } // the last result
};

static void testNumbers() {
    Program p;
    const u32 out = p.a.space(40);
    int n = 0;
    auto call = [&](const char* f, u32 x, u32 y = 0) { p.a.call(f, x, y), p.keep(out + u32(n++) * 4); };
    call("vMul", fx(1.5), fx(-2.25));
    call("vDiv", fx(3), fx(-4));
    call("vDiv", fx(3), 0);
    call("vSqrt", fx(2.25));
    call("vSqrt", fx(-1));
    call("vSin", 1024);
    call("vCos", 2048);
    call("vSin", u32(-1024));
    call("vTan", 512);
    call("vPow", fx(1.5), 3);
    p.run();
    const float expected[] = {-3.375f, -0.75f, 0, 1.5f, 0, 1, -1, -1, 1, 3.375f};
    for (u32 i = 0; i < 10; i++) CHECK(near(p.value(out, i), expected[i]));
}

static void testMatrices() {
    Program p;
    const u32 v = p.vec(1, 2, 3), out = p.a.space(12), back = p.a.space(12), m = p.a.space(64), flipped = p.a.space(64), hom = p.a.space(16);
    auto transform = [&](const char* f, u32 to, u32 from) {
        p.a.address(A::P0, to), p.a.address(A::P1, from), p.a.set(A::P2, 1), p.a.call(f);
    };
    auto get = [&](u32 to) { p.a.address(A::P0, to), p.a.call("vMatrixGetCurrent"); };
    p.a.call("vMatrixIdentity");
    p.a.call("vMatrixTranslate", fx(10), fx(20), fx(30));
    p.a.call("vMatrixRotateZ", 1024u); // x becomes y, y becomes -x
    p.a.call("vMatrixScale", fx(2), fx(3), fx(4));
    transform("vVectorTransformV3", out, v);
    transform("vVectorTransformV4", hom, v);
    get(m);
    p.a.call("vSetMatrixMode", 0u);
    get(flipped);
    p.a.call("vSetMatrixMode", 0x2000u);
    p.a.call("vMatrixInvert");
    transform("vVectorTransformV3", back, out);
    p.run();
    const float moved[] = {10 - 6, 20 + 2, 30 + 12}, original[] = {1, 2, 3};
    for (u32 i = 0; i < 3; i++) {
        CHECK(near(p.value(out, i), moved[i]));
        CHECK(near(p.value(hom, i), moved[i]));
        CHECK(near(p.value(back, i), original[i], 3e-3f));
        CHECK(near(p.value(m, i * 4 + 3), float(i + 1) * 10)); // translation in the last column
    }
    CHECK(near(p.value(hom, 3), 1));
    for (u32 i = 0; i < 16; i++) CHECK_EQ(p.word(flipped, i), p.word(m, i / 4 + i % 4 * 4));
}

static void testVectors() {
    Program p;
    const u32 x = p.vec(3, 0, 4), y = p.vec(0, 2, 0), sum = p.a.space(12), product = p.a.space(12), unit = p.vec(3, 0, 4), d = p.a.space(4);
    auto call3 = [&](const char* f, u32 a, u32 b, u32 c) { p.a.address(A::P0, a), p.a.address(A::P1, b), p.a.address(A::P2, c), p.a.call(f); };
    call3("vVectorAdd", sum, x, y);
    call3("vCrossProduct", product, x, y);
    p.a.address(A::P0, unit), p.a.call("vVectorNormalize");
    p.a.address(A::P0, x), p.a.address(A::P1, unit), p.a.call("vDotProduct"), p.keep(d);
    p.run();
    CHECK(near(p.value(sum, 0), 3) && near(p.value(sum, 1), 2) && near(p.value(sum, 2), 4));
    CHECK(near(p.value(product, 0), -8) && near(p.value(product, 1), 0) && near(p.value(product, 2), 6));
    CHECK(near(p.value(unit, 0), 0.6f) && near(p.value(unit, 2), 0.8f));
    CHECK(near(p.value(d), 5));
}

static void testProjection() {
    Program p; // 128x160
    const u32 points = p.vec(0, 0, 10), corner = p.vec(5, 5, 10), out = p.a.space(32), box = p.vec(-1, -1, 5), beyond = p.vec(1, 1, 7),
              behind = p.vec(-1, -1, -7), behind2 = p.vec(1, 1, -5), seen = p.a.space(4), hidden = p.a.space(4);
    (void)corner, (void)beyond, (void)behind2; // follow the ones before them
    p.a.call("vInit3D");
    p.a.call("vMatrixPerspective", fx(1), fx(1), fx(1), fx(100));
    p.a.call("vMatrixSetProjection", 0u);
    p.a.call("vMatrixIdentity");
    p.a.address(A::P0, out), p.a.address(A::P1, points), p.a.set(A::P2, 2), p.a.call("vVectorProjectV3");
    p.a.address(A::P0, box), p.a.call("vBoxInViewFrustum"), p.keep(seen);
    p.a.address(A::P0, behind), p.a.call("vBoxInViewFrustum"), p.keep(hidden);
    p.run();
    CHECK_EQ(p.word(out, 0), 64 * 16);
    CHECK_EQ(p.word(out, 1), 80 * 16);
    CHECK(near(p.value(out, 3), 10));
    CHECK(near(float(p.word(out, 4)), 128 * 16, 2)); // the right edge
    CHECK(near(float(p.word(out, 5)), 0, 2));        // and the top
    CHECK_EQ(p.word(seen), 1);
    CHECK_EQ(p.word(hidden), 0);
}

static void testCollisions() {
    Program p;
    const u32 tri = p.vec(0, 0, 5);
    p.vec(4, 0, 5), p.vec(0, 4, 5);
    const u32 line = p.vec(1, 1, 0);
    p.vec(1, 1, 1);
    const u32 miss = p.vec(3, 3, 0);
    p.vec(3, 3, 1);
    const u32 plane = p.a.space(16), hit = p.a.space(12), results = p.a.space(16);
    p.a.address(A::P0, plane), p.a.address(A::P1, tri), p.a.call("vCreatePlaneFromPoly");
    int n = 0;
    for (u32 l : {line, miss}) {
        p.a.address(A::P0, hit), p.a.address(A::P1, l), p.a.address(A::P2, tri), p.a.set(A::P3, 0);
        p.a.call("vCollisionVectorPoly"), p.keep(results + u32(n++) * 4);
        if (l == miss) p.a.address(A::P0, hit), p.a.address(A::P1, line), p.a.address(A::P2, plane), p.a.call("vCollisionVectorPlane"), p.keep(results + 8);
    }
    p.run();
    CHECK_EQ(p.word(results, 0), 1);
    CHECK_EQ(p.word(results, 1), 0);
    CHECK_EQ(p.word(results, 2), 1);
    CHECK(near(p.value(hit, 0), 1) && near(p.value(hit, 1), 1) && near(p.value(hit, 2), 5));
    CHECK(near(std::fabs(p.value(plane, 3)), 5));
}

// The renderer on its own, with corners given in pixels.
struct Canvas {
    Screen screen{64, 48};
    Memory memory;
    Renderer3D gl{screen, memory};
    Canvas() { memory.b.resize(0x4000); }
    Vertex3D at(double x, double y, float z = 0.5f, float w = 1) {
        Vertex3D v;
        v.position = {float(x / 32 - 1) * w, float(1 - y / 24) * w, z * w, w};
        return v;
    }
    void tri(Vertex3D a, Vertex3D b, Vertex3D c, Rgbf color, float alpha = 255) {
        for (Vertex3D* v : {&a, &b, &c}) v->color = color, v->alpha = alpha;
        gl.begin();
        gl.triangle(a, b, c);
    }
    void quad(double x0, double y0, double x1, double y1, float z, Rgbf color, float alpha = 255) {
        tri(at(x0, y0, z), at(x1, y0, z), at(x1, y1, z), color, alpha);
        tri(at(x0, y0, z), at(x1, y1, z), at(x0, y1, z), color, alpha);
    }
    int count(Color c) { return int(std::count(screen.pixels.begin(), screen.pixels.end(), c)); }
};
static const Rgbf kRed{255, 0, 0}, kBlue{0, 0, 255};

static void testFilling() {
    Canvas c;
    c.quad(10, 10, 20, 15, 0.5f, kRed); // covers exactly its 50 pixels
    CHECK_EQ(c.count(rgb(255, 0, 0)), 50);
    CHECK_EQ(c.screen.get(10, 10), rgb(255, 0, 0));
    CHECK_EQ(c.screen.get(19, 14), rgb(255, 0, 0));
    CHECK_EQ(c.screen.get(20, 14), rgb(0, 0, 0));

    // A fan around an odd point, added up: every pixel once, no gaps
    Canvas d;
    d.gl.setState(R::ColorBlend, 1);
    d.gl.setState(R::ZEnable, 0);
    const double cx = 31.37, cy = 22.91;
    const int n = 23;
    auto rim = [&](int i) { return d.at(cx + 500 * std::sin(i * 6.283185307 / n), cy - 500 * std::cos(i * 6.283185307 / n)); };
    for (int i = 0; i < n; i++) d.tri(d.at(cx, cy), rim(i), rim((i + 1) % n), {100, 0, 0});
    CHECK_EQ(d.count(rgb(100, 0, 0)), 64 * 48);
}

static void testCullingAndDepth() {
    Canvas c;
    auto back = [&] { c.tri(c.at(0, 0), c.at(0, 40), c.at(40, 0), kRed); }; // runs counter-clockwise
    back();
    CHECK_EQ(c.count(rgb(255, 0, 0)), 0);
    c.gl.setState(R::CullMode, 1);
    back();
    CHECK(c.count(rgb(255, 0, 0)) > 700);

    Canvas d;
    d.quad(0, 0, 40, 40, 0.3f, kRed);
    d.quad(0, 0, 64, 48, 0.6f, kBlue); // behind it
    CHECK_EQ(d.screen.get(5, 5), rgb(255, 0, 0));
    CHECK_EQ(d.screen.get(50, 5), rgb(0, 0, 255));
    CHECK(std::abs(int(d.gl.depthAt(5, 5)) - 19660) < 3);
    d.gl.setState(R::ZEnable, 0);
    d.quad(0, 0, 10, 10, 0.9f, kBlue);
    CHECK_EQ(d.screen.get(5, 5), rgb(0, 0, 255));
    d.gl.setState(R::ZEnable, 1);
    d.gl.clearDepth();
    d.quad(20, 20, 30, 30, 0.9f, kBlue);
    CHECK_EQ(d.screen.get(25, 25), rgb(0, 0, 255));
    d.gl.setState(R::AlphaEnable, 1); // a shadow at the same depth shows
    d.quad(20, 20, 30, 30, 0.9f, {}, 127.5f);
    CHECK_EQ(d.screen.get(25, 25), rgb(0, 0, 128));
}

static void testClipping() {
    Canvas c; // one corner behind the camera must not wrap around
    Vertex3D behind = c.at(32, 0);
    behind.position = {0, -5, -1, -1};
    c.gl.setState(R::CullMode, 0);
    c.tri(c.at(10, 20), c.at(54, 20), behind, kRed);
    for (int x = 0; x < 64; x++) CHECK_EQ(c.screen.get(x, 15), rgb(0, 0, 0));
    CHECK_EQ(c.screen.get(32, 25), rgb(255, 0, 0));
    CHECK_EQ(c.screen.get(32, 47), rgb(255, 0, 0));
    c.screen.clear(0xFF000000u);
    for (float bad : {NAN, INFINITY, -INFINITY, 1e30f}) { // nonsense is harmless
        Vertex3D v = c.at(10, 10);
        v.position.x = v.u = bad;
        c.tri(v, c.at(50, 10), c.at(50, 40), kBlue);
        v.position.w = bad;
        c.tri(c.at(50, 40), v, c.at(50, 10), kBlue);
    }
    c.gl.s.left = 8, c.gl.s.width = 16, c.gl.s.top = 0, c.gl.s.height = 48;
    c.screen.clear(0xFF000000u);
    c.quad(-100, -100, 200, 200, 0.1f, kRed);
    CHECK_EQ(c.count(rgb(255, 0, 0)), 16 * 48); // only the viewport
}

static void testTexturing() {
    Canvas c;
    const u32 at = 0x1000;
    for (u32 i = 0; i < 4; i++) c.memory.b[at + i] = u8(i ? 0xE0 >> (i * 3 - 3) : 0); // clear, red, green, blue
    c.memory.b[at + 3] = 3;
    CHECK(c.gl.setTexture(at, Rgb332, 1, 1));
    CHECK(!c.gl.setTexture(at, 15, 1, 1));
    CHECK(c.gl.setTexture(at, Rgb332, 1, 1));
    c.gl.setState(R::TextureEnable, 1);
    c.gl.setState(R::TransparentEnable, 1);
    auto draw = [&](float depth) { // the right side `depth` times as far away
        c.screen.clear(rgb(9, 9, 9));
        c.gl.clearDepth();
        Vertex3D v[4] = {c.at(0, 0), c.at(40, 0, 0.5f, depth), c.at(40, 40, 0.5f, depth), c.at(0, 40)};
        v[1].u = v[2].u = v[2].v = v[3].v = 1;
        c.gl.begin();
        c.gl.triangle(v[0], v[1], v[2]);
        c.gl.triangle(v[0], v[2], v[3]);
    };
    draw(1);
    CHECK_EQ(c.screen.get(5, 5), rgb(9, 9, 9));
    CHECK_EQ(c.screen.get(35, 5), rgb(255, 0, 0));
    CHECK_EQ(c.screen.get(5, 35), rgb(0, 255, 0));
    CHECK_EQ(c.screen.get(35, 35), rgb(0, 0, 255));
    CHECK_EQ(c.screen.get(21, 5), rgb(255, 0, 0));
    draw(3); // in perspective the middle of the picture moves to 3/4
    CHECK_EQ(c.screen.get(28, 5), rgb(9, 9, 9));
    CHECK_EQ(c.screen.get(31, 5), rgb(255, 0, 0));

    // A managed texture keeps its own copy, and marks clear colors in the palette.
    c.memory.b[at] = 0x10; // colors 0 and 1
    wr32(&c.memory.b[0x2000], 0xFF000000u);
    wr32(&c.memory.b[0x2004], 0x00336699u);
    const s32 t = c.gl.createTexture(at, 18, 1, 0, 0x2000, 2);
    CHECK(t > 0);
    c.memory.b[at] = 0;
    c.gl.useTexture(t);
    draw(1);
    CHECK_EQ(c.screen.get(5, 5), rgb(9, 9, 9));
    CHECK_EQ(c.screen.get(35, 5), rgb(0x33, 0x66, 0x99));
    c.gl.deleteTexture(t);
    CHECK_EQ(c.gl.createTexture(0x3FF0, Rgb332, 8, 8, 0, 0), 0); // beyond the memory
}

static void testLighting() {
    Canvas c;
    auto& s = c.gl.s;
    s.ambient = {51, 51, 51};
    s.material.diffuse = {200, 100, 0};
    s.lights[0].type = Light3D::Directional;
    s.lights[0].direction = {0, -2, 0};
    s.lights[0].diffuse = {255, 255, 255};
    Rgbf color, highlight;
    c.gl.shade({}, {0, 1, 0}, nullptr, color, highlight);
    CHECK(near(color.r, 240) && near(color.g, 120) && near(color.b, 0));
    c.gl.shade({}, {0, -1, 0}, nullptr, color, highlight);
    CHECK(near(color.r, 40) && near(color.g, 20));
    // The object is turned upside down, so the light comes from below for it.
    s.light = Mat4::rotation({0, 0, 1}, 3.14159265f);
    c.gl.shade({}, {0, -1, 0}, nullptr, color, highlight);
    CHECK(near(color.r, 240));
    s.light = Mat4();
    s.lights[0].type = Light3D::Point; // half as strong at half its range
    s.lights[0].position = {0, 5, 0};
    s.lights[0].inverseRange = 0.1f;
    c.gl.shade({}, {0, 1, 0}, nullptr, color, highlight);
    CHECK(near(color.r, 140));
    s.lights[0].type = Light3D::Spot;
    s.lights[0].cutoff = 0.5f;
    c.gl.shade({}, {0, 1, 0}, nullptr, color, highlight);
    CHECK(near(color.r, 140));
    c.gl.shade({9, 0, 0}, {0, 1, 0}, nullptr, color, highlight); // outside of the cone
    CHECK(near(color.r, 40));
}

struct Player {
    u32 now = 0;
    std::unique_ptr<Machine> m;
    explicit Player(const Bytes& game, int device) {
        MachineConfig c;
        c.device = device;
        c.clock = [this] { return now; };
        m = std::make_unique<Machine>(std::make_shared<Executable>(game), c);
    }
    void frames(int n) {
        for (int i = 0; i < 1000 && n; i++, now += 5) n -= m->run(20000) == Machine::Stop::Frame;
        CHECK_EQ(n, 0);
    }
};

static void testScene() {
    const Bytes game = buildScene3D();
    for (int device : {0, 2, 7, 10}) {
        Player p(game, device);
        CHECK(p.m->executable().info.uses3D);
        p.frames(3);
        CHECK(p.m->missingFunctions().empty());
        const auto& f = p.m->frame();
        const Screen& s = p.m->screen();
        auto at = [&](int x, int y) { return f[size_t(y) * size_t(s.width) + size_t(x)]; };
        const Color sky = fromRgb555((14 << 10) | (22 << 5) | 30);
        CHECK_EQ(at(s.width - 2, 2), sky);
        const Color ground = at(s.width / 2, s.height - 2), crate = at(s.width / 2, s.height * 3 / 8);
        CHECK(((ground >> 8) & 255) > ((ground >> 16) & 255)); // green
        CHECK(((crate >> 16) & 255) > ((crate >> 8) & 255));   // brown

        // Going back to a saved state gives the very same pictures.
        const Bytes saved = p.m->saveState();
        p.frames(5);
        const auto later = p.m->frame();
        p.m->loadState(saved);
        p.frames(5);
        CHECK(p.m->frame() == later);
        Player q(game, device);
        q.m->loadState(saved);
        q.frames(5);
        CHECK(q.m->frame() == later);
    }
}

static int damagedScenes(const Bytes& scene, u32 seed, int rounds) {
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    int ran = 0;
    for (int round = 0; round < rounds; round++) {
        Bytes bad = scene;
        for (u32 n = 1 + random() % 8; n; n--) bad[random() % bad.size()] = u8(random());
        try {
            Player p(bad, 0);
            for (int i = 0; i < 4; i++, p.now += 33)
                if (p.m->run(5000) == Machine::Stop::Ended) break;
            Bytes state = p.m->saveState();
            for (int i = 0; i < 20; i++) state[state.size() - 1 - random() % std::min<size_t>(state.size(), 9000)] = u8(random());
            try {
                p.m->loadState(state);
            } catch (const Error&) {
            }
            for (int i = 0; i < 2; i++) p.m->run(5000);
            ran++;
        } catch (const Error&) {
        } catch (const std::bad_alloc&) {
        }
    }
    return ran;
}
static void testDamagedScenes() {
    const Bytes scene = buildScene3D();
    int ran[4] = {};
    std::vector<std::thread> threads;
    for (u32 i = 0; i < 4; i++) threads.emplace_back([&, i] { ran[i] = damagedScenes(scene, 4711 + i * 1000, 100); });
    for (auto& t : threads) t.join();
    CHECK(ran[0] + ran[1] + ran[2] + ran[3] > 100);
}

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"numbers", testNumbers}, {"matrices", testMatrices}, {"vectors", testVectors}, {"projection", testProjection},
        {"collisions", testCollisions}, {"filling", testFilling}, {"culling and depth", testCullingAndDepth},
        {"clipping", testClipping}, {"texturing", testTexturing}, {"lighting", testLighting}, {"scene", testScene},
        {"damaged scenes", testDamagedScenes},
    };
    return runTests(tests);
}
