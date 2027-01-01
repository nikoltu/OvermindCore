#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

#include "omc/campaign/texture_words.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/m3.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}
namespace omc::campaign {
class TextureDefs;
}

namespace omc::app {

bool room_models_old();

class ModelAttempt;
struct ModelWaits;

enum class ModelUse : std::uint8_t { Unit, Weapon, Effect, Beam, Death };

class MeleeModels {
public:
    MeleeModels();
    ~MeleeModels();
    void load(casc::Storage& store);

    const formats::Model* model_for(const std::string& type_token) const;

    const formats::Model* ensure(casc::Storage& store, const std::string& type_token);
    void ensure_all(casc::Storage& store, const std::vector<std::string>& tokens, std::size_t limit_bytes = 0);
    static std::size_t memory_limit();
    using TypeAnim = std::pair<std::string, bool>;
    bool set_type_anims(casc::Storage& store, const std::string& token, const std::vector<TypeAnim>& files);
    void clear_type_anims();
    bool over_limit() const;
    std::set<std::string> held_names() const;
    void drop_without_terrain(const std::set<std::string>& keep);
    const formats::Model* ensure_build(casc::Storage& store, const std::string& type_token);

    const formats::Model* doodad_model(casc::Storage& store, const std::string& doodad_type,
                                       int variation = 0);
    const formats::Model* doodad_projectors(casc::Storage& store, const std::string& doodad_type,
                                            int variation = 0);
    const formats::Model* doodad_terrain(casc::Storage& store, const std::string& doodad_type, int variation = 0);
    const formats::Model* foliage_model(casc::Storage& store, const std::string& foliage_id, int variation = 0);
    bool doodad_adjusts_terrain(casc::Storage& store, const std::string& doodad_type);
    void set_tileset(casc::Storage& store, const std::string& tileset);
    const std::string& texture_prop() const { return texture_prop_; }

    const formats::Model* carry_model(casc::Storage& store, const std::string& node_type);

    const formats::Model* missile_model(casc::Storage& store, const std::string& weapon_id);
    const formats::Model* impact_model(casc::Storage& store, const std::string& weapon_id);
    const formats::Model* launch_model(casc::Storage& store, const std::string& weapon_id);
    struct BeamModel {
        const formats::Model* model = nullptr;
        bool continuous = false;
        float scale = 1.0f;
    };
    BeamModel beam_model(casc::Storage& store, const std::string& weapon_id);
    struct BurnState {
        std::string state;
        const formats::Model* model = nullptr;
    };
    const std::vector<BurnState>& burn_states(casc::Storage& store, const std::string& unit_id);
    const formats::Model* cmodel(casc::Storage& store, const std::string& cmodel_id);
    const formats::Model* sky_model(casc::Storage& store, const std::string& model_id);
    const formats::Model* effect_cmodel(casc::Storage& store, const std::string& cmodel_id);
    struct Glazed {
        const formats::Model* model = nullptr;
        std::uint32_t first_seq = 0;
    };
    Glazed glazed_model(const formats::Model& body, const formats::Model& glaze);
    struct TexturePick {
        std::string id, slot, file;
    };
    const formats::Model* textured_model(casc::Storage& store, const formats::Model& body, const std::vector<TexturePick>& picks,
                                         const std::string& token = {});
    const formats::Model* dressed_model(casc::Storage& store, const formats::Model& body, const std::string& token, const std::string& expression, std::uint32_t pick);
    BeamModel actor_beam_model(casc::Storage& store, const std::string& beam_actor_id);
    const formats::Model* death_model(casc::Storage& store, const std::string& actor_model_id, unsigned pick = 0);
    const formats::Model* scaffold_model(casc::Storage& store, const std::string& actor_model_id, float scale[3]);
    const formats::Model* scaffold_projector(casc::Storage& store, const std::string& actor_model_id, float scale[3]);
    static bool prepare_decal_model(formats::Model& model, const std::string& label);
    const formats::Model* unit_splat(casc::Storage& store, const std::string& unit_id);
    bool unit_splat_from_actor(const std::string& unit_id) const { return actor_created_splats_.count(unit_id) != 0; }
    struct GroundDecal {
        formats::Model model;
        bool has_forward = false;
        float forward[2] = {0.0f, -1.0f};
        float offset[2] = {0.0f, 0.0f};
        float scale = 1.0f;
    };
    const GroundDecal* unit_ground_decal(casc::Storage& store, const std::string& unit_id);
    float unit_splat_scale(const std::string& unit_id) const {
        const auto it = splat_scale_by_unit_.find(unit_id);
        return it == splat_scale_by_unit_.end() ? 1.0f : it->second;
    }
    const formats::Model* actor_splat(casc::Storage& store, const std::string& actor_id);
    struct Portrait {
        formats::Model model;
        std::string path;
        float fov_rad = 0.0f;
        float anim_speed = 1.0f;
        formats::M3AnimRef fov_ref;
        int cam_bone = -1;
        float znear = 0.0f;
        float zfar = 0.0f;
        float dof_focus = 0.0f, dof_start = 0.0f, dof_end = 0.0f, dof_amount = 0.0f;
        formats::M3AnimRef dof_ref[4];
        data::EnvLight light;
        bool ok = false;
        bool cutscene_anims = false;
        float model_scale[3] = {1.0f, 1.0f, 1.0f};
        std::string story_alias;
    };
    const Portrait* portrait(casc::Storage& store, const std::string& unit_id);
    const Portrait* camera_model(casc::Storage& store, const std::string& model_id, const std::string& light_id, const std::string& camera = std::string());
    const Portrait* cutscene_model(casc::Storage& store, const std::string& model_id, const std::string& light_id);
    const Portrait* speaker_portrait(casc::Storage& store, const std::string& unit_id, const std::string& model_id, const std::string& camera = std::string());
    struct Focus {
        float focus = 0.0f, start = 0.0f, end = 0.0f, amount = 0.0f;
    };
    static Focus camera_focus(const Portrait& p, std::uint32_t seq, float time_ms);
    static Focus portrait_focus(const Portrait& p, const std::string& sequence, float time_ms);
    static float story_fovy(const Portrait& p, std::uint32_t seq, float time_ms);
    const Portrait* scene_model(casc::Storage& store, const std::string& path, const std::vector<std::string>& anim_files);

    const std::set<std::string>& doodad_misses() const { return doodad_misses_; }

    std::vector<std::string> resolved() const;

    size_t size() const { return models_.size(); }

    static const std::vector<std::string>& type_tokens();

private:
    void resolve_one(casc::Storage& store, const std::string& token);
    bool apply_type_anims(casc::Storage& store, const std::string& token);
    bool apply_type_anims(casc::Storage& store, const std::string& token, const std::string& key);
    std::map<std::string, std::vector<TypeAnim>> type_anims_;
    std::map<std::string, formats::Model> anim_base_;
    data::Catalog& catalog(casc::Storage& store);
    data::Catalog& unit_catalog(casc::Storage& store, const std::string& token, bool& story);
    data::Catalog& portrait_catalog(casc::Storage& store, const std::string& unit_id, bool& story);
    data::Catalog& model_catalog(casc::Storage& store, const std::string& model_id, bool& story);
    void open_story_catalog(casc::Storage& store);
    void finish_story_portrait(casc::Storage& store, const data::Catalog& cat, const std::string& model_id, formats::Model& model);
    std::unique_ptr<data::Catalog> story_catalog_;
    bool story_ready_ = false;
    std::unique_ptr<data::Catalog> glue_story_catalog_;
    bool glue_story_ready_ = false;

    std::map<std::string, formats::Model> models_;
    std::map<std::string, formats::Model> doodads_;
    std::map<std::string, formats::Model> carries_;
    std::map<std::string, formats::Model> missiles_;
    std::map<std::string, formats::Model> impacts_;
    std::map<std::string, formats::Model> launches_;
    struct BeamSlot { formats::Model model; bool continuous = false; float scale = 1.0f; };
    std::map<std::string, BeamSlot> beams_;
    struct GlazedSlot {
        formats::Model model;
        std::uint32_t first_seq = 0;
        std::uint64_t body_id = 0, glaze_id = 0, glaze_version = 0;
    };
    std::map<std::pair<const formats::Model*, const formats::Model*>, GlazedSlot> glazed_;
    struct TexturedSlot {
        std::unique_ptr<formats::Model> model;
        std::uint64_t body_id = 0;
        bool changed = false;
    };
    std::map<std::pair<const formats::Model*, std::string>, TexturedSlot> textured_;
    std::unique_ptr<campaign::TextureDefs> texture_defs_;
    struct Wardrobe {
        std::string model;
        std::vector<std::string> groups, pictures;
        bool listed = false;
        std::vector<campaign::TextureDeclare> declares;
    };
    Wardrobe& wardrobe(casc::Storage& store, const std::string& token);
    std::map<std::string, Wardrobe> wardrobes_;
    std::vector<std::string> layer_pictures_;
    std::map<std::string, std::string> weapon_beam_;
    std::map<std::string, std::vector<BurnState>> burn_;
    std::map<std::string, formats::Model> burn_models_;
    std::map<std::string, formats::Model> deaths_;
    struct Scaffold {
        formats::Model model;
        float scale[3] = {1.0f, 1.0f, 1.0f};
    };
    std::map<std::string, Scaffold> scaffolds_;
    std::map<std::string, formats::Model> splats_;
    std::map<std::string, formats::Model> actor_splats_;
    std::map<std::string, formats::Model> projector_decals_;
    formats::Model load_splat_model(casc::Storage& store, const std::string& actor_id);
    std::map<std::string, Portrait> portraits_;
    std::map<std::string, std::string> splat_actor_by_unit_;
    std::map<std::string, float> splat_scale_by_unit_;
    std::map<std::string, GroundDecal> ground_decals_;
    std::set<std::string> actor_created_splats_;
    bool splat_index_built_ = false;
    std::set<std::string> doodad_misses_;
    std::string texture_prop_;
    std::set<std::string> unit_prop_done_;

public:
    const formats::Model* ensure_variation(casc::Storage& store, const std::string& token, unsigned pick);

    void share_catalog(data::Catalog* cat) { shared_catalog_ = cat; }
    std::size_t memory_bytes(std::size_t* count) const;
    bool prefetch(casc::Storage& store, const std::string& token);
    bool prefetch_portrait(casc::Storage& store, const std::string& unit_id);
    bool camera_ready(casc::Storage& store, const std::string& model_id, const std::string& light_id, const std::string& camera = std::string(), bool late = false);
    bool build_ready(casc::Storage& store, const std::string& token), variation_ready(casc::Storage& store, const std::string& token, unsigned pick);
    bool let_go(const std::string& key, bool late), given_up(const std::string& key) const, unit_late(casc::Storage& store, const std::string& token);
    bool scene_ready(casc::Storage& store, const std::string& path, const std::vector<std::string>& anim_files, bool late = false);
    bool speaker_ready(casc::Storage& store, const std::string& unit_id, const std::string& model_id, const std::string& camera = std::string());
    bool unit_ready(casc::Storage& store, const std::string& token, std::size_t limit_bytes = 0);
    bool effect_ready(casc::Storage& store, ModelUse use, const std::string& id, unsigned pick, std::vector<const formats::Model*>& made);
    bool missing_unit(const std::string& token) const;
    void let_go_waits();
    std::shared_ptr<void> aside(std::function<void()> run);
    bool aside_done(const std::shared_ptr<void>& job);

private:
    data::Catalog* shared_catalog_ = nullptr;
    std::vector<std::string> unit_candidates(casc::Storage& store, const std::string& token, bool& story, std::string& model_id);
    bool portrait_source(casc::Storage& store, const std::string& unit_id, std::string& expand_id, std::string& rel);
    std::string doodad_key(const std::string& type, int variation) const {
        std::string k = variation > 0 ? type + '#' + std::to_string(variation) : type;
        if (!texture_prop_.empty()) k += '@' + texture_prop_;
        return k;
    }
    struct Decoded { formats::Model model; std::string name; };
    std::map<std::string, Decoded> decoded_;
    std::optional<std::unordered_set<std::string>> story_ids_;
    bool story_ids_ready_ = false;
    mutable std::size_t weighed_count_ = 0, weighed_bytes_ = 0;
    std::unique_ptr<data::Catalog> catalog_;
    bool catalog_ready_ = false;
    bool attempt(const std::string& key, const std::function<void(ModelAttempt&)>& run);
    bool story_ids_apart(casc::Storage& store, const std::vector<std::string>& roots);
    bool story_catalog_apart(casc::Storage& store, const std::vector<std::string>& roots, bool glue = false);
    std::unique_ptr<ModelWaits> waits_;
};

}
