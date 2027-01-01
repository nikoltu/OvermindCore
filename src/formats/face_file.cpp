#include "omc/formats/face_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace omc::formats {

namespace {

constexpr float kFileScale = 0.01f;
constexpr std::uint32_t kSum = 0, kProduct = 1;

struct ClassEntry {
    int words_before, words_after;
};
constexpr ClassEntry kClassEntries[] = {{0, 0}, {0, 1}, {1, 0}};

class Reader {
public:
    explicit Reader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}

    std::size_t at = 0;
    const char* part = "header";

    [[noreturn]] void fail(const std::string& what) const { throw std::runtime_error(what + " in the " + part + " at byte " + std::to_string(at)); }
    std::uint32_t word() {
        if (left() < 4) fail("the file ends");
        const std::uint8_t* p = &bytes_[at];
        at += 4;
        return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24;
    }
    float real() {
        const std::uint32_t bits = word();
        float v;
        std::memcpy(&v, &bits, 4);
        if (!std::isfinite(v)) fail("not a number");
        return v;
    }
    std::size_t count(const char* what, std::size_t least_bytes_each) {
        const std::uint32_t n = word();
        if (n > left() / least_bytes_each) fail("the count of " + std::string(what) + " (" + std::to_string(n) + ") is larger than the file");
        return n;
    }
    std::string text() {
        const std::size_t n = count("letters", 1);
        std::string s(reinterpret_cast<const char*>(bytes_.data()) + at, n);
        for (const char c : s)
            if (static_cast<unsigned char>(c) < 0x20) fail("not a text");
        at += n;
        return s;
    }
    void skip(std::size_t words) {
        for (; words > 0; --words) word();
    }

private:
    std::size_t left() const { return bytes_.size() - at; }
    const std::vector<std::uint8_t>& bytes_;
};

void read_vector(Reader& r, float scale, float out[3]) {
    const float x = r.real(), y = r.real(), z = r.real();
    out[0] = x * scale;
    out[1] = z * scale;
    out[2] = y * scale;
}

void read_turn(Reader& r, float out[4]) {
    const float w = r.real(), x = r.real(), y = r.real(), z = r.real();
    out[0] = -x;
    out[1] = -z;
    out[2] = -y;
    out[3] = w;
}

struct Body {
    Reader& r;
    std::vector<std::string> names;

    const std::string& name(const char* what) {
        const std::uint32_t id = r.word();
        if (id >= names.size()) r.fail("the name of a " + std::string(what) + " (" + std::to_string(id) + " of " + std::to_string(names.size()) + ") is unknown");
        return names[id];
    }

    FaceBone bone() {
        FaceBone b;
        b.name = name("bone");
        read_vector(r, kFileScale, b.rest.move);
        read_turn(r, b.rest.turn);
        read_vector(r, 1.0f, b.rest.size);
        r.skip(4 + 2);
        b.changes.resize(r.count("poses", 48));
        for (FaceChange& c : b.changes) {
            c.node = int(r.word());
            r.skip(1);
            read_vector(r, kFileScale, c.move);
            read_turn(r, c.turn);
            read_vector(r, 1.0f, c.size);
        }
        return b;
    }

    FaceNode node(std::size_t index) {
        FaceNode n;
        r.skip(1);
        n.name = name("node");
        n.least = r.real();
        r.skip(1);
        n.most = r.real();
        r.skip(1);
        const std::uint32_t operation = r.word();
        if (operation != kSum && operation != kProduct) r.fail("an unknown operation");
        n.product = operation == kProduct;
        n.inputs.resize(r.count("inputs", 20));
        for (FaceNode::Input& in : n.inputs) {
            const std::uint32_t from = r.word();
            if (from >= index) r.fail("an input behind its user");
            in.node = int(from);
            if (r.word() != 1 || r.word() != 2) r.fail("an unknown kind of input");
            in.factor = r.real();
            in.offset = r.real();
        }
        if (r.word() != 0) r.fail("a node with properties");
        return n;
    }

    FaceClip clip() {
        FaceClip c;
        c.name = name("clip");
        c.channels.resize(r.count("channels", 8));
        for (FaceChannel& ch : c.channels) {
            ch.name = name("channel");
            r.skip(1);
        }
        std::vector<FaceKey> keys(r.count("keys", 16));
        for (FaceKey& k : keys) k = {r.real(), r.real(), r.real(), r.real()};
        if (r.word() != c.channels.size()) r.fail("a different number of channels");
        std::size_t from = 0;
        for (FaceChannel& ch : c.channels) {
            const std::size_t n = r.word();
            if (n > keys.size() - from) r.fail("more keys than the clip has");
            ch.keys.assign(keys.begin() + std::ptrdiff_t(from), keys.begin() + std::ptrdiff_t(from + n));
            from += n;
        }
        if (from != keys.size()) r.fail("keys without a channel");
        c.blend_in = r.real();
        c.blend_out = r.real();
        r.skip(3);
        if (r.word() != 0xFFFFFFFFu) r.fail("a clip without its end");
        return c;
    }

    void group(std::vector<FaceClip>& out) {
        name("group");
        for (std::size_t n = r.count("clips", 40); n > 0; --n) out.push_back(clip());
    }

    FaceActor actor() {
        FaceActor a;
        r.part = "names";
        names.resize(r.count("names", 4));
        for (std::string& n : names) n = r.text();
        r.skip(2);
        r.part = "bones";
        a.bones.resize(r.count("bones", 68));
        for (FaceBone& b : a.bones) b = bone();
        r.part = "nodes";
        a.nodes.resize(r.count("nodes", 36));
        for (std::size_t n = 0; n < a.nodes.size(); ++n) a.nodes[n] = node(n);
        for (const FaceBone& b : a.bones)
            for (const FaceChange& c : b.changes)
                if (c.node < 0 || std::size_t(c.node) >= a.nodes.size()) r.fail("a pose without a node");
        r.part = "search table";
        for (std::size_t buckets = r.count("buckets", 8); buckets > 0; --buckets) {
            r.skip(1);
            for (std::size_t n = r.count("entries", 8); n > 0; --n) {
                r.text();
                r.skip(1);
            }
        }
        r.part = "clips";
        group(a.clips);
        for (std::size_t n = r.count("groups", 8); n > 0; --n) group(a.clips);
        return a;
    }
};

void skip_classes(Reader& r, const ClassEntry& entry) {
    r.part = "class table";
    for (std::size_t n = r.count("classes", 4); n > 0; --n) {
        r.skip(std::size_t(entry.words_before));
        r.text();
        r.skip(std::size_t(entry.words_after));
    }
}

}

bool read_face_actor(const std::vector<std::uint8_t>& bytes, FaceActor& out, std::string& error) {
    if (bytes.empty()) {
        error = "not found or empty";
        return false;
    }
    if (bytes.size() < 8 || std::memcmp(bytes.data(), "FACE", 4) != 0) {
        error = "not a face file";
        return false;
    }
    std::size_t farthest = 0;
    for (const ClassEntry& entry : kClassEntries) {
        Reader r(bytes);
        r.at = 8;
        try {
            skip_classes(r, entry);
            Body body{r, {}};
            out = body.actor();
            error.clear();
            return true;
        } catch (const std::runtime_error& e) {
            if (r.at >= farthest) error = e.what();
            farthest = std::max(farthest, r.at);
        }
    }
    return false;
}

}
