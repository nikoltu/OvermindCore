#pragma once

#include <memory>
#include <string>
#include <vector>

namespace omc::casc {
class Storage;
}

namespace omc::app {

class MeleeModels;
struct StoryWanted;

std::vector<std::vector<unsigned char>> read_scene_files(const casc::Storage& store, const std::vector<std::string>& roots, std::string rel);

class SceneAhead {
public:
    static bool old();
    void list(const std::vector<std::string>& words, std::vector<std::string> roots);
    void step(MeleeModels& models, casc::Storage& store);
    std::size_t left() const { return paths_.size() + (now_ ? 1 : 0); }

private:
    std::vector<std::string> paths_, roots_;
    std::shared_ptr<StoryWanted> now_;
};

}
