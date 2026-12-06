#include "loaders.h"
#include "text.h"

#include "miniz.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// 3MF is a zip archive with one or more XML "model" parts. Objects are either
// meshes or lists of components that reference other objects (possibly in
// another part of the archive, which is how Bambu Studio and OrcaSlicer save
// their projects), and the build section places objects on the plate.

namespace cadthumbs {

namespace {

// Row-major 4x3 affine transform as stored in 3MF: p' = p * M.
struct Transform {
    double m[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };

    void apply(const float* in, float* out) const
    {
        const double x = in[0], y = in[1], z = in[2];
        out[0] = static_cast<float>(x * m[0] + y * m[3] + z * m[6] + m[9]);
        out[1] = static_cast<float>(x * m[1] + y * m[4] + z * m[7] + m[10]);
        out[2] = static_cast<float>(x * m[2] + y * m[5] + z * m[8] + m[11]);
    }

    // Transform that applies `inner` first and `outer` second.
    static Transform combine(const Transform& inner, const Transform& outer)
    {
        Transform r;
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 3; ++col) {
                double v = 0;
                for (int k = 0; k < 3; ++k) v += inner.m[row * 3 + k] * outer.m[k * 3 + col];
                if (row == 3) v += outer.m[9 + col];
                r.m[row * 3 + col] = v;
            }
        return r;
    }
};

struct Reference {
    std::string path; // empty: same part
    int objectId = 0;
    Transform transform;
};

struct Object {
    std::vector<float> vertices;
    std::vector<std::uint32_t> triangles;
    std::vector<Reference> components;
};

struct ModelPart {
    std::map<int, Object> objects;
    std::vector<Reference> build;
};

// --- a deliberately small XML tokenizer -----------------------------------
// 3MF model files are machine written and huge (hundreds of MB is normal), so
// this walks the buffer once and hands out views instead of building a DOM.

struct Tag {
    std::string_view name;       // without namespace prefix
    std::string_view attributes; // raw text between the name and '>'
    bool closing = false;
};

std::string_view localName(std::string_view qualified)
{
    const std::size_t colon = qualified.rfind(':');
    return colon == std::string_view::npos ? qualified : qualified.substr(colon + 1);
}

bool nextTag(const char*& p, const char* end, Tag& tag)
{
    for (;;) {
        p = static_cast<const char*>(std::memchr(p, '<', static_cast<std::size_t>(end - p)));
        if (!p) return false;
        ++p;
        if (p >= end) return false;
        if (*p == '?' || *p == '!') continue; // declaration, comment, doctype

        tag.closing = *p == '/';
        if (tag.closing) ++p;
        const char* nameStart = p;
        while (p < end && !text::isSpace(*p) && *p != '>' && *p != '/') ++p;
        tag.name = localName({ nameStart, static_cast<std::size_t>(p - nameStart) });

        const char* attrStart = p;
        // attribute values may contain '>' only when quoted; honour the quotes
        char quote = 0;
        while (p < end && (quote || *p != '>')) {
            if (quote) {
                if (*p == quote) quote = 0;
            } else if (*p == '"' || *p == '\'') {
                quote = *p;
            }
            ++p;
        }
        tag.attributes = { attrStart, static_cast<std::size_t>(p - attrStart) };
        return p < end;
    }
}

// Finds attribute `name` (compared without namespace prefix) in a tag.
bool attribute(std::string_view attributes, std::string_view name, std::string_view& value)
{
    const char* p = attributes.data();
    const char* end = p + attributes.size();
    while (p < end) {
        p = text::skipSpace(p, end);
        const char* keyStart = p;
        while (p < end && *p != '=' && !text::isSpace(*p)) ++p;
        const std::string_view key = localName({ keyStart, static_cast<std::size_t>(p - keyStart) });
        p = text::skipSpace(p, end);
        if (p >= end || *p != '=') return false;
        p = text::skipSpace(p + 1, end);
        if (p >= end || (*p != '"' && *p != '\'')) return false;
        const char quote = *p++;
        const char* valueStart = p;
        while (p < end && *p != quote) ++p;
        if (key == name) {
            value = { valueStart, static_cast<std::size_t>(p - valueStart) };
            return true;
        }
        if (p < end) ++p;
    }
    return false;
}

bool attributeFloat(std::string_view attributes, std::string_view name, float& out)
{
    std::string_view v;
    if (!attribute(attributes, name, v)) return false;
    const char* p = v.data();
    return text::parseFloat(p, p + v.size(), out);
}

bool attributeInt(std::string_view attributes, std::string_view name, long long& out)
{
    std::string_view v;
    if (!attribute(attributes, name, v)) return false;
    const char* p = v.data();
    return text::parseInt(p, p + v.size(), out);
}

Reference parseReference(std::string_view attributes)
{
    Reference ref;
    long long id = 0;
    attributeInt(attributes, "objectid", id);
    ref.objectId = static_cast<int>(id);

    std::string_view value;
    if (attribute(attributes, "path", value)) ref.path = std::string(value);
    if (attribute(attributes, "transform", value)) {
        const char* p = value.data();
        const char* end = p + value.size();
        Transform t;
        bool ok = true;
        for (double& v : t.m) ok = ok && text::parseDouble(p, end, v);
        if (ok) ref.transform = t;
    }
    return ref;
}

void parseModel(const char* p, const char* end, ModelPart& part)
{
    Tag tag;
    Object* current = nullptr;

    while (nextTag(p, end, tag)) {
        if (tag.closing) {
            if (tag.name == "object") current = nullptr;
            continue;
        }

        if (tag.name == "vertex" && current) {
            float xyz[3] = { 0, 0, 0 };
            attributeFloat(tag.attributes, "x", xyz[0]);
            attributeFloat(tag.attributes, "y", xyz[1]);
            attributeFloat(tag.attributes, "z", xyz[2]);
            current->vertices.insert(current->vertices.end(), xyz, xyz + 3);
        } else if (tag.name == "triangle" && current) {
            long long v[3] = { -1, -1, -1 };
            attributeInt(tag.attributes, "v1", v[0]);
            attributeInt(tag.attributes, "v2", v[1]);
            attributeInt(tag.attributes, "v3", v[2]);
            if (v[0] >= 0 && v[1] >= 0 && v[2] >= 0)
                for (long long i : v) current->triangles.push_back(static_cast<std::uint32_t>(i));
        } else if (tag.name == "object") {
            long long id = 0;
            attributeInt(tag.attributes, "id", id);
            current = &part.objects[static_cast<int>(id)];
        } else if (tag.name == "component" && current) {
            current->components.push_back(parseReference(tag.attributes));
        } else if (tag.name == "item") {
            part.build.push_back(parseReference(tag.attributes));
        }
    }
}

class Archive {
public:
    explicit Archive(Bytes data)
    {
        std::memset(&zip_, 0, sizeof zip_);
        open_ = mz_zip_reader_init_mem(&zip_, data.data(), data.size(), 0) != MZ_FALSE;
    }
    ~Archive()
    {
        if (open_) mz_zip_reader_end(&zip_);
    }
    bool ok() const { return open_; }

    // Returns the parsed model part at `path`, loading it on first use.
    ModelPart* part(std::string path)
    {
        while (!path.empty() && path.front() == '/') path.erase(path.begin());
        auto it = parts_.find(path);
        if (it != parts_.end()) return it->second.get();

        auto parsed = std::make_unique<ModelPart>();
        const int index = mz_zip_reader_locate_file(&zip_, path.c_str(), nullptr, 0);
        if (index >= 0) {
            std::size_t size = 0;
            void* xml = mz_zip_reader_extract_to_heap(&zip_, static_cast<mz_uint>(index), &size, 0);
            if (xml) {
                const char* p = static_cast<const char*>(xml);
                parseModel(p, p + size, *parsed);
                mz_free(xml);
            }
        }
        return (parts_[path] = std::move(parsed)).get();
    }

    // Path of the root model, taken from the package relationships.
    std::string rootModel()
    {
        std::string root = "3D/3dmodel.model";
        const int index = mz_zip_reader_locate_file(&zip_, "_rels/.rels", nullptr, 0);
        if (index < 0) return root;
        std::size_t size = 0;
        void* xml = mz_zip_reader_extract_to_heap(&zip_, static_cast<mz_uint>(index), &size, 0);
        if (!xml) return root;

        const char* p = static_cast<const char*>(xml);
        const char* end = p + size;
        Tag tag;
        while (nextTag(p, end, tag)) {
            std::string_view type, target;
            if (tag.name == "Relationship" && attribute(tag.attributes, "Type", type) &&
                type.ends_with("/3dmodel") && attribute(tag.attributes, "Target", target)) {
                root = std::string(target);
                break;
            }
        }
        mz_free(xml);
        return root;
    }

private:
    mz_zip_archive zip_;
    bool open_ = false;
    std::map<std::string, std::unique_ptr<ModelPart>> parts_;
};

constexpr std::size_t kMaxVertices = 60'000'000; // guards against component bombs

void emit(Archive& archive, const std::string& path, int objectId, const Transform& transform, Mesh& mesh, int depth)
{
    if (depth > 16) return;
    ModelPart* part = archive.part(path);
    auto it = part->objects.find(objectId);
    if (it == part->objects.end()) return;
    const Object& object = it->second;

    if (!object.triangles.empty() && mesh.vertexCount() + object.vertices.size() / 3 < kMaxVertices) {
        const auto base = static_cast<std::uint32_t>(mesh.vertexCount());
        const std::size_t count = object.vertices.size() / 3;
        mesh.positions.resize(mesh.positions.size() + count * 3);
        float* dst = mesh.positions.data() + base * 3;
        for (std::size_t i = 0; i < count; ++i) transform.apply(&object.vertices[i * 3], dst + i * 3);
        for (std::uint32_t index : object.triangles) mesh.indices.push_back(index < count ? base + index : base);
    }

    for (const Reference& component : object.components) {
        emit(archive, component.path.empty() ? path : component.path, component.objectId,
             Transform::combine(component.transform, transform), mesh, depth + 1);
    }
}

} // namespace

bool load3mf(Bytes data, Mesh& mesh, std::string& error)
{
    Archive archive(data);
    if (!archive.ok()) {
        error = "not a valid 3MF archive";
        return false;
    }

    const std::string root = archive.rootModel();
    ModelPart* model = archive.part(root);

    if (!model->build.empty()) {
        for (const Reference& item : model->build)
            emit(archive, item.path.empty() ? root : item.path, item.objectId, item.transform, mesh, 0);
    }
    if (mesh.indices.empty()) {
        // no (usable) build section: show every object where it was modelled
        for (const auto& [id, object] : model->objects) emit(archive, root, id, Transform(), mesh, 0);
    }

    if (mesh.indices.empty()) {
        error = "no geometry in 3MF file";
        return false;
    }
    return true;
}

} // namespace cadthumbs
