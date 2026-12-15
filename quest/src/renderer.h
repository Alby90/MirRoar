// MirRoar Quest client - GL ES 3 drawing helpers (all output is linear; swapchains are sRGB).
#pragma once
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <map>
#include <string>
#include "common.h"

// One passthrough camera image used to paint the real hands on the hand model.
struct HandCamera {
    GLuint tex = 0;      // external (OES) texture, 0 = none
    float rot[9] = {};   // world -> camera optical frame (x right, y down, z forward), column-major
    Vec3 pos;            // camera position, world
    float fx = 0, fy = 0, cx = 0, cy = 0;  // normalized intrinsics
};

enum EnvMode { ENV_PASSTHROUGH = 0, ENV_STUDIO = 1, ENV_SPACE = 2, ENV_DARK = 3, ENV_COUNT = 4 };

class Renderer {
public:
    bool init();
    GLuint framebufferFor(GLuint colorTex);
    void forgetFramebuffer(GLuint colorTex);  // call before the texture goes away (swapchain destroyed)

    // Screen content pass (into the screen swapchain)
    void drawVideo(GLuint externalTex, float uMax, float vMax);
    void drawTexture(GLuint tex2D, float x0, float y0, float x1, float y1);  // NDC rect, alpha-blended

    // Eye pass (into the projection swapchain)
    void drawEnvironment(EnvMode mode, const Mat4& viewProj, const Vec3& eye, float floorY, float time);
    // Camera-facing strip from `from` to `to`; alpha fades from a0 to a1.
    void drawRay(const Mat4& viewProj, const Vec3& eye, const Vec3& from, const Vec3& to, float width,
                 const float rgb[3], float a0, float a1);
    // Flat rectangle in world space.
    void drawQuad(const Mat4& viewProj, const Vec3& center, const Vec3& right, const Vec3& up, float w, float h,
                  const float rgb[3], float alpha);

    // Depth buffer for the bound framebuffer (one per size, shared), cleared by the caller.
    void attachDepth(int w, int h);
    // Hand model: upload the skinned mesh of one hand (slot 0/1) once per frame, then draw it per eye.
    // Translucent, lighter at the silhouette, fading out from the wrist along `fwd` (Meta-like look).
    // capture (optional): 3 floats per vertex, where the hand was when the camera image was taken.
    static constexpr int kHandSlots = 3;  // left, right, spare (calibration view)
    void uploadHand(int slot, const float* posNrm, int vertexCount, const uint16_t* idx, int indexCount,
                    const float* capture = nullptr);
    // cams: painted with the camera images (first one preferred) instead of the model look.
    void drawHand(int slot, const Mat4& viewProj, const Vec3& eye, const Vec3& wrist, const Vec3& fwd, float alpha,
                  const HandCamera* cams = nullptr, int camCount = 0);
    // Hands are not drawn where the passthrough desk window is behind them (axes: unit, in its plane).
    void setDeskClip(bool on, const Vec3& center, const Vec3& axisX, const Vec3& axisZ, float halfW, float halfD);

    static GLuint createTexture2D(int w, int h, const void* rgba, bool srgb);
    static void updateTexture2D(GLuint tex, int w, int h, const void* rgba);

private:
    GLuint progVideo_ = 0, progTex_ = 0, progEnv_ = 0, progRay_ = 0;
    GLint uVideoScale_ = -1, uTexRect_ = -1, uEnvInvVP_ = -1, uEnvEye_ = -1, uEnvMode_ = -1, uEnvFloor_ = -1,
          uEnvTime_ = -1, uRayVP_ = -1, uRayColor_ = -1;
    GLuint vao_ = 0, rayVbo_ = 0;
    GLuint progHand_ = 0;
    GLint uHandVP_ = -1, uHandEye_ = -1, uHandWrist_ = -1, uHandFwd_ = -1, uHandAlpha_ = -1;
    GLuint handVao_[kHandSlots] = {}, handVbo_[kHandSlots] = {}, handCapVbo_[kHandSlots] = {}, handIbo_[kHandSlots] = {};
    int handIndexCount_[kHandSlots] = {};
    std::map<std::string, GLint> uHandU_;
    bool deskClipOn_ = false;
    Vec3 deskC_, deskX_{1, 0, 0}, deskZ_{0, 0, 1};
    float deskHalfW_ = 0, deskHalfD_ = 0;
    std::map<long long, GLuint> depthRbs_;
    void drawStrip(const Mat4& viewProj, const float* verts4x4, const float rgb[3]);
    std::map<GLuint, GLuint> fbos_;
};
