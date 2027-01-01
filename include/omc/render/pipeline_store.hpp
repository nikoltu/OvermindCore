#pragma once

#include <string>

namespace omc::render {

void set_pipeline_path(const std::string& path);
void save_pipelines();
void pipelines_proven();
std::string pipelines_line();

}
