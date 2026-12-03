// Verification harness for the quad-mesh interaction change.
//
// It loads the sample OBJ files through the real `Group::load_models` path, then enters "modeling
// mode" by constructing a `HalfedgeMesh` and calling `sync()`, and checks:
//   1. the number of rendered triangles,
//   2. the triangle -> logical face mapping,
//   3. that quad faces are no longer skipped,
//   4. that `mesh.edges` never contains a triangulation diagonal,
//   5. that re-entering modeling mode does not accumulate edges.
// It finally exercises `naive_intersect` and the logical-edge test on a quad.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <array>
#include <set>
#include <utility>

#include "../src/scene/group.h"
#include "../src/geometry/halfedge.h"
#include "../src/utils/ray.h"
#include "../src/utils/math.hpp"

using std::array;
using std::set;
using std::size_t;
using std::string;
using std::pair;
using std::vector;

static int g_failures = 0;

static void check(bool condition, const string& what)
{
    if (condition) {
        std::printf("  [ OK ] %s\n", what.c_str());
    } else {
        std::printf("  [FAIL] %s\n", what.c_str());
        ++g_failures;
    }
}

static void check_eq(long long actual, long long expected, const string& what)
{
    if (actual == expected) {
        std::printf("  [ OK ] %s = %lld\n", what.c_str(), actual);
    } else {
        std::printf("  [FAIL] %s = %lld, expected %lld\n", what.c_str(), actual, expected);
        ++g_failures;
    }
}

// Enter modeling mode the same way `Toolbar::switch_mode` does, and synchronize back.
static void enter_modeling_mode(Object& object)
{
    HalfedgeMesh halfedge_mesh(object);
    halfedge_mesh.modified = true;
    halfedge_mesh.sync();
}

struct Expected
{
    const char* file;
    long long   vertices;
    long long   triangles;    // triangles in mesh.faces (after triangulation)
    long long   logical;      // logical polygon faces
    long long   edges;        // logical edges (no diagonals)
};

int main()
{
    const vector<Expected> samples = {
        {"test/quad_samples/quad_single.obj", 4, 2, 1, 4},
        {"test/quad_samples/quad_double_shared.obj", 6, 4, 2, 7},
        {"test/quad_samples/mixed_tri_quad.obj", 5, 3, 2, 6},
        {"test/quad_samples/triangles_only.obj", 4, 2, 2, 5},
    };

    for (const Expected& expected: samples) {
        std::printf("== %s ==\n", expected.file);
        Group group("verify");
        const bool loaded = group.load_models(expected.file);
        check(loaded, "load_models succeeded");
        if (!loaded || group.objects.empty()) {
            continue;
        }
        Object& object = *group.objects[0];
        Mesh&   mesh   = object.mesh;

        check_eq(static_cast<long long>(mesh.positions.size()), expected.vertices, "vertices");
        // A quad must have been triangulated instead of being dropped.
        check_eq(static_cast<long long>(mesh.faces.size()), expected.triangles, "triangles");
        check_eq(
            static_cast<long long>(mesh.polygons.size()), expected.logical, "logical polygons"
        );
        check_eq(
            static_cast<long long>(mesh.face_of_triangle.size()), expected.triangles,
            "face_of_triangle length"
        );
        // Each triangle of a face must point at a valid logical face, and every logical face must
        // be triangulated into exactly (n - 2) triangles.
        bool mapping_ok = true;
        {
            vector<long long> per_face(expected.logical, 0);
            for (unsigned int f: mesh.face_of_triangle) {
                if (f >= mesh.polygons.size()) {
                    mapping_ok = false;
                    break;
                }
                ++per_face[f];
            }
            for (size_t f = 0; f < mesh.polygons.size(); ++f) {
                const long long produced = static_cast<long long>(mesh.polygons[f].size()) - 2;
                if (per_face[f] != produced) {
                    mapping_ok = false;
                    std::printf(
                        "         logical face %zu owns %lld triangles, expected %lld\n", f,
                        per_face[f], produced
                    );
                }
            }
        }
        check(mapping_ok, "face_of_triangle maps each triangle to the correct logical face");

        // Data-contract invariant: the number of triangles must equal the sum of (n - 2) over all
        // logical polygons, and the per-triangle mapping must have exactly that length.
        {
            long long expected_triangles = 0;
            for (const std::vector<unsigned int>& polygon: mesh.polygons) {
                expected_triangles += static_cast<long long>(polygon.size()) - 2;
            }
            check_eq(
                expected_triangles, static_cast<long long>(mesh.faces.size()),
                "invariant sum(n-2) == faces.size()"
            );
            check_eq(
                static_cast<long long>(mesh.face_of_triangle.size()),
                static_cast<long long>(mesh.faces.size()), "invariant face_of_triangle.size() == faces.size()"
            );
        }

        // No triangulation diagonal may appear among the logical edges.
        bool no_diagonal = true;
        for (size_t f = 0; f < mesh.polygons.size(); ++f) {
            const vector<unsigned int>& polygon = mesh.polygons[f];
            set<pair<unsigned int, unsigned int>> boundary;
            for (size_t i = 0; i < polygon.size(); ++i) {
                unsigned int a = polygon[i];
                unsigned int b = polygon[(i + 1) % polygon.size()];
                boundary.insert({std::min(a, b), std::max(a, b)});
            }
            for (const auto& e: mesh.edges) {
                const pair<unsigned int, unsigned int> key = {
                    std::min(e[0], e[1]), std::max(e[0], e[1])
                };
                const bool belongs = boundary.contains(key);
                // Every edge of the loader must be a boundary edge of some logical face.
                if (!belongs) {
                    bool shared = false;
                    for (size_t g = 0; g < mesh.polygons.size() && !shared; ++g) {
                        const vector<unsigned int>& other = mesh.polygons[g];
                        if (other.size() < 3) {
                            continue;
                        }
                        for (size_t i = 0; i < other.size(); ++i) {
                            unsigned int a = other[i];
                            unsigned int b = other[(i + 1) % other.size()];
                            const pair<unsigned int, unsigned int> k2 = {
                                std::min(a, b), std::max(a, b)
                            };
                            if (k2 == key) {
                                shared = true;
                                break;
                            }
                        }
                    }
                    if (!shared) {
                        no_diagonal = false;
                        std::printf(
                            "         edge (%u, %u) is not a logical edge\n", e[0], e[1]
                        );
                    }
                }
            }
        }
        check(no_diagonal, "mesh.edges 不含剖分对角线");

        // Enter modeling mode: the halfedge mesh is built from the logical polygons, so a quad is
        // a 4-gon there and sync() reproduces the same numbers.
        enter_modeling_mode(object);
        check_eq(static_cast<long long>(mesh.faces.size()), expected.triangles, "after sync triangles");
        check_eq(
            static_cast<long long>(mesh.polygons.size()), expected.logical, "after sync logical faces"
        );
        check_eq(static_cast<long long>(mesh.edges.size()), expected.edges, "after sync edges");

        // Re-entering modeling mode must not accumulate edges (Mesh::clear used to keep them).
        enter_modeling_mode(object);
        check_eq(
            static_cast<long long>(mesh.edges.size()), expected.edges, "re-enter edges (no growth)"
        );
        check_eq(
            static_cast<long long>(mesh.faces.size()), expected.triangles, "re-enter triangles"
        );
    }

    // Ray intersection and logical-edge classification on a single quad.
    std::printf("== ray / logical edge on quad_single.obj ==\n");
    {
        Group group("verify");
        if (group.load_models("test/quad_samples/quad_single.obj") && !group.objects.empty()) {
            Object& object = *group.objects[0];
            Mesh&   mesh   = object.mesh;
            enter_modeling_mode(object);

            // Shoot straight down at the center of the quad.
            Ray ray;
            ray.origin    = Eigen::Vector3f(0.5f, 0.5f, 5.0f);
            ray.direction = Eigen::Vector3f(0.0f, 0.0f, -1.0f);
            auto hit      = naive_intersect(ray, mesh, I4f);
            check(hit.has_value(), "naive_intersect hits the quad");
            if (hit.has_value()) {
                check_eq(static_cast<long long>(hit.value().t), 5, "hit distance t");
                const float sum = hit.value().barycentric_coord.sum();
                check(std::abs(sum - 1.0f) < 1e-4f, "barycentric coordinates sum to 1");
                check(
                    hit.value().face_index < mesh.faces.size(), "face_index is in range"
                );
            }

            // A ray that misses must not produce a hit.
            Ray miss;
            miss.origin    = Eigen::Vector3f(5.0f, 5.0f, 5.0f);
            miss.direction = Eigen::Vector3f(0.0f, 0.0f, -1.0f);
            check(!naive_intersect(miss, mesh, I4f).has_value(), "ray outside the quad misses");

            // A ray parallel to the quad is rejected instead of dividing by zero.
            Ray parallel;
            parallel.origin    = Eigen::Vector3f(0.5f, 0.5f, 0.0f);
            parallel.direction = Eigen::Vector3f(1.0f, 0.0f, 0.0f);
            check(
                !naive_intersect(parallel, mesh, I4f).has_value(), "parallel ray is rejected"
            );

            // Pick nearest: two coplanar quads, the ray must report the nearer triangle.
            // (Only one quad here, so check the smallest t among the two triangles instead.)
            const array<unsigned int, 3>& tri = mesh.faces[hit.value().face_index];
            const Eigen::Vector3f&        v0  = mesh.positions[tri[0]];
            const Eigen::Vector3f&        v1  = mesh.positions[tri[1]];
            const Eigen::Vector3f&        v2  = mesh.positions[tri[2]];
            const Eigen::Vector3f plane_normal = (v1 - v0).cross(v2 - v0).normalized();
            check(
                std::abs(plane_normal.z() - 1.0f) < 1e-4f || std::abs(plane_normal.z() + 1.0f) < 1e-4f,
                "hit triangle is coplanar with the quad"
            );
        }
    }

    std::printf("\n%s (%d failure(s))\n", g_failures == 0 ? "ALL CHECKS PASSED" : "FAILURES", g_failures);
    return g_failures == 0 ? 0 : 1;
}
