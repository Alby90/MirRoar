#include "renderer.h"

#include <vector>

static const char* kQuadVS = R"(#version 300 es
uniform vec4 uRect; // x0 y0 x1 y1 in NDC
out vec2 vUv;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
    vUv = vec2(c.x, 1.0 - c.y); // texture row 0 = top of the image
    gl_Position = vec4(mix(uRect.xy, uRect.zw, c), 0.0, 1.0);
}
)";

static const char* kVideoFS = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
uniform samplerExternalOES uTex;
uniform vec2 uScale;
in vec2 vUv;
out vec4 oColor;
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
void main() {
    vec3 c = texture(uTex, vUv * uScale).rgb;
    oColor = vec4(toLinear(c), 1.0);
}
)";

static const char* kTexFS = R"(#version 300 es
precision mediump float;
uniform sampler2D uTex;
in vec2 vUv;
out vec4 oColor;
void main() { oColor = texture(uTex, vUv); }
)";

static const char* kEnvVS = R"(#version 300 es
out vec2 vNdc;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1)) * 2.0 - 1.0;
    vNdc = c;
    gl_Position = vec4(c, 0.999, 1.0);
}
)";

static const char* kEnvFS = R"(#version 300 es
precision highp float;
uniform mat4 uInvVP;
uniform vec3 uEye;
uniform int uMode;
uniform float uFloor;
uniform float uTime;
in vec2 vNdc;
out vec4 oColor;

float hash(vec3 p) {
    p = fract(p * 0.3183099 + 0.1);
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

vec3 studio(vec3 d) {
    vec3 horizon = vec3(0.060, 0.066, 0.085);
    vec3 zenith = vec3(0.010, 0.012, 0.020);
    vec3 col = mix(horizon, zenith, clamp(d.y * 1.6, 0.0, 1.0));
    if (d.y < -0.0005) {
        float t = (uFloor - uEye.y) / d.y;
        vec3 hit = uEye + d * t;
        vec2 g = abs(fract(hit.xz - 0.5) - 0.5) / max(fwidth(hit.xz), vec2(1e-4));
        float line = 1.0 - min(min(g.x, g.y), 1.0);
        float fade = exp(-t * 0.07);
        vec3 floorCol = vec3(0.018, 0.020, 0.026) + line * vec3(0.05, 0.08, 0.16);
        col = mix(horizon, floorCol, fade);
    }
    return col;
}

vec3 space(vec3 d) {
    vec3 col = vec3(0.002, 0.002, 0.005);
    col += vec3(0.030, 0.010, 0.050) * pow(max(dot(d, normalize(vec3(0.6, 0.25, -0.75))), 0.0), 6.0);
    col += vec3(0.005, 0.020, 0.040) * pow(max(dot(d, normalize(vec3(-0.7, -0.1, -0.4))), 0.0), 4.0);
    vec3 p = d * 220.0;
    vec3 cell = floor(p);
    float h = hash(cell);
    if (h > 0.9975) {
        float r = length(fract(p) - 0.5);
        float tw = 0.7 + 0.3 * sin(uTime * (1.0 + h * 5.0) + h * 100.0);
        col += vec3(0.9, 0.92, 1.0) * (1.0 - smoothstep(0.05, 0.35, r)) * tw;
    }
    return col;
}

void main() {
    vec4 p = uInvVP * vec4(vNdc, 1.0, 1.0);
    vec3 d = normalize(p.xyz / p.w - uEye);
    vec3 col = vec3(0.0);
    if (uMode == 1) col = studio(d);
    else if (uMode == 2) col = space(d);
    oColor = vec4(col, 1.0);
}
)";

static const char* kRayVS = R"(#version 300 es
uniform mat4 uVP;
layout(location = 0) in vec3 aPos;
layout(location = 1) in float aAlpha;
out float vAlpha;
void main() { vAlpha = aAlpha; gl_Position = uVP * vec4(aPos, 1.0); }
)";

static const char* kRayFS = R"(#version 300 es
precision mediump float;
uniform vec4 uColor;
in float vAlpha;
out vec4 oColor;
void main() { oColor = vec4(uColor.rgb, uColor.a * vAlpha); }
)";

// Hand model: in linear space; the swapchains are sRGB.
// aCap: the same vertex where the hand was when the camera image was taken (real-hands style).
static const char* kHandVS = R"(#version 300 es
uniform mat4 uVP;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec3 aCap;
out vec3 vPos;
out vec3 vNrm;
out vec3 vCap;
void main() { vPos = aPos; vNrm = aNrm; vCap = aCap; gl_Position = uVP * vec4(aPos, 1.0); }
)";

static const char* kHandFS = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision highp float;
uniform vec3 uEye;
uniform vec3 uWrist;
uniform vec3 uFwd;
uniform float uAlpha;
uniform int uCamN;                 // 0 = model look, 1-2 = cameras to paint the real hand from
uniform samplerExternalOES uCam0;
uniform samplerExternalOES uCam1;
uniform mat3 uCamR0, uCamR1;       // world -> camera (x right, y down, z forward)
uniform vec3 uCamP0, uCamP1;       // camera positions
uniform vec4 uCamK0, uCamK1;       // fx fy cx cy, normalized
uniform vec4 uDeskC;               // desk window center, w = on
uniform vec3 uDeskX, uDeskZ, uDeskN;
uniform vec2 uDeskHalf;
in vec3 vPos;
in vec3 vNrm;
in vec3 vCap;
out vec4 oColor;
// Returns how well the camera sees the point: 1 inside its image, fading to 0 at the border.
float project(mat3 R, vec3 P, vec4 K, out vec2 uv) {
    vec3 c = R * (vCap - P);
    uv = vec2(0.5);
    if (c.z < 0.05) return 0.0;
    uv = vec2(K.x * c.x / c.z + K.z, K.y * c.y / c.z + K.w);
    vec2 b = min(uv, 1.0 - uv);
    return smoothstep(0.0, 0.07, min(b.x, b.y));
}
void main() {
    // never over the passthrough desk window: the real hands are already visible there
    if (uDeskC.w > 0.5) {
        vec3 d = vPos - uEye;
        float den = dot(uDeskN, d);
        if (abs(den) > 1e-6) {
            float t = dot(uDeskN, uDeskC.xyz - uEye) / den;
            vec3 h = uEye + d * t - uDeskC.xyz;
            if (t > 0.0 && abs(dot(h, uDeskX)) < uDeskHalf.x && abs(dot(h, uDeskZ)) < uDeskHalf.y) discard;
        }
    }
    vec3 n = normalize(vNrm);
    vec3 v = normalize(uEye - vPos);
    float facing = clamp(abs(dot(n, v)), 0.0, 1.0);
    float rim = pow(1.0 - facing, 2.2);
    float along = dot(vPos - uWrist, uFwd);          // meters from the wrist towards the fingers
    float fade = smoothstep(-0.03, 0.04, along);     // the forearm fades away
    vec3 fill = vec3(0.30, 0.33, 0.40), edgeC = vec3(0.92, 0.95, 1.0);
    vec3 mcol = mix(fill, edgeC, rim);
    float ma = mix(0.32, 0.95, rim);
    if (uCamN > 0) {
        // the camera that sees the point best; where none does (outside their field of view) the
        // model look takes over gradually
        vec2 uv0, uv1;
        float w0 = project(uCamR0, uCamP0, uCamK0, uv0);
        float w1 = uCamN > 1 ? project(uCamR1, uCamP1, uCamK1, uv1) : 0.0;
        vec3 ccol = vec3(0.0);
        float w = 0.0;
        if (w0 > 0.0) ccol += texture(uCam0, uv0).rgb * w0;
        if (w1 > 0.0 && w0 < 1.0) ccol += texture(uCam1, uv1).rgb * w1 * (1.0 - w0);
        w = w0 + w1 * (1.0 - w0);
        if (w > 0.0) ccol = pow(ccol / w, vec3(2.2));  // camera image is gamma encoded
        float ca = 1.0 - smoothstep(0.80, 0.98, 1.0 - facing);  // soft silhouette
        mcol = mix(mcol, ccol, w);
        ma = mix(ma, ca, w);
    }
    oColor = vec4(mcol, ma * fade * uAlpha);
}
)";

static GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("shader compile error: %s", log);
    }
    return s;
}

static GLuint link(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("program link error: %s", log);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

bool Renderer::init() {
    progVideo_ = link(kQuadVS, kVideoFS);
    progTex_ = link(kQuadVS, kTexFS);
    progEnv_ = link(kEnvVS, kEnvFS);
    progRay_ = link(kRayVS, kRayFS);
    progHand_ = link(kHandVS, kHandFS);
    uHandVP_ = glGetUniformLocation(progHand_, "uVP");
    uHandEye_ = glGetUniformLocation(progHand_, "uEye");
    uHandWrist_ = glGetUniformLocation(progHand_, "uWrist");
    uHandFwd_ = glGetUniformLocation(progHand_, "uFwd");
    uHandAlpha_ = glGetUniformLocation(progHand_, "uAlpha");
    for (const char* n : {"uCamN", "uCam0", "uCam1", "uCamR0", "uCamR1", "uCamP0", "uCamP1", "uCamK0", "uCamK1",
                          "uDeskC", "uDeskX", "uDeskZ", "uDeskN", "uDeskHalf"})
        uHandU_[n] = glGetUniformLocation(progHand_, n);
    glUseProgram(progHand_);
    glUniform1i(uHandU_["uCam0"], 0);
    glUniform1i(uHandU_["uCam1"], 1);
    glUseProgram(0);
    uVideoScale_ = glGetUniformLocation(progVideo_, "uScale");
    uTexRect_ = glGetUniformLocation(progTex_, "uRect");
    uEnvInvVP_ = glGetUniformLocation(progEnv_, "uInvVP");
    uEnvEye_ = glGetUniformLocation(progEnv_, "uEye");
    uEnvMode_ = glGetUniformLocation(progEnv_, "uMode");
    uEnvFloor_ = glGetUniformLocation(progEnv_, "uFloor");
    uEnvTime_ = glGetUniformLocation(progEnv_, "uTime");
    uRayVP_ = glGetUniformLocation(progRay_, "uVP");
    uRayColor_ = glGetUniformLocation(progRay_, "uColor");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &rayVbo_);
    return progVideo_ && progTex_ && progEnv_ && progRay_;
}

GLuint Renderer::framebufferFor(GLuint colorTex) {
    GLuint fbo;
    auto it = fbos_.find(colorTex);
    if (it != fbos_.end()) {
        fbo = it->second;
    } else {
        glGenFramebuffers(1, &fbo);
        fbos_[colorTex] = fbo;
    }
    // Attach every time: a recreated swapchain can reuse the GL name of a deleted texture, and a
    // cached FBO would still point at the old (deleted) texture object.
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
    if (it == fbos_.end() && glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        LOGE("incomplete framebuffer");
    return fbo;
}

void Renderer::forgetFramebuffer(GLuint colorTex) {
    auto it = fbos_.find(colorTex);
    if (it == fbos_.end()) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &it->second);
    fbos_.erase(it);
}

void Renderer::drawVideo(GLuint externalTex, float uMax, float vMax) {
    glDisable(GL_BLEND);
    glUseProgram(progVideo_);
    glBindVertexArray(vao_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, externalTex);
    glUniform4f(glGetUniformLocation(progVideo_, "uRect"), -1, -1, 1, 1);
    glUniform2f(uVideoScale_, uMax, vMax);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Renderer::drawTexture(GLuint tex, float x0, float y0, float x1, float y1) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progTex_);
    glBindVertexArray(vao_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniform4f(uTexRect_, x0, y0, x1, y1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
}

void Renderer::drawEnvironment(EnvMode mode, const Mat4& viewProj, const Vec3& eye, float floorY, float time) {
    // invert view-projection (generic 4x4 inverse)
    const float* m = viewProj.m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (fabsf(det) < 1e-12f) return;
    for (float& v : inv) v /= det;

    glDisable(GL_BLEND);
    glUseProgram(progEnv_);
    glBindVertexArray(vao_);
    glUniformMatrix4fv(uEnvInvVP_, 1, GL_FALSE, inv);
    glUniform3f(uEnvEye_, eye.x, eye.y, eye.z);
    glUniform1i(uEnvMode_, (int)mode);
    glUniform1f(uEnvFloor_, floorY);
    glUniform1f(uEnvTime_, time);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Renderer::drawStrip(const Mat4& viewProj, const float* v, const float rgb[3]) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(progRay_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, rayVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 16, v, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 16, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 16, (void*)12);
    glUniformMatrix4fv(uRayVP_, 1, GL_FALSE, viewProj.m);
    glUniform4f(uRayColor_, rgb[0], rgb[1], rgb[2], 1.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
}

void Renderer::drawRay(const Mat4& viewProj, const Vec3& eye, const Vec3& from, const Vec3& to, float width,
                       const float rgb[3], float a0, float a1) {
    Vec3 dir = normalize(to - from);
    Vec3 side = normalize(cross(dir, eye - from)) * (width * 0.5f);
    Vec3 p[4] = {from - side, from + side, to - side, to + side};
    float a[4] = {a0, a0, a1, a1};
    float v[16];
    for (int i = 0; i < 4; ++i) {
        v[i * 4] = p[i].x;
        v[i * 4 + 1] = p[i].y;
        v[i * 4 + 2] = p[i].z;
        v[i * 4 + 3] = a[i];
    }
    drawStrip(viewProj, v, rgb);
}

void Renderer::drawQuad(const Mat4& viewProj, const Vec3& c, const Vec3& right, const Vec3& up, float w, float h,
                        const float rgb[3], float alpha) {
    Vec3 r = right * (w * 0.5f), u = up * (h * 0.5f);
    Vec3 p[4] = {c - r - u, c + r - u, c - r + u, c + r + u};
    float v[16];
    for (int i = 0; i < 4; ++i) {
        v[i * 4] = p[i].x;
        v[i * 4 + 1] = p[i].y;
        v[i * 4 + 2] = p[i].z;
        v[i * 4 + 3] = alpha;
    }
    drawStrip(viewProj, v, rgb);
}

GLuint Renderer::createTexture2D(int w, int h, const void* rgba, bool srgb) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void Renderer::updateTexture2D(GLuint tex, int w, int h, const void* rgba) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

void Renderer::attachDepth(int w, int h) {
    long long key = ((long long)w << 32) | (unsigned)h;
    GLuint& rb = depthRbs_[key];
    if (!rb) {
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
    }
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
}

void Renderer::uploadHand(int slot, const float* posNrm, int vertexCount, const uint16_t* idx, int indexCount,
                          const float* capture) {
    if (slot < 0 || slot >= kHandSlots) return;
    if (!handVao_[slot]) {
        glGenVertexArrays(1, &handVao_[slot]);
        glGenBuffers(1, &handVbo_[slot]);
        glGenBuffers(1, &handCapVbo_[slot]);
        glGenBuffers(1, &handIbo_[slot]);
    }
    glBindVertexArray(handVao_[slot]);
    glBindBuffer(GL_ARRAY_BUFFER, handVbo_[slot]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 6 * vertexCount, posNrm, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void*)12);
    if (capture) {
        glBindBuffer(GL_ARRAY_BUFFER, handCapVbo_[slot]);
        glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 3 * vertexCount, capture, GL_STREAM_DRAW);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
    } else {
        // the capture position is the current one
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
    }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, handIbo_[slot]);
    if (handIndexCount_[slot] != indexCount) {
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(uint16_t) * indexCount, idx, GL_STATIC_DRAW);
        handIndexCount_[slot] = indexCount;
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Renderer::setDeskClip(bool on, const Vec3& center, const Vec3& axisX, const Vec3& axisZ, float halfW,
                           float halfD) {
    deskClipOn_ = on;
    deskC_ = center;
    deskX_ = axisX;
    deskZ_ = axisZ;
    deskHalfW_ = halfW;
    deskHalfD_ = halfD;
}

void Renderer::drawHand(int slot, const Mat4& viewProj, const Vec3& eye, const Vec3& wrist, const Vec3& fwd, float alpha,
                        const HandCamera* cams, int camCount) {
    if (slot < 0 || slot >= kHandSlots || !handVao_[slot] || !handIndexCount_[slot]) return;
    glUseProgram(progHand_);
    glUniformMatrix4fv(uHandVP_, 1, GL_FALSE, viewProj.m);
    glUniform3f(uHandEye_, eye.x, eye.y, eye.z);
    glUniform3f(uHandWrist_, wrist.x, wrist.y, wrist.z);
    glUniform3f(uHandFwd_, fwd.x, fwd.y, fwd.z);
    glUniform1f(uHandAlpha_, alpha);
    int n = 0;
    for (int i = 0; cams && i < camCount && i < 2; ++i) {
        const HandCamera& c = cams[i];
        if (!c.tex) continue;
        const char* r = n ? "uCamR1" : "uCamR0";
        glUniformMatrix3fv(uHandU_[r], 1, GL_FALSE, c.rot);
        glUniform3f(uHandU_[n ? "uCamP1" : "uCamP0"], c.pos.x, c.pos.y, c.pos.z);
        glUniform4f(uHandU_[n ? "uCamK1" : "uCamK0"], c.fx, c.fy, c.cx, c.cy);
        glActiveTexture(GL_TEXTURE0 + n);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, c.tex);
        ++n;
    }
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(uHandU_["uCamN"], n);
    Vec3 dn = normalize(cross(deskZ_, deskX_));
    glUniform4f(uHandU_["uDeskC"], deskC_.x, deskC_.y, deskC_.z, deskClipOn_ ? 1.0f : 0.0f);
    glUniform3f(uHandU_["uDeskX"], deskX_.x, deskX_.y, deskX_.z);
    glUniform3f(uHandU_["uDeskZ"], deskZ_.x, deskZ_.y, deskZ_.z);
    glUniform3f(uHandU_["uDeskN"], dn.x, dn.y, dn.z);
    glUniform2f(uHandU_["uDeskHalf"], deskHalfW_, deskHalfD_);
    glBindVertexArray(handVao_[slot]);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    // depth only first, then the nearest surface blended: no inner faces showing through
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDrawElements(GL_TRIANGLES, handIndexCount_[slot], GL_UNSIGNED_SHORT, 0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawElements(GL_TRIANGLES, handIndexCount_[slot], GL_UNSIGNED_SHORT, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(0);
}
