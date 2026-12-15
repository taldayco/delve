#pragma once
#include "skeletal_animation.h"
#include "../rig.h"
#include "../character/character_builder.h"
#include "../character/character_cloth.h"
#include "../../engine/core/gltf_loader.h"
#include "../../engine/core/asset_manager.h"
#include "../../engine/gpu/gpu.h"
#include "../terrain/terrain_mesh.h"
#include <SDL3/SDL_gpu.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>

class SkinnedRenderer {
public:
    void init(SDL_GPUDevice *device, SDL_Window *window, AssetManager *assets,
              SDL_GPUTextureFormat depth_format);
    void cleanup();

    void load_character(const std::string &path);
    void set_character(const CharacterBuild &build);
    void use_authored_character();
    void load_animation(const std::string &name, const std::string &path);
    void set_animation(const std::string &name);

    void prepare(SDL_GPUCommandBuffer *cmd);
    void draw(SDL_GPURenderPass *pass,
              SDL_GPUCommandBuffer *cmd,
              const SceneUniforms &uniforms,
              SDL_GPUBuffer *lights_ssbo,
              SDL_GPUBuffer *light_grid_ssbo,
              SDL_GPUBuffer *light_indices_ssbo,
              SDL_GPUTexture *light_tex,
              SDL_GPUSampler *light_smp,
              SDL_GPUTexture *fluence_tex,
              SDL_GPUSampler *fluence_smp);

    bool is_initialized() const { return initialized_; }
    bool has_character()  const { return char_loaded_; }

    void select_clip(const std::string &name, float crossfade_duration = 0.25f);
    void update_mixer(float dt);
    void sample_pose(SkinnedPose &out) const;
    void set_playback_speed(float speed);
    void set_bone_palette(const BonePalette &palette);
    void simulate_cloth(const std::vector<BoneLocalTransform> &locals,
                        const glm::mat4 &visual_root, float scale, float ground_z, float dt);
    bool has_cloth() const { return !cloth_.empty(); }

    // A rigid prop (the held or dropped weapon). `visual` places it in visual space:
    // world x/y, unsquashed height above ground_z.
    // Returns the prop's id. `flash` (0..1) whitens it, for hit feedback.
    int  add_prop(const std::vector<SkinnedVertex> &verts, const std::vector<uint32_t> &indices);
    void set_prop_pose(int prop, const glm::mat4 &visual, float ground_z, bool visible, float flash = 0.0f);
    float cloth_max_stretch() const { return cloth_.max_stretch(); }

    const GltfSkeleton &get_skeleton() const { return skeleton_; }
    const GltfSkeleton &get_base_skeleton() const { return base_skeleton_; }
    const BoneMap      &get_bone_map() const { return bone_map_; }
    float root_motion_scale() const { return root_motion_scale_; }
    float character_height() const { return character_height_; }

    float     debug_uniform_scale = 1.0f;
    float     outline_width       = 0.05f;
    float     rim_strength        = 1.0f;
    float     facet               = 0.15f;
    float     cloth_gravity       = 1.0f;
    float     cloth_drag          = 0.03f;
    glm::vec3 outline_color{0.03f, 0.03f, 0.04f};
    glm::vec3 ground_position{0.0f};

private:
    bool build_pipeline(SDL_Window *window);
    void upload_mesh(const std::vector<SkinnedVertex> &verts,
                     const std::vector<uint32_t> &indices);
    void rebuild_cloth_buffers();
    void release_cloth_buffers();

    SDL_GPUDevice           *device_        = nullptr;
    AssetManager            *assets_        = nullptr;
    SDL_GPUGraphicsPipeline *pipeline_      = nullptr;
    SDL_GPUGraphicsPipeline *outline_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline *cloth_pipeline_   = nullptr;
    SDL_GPUBuffer           *cloth_vbo_        = nullptr;
    SDL_GPUBuffer           *cloth_ibo_        = nullptr;
    SDL_GPUTransferBuffer   *cloth_transfer_   = nullptr;
    uint32_t                 cloth_index_count_ = 0;
    uint32_t                 cloth_vertex_bytes_ = 0;
    CharacterCloth           cloth_;
    std::vector<SkinnedVertex> cloth_world_;   // cloth vertices, then prop vertices
    struct Prop {
        std::vector<SkinnedVertex> rest;
        std::vector<uint32_t>      indices;
        glm::mat4                  visual{1.0f};
        float                      ground_z = 0.0f;
        float                      flash    = 0.0f;
        bool                       visible  = false;
        size_t                     first    = 0;   // offset into cloth_world_
    };
    std::vector<Prop> props_;
    void write_prop_vertices(Prop &prop);
    SDL_GPUBuffer           *vbo_           = nullptr;
    SDL_GPUBuffer           *ibo_           = nullptr;
    SDL_GPUBuffer           *bone_ssbo_     = nullptr;
    SDL_GPUTransferBuffer   *bone_transfer_ = nullptr;
    uint32_t                 index_count_   = 0;

    GltfSkeleton                                       skeleton_;
    GltfSkeleton                                       base_skeleton_;
    std::vector<SkinnedVertex>                         authored_vertices_;
    std::vector<uint32_t>                              authored_indices_;
    float                                              root_motion_scale_ = 1.0f;
    float                                              character_height_  = 1.77f;
    std::unordered_map<std::string, GltfAnimationClip> clips_;
    AnimationMixer                                     mixer_;
    BonePalette                                        palette_{};
    BoneMap                                            bone_map_;

    std::string current_clip_;

    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    bool initialized_  = false;
    bool char_loaded_  = false;
};
