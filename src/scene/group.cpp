#include "group.h"

#include <algorithm>
#include <set>
#include <span>
#include <utility>
#include <format>
#include <vector>
#include <array>
#include <string_view>

#include <assimp/Importer.hpp>
#include <assimp/Exporter.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/material.h>
#include <Eigen/Core>

#include "../utils/logger.h"
#include "../utils/json_serialize.hpp"
#include "../geometry/triangulate.h"

using Eigen::Vector3f;
using std::array;
using std::make_unique;
using std::pair;
using std::set;
using std::size_t;
using std::string;
using std::string_view;
using std::unique_ptr;
using std::vector;

size_t Group::next_available_id = 0;

Group::Group(const string& group_name) : name(group_name)
{
    this->id = next_available_id;
    ++next_available_id;

    const string logger_name = std::format("{} (Group ID: {})", name, id);
    logger                   = get_logger(logger_name);
}

bool Group::load_models(const string& file_path)
{
    Assimp::Importer importer;
    // Note: `aiProcess_Triangulate` is deliberately *not* requested. Triangulating at import time
    // would destroy the mesh's logical topology (a quad would already be two triangles here), so
    // polygon faces are preserved and triangulated later, with the logical face recorded for each
    // produced triangle.
    const aiScene* scene = importer.ReadFile(
        file_path, aiProcess_CalcTangentSpace | aiProcess_JoinIdenticalVertices
                       | aiProcess_GenSmoothNormals | aiProcess_DropNormals
    );
    if (scene == nullptr)
        return false;

    logger->info("file {} loaded", file_path);
    size_t n_meshes = scene->mNumMeshes;
    logger->info("{} mesh(es) in total", n_meshes);
    if (n_meshes == 0) {
        logger->warn("the file specified does not contain any mesh");
        return false;
    }

    objects.reserve(n_meshes);
    logger->info("load into group \"{}\"", this->name);
    for (size_t mesh_id = 0; mesh_id < n_meshes; ++mesh_id) {
        const aiMesh*     mesh       = scene->mMeshes[mesh_id];
        const aiFace*     faces      = mesh->mFaces;
        const aiVector3D* vertices   = mesh->mVertices;
        const aiVector3D* normals    = mesh->mNormals;
        unsigned int      n_vertices = mesh->mNumVertices;
        unsigned int      n_faces    = mesh->mNumFaces;
        const string      name(mesh->mName.C_Str());
        logger->info("the {}-th mesh has {} faces", mesh_id + 1, n_faces);

        objects.push_back(make_unique<Object>(name));
        Object&                               object           = *(objects.back());
        vector<Vector3f>&                     object_positions = object.mesh.positions;
        vector<Vector3f>&                     object_normals   = object.mesh.normals;
        vector<array<unsigned int, 2>>&       object_edges     = object.mesh.edges;
        vector<array<unsigned int, 3>>&       object_faces     = object.mesh.faces;
        set<pair<unsigned int, unsigned int>> exist_edges;
        logger->info("load mesh (object) {}", object.name);
        object.mesh.name = name;
        // Load vertices and normals into the object's GL::Mesh.
        for (unsigned int vertex_id = 0; vertex_id < n_vertices; ++vertex_id) {
            const aiVector3D& vertex = vertices[vertex_id];
            const aiVector3D& normal = normals[vertex_id];
            object_positions.emplace_back(vertex.x, vertex.y, vertex.z);
            object_normals.emplace_back(normal.x, normal.y, normal.z);
        }
        // Load faces into the object's GL::Mesh.
        unsigned int logical_face_id = 0;
        for (unsigned int face_id = 0; face_id < n_faces; ++face_id) {
            const size_t vertices_per_face = faces[face_id].mNumIndices;
            // Degenerate faces (fewer than 3 indices) cannot form a polygon.
            if (vertices_per_face < 3) {
                logger->warn(
                    "face {} in file has fewer than 3 vertices ({}), skipped", face_id,
                    vertices_per_face
                );
                continue;
            }
            vector<unsigned int> polygon;
            polygon.reserve(vertices_per_face);
            for (unsigned int current_vertex = 0; current_vertex < vertices_per_face;
                 ++current_vertex) {
                const unsigned int vertex_id = faces[face_id].mIndices[current_vertex];
                polygon.push_back(vertex_id);

                // Collect the boundary edges of the polygon. These are the *logical* edges of the
                // mesh: the diagonals introduced by triangulation are never added here, so the
                // wireframe in modeling mode does not show them.
                const unsigned int next_vertex_id =
                    faces[face_id].mIndices[(current_vertex + 1) % vertices_per_face];
                const unsigned int id_less               = std::min(vertex_id, next_vertex_id);
                const unsigned int id_greater            = std::max(vertex_id, next_vertex_id);
                const pair<unsigned int, unsigned int> e = {id_less, id_greater};
                if (exist_edges.contains(e))
                    continue;
                exist_edges.insert(e);
                object_edges.push_back({id_less, id_greater});
            }
            // A polygon face is kept as an n-gon in `mesh.polygons` (the logical topology, so a
            // quad stays a quad when the mesh enters modeling mode) and triangulated into
            // `mesh.faces` for rendering, with the logical face index recorded per triangle.
            const vector<std::array<unsigned int, 3>> triangles = triangulate_polygon(polygon);
            if (triangles.empty()) {
                logger->warn("face {} in file could not be triangulated, skipped", face_id);
                continue;
            }
            object.mesh.polygons.push_back(polygon);
            for (const std::array<unsigned int, 3>& tri: triangles) {
                object_faces.push_back(tri);
                object.mesh.face_of_triangle.push_back(logical_face_id);
            }
            ++logical_face_id;
        }
        object.mesh.modified = true;
        // Load material if it exists.
        constexpr string_view assimp_default_material_name = "DefaultMaterial";
        const aiMaterial*     material = scene->mMaterials[mesh->mMaterialIndex];
        string                material_name(material->GetName().C_Str());
        // Assimp's default material should not be used.
        if (material_name != assimp_default_material_name) {
            object.material                = make_unique<PhongMaterial>();
            PhongMaterial& object_material = dynamic_cast<PhongMaterial&>(*object.material.get());
            aiColor3D      color;
            float          shininess;
            if (material->Get(AI_MATKEY_COLOR_AMBIENT, color) == AI_SUCCESS) {
                object_material.ambient = Vector3f(color.r, color.g, color.b);
            }
            if (material->Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS) {
                object_material.diffuse = Vector3f(color.r, color.g, color.b);
            }
            if (material->Get(AI_MATKEY_COLOR_SPECULAR, color) == AI_SUCCESS) {
                object_material.specular = Vector3f(color.r, color.g, color.b);
            }
            if (material->Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS) {
                object_material.shininess = shininess;
            }
        }
        logger->info(
            "summary: {} vertices, {} edges, {} faces", mesh->mNumVertices, object_edges.size(),
            object_faces.size()
        );
        object.rebuild_BVH();
        logger->info(
            "The BVH structure of {} (ID: {}) has {} boxes", object.name, object.id,
            object.bvh->count_nodes(object.bvh->root)
        );
        object.modified = true;
    }

    return true;
}

bool Group::save_models(const string& file_path)
{
    size_t num_objects = objects.size();
    logger->info("saving group with {} objects to file {}", num_objects, file_path);

    // reconstruct aiScene with Group data
    aiScene scene               = aiScene();
    scene.mRootNode             = new aiNode();
    scene.mRootNode->mName      = aiString(this->name);
    scene.mRootNode->mNumMeshes = static_cast<unsigned int>(num_objects);
    scene.mRootNode->mMeshes    = new unsigned int[num_objects];
    // add mesh indices to root node
    for (size_t i = 0; i < num_objects; ++i) {
        scene.mRootNode->mMeshes[i] = static_cast<unsigned int>(i);
    }

    // create a new material for each object
    scene.mNumMaterials = static_cast<unsigned int>(num_objects);
    scene.mMaterials    = new aiMaterial*[num_objects];
    for (size_t i = 0; i < num_objects; ++i) {
        const auto& object      = objects[i];
        auto*       ai_material = scene.mMaterials[i] = new aiMaterial();
        if (object->material->type() != MaterialType::Phong) {
            logger->warn(
                "object {} does not use Phong material, only an empty material will be saved",
                object->id
            );
            continue;
        }
        const PhongMaterial& material = dynamic_cast<PhongMaterial&>(*object->material.get());
        ai_material->AddProperty(new aiString(object->name), AI_MATKEY_NAME);
        ai_material->AddProperty(
            new aiColor3D{material.ambient.x(), material.ambient.y(), material.ambient.z()}, 1,
            AI_MATKEY_COLOR_AMBIENT
        );
        ai_material->AddProperty(
            new aiColor3D{material.diffuse.x(), material.diffuse.y(), material.diffuse.z()}, 1,
            AI_MATKEY_COLOR_DIFFUSE
        );
        ai_material->AddProperty(
            new aiColor3D{material.specular.x(), material.specular.y(), material.specular.z()}, 1,
            AI_MATKEY_COLOR_SPECULAR
        );
        ai_material->AddProperty(new double(material.shininess), 1, AI_MATKEY_SHININESS);
    }

    // create a mesh for each object
    scene.mNumMeshes = static_cast<unsigned int>(num_objects);
    scene.mMeshes    = new aiMesh*[num_objects]{};
    for (size_t i = 0; i < num_objects; ++i) {
        const auto& object  = objects[i];
        auto*       ai_mesh = scene.mMeshes[i] = new aiMesh();
        ai_mesh->mName                         = aiString(object->name);
        ai_mesh->mMaterialIndex                = static_cast<unsigned int>(i);

        // transfer vertices and normals from GL::Mesh to aiMesh
        size_t num_vertices = object->mesh.positions.size();
        size_t num_normals  = object->mesh.normals.size();
        logger->debug("transfering {} vertices and {} normals", num_vertices, num_normals);
        if (num_vertices != num_normals) {
            logger->error("number of vertices and normals are not equal");
            return false;
        }
        ai_mesh->mNumVertices = static_cast<unsigned int>(num_vertices);
        ai_mesh->mVertices    = new aiVector3D[num_vertices];
        ai_mesh->mNormals     = new aiVector3D[num_vertices];
        for (size_t vertex_id = 0; vertex_id < num_vertices; ++vertex_id) {
            auto vertex                   = object->mesh.positions[vertex_id];
            ai_mesh->mVertices[vertex_id] = {vertex.x(), vertex.y(), vertex.z()};
            auto normal                   = object->mesh.normals[vertex_id];
            ai_mesh->mNormals[vertex_id]  = {normal.x(), normal.y(), normal.z()};
        }

        // Export the logical face rings. Legacy meshes provide only triangles.
        const Mesh& mesh = object->mesh;
        const bool has_polygons = !mesh.polygons.empty();
        const size_t num_faces = has_polygons ? mesh.polygons.size() : mesh.faces.size();
        logger->debug("transfering {} faces", num_faces);
        ai_mesh->mNumFaces = static_cast<unsigned int>(num_faces);
        ai_mesh->mFaces    = new aiFace[num_faces];
        for (size_t face_id = 0; face_id < num_faces; ++face_id) {
            const auto vertices = has_polygons
                ? std::span<const unsigned int>(mesh.polygons[face_id])
                : std::span<const unsigned int>(mesh.faces[face_id]);
            const auto invalid_index = [num_vertices](unsigned int index) {
                return index >= num_vertices;
            };
            if (vertices.size() < 3 || std::any_of(vertices.begin(), vertices.end(), invalid_index)) {
                logger->error("object {} has invalid vertex indices in face {}", object->id, face_id);
                return false;
            }

            aiFace& face     = ai_mesh->mFaces[face_id];
            face.mNumIndices = static_cast<unsigned int>(vertices.size());
            face.mIndices    = new unsigned int[vertices.size()];
            std::copy(vertices.begin(), vertices.end(), face.mIndices);
            ai_mesh->mPrimitiveTypes |=
                vertices.size() == 3 ? aiPrimitiveType_TRIANGLE : aiPrimitiveType_POLYGON;
        }
    }

    Assimp::Exporter exporter;

    aiReturn export_result = exporter.Export(&scene, "obj", file_path);
    if (export_result == aiReturn_SUCCESS) {
        logger->info("group {} exported", this->name);
        return true;
    }
    switch (export_result) {
    case aiReturn_FAILURE:
        logger->error(
            "Assimp export failed, some model data may be incompatible with the file format"
        );
        break;
    case aiReturn_OUTOFMEMORY: logger->error("out of memory during exporting, aborted"); break;
    default:
        logger->error(
            "unknown error occurred, error code from Assimp: {}", static_cast<int>(export_result)
        );
        break;
    }
    return false;
}

void Group::load_metadata(const json& metadata)
{
    // load name
    metadata.at("name").get_to(name);

    // load object attributes
    const json& objects_info = metadata.at("objects_info");
    if (objects_info.size() != objects.size()) {
        logger->warn("mismatching length of objects in metadata, terminate");
        return;
    }
    for (size_t i = 0; i < objects.size(); ++i) {
        std::string_view object_name = objects[i]->name;
        const json&      object_info = objects_info[object_name];
        // manually call from_json because we already has object instances
        from_json(object_info, *(objects[i]));
    }
    logger->info("metadata of group {} loaded", this->name);
}

json Group::dump_metadata()
{
    json metadata = json::object();
    // save group name to json
    metadata["name"] = name;

    // save object attributes to json
    json& objects_info = metadata["objects_info"] = json::object();
    for (size_t i = 0; i < objects.size(); ++i) {
        const unique_ptr<Object>& object = objects[i];
        objects_info[object->name]       = *object;
    }
    return metadata;
}
