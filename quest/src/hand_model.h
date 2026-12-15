// MirRoar Quest client - the runtime's own hand mesh (XR_FB_hand_tracking_mesh, the same model the
// Quest system draws), skinned on the CPU to the tracked joints every frame.
#pragma once
#include <openxr/openxr.h>

#include <vector>

#include "common.h"

class HandModel {
public:
    // Reads the mesh for this hand tracker. False when the runtime has no mesh.
    bool load(PFN_xrGetHandMeshFB getMesh, XrHandTrackerEXT tracker);
    bool loaded() const { return !indices_.empty(); }

    // Poses the mesh on the joints (app space). scale = XrHandTrackingScaleFB::currentOutput.
    void skin(const XrHandJointLocationEXT* joints, float scale);
    // Positions only (3 floats per vertex), e.g. for the hand as it was at another time.
    void skinPositions(const XrHandJointLocationEXT* joints, float scale, std::vector<float>& out) const;

    size_t vertexCount() const { return pos_.size(); }
    const std::vector<uint16_t>& indices() const { return indices_; }
    // Interleaved position + normal (6 floats per vertex), ready for a vertex buffer.
    const std::vector<float>& interleaved() const { return interleaved_; }
    const std::vector<Pose>& bindPoses() const { return bind_; }  // rest pose of each joint

private:
    std::vector<Pose> bind_, invBind_;
    std::vector<XrVector3f> pos0_, nrm0_;
    std::vector<XrVector4sFB> blendIdx_;
    std::vector<XrVector4f> blendW_;
    std::vector<uint16_t> indices_;
    std::vector<Vec3> pos_, nrm_;
    std::vector<float> interleaved_;
};
