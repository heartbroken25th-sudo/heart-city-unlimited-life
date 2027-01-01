#pragma once

#include "engine/math/math3d.h"

#include <algorithm>
#include <cmath>

namespace hc {

class Camera {
public:
    Camera()
        : target_(0.0f, 0.0f, 0.0f),
          yawRadians_(0.0f),
          pitchRadians_(0.35f),
          distance_(7.0f),
          fovDegrees_(60.0f),
          nearPlane_(0.1f),
          farPlane_(250.0f) {}

    void setTarget(const Vec3& target) {
        target_ = target;
    }

    void rotate(float deltaYaw, float deltaPitch) {
        yawRadians_ += deltaYaw;
        pitchRadians_ += deltaPitch;

        const float kPi = 3.14159265f;
        const float minPitch = -0.15f;
        const float maxPitch =  1.25f;  // ~71 degrees above horizontal

        if (pitchRadians_ < minPitch) pitchRadians_ = minPitch;
        if (pitchRadians_ > maxPitch) pitchRadians_ = maxPitch;

        // Keep yaw in [-pi, pi] to avoid floating point drift.
        while (yawRadians_ >  kPi) yawRadians_ -= 2.0f * kPi;
        while (yawRadians_ < -kPi) yawRadians_ += 2.0f * kPi;
    }

    void zoom(float deltaDistance) {
        distance_ += deltaDistance;
        if (distance_ < 2.0f)  distance_ = 2.0f;
        if (distance_ > 25.0f) distance_ = 25.0f;
    }

    void setDistance(float d) {
        distance_ = std::max(2.0f, std::min(d, 25.0f));
    }

    void setFovDegrees(float fov) {
        fovDegrees_ = std::max(30.0f, std::min(fov, 100.0f));
    }

    Vec3 getTarget() const { return target_; }
    float getYaw() const { return yawRadians_; }
    float getPitch() const { return pitchRadians_; }
    float getDistance() const { return distance_; }

    Vec3 getEyePosition() const {
        float horizontal = distance_ * std::cos(pitchRadians_);
        float vertical   = distance_ * std::sin(pitchRadians_);

        Vec3 eye;
        eye.x = target_.x - std::sin(yawRadians_) * horizontal;
        eye.y = target_.y + vertical;
        eye.z = target_.z - std::cos(yawRadians_) * horizontal;
        return eye;
    }

    Mat4 getViewMatrix() const {
        Vec3 eye = getEyePosition();
        return lookAt(eye, target_, Vec3(0.0f, 1.0f, 0.0f));
    }

    Mat4 getProjectionMatrix(float aspect) const {
        const float kPi = 3.14159265f;
        float fovRadians = fovDegrees_ * kPi / 180.0f;
        return perspective(fovRadians, aspect, nearPlane_, farPlane_);
    }

private:
    Vec3  target_;
    float yawRadians_;
    float pitchRadians_;
    float distance_;
    float fovDegrees_;
    float nearPlane_;
    float farPlane_;
};

}  // namespace hc
