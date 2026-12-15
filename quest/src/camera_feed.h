// MirRoar Quest client - the headset's passthrough RGB cameras (Meta Passthrough Camera API through
// the NDK Camera2 API), streamed into GPU-sampleable images. Used to paint the real hands on the
// hand model. Needs android.permission.CAMERA + horizonos.permission.HEADSET_CAMERA (Horizon OS 74+).
#pragma once
#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <media/NdkImageReader.h>

#include <atomic>
#include <string>

#include "common.h"

struct CameraCalib {
    Quat rot;    // lens pose rotation, as reported (x, y, z, w)
    Vec3 trans;  // lens position relative to the head, meters
    float fx = 0, fy = 0, cx = 0, cy = 0;  // intrinsics normalized by the image size
};

class PassthroughCameras {
public:
    static constexpr int kSize = 1280;  // square stream, the whole sensor scaled down
    ~PassthroughCameras() { stop(); }
    bool start();  // opens the left (0) and right (1) cameras; false when there are none
    void stop();
    bool running() const { return running_; }
    bool has(int i) const { return i >= 0 && i < 2 && cams_[i].session; }
    const CameraCalib& calib(int i) const { return cams_[i].calib; }
    // Newest image of camera i since the last call (nullptr if none). The caller deletes it.
    AImage* acquire(int i);
    bool failed() const { return failed_; }

private:
    struct Cam {
        std::string id;
        CameraCalib calib;
        ACameraDevice* dev = nullptr;
        AImageReader* reader = nullptr;
        ANativeWindow* window = nullptr;
        ACaptureSessionOutputContainer* outputs = nullptr;
        ACaptureSessionOutput* output = nullptr;
        ACameraOutputTarget* target = nullptr;
        ACaptureRequest* request = nullptr;
        ACameraCaptureSession* session = nullptr;
    };
    bool open(Cam& c);
    void close(Cam& c);
    ACameraManager* mgr_ = nullptr;
    Cam cams_[2];
    bool running_ = false;
    std::atomic<bool> failed_{false};
};
