#include "skinned_renderer.h"
#include "../../engine/gpu/gpu.h"
#include "../rig.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <vector>

#ifdef SHADER_DIR
static const char *s_shader_dir = SHADER_DIR;
#else
static const char *s_shader_dir = "shaders";
#endif

static void strip_bone_translations(GltfAnimationClip &clip, int root_bone) {
  auto &ch = clip.channels;
  ch.erase(std::remove_if(ch.begin(), ch.end(),
                          [root_bone](const GltfAnimChannel &c) {
                            return c.path == "translation" &&
                                   c.bone_index != root_bone;
                          }),
           ch.end());
}

bool SkinnedRenderer::build_pipeline(SDL_Window *window) {
  if (!device_ || !assets_)
    return false;

  std::string shader_dir = s_shader_dir;
  SDL_GPUTextureFormat sc_fmt =
      SDL_GetGPUSwapchainTextureFormat(device_, window);

  SDL_GPUShader *vert = assets_->load_shader(
      "skinned_char.vert", shader_dir + "/skinned_character.vert.glsl.spv",
      SDL_GPU_SHADERSTAGE_VERTEX, 2, 1);
  SDL_GPUShader *frag = assets_->load_shader(
      "skinned_char.frag", shader_dir + "/skinned_character.frag.glsl.spv",
      SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 3, 2);

  if (!vert || !frag) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: failed to load shaders");
    return false;
  }

  SDL_GPUVertexBufferDescription vbuf = {};
  vbuf.slot = 0;
  vbuf.pitch = (Uint32)sizeof(SkinnedVertex);
  vbuf.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

  SDL_GPUVertexAttribute attrs[7] = {};
  attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
              (Uint32)offsetof(SkinnedVertex, position)};
  attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
              (Uint32)offsetof(SkinnedVertex, normal)};
  attrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
              (Uint32)offsetof(SkinnedVertex, texcoord)};
  attrs[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
              (Uint32)offsetof(SkinnedVertex, tangent)};
  attrs[4] = {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4,
              (Uint32)offsetof(SkinnedVertex, joints)};
  attrs[5] = {5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
              (Uint32)offsetof(SkinnedVertex, weights)};
  attrs[6] = {6, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM,
              (Uint32)offsetof(SkinnedVertex, color)};

  SDL_GPUColorTargetDescription color_desc = {};
  color_desc.format = sc_fmt;

  SDL_GPUGraphicsPipelineCreateInfo pi = {};
  pi.vertex_shader = vert;
  pi.fragment_shader = frag;
  pi.vertex_input_state.vertex_buffer_descriptions = &vbuf;
  pi.vertex_input_state.num_vertex_buffers = 1;
  pi.vertex_input_state.vertex_attributes = attrs;
  pi.vertex_input_state.num_vertex_attributes = 7;
  pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
  pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
  pi.target_info.color_target_descriptions = &color_desc;
  pi.target_info.num_color_targets = 1;
  pi.target_info.has_depth_stencil_target = true;
  pi.target_info.depth_stencil_format = depth_format_;
  pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  pi.depth_stencil_state.enable_depth_test = true;
  pi.depth_stencil_state.enable_depth_write = true;

  if (pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    pipeline_ = nullptr;
  }
  if (outline_pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, outline_pipeline_);
    outline_pipeline_ = nullptr;
  }
  if (cloth_pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, cloth_pipeline_);
    cloth_pipeline_ = nullptr;
  }
  pipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &pi);
  pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_FRONT;
  outline_pipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &pi);
  pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  cloth_pipeline_ = SDL_CreateGPUGraphicsPipeline(device_, &pi);
  if (!pipeline_ || !outline_pipeline_ || !cloth_pipeline_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: pipeline creation failed: %s",
                 SDL_GetError());
    return false;
  }

  assets_->register_pipeline("skinned_char", "skinned_char.vert",
                             "skinned_char.frag");
  SDL_Log("SkinnedRenderer: pipeline created (stride=%zu)",
          sizeof(SkinnedVertex));
  return true;
}

void SkinnedRenderer::init(SDL_GPUDevice *device, SDL_Window *window,
                           AssetManager *assets,
                           SDL_GPUTextureFormat depth_format) {
  if (initialized_)
    return;
  device_ = device;
  assets_ = assets;
  depth_format_ = depth_format;

  if (!build_pipeline(window))
    return;

  SDL_GPUBufferCreateInfo bi = {};
  bi.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
  bi.size = (Uint32)sizeof(BonePalette);
  bone_ssbo_ = SDL_CreateGPUBuffer(device, &bi);
  if (!bone_ssbo_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: failed to create bone SSBO");
    return;
  }

  SDL_GPUTransferBufferCreateInfo tbi = {};
  tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tbi.size = (Uint32)sizeof(BonePalette);
  bone_transfer_ = SDL_CreateGPUTransferBuffer(device, &tbi);
  if (!bone_transfer_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: failed to create bone transfer buf");
    SDL_ReleaseGPUBuffer(device, bone_ssbo_);
    bone_ssbo_ = nullptr;
    return;
  }

  initialized_ = true;
  SDL_Log("SkinnedRenderer: initialized");
}

void SkinnedRenderer::cleanup() {
  if (!initialized_)
    return;
  if (pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    pipeline_ = nullptr;
  }
  if (outline_pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, outline_pipeline_);
    outline_pipeline_ = nullptr;
  }
  if (cloth_pipeline_) {
    SDL_ReleaseGPUGraphicsPipeline(device_, cloth_pipeline_);
    cloth_pipeline_ = nullptr;
  }
  release_cloth_buffers();
  if (vbo_) {
    SDL_ReleaseGPUBuffer(device_, vbo_);
    vbo_ = nullptr;
  }
  if (ibo_) {
    SDL_ReleaseGPUBuffer(device_, ibo_);
    ibo_ = nullptr;
  }
  if (bone_ssbo_) {
    SDL_ReleaseGPUBuffer(device_, bone_ssbo_);
    bone_ssbo_ = nullptr;
  }
  if (bone_transfer_) {
    SDL_ReleaseGPUTransferBuffer(device_, bone_transfer_);
    bone_transfer_ = nullptr;
  }
  initialized_ = false;
  char_loaded_ = false;
}

void SkinnedRenderer::load_character(const std::string &path) {
  if (!initialized_)
    return;

  GltfSkinnedAsset asset = load_gltf_skinned(path);
  if (!asset.ok) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: failed to load '%s': %s", path.c_str(),
                 asset.error.c_str());
    return;
  }
  if (asset.meshes.empty()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: no meshes in '%s'", path.c_str());
    return;
  }

  skeleton_ = asset.skeleton;
  base_skeleton_ = asset.skeleton;
  root_motion_scale_ = 1.0f;

  authored_vertices_.clear();
  authored_indices_.clear();
  for (auto &mesh : asset.meshes) {
    uint32_t base = (uint32_t)authored_vertices_.size();
    authored_vertices_.insert(authored_vertices_.end(), mesh.vertices.begin(),
                              mesh.vertices.end());
    for (uint32_t idx : mesh.indices)
      authored_indices_.push_back(base + idx);
  }
  character_height_ = 0.0f;
  for (const SkinnedVertex &v : authored_vertices_)
    character_height_ = std::max(character_height_, v.position.y);

  upload_mesh(authored_vertices_, authored_indices_);
  if (!vbo_ || !ibo_)
    return;

  for (auto &clip : asset.animations)
    strip_bone_translations(clip, skeleton_.root_bone_index);

  for (auto &clip : asset.animations)
    clips_[clip.name] = std::move(clip);

  if (clips_.count("idle")) {
    mixer_.set_clip(&clips_["idle"]);
    current_clip_ = "idle";
  } else if (!clips_.empty()) {
    auto it = clips_.begin();
    mixer_.set_clip(&it->second);
    current_clip_ = it->first;
  }

  bone_map_ = BoneMap::build_from_skeleton(skeleton_);
  SDL_Log(
      "SkinnedRenderer: BoneMap — hips=%d spine=%d chest=%d neck=%d head=%d",
      bone_map_.hips, bone_map_.spine, bone_map_.chest, bone_map_.neck,
      bone_map_.head);

  char_loaded_ = true;
  SDL_Log("SkinnedRenderer: loaded '%s' (%u verts, %u indices, %zu bones)",
          path.c_str(), (uint32_t)authored_vertices_.size(), index_count_,
          skeleton_.bones.size());
}

void SkinnedRenderer::upload_mesh(const std::vector<SkinnedVertex> &verts,
                                  const std::vector<uint32_t> &indices) {
  if (vbo_) {
    SDL_ReleaseGPUBuffer(device_, vbo_);
    vbo_ = nullptr;
  }
  if (ibo_) {
    SDL_ReleaseGPUBuffer(device_, ibo_);
    ibo_ = nullptr;
  }
  index_count_ = 0;
  if (verts.empty() || indices.empty())
    return;

  vbo_ = gpu_upload_buffer(device_, verts.data(),
                           (uint32_t)(verts.size() * sizeof(SkinnedVertex)),
                           SDL_GPU_BUFFERUSAGE_VERTEX);
  ibo_ = gpu_upload_buffer(device_, indices.data(),
                           (uint32_t)(indices.size() * sizeof(uint32_t)),
                           SDL_GPU_BUFFERUSAGE_INDEX);
  if (!vbo_ || !ibo_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: VBO/IBO upload failed");
    return;
  }
  index_count_ = (uint32_t)indices.size();
}

void SkinnedRenderer::set_character(const CharacterBuild &build) {
  if (!initialized_ || !char_loaded_ || !build.ok)
    return;
  skeleton_          = build.skeleton;
  root_motion_scale_ = build.root_motion_scale;
  character_height_  = build.height_m;
  upload_mesh(build.vertices, build.indices);
  cloth_.init(build);
  rebuild_cloth_buffers();
}

void SkinnedRenderer::release_cloth_buffers() {
  if (cloth_vbo_) {
    SDL_ReleaseGPUBuffer(device_, cloth_vbo_);
    cloth_vbo_ = nullptr;
  }
  if (cloth_ibo_) {
    SDL_ReleaseGPUBuffer(device_, cloth_ibo_);
    cloth_ibo_ = nullptr;
  }
  if (cloth_transfer_) {
    SDL_ReleaseGPUTransferBuffer(device_, cloth_transfer_);
    cloth_transfer_ = nullptr;
  }
  cloth_index_count_  = 0;
  cloth_vertex_bytes_ = 0;
}

void SkinnedRenderer::rebuild_cloth_buffers() {
  release_cloth_buffers();
  cloth_world_.clear();
  const size_t cloth_n = cloth_.vertices().size();
  size_t total = cloth_n;
  std::vector<uint32_t> indices(cloth_.indices().begin(), cloth_.indices().end());
  for (Prop &prop : props_) {
    prop.first = total;
    for (uint32_t idx : prop.indices) indices.push_back((uint32_t)total + idx);
    total += prop.rest.size();
  }
  if (total == 0 || indices.empty() || !device_)
    return;

  const uint32_t bytes = (uint32_t)(total * sizeof(SkinnedVertex));

  SDL_GPUBufferCreateInfo bi = {};
  bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
  bi.size = bytes;
  cloth_vbo_ = SDL_CreateGPUBuffer(device_, &bi);

  SDL_GPUTransferBufferCreateInfo tbi = {};
  tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  tbi.size = bytes;
  cloth_transfer_ = SDL_CreateGPUTransferBuffer(device_, &tbi);

  cloth_ibo_ = gpu_upload_buffer(
      device_, indices.data(), (uint32_t)(indices.size() * sizeof(uint32_t)),
      SDL_GPU_BUFFERUSAGE_INDEX);

  if (!cloth_vbo_ || !cloth_transfer_ || !cloth_ibo_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: cloth buffer creation failed");
    release_cloth_buffers();
    return;
  }
  cloth_index_count_  = (uint32_t)indices.size();
  cloth_vertex_bytes_ = bytes;

  // Until the first simulation step, cloth collapses to a point and draws nothing.
  cloth_world_.assign(total, SkinnedVertex{});
  for (Prop &prop : props_) write_prop_vertices(prop);
}

int SkinnedRenderer::add_prop(const std::vector<SkinnedVertex> &verts,
                              const std::vector<uint32_t> &indices) {
  Prop prop;
  prop.rest    = verts;
  prop.indices = indices;
  props_.push_back(std::move(prop));
  if (initialized_)
    rebuild_cloth_buffers();
  return (int)props_.size() - 1;
}

void SkinnedRenderer::set_prop_pose(int id, const glm::mat4 &visual, float ground_z, bool visible,
                                    float flash) {
  if (id < 0 || id >= (int)props_.size())
    return;
  Prop &prop = props_[id];
  prop.visual   = visual;
  prop.ground_z = ground_z;
  prop.visible  = visible;
  prop.flash    = std::clamp(flash, 0.0f, 1.0f);
  write_prop_vertices(prop);
}

void SkinnedRenderer::write_prop_vertices(Prop &prop) {
  if (prop.rest.empty() || prop.first + prop.rest.size() > cloth_world_.size())
    return;
  const float squash = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
  const glm::mat3 rot(prop.visual);
  for (size_t i = 0; i < prop.rest.size(); ++i) {
    SkinnedVertex v = prop.rest[i];
    if (prop.visible) {
      glm::vec3 p = glm::vec3(prop.visual * glm::vec4(v.position, 1.0f));
      glm::vec3 n = rot * v.normal;
      v.position = glm::vec3(p.x, p.y, prop.ground_z + squash * p.z);
      float len = glm::length(n);
      v.normal = len > 1e-8f ? n / len : glm::vec3(0.0f, 0.0f, 1.0f);
      v.normal.z *= squash;
      if (prop.flash > 0.0f) {
        const float target[3] = {255.0f, 236.0f, 200.0f};
        for (int k = 0; k < 3; ++k)
          v.color[k] = (uint8_t)glm::mix((float)v.color[k], target[k], prop.flash);
      }
    } else {
      v.position = glm::vec3(0.0f);
    }
    cloth_world_[prop.first + i] = v;
  }
}

void SkinnedRenderer::simulate_cloth(const std::vector<BoneLocalTransform> &locals,
                                     const glm::mat4 &visual_root, float scale,
                                     float ground_z, float dt) {
  if (!initialized_ || !char_loaded_ || cloth_.empty())
    return;

  BonePalette visual = compute_bone_palette(skeleton_, locals, visual_root);

  ClothStepParams params;
  params.gravity           = glm::vec3(0.0f, 0.0f, -9.8f * scale * cloth_gravity);
  params.up                = glm::vec3(0.0f, 0.0f, 1.0f);
  params.ground_height     = 0.0f;
  params.margin            = 0.012f * scale;
  params.damping           = cloth_drag;
  params.teleport_distance = 1.5f * scale;
  cloth_.step(dt, visual, params);

  const float squash = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
  const std::vector<SkinnedVertex> &sim = cloth_.vertices();
  if (cloth_world_.size() < sim.size())
    return;
  for (size_t i = 0; i < sim.size(); ++i) {
    SkinnedVertex v = sim[i];
    v.position.z = ground_z + squash * v.position.z;
    v.normal.z *= squash;
    cloth_world_[i] = v;
  }
}

void SkinnedRenderer::use_authored_character() {
  if (!initialized_ || !char_loaded_)
    return;
  skeleton_          = base_skeleton_;
  root_motion_scale_ = 1.0f;
  character_height_  = 0.0f;
  for (const SkinnedVertex &v : authored_vertices_)
    character_height_ = std::max(character_height_, v.position.y);
  upload_mesh(authored_vertices_, authored_indices_);
  cloth_.init(CharacterBuild{});
  rebuild_cloth_buffers();
}

void SkinnedRenderer::load_animation(const std::string &name,
                                     const std::string &path) {
  GltfSkinnedAsset asset = load_gltf_skinned(path);
  if (!asset.ok) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: failed to load anim '%s': %s", path.c_str(),
                 asset.error.c_str());
    return;
  }
  std::unordered_map<std::string, int> char_bone_map;
  for (int i = 0; i < (int)skeleton_.bones.size(); ++i)
    char_bone_map[skeleton_.bones[i].name] = i;

  const auto &anim_bones = asset.skeleton.bones;

  for (auto &clip : asset.animations) {
    std::vector<GltfAnimChannel> remapped;
    remapped.reserve(clip.channels.size());
    for (auto &ch : clip.channels) {
      if (ch.bone_index < 0 || ch.bone_index >= (int)anim_bones.size())
        continue;
      const std::string &bone_name = anim_bones[ch.bone_index].name;
      auto it = char_bone_map.find(bone_name);
      if (it == char_bone_map.end())
        continue;
      ch.bone_index = it->second;
      remapped.push_back(std::move(ch));
    }
    clip.channels = std::move(remapped);
    strip_bone_translations(clip, skeleton_.root_bone_index);
    clips_[name] = std::move(clip);
  }
  SDL_Log("SkinnedRenderer: loaded animation '%s' (%zu channels remapped)",
          name.c_str(), clips_.count(name) ? clips_[name].channels.size() : 0);
}

void SkinnedRenderer::set_animation(const std::string &name) {
  auto it = clips_.find(name);
  if (it == clips_.end()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "SkinnedRenderer: animation '%s' not found", name.c_str());
    return;
  }
  if (current_clip_ != name) {
    mixer_.set_clip(&it->second);
    current_clip_ = name;
  }
}

void SkinnedRenderer::select_clip(const std::string &name,
                                  float crossfade_duration) {
  auto it = clips_.find(name);
  if (it == clips_.end())
    return;
  if (current_clip_ != name) {
    mixer_.set_clip(&it->second, crossfade_duration);
    current_clip_ = name;
  }
}

void SkinnedRenderer::update_mixer(float dt) {
  if (!initialized_ || !char_loaded_)
    return;
  mixer_.update(dt);
}

void SkinnedRenderer::sample_pose(SkinnedPose &out) const {
  if (!initialized_ || !char_loaded_)
    return;
  int num_bones = std::min((int)skeleton_.bones.size(), 65);
  out.local_transforms.resize(num_bones);
  mixer_.sample(skeleton_, out.local_transforms);
}

void SkinnedRenderer::set_playback_speed(float speed) {
  mixer_.set_playback_speed(speed);
}

void SkinnedRenderer::set_bone_palette(const BonePalette &palette) {
  palette_ = palette;
}

void SkinnedRenderer::prepare(SDL_GPUCommandBuffer *cmd) {
  if (!initialized_ || !char_loaded_ || !bone_transfer_ || !bone_ssbo_)
    return;

  void *mapped = SDL_MapGPUTransferBuffer(device_, bone_transfer_, true);
  if (!mapped)
    return;
  std::memcpy(mapped, &palette_, sizeof(BonePalette));
  SDL_UnmapGPUTransferBuffer(device_, bone_transfer_);

  SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTransferBufferLocation src = {};
  src.transfer_buffer = bone_transfer_;
  src.offset = 0;
  SDL_GPUBufferRegion dst = {};
  dst.buffer = bone_ssbo_;
  dst.offset = 0;
  dst.size = (Uint32)sizeof(BonePalette);
  SDL_UploadToGPUBuffer(cp, &src, &dst, true);

  const uint32_t cloth_bytes =
      (uint32_t)(cloth_world_.size() * sizeof(SkinnedVertex));
  if (cloth_vbo_ && cloth_transfer_ && cloth_bytes > 0 &&
      cloth_bytes == cloth_vertex_bytes_) {
    void *cm = SDL_MapGPUTransferBuffer(device_, cloth_transfer_, true);
    if (cm) {
      std::memcpy(cm, cloth_world_.data(), cloth_bytes);
      SDL_UnmapGPUTransferBuffer(device_, cloth_transfer_);
      SDL_GPUTransferBufferLocation csrc = {};
      csrc.transfer_buffer = cloth_transfer_;
      SDL_GPUBufferRegion cdst = {};
      cdst.buffer = cloth_vbo_;
      cdst.size = cloth_bytes;
      SDL_UploadToGPUBuffer(cp, &csrc, &cdst, true);
    }
  }
  SDL_EndGPUCopyPass(cp);
}

void SkinnedRenderer::draw(SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                           const SceneUniforms &uniforms,
                           SDL_GPUBuffer *lights_ssbo,
                           SDL_GPUBuffer *light_grid_ssbo,
                           SDL_GPUBuffer *light_indices_ssbo,
                           SDL_GPUTexture *light_tex,
                           SDL_GPUSampler *light_smp,
                           SDL_GPUTexture *fluence_tex,
                           SDL_GPUSampler *fluence_smp) {
  if (!initialized_ || !char_loaded_ || !vbo_ || !ibo_)
    return;
  if (!pipeline_) {
    SDL_Log("SkinnedRenderer: pipeline null, skipping draw");
    return;
  }

  struct CharacterDrawUniforms {
    float squash, outline_width, rim, is_outline;
    float ground_x, ground_y, ground_z, facet;
    float outline_r, outline_g, outline_b, _pad1;
  };

  auto draw_with = [&](SDL_GPUGraphicsPipeline *pipeline, bool outline,
                       SDL_GPUBuffer *vbuf, SDL_GPUBuffer *ibuf, uint32_t count) {
    SDL_BindGPUGraphicsPipeline(pass, pipeline);

    SDL_BindGPUVertexStorageBuffers(pass, 0, &bone_ssbo_, 1);

    SDL_GPUTextureSamplerBinding tsb[2] = {{light_tex, light_smp},
                                           {fluence_tex, fluence_smp}};
    SDL_BindGPUFragmentSamplers(pass, 0, tsb, 2);

    SDL_GPUBuffer *frag_ssbos[3] = {lights_ssbo, light_grid_ssbo,
                                    light_indices_ssbo};
    SDL_BindGPUFragmentStorageBuffers(pass, 0, frag_ssbos, 3);

    CharacterDrawUniforms cu = {};
    cu.squash        = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
    cu.outline_width = outline ? outline_width : 0.0f;
    cu.rim           = rim_strength;
    cu.is_outline    = outline ? 1.0f : 0.0f;
    cu.ground_x      = ground_position.x;
    cu.ground_y      = ground_position.y;
    cu.ground_z      = ground_position.z;
    cu.facet         = facet;
    cu.outline_r     = outline_color.r;
    cu.outline_g     = outline_color.g;
    cu.outline_b     = outline_color.b;

    SDL_PushGPUVertexUniformData(cmd, 0, &uniforms, sizeof(SceneUniforms));
    SDL_PushGPUVertexUniformData(cmd, 1, &cu, sizeof(cu));
    SDL_PushGPUFragmentUniformData(cmd, 0, &uniforms, sizeof(SceneUniforms));

    SDL_GPUBufferBinding vb = {vbuf, 0};
    SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
    SDL_GPUBufferBinding ib = {ibuf, 0};
    SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);

    SDL_DrawGPUIndexedPrimitives(pass, count, 1, 0, 0, 0);
  };

  draw_with(pipeline_, false, vbo_, ibo_, index_count_);
  const bool cloth_ready = cloth_pipeline_ && cloth_vbo_ && cloth_ibo_ &&
                           cloth_index_count_ > 0 &&
                           cloth_world_.size() * sizeof(SkinnedVertex) == cloth_vertex_bytes_;
  if (cloth_ready)
    draw_with(cloth_pipeline_, false, cloth_vbo_, cloth_ibo_, cloth_index_count_);
  if (outline_pipeline_ && outline_width > 0.0f)
    draw_with(outline_pipeline_, true, vbo_, ibo_, index_count_);
}
