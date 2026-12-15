#include "camera.h"

#include <cmath>
#include <Eigen/Geometry>
#include "../utils/formatter.hpp"
#include <spdlog/spdlog.h>

#include "../utils/math.hpp"

using Eigen::Affine3f;
using Eigen::Matrix3f;
using Eigen::Matrix4f;
using Eigen::Vector3f;
using Eigen::Vector4f;

Camera::Camera(
    const Eigen::Vector3f& position, const Eigen::Vector3f& target, float near_plane,
    float far_plane, float fov_y_degrees, float aspect_ratio
) :
    position(position), target(target), near_plane(near_plane), far_plane(far_plane),
    fov_y_degrees(fov_y_degrees), aspect_ratio(aspect_ratio)
{
    world_up.x() = 0.0f;
    world_up.y() = 1.0f;
    world_up.z() = 0.0f;
}

Matrix4f Camera::view()
{
    // Compute the inverted view direction, up and right vectors related to
    // the camera itself.
    Vector3f inv_direction = (position - target).normalized();
    Vector3f right         = (world_up).cross(inv_direction).normalized();
    Vector3f up            = inv_direction.cross(right);
    // The view matrix is multiplication of a rotation and a translation
    // matrices: rotation represented by [right, up, inv_direction]^T and
    // translation represented by -position.
    Matrix4f view_matrix          = Matrix4f::Identity();
    view_matrix.block<1, 3>(0, 0) = right;
    view_matrix.block<1, 3>(1, 0) = up;
    view_matrix.block<1, 3>(2, 0) = inv_direction;
    view_matrix(0, 3)             = -right.dot(position);
    view_matrix(1, 3)             = -up.dot(position);
    view_matrix(2, 3)             = -inv_direction.dot(position);
    return view_matrix;
}

Matrix4f Camera::projection()
{
     //先将垂直视角从角度转换为弧度。
    const float fov_y = radians(fov_y_degrees);
    const float tan_half_fov = std::tan(fov_y / 2.0f);

    const float n = near_plane;
    const float f = far_plane;

    // 未填写的元素均为 0，包括右下角元素。
    Matrix4f P = Matrix4f::Zero();

    // 控制水平和垂直方向的投影范围。
    P(0, 0) = 1.0f / (aspect_ratio * tan_half_fov);
    P(1, 1) = 1.0f / tan_half_fov;

    // 将观察空间中的远近平面映射到标准深度范围。
    P(2, 2) = -(f + n) / (f - n);
    P(2, 3) = -(2.0f * f * n) / (f - n);

    // 使齐次坐标 w = -z，透视除法后产生近大远小。
    P(3, 2) = -1.0f;

    return P;
}
