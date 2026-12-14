#include "halfedge.h"

#include <Eigen/Dense>

using Eigen::Vector3f;
using std::size_t;

Face::Face(size_t face_id, bool is_boundary) :
    id(face_id), halfedge(nullptr), is_boundary(is_boundary)
{
}

Vector3f Face::area_weighted_normal()
{
    // A face can be any polygon, so the normal is the sum of the area weighted normals of the
    // triangle fan around its first vertex (the Newell sum). For a triangle this reduces to the
    // cross product of the two edges at `halfedge->from`.
    const Halfedge* h      = halfedge;
    const Vertex*   v1     = h->from;
    const Halfedge* cursor = h->next;
    Vector3f        result(0.0f, 0.0f, 0.0f);
    while (cursor->next != h) {
        const Vertex* v2 = cursor->from;
        const Vertex* v3 = cursor->next->from;
        result += (v2->pos - v1->pos).cross(v3->pos - v1->pos);
        cursor = cursor->next;
    }
    return result;
}

Vector3f Face::normal()
{
    return area_weighted_normal().normalized();
}

Vector3f Face::center() const
{
    const Halfedge* h = halfedge;
    Vector3f        result(0.0f, 0.0f, 0.0f);
    size_t          n_vertices = 0;
    do {
        result += h->from->pos;
        ++n_vertices;
        h = h->next;
    } while (h != halfedge);
    return result / n_vertices;
}
