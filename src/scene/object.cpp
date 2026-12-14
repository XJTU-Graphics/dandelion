#include "object.h"

#include <array>
#include <cmath>
#include <optional>
#include <format>

#include "../utils/ray.h"
#include "../utils/rendering.hpp"
#include "../simulation/solver.h"
#include "../utils/logger.h"
#include "../utils/math.hpp"

using Eigen::Matrix4f;
using Eigen::Quaternionf;
using Eigen::Vector3f;
using std::array;
using std::make_unique;
using std::optional;
using std::string;
using std::vector;

bool   Object::BVH_for_collision = false;
size_t Object::next_available_id = 0;
std::function<KineticState(const KineticState&, const KineticState&)> Object::step =
    forward_euler_step;

Object::Object(const string& object_name) :
    name(object_name), center(0.0f, 0.0f, 0.0f), scaling(1.0f, 1.0f, 1.0f),
    rotation(1.0f, 0.0f, 0.0f, 0.0f), velocity(0.0f, 0.0f, 0.0f), force(0.0f, 0.0f, 0.0f),
    mass(1.0f)
{
    visible  = true;
    modified = false;
    id       = next_available_id;
    ++next_available_id;
    material = make_unique<PhongMaterial>(
        Vector3f(0.0f, 0.0f, 0.0f), default_face_color, Vector3f(0.0f, 0.0f, 0.0f), 10.0f
    );
    bvh                      = make_unique<BVH>(mesh);
    BVH_boxes.name           = "BVH";
    BVH_boxes.color          = highlight_wireframe_color;
    const string logger_name = std::format("{} (Object ID: {})", name, id);
    logger                   = get_logger(logger_name);
}

Matrix4f Object::model() const
{
    // 第一步: 将四元数表示的旋转转换为 ZYX 欧拉角 (角度制)
    const Quaternionf& r = rotation;
    auto [x_angle, y_angle, z_angle] =
        quaternion_to_ZYX_euler(r.w(), r.x(), r.y(), r.z());
    // 将角度转换为弧度
    const float x_angle_rad = radians(x_angle);
    const float y_angle_rad = radians(y_angle);
    const float z_angle_rad = radians(z_angle);
    // 第二步: 使用欧拉角(弧度制)构建旋转矩阵
    Eigen::Matrix4f rotationMatrix = Eigen::Matrix4f::Identity();
    Eigen::Matrix4f rotationX = Eigen::Matrix4f::Identity();
    Eigen::Matrix4f rotationY = Eigen::Matrix4f::Identity();
    Eigen::Matrix4f rotationZ = Eigen::Matrix4f::Identity();
    // 设置绕x轴的旋转矩阵
    rotationX <<
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, std::cos(x_angle_rad), -std::sin(x_angle_rad), 0.0f,
        0.0f, std::sin(x_angle_rad), std::cos(x_angle_rad), 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f;
    // 设置绕y轴的旋转矩阵
    rotationY <<
        std::cos(y_angle_rad), 0.0f, std::sin(y_angle_rad), 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        -std::sin(y_angle_rad), 0.0f, std::cos(y_angle_rad), 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f;
    // 设置绕z轴的旋转矩阵
    rotationZ <<
        std::cos(z_angle_rad), -std::sin(z_angle_rad), 0.0f, 0.0f,
        std::sin(z_angle_rad), std::cos(z_angle_rad), 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f;
    // 将三个旋转矩阵组合成一个完整的旋转矩阵
    rotationMatrix = rotationX * rotationY * rotationZ;
    // 第三步: 构建缩放矩阵
    Eigen::Matrix4f scalingMatrix = Eigen::Matrix4f::Identity();
    scalingMatrix(0, 0) = scaling.x();
    scalingMatrix(1, 1) = scaling.y();
    scalingMatrix(2, 2) = scaling.z();
    // 第四步: 构建平移矩阵
    Eigen::Matrix4f translationMatrix = Eigen::Matrix4f::Identity();
    translationMatrix(0, 3) = center.x();
    translationMatrix(1, 3) = center.y();
    translationMatrix(2, 3) = center.z();
    // 将缩放、旋转和平移矩阵组合成模型变换矩阵，并返回
    return translationMatrix * rotationMatrix * scalingMatrix;
}

void Object::update(vector<Object*>& all_objects)
{
    // 首先调用 step 函数计下一步该物体的运动学状态。
    KineticState current_state{center, velocity, force / mass};
    KineticState next_state = step(prev_state, current_state);
    (void)next_state;
    // 将物体的位置移动到下一步状态处，但暂时不要修改物体的速度。
    // 遍历 all_objects，检查该物体在下一步状态的位置处是否会与其他物体发生碰撞。
    for (auto object: all_objects) {
        (void)object;

        // 检测该物体与另一物体是否碰撞的方法是：
        // 遍历该物体的每一条边，构造与边重合的射线去和另一物体求交，如果求交结果非空、
        // 相交处也在这条边的两个端点之间，那么该物体与另一物体发生碰撞。
        // 请时刻注意：物体 mesh 顶点的坐标都在模型坐标系下，你需要先将其变换到世界坐标系。
        for (size_t i = 0; i < mesh.edges.size(); ++i) {
            array<unsigned int, 2> v_indices = mesh.edges[i];
            (void)v_indices;
            // v_indices 中是这条边两个端点的索引，用这两个索引访问 Mesh::positions
            // 属性可以获得它们的坐标，进而用于构造射线。
            if (BVH_for_collision) {
            } else {
            }
            // 根据求交结果，判断该物体与另一物体是否发生了碰撞。
            // 如果发生碰撞，按动量定理计算两个物体碰撞后的速度，并将下一步状态的位置设为
            // current_state.position ，以避免重复碰撞。
        }
    }
    // 将上一步状态赋值为当前状态，并将物体更新到下一步状态。
}

void Object::rebuild_BVH()
{
    bvh->recursively_delete(bvh->root);
    bvh->build();
    BVH_boxes.clear();
    refresh_BVH_boxes(bvh->root);
}

void Object::refresh_BVH_boxes(BVHNode* node)
{
    if (node == nullptr) {
        return;
    }
    BVH_boxes.add_AABB(node->aabb.p_min, node->aabb.p_max);
    refresh_BVH_boxes(node->left);
    refresh_BVH_boxes(node->right);
}
