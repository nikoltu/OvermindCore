#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "omc/app/melee_models.hpp"

namespace omc::app {

struct ModelPending {};

class ModelWork {
public:
    struct Job {
        std::function<void()> run;
        bool done = false;
    };
    ModelWork() = default;
    ~ModelWork();
    ModelWork(const ModelWork&) = delete;
    ModelWork& operator=(const ModelWork&) = delete;

    std::shared_ptr<Job> start(std::function<void()> run);
    bool done(const std::shared_ptr<Job>& job);
    void settle();

private:
    void loop();
    std::mutex lock_;
    std::condition_variable work_, idle_;
    std::deque<std::weak_ptr<Job>> queue_;
    std::vector<std::thread> threads_;
    int running_ = 0;
    bool stop_ = false;
};

class ModelAttempt {
public:
    enum class Until { Read, Shown, Solid, Moves };
    struct Part {
        std::string name;
        std::shared_ptr<formats::M3> parsed;
        formats::Model model;
        bool ok = false, taken = false;
    };

    explicit ModelAttempt(ModelWork& work) : work_(work) {}

    void need(const casc::Storage& store, const std::vector<std::string>& names, Until until);
    void need_anims(const casc::Storage& store, const data::Catalog& cat, const std::string& model_id, bool story);
    void need_copy(const MeleeModels::Portrait& of);
    std::unique_ptr<MeleeModels::Portrait> take_copy();
    bool wait_for(const std::shared_ptr<ModelWork::Job>& job);
    void hold() const;
    Part* find(const std::string& name);
    void forget() { files_.clear(); }

    bool waiting = false;
    bool twice = false;
    bool every_file = false;
    std::uint64_t used = 0;

    static ModelAttempt*& now();

    struct Scope {
        ModelAttempt* before;
        explicit Scope(ModelAttempt* a) : before(now()) { now() = a; }
        ~Scope() { now() = before; }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

private:
    struct Files {
        std::shared_ptr<ModelWork::Job> job;
        std::shared_ptr<std::vector<Part>> parts;
    };
    ModelWork& work_;
    std::map<std::string, Files> files_;
    std::shared_ptr<ModelWork::Job> copy_job_;
    std::shared_ptr<std::unique_ptr<MeleeModels::Portrait>> copy_;
};

bool read_model(const casc::Storage& store, const std::string& name, formats::Model& out, const std::function<void(const formats::M3&)>& seen = {});
bool required_anims_wanted();
std::vector<std::vector<std::string>> required_anim_files(const data::Catalog& cat, const std::string& model_id, bool story);

}
