#include "omc/platform/text_input.hpp"

#if !defined(__ANDROID__)

namespace omc::platform {

void text_input_show() {}
void text_input_hide() {}
std::string text_input_take() { return {}; }

}

#endif
