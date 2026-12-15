#include "halfedge.h"

#include <map>
#include <unordered_map>
#include <array>
#include <vector>
#include <utility>
#include <string>
#include <set>

#include <Eigen/Core>
#include <Eigen/Dense>

#include "../utils/logger.h"
#include "../utils/rendering.hpp"
#include "triangulate.h"

using Eigen::Matrix4f;
using Eigen::Vector3f;
using std::array;
using std::make_pair;
using std::map;
using std::optional;
using std::pair;
using std::set;
using std::size_t;
using std::string;
using std::tuple;
using std::unordered_map;
using std::vector;

// The vertices of one logical face of `Mesh`, as a variable-length list.
//
// `Mesh::polylines`/`faces` are triangulated for rendering, but the *logical* topology lives in
// `Mesh::polygons` (a quad is one 4-gon). When that container is present it is authoritative, so
// a quad stays a quad; otherwise every triangle in `faces` is its own logical face.
vector<unsigned int> mesh_face_vertices(const Mesh& mesh, size_t index)
{
    if (mesh.polygons.size() == mesh.faces.size() && !mesh.polygons.empty()) {
        return mesh.polygons[index];
    }
    if (!mesh.polygons.empty() && index < mesh.polygons.size()) {
        return mesh.polygons[index];
    }
    const array<unsigned int, 3>& f = mesh.faces[index];
    return {f[0], f[1], f[2]};
}

// Number of logical faces of `mesh`.
size_t mesh_face_count(const Mesh& mesh)
{
    return mesh.polygons.empty() ? mesh.faces.size() : mesh.polygons.size();
}

size_t HalfedgeMesh::next_available_id = 0;

template<class... Ts>
struct overloaded : Ts...
{
    using Ts::operator()...;
};
template<class... Ts>
overloaded(Ts...) -> overloaded<Ts...>;

HalfedgeMesh::HalfedgeMesh(Object& object) : modified(false), object(object), mesh(object.mesh)
{
    halfedge_arrows.name    = "Halfedge Mesh";
    halfedge_arrows.color   = default_wireframe_color;
    logger                  = get_logger("Halfedge Mesh");
    const size_t n_vertices = mesh.positions.size();
    const size_t n_faces    = mesh_face_count(mesh);
    // Map vertex's index in GL::Mesh to pointer.
    unordered_map<size_t, Vertex*> index_to_vertex;
    // The degree of each vertex (i.e. the number of faces that contains it).
    unordered_map<size_t, size_t> v_degree;
    // Map face's index in GL::Mesh to pointer.
    unordered_map<size_t, Face*> index_to_face;
    // Map a pair (from , to) to a pointer pointing the corresponding halfedge, where `from` and
    // `to` are both indices in GL::Mesh.
    map<pair<size_t, size_t>, Halfedge*> endpoints_to_halfedge;

    // Create the vertices and record them in vid_to_vertex.
    v_pointers.reserve(n_vertices);
    v_pointers.resize(n_vertices);
    for (size_t index = 0; index < n_vertices; ++index) {
        Vertex* v         = new_vertex();
        v->pos            = mesh.positions[index];
        v_indices[v]      = index;
        v_pointers[index] = v;
        index_to_vertex.emplace(index, v);
        v_degree[index] = 0;
    }
    logger->debug("vertices are recorded");

    // Create the faces and record them in fid_to_face. Also, count each vertex's
    // degree.
    for (size_t index = 0; index < n_faces; ++index) {
        Face* f = new_face();
        index_to_face.emplace(index, f);

        // A face in the mesh is allowed to be any polygon (triangles, quads, ...), so its
        // vertices are read as a variable-length list instead of a fixed triple.
        const vector<unsigned int> v = mesh_face_vertices(mesh, index);
        for (unsigned int vid: v) {
            ++v_degree[vid];
        }
    }
    logger->debug("faces are recorded");

    // Iterate over faces to build halfedge connectivity.
    // By the end of this pass, the only halfedges that will not have a inversion
    // will be those that sit along the domain boundary (on boundary, but still
    // inside the mesh).
    for (size_t index = 0; index < n_faces; ++index) {
        const vector<unsigned int>& v = mesh_face_vertices(mesh, index);
        vector<Halfedge*>           face_halfedges;
        face_halfedges.reserve(v.size());
        const size_t degree = v.size();
        // For each pair of vertices, try to create a halfedge.
        for (size_t i = 0; i < degree; ++i) {
            size_t               a  = v[i];
            size_t               b  = v[(i + 1) % degree];
            pair<size_t, size_t> ab = make_pair(a, b);
            Halfedge*            h_ab;
            if (endpoints_to_halfedge.find(ab) != endpoints_to_halfedge.end()) {
                // If the halfedge has already been created, we have a problem.
                error_info = HalfedgeMeshFailure::MULTIPLE_ORIENTED_EDGES;
                logger->warn(
                    "found multiple oriented edges connecting vertices ({}, {})", ab.first,
                    ab.second
                );
                logger->warn("This means either");
                logger->warn(
                    "1) more than two faces contain this edge (hance the surface is "
                    "non-manifold), or"
                );
                logger->warn(
                    "2) there are exactly two faces containing this edge, but they have the same "
                    "orientation (hence the surface is not consistently oriented"
                );
                return;
            } else {
                h_ab                      = new_halfedge();
                endpoints_to_halfedge[ab] = h_ab;
                h_ab->face                = index_to_face[index];
                h_ab->face->halfedge      = h_ab;
                h_ab->from                = index_to_vertex[a];
                h_ab->from->halfedge      = h_ab;
                face_halfedges[i]         = h_ab;
            }
            // Check if the inversion of this halfedge has been created. If so,
            // link them together and create their shared edge.
            pair<size_t, size_t> ba = make_pair(b, a);
            if (endpoints_to_halfedge.find(ba) != endpoints_to_halfedge.end()) {
                Halfedge* h_ba = endpoints_to_halfedge[ba];
                h_ab->inv      = h_ba;
                h_ba->inv      = h_ab;
                Edge* edge     = new_edge();
                h_ab->edge     = edge;
                h_ba->edge     = edge;
                edge->halfedge = h_ab;
            } else {
                h_ab->inv = nullptr;
            }
        }
        // Link halfedges along the face loop via `next` and `prev`.
        for (size_t i = 0; i < degree; ++i) {
            const size_t next_id          = (i + 1) % degree;
            face_halfedges[i]->next       = face_halfedges[next_id];
            face_halfedges[next_id]->prev = face_halfedges[i];
        }
    }
    logger->debug("halfedges' basic connectivity are built");

    // Find vertices on the boundary of mesh, advance its halfedge pointer to a halfedge
    // which is also on the boundary.
    for (size_t vid = 0; vid < n_vertices; ++vid) {
        Vertex*   v = index_to_vertex[vid];
        Halfedge* h = v->halfedge;
        do {
            if (h->inv == nullptr) {
                v->halfedge = h;
                break;
            }
            h = h->inv->next;
        } while (h != v->halfedge);
    }

    // Connect all halfedges along each boundary loop and create virtual faces.
    for (Halfedge* h = halfedges.head; h != nullptr; h = h->next_node) {
        // A halfedge whose inversion does not exist is a halfedge along the boundary.
        // (But "inside" the domain boundary)
        if (h->inv == nullptr) {
            logger->debug("found a new boundary loop");
            // Found a new boundary loop, create a virtual face representing it.
            Face* virtual_face = new_face(true);
            // Keep all halfedges of the virtual face representing the boundary loop.
            vector<Halfedge*> boundary_halfedges;
            Halfedge*         i = h;
            do {
                Halfedge* boundary_halfedge = new_halfedge();
                Edge*     e                 = new_edge();
                e->halfedge                 = i;
                boundary_halfedges.push_back(boundary_halfedge);
                i->inv                  = boundary_halfedge;
                i->edge                 = e;
                boundary_halfedge->inv  = i;
                boundary_halfedge->from = i->next->from;
                boundary_halfedge->edge = e;
                boundary_halfedge->face = virtual_face;

                // Find the next halfedge along the boundary loop.
                i = i->next;
                while (i != h && i->inv != nullptr) {
                    i = i->inv->next;
                }
            } while (i != h);
            virtual_face->halfedge = boundary_halfedges.front();
            // Now all halfedges of the virtual face should have been created. Connect
            // them use the opposite order in the list, since the orientation of the
            // boundary loop is opposite the orientation of the halfedges "inside" the
            // domain boundary.
            const size_t degree = boundary_halfedges.size();
            for (size_t index = 0; index < degree; ++index) {
                const size_t next_index         = (index + degree - 1) % degree;
                const size_t prev_index         = (index + 1) % degree;
                boundary_halfedges[index]->next = boundary_halfedges[next_index];
                boundary_halfedges[index]->prev = boundary_halfedges[prev_index];
            }
        }
    }
    logger->debug("virtual faces representing boundary loops are created");

    // Check if all vertices are manifold.
    for (size_t vid = 0; vid < n_vertices; ++vid) {
        Vertex* v = index_to_vertex[vid];
        // There should not be any "floating" vertex in a 2-manifold mesh.
        if (v->halfedge == nullptr) {
            error_info = HalfedgeMeshFailure::NON_MANIFOLD_VERTEX;
            logger->warn("vertex {} is not referenced by any polygon", v->id);
            return;
        }
        // Each vertex should be a "fan" of faces, indicating the number of halfedges
        // emanating from the vertex is equal as the number of faces containing the
        // vertex.
        size_t    count = 0;
        Halfedge* h     = v->halfedge;
        do {
            if (!(h->face->is_boundary)) {
                ++count;
            }
            h = h->inv->next;
        } while (h != v->halfedge);
        if (count != v_degree[vid]) {
            error_info = HalfedgeMeshFailure::NON_MANIFOLD_VERTEX;
            logger->warn(
                "vertex {} is non-manifold (contained by {} non-boundary faces, but "
                "only {} can be accessed via halfedges",
                v->id, v_degree[vid], count
            );
            return;
        }
    }
    logger->debug("all vertices are manifold");

    regenerate_halfedge_arrows();
    logger->debug("the line set is initialized");
    optional<HalfedgeMeshFailure> validation_result = validate();
    if (!validation_result.has_value()) {
        logger->debug("validation passed");
    }
    error_info = std::nullopt;
    logger->debug("done");
}

HalfedgeMesh::~HalfedgeMesh()
{
    clear_erasure_records();
}

void HalfedgeMesh::sync()
{
    if (!modified)
        return;

    logger->info("synchronize halfedge mesh to object {} (ID: {})", object.name, object.id);

    // 收集阶段：先在局部容器里准备好新数据，校验通过前不修改 object.mesh。
    // 顶点按遍历顺序建立 Vertex* 到新索引的映射。
    unordered_map<Vertex*, unsigned int> vertex_to_index;
    vector<Vertex*>                      vertex_order;
    vector<Vector3f>                     positions;
    vector<Vector3f>                     normals;
    unsigned int                         counter = 0;
    vertex_order.reserve(vertices.size);
    positions.reserve(vertices.size);
    normals.reserve(vertices.size);
    for (Vertex* v = vertices.head; v != nullptr; v = v->next_node) {
        positions.push_back(v->pos);
        vertex_order.push_back(v);
        vertex_to_index[v] = counter;
        ++counter;

        // Traverse all adjacent faces to calculate a weighted average normal.
        Halfedge* h = v->halfedge;
        Vector3f  normal(0.0f, 0.0f, 0.0f);
        do {
            Vector3f area_weighted_normal = h->face->area_weighted_normal();
            normal += area_weighted_normal;
            h = h->inv->next;
        } while (h != v->halfedge);
        normal.normalize();
        normals.emplace_back(std::move(normal));
    }
    logger->debug("vertex data is collected");

    vector<array<unsigned int, 2>> edge_indices;
    for (Edge* e = edges.head; e != nullptr; e = e->next_node) {
        unsigned int v1 = vertex_to_index[e->halfedge->from];
        unsigned int v2 = vertex_to_index[e->halfedge->inv->from];
        edge_indices.push_back({v1, v2});
    }
    logger->debug("edge data is collected");

    // 沿每个真实面的 next 收集有序顶点环，跳过边界虚面；同时记录逻辑面到 Face* 的对照表。
    vector<vector<unsigned int>> polygons;
    vector<Face*>                ordered_faces;
    for (Face* f = faces.head; f != nullptr; f = f->next_node) {
        if (f->is_boundary) {
            // This is a virtual face representing a boundary loop, which should
            // not be synced back to the original mesh.
            continue;
        }
        Halfedge*            h = f->halfedge;
        vector<unsigned int> loop;
        do {
            loop.push_back(vertex_to_index[h->from]);
            h = h->next;
        } while (h != f->halfedge);
        if (loop.size() < 3) {
            logger->error(
                "non-virtual face {} in halfedge mesh has {} vertices, which cannot form a polygon",
                f->id, loop.size()
            );
            return;
        }
        polygons.push_back(std::move(loop));
        ordered_faces.push_back(f);
    }
    logger->debug("face data is collected");

    // polygons 是逻辑拓扑，faces / face_of_triangle / triangle_to_face 是派生视图：
    // 用与 B 相同的扇形剖分一次产出三角形和每个三角形所属的逻辑面。
    vector<array<unsigned int, 3>> triangles;
    vector<unsigned int>           face_of_triangle;
    vector<TriangleToFace>         triangle_to_face_data;
    for (size_t index = 0; index < polygons.size(); ++index) {
        const vector<unsigned int>& loop = polygons[index];
        append_triangulated_face(
            loop, static_cast<unsigned int>(index), triangles, triangle_to_face_data
        );
        for (size_t n = 0; n < loop.size() - 2; ++n) {
            face_of_triangle.push_back(static_cast<unsigned int>(index));
        }
    }
    logger->debug("triangles are generated");

    // 写回阶段：校验通过，清空并替换 object.mesh 的几何数据。
    mesh.clear();
    mesh.positions        = std::move(positions);
    mesh.normals          = std::move(normals);
    mesh.edges            = std::move(edge_indices);
    mesh.faces            = std::move(triangles);
    mesh.polygons         = std::move(polygons);
    mesh.face_of_triangle = std::move(face_of_triangle);
    mesh.modified         = true;
    logger->debug("all data is synchronized, source mesh marked as modified");

    triangle_to_face = std::move(triangle_to_face_data);
    face_order       = std::move(ordered_faces);

    v_pointers.assign(vertex_order.begin(), vertex_order.end());
    for (const auto& [vertex, index] : vertex_to_index) {
        v_indices[vertex] = index;
    }

    regenerate_halfedge_arrows();
    logger->debug("halfedge arrows are regenerated");
    modified = false;
    logger->info("synchronization done");
}

tuple<Vector3f, Vector3f> HalfedgeMesh::halfedge_arrow_endpoints(const Halfedge* h)
{
    Vertex* v1 = h->from;
    Vertex* v2 = h->next->from;
    // A face can be any polygon, so the arrow is placed by pulling both ends away from the face
    // center instead of using the third vertex of a triangle (`h->next->next`).
    const Vector3f center = h->face->center();
    // Slightly rise the arrow from the face to ensure it will not be occluded.
    Vector3f delta = h->face->normal() * (v1->pos - v2->pos).norm() * 0.01f;
    Vector3f from  = 0.85f * v1->pos + 0.15f * center + delta;
    Vector3f to    = 0.85f * v2->pos + 0.15f * center + delta;
    return {from, to};
}

Halfedge* HalfedgeMesh::new_halfedge()
{
    Halfedge* h = halfedges.append(next_available_id);
    ++next_available_id;
    return h;
}

Vertex* HalfedgeMesh::new_vertex()
{
    Vertex* v = vertices.append(next_available_id);
    ++next_available_id;
    return v;
}

Edge* HalfedgeMesh::new_edge()
{
    Edge* e = edges.append(next_available_id);
    ++next_available_id;
    return e;
}

Face* HalfedgeMesh::new_face(bool is_boundary)
{
    Face* f = faces.append(next_available_id, is_boundary);
    ++next_available_id;
    return f;
}

void HalfedgeMesh::regenerate_halfedge_arrows()
{
    halfedge_arrows.clear();
    h_indices.clear();
    size_t counter = 0;
    for (Halfedge* h = halfedges.head; h != nullptr; h = h->next_node) {
        // Do not draw the boundary halfedges on the virtual faces.
        if (h->face->is_boundary) {
            continue;
        }
        auto [from, to] = halfedge_arrow_endpoints(h);
        halfedge_arrows.add_arrow(from, to);
        h_indices[h] = counter;
        ++counter;
    }
    halfedge_arrows.modified = true;
}

void HalfedgeMesh::erase(Halfedge* h)
{
    erased_halfedges[h->id] = halfedges.release(h);
}

void HalfedgeMesh::erase(Vertex* v)
{
    erased_vertices[v->id] = vertices.release(v);
}

void HalfedgeMesh::erase(Edge* e)
{
    erased_edges[e->id] = edges.release(e);
}

void HalfedgeMesh::erase(Face* f)
{
    erased_faces[f->id] = faces.release(f);
}

void HalfedgeMesh::clear_erasure_records()
{
    for (auto& p: erased_halfedges) {
        delete p.second;
    }
    for (auto& p: erased_vertices) {
        delete p.second;
    }
    for (auto& p: erased_edges) {
        delete p.second;
    }
    for (auto& p: erased_faces) {
        delete p.second;
    }
    erased_halfedges.clear();
    erased_vertices.clear();
    erased_edges.clear();
    erased_faces.clear();
}

optional<HalfedgeMeshFailure> HalfedgeMesh::validate()
{
    for (Vertex* v = vertices.head; v != nullptr; v = v->next_node) {
        bool is_finite =
            std::isfinite(v->pos.x()) && std::isfinite(v->pos.y()) && std::isfinite(v->pos.z());
        if (!is_finite) {
            logger->error("vertex {}'s position was set to a non-finite value", v->id);
            return HalfedgeMeshFailure::INIFINITE_POSITION_VALUE;
        }
    }

    unordered_map<Vertex*, set<Halfedge*>> v_accessible;
    unordered_map<Edge*, set<Halfedge*>>   e_accessible;
    unordered_map<Face*, set<Halfedge*>>   f_accessible;
    set<Halfedge*>                         permutation_next, permutation_prev;

    // Check valid halfedge permutation
    for (Halfedge* h = halfedges.head; h != nullptr; h = h->next_node) {
        if (erased_halfedges.find(h->id) != erased_halfedges.end()) {
            logger->error("an erased halfedge is still in the linked list");
            continue;
        }
        if (erased_halfedges.find(h->next->id) != erased_halfedges.end()) {
            logger->error("a live halfedge ({})'s next ({}) was erased", h->id, h->next->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (erased_halfedges.find(h->prev->id) != erased_halfedges.end()) {
            logger->error("a live halfedge ({})'s prev ({}) was erased", h->id, h->prev->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (erased_halfedges.find(h->inv->id) != erased_halfedges.end()) {
            logger->error("a live halfedge ({})'s inv ({}) was erased", h->id, h->inv->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (erased_vertices.find(h->from->id) != erased_vertices.end()) {
            logger->error("a live halfedge ({})'s from ({}) was erased", h->id, h->from->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (erased_edges.find(h->edge->id) != erased_edges.end()) {
            logger->error("a live halfedge ({})'s edge ({}) was erased", h->id, h->edge->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (erased_faces.find(h->face->id) != erased_faces.end()) {
            logger->error("a live halfface ({})'s face ({}) was erased", h->id, h->face->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }

        // Check whether each halfedge's next / prev points to a unique halfedge
        if (permutation_next.find(h->next) == permutation_next.end()) {
            permutation_next.insert(h->next);
        } else {
            logger->error("a halfedge ({}) is the next of multiple halfedges", h->next->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (permutation_prev.find(h->prev) == permutation_prev.end()) {
            permutation_prev.insert(h->prev);
        } else {
            logger->error("a halfedge ({}) is prev of multiple halfedges", h->prev->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
    }

    // Check whether each halfedge incident on a vertex points to that vertex
    for (Vertex* v = vertices.head; v != nullptr; v = v->next_node) {
        if (erased_vertices.find(v->id) != erased_vertices.end()) {
            logger->error("an erased vertex is still in the linked list");
            continue;
        }
        Halfedge* h = v->halfedge;
        if (erased_halfedges.find(h->id) != erased_halfedges.end()) {
            logger->error("a vertex ({})'s halfedge ({}) is erased", v->id, h->id);
            return HalfedgeMeshFailure::INVALID_VERTEX_CONNECTIVITY;
        }
        set<Halfedge*> accessible;
        do {
            accessible.insert(h);
            if (h->from != v) {
                logger->error(
                    "a vertex ({})'s halfedge ({}) does not pointing to that vertex", v->id, h->id
                );
                return HalfedgeMeshFailure::INVALID_VERTEX_CONNECTIVITY;
            }
            h = h->inv->next;
        } while (h != v->halfedge);
        v_accessible[v] = std::move(accessible);
    }

    // Check whether each halfedge incident on an edge points to that edge
    for (Edge* e = edges.head; e != nullptr; e = e->next_node) {
        if (erased_edges.find(e->id) != erased_edges.end()) {
            logger->error("an erased edge is still in the linked list");
            continue;
        }
        Halfedge* h = e->halfedge;
        if (erased_halfedges.find(h->id) != erased_halfedges.end()) {
            logger->error("an edge ({})'s halfedge ({}) is erased", e->id, h->id);
            return HalfedgeMeshFailure::INVALID_EDGE_CONNECTIVITY;
        }
        set<Halfedge*> accessible;
        do {
            accessible.insert(h);
            if (h->edge != e) {
                logger->error(
                    "an edge ({})'s halfedge ({}) does not pointing to that edge", e->id, h->id
                );
                return HalfedgeMeshFailure::INVALID_EDGE_CONNECTIVITY;
            }
            h = h->inv;
        } while (h != e->halfedge);
        e_accessible[e] = std::move(accessible);
    }

    // Check whether each halfedge incident on an face points to that face
    for (Face* f = faces.head; f != nullptr; f = f->next_node) {
        if (erased_faces.find(f->id) != erased_faces.end()) {
            logger->error("an erased face is still in the linked list");
            continue;
        }
        Halfedge* h = f->halfedge;
        if (erased_halfedges.find(h->id) != erased_halfedges.end()) {
            logger->error("a face ({})'s halfedge ({}) is erased", f->id, h->id);
            return HalfedgeMeshFailure::INVALID_FACE_CONNECTIVITY;
        }
        set<Halfedge*> accessible;
        do {
            accessible.insert(h);
            if (h->face != f) {
                logger->error(
                    "a face ({})'s halfedge ({}) does not pointing to that face", f->id, h->id
                );
                return HalfedgeMeshFailure::INVALID_FACE_CONNECTIVITY;
            }
            h = h->next;
        } while (h != f->halfedge);
        f_accessible[f] = std::move(accessible);
    }

    for (Halfedge* h = halfedges.head; h != nullptr; h = h->next_node) {
        if (erased_halfedges.find(h->id) != erased_halfedges.end()) {
            // This halfedge has been erased, do not check it
            continue;
        }
        // Check whether this halfedge was pointed by a halfedge
        if (permutation_next.find(h) == permutation_next.end()) {
            logger->error("a halfedge ({}) is next of zero halfedge", h->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        if (permutation_prev.find(h) == permutation_prev.end()) {
            logger->error("a halfedge ({}) is prev of zero halfedge", h->id);
            return HalfedgeMeshFailure::INVALID_HALFEDGE_PERMUTATION;
        }
        // Check inversion relationships
        if (h->inv == h) {
            logger->error("a halfedge ({})'s inv is itself", h->id);
            return HalfedgeMeshFailure::ILL_FORMED_HALFEDGE_INVERSION;
        }
        if (h->inv->inv != h) {
            logger->error("a halfedge ({})'s inv's inv ({}) is not itself", h->id, h->inv->inv->id);
            return HalfedgeMeshFailure::ILL_FORMED_HALFEDGE_INVERSION;
        }
        // Check that the halfedge can be accessed via its from, edge and face
        if (v_accessible[h->from].find(h) == v_accessible[h->from].end()) {
            logger->error(
                "a halfedge ({}) is not accessible from its from ({})", h->id, h->from->id
            );
            return HalfedgeMeshFailure::POOR_HALFEDGE_ACCESSIBILITY;
        }
        if (e_accessible[h->edge].find(h) == e_accessible[h->edge].end()) {
            logger->error(
                "a halfedge ({}) is not accessible from its edge ({})", h->id, h->edge->id
            );
            return HalfedgeMeshFailure::POOR_HALFEDGE_ACCESSIBILITY;
        }
        if (f_accessible[h->face].find(h) == f_accessible[h->face].end()) {
            logger->error(
                "a halfedge ({}) is not accessible from its face ({})", h->id, h->face->id
            );
            return HalfedgeMeshFailure::POOR_HALFEDGE_ACCESSIBILITY;
        }
    }

    clear_erasure_records();
    return std::nullopt;
}
