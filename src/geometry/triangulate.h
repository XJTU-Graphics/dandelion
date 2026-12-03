#ifndef DANDELION_GEOMETRY_TRIANGULATE_H
#define DANDELION_GEOMETRY_TRIANGULATE_H

#include <array>
#include <vector>

/*!
 * \file geometry/triangulate.h
 * \ingroup geometry
 * \~chinese
 * \brief 把逻辑多边形面片剖分为三角形的纯函数。
 *
 * 逻辑面片（三角形、四边形乃至一般多边形）的拓扑保存在 `HalfedgeMesh` 中，而渲染与求交使用的
 * `Mesh::faces` 只保存三角形。在两者之间同步数据时，必须先把多边形剖分成三角形。
 *
 * 剖分规则是**固定的**：总是沿 \f$(v_0, v_2)\f$ 这对角线做扇形剖分
 * （三角形为 `(v0, v1, v2)`，四边形为 `(v0, v1, v2)` 与 `(v0, v2, v3)`，
 * 五边形为 `(v0, v1, v2)`、`(v0, v2, v3)`、`(v0, v3, v4)`，依此类推）。
 *
 * 之所以不按“较短对角线”之类的几何规则选择，是因为几何规则会随顶点移动而跳变：
 * 拖动一个四边形顶点时，对角线一旦翻转，交点所在三角形的序号随之改变，
 * 而剖分结果又必须在没有额外状态的前提下可以重新计算。固定规则保证了剖分对于同一组顶点坐标
 * 总是确定的，从而保证了拾取时三角形到逻辑面片的映射稳定。
 */

/*!
 * \ingroup geometry
 * \~chinese
 * \brief 把顶点环 `polygon`（按逆时针顺序排列的顶点下标）剖分为三角形。
 *
 * \param polygon 多边形的顶点环，至少需要 3 个顶点。
 * \returns 按顶点环顺序扇形剖分得到的三角形列表，每个三角形由三个顶点下标组成；
 *  `polygon` 不足 3 个顶点时返回空列表。
 */
inline std::vector<std::array<unsigned int, 3>>
triangulate_polygon(const std::vector<unsigned int>& polygon)
{
    std::vector<std::array<unsigned int, 3>> triangles;
    if (polygon.size() < 3) {
        return triangles;
    }
    triangles.reserve(polygon.size() - 2);
    for (size_t i = 1; i + 1 < polygon.size(); ++i) {
        triangles.push_back({polygon[0], polygon[i], polygon[i + 1]});
    }
    return triangles;
}

/*!
 * \ingroup geometry
 * \~chinese
 * \brief 逻辑面片的拓扑信息，用于把剖分出的三角形映射回逻辑面片。
 *
 * 它由 `HalfedgeMesh` 在进入建模模式时生成，加载模型时不提供，此时拾取只能定位到三角形。
 */
struct TriangleToFace
{
    /*! \~chinese 逻辑面片的序号。 */
    unsigned int face;
    /*! \~chinese 三角形三个顶点在逻辑面片顶点环中的局部下标。 */
    std::array<unsigned int, 3> local_vertices;
};

/*!
 * \ingroup geometry
 * \~chinese
 * \brief 把多边形顶点环剖分为三角形，并记录每个三角形所属的逻辑面片。
 *
 * 剖分出的三角形按扇形顺序追加到 `triangles` 末尾，同时把
 * `TriangleToFace{face, {0, i, i + 1}}` 追加到 `mapping` 末尾，两者一一对应。
 *
 * \param polygon 多边形的顶点下标环（逆时针），其第 k 个顶点对应局部下标 k。
 * \param face 该多边形的逻辑面片序号。
 * \param triangles 三角形索引的输出容器。
 * \param mapping 三角形到逻辑面片映射的输出容器。
 */
inline void append_triangulated_face(
    const std::vector<unsigned int>& polygon, unsigned int face,
    std::vector<std::array<unsigned int, 3>>& triangles, std::vector<TriangleToFace>& mapping
)
{
    if (polygon.size() < 3) {
        return;
    }
    for (size_t i = 1; i + 1 < polygon.size(); ++i) {
        // The fan around local vertex 0 is (0, i, i + 1).
        triangles.push_back({polygon[0], polygon[i], polygon[i + 1]});
        mapping.push_back(
            {face, {0u, static_cast<unsigned int>(i), static_cast<unsigned int>(i + 1)}}
        );
    }
}

#endif // DANDELION_GEOMETRY_TRIANGULATE_H
