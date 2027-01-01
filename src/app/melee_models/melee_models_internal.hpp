#pragma once

#include "omc/app/melee_models.hpp"

namespace omc::app {

const char* const kAssetRoots[] = {
    "mods/liberty.sc2mod/base.sc2assets/",
    "mods/swarm.sc2mod/base.sc2assets/",
    "mods/void.sc2mod/base.sc2assets/",
    "mods/core.sc2mod/base.sc2assets/",
};

const char* const kStoryDataRoots[] = {
    "campaigns/liberty.sc2campaign/base.sc2data",
    "campaigns/swarm.sc2campaign/base.sc2data",
    "campaigns/void.sc2campaign/base.sc2data",
};

const char* const kStoryAssetRoots[] = {
    "campaigns/liberty.sc2campaign/base.sc2assets/",
    "campaigns/swarm.sc2campaign/base.sc2assets/",
    "campaigns/void.sc2campaign/base.sc2assets/",
};

const char* const kStoryLanguageRoots[] = {
    "campaigns/liberty.sc2campaign/enus.sc2assets/",
    "campaigns/swarm.sc2campaign/enus.sc2assets/",
    "campaigns/void.sc2campaign/enus.sc2assets/",
};

bool try_decode(casc::Storage& store, const std::string& name, formats::Model& out);
void apply_texture_declares(casc::Storage& store, const data::Catalog& cat, const std::string& model_id,
                            const std::string& prop, formats::Model& model);
bool asset_ships(const casc::Storage& store, const std::string& rel, bool story);
void bind_story_textures(const casc::Storage& store, formats::Model& model);
void append_anims(formats::Model& model, formats::Model&& anims, bool replace_same, bool skip_same);
void graft_required_anims(casc::Storage& store, const data::Catalog& cat, const std::string& model_id, formats::Model& model, bool story, bool add_missing = false);
bool story_portrait_old();
std::string with_variation(const std::string& path, int variation);

}
