#include "gfx3d.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mpx {

// Texture formats that come with their own palette, after those in PixelFormat.
enum : u32 { Pal16Rgb = 16, Pal256Rgb = 17, Pal16Argb = 18, Pal256Argb = 19 };

static constexpr float kFar = std::numeric_limits<float>::infinity();
static constexpr float kMinW = 1e-4f;

static int textureBits(u32 format) {
    switch (format) {
    case Pal16Rgb: case Pal16Argb: return 4;
    case Pal256Rgb: case Pal256Argb: return 8;
    default: return bitsPerPixel(int(format));
    }
}
static bool ownPalette(u32 format) { return format >= Pal16Rgb && format <= Pal256Argb; }

// ----------------------------------------------------------------- maths

Vec3 normalize(Vec3 v) {
    float n = std::sqrt(dot(v, v));
    return n > 1e-9f ? v * (1 / n) : Vec3{};
}

Vec4 Mat4::apply(Vec4 v) const {
    auto row = [&](int i) { return m[i][0] * v.x + m[i][1] * v.y + m[i][2] * v.z + m[i][3] * v.w; };
    return {row(0), row(1), row(2), row(3)};
}
Vec3 Mat4::point(Vec3 v) const {
    Vec4 r = apply({v.x, v.y, v.z, 1});
    return {r.x, r.y, r.z};
}
Vec3 Mat4::direction(Vec3 v) const {
    Vec4 r = apply({v.x, v.y, v.z, 0});
    return {r.x, r.y, r.z};
}
Mat4 Mat4::transposed() const {
    Mat4 t;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) t.m[c][r] = m[r][c];
    return t;
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 o;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            o.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c] + a.m[r][3] * b.m[3][c];
    return o;
}

// Gauss-Jordan elimination with row pivoting.
bool Mat4::invert(Mat4& out) const {
    double a[4][8] = {};
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) a[r][c] = m[r][c];
        a[r][4 + r] = 1;
    }
    for (int c = 0; c < 4; c++) {
        int pivot = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c])) pivot = r;
        if (!(std::fabs(a[pivot][c]) > 1e-12)) return false;
        std::swap(a[pivot], a[c]);
        const double p = a[c][c];
        for (double& v : a[c]) v /= p;
        for (int r = 0; r < 4; r++) {
            const double f = a[r][c];
            if (r == c || f == 0) continue;
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) out.m[r][c] = float(a[r][4 + c]);
    return true;
}

Mat4 Mat4::translation(Vec3 v) {
    Mat4 t;
    t.m[0][3] = v.x;
    t.m[1][3] = v.y;
    t.m[2][3] = v.z;
    return t;
}
Mat4 Mat4::scaling(Vec3 v) {
    Mat4 t;
    t.m[0][0] = v.x;
    t.m[1][1] = v.y;
    t.m[2][2] = v.z;
    return t;
}
Mat4 Mat4::rotation(Vec3 axis, float radians) {
    Mat4 o;
    const Vec3 n = normalize(axis);
    if (dot(n, n) == 0) return o;
    const float a[3] = {n.x, n.y, n.z}, c = std::cos(radians), s = std::sin(radians);
    const float skew[3][3] = {{0, -n.z, n.y}, {n.z, 0, -n.x}, {-n.y, n.x, 0}};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) o.m[i][j] = (i == j ? c : 0) + (1 - c) * a[i] * a[j] + s * skew[i][j];
    return o;
}
Mat4 Mat4::perspective(float width, float height, float nearZ, float farZ) {
    Mat4 o;
    if (width == 0 || height == 0 || nearZ == 0 || farZ == nearZ) return o;
    o.m[0][0] = 2 * nearZ / width;
    o.m[1][1] = 2 * nearZ / height;
    o.m[2][2] = farZ / (farZ - nearZ);
    o.m[2][3] = -nearZ * farZ / (farZ - nearZ);
    o.m[3][2] = 1;
    o.m[3][3] = 0;
    return o;
}
Mat4 Mat4::orthographic(float width, float height, float nearZ, float farZ) {
    Mat4 o;
    if (width == 0 || height == 0 || farZ == nearZ) return o;
    o.m[0][0] = 2 / width;
    o.m[1][1] = 2 / height;
    o.m[2][2] = 1 / (farZ - nearZ);
    o.m[2][3] = -nearZ / (farZ - nearZ);
    return o;
}
bool Mat4::lookAt(Vec3 eye, Vec3 at, Vec3 up, Mat4& out) {
    const Vec3 z = normalize(at - eye), x = normalize(cross(up, z)), y = cross(z, x);
    if (dot(z, z) == 0 || dot(x, x) == 0) return false;
    out = Mat4();
    int r = 0;
    for (Vec3 axis : {x, y, z}) {
        out.m[r][0] = axis.x;
        out.m[r][1] = axis.y;
        out.m[r][2] = axis.z;
        out.m[r++][3] = -dot(axis, eye);
    }
    return true;
}

// ---------------------------------------------------------------- states

void Renderer3D::reset() {
    s = State();
    s.width = screen_.width;
    s.height = screen_.height;
}

static Rgbf unpack(u32 rgb888) { return {float((rgb888 >> 16) & 255), float((rgb888 >> 8) & 255), float(rgb888 & 255)}; }

void Renderer3D::setState(u32 state, u32 v) {
    const float fixed = float(s32(v)) / 16384;
    switch (state) {
    case ZEnable: s.zEnable = v != 0; break;
    case ZFunction: s.zFunction = v; break;
    case CullMode: s.cull = v; break;
    case ShadeMode: s.shade = v; break;
    case FogEnable: s.fog = v != 0; break;
    case TextureEnable: s.textured = v != 0; break;
    case TextureBlend: s.textureBlend = v; break;
    case AlphaEnable: s.alpha = v != 0; break;
    case FilterMode: s.filter = v; break;
    case WrapMode: s.wrap = v; break;
    case TransparentEnable: s.keyed = v != 0; break;
    case SpecularEnable: s.specular = v != 0; break;
    case LightingEnable: s.lighting = v != 0; break;
    case ColorBlend: s.colorBlend = v; break;
    case FogColor: s.fogColor = unpack(v); break;
    case FogMode: s.fogMode = v; break;
    case FogStart: s.fogStart = fixed; break;
    case FogEnd: s.fogEnd = fixed; break;
    case FogDensity: s.fogDensity = fixed; break;
    default: break;
    }
}

bool Renderer3D::knowsState(u32 state) {
    for (u32 s : {ZEnable, ZFunction, CullMode, ShadeMode, FogEnable, TextureEnable, TextureBlend, AlphaEnable, FilterMode, WrapMode,
                  TransparentEnable, SpecularEnable, LightingEnable, ColorBlend, FogColor, FogMode, FogStart, FogEnd, FogDensity})
        if (s == state) return true;
    return false;
}

// -------------------------------------------------------------- textures

bool Renderer3D::setTexture(u32 address, u32 format, u32 log2Width, u32 log2Height) {
    s.textureHandle = 0;
    s.textureAddress = 0;
    if (log2Width > 11 || log2Height > 11 || !textureBits(format)) return false;
    s.textureAddress = address;
    s.textureFormat = format;
    s.textureWidth = 1u << log2Width;
    s.textureHeight = 1u << log2Height;
    return true;
}

s32 Renderer3D::createTexture(u32 address, u32 format, u32 log2Width, u32 log2Height, u32 palette, u32 colors) {
    const int bits = textureBits(format);
    if (log2Width > 11 || log2Height > 11 || !bits || textures_.size() >= 4096) return 0;
    Texture t;
    t.format = format;
    t.width = 1u << log2Width;
    t.height = 1u << log2Height;
    // The game may free its copy afterwards.
    const u32 size = (t.width * t.height * u32(bits) + 7) / 8;
    const u8* data = mem_.ptr(address, size);
    if (!data) return 0;
    t.data.assign(data, data + size);
    if (ownPalette(format)) {
        t.palette.assign(256, 0xFF000000u);
        for (u32 i = 0; i < std::min(colors, 256u); i++) {
            const u32 c = mem_.r32(palette + i * 4);
            // In mophun alpha means transparency: the top bit marks clear colors.
            const bool clear = format >= Pal16Argb && (c >> 31);
            t.palette[i] = clear ? 0 : 0xFF000000u | c;
        }
    }
    const s32 handle = nextTexture_++;
    textures_[handle] = std::move(t);
    return handle;
}

void Renderer3D::useTexture(s32 handle) {
    if (textures_.count(handle)) s.textureHandle = handle;
}
void Renderer3D::deleteTexture(s32 handle) {
    textures_.erase(handle);
    if (s.textureHandle == handle) s.textureHandle = 0;
}
void Renderer3D::deleteTextures() {
    textures_.clear();
    s.textureHandle = 0;
}

void Renderer3D::begin() {
    if (depth_.empty()) depth_.assign(screen_.pixels.size(), kFar);
    pixels_ = nullptr;
    palette_ = nullptr;
    if (!s.textured) return;
    if (s.textureHandle) {
        auto it = textures_.find(s.textureHandle);
        if (it == textures_.end()) return;
        const Texture& t = it->second;
        format_ = t.format;
        texWidth_ = int(t.width);
        texHeight_ = int(t.height);
        pixels_ = t.data.data();
        if (!t.palette.empty()) palette_ = &t.palette;
    } else if (s.textureAddress) {
        format_ = s.textureFormat;
        texWidth_ = int(s.textureWidth);
        texHeight_ = int(s.textureHeight);
        pixels_ = mem_.ptr(s.textureAddress, (s.textureWidth * s.textureHeight * u32(textureBits(format_)) + 7) / 8);
    }
}

Color Renderer3D::texel(int x, int y) const {
    const size_t i = size_t(y) * size_t(texWidth_) + size_t(x);
    const int bits = textureBits(format_);
    u32 v;
    switch (bits) {
    case 16: v = rd16(pixels_ + i * 2); break;
    case 24: v = (u32(pixels_[i * 3]) << 16) | (u32(pixels_[i * 3 + 1]) << 8) | pixels_[i * 3 + 2]; break;
    case 32: v = rd32(pixels_ + i * 4); break;
    default: v = (pixels_[i * size_t(bits) >> 3] >> (i * size_t(bits) & 7)) & ((1u << bits) - 1);
    }
    switch (format_) {
    case Rgb565: return fromRgb565(v);
    case Rgb555: return fromRgb555(v);
    case Rgb888: return 0xFF000000u | v;
    case Argb8888: return v >> 31 ? 0 : 0xFF000000u | v;
    case Argb1555: return v >> 15 ? 0 : fromRgb555(v);
    case Argb4444:
        if (v >> 15) return 0;
        // fall through
    case Rgb444: return rgb(((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17);
    case Mono: return v ? 0xFFFFFFFFu : 0xFF000000u;
    case Gray4: return rgb(v * 85, v * 85, v * 85);
    case Gray16: return rgb(v * 17, v * 17, v * 17);
    default: break;
    }
    if (v == 0 && s.keyed && format_ < Pal16Argb) return 0;
    if (format_ == Rgb332) return fromRgb332(v);
    return palette_ ? (*palette_)[v] : screen_.palette[v];
}

int Renderer3D::wrapped(int c, int size) const {
    switch (s.wrap) {
    case 2: return clampv(c, 0, size - 1);
    case 4: c &= size * 2 - 1; return c < size ? c : size * 2 - 1 - c;
    default: return c & (size - 1); // sizes are powers of two
    }
}

Color Renderer3D::sample(float u, float v) const {
    if (!(std::fabs(u) < 1e5f) || !(std::fabs(v) < 1e5f)) return 0;
    u *= float(texWidth_);
    v *= float(texHeight_);
    const Color nearest = texel(wrapped(int(std::floor(u)), texWidth_), wrapped(int(std::floor(v)), texHeight_));
    if (!(s.filter == 2 || s.filter == 8 || s.filter == 32) || !nearest) return nearest;
    // Smooth, but leave out see-through neighbors so that edges stay clean.
    const float fx = std::floor(u - 0.5f), fy = std::floor(v - 0.5f), ax = u - 0.5f - fx, ay = v - 0.5f - fy;
    float sum = 0;
    Rgbf mix;
    for (int i = 0; i < 4; i++) {
        const Color c = texel(wrapped(int(fx) + (i & 1), texWidth_), wrapped(int(fy) + (i >> 1), texHeight_));
        if (!c) continue;
        const float w = (i & 1 ? ax : 1 - ax) * (i >> 1 ? ay : 1 - ay);
        mix = mix + unpack(c) * w;
        sum += w;
    }
    if (sum < 1e-4f) return nearest;
    mix = mix * (1 / sum);
    return rgb(u32(mix.r + 0.5f), u32(mix.g + 0.5f), u32(mix.b + 0.5f));
}

// ----------------------------------------------------------------- depth

void Renderer3D::clearDepth(u32 value) {
    if (depth_.empty()) return;
    // The value only matters to games that turn the comparison around.
    const bool reversed = s.zFunction == 16 || s.zFunction == 64;
    std::fill(depth_.begin(), depth_.end(), reversed ? float(value & 0xFFFF) / 65535 : kFar);
}

u32 Renderer3D::depthAt(int x, int y) const {
    if (depth_.empty() || x < 0 || y < 0 || x >= screen_.width || y >= screen_.height) return 0;
    return u32(clampv(depth_[size_t(y) * size_t(screen_.width) + size_t(x)], 0.f, 1.f) * 65535);
}

bool Renderer3D::depthPasses(float z, float old, bool blended) const {
    switch (s.zFunction) {
    case 1: return false;
    case 4: return z == old;
    case 8: return z <= old;
    case 16: return z > old;
    case 32: return z != old;
    case 64: return z >= old;
    case 128: return true;
    // Shadows and the like lie exactly on the ground; let them show.
    default: return blended ? z <= old + 1e-5f : z < old;
    }
}

// -------------------------------------------------------------- lighting

void Renderer3D::shade(Vec3 position, Vec3 normal, const Rgbf* base, Rgbf& color, Rgbf& highlight) const {
    const Material3D& mat = s.material;
    const Rgbf diffuse = base ? *base : mat.diffuse;
    const Rgbf ambient = base ? modulate(*base, mat.ambient) : mat.ambientFollowsDiffuse ? mat.diffuse : mat.ambient;
    normal = normalize(normal);
    color = mat.emission + modulate(ambient, s.ambient);
    highlight = Rgbf();
    for (const Light3D& l : s.lights) {
        if (l.type == Light3D::Off) continue;
        // The light matrix is the inverse of the world matrix: it brings the
        // lights to the object.
        const Vec3 axis = normalize(s.light.direction(l.direction));
        Vec3 toLight = axis * -1;
        float strength = 1;
        if (l.type != Light3D::Directional) {
            toLight = s.light.point(l.position) - position;
            strength = 1 - std::sqrt(dot(toLight, toLight)) * l.inverseRange;
            toLight = normalize(toLight);
            if (l.type == Light3D::Spot) {
                const float c = -dot(toLight, axis);
                if (c <= 0 || c < std::cos(l.cutoff)) continue;
                strength *= std::pow(c, l.exponent);
            }
        }
        const float facing = dot(normal, toLight);
        if (!(facing > 0) || !(strength > 0)) continue;
        color = color + modulate(diffuse, l.diffuse) * (facing * strength);
        if (!s.specular) continue;
        const Vec3 eye = s.light.point(s.cameraSet ? s.camera : Vec3());
        const float h = dot(normal, normalize(toLight + normalize(eye - position)));
        if (h > 0) highlight = highlight + modulate(mat.specular, l.specular) * (std::pow(h, std::max(mat.shininess, 0.5f)) * strength);
    }
    auto limit = [](Rgbf c) { return Rgbf{clampv(c.r, 0.f, 255.f), clampv(c.g, 0.f, 255.f), clampv(c.b, 0.f, 255.f)}; };
    color = limit(color);
    highlight = limit(highlight);
}

// ------------------------------------------------------------- triangles

static Vertex3D between(const Vertex3D& a, const Vertex3D& b, float t) {
    auto mix = [t](float p, float q) { return p + (q - p) * t; };
    auto mixColor = [&](Rgbf p, Rgbf q) { return Rgbf{mix(p.r, q.r), mix(p.g, q.g), mix(p.b, q.b)}; };
    Vertex3D o;
    o.position = {mix(a.position.x, b.position.x), mix(a.position.y, b.position.y), mix(a.position.z, b.position.z),
                  mix(a.position.w, b.position.w)};
    o.color = mixColor(a.color, b.color);
    o.highlight = mixColor(a.highlight, b.highlight);
    o.alpha = mix(a.alpha, b.alpha);
    o.u = mix(a.u, b.u);
    o.v = mix(a.v, b.v);
    return o;
}

void Renderer3D::triangle(const Vertex3D& a, const Vertex3D& b, const Vertex3D& c) {
    // Cut off what is in front of the near plane or behind the camera.
    std::array<Vertex3D, 5> poly = {a, b, c}, next;
    size_t n = 3;
    if (s.shade == 1) { // flat: the first corner colors all
        for (size_t i = 1; i < 3; i++) poly[i].color = a.color, poly[i].highlight = a.highlight, poly[i].alpha = a.alpha;
    }
    for (int plane = 0; plane < 2; plane++) {
        auto distance = [&](const Vertex3D& v) { return plane ? v.position.w - kMinW : v.position.z; };
        size_t kept = 0;
        for (size_t i = 0; i < n; i++) {
            const Vertex3D &p = poly[i], &q = poly[(i + 1) % n];
            const float dp = distance(p), dq = distance(q);
            if (dp >= 0) next[kept++] = p;
            if ((dp >= 0) != (dq >= 0) && kept < next.size()) next[kept++] = between(p, q, dp / (dp - dq));
        }
        std::swap(poly, next);
        n = kept;
        if (n < 3) return;
    }
    for (size_t i = 1; i + 1 < n; i++) {
        const Vertex3D* v[3] = {&poly[0], &poly[i], &poly[i + 1]};
        fill(v);
    }
}

void Renderer3D::fill(const Vertex3D* v[3]) {
    // Corners in 1/16 pixel. Whole numbers this small keep the edge tests
    // below exact, so neighboring triangles leave no gaps and no overlaps.
    double x[3], y[3];
    float z[3], iw[3];
    for (int i = 0; i < 3; i++) {
        const Vec4& p = v[i]->position;
        iw[i] = 1 / std::max(p.w, kMinW);
        z[i] = p.z * iw[i];
        const double sx = s.left + (double(p.x) * iw[i] + 1) * 0.5 * s.width;
        const double sy = s.top + (1 - double(p.y) * iw[i]) * 0.5 * s.height;
        if (!std::isfinite(sx) || !std::isfinite(sy)) return;
        x[i] = std::floor(clampv(sx, -2e6, 2e6) * 16 + 0.5);
        y[i] = std::floor(clampv(sy, -2e6, 2e6) * 16 + 0.5);
    }
    double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (area == 0 || (s.cull == 1 && area > 0) || (s.cull == 2 && area < 0)) return;
    if (area < 0) { // make it clockwise
        std::swap(v[1], v[2]);
        std::swap(x[1], x[2]);
        std::swap(y[1], y[2]);
        std::swap(z[1], z[2]);
        std::swap(iw[1], iw[2]);
        area = -area;
    }

    auto range = [](const double* c, s64 lo, s64 hi, int& from, int& to) {
        from = int(clampv(std::floor(std::min({c[0], c[1], c[2]}) / 16), double(lo), double(hi)));
        to = int(clampv(std::ceil(std::max({c[0], c[1], c[2]}) / 16), double(lo), double(hi)));
    };
    int x0, x1, y0, y1;
    const s64 l = std::max<s64>(s.left, screen_.cx0), r = std::min<s64>(s64(s.left) + s.width, screen_.cx1);
    const s64 t = std::max<s64>(s.top, screen_.cy0), b = std::min<s64>(s64(s.top) + s.height, screen_.cy1);
    if (l >= r || t >= b) return;
    range(x, l, r, x0, x1);
    range(y, t, b, y0, y1);

    // Edge i lies opposite corner i. Pixels exactly on an edge belong to the
    // triangle only when it is a top or left edge.
    double stepX[3], stepY[3], start[3];
    for (int i = 0; i < 3; i++) {
        const int p = (i + 1) % 3, q = (i + 2) % 3;
        const double dx = x[q] - x[p], dy = y[q] - y[p];
        stepX[i] = -dy * 16;
        stepY[i] = dx * 16;
        start[i] = dx * (y0 * 16 + 8 - y[p]) - dy * (x0 * 16 + 8 - x[p]);
        if (!(dy < 0 || (dy == 0 && dx > 0))) start[i] -= 1;
    }

    const bool textured = pixels_ != nullptr;
    const u32 mode = s.colorBlend ? s.colorBlend : s.alpha ? 2 : 0;
    const bool fog = s.fog && (s.fogMode == 0 ? s.fogDensity > 0 : s.fogEnd > s.fogStart);
    const double scale = 1 / area;
    for (int py = y0; py < y1; py++) {
        double e0 = start[0] + stepY[0] * (py - y0), e1 = start[1] + stepY[1] * (py - y0), e2 = start[2] + stepY[2] * (py - y0);
        Color* out = &screen_.pixels[size_t(py) * size_t(screen_.width)];
        float* depth = &depth_[size_t(py) * size_t(screen_.width)];
        bool entered = false;
        for (int px = x0; px < x1; px++, e0 += stepX[0], e1 += stepX[1], e2 += stepX[2]) {
            if (e0 < 0 || e1 < 0 || e2 < 0) {
                if (entered) break;
                continue;
            }
            entered = true;
            const float b0 = float(e0 * scale), b1 = float(e1 * scale), b2 = 1 - b0 - b1;
            const float pz = b0 * z[0] + b1 * z[1] + b2 * z[2];
            if (s.zEnable && !depthPasses(pz, depth[px], mode != 0)) continue;

            // Weights that take the perspective into account
            const float iz = b0 * iw[0] + b1 * iw[1] + b2 * iw[2], w = 1 / iz;
            const float w0 = b0 * iw[0] * w, w1 = b1 * iw[1] * w, w2 = 1 - w0 - w1;
            auto mix = [&](float p, float q, float o) { return w0 * p + w1 * q + w2 * o; };
            auto mixColor = [&](Rgbf Vertex3D::*c) { return v[0]->*c * w0 + v[1]->*c * w1 + v[2]->*c * w2; };

            Rgbf color = mixColor(&Vertex3D::color);
            float alpha = mix(v[0]->alpha, v[1]->alpha, v[2]->alpha);
            if (textured) {
                const Color texelColor = sample(mix(v[0]->u, v[1]->u, v[2]->u), mix(v[0]->v, v[1]->v, v[2]->v));
                if (!texelColor) continue;
                const Rgbf tex = unpack(texelColor);
                if (s.textureBlend == 2) {
                    color = modulate(color, tex);
                } else {
                    color = s.textureBlend == 4 ? color + tex : tex;
                    alpha = 255;
                }
            }
            if (s.specular) color = color + mixColor(&Vertex3D::highlight);
            if (fog) {
                const float f = clampv(s.fogMode == 0 ? std::exp(-s.fogDensity * w) : (s.fogEnd - w) / (s.fogEnd - s.fogStart), 0.f, 1.f);
                color = color * f + s.fogColor * (1 - f);
            }
            if (mode) {
                const Rgbf under = unpack(out[px]);
                const float a = clampv(alpha / 255, 0.f, 1.f);
                if (mode == 1) color = under + color * a;
                else if (mode == 2) color = color * a + under * (1 - a);
                else if (mode == 3) color = modulate(color, under);
            }
            auto channel = [](float c) { return u32(clampv(c + 0.5f, 0.f, 255.f)); };
            out[px] = rgb(channel(color.r), channel(color.g), channel(color.b));
            // See-through things must not hide what is drawn after them.
            if (s.zEnable && (!mode || (mode == 2 && alpha >= 254.5f))) depth[px] = pz;
        }
    }
}

// ----------------------------------------------------------- save states

void Renderer3D::state(Archive& ar) {
    ar.io(s);
    checkFlags(s.rowMajorMemory, s.zEnable, s.fog, s.textured, s.alpha, s.keyed, s.specular, s.lighting, s.material.ambientFollowsDiffuse, s.cameraSet);
    ar.vec(depth_);
    if (!depth_.empty() && depth_.size() != screen_.pixels.size()) throw Error("Save state is damaged");
    ar.io(nextTexture_);
    u32 count = u32(textures_.size());
    ar.io(count);
    if (ar.loading()) {
        textures_.clear();
        if (s.textureWidth > 2048 || s.textureHeight > 2048) throw Error("Save state is damaged");
    }
    auto it = textures_.begin();
    for (u32 i = 0; i < count; i++) {
        s32 handle = ar.loading() ? 0 : it->first;
        ar.io(handle);
        Texture& t = ar.loading() ? textures_[handle] : (it++)->second;
        ar.io(t.format);
        ar.io(t.width);
        ar.io(t.height);
        ar.vec(t.data);
        ar.vec(t.palette);
        const bool sizes = t.width - 1 < 2048 && t.height - 1 < 2048 && !(t.width & (t.width - 1)) && !(t.height & (t.height - 1));
        if (!sizes || !textureBits(t.format) || t.data.size() != (t.width * t.height * u32(textureBits(t.format)) + 7) / 8 ||
            (!t.palette.empty() && t.palette.size() != 256))
            throw Error("Save state is damaged");
    }
}

} // namespace mpx
