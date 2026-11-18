#pragma once

#include "omc/app/shell_widgets.hpp"

namespace omc::app {
class RetailGlue;
}

namespace omc::app::shell {

class GlueSkin : public UiSkin {
public:
    explicit GlueSkin(RetailGlue& rg) : rg_(rg) {}
    static bool switched_off();
    static bool label_old();
    bool panel(Ui& ui, Rect r) override;
    int button(Ui& ui, Rect r, const std::string& label, ButtonKind kind, float hover, bool pressed, bool enabled) override;
    bool item(Ui& ui, Rect r, bool selected, float hover) override;

private:
    RetailGlue& rg_;
};

}
