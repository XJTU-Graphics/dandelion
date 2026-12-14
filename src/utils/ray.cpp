#include "ray.h"

#include <cmath>
#include <algorithm>
#include <array>

#include <Eigen/Dense>
#include <spdlog/spdlog.h>

#include "../utils/math.hpp"

using Eigen::Matrix3f;
using Eigen::Matrix4f;
using Eigen::Vector2f;
using Eigen::Vector3f;
using Eigen::Vector4f;
using std::array;
using std::abs;
using std::numeric_limits;
using std::optional;
using std::size_t;

constexpr float infinity = 1e5f;
constexpr float eps      = 1e-5f;

Intersection::Intersection() : t(numeric_limits<float>::infinity()), face_index(0)
{
}

Ray generate_ray(int width, int height, int x, int y, Camera& camera, float depth)
{
    // The preview camera uses a parallel projection (see `Camera::projection`), so every pixel
    // shares the same ray direction and only the origin moves across the image plane.
    const float w = static_cast<float>(std::max(1, width));
    const float h = static_cast<float>(std::max(1, height));
    // Map the pixel (whose origin is the top-left corner) to normalised device coordinates.
    const float ndc_x = 2.0f * (static_cast<float>(x) + 0.5f) / w - 1.0f;
    const float ndc_y = 1.0f - 2.0f * (static_cast<float>(y) + 0.5f) / h;

    // The extents must match `Camera::projection`, which scales by the distance to the target
    // rather than by the depth of the image plane, otherwise the click would be offset.
    const float distance_to_target = (camera.target - camera.position).norm();
    const float top =
        distance_to_target * std::tan(0.5f * radians(camera.fov_y_degrees));
    const float right = top * camera.aspect_ratio;

    const Matrix4f inverse_view = camera.view().inverse();
    const Vector4f view_point(ndc_x * right, ndc_y * top, -depth, 1.0f);
    const Vector3f origin    = (inverse_view * view_point).head<3>();
    const Vector3f direction = (camera.target - camera.position).normalized();
    return {origin, direction};
}

optional<Intersection> ray_triangle_intersect(const Ray& ray, const Mesh& mesh, size_t index)
{
    // Möller-Trumbore ray-triangle intersection, in the coordinate system of `mesh`.
    // The triangle is given by its three counterclockwise vertices a, b and c.
    const array<unsigned int, 3>& face = mesh.faces[index];
    const Vector3f&              a      = mesh.positions[face[0]];
    const Vector3f&              b      = mesh.positions[face[1]];
    const Vector3f&              c      = mesh.positions[face[2]];

    const Vector3f          ab    = b - a;
    const Vector3f          ac    = c - a;
    const Vector3f&         o     = ray.origin;
    const Vector3f&         d     = ray.direction;
    // P = d × (c - a), computed with the triple product so that it is evaluated once.
    const Vector3f          p_vec = d.cross(c - a);
    const float             det   = ab.dot(p_vec);
    // The ray is parallel to the triangle when the determinant is (almost) zero.
    if (std::abs(det) < eps) {
        return std::nullopt;
    }
    const float inv_det = 1.0f / det;
    // T = o - a
    const Vector3f          t_vec = o - a;
    // Solve the barycentric coordinate β of b, then γ of c and α = 1 - β - γ of a.
    const float             beta  = t_vec.dot(p_vec) * inv_det;
    if (beta < 0.0f) {
        return std::nullopt;
    }
    // Q = t × (b - a)
    const Vector3f q_vec = t_vec.cross(b - a);
    const float    gamma = d.dot(q_vec) * inv_det;
    if (gamma < 0.0f || beta + gamma > 1.0f) {
        return std::nullopt;
    }
    const float t = ac.dot(q_vec) * inv_det;
    if (t < eps) {
        // The hit point is behind the ray origin, or too close to it to be trusted.
        return std::nullopt;
    }

    Intersection result;
    result.t                = t;
    result.face_index       = index;
    result.barycentric_coord = Vector3f(1.0f - beta - gamma, beta, gamma);
    result.normal           = ab.cross(ac).normalized();
    return result;
}

optional<Intersection> naive_intersect(const Ray& ray, const Mesh& mesh, const Matrix4f model)
{
    // The model matrix of an object is the identity in Dandelion, but a general transform is
    // still handled: the ray is moved into the model coordinate system of the mesh.
    const Matrix4f inverse_model = model.inverse();
    Ray            local_ray;
    local_ray.origin    = (inverse_model * ray.origin.homogeneous()).head<3>();
    local_ray.direction = (inverse_model * ray.direction.homogeneous().head<4>()).head<3>();

    optional<Intersection> closest;
    for (size_t i = 0; i < mesh.faces.size(); ++i) {
        optional<Intersection> result = ray_triangle_intersect(local_ray, mesh, i);
        if (!result.has_value()) {
            continue;
        }
        if (!closest.has_value() || result.value().t < closest.value().t) {
            closest = result;
        }
    }
    // Ensure result.t is strictly less than the constant `infinity`.
    if (!closest.has_value() || !(closest.value().t - infinity < -eps)) {
        return std::nullopt;
    }
    return closest;
}
