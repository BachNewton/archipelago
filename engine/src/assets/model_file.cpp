#include <archipelago/assets/model_file.hpp>

#include <archipelago/core/log.hpp>

#include <stb_image.h>
#include <ufbx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace archipelago::assets {
namespace {

namespace fs = std::filesystem;
using render::Mesh;
using Vertex = Mesh::Vertex;

std::string text(ufbx_string string) { return std::string(string.data, string.length); }

fs::path pathOf(ufbx_string string) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(string.data), string.length));
}

std::vector<char> readFile(const fs::path& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return {};
  std::vector<char> bytes(static_cast<std::size_t>(file.tellg()));
  file.seekg(0);
  file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return file ? bytes : std::vector<char>{};
}

glm::vec3 vec3(ufbx_vec3 v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

// A picture a material uses, as the file stores it: inside the file, or failing that in a file
// beside it, by the name the model gives it. Decoded later, all at once.
struct PictureSource {
  std::string name;
  std::vector<std::uint8_t> bytes;
};

PictureSource sourceOf(const ufbx_texture& texture, const fs::path& folder) {
  PictureSource source;
  source.name = pathOf(texture.relative_filename).filename().string();
  if (source.name.empty()) source.name = pathOf(texture.filename).filename().string();
  if (texture.content.size > 0) {
    const auto* data = static_cast<const std::uint8_t*>(texture.content.data);
    source.bytes.assign(data, data + texture.content.size);
    return source;
  }
  for (const fs::path& candidate : {folder / pathOf(texture.relative_filename), folder / source.name, pathOf(texture.filename)}) {
    std::vector<char> bytes = readFile(candidate);
    if (!bytes.empty()) {
      source.bytes.assign(bytes.begin(), bytes.end());
      break;
    }
  }
  return source;
}

// Reads the file's pictures, sharing each between everything that uses it, and decodes them all
// together, each on a thread of its own.
class Pictures {
 public:
  explicit Pictures(fs::path folder) : folder_(std::move(folder)) {}

  // The texture for `texture`, as a color picture or as data; empty until decode().
  std::shared_ptr<render::Texture> get(const ufbx_texture* texture, bool color) {
    if (!texture) return nullptr;
    PictureSource source = sourceOf(*texture, folder_);
    if (source.bytes.empty()) {
      log::warn("The model's picture {} isn't in it or beside it; leaving it out", text(texture->relative_filename));
      return nullptr;
    }
    auto key = std::tuple(source.name, source.bytes.size(), color);
    auto found = pictures_.find(key);
    if (found != pictures_.end()) return found->second.texture;
    auto made = std::make_shared<render::Texture>();
    made->color = color;
    pictures_.emplace(key, Entry{made, std::move(source)});
    return made;
  }

  void decode() {
    std::vector<std::future<void>> jobs;
    for (auto& [key, entry] : pictures_) {
      jobs.push_back(std::async(std::launch::async, [&entry] {
        int width = 0, height = 0, channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(entry.source.bytes.data(), static_cast<int>(entry.source.bytes.size()), &width,
                                                &height, &channels, 4);
        if (!pixels) throw std::runtime_error("Couldn't decode its picture " + entry.source.name + ": " + stbi_failure_reason());
        entry.texture->width = static_cast<std::uint32_t>(width);
        entry.texture->height = static_cast<std::uint32_t>(height);
        entry.texture->rgba.assign(pixels, pixels + std::size_t{entry.texture->width} * entry.texture->height * 4);
        stbi_image_free(pixels);
        entry.source.bytes = {};
      }));
    }
    for (std::future<void>& job : jobs) job.get();
  }

  std::size_t count() const { return pictures_.size(); }

 private:
  struct Entry {
    std::shared_ptr<render::Texture> texture;
    PictureSource source;
  };
  fs::path folder_;
  std::map<std::tuple<std::string, std::size_t, bool>, Entry> pictures_;
};

bool hasTransparency(const render::Texture& texture) {
  for (std::size_t i = 3; i < texture.rgba.size(); i += 4) {
    if (texture.rgba[i] < 128) return true;
  }
  return false;
}

// A material as FBX's Phong shading describes it. A picture replaces its color's value, and the
// factor scales either.
struct MaterialDraft {
  std::shared_ptr<render::Texture> color, normal, shine;
  glm::vec3 tint{1.0f};  // the model's color, times the color picture
  glm::vec3 shineColor{0.0f};
  float shininess = 20.0f;
  bool transparent = false;  // whether it says it's see-through somewhere
};

MaterialDraft draftOf(const ufbx_material* material, Pictures& pictures) {
  MaterialDraft draft;
  if (!material) return draft;
  const ufbx_material_fbx_maps& fbx = material->fbx;
  draft.color = pictures.get(fbx.diffuse_color.texture, true);
  auto diffuseFactor = static_cast<float>(fbx.diffuse_factor.has_value ? fbx.diffuse_factor.value_real : 1.0);
  draft.tint = (draft.color ? glm::vec3(1.0f) : vec3(fbx.diffuse_color.value_vec3)) * diffuseFactor;
  draft.normal = pictures.get(fbx.normal_map.texture, false);
  draft.shine = pictures.get(fbx.specular_color.texture, false);
  auto specularFactor = static_cast<float>(fbx.specular_factor.has_value ? fbx.specular_factor.value_real : 1.0);
  draft.shineColor = (draft.shine ? glm::vec3(1.0f) : vec3(fbx.specular_color.value_vec3)) * specularFactor;
  if (fbx.specular_exponent.has_value) draft.shininess = static_cast<float>(fbx.specular_exponent.value_real);
  draft.transparent = fbx.transparency_color.texture != nullptr || fbx.transparency_factor.texture != nullptr;
  return draft;
}

// One part's triangles: those of `mesh`'s faces in `part`, placed by `toModel`, with vertices
// shared between corners that are the same in every way.
std::shared_ptr<Mesh> buildMesh(const ufbx_mesh& mesh, const ufbx_mesh_part& part, const ufbx_matrix& toModel) {
  ufbx_matrix toNormals = ufbx_matrix_for_normals(&toModel);
  bool mirrored = ufbx_matrix_determinant(&toModel) < 0.0;
  std::vector<Vertex> corners;
  corners.reserve(part.num_triangles * 3);
  std::vector<std::uint32_t> triangle(mesh.max_face_triangles * 3);
  for (std::uint32_t faceIndex : part.face_indices) {
    ufbx_face face = mesh.faces.data[faceIndex];
    std::uint32_t count = ufbx_triangulate_face(triangle.data(), triangle.size(), &mesh, face);
    for (std::uint32_t t = 0; t < count; ++t) {
      for (int k = 0; k < 3; ++k) {
        std::uint32_t index = triangle[t * 3 + (mirrored ? 2 - k : k)];
        Vertex vertex;
        vertex.position = vec3(ufbx_transform_position(&toModel, ufbx_get_vertex_vec3(&mesh.vertex_position, index)));
        glm::vec3 normal = vec3(ufbx_transform_direction(&toNormals, ufbx_get_vertex_vec3(&mesh.vertex_normal, index)));
        float length = glm::length(normal);
        vertex.normal = length > 0.0f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
        // FBX's v runs up the picture; ours runs down it.
        ufbx_vec2 uv = mesh.vertex_uv.exists ? ufbx_get_vertex_vec2(&mesh.vertex_uv, index) : ufbx_vec2{0.0, 0.0};
        vertex.uv = {static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y)};
        corners.push_back(vertex);
      }
    }
  }
  auto built = std::make_shared<Mesh>();
  built->indices.resize(corners.size());
  if (!corners.empty()) {
    ufbx_vertex_stream stream{corners.data(), corners.size(), sizeof(Vertex)};
    ufbx_error error;
    std::size_t unique = ufbx_generate_indices(&stream, 1, built->indices.data(), built->indices.size(), nullptr, &error);
    if (error.type != UFBX_ERROR_NONE) throw std::runtime_error("Couldn't share its vertices");
    corners.resize(unique);
  }
  built->vertices = std::move(corners);
  return built;
}

struct SceneDeleter {
  void operator()(ufbx_scene* scene) const { ufbx_free_scene(scene); }
};

}  // namespace

ModelFile loadModel(const fs::path& path) {
  std::vector<char> bytes = readFile(path);
  if (bytes.empty()) throw std::runtime_error("Couldn't read " + path.string());

  ufbx_load_opts options{};
  options.target_axes = ufbx_axes_right_handed_y_up;
  options.target_unit_meters = 1.0f;
  options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
  options.generate_missing_normals = true;
  ufbx_error error;
  std::unique_ptr<ufbx_scene, SceneDeleter> scene(ufbx_load_memory(bytes.data(), bytes.size(), &options, &error));
  if (!scene) {
    char description[512];
    ufbx_format_error(description, sizeof(description), &error);
    throw std::runtime_error("Couldn't read " + path.string() + ": " + description);
  }
  bytes = {};

  ModelFile model;
  model.bones = scene->bones.count;
  Pictures pictures(path.parent_path());
  std::map<const ufbx_material*, MaterialDraft> drafts;
  struct Part {
    std::shared_ptr<Mesh> mesh;
    const ufbx_material* material;
  };
  std::vector<Part> parts;
  for (const ufbx_mesh* mesh : scene->meshes) {
    for (const ufbx_node* node : mesh->instances) {
      for (const ufbx_mesh_part& part : mesh->material_parts) {
        if (part.num_triangles == 0) continue;
        const ufbx_material* material = part.index < node->materials.count ? node->materials.data[part.index]
                                        : part.index < mesh->materials.count ? mesh->materials.data[part.index]
                                                                              : nullptr;
        if (!drafts.contains(material)) drafts.emplace(material, draftOf(material, pictures));
        parts.push_back({buildMesh(*mesh, part, node->geometry_to_world), material});
        model.triangles += part.num_triangles;
      }
    }
  }

  pictures.decode();
  model.textures = pictures.count();
  std::map<const ufbx_material*, std::shared_ptr<const render::Material>> materials;
  for (auto& [source, draft] : drafts) {
    auto material = std::make_shared<render::Material>();
    material->color = draft.color;
    material->normal = draft.normal;
    material->shine = draft.shine;
    material->shineColor = draft.shineColor;
    material->shininess = draft.shininess;
    material->cutout = draft.transparent && draft.color && hasTransparency(*draft.color);
    materials.emplace(source, material);
  }
  for (Part& part : parts) {
    render::Model drawn;
    drawn.mesh = std::move(part.mesh);
    drawn.material = materials.at(part.material);
    drawn.color = drafts.at(part.material).tint;
    model.parts.push_back(std::move(drawn));
  }
  return model;
}

}  // namespace archipelago::assets
