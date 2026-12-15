#include "hand_model.h"

bool HandModel::load(PFN_xrGetHandMeshFB getMesh, XrHandTrackerEXT tracker) {
    if (!getMesh || !tracker) return false;
    XrHandTrackingMeshFB m{XR_TYPE_HAND_TRACKING_MESH_FB};
    if (XR_FAILED(getMesh(tracker, &m)) || !m.vertexCountOutput || !m.indexCountOutput || !m.jointCountOutput)
        return false;
    std::vector<XrPosef> bind(m.jointCountOutput);
    std::vector<float> radii(m.jointCountOutput);
    std::vector<XrHandJointEXT> parents(m.jointCountOutput);
    pos0_.resize(m.vertexCountOutput);
    nrm0_.resize(m.vertexCountOutput);
    std::vector<XrVector2f> uvs(m.vertexCountOutput);
    blendIdx_.resize(m.vertexCountOutput);
    blendW_.resize(m.vertexCountOutput);
    std::vector<int16_t> idx(m.indexCountOutput);
    m.jointCapacityInput = m.jointCountOutput;
    m.jointBindPoses = bind.data();
    m.jointRadii = radii.data();
    m.jointParents = parents.data();
    m.vertexCapacityInput = m.vertexCountOutput;
    m.vertexPositions = pos0_.data();
    m.vertexNormals = nrm0_.data();
    m.vertexUVs = uvs.data();
    m.vertexBlendIndices = blendIdx_.data();
    m.vertexBlendWeights = blendW_.data();
    m.indexCapacityInput = m.indexCountOutput;
    m.indices = idx.data();
    if (XR_FAILED(getMesh(tracker, &m))) return false;
    bind_.resize(bind.size());
    invBind_.resize(bind.size());
    for (size_t i = 0; i < bind.size(); ++i) {
        bind_[i] = Pose(bind[i]);
        invBind_[i] = inverse(bind_[i]);
    }
    indices_.assign(idx.begin(), idx.end());
    pos_.resize(pos0_.size());
    nrm_.resize(pos0_.size());
    interleaved_.resize(pos0_.size() * 6);
    LOGI("hand mesh: %zu vertices, %zu triangles, %zu joints", pos0_.size(), indices_.size() / 3, bind.size());
    return true;
}

void HandModel::skin(const XrHandJointLocationEXT* joints, float scale) {
    if (!loaded()) return;
    if (!(scale > 0.3f && scale < 3.0f)) scale = 1.0f;
    // per joint: bind space -> current pose, with the hand size applied in bind space
    const size_t nj = invBind_.size();
    std::vector<Pose> skinPose(nj);
    for (size_t j = 0; j < nj && j < XR_HAND_JOINT_COUNT_EXT; ++j) skinPose[j] = Pose(joints[j].pose);
    for (size_t v = 0; v < pos0_.size(); ++v) {
        Vec3 p(0, 0, 0), n(0, 0, 0);
        const XrVector4sFB& bi = blendIdx_[v];
        const XrVector4f& bw = blendW_[v];
        const int16_t ids[4] = {bi.x, bi.y, bi.z, bi.w};
        const float ws[4] = {bw.x, bw.y, bw.z, bw.w};
        for (int k = 0; k < 4; ++k) {
            if (ws[k] <= 0 || ids[k] < 0 || (size_t)ids[k] >= nj) continue;
            const Pose& ib = invBind_[ids[k]];
            const Pose& jp = skinPose[ids[k]];
            Vec3 local = transformPoint(ib, Vec3(pos0_[v])) * scale;
            p = p + transformPoint(jp, local) * ws[k];
            n = n + rotate(jp.q, rotate(ib.q, Vec3(nrm0_[v]))) * ws[k];
        }
        pos_[v] = p;
        nrm_[v] = normalize(n);
        float* o = &interleaved_[v * 6];
        o[0] = p.x, o[1] = p.y, o[2] = p.z, o[3] = nrm_[v].x, o[4] = nrm_[v].y, o[5] = nrm_[v].z;
    }
}

void HandModel::skinPositions(const XrHandJointLocationEXT* joints, float scale, std::vector<float>& out) const {
    out.resize(pos0_.size() * 3);
    if (!loaded()) return;
    if (!(scale > 0.3f && scale < 3.0f)) scale = 1.0f;
    const size_t nj = invBind_.size();
    std::vector<Pose> skinPose(nj);
    for (size_t j = 0; j < nj && j < XR_HAND_JOINT_COUNT_EXT; ++j) skinPose[j] = Pose(joints[j].pose);
    for (size_t v = 0; v < pos0_.size(); ++v) {
        Vec3 p(0, 0, 0);
        const XrVector4sFB& bi = blendIdx_[v];
        const XrVector4f& bw = blendW_[v];
        const int16_t ids[4] = {bi.x, bi.y, bi.z, bi.w};
        const float ws[4] = {bw.x, bw.y, bw.z, bw.w};
        for (int k = 0; k < 4; ++k) {
            if (ws[k] <= 0 || ids[k] < 0 || (size_t)ids[k] >= nj) continue;
            Vec3 local = transformPoint(invBind_[ids[k]], Vec3(pos0_[v])) * scale;
            p = p + transformPoint(skinPose[ids[k]], local) * ws[k];
        }
        out[v * 3] = p.x, out[v * 3 + 1] = p.y, out[v * 3 + 2] = p.z;
    }
}
