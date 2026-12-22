#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <gl/GL.h>
#include <array>
#include <cstdint>
#include <vector>
#include "imgui.h"

namespace ProfileShaders {

struct ShaderCall {
    int kind = 0;
    int mode = 0;
    float time = 0.f;
    ImVec2 rectMin{};
    ImVec2 rectMax{};
    ImVec2 displaySize{};
    float radius = 0.f;
    float accent[3]{ 0.38f, 0.52f, 0.66f };
    float tint[4]{ 0.078f, 0.078f, 0.078f, 0.75f };
};

namespace detail {

using GLuint_t = unsigned int;
using GLint_t = int;
using GLenum_t = unsigned int;
using GLsizei_t = int;
using GLchar_t = char;
using GLfloat_t = float;

constexpr GLenum_t kVertexShader = 0x8B31;
constexpr GLenum_t kFragmentShader = 0x8B30;
constexpr GLenum_t kCompileStatus = 0x8B81;
constexpr GLenum_t kLinkStatus = 0x8B82;
constexpr GLenum_t kCurrentProgram = 0x8B8D;
constexpr GLenum_t kVertexArrayBinding = 0x85B5;
constexpr GLenum_t kTriangles = 0x0004;

struct GlProcs {
    bool loaded = false;
    bool ok = false;
    GLuint_t(APIENTRY* CreateShader)(GLenum_t) = nullptr;
    void(APIENTRY* ShaderSource)(GLuint_t, GLsizei_t, const GLchar_t* const*, const GLint_t*) = nullptr;
    void(APIENTRY* CompileShader)(GLuint_t) = nullptr;
    void(APIENTRY* GetShaderiv)(GLuint_t, GLenum_t, GLint_t*) = nullptr;
    GLuint_t(APIENTRY* CreateProgram)() = nullptr;
    void(APIENTRY* AttachShader)(GLuint_t, GLuint_t) = nullptr;
    void(APIENTRY* LinkProgram)(GLuint_t) = nullptr;
    void(APIENTRY* GetProgramiv)(GLuint_t, GLenum_t, GLint_t*) = nullptr;
    void(APIENTRY* DeleteShader)(GLuint_t) = nullptr;
    void(APIENTRY* DeleteProgram)(GLuint_t) = nullptr;
    void(APIENTRY* UseProgram)(GLuint_t) = nullptr;
    GLint_t(APIENTRY* GetUniformLocation)(GLuint_t, const GLchar_t*) = nullptr;
    void(APIENTRY* Uniform1i)(GLint_t, GLint_t) = nullptr;
    void(APIENTRY* Uniform1f)(GLint_t, GLfloat_t) = nullptr;
    void(APIENTRY* Uniform2f)(GLint_t, GLfloat_t, GLfloat_t) = nullptr;
    void(APIENTRY* Uniform3f)(GLint_t, GLfloat_t, GLfloat_t, GLfloat_t) = nullptr;
    void(APIENTRY* Uniform4f)(GLint_t, GLfloat_t, GLfloat_t, GLfloat_t, GLfloat_t) = nullptr;
    void(APIENTRY* GenVertexArrays)(GLsizei_t, GLuint_t*) = nullptr;
    void(APIENTRY* DeleteVertexArrays)(GLsizei_t, const GLuint_t*) = nullptr;
    void(APIENTRY* BindVertexArray)(GLuint_t) = nullptr;
    void(APIENTRY* ActiveTexture)(GLenum_t) = nullptr;
    void(APIENTRY* GenerateMipmap)(GLenum_t) = nullptr;

    template <typename T>
    static bool Load(T& fn, const char* name) {
        fn = reinterpret_cast<T>(wglGetProcAddress(name));
        return fn != nullptr;
    }

    bool Ensure() {
        if (loaded) return ok;
        loaded = true;
        if (!wglGetCurrentContext()) return false;
        ok = Load(CreateShader, "glCreateShader") &&
             Load(ShaderSource, "glShaderSource") &&
             Load(CompileShader, "glCompileShader") &&
             Load(GetShaderiv, "glGetShaderiv") &&
             Load(CreateProgram, "glCreateProgram") &&
             Load(AttachShader, "glAttachShader") &&
             Load(LinkProgram, "glLinkProgram") &&
             Load(GetProgramiv, "glGetProgramiv") &&
             Load(DeleteShader, "glDeleteShader") &&
             Load(DeleteProgram, "glDeleteProgram") &&
             Load(UseProgram, "glUseProgram") &&
             Load(GetUniformLocation, "glGetUniformLocation") &&
             Load(Uniform1i, "glUniform1i") &&
             Load(Uniform1f, "glUniform1f") &&
             Load(Uniform2f, "glUniform2f") &&
             Load(Uniform3f, "glUniform3f") &&
             Load(Uniform4f, "glUniform4f") &&
             Load(GenVertexArrays, "glGenVertexArrays") &&
             Load(DeleteVertexArrays, "glDeleteVertexArrays") &&
             Load(BindVertexArray, "glBindVertexArray") &&
             Load(ActiveTexture, "glActiveTexture") &&
             Load(GenerateMipmap, "glGenerateMipmap");
        return ok;
    }
};

struct State {
    GlProcs gl;
    GLuint_t program = 0;
    GLuint_t vao = 0;
    GLuint bgTex = 0;
    int bgW = 0, bgH = 0;
    GLint_t uKind = -1, uMode = -1, uTime = -1, uRect = -1, uDisplay = -1, uRadius = -1, uAccent = -1, uTint = -1, uBgTex = -1, uBgSize = -1;
    std::vector<ShaderCall> queue;
};

inline State& Get() {
    static State s;
    return s;
}

inline GLuint_t Compile(GlProcs& gl, GLenum_t type, const char* src) {
    GLuint_t sh = gl.CreateShader(type);
    if (!sh) return 0;
    gl.ShaderSource(sh, 1, &src, nullptr);
    gl.CompileShader(sh);
    GLint_t ok = 0;
    gl.GetShaderiv(sh, kCompileStatus, &ok);
    if (!ok) {
        gl.DeleteShader(sh);
        return 0;
    }
    return sh;
}

inline bool EnsureProgram(State& s) {
    if (s.program) return true;
    if (!s.gl.Ensure()) return false;

    static const char* kVert = R"GLSL(
#version 150 core
uniform vec4 uRect;
uniform vec2 uDisplay;
out vec2 vLocal;
out vec2 vUv;
void main() {
    vec2 corners[6] = vec2[](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
    );
    vec2 uv = corners[gl_VertexID];
    vec2 px = mix(uRect.xy, uRect.zw, uv);
    vec2 ndc = vec2(px.x / uDisplay.x * 2.0 - 1.0, 1.0 - px.y / uDisplay.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = uv;
    vLocal = px - uRect.xy;
}
)GLSL";

    static const char* kFrag = R"GLSL(
#version 150 core
uniform int uKind;
uniform int uMode;
uniform float uTime;
uniform vec4 uRect;
uniform float uRadius;
uniform vec3 uAccent;
uniform vec4 uTint;
uniform sampler2D uBgTex;
uniform vec2 uBgSize;
in vec2 vLocal;
in vec2 vUv;
out vec4 FragColor;

float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

vec4 evalSnow(vec2 px, float t, float density, vec3 tint) {
    vec3 col = vec3(0.0);
    float alpha = 0.0;
    for (int layer = 0; layer < 4; ++layer) {
        float fl = float(layer);
        float scale = mix(36.0, 74.0, fl / 3.0) / density;
        vec2 p = px / scale;
        p.y -= t * (0.65 + fl * 0.28);
        p.x += sin(p.y * 0.6 + t * 0.8 + fl * 2.1) * 0.35;
        vec2 gv = fract(p) - 0.5;
        vec2 id = floor(p);
        float h = hash21(id + fl * 19.7);
        if (h > 0.35) {
            vec2 off = (vec2(h, fract(h * 37.1)) - 0.5) * 0.55;
            float d = length(gv - off);
            float r = mix(0.045, 0.10, fract(h * 13.7));
            float s = smoothstep(r, r * 0.2, d) * (0.35 + 0.5 * (1.0 - fl / 4.0));
            col += tint * s;
            alpha = max(alpha, s);
        }
    }
    return vec4(col, clamp(alpha, 0.0, 0.85));
}

vec4 evalLeaves(vec2 px, float t) {
    vec3 col = vec3(0.0);
    float alpha = 0.0;
    for (int layer = 0; layer < 4; ++layer) {
        float fl = float(layer);
        float scale = mix(58.0, 105.0, fl / 3.0);
        vec2 p = px / scale;
        p.y -= t * (0.45 + fl * 0.18);
        p.x += sin(t * 0.9 + p.y * 0.5 + fl) * 0.55;
        vec2 gv = fract(p) - 0.5;
        vec2 id = floor(p);
        float h = hash21(id + fl * 31.3);
        if (h > 0.48) {
            vec2 off = (vec2(h, fract(h * 23.9)) - 0.5) * 0.48;
            vec2 q = gv - off;
            float ang = t * (1.1 + fract(h * 7.1)) + h * 6.28;
            mat2 rot = mat2(cos(ang), -sin(ang), sin(ang), cos(ang));
            q = rot * q;
            q.x *= 1.65;
            float d = length(q);
            float s = smoothstep(0.14, 0.06, d) * 0.78;
            vec3 leafCol = mix(vec3(0.92, 0.42, 0.12), vec3(0.96, 0.72, 0.18), fract(h * 11.3));
            col = mix(col, leafCol, s);
            alpha = max(alpha, s);
        }
    }
    return vec4(col, clamp(alpha, 0.0, 0.88));
}

vec4 evalSakura(vec2 px, float t) {
    vec3 col = vec3(0.0);
    float alpha = 0.0;
    for (int layer = 0; layer < 4; ++layer) {
        float fl = float(layer);
        float scale = mix(54.0, 96.0, fl / 3.0);
        vec2 p = px / scale;
        p.y -= t * (0.42 + fl * 0.16);
        p.x -= t * 0.22 + sin(t * 0.8 + p.y * 0.7 + fl) * 0.4;
        vec2 gv = fract(p) - 0.5;
        vec2 id = floor(p);
        float h = hash21(id + fl * 41.9);
        if (h > 0.45) {
            vec2 q = gv - (vec2(h, fract(h * 17.3)) - 0.5) * 0.48;
            float ang = t * 1.4 + h * 6.28;
            q = mat2(cos(ang), -sin(ang), sin(ang), cos(ang)) * q;
            q.y *= 1.75;
            float s = smoothstep(0.13, 0.05, length(q)) * 0.82;
            vec3 petal = mix(vec3(0.98, 0.68, 0.80), vec3(1.0, 0.86, 0.92), fract(h * 5.7));
            col = mix(col, petal, s);
            alpha = max(alpha, s);
        }
    }
    return vec4(col, clamp(alpha, 0.0, 0.85));
}

vec4 evalSparks(vec2 px, float t, vec3 tint) {
    vec3 col = vec3(0.0);
    float alpha = 0.0;
    for (int layer = 0; layer < 3; ++layer) {
        float fl = float(layer);
        float scale = mix(46.0, 82.0, fl / 2.0);
        vec2 p = px / scale;
        p.y += t * (0.75 + fl * 0.35);
        p.x += sin(p.y * 0.8 + t + fl) * 0.25;
        vec2 gv = fract(p) - 0.5;
        vec2 id = floor(p);
        float h = hash21(id + fl * 27.1);
        if (h > 0.45) {
            vec2 off = (vec2(h, fract(h * 19.3)) - 0.5) * 0.55;
            float d = length(gv - off);
            float pulse = 0.55 + 0.45 * sin(t * 4.5 + h * 20.0);
            float glow = exp(-d * 18.0) * pulse;
            col += tint * glow * 1.35;
            alpha = max(alpha, clamp(glow, 0.0, 0.9));
        }
    }
    return vec4(col, clamp(alpha, 0.0, 0.9));
}

void main() {
    if (uKind == 0) {
        if (uMode == 1) FragColor = evalSnow(vLocal, uTime, 1.0, vec3(0.92, 0.96, 1.0));
        else if (uMode == 2) FragColor = evalLeaves(vLocal, uTime);
        else if (uMode == 3) FragColor = evalSakura(vLocal, uTime);
        else if (uMode == 4) FragColor = evalSparks(vLocal, uTime, uAccent);
        else discard;
        return;
    }

    if (uKind == 1) {
        vec2 sz = uRect.zw - uRect.xy;
        vec2 center = sz * 0.5;
        vec2 d = vLocal - center;
        float dist = length(d);
        float ring = abs(dist - uRadius);
        float ang = atan(d.y, d.x);
        float core = smoothstep(3.2, 0.8, ring);
        float halo = exp(-ring * 0.38) * 0.55;
        vec3 col = uAccent;
        if (uMode == 1) {
            float sweep = 0.55 + 0.45 * sin(ang * 2.0 - uTime * 3.0);
            col = mix(uAccent * 0.7, vec3(1.0), sweep * 0.45);
        } else if (uMode == 2) {
            col = hsv2rgb(vec3(fract(ang / 6.2831853 + uTime * 0.28), 0.78, 1.0));
        } else if (uMode == 3) {
            float n = noise(vec2(ang * 3.5, dist * 0.14 - uTime * 3.4));
            col = mix(vec3(0.95, 0.28, 0.08), vec3(1.0, 0.82, 0.22), n);
            halo *= 0.7 + 0.6 * n;
        } else if (uMode == 4) {
            float n = noise(vec2(ang * 4.5 + uTime * 0.7, dist * 0.15));
            col = mix(vec3(0.42, 0.82, 1.0), vec3(0.92, 0.98, 1.0), n);
        } else {
            discard;
        }
        float a = clamp(core + halo, 0.0, 1.0);
        if (a < 0.01) discard;
        FragColor = vec4(col, a);
        return;
    }

    if (uKind == 2) {
        if (uMode == 1) {
            FragColor = evalSnow(vLocal, uTime, 0.72, vec3(0.92, 0.96, 1.0));
        } else if (uMode == 2) {
            FragColor = evalSparks(vLocal, uTime, uAccent);
        } else if (uMode == 3) {
            float w = sin(vUv.x * 6.0 + uTime * 1.4) * 0.14 + sin(vUv.x * 11.0 - uTime * 0.9) * 0.08;
            float band = exp(-abs((vUv.y - 0.55) - w) * 7.5);
            float n = noise(vUv * vec2(4.0, 3.0) + vec2(uTime * 0.3, 0.0));
            vec3 col = mix(uAccent, vec3(0.38, 0.88, 0.82), n);
            FragColor = vec4(col, clamp(band * 0.48, 0.0, 0.6));
        } else {
            discard;
        }
        return;
    }

    if (uKind == 3) {
        vec2 sz = uRect.zw - uRect.xy;
        float d = sdRoundBox(vLocal - sz * 0.5, sz * 0.5, uRadius);
        if (d > 0.5) discard;
        vec2 texel = 1.0 / max(uBgSize, vec2(1.0));
        vec2 buv = vec2(vUv.x, 1.0 - vUv.y);
        float lod = (uMode == 2) ? 2.5 : 3.2;
        float spread = (uMode == 2) ? 4.0 : 5.0;
        vec2 disk[16] = vec2[](
            vec2( 0.000,  0.000),
            vec2( 0.354,  0.354), vec2(-0.354,  0.354), vec2( 0.354, -0.354), vec2(-0.354, -0.354),
            vec2( 0.707,  0.000), vec2(-0.707,  0.000), vec2( 0.000,  0.707), vec2( 0.000, -0.707),
            vec2( 0.924,  0.383), vec2(-0.924,  0.383), vec2( 0.924, -0.383), vec2(-0.924, -0.383),
            vec2( 0.383,  0.924), vec2(-0.383,  0.924), vec2( 0.383, -0.924)
        );
        if (uMode == 2) {
            float edge = smoothstep(-32.0, 0.0, d);
            vec2 refractDir = normalize(vUv - 0.5 + 1e-4) * edge * 0.016;
            vec3 acc = vec3(0.0);
            for (int i = 0; i < 16; ++i) {
                vec2 o = disk[i] * texel * spread;
                acc.r += textureLod(uBgTex, clamp(buv + o + refractDir * 1.15, 0.002, 0.998), lod).r;
                acc.g += textureLod(uBgTex, clamp(buv + o + refractDir, 0.002, 0.998), lod).g;
                acc.b += textureLod(uBgTex, clamp(buv + o + refractDir * 0.85, 0.002, 0.998), lod).b;
            }
            acc /= 16.0;
            float rim = exp(d * 0.14) * 0.28;
            float sheen = smoothstep(0.95, 0.0, vUv.x * 0.55 + vUv.y * 0.85) * 0.08;
            vec3 glass = mix(acc, uTint.rgb, clamp(uTint.a * 0.52, 0.18, 0.68));
            glass += mix(vec3(1.0), uAccent, 0.32) * (rim + sheen);
            float aa = smoothstep(0.5, -1.0, d);
            FragColor = vec4(glass, aa);
        } else {
            vec3 acc = vec3(0.0);
            for (int i = 0; i < 16; ++i) {
                vec2 o = disk[i] * texel * spread;
                acc += textureLod(uBgTex, clamp(buv + o, 0.002, 0.998), lod).rgb;
            }
            acc /= 16.0;
            vec3 blurred = mix(acc, uTint.rgb, clamp(uTint.a * 0.58, 0.22, 0.74));
            float aa = smoothstep(0.5, -1.0, d);
            FragColor = vec4(blurred, aa);
        }
        return;
    }
    discard;
}
)GLSL";

    GLuint_t vs = Compile(s.gl, kVertexShader, kVert);
    GLuint_t fs = Compile(s.gl, kFragmentShader, kFrag);
    if (!vs || !fs) {
        if (vs) s.gl.DeleteShader(vs);
        if (fs) s.gl.DeleteShader(fs);
        return false;
    }
    s.program = s.gl.CreateProgram();
    s.gl.AttachShader(s.program, vs);
    s.gl.AttachShader(s.program, fs);
    s.gl.LinkProgram(s.program);
    s.gl.DeleteShader(vs);
    s.gl.DeleteShader(fs);
    GLint_t linked = 0;
    s.gl.GetProgramiv(s.program, kLinkStatus, &linked);
    if (!linked) {
        s.gl.DeleteProgram(s.program);
        s.program = 0;
        return false;
    }
    s.uKind = s.gl.GetUniformLocation(s.program, "uKind");
    s.uMode = s.gl.GetUniformLocation(s.program, "uMode");
    s.uTime = s.gl.GetUniformLocation(s.program, "uTime");
    s.uRect = s.gl.GetUniformLocation(s.program, "uRect");
    s.uDisplay = s.gl.GetUniformLocation(s.program, "uDisplay");
    s.uRadius = s.gl.GetUniformLocation(s.program, "uRadius");
    s.uAccent = s.gl.GetUniformLocation(s.program, "uAccent");
    s.uTint = s.gl.GetUniformLocation(s.program, "uTint");
    s.uBgTex = s.gl.GetUniformLocation(s.program, "uBgTex");
    s.uBgSize = s.gl.GetUniformLocation(s.program, "uBgSize");
    s.gl.GenVertexArrays(1, &s.vao);
    return true;
}

inline void DrawCallback(const ImDrawList*, const ImDrawCmd* cmd) {
    State& s = Get();
    size_t idx = (size_t)(uintptr_t)cmd->UserCallbackData;
    if (idx >= s.queue.size()) return;
    if (!EnsureProgram(s)) return;

    const ShaderCall& c = s.queue[idx];
    GLint_t prevProg = 0, prevVao = 0, prevTex = 0;
    glGetIntegerv(kCurrentProgram, &prevProg);
    glGetIntegerv(kVertexArrayBinding, &prevVao);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);

    int capW = (int)(c.rectMax.x - c.rectMin.x);
    int capH = (int)(c.rectMax.y - c.rectMin.y);
    if (c.kind == 3 && capW > 0 && capH > 0) {
        if (!s.bgTex) {
            glGenTextures(1, &s.bgTex);
            glBindTexture(GL_TEXTURE_2D, s.bgTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
        } else {
            glBindTexture(GL_TEXTURE_2D, s.bgTex);
        }
        int glX = (int)c.rectMin.x;
        int glY = (int)(c.displaySize.y - c.rectMax.y);
        if (s.bgW != capW || s.bgH != capH) {
            glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, glX, glY, capW, capH, 0);
            s.bgW = capW; s.bgH = capH;
        } else {
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, glX, glY, capW, capH);
        }
        s.gl.GenerateMipmap(GL_TEXTURE_2D);
    }

    GLboolean blend = glIsEnabled(GL_BLEND);
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
    glScissor(
        (GLint_t)cmd->ClipRect.x,
        (GLint_t)(c.displaySize.y - cmd->ClipRect.w),
        (GLsizei_t)(cmd->ClipRect.z - cmd->ClipRect.x),
        (GLsizei_t)(cmd->ClipRect.w - cmd->ClipRect.y)
    );

    s.gl.UseProgram(s.program);
    s.gl.BindVertexArray(s.vao);
    if (c.kind == 3 && s.bgTex) {
        s.gl.ActiveTexture(0x84C0);
        glBindTexture(GL_TEXTURE_2D, s.bgTex);
        s.gl.Uniform1i(s.uBgTex, 0);
        s.gl.Uniform2f(s.uBgSize, (float)s.bgW, (float)s.bgH);
    }
    s.gl.Uniform1i(s.uKind, c.kind);
    s.gl.Uniform1i(s.uMode, c.mode);
    s.gl.Uniform1f(s.uTime, c.time);
    s.gl.Uniform4f(s.uRect, c.rectMin.x, c.rectMin.y, c.rectMax.x, c.rectMax.y);
    s.gl.Uniform2f(s.uDisplay, c.displaySize.x, c.displaySize.y);
    s.gl.Uniform1f(s.uRadius, c.radius);
    s.gl.Uniform3f(s.uAccent, c.accent[0], c.accent[1], c.accent[2]);
    s.gl.Uniform4f(s.uTint, c.tint[0], c.tint[1], c.tint[2], c.tint[3]);
    glDrawArrays(kTriangles, 0, 6);

    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    s.gl.BindVertexArray(prevVao);
    s.gl.UseProgram(prevProg);
    if (!blend) glDisable(GL_BLEND);
    if (!scissor) glDisable(GL_SCISSOR_TEST);
}

}

inline void BeginFrame() {
    detail::Get().queue.clear();
}

inline void Enqueue(ImDrawList* draw, const ShaderCall& call) {
    if (!draw || call.mode <= 0 || call.displaySize.x < 2.f || call.displaySize.y < 2.f) return;
    auto& q = detail::Get().queue;
    size_t idx = q.size();
    q.push_back(call);
    draw->AddCallback(detail::DrawCallback, (void*)(uintptr_t)idx);
    draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

inline void Shutdown() {
    auto& s = detail::Get();
    s.queue.clear();
    if (s.gl.loaded && s.gl.ok && wglGetCurrentContext()) {
        if (s.bgTex) { glDeleteTextures(1, &s.bgTex); s.bgTex = 0; }
        if (s.vao) { s.gl.DeleteVertexArrays(1, &s.vao); s.vao = 0; }
        if (s.program) { s.gl.DeleteProgram(s.program); s.program = 0; }
    } else {
        s.bgTex = 0;
        s.vao = 0;
        s.program = 0;
    }
    s.bgW = 0; s.bgH = 0;
    s.gl = detail::GlProcs{};
}

}
