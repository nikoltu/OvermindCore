#pragma once

#include <functional>
#include <map>
#include <string>

#include "omc/app/glue_backdrop.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_widgets.hpp"

namespace omc::app::shell {

class GlueSkin : public UiSkin {
public:
    explicit GlueSkin(RetailGlue& rg) : rg_(rg) {}
    using BackdropFn = std::function<const GlueBackdrop::Frame*(std::uint32_t w, std::uint32_t h)>;
    void set_backdrop(BackdropFn fn) { backdrop_ = std::move(fn); }
    bool background(Ui& ui) override;
    static bool switched_off();
    static bool label_old();
    bool panel(Ui& ui, Rect r) override;
    int button(Ui& ui, Rect r, const std::string& label, ButtonKind kind, float hover, bool pressed, bool enabled) override;
    bool item(Ui& ui, Rect r, bool selected, float hover) override;
    bool pulldown(Ui& ui, Rect r, const std::string& label, float hover, bool enabled) override;
    bool pulldown_geom(Ui& ui, PulldownGeom& g) override;
    bool pulldown_menu(Ui& ui, Rect lr, const std::vector<std::string>& rows, const PulldownGeom& g, int sel, int hot) override;
    static bool pulldown_old();

private:
    const RetailGlue::ListGeom& list_geom(const std::string& tpl);
    std::map<std::string, RetailGlue::ListGeom> geoms_;
    RetailGlue& rg_;
    BackdropFn backdrop_;
};

}
