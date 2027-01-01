#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace omc::app::platform {

std::string config_path();
std::string get_config(const std::string& key);
bool set_config(const std::string& key, const std::string& value);
bool save_folder(const std::string& key, const std::string& folder, const char* done, std::string& note);
bool config_started_empty();
std::size_t config_read_count();
std::size_t config_stat_count();

std::string pick_folder(const std::string& title);

void alert(const std::string& title, const std::string& message);

void process_memory_mb(double& working_set, double& private_bytes);

bool attach_parent_console();
double double_click_ms();
std::string clipboard_text();
bool open_folder(const std::string& path);

struct MapEntry {
    std::string path;
    std::string name;
    bool casc = false;
    bool folder = false;
};
std::vector<MapEntry> list_maps(const std::string& root, int max_depth = 4);

class Connection {
public:
    virtual ~Connection() = default;
    virtual int recv(void* buf, int len) = 0;
    virtual bool send_all(const void* buf, int len) = 0;
    virtual void close() = 0;
};

class Listener {
public:
    virtual ~Listener() = default;
    virtual std::unique_ptr<Connection> accept() = 0;
    virtual void close() = 0;
};

std::unique_ptr<Listener> listen_tcp(int port, std::string& error);

class LoadingScreen {
public:
    explicit LoadingScreen(const std::string& title);
    ~LoadingScreen();
    LoadingScreen(const LoadingScreen&) = delete;
    LoadingScreen& operator=(const LoadingScreen&) = delete;

    void progress(float frac, const std::string& label);
    bool holds() const;
    void hold(float frac, const std::string& label);
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
