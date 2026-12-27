// mophun API: the 3D module. Numbers are fixed point with 14 fraction bits,
// texture coordinates have 10, and a full circle is 4096 units.
#include <cmath>

#include "machine.h"

namespace mpx {

static float fixed(u32 v) { return float(s32(v)) / 16384; }
static u32 toFixed(double v) {
    if (!(std::fabs(v) < 131072)) return v > 0 ? 0x7FFFFFFFu : v < 0 ? 0x80000000u : 0;
    return u32(s32(std::lround(clampv(v * 16384, -2147483648.0, 2147483647.0))));
}
static float turn(u32 v) { return float(v & 0xFFF) * 6.2831853f / 4096; }

Vec3 Machine::vec3(u32 a) const { return {fixed(mem_.r32(a)), fixed(mem_.r32(a + 4)), fixed(mem_.r32(a + 8))}; }
void Machine::putVec3(u32 a, Vec3 v) {
    mem_.w32(a, toFixed(v.x));
    mem_.w32(a + 4, toFixed(v.y));
    mem_.w32(a + 8, toFixed(v.z));
}
void Machine::putVec4(u32 a, Vec4 v) {
    putVec3(a, {v.x, v.y, v.z});
    mem_.w32(a + 12, toFixed(v.w));
}

// A null pointer stands for the current matrix.
Mat4 Machine::matrix(u32 a) const {
    if (!a) return gl_.s.current;
    Mat4 m;
    for (u32 i = 0; i < 16; i++) m.m[i / 4][i % 4] = fixed(mem_.r32(a + i * 4));
    return gl_.s.rowMajorMemory ? m : m.transposed();
}

// ------------------------------------------------------- fixed-point maths

void Machine::vMul() { ret(u32((s64(s32(arg(0))) * s32(arg(1))) >> 14)); }
void Machine::vDiv() { ret(arg(1) ? u32(s64(s32(arg(0))) * 16384 / s32(arg(1))) : 0); }
void Machine::vSqrt() { ret(toFixed(std::sqrt(std::max(0.f, fixed(arg(0)))))); }
void Machine::vPow() { ret(toFixed(std::pow(fixed(arg(0)), float(arg(1) & 255)))); }
void Machine::vSin() { ret(toFixed(std::sin(turn(arg(0))))); }
void Machine::vCos() { ret(toFixed(std::cos(turn(arg(0))))); }
void Machine::vTan() { ret(toFixed(std::tan(turn(arg(0))))); }

// --------------------------------------------------------------- matrices

void Machine::vSetMatrixMode() {
    if (arg(0) == 0 || arg(0) == 0x2000) gl_.s.rowMajorMemory = arg(0) != 0;
}
void Machine::vMatrixIdentity() { gl_.s.current = Mat4(); }
void Machine::vMatrixSetCurrent() { gl_.s.current = matrix(arg(0)); }
void Machine::vMatrixGetCurrent() {
    const Mat4 m = gl_.s.rowMajorMemory ? gl_.s.current : gl_.s.current.transposed();
    for (u32 i = 0; i < 16; i++) mem_.w32(arg(0) + i * 4, toFixed(m.m[i / 4][i % 4]));
}
void Machine::vMatrixSetProjection() { gl_.s.projection = matrix(arg(0)); }
void Machine::vMatrixSetLight() { gl_.s.light = matrix(arg(0)); }
void Machine::vMatrixMultiply() { gl_.s.current = gl_.s.current * matrix(arg(0)); }
void Machine::vMatrixMultiply3x3() {
    Mat4 m = matrix(arg(0));
    for (int i = 0; i < 3; i++) m.m[i][3] = m.m[3][i] = 0;
    m.m[3][3] = 1;
    gl_.s.current = gl_.s.current * m;
}
void Machine::vMatrixInvert() { gl_.s.current.invert(gl_.s.current); }
void Machine::vMatrixTranspose() { gl_.s.current = gl_.s.current.transposed(); }
void Machine::vMatrixTranslate() {
    gl_.s.current = gl_.s.current * Mat4::translation({fixed(arg(0)), fixed(arg(1)), fixed(arg(2))});
}
void Machine::vMatrixScale() {
    gl_.s.current = gl_.s.current * Mat4::scaling({fixed(arg(0)), fixed(arg(1)), fixed(arg(2))});
}
void Machine::vMatrixRotateX() { gl_.s.current = gl_.s.current * Mat4::rotation({1, 0, 0}, turn(arg(0))); }
void Machine::vMatrixRotateY() { gl_.s.current = gl_.s.current * Mat4::rotation({0, 1, 0}, turn(arg(0))); }
void Machine::vMatrixRotateZ() { gl_.s.current = gl_.s.current * Mat4::rotation({0, 0, 1}, turn(arg(0))); }
void Machine::vMatrixRotateVector() { // turns the other way than the three above
    gl_.s.current = gl_.s.current * Mat4::rotation(vec3(arg(0)) * -1, turn(arg(1)));
}
void Machine::vMatrixPerspective() {
    gl_.s.current = Mat4::perspective(fixed(arg(0)), fixed(arg(1)), fixed(arg(2)), fixed(arg(3)));
}
void Machine::vMatrixOrtho() {
    gl_.s.current = Mat4::orthographic(fixed(arg(0)), fixed(arg(1)), fixed(arg(2)), fixed(arg(3)));
}
void Machine::vMatrixLookAt() {
    Mat4 look;
    if (Mat4::lookAt(vec3(arg(0)), vec3(arg(1)), vec3(arg(2)), look)) gl_.s.current = gl_.s.current * look;
}

// ---------------------------------------------------------------- vectors

void Machine::vVectorAdd() {
    for (u32 i = 0; i < 12; i += 4) mem_.w32(arg(0) + i, mem_.r32(arg(1) + i) + mem_.r32(arg(2) + i));
}
void Machine::vVectorSub() {
    for (u32 i = 0; i < 12; i += 4) mem_.w32(arg(0) + i, mem_.r32(arg(1) + i) - mem_.r32(arg(2) + i));
}
void Machine::vVectorMul() {
    for (u32 i = 0; i < 12; i += 4)
        mem_.w32(arg(0) + i, u32((s64(s32(mem_.r32(arg(1) + i))) * s32(mem_.r32(arg(2) + i))) >> 14));
}
void Machine::vVectorNormalize() {
    const Vec3 n = normalize(vec3(arg(0)));
    if (dot(n, n) > 0) putVec3(arg(0), n);
}
void Machine::vCrossProduct() { putVec3(arg(0), cross(vec3(arg(1)), vec3(arg(2)))); }
void Machine::vDotProduct() { ret(toFixed(dot(vec3(arg(0)), vec3(arg(1))))); }

// Lists longer than the memory end early.
u32 Machine::listLength(u32 address, s64 count, u32 size) const {
    if (address >= mem_.b.size() || count <= 0) return 0;
    return u32(std::min<s64>(count, s64((mem_.b.size() - address) / size)));
}

void Machine::vVectorArrayAdd() {
    const u32 n = listLength(arg(0), s32(arg(3)), 12) * 12;
    for (u32 i = 0; i < n; i += 4) mem_.w32(arg(0) + i, mem_.r32(arg(1) + i) + mem_.r32(arg(2) + i));
}
void Machine::vVectorArrayDelta() { // steps for moving from one shape to another
    const u32 n = listLength(arg(0), arg(3) & 0xFFFF, 12) * 12;
    const s64 steps = std::max(1u, arg(3) >> 16);
    for (u32 i = 0; i < n; i += 4)
        mem_.w32(arg(0) + i, u32((s64(s32(mem_.r32(arg(2) + i))) - s32(mem_.r32(arg(1) + i))) / steps));
}
void Machine::vVectorTransformV3() {
    for (u32 i = 0, n = listLength(arg(1), s32(arg(2)), 12); i < n; i++)
        putVec3(arg(0) + i * 12, gl_.s.current.point(vec3(arg(1) + i * 12)));
}
void Machine::vVectorTransformV4() {
    for (u32 i = 0, n = listLength(arg(1), s32(arg(2)), 12); i < n; i++) {
        const Vec3 v = vec3(arg(1) + i * 12);
        putVec4(arg(0) + i * 16, gl_.s.current.apply({v.x, v.y, v.z, 1}));
    }
}
// Screen position in 1/16 pixel, depth as in the 16-bit depth buffer, and w.
void Machine::projectVectors(u32 size) {
    const auto& s = gl_.s;
    for (u32 i = 0, n = listLength(arg(1), s32(arg(2)), size); i < n; i++) {
        const u32 from = arg(1) + i * size, to = arg(0) + i * 16;
        const Vec3 v = vec3(from);
        const Vec4 p = s.projection.apply({v.x, v.y, v.z, size == 16 ? fixed(mem_.r32(from + 12)) : 1});
        if (p.w == 0) {
            putVec4(to, {p.x, p.y, 4, 0});
            continue;
        }
        auto sixteenths = [](double c) { return u32(s32(clampv(c * 16, -2e9, 2e9))); };
        mem_.w32(to, sixteenths(s.left + (double(p.x) / p.w + 1) * 0.5 * s.width));
        mem_.w32(to + 4, sixteenths(s.top + (1 - double(p.y) / p.w) * 0.5 * s.height));
        mem_.w32(to + 8, u32(clampv(double(p.z) / p.w, 0.0, 1.0) * 65535));
        mem_.w32(to + 12, toFixed(p.w));
    }
}
void Machine::vVectorProjectV3() { projectVectors(12); }
void Machine::vVectorProjectV4() { projectVectors(16); }

// -------------------------------------------------------------- collisions

static Vec4 planeThrough(Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 n = normalize(cross(a - c, b - c));
    return {n.x, n.y, n.z, dot(n, a)};
}

void Machine::vCreatePlaneFromPoly() {
    putVec4(arg(0), planeThrough(vec3(arg(1)), vec3(arg(1) + 12), vec3(arg(1) + 24)));
}

// Where a line through two points meets a plane or a triangle.
void Machine::collideLine(u32 hit, u32 line, u32 poly, u32 plane) {
    ret(0);
    Vec3 corner[3];
    if (poly)
        for (u32 i = 0; i < 3; i++) corner[i] = vec3(poly + i * 12);
    Vec4 p;
    if (plane) {
        const Vec3 n = vec3(plane);
        p = {n.x, n.y, n.z, fixed(mem_.r32(plane + 12))};
    } else if (poly) {
        p = planeThrough(corner[0], corner[1], corner[2]);
    } else {
        return;
    }
    const Vec3 normal{p.x, p.y, p.z}, from = vec3(line), along = vec3(line + 12) - from;
    const float slope = dot(along, normal);
    if (std::fabs(slope) < 1e-6f) return;
    const Vec3 at = from + along * ((p.w - dot(normal, from)) / slope);
    if (poly) {
        const Vec3 a = corner[0] - at, b = corner[1] - at, c = corner[2] - at;
        const Vec3 u = cross(b, c), v = cross(c, a), w = cross(a, b);
        if (dot(u, v) < 0 || dot(v, w) < 0) return;
    }
    if (hit) putVec3(hit, at);
    ret(1);
}
void Machine::vCollisionVectorPoly() { collideLine(arg(0), arg(1), arg(2), arg(3)); }
void Machine::vCollisionVectorPlane() { collideLine(arg(0), arg(1), 0, arg(2)); }
void Machine::vCollisionPointBox() {
    ret(1);
    for (u32 i = 0; i < 12; i += 4) {
        const s32 p = s32(mem_.r32(arg(0) + i));
        if (p < s32(mem_.r32(arg(1) + i)) || p > s32(mem_.r32(arg(1) + 12 + i))) return ret(0);
    }
}
void Machine::vCollisionBoxBox() {
    ret(1);
    for (u32 i = 0; i < 12; i += 4)
        if (s32(mem_.r32(arg(0) + i)) > s32(mem_.r32(arg(1) + 12 + i)) || s32(mem_.r32(arg(0) + 12 + i)) < s32(mem_.r32(arg(1) + i)))
            return ret(0);
}
void Machine::vBoxInViewFrustum() {
    const Mat4 m = gl_.s.projection * gl_.s.current;
    const Vec3 lo = vec3(arg(0)), hi = vec3(arg(0) + 12);
    int outside[6] = {};
    for (int i = 0; i < 8; i++) {
        const Vec4 p = m.apply({i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1});
        const bool out[6] = {p.x < -p.w, p.x > p.w, p.y < -p.w, p.y > p.w, p.z < 0, p.z > p.w};
        for (int k = 0; k < 6; k++) outside[k] += out[k];
    }
    ret(1);
    for (int n : outside)
        if (n == 8) ret(0); // all corners are beyond the same side
}

// ------------------------------------------------------ states and textures

void Machine::vInit3D() { gl_.reset(); }
void Machine::vSetViewport() {
    gl_.s.left = s32(arg(0));
    gl_.s.top = s32(arg(1));
    gl_.s.width = s32(arg(2));
    gl_.s.height = s32(arg(3));
}
void Machine::vSetRenderState() { gl_.setState(arg(0), arg(1)); }
// The manual has only the name. All values of the states we know work.
void Machine::vGetSupportedRenderStates() { ret(Renderer3D::knowsState(arg(0)) ? ~0u : 0); }
void Machine::vSetZBuffer() { gl_.clearDepth(arg(0)); }
void Machine::vGetZBufferValue() { ret(gl_.depthAt(s32(arg(0)), s32(arg(1)))); }
void Machine::vSetTexture() { ret(gl_.setTexture(arg(0), arg(1), arg(2) & 255, (arg(2) >> 8) & 255)); }
void Machine::vCreateTexture() {
    const u32 t = arg(0);
    auto field = [&](u32 i) { return mem_.r32(t + i * 4); };
    ret(u32(gl_.createTexture(field(7), field(0), field(1), field(2), field(6), field(4))));
}
void Machine::vSetActiveTexture() { gl_.useTexture(s32(arg(0))); }
void Machine::vDeleteTexture() { gl_.deleteTexture(s32(arg(0))); }
void Machine::vDeleteAllTextures() { gl_.deleteTextures(); }
void Machine::vGetInteger() {
    static const u32 values[] = {0, Renderer3D::kMaxLights, 2048, 1024, 64, 16u << 20, 16};
    const u32 key = arg(0);
    if (key == 0 || key >= std::size(values)) return ret(0);
    mem_.w32(arg(1), values[key]);
    ret(1);
}

// ---------------------------------------------------------------- lighting

// 0xRRGGBB, or a 15-bit color when only the top bit marks it so.
static Rgbf lightColor(u32 v) {
    const Color c = (v & 0xFFFF0000u) == 0x80000000u ? fromRgb555(v) : v;
    return {float((c >> 16) & 255), float((c >> 8) & 255), float(c & 255)};
}
Rgbf Machine::bgr(u32 a) const { return {float(mem_.r8(a + 2)), float(mem_.r8(a + 1)), float(mem_.r8(a))}; }

void Machine::vSetFogColor() { gl_.s.fogColor = lightColor(arg(0)); }
void Machine::vSetAmbientLight() { gl_.s.ambient = lightColor(arg(0)); }
void Machine::vResetLights() {
    for (Light3D& l : gl_.s.lights) l = Light3D();
}
void Machine::vSetCameraPos() {
    gl_.s.camera = vec3(arg(0));
    gl_.s.cameraSet = true;
}
void Machine::vSetLight() {
    const u32 p = arg(1);
    if (arg(0) >= Renderer3D::kMaxLights) return;
    Light3D& l = gl_.s.lights[arg(0)];
    auto rgbAt = [&](u32 a) { return Rgbf{float(mem_.r8(a)), float(mem_.r8(a + 1)), float(mem_.r8(a + 2))}; };
    l.position = vec3(p);
    l.direction = vec3(p + 12);
    l.type = mem_.r16(p + 24);
    l.diffuse = rgbAt(p + 26);
    l.specular = rgbAt(p + 29);
    l.inverseRange = fixed(mem_.r32(p + 32));
    l.exponent = float(mem_.r16(p + 36)) / 256;
    l.cutoff = turn(mem_.r16(p + 38));
}
void Machine::vSetMaterial() {
    Material3D m;
    m.diffuse = bgr(arg(0));
    m.specular = bgr(arg(0) + 4);
    gl_.s.material = m;
}
void Machine::vSetMaterial2() {
    Material3D m;
    m.ambient = bgr(arg(0));
    m.diffuse = bgr(arg(0) + 4);
    m.specular = bgr(arg(0) + 8);
    m.emission = bgr(arg(0) + 12);
    m.shininess = fixed(mem_.r32(arg(0) + 16));
    m.ambientFollowsDiffuse = false;
    gl_.s.material = m;
}
// Lights a list of vertices and stores the colors for later drawing.
void Machine::vLightPoint() {
    const u32 a = arg(0);
    const u32 at = mem_.r32(a), normals = mem_.r32(a + 4), colors = mem_.r32(a + 8);
    const u32 diffuseOut = mem_.r32(a + 12), specularOut = mem_.r32(a + 16);
    if (!at || !normals) return;
    auto store = [&](u32 to, Rgbf c, u32 alpha) {
        mem_.w32(to, (alpha << 24) | (u32(c.r) << 16) | (u32(c.g) << 8) | u32(c.b));
    };
    for (u32 i = 0, n = listLength(at, mem_.r16(a + 20), 12); i < n; i++) {
        const Rgbf base = colors ? bgr(colors + i * 4) : Rgbf();
        Rgbf color, highlight;
        gl_.shade(vec3(at + i * 12), vec3(normals + i * 12), colors ? &base : nullptr, color, highlight);
        if (diffuseOut) store(diffuseOut + i * 4, color, colors ? mem_.r8(colors + i * 4 + 3) : 255);
        if (specularOut) store(specularOut + i * 4, highlight, 0);
    }
}

// ----------------------------------------------------------------- drawing

// Mesh: pointers to positions, texture coordinates, colors, highlights and
// normals (all but the first optional), and the number of vertices.
void Machine::drawMesh(u32 mesh, u32 indices, s64 count, u32 topology) {
    ret(1);
    const u32 at = mem_.r32(mesh), uvs = mem_.r32(mesh + 4), colors = mem_.r32(mesh + 8);
    const u32 highlights = mem_.r32(mesh + 12), normals = mem_.r32(mesh + 16);
    const u32 vertices = at ? listLength(at, mem_.r16(mesh + 20), 12) : 0;
    if (!vertices) return;

    const Mat4 m = gl_.s.projection * gl_.s.current;
    const bool lit = gl_.s.lighting && normals;
    vertices_.resize(vertices);
    for (u32 i = 0; i < vertices; i++) {
        Vertex3D& v = vertices_[i];
        v = Vertex3D();
        const Vec3 p = vec3(at + i * 12);
        v.position = m.apply({p.x, p.y, p.z, 1});
        if (colors) {
            v.color = bgr(colors + i * 4);
            v.alpha = float(mem_.r8(colors + i * 4 + 3));
        }
        if (highlights) v.highlight = bgr(highlights + i * 4);
        if (lit) {
            const Rgbf base = v.color;
            gl_.shade(p, vec3(normals + i * 12), colors ? &base : nullptr, v.color, v.highlight);
        }
        if (uvs) {
            v.u = float(s16(mem_.r16(uvs + i * 4))) / 1024;
            v.v = float(s16(mem_.r16(uvs + i * 4 + 2))) / 1024;
        }
    }

    // Meshes without texture coordinates are drawn in plain colors.
    const bool textured = gl_.s.textured;
    if (!uvs) gl_.s.textured = false;
    gl_.begin();
    gl_.s.textured = textured;

    const u32 n = indices ? listLength(indices, count, 2) : vertices;
    u32 first = 0, last = 0, have = 0; // of the current strip, fan or triangle
    for (u32 i = 0; i < n; i++) {
        const u32 index = indices ? mem_.r16(indices + i * 2) : i;
        if (index >= 0x8000 && indices) { // -1 starts a new strip or fan
            have = 0;
            continue;
        }
        if (have >= 2 && first < vertices && last < vertices && index < vertices) {
            // Every other triangle of a strip runs the other way round.
            const bool odd = topology == 0x10 && (have & 1);
            gl_.triangle(vertices_[first], vertices_[odd ? index : last], vertices_[odd ? last : index]);
        }
        if (have == 0) {
            first = index;
        } else {
            if (topology == 0x10 && have >= 2) first = last;
            last = index;
        }
        have++;
        if (have == 3 && topology != 0x10 && topology != 0x20) have = 0;
    }
}
void Machine::vRenderPrimitive() { drawMesh(arg(0), 0, 0, arg(1)); }
void Machine::vRenderPrimitiveIndexed() {
    if (arg(0)) drawMesh(arg(2), arg(0), s16(arg(1)), arg(3));
}

// Three corners with position (4 numbers), color, highlight and texture coordinates
void Machine::vDrawPolygon() {
    const Mat4 m = gl_.s.projection * gl_.s.current;
    Vertex3D v[3];
    for (int i = 0; i < 3; i++) {
        const u32 a = arg(i);
        const Vec3 p = vec3(a);
        v[i].position = m.apply({p.x, p.y, p.z, 1});
        v[i].color = bgr(a + 16);
        v[i].alpha = float(mem_.r8(a + 19));
        v[i].highlight = bgr(a + 20);
        v[i].u = float(s16(mem_.r16(a + 24))) / 1024;
        v[i].v = float(s16(mem_.r16(a + 26))) / 1024;
    }
    gl_.begin();
    gl_.triangle(v[0], v[1], v[2]);
}

// A picture that always faces the camera, such as a tree or an explosion.
void Machine::vDrawBillboard() {
    const u32 a = arg(0);
    const Vec3 center = gl_.s.current.point(vec3(a));
    const float w = fixed(mem_.r32(a + 12)), h = fixed(mem_.r32(a + 16)), angle = turn(mem_.r16(a + 52));
    enum { Top = 1, Bottom = 2, Left = 4, Right = 8 };
    const u32 pivot = mem_.r16(a + 54); // the point that sits at the position
    const float left = pivot & Left ? 0 : pivot & Right ? -w : -w / 2;
    const float bottom = pivot & Top ? -h : pivot & Bottom ? 0 : -h / 2;
    const float c = std::cos(angle), s = std::sin(angle);
    Vertex3D v[4]; // from the top left, clockwise
    for (u32 i = 0; i < 4; i++) {
        const float x = left + (i == 1 || i == 2 ? w : 0), y = bottom + (i < 2 ? h : 0);
        v[i].position = gl_.s.projection.apply({center.x + x * c - y * s, center.y + x * s + y * c, center.z, 1});
        v[i].u = float(s16(mem_.r16(a + 20 + i * 4))) / 1024;
        v[i].v = float(s16(mem_.r16(a + 22 + i * 4))) / 1024;
    }
    const auto cull = gl_.s.cull;
    const bool keyed = gl_.s.keyed;
    gl_.s.cull = 0;
    gl_.s.keyed = true; // cut out along the picture's outline
    gl_.begin();
    gl_.triangle(v[0], v[1], v[2]);
    gl_.triangle(v[0], v[2], v[3]);
    gl_.s.cull = cull;
    gl_.s.keyed = keyed;
}

const std::vector<Machine::Api>& Machine::graphics3dApi() {
#define API(n) {#n, &Machine::n}
    static const std::vector<Api> list = {
        API(vMul), API(vDiv), API(vSqrt), API(vPow), API(vSin), API(vCos), API(vTan),
        API(vSetMatrixMode), API(vMatrixIdentity), API(vMatrixSetCurrent), API(vMatrixGetCurrent),
        API(vMatrixSetProjection), API(vMatrixSetLight), API(vMatrixMultiply), API(vMatrixMultiply3x3),
        API(vMatrixInvert), API(vMatrixTranspose), API(vMatrixTranslate), API(vMatrixScale), API(vMatrixRotateX),
        API(vMatrixRotateY), API(vMatrixRotateZ), API(vMatrixRotateVector), API(vMatrixPerspective),
        API(vMatrixOrtho), API(vMatrixLookAt),
        API(vVectorAdd), API(vVectorSub), API(vVectorMul), API(vVectorNormalize), API(vCrossProduct), API(vDotProduct),
        API(vVectorArrayAdd), API(vVectorArrayDelta), API(vVectorTransformV3), API(vVectorTransformV4),
        API(vVectorProjectV3), API(vVectorProjectV4),
        API(vCreatePlaneFromPoly), API(vCollisionVectorPoly), API(vCollisionVectorPlane), API(vCollisionPointBox),
        API(vCollisionBoxBox), API(vBoxInViewFrustum),
        API(vInit3D), API(vSetViewport), API(vSetRenderState), API(vGetSupportedRenderStates), API(vSetZBuffer), API(vGetZBufferValue),
        API(vSetTexture), API(vCreateTexture), API(vSetActiveTexture), API(vDeleteTexture), API(vDeleteAllTextures),
        {"vFreeTexture", &Machine::returnZero}, {"vSetFunctionalTexture", &Machine::returnZero}, API(vGetInteger),
        API(vSetFogColor), API(vSetAmbientLight), API(vResetLights), API(vSetCameraPos), API(vSetLight),
        API(vSetMaterial), API(vSetMaterial2), API(vLightPoint),
        API(vRenderPrimitive), API(vRenderPrimitiveIndexed), API(vDrawPolygon), API(vDrawBillboard),
    };
#undef API
    return list;
}

} // namespace mpx
