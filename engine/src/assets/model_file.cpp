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

glm::quat quat(ufbx_quat q) {
  return glm::quat(static_cast<float>(q.w), static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z));
}

glm::mat4 mat4(const ufbx_matrix& m) {
  glm::mat4 out(1.0f);
  for (int c = 0; c < 4; ++c) out[c] = glm::vec4(vec3(m.cols[c]), c == 3 ? 1.0f : 0.0f);
  return out;
}

animation::Transform transformOf(const ufbx_transform& t) { return {vec3(t.translation), quat(t.rotation), vec3(t.scale)}; }

struct SceneDeleter {
  void operator()(ufbx_scene* scene) const { ufbx_free_scene(scene); }
};
using Scene = std::unique_ptr<ufbx_scene, SceneDeleter>;

// Reads an FBX file in meters with y up, its nodes and animations converted to match.
Scene loadScene(const fs::path& path) {
  std::vector<char> bytes = readFile(path);
  if (bytes.empty()) throw std::runtime_error("Couldn't read " + path.string());
  ufbx_load_opts options{};
  options.target_axes = ufbx_axes_right_handed_y_up;
  options.target_unit_meters = 1.0f;
  options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
  options.generate_missing_normals = true;
  ufbx_error error;
  Scene scene(ufbx_load_memory(bytes.data(), bytes.size(), &options, &error));
  if (!scene) {
    char description[512];
    ufbx_format_error(description, sizeof(description), &error);
    throw std::runtime_error("Couldn't read " + path.string() + ": " + description);
  }
  return scene;
}

// The model's bones: every node that's a bone or that a skin bends by, parents before children.
// A bone's inverse bind comes from a skin that uses it, else from where it stands at rest.
struct SkeletonBuild {
  animation::Skeleton skeleton;
  std::map<const ufbx_node*, std::uint16_t> index;
};

SkeletonBuild buildSkeleton(const ufbx_scene& scene) {
  std::vector<const ufbx_node*> nodes;
  std::map<const ufbx_node*, bool> wanted;
  for (const ufbx_node* node : scene.nodes) {
    if (node->bone) wanted[node] = true;
  }
  for (const ufbx_skin_deformer* skin : scene.skin_deformers) {
    for (const ufbx_skin_cluster* cluster : skin->clusters) {
      if (cluster->bone_node) wanted[cluster->bone_node] = true;
    }
  }
  for (const ufbx_node* node : scene.nodes) {
    if (wanted.contains(node)) nodes.push_back(node);
  }
  std::ranges::stable_sort(nodes, {}, [](const ufbx_node* node) { return node->node_depth; });
  if (nodes.size() > 0xFFFF) throw std::runtime_error("Its skeleton has more bones than a mesh can name");

  SkeletonBuild build;
  for (const ufbx_node* node : nodes) {
    animation::Skeleton::Bone bone;
    bone.name = text(node->name);
    auto parent = node->parent ? build.index.find(node->parent) : build.index.end();
    if (parent != build.index.end()) {
      bone.parent = parent->second;
    } else if (node->parent) {
      bone.above = mat4(node->parent->node_to_world);
    }
    bone.rest = transformOf(node->local_transform);
    bone.inverseBind = glm::inverse(mat4(node->node_to_world));
    build.index.emplace(node, static_cast<std::uint16_t>(build.skeleton.bones.size()));
    build.skeleton.bones.push_back(std::move(bone));
  }
  for (std::size_t i = 0; i < build.skeleton.bones.size() && build.skeleton.root < 0; ++i) {
    if (build.skeleton.bones[i].parent < 0) build.skeleton.root = static_cast<int>(i);
  }
  return build;
}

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

// Phong's highlight as roughness: the exponent's usual match in the GGX model the renderer uses,
// rougher where the shine picture and color say it reflects less.
float roughnessOf(float shininess) { return std::sqrt(std::sqrt(2.0f / (std::max(shininess, 0.0f) + 2.0f))); }

// The surface picture for a Phong material with a shine picture: roughness at each point from how
// much it shines there, and nothing else.
std::shared_ptr<render::Texture> surfaceFromShine(const render::Texture& shine, glm::vec3 shineColor, float shininess) {
  auto surface = std::make_shared<render::Texture>();
  surface->width = shine.width;
  surface->height = shine.height;
  surface->color = false;
  surface->rgba.resize(shine.rgba.size());
  float strength = std::max({shineColor.r, shineColor.g, shineColor.b});
  float smoothest = roughnessOf(shininess);
  for (std::size_t i = 0; i + 3 < shine.rgba.size(); i += 4) {
    float shines = std::clamp(strength * std::max({shine.rgba[i], shine.rgba[i + 1], shine.rgba[i + 2]}) / 255.0f * 2.0f, 0.0f, 1.0f);
    surface->rgba[i] = 255;
    surface->rgba[i + 1] = static_cast<std::uint8_t>((1.0f + (smoothest - 1.0f) * shines) * 255.0f);
    surface->rgba[i + 2] = 0;
    surface->rgba[i + 3] = 255;
  }
  return surface;
}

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
// The bones that move a vertex of `skin`: its four strongest, as skeleton bones, with weights
// scaled to add up to 255.
Mesh::Influence influenceOf(const ufbx_skin_deformer& skin, std::uint32_t vertex, const SkeletonBuild& skeleton) {
  Mesh::Influence influence;
  if (vertex >= skin.vertices.count) return influence;
  const ufbx_skin_vertex& weights = skin.vertices.data[vertex];
  std::uint32_t count = std::min<std::uint32_t>(weights.num_weights, 4);
  double total = 0.0;
  for (std::uint32_t i = 0; i < count; ++i) total += skin.weights.data[weights.weight_begin + i].weight;
  if (total <= 0.0) return influence;
  int given = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    const ufbx_skin_weight& weight = skin.weights.data[weights.weight_begin + i];
    const ufbx_node* bone = skin.clusters.data[weight.cluster_index]->bone_node;
    auto found = bone ? skeleton.index.find(bone) : skeleton.index.end();
    if (found == skeleton.index.end()) continue;
    influence.bones[static_cast<int>(i)] = found->second;
    auto share = static_cast<int>(std::lround(weight.weight / total * 255.0));
    influence.weights[static_cast<int>(i)] = static_cast<std::uint8_t>(std::clamp(share, 0, 255));
    given += influence.weights[static_cast<int>(i)];
  }
  // Rounding can leave the total a little off 255: the strongest bone makes up the difference.
  influence.weights[0] = static_cast<std::uint8_t>(std::clamp(influence.weights[0] + 255 - given, 0, 255));
  return influence;
}

std::shared_ptr<Mesh> buildMesh(const ufbx_mesh& mesh, const ufbx_mesh_part& part, const ufbx_matrix& toModel,
                                const SkeletonBuild& skeleton) {
  ufbx_matrix toNormals = ufbx_matrix_for_normals(&toModel);
  bool mirrored = ufbx_matrix_determinant(&toModel) < 0.0;
  const ufbx_skin_deformer* skin = mesh.skin_deformers.count > 0 ? mesh.skin_deformers.data[0] : nullptr;
  std::vector<Vertex> corners;
  std::vector<Mesh::Influence> influences;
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
        if (skin) influences.push_back(influenceOf(*skin, mesh.vertex_indices.data[index], skeleton));
      }
    }
  }
  auto built = std::make_shared<Mesh>();
  built->indices.resize(corners.size());
  if (!corners.empty()) {
    ufbx_vertex_stream streams[2] = {{corners.data(), corners.size(), sizeof(Vertex)},
                                     {influences.data(), influences.size(), sizeof(Mesh::Influence)}};
    ufbx_error error;
    std::size_t unique =
        ufbx_generate_indices(streams, skin ? 2 : 1, built->indices.data(), built->indices.size(), nullptr, &error);
    if (error.type != UFBX_ERROR_NONE) throw std::runtime_error("Couldn't share its vertices");
    corners.resize(unique);
    if (skin) influences.resize(unique);
  }
  built->vertices = std::move(corners);
  built->influences = std::move(influences);
  return built;
}

}  // namespace

ModelFile loadModel(const fs::path& path) {
  Scene scene = loadScene(path);
  ModelFile model;
  model.bones = scene->bones.count;
  SkeletonBuild skeleton = buildSkeleton(*scene);
  Pictures pictures(path.parent_path());
  std::map<const ufbx_material*, MaterialDraft> drafts;
  struct Part {
    std::shared_ptr<Mesh> mesh;
    const ufbx_material* material;
  };
  std::vector<Part> parts;
  // A skinned mesh's vertices are baked into the model's space, so each bone's inverse bind is
  // taken to the model's space too: from the mesh's space to the bone's, after the baking undone.
  for (const ufbx_mesh* mesh : scene->meshes) {
    if (mesh->skin_deformers.count == 0 || mesh->instances.count == 0) continue;
    ufbx_matrix fromModel = ufbx_matrix_invert(&mesh->instances.data[0]->geometry_to_world);
    for (const ufbx_skin_cluster* cluster : mesh->skin_deformers.data[0]->clusters) {
      auto found = cluster->bone_node ? skeleton.index.find(cluster->bone_node) : skeleton.index.end();
      if (found == skeleton.index.end()) continue;
      skeleton.skeleton.bones[found->second].inverseBind = mat4(ufbx_matrix_mul(&cluster->geometry_to_bone, &fromModel));
    }
  }
  for (const ufbx_mesh* mesh : scene->meshes) {
    for (const ufbx_node* node : mesh->instances) {
      for (const ufbx_mesh_part& part : mesh->material_parts) {
        if (part.num_triangles == 0) continue;
        const ufbx_material* material = part.index < node->materials.count ? node->materials.data[part.index]
                                        : part.index < mesh->materials.count ? mesh->materials.data[part.index]
                                                                              : nullptr;
        if (!drafts.contains(material)) drafts.emplace(material, draftOf(material, pictures));
        parts.push_back({buildMesh(*mesh, part, node->geometry_to_world, skeleton), material});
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
    float strength = std::max({draft.shineColor.r, draft.shineColor.g, draft.shineColor.b});
    if (draft.shine) {
      material->surface = surfaceFromShine(*draft.shine, draft.shineColor, draft.shininess);
      material->roughness = 1.0f;
    } else {
      material->roughness = 1.0f + (roughnessOf(draft.shininess) - 1.0f) * std::clamp(strength * 2.0f, 0.0f, 1.0f);
    }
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
  model.skeleton = std::move(skeleton.skeleton);
  return model;
}

animation::Clip loadClip(const fs::path& path, const animation::Skeleton& skeleton) {
  Scene scene = loadScene(path);
  // The file's animation is the take with the most keyframes: Mixamo's files downloaded with the
  // skin also hold an empty take that's longer.
  const ufbx_anim_stack* stack = nullptr;
  std::size_t mostKeys = 0;
  for (const ufbx_anim_stack* candidate : scene->anim_stacks) {
    std::size_t keys = 0;
    for (const ufbx_anim_layer* layer : candidate->layers) {
      for (const ufbx_anim_value* value : layer->anim_values) {
        for (const ufbx_anim_curve* curve : value->curves) keys += curve ? curve->keyframes.count : 0;
      }
    }
    if (!stack || keys > mostKeys) {
      stack = candidate;
      mostKeys = keys;
    }
  }
  if (!stack || mostKeys == 0 || stack->time_end <= stack->time_begin) throw std::runtime_error(path.string() + " holds no animation");

  animation::Clip clip;
  clip.name = path.stem().string();
  clip.framesPerSecond = scene->settings.frames_per_second > 0.0 ? static_cast<float>(scene->settings.frames_per_second) : 30.0f;
  clip.duration = static_cast<float>(stack->time_end - stack->time_begin);
  auto frameCount = static_cast<std::size_t>(std::lround(clip.duration * clip.framesPerSecond)) + 1;
  clip.duration = static_cast<float>(frameCount - 1) / clip.framesPerSecond;

  std::vector<const ufbx_node*> nodes;
  for (const animation::Skeleton::Bone& bone : skeleton.bones) nodes.push_back(ufbx_find_node(scene.get(), bone.name.c_str()));
  clip.frames.resize(frameCount);
  for (std::size_t f = 0; f < frameCount; ++f) {
    double time = stack->time_begin + static_cast<double>(f) / clip.framesPerSecond;
    animation::Pose& pose = clip.frames[f];
    pose.resize(skeleton.bones.size());
    for (std::size_t b = 0; b < skeleton.bones.size(); ++b) {
      pose[b] = skeleton.bones[b].rest;
      if (!nodes[b]) continue;
      animation::Transform moved = transformOf(ufbx_evaluate_transform(stack->anim, nodes[b], time));
      pose[b].rotation = moved.rotation;
      if (static_cast<int>(b) == skeleton.root) pose[b].translation = moved.translation;
    }
  }

  // The ground the root covers, along the floor and in the model's space, comes out of it evenly
  // over the clip: what's left is its sway about its own path, and the clip loops in place.
  if (skeleton.root >= 0 && clip.duration > 0.0f) {
    auto root = static_cast<std::size_t>(skeleton.root);
    glm::mat3 above(skeleton.bones[root].above);
    glm::vec3 start = above * clip.frames.front()[root].translation;
    glm::vec3 end = above * clip.frames.back()[root].translation;
    clip.travel = glm::vec3(end.x - start.x, 0.0f, end.z - start.z) / clip.duration;
    glm::mat3 toParent = glm::inverse(above);
    for (std::size_t f = 0; f < frameCount; ++f) {
      float time = static_cast<float>(f) / clip.framesPerSecond;
      clip.frames[f][root].translation -= toParent * (clip.travel * time);
    }

    // Likewise its turning about the vertical, in the model's space: the part of the change from
    // the first frame to the last that's a turn about y.
    glm::quat aboveTurn = glm::quat_cast(above);
    glm::quat first = aboveTurn * clip.frames.front()[root].rotation;
    glm::quat last = aboveTurn * clip.frames.back()[root].rotation;
    glm::quat change = last * glm::inverse(first);
    float turned = std::remainder(2.0f * std::atan2(change.y, change.w), 2.0f * glm::pi<float>());
    clip.turn = turned / clip.duration;
    for (std::size_t f = 0; f < frameCount; ++f) {
      float time = static_cast<float>(f) / clip.framesPerSecond;
      glm::quat undo = glm::angleAxis(-clip.turn * time, glm::vec3(0.0f, 1.0f, 0.0f));
      glm::quat& rotation = clip.frames[f][root].rotation;
      rotation = glm::inverse(aboveTurn) * undo * aboveTurn * rotation;
    }
  }
  return clip;
}

}  // namespace archipelago::assets
