bool layout_solve_old() { return std::getenv("OMC_LAYOUT_SOLVE_OLD") != nullptr; }

std::string lower_name(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

class FlatSolver {
public:
    FlatSolver(const Frame& root, const Rect& canvas, const SolveOptions& opts) : canvas_(canvas), opts_(opts) {
        g_ = GlobalResolve{nullptr, nullptr, &opts.text, &opts.collapsed, &opts.style_height, &opts.text_width};
        g_.aspect = canvas.h > 0.0f ? canvas.w / canvas.h : 0.0f;
        add(root, -1, 0);
    }

    bool prepare() {
        steps_.reserve(nodes_.size());
        plan(0, nullptr);
        for (int i = 0; i < int(nodes_.size()) && !ambiguous_; ++i)
            if (nodes_[std::size_t(i)].kid_count) plan_kids(i);
        return !ambiguous_;
    }

    std::vector<SolvedFrame> solve() {
        std::vector<Rect> cur(nodes_.size()), prev;
        constexpr int kMaxPasses = 64;
        for (int pass = 0; pass < kMaxPasses; ++pass) {
            for (const Step& s : steps_) cur[std::size_t(s.node)] = place(s, cur, prev);
            const bool stable = pass > 0 && same(cur, prev);
            if (stable) break;
            if (pass + 1 < kMaxPasses) {
                prev.resize(cur.size());
                prev.swap(cur);
            }
        }
        std::vector<SolvedFrame> out;
        out.reserve(nodes_.size());
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            const Node& n = nodes_[i];
            const Frame& f = *n.frame;
            out.push_back({cur[i], f.type, f.name, display_text(f, &opts_.text), n.parent < 0 ? std::string() : nodes_[std::size_t(n.parent)].frame->name, n.depth,
                           texture_ref(f), visible_ref(f), accepts_mouse_ref(f), shortcut_ref(f)});
        }
        return out;
    }

private:
    struct Node {
        const Frame* frame;
        int parent, depth;
        std::size_t kid_at = 0, kid_count = 0;
        signed char collapsed = -1;
    };
    enum class From : std::uint8_t { Parent, Now, Before };
    enum class Edge : std::uint8_t { All, Left, Right, Top, Bottom };
    enum class At : std::uint8_t { Min, Mid, Max };
    struct Pull {
        From from = From::Parent;
        Edge edge = Edge::All;
        At at = At::Min;
        int node = 0;
        float off = 0.0f;
    };
    struct Step {
        int node = 0;
        std::size_t pull_at = 0, pull_count = 0;
        float w = 0.0f, h = 0.0f;
        bool l = false, r = false, t = false, b = false, has_w = false, has_h = false, collapsed = false;
    };
    using FirstByName = std::unordered_map<std::string, int>;
    struct Siblings {
        FirstByName first;
        FirstByName solved;
        struct Loose {
            int node = 0;
            std::string name;
            bool several = false;
        };
        std::unordered_map<std::string, Loose> loose;
    };

    int add(const Frame& f, int parent, int depth) {
        const std::size_t at = nodes_.size();
        nodes_.push_back(Node{&f, parent, depth});
        const std::size_t kid_at = kids_.size(), n = f.children.size();
        nodes_[at].kid_at = kid_at;
        nodes_[at].kid_count = n;
        kids_.resize(kid_at + n);
        for (std::size_t i = 0; i < n; ++i) kids_[kid_at + i] = add(f.children[i], int(at), depth + 1);
        return int(at);
    }

    bool collapsed(int node) {
        Node& n = nodes_[std::size_t(node)];
        if (n.collapsed < 0) n.collapsed = collapsed_now(*n.frame, &g_) ? 1 : 0;
        return n.collapsed != 0;
    }

    int child_named(int node, const std::string& name) {
        const Node& n = nodes_[std::size_t(node)];
        if (n.kid_count <= 8) {
            for (std::size_t i = 0; i < n.kid_count; ++i)
                if (n.frame->children[i].name == name) return kids_[n.kid_at + i];
            return -1;
        }
        const auto made = by_name_.try_emplace(node);
        FirstByName& names = made.first->second;
        if (made.second)
            for (std::size_t i = 0; i < n.kid_count; ++i) names.emplace(n.frame->children[i].name, kids_[n.kid_at + i]);
        const auto it = names.find(name);
        return it == names.end() ? -1 : it->second;
    }

    int walk(int self, const std::string& rel) {
        int cur = self;
        std::size_t up = 0;
        bool down = false;
        const std::vector<std::string> seg = split_path(rel);
        if (seg.empty()) return -1;
        for (const std::string& s : seg) {
            if (s == "$this") {
                if (down || up) return -1;
                cur = self;
            } else if (s == "$parent") {
                if (down || nodes_[std::size_t(cur)].parent < 0) return -1;
                ++up;
                cur = nodes_[std::size_t(cur)].parent;
            } else if (!s.empty() && s[0] == '$') {
                return -1;
            } else {
                cur = child_named(cur, s);
                if (cur < 0) return -1;
                down = true;
            }
        }
        return cur == self ? -1 : cur;
    }

    void aim(Pull& p, int self, const std::string& rel, const std::string* pos, bool horiz, const Siblings* sib) {
        const Node& me = nodes_[std::size_t(self)];
        if (const int d = ancestor_depth(rel)) {
            if (me.parent < 0) return;
            int at = me.parent;
            for (int i = 1; i < d && nodes_[std::size_t(at)].parent >= 0; ++i) at = nodes_[std::size_t(at)].parent;
            p.from = From::Now;
            p.node = at;
            return;
        }
        const std::string name = sibling_ref_name(rel);
        if (!name.empty()) {
            if (sib) {
                const auto it = sib->solved.find(name);
                if (it != sib->solved.end()) {
                    p.from = From::Now;
                    p.node = it->second;
                    return;
                }
            }
            if (!layout_names_old()) {
                if (sib) {
                    const auto it = sib->loose.find(lower_name(name));
                    if (it != sib->loose.end()) {
                        ambiguous_ = ambiguous_ || it->second.several;
                        p.from = From::Now;
                        p.node = it->second.node;
                        return;
                    }
                }
                for (std::size_t i = 0; i < me.kid_count; ++i)
                    if (names_equal(me.frame->children[i].name, name)) {
                        p.from = From::Before;
                        p.node = kids_[me.kid_at + i];
                        return;
                    }
            }
            if (layout_parse_old() || !sib || !pos) return;
            const auto it = sib->first.find(name);
            if (it == sib->first.end() || edge_points_back(*nodes_[std::size_t(it->second)].frame, me.frame->name, *pos, horiz)) return;
            p.from = From::Before;
            p.node = it->second;
            return;
        }
        const int target = walk(self, rel);
        if (target < 0) return;
        p.from = me.parent >= 0 && target <= me.parent ? From::Now : From::Before;
        p.node = target;
    }

    void plan(int node, const Siblings* sib) {
        const Frame& f = *nodes_[std::size_t(node)].frame;
        Step s;
        s.node = node;
        s.pull_at = pulls_.size();
        bool preserve = false, preserve_known = false;
        for (const XmlNode& p : f.props) {
            if (p.name == "Width") {
                s.w = attr_f(p, "val", 0);
                s.has_w = s.w > 0 || explicit_zero(p);
            } else if (p.name == "Height") {
                s.h = attr_f(p, "val", 0);
                s.has_h = s.h > 0 || explicit_zero(p);
            } else if (p.name == "Anchor") {
                const std::string side = p.attr_or("side", "");
                const std::string rel = normalise_rel(p.attr_or("relative", ""));
                Pull pull;
                if (side.empty()) {
                    if (rel.empty() || rel == "$parent" || rel == "$this") continue;
                    pull.off = attr_f(p, "offset", 0);
                    aim(pull, node, rel, nullptr, true, sib);
                    s.l = s.r = s.t = s.b = true;
                    pulls_.push_back(pull);
                    continue;
                }
                if (!preserve_known) {
                    preserve_known = true;
                    static const bool kPreserveOld = std::getenv("OMC_PRESERVE_ANCHOR_OFFSET_OLD") != nullptr;
                    if (!kPreserveOld)
                        if (const XmlNode* pa = f.prop("PreserveAnchorOffset")) {
                            const std::string v = pa->attr_or("val", "");
                            preserve = v == "true" || v == "True" || v == "1";
                        }
                }
                bool dropped = false;
                if (!preserve && sib) {
                    const std::string name = sibling_ref_name(rel);
                    if (!name.empty()) {
                        const auto it = sib->first.find(name);
                        dropped = it != sib->first.end() && collapsed(it->second);
                    }
                }
                pull.off = dropped ? 0.0f : attr_f(p, "offset", 0);
                const bool horiz = side == "Left" || side == "Right";
                const std::string pos = p.attr_or("pos", "Min");
                pull.at = pos == "Max" ? At::Max : pos == "Mid" ? At::Mid : At::Min;
                aim(pull, node, rel, &pos, horiz, sib);
                if (side == "Left") { pull.edge = Edge::Left; s.l = true; }
                else if (side == "Right") { pull.edge = Edge::Right; s.r = true; }
                else if (side == "Top") { pull.edge = Edge::Top; s.t = true; }
                else if (side == "Bottom") { pull.edge = Edge::Bottom; s.b = true; }
                else continue;
                pulls_.push_back(pull);
            }
        }
        measure(f, s);
        s.collapsed = collapsed(node);
        s.pull_count = pulls_.size() - s.pull_at;
        steps_.push_back(s);
    }

    void measure(const Frame& f, Step& s) const {
        const bool wide = s.l && s.r, tall = s.t && s.b, styled = bool(opts_.style_height);
        const XmlNode* sp = f.prop("Style");
        if ((!s.has_w && !wide) || (!s.has_h && !tall)) {
            const std::string label = measurable_text(f, &opts_.text);
            if (!label.empty()) {
                const std::string style = sp ? sp->attr_or("val", "") : std::string();
                const bool real = bool(opts_.text_width);
                if (!s.has_w && !wide) {
                    s.w = real ? opts_.text_width(label, style) : float(measure_text(label, 1));
                    s.has_w = s.w > 0;
                }
                if (!s.has_h && !tall) {
                    const int sh = (real || !layout_line_old()) && styled ? opts_.style_height(style) : 0;
                    s.h = sh > 0 ? float(sh) : float(kFontH);
                    s.has_h = s.h > 0;
                }
            }
        }
        if (!s.has_h && !tall && styled && sp) {
            const int sh = opts_.style_height(sp->attr_or("val", ""));
            if (sh > 0) {
                s.h = float(sh);
                s.has_h = true;
            }
        }
    }

    std::vector<std::size_t> kid_order(const std::vector<Frame>& children) const {
        const std::size_t n = children.size();
        std::unordered_map<std::string, std::size_t> index;
        const auto key = [](const std::string& v) { return layout_names_old() ? v : lower_name(v); };
        for (std::size_t i = 0; i < n; ++i)
            if (!children[i].name.empty()) index[key(children[i].name)] = i;
        std::vector<int> waits(n, 0);
        std::vector<std::vector<std::size_t>> after(n);
        for (std::size_t i = 0; i < n; ++i)
            for (const XmlNode& p : children[i].props) {
                if (p.name != "Anchor") continue;
                const std::string rel = normalise_rel(p.attr_or("relative", ""));
                if (ancestor_depth(rel)) continue;
                const std::string name = sibling_ref_name(rel);
                if (name.empty()) continue;
                const auto it = index.find(key(name));
                if (it == index.end() || it->second == i) continue;
                after[it->second].push_back(i);
                ++waits[i];
            }
        std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<std::size_t>> free;
        for (std::size_t i = 0; i < n; ++i)
            if (!waits[i]) free.push(i);
        std::vector<std::size_t> order;
        order.reserve(n);
        std::vector<bool> placed(n, false);
        while (!free.empty()) {
            const std::size_t pick = free.top();
            free.pop();
            placed[pick] = true;
            order.push_back(pick);
            for (const std::size_t d : after[pick])
                if (--waits[d] == 0) free.push(d);
        }
        for (std::size_t i = 0; i < n; ++i)
            if (!placed[i]) order.push_back(i);
        return order;
    }

    void plan_kids(int node) {
        const std::vector<Frame>& children = nodes_[std::size_t(node)].frame->children;
        const std::size_t kid_at = nodes_[std::size_t(node)].kid_at;
        Siblings sib;
        for (std::size_t i = 0; i < children.size(); ++i) sib.first.emplace(children[i].name, kids_[kid_at + i]);
        for (const std::size_t i : kid_order(children)) {
            const int kid = kids_[kid_at + i];
            plan(kid, &sib);
            const std::string& name = children[i].name;
            if (name.empty()) continue;
            sib.solved[name] = kid;
            if (layout_names_old()) continue;
            const auto made = sib.loose.try_emplace(lower_name(name));
            Siblings::Loose& l = made.first->second;
            if (made.second) l.name = name;
            else if (l.name != name) l.several = true;
            l.node = kid;
        }
    }

    Rect place(const Step& s, const std::vector<Rect>& cur, const std::vector<Rect>& prev) const {
        const int up = nodes_[std::size_t(s.node)].parent;
        const Rect parent = up < 0 ? canvas_ : cur[std::size_t(up)];
        float L = parent.x, R = parent.x + parent.w;
        float T = parent.y, B = parent.y + parent.h;
        for (std::size_t i = s.pull_at; i < s.pull_at + s.pull_count; ++i) {
            const Pull& p = pulls_[i];
            const Rect& base = p.from == From::Now ? cur[std::size_t(p.node)] : p.from == From::Before && !prev.empty() ? prev[std::size_t(p.node)] : parent;
            if (p.edge == Edge::All) {
                L = base.x + p.off;
                R = base.x + base.w - p.off;
                T = base.y + p.off;
                B = base.y + base.h - p.off;
                continue;
            }
            const bool horiz = p.edge == Edge::Left || p.edge == Edge::Right;
            const float lo = horiz ? base.x : base.y, span = horiz ? base.w : base.h;
            const float at = p.at == At::Max ? lo + span : p.at == At::Mid ? lo + span * 0.5f : lo;
            (p.edge == Edge::Left ? L : p.edge == Edge::Right ? R : p.edge == Edge::Top ? T : B) = at + p.off;
        }
        const float W = s.w, H = s.h;
        Rect r;
        if (s.l && s.r && s.has_w && R - L < 1.0f) { r.x = 0.5f * (L + R) - 0.5f * W; r.w = W; }
        else if (s.l && s.r) { r.x = L; r.w = R - L; }
        else if (s.l && s.has_w) { r.x = L; r.w = W; }
        else if (s.r && s.has_w) { r.x = R - W; r.w = W; }
        else if (s.has_w) { r.x = parent.x + (parent.w - W) * 0.5f; r.w = W; }
        else if (s.l) { r.x = L; r.w = parent.x + parent.w - L; }
        else if (s.r) { r.x = parent.x; r.w = R - parent.x; }
        else { r.x = parent.x; r.w = parent.w; }
        if (s.t && s.b && s.has_h && B - T < 1.0f) { r.y = 0.5f * (T + B) - 0.5f * H; r.h = H; }
        else if (s.t && s.b) { r.y = T; r.h = B - T; }
        else if (s.t && s.has_h) { r.y = T; r.h = H; }
        else if (s.b && s.has_h) { r.y = B - H; r.h = H; }
        else if (s.has_h) { r.y = parent.y + (parent.h - H) * 0.5f; r.h = H; }
        else if (s.t) { r.y = T; r.h = parent.y + parent.h - T; }
        else if (s.b) { r.y = parent.y; r.h = B - parent.y; }
        else { r.y = parent.y; r.h = parent.h; }
        return s.collapsed ? collapse_rect(r, s.l, s.r, s.t, s.b) : r;
    }

    static bool same(const std::vector<Rect>& a, const std::vector<Rect>& b) {
        for (std::size_t i = 0; i < a.size(); ++i)
            if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].w != b[i].w || a[i].h != b[i].h) return false;
        return true;
    }

    Rect canvas_;
    const SolveOptions& opts_;
    GlobalResolve g_{};
    std::vector<Node> nodes_;
    std::vector<int> kids_;
    std::vector<Step> steps_;
    std::vector<Pull> pulls_;
    std::unordered_map<int, FirstByName> by_name_;
    bool ambiguous_ = false;
};

bool solve_flat(const Frame& tree, const Rect& canvas, const SolveOptions& opts, std::vector<SolvedFrame>& out) {
    if (layout_solve_old()) return false;
    FlatSolver solver(tree, canvas, opts);
    if (!solver.prepare()) return false;
    out = solver.solve();
    return true;
}
