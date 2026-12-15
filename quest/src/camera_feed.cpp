#include "camera_feed.h"

#include <android/hardware_buffer.h>

#include <cstdlib>
#include <cstring>

namespace {
// Meta vendor tags (com.meta.extra_metadata.*)
constexpr uint32_t kTagCameraSource = 0x80004d00;  // 0 = passthrough RGB camera
constexpr uint32_t kTagPosition = 0x80004d01;      // 0 = left, 1 = right

void onDisconnected(void* ctx, ACameraDevice*) {
    ((std::atomic<bool>*)ctx)->store(true);
    LOGW("camera disconnected");
}
void onError(void* ctx, ACameraDevice*, int err) {
    ((std::atomic<bool>*)ctx)->store(true);
    LOGW("camera error %d", err);
}
void onSessionNop(void*, ACameraCaptureSession*) {}
}  // namespace

bool PassthroughCameras::start() {
    if (running_) return true;
    failed_ = false;
    mgr_ = ACameraManager_create();
    if (!mgr_) return false;
    ACameraIdList* ids = nullptr;
    if (ACameraManager_getCameraIdList(mgr_, &ids) != ACAMERA_OK || !ids) {
        stop();
        return false;
    }
    for (int k = 0; k < ids->numCameras; ++k) {
        const char* id = ids->cameraIds[k];
        ACameraMetadata* m = nullptr;
        if (ACameraManager_getCameraCharacteristics(mgr_, id, &m) != ACAMERA_OK || !m) continue;
        ACameraMetadata_const_entry e{};
        int source = -1, pos = -1;
        if (ACameraMetadata_getConstEntry(m, kTagCameraSource, &e) == ACAMERA_OK && e.count) source = e.data.u8[0];
        if (ACameraMetadata_getConstEntry(m, kTagPosition, &e) == ACAMERA_OK && e.count) pos = e.data.u8[0];
        if (source < 0 && pos < 0) {  // no vendor tags: the documented ids
            if (!strcmp(id, "50")) source = 0, pos = 0;
            if (!strcmp(id, "51")) source = 0, pos = 1;
        }
        if (source != 0 || pos < 0 || pos > 1 || !cams_[pos].id.empty()) {
            ACameraMetadata_free(m);
            continue;
        }
        CameraCalib c;
        float activeW = 0, activeH = 0;
        if (ACameraMetadata_getConstEntry(m, ACAMERA_SENSOR_INFO_ACTIVE_ARRAY_SIZE, &e) == ACAMERA_OK && e.count >= 4) {
            activeW = (float)e.data.i32[2];
            activeH = (float)e.data.i32[3];
        }
        bool ok = activeW > 0 && activeH > 0;
        if (ACameraMetadata_getConstEntry(m, ACAMERA_LENS_POSE_ROTATION, &e) == ACAMERA_OK && e.count >= 4)
            c.rot = Quat(e.data.f[0], e.data.f[1], e.data.f[2], e.data.f[3]);
        else ok = false;
        if (ACameraMetadata_getConstEntry(m, ACAMERA_LENS_POSE_TRANSLATION, &e) == ACAMERA_OK && e.count >= 3)
            c.trans = Vec3(e.data.f[0], e.data.f[1], e.data.f[2]);
        else ok = false;
        if (ACameraMetadata_getConstEntry(m, ACAMERA_LENS_INTRINSIC_CALIBRATION, &e) == ACAMERA_OK && e.count >= 4) {
            // the stream is the full (square) sensor scaled: normalized intrinsics are the same
            c.fx = e.data.f[0] / activeW;
            c.fy = e.data.f[1] / activeH;
            c.cx = e.data.f[2] / activeW;
            c.cy = e.data.f[3] / activeH;
        } else {
            ok = false;
        }
        ACameraMetadata_free(m);
        if (!ok) continue;
        cams_[pos].id = id;
        cams_[pos].calib = c;
        LOGI("passthrough camera %s (%s): f %.3f c %.3f %.3f  t %.4f %.4f %.4f  q %.4f %.4f %.4f %.4f", id,
             pos ? "right" : "left", c.fx, c.cx, c.cy, c.trans.x, c.trans.y, c.trans.z, c.rot.x, c.rot.y, c.rot.z,
             c.rot.w);
    }
    ACameraManager_deleteCameraIdList(ids);
    int opened = 0;
    for (auto& c : cams_)
        if (!c.id.empty() && open(c)) ++opened;
    if (!opened) {
        stop();
        return false;
    }
    running_ = true;
    return true;
}

bool PassthroughCameras::open(Cam& c) {
    static ACameraDevice_StateCallbacks devCb;
    devCb.context = &failed_;
    devCb.onDisconnected = onDisconnected;
    devCb.onError = onError;
    camera_status_t st = ACameraManager_openCamera(mgr_, c.id.c_str(), &devCb, &c.dev);
    if (st != ACAMERA_OK) {
        LOGW("camera %s: open failed %d", c.id.c_str(), st);
        c.dev = nullptr;
        return false;
    }
    if (AImageReader_newWithUsage(kSize, kSize, AIMAGE_FORMAT_PRIVATE, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 6,
                                  &c.reader) != AMEDIA_OK) {
        LOGW("camera %s: image reader failed", c.id.c_str());
        close(c);
        return false;
    }
    AImageReader_getWindow(c.reader, &c.window);
    ACaptureSessionOutputContainer_create(&c.outputs);
    ACaptureSessionOutput_create(c.window, &c.output);
    ACaptureSessionOutputContainer_add(c.outputs, c.output);
    ACameraOutputTarget_create(c.window, &c.target);
    if (ACameraDevice_createCaptureRequest(c.dev, TEMPLATE_PREVIEW, &c.request) != ACAMERA_OK) {
        close(c);
        return false;
    }
    ACaptureRequest_addTarget(c.request, c.target);
    static ACameraCaptureSession_stateCallbacks sessCb;
    sessCb.context = nullptr;
    sessCb.onClosed = onSessionNop;
    sessCb.onReady = onSessionNop;
    sessCb.onActive = onSessionNop;
    if (ACameraDevice_createCaptureSession(c.dev, c.outputs, &sessCb, &c.session) != ACAMERA_OK) {
        LOGW("camera %s: session failed", c.id.c_str());
        c.session = nullptr;
        close(c);
        return false;
    }
    if (ACameraCaptureSession_setRepeatingRequest(c.session, nullptr, 1, &c.request, nullptr) != ACAMERA_OK) {
        LOGW("camera %s: repeating request failed", c.id.c_str());
        close(c);
        return false;
    }
    LOGI("camera %s streaming %dx%d", c.id.c_str(), kSize, kSize);
    return true;
}

void PassthroughCameras::close(Cam& c) {
    if (c.session) {
        ACameraCaptureSession_stopRepeating(c.session);
        ACameraCaptureSession_close(c.session);
        c.session = nullptr;
    }
    if (c.request) ACaptureRequest_free(c.request), c.request = nullptr;
    if (c.target) ACameraOutputTarget_free(c.target), c.target = nullptr;
    if (c.outputs) ACaptureSessionOutputContainer_free(c.outputs), c.outputs = nullptr;
    if (c.output) ACaptureSessionOutput_free(c.output), c.output = nullptr;
    if (c.dev) ACameraDevice_close(c.dev), c.dev = nullptr;
    if (c.reader) AImageReader_delete(c.reader), c.reader = nullptr;
    c.window = nullptr;
}

void PassthroughCameras::stop() {
    for (auto& c : cams_) {
        close(c);
        c.id.clear();
    }
    if (mgr_) ACameraManager_delete(mgr_), mgr_ = nullptr;
    running_ = false;
}

AImage* PassthroughCameras::acquire(int i) {
    if (!has(i) || !cams_[i].reader) return nullptr;
    AImage* img = nullptr;
    if (AImageReader_acquireLatestImage(cams_[i].reader, &img) != AMEDIA_OK) return nullptr;
    return img;
}
