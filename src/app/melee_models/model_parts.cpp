#include "model_parts.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <utility>

#include "omc/casc/storage.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/core/par_rows.hpp"

namespace omc::app {

bool room_models_old() {
    static const bool old = std::getenv("OMC_ROOM_MODELS_OLD") != nullptr;
    return old;
}

ModelWork::~ModelWork() {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        stop_ = true;
    }
    work_.notify_all();
    for (std::thread& t : threads_) t.join();
}

std::shared_ptr<ModelWork::Job> ModelWork::start(std::function<void()> run) {
    constexpr std::size_t kThreads = 2;
    auto job = std::make_shared<Job>();
    job->run = std::move(run);
    {
        const std::lock_guard<std::mutex> hold(lock_);
        queue_.push_back(job);
    }
    if (threads_.size() < kThreads) threads_.emplace_back([this] { loop(); });
    work_.notify_one();
    return job;
}

bool ModelWork::done(const std::shared_ptr<Job>& job) {
    const std::lock_guard<std::mutex> hold(lock_);
    return job->done;
}

void ModelWork::settle() {
    std::unique_lock<std::mutex> hold(lock_);
    queue_.clear();
    idle_.wait(hold, [this] { return running_ == 0; });
}

void ModelWork::loop() {
    render::frame_prof_muted() = true;
    core::RowPool::here_only() = true;
    std::unique_lock<std::mutex> hold(lock_);
    for (;;) {
        work_.wait(hold, [this] { return stop_ || !queue_.empty(); });
        if (stop_) return;
        std::shared_ptr<Job> job = queue_.front().lock();
        queue_.pop_front();
        if (!job) continue;
        ++running_;
        const std::function<void()> run = std::move(job->run);
        hold.unlock();
        try {
            run();
        } catch (const std::exception&) {
        }
        hold.lock();
        job->done = true;
        hold.unlock();
        job.reset();
        hold.lock();
        --running_;
        idle_.notify_all();
    }
}

ModelAttempt*& ModelAttempt::now() {
    static thread_local ModelAttempt* a = nullptr;
    return a;
}

void ModelAttempt::hold() const {
    if (waiting) throw ModelPending{};
}

bool ModelAttempt::wait_for(const std::shared_ptr<ModelWork::Job>& job) {
    const bool done = work_.done(job);
    waiting = waiting || !done;
    return done;
}

static bool enough(const formats::Model& m, ModelAttempt::Until until) {
    switch (until) {
        case ModelAttempt::Until::Read: return true;
        case ModelAttempt::Until::Shown: return m.vertex_count > 0;
        case ModelAttempt::Until::Solid: return m.vertex_count > 0 && !m.indices.empty();
        case ModelAttempt::Until::Moves: return !m.sequences.empty();
    }
    return true;
}

void ModelAttempt::need(const casc::Storage& store, const std::vector<std::string>& names, Until until) {
    if (names.empty()) return;
    std::string key = std::to_string(int(until));
    for (const std::string& n : names) key += "|" + n;
    Files& f = files_[key];
    if (!f.job) {
        f.parts = std::make_shared<std::vector<Part>>();
        f.job = work_.start([&store, names, until, parts = f.parts] {
            for (const std::string& name : names) {
                Part p;
                p.name = name;
                try {
                    p.parsed = std::make_shared<formats::M3>(formats::M3::parse(store.read_by_name(name)));
                    p.model = p.parsed->decode_model();
                    p.ok = true;
                } catch (const std::exception&) {
                }
                parts->push_back(std::move(p));
                if (parts->back().ok && enough(parts->back().model, until)) break;
            }
        });
    }
    wait_for(f.job);
}

void ModelAttempt::need_anims(const casc::Storage& store, const data::Catalog& cat, const std::string& model_id, bool story) {
    if (!required_anims_wanted()) return;
    for (const std::vector<std::string>& names : required_anim_files(cat, model_id, story)) need(store, names, Until::Moves);
}

void ModelAttempt::need_copy(const MeleeModels::Portrait& of) {
    if (!copy_job_) {
        copy_ = std::make_shared<std::unique_ptr<MeleeModels::Portrait>>();
        copy_job_ = work_.start([from = &of, to = copy_] { *to = std::make_unique<MeleeModels::Portrait>(*from); });
    }
    wait_for(copy_job_);
}

std::unique_ptr<MeleeModels::Portrait> ModelAttempt::take_copy() { return copy_ ? std::move(*copy_) : nullptr; }

ModelAttempt::Part* ModelAttempt::find(const std::string& name) {
    for (auto& [key, f] : files_)
        if (work_.done(f.job))
            for (Part& p : *f.parts)
                if (p.name == name && !p.taken) return &p;
    return nullptr;
}

bool read_model(const casc::Storage& store, const std::string& name, formats::Model& out, const std::function<void(const formats::M3&)>& seen) {
    if (ModelAttempt* a = ModelAttempt::now()) {
        ModelAttempt::Part* p = a->find(name);
        if (!p && a->every_file) {
            a->need(store, {name}, ModelAttempt::Until::Read);
            a->hold();
            p = a->find(name);
        }
        if (p) {
            if (p->parsed && seen) try {
                    seen(*p->parsed);
                } catch (const std::exception&) {
                    return false;
                }
            if (!p->ok) return false;
            if (a->twice) {
                out = p->model;
            } else {
                out = std::move(p->model);
                p->taken = true;
            }
            return true;
        }
    }
    OMC_PROF_SCOPE("models.file");
    try {
        const formats::M3 parsed = formats::M3::parse(store.read_by_name(name));
        if (seen) seen(parsed);
        out = parsed.decode_model();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}
