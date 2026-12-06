// STEP, IGES and BREP import through OpenCascade.
//
// B-rep files describe exact surfaces, so they have to be tessellated before
// anything can be drawn. For a thumbnail a coarse mesh is all we need, which
// keeps this reasonably quick even for assemblies.

#include "loaders.h"

// before the OpenCascade headers, which pull in a trimmed-down windows.h
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESCAFControl_Reader.hxx>
#include <IMeshTools_Parameters.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <NCollection_DataMap.hxx>
#include <NCollection_Sequence.hxx>
#include <Poly_Triangulation.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <Standard_Failure.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_ColorType.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <istream>
#include <streambuf>

namespace cadthumbs {

namespace {

// Lets OpenCascade read straight from the buffer we already have.
class MemoryBuffer : public std::streambuf {
public:
    explicit MemoryBuffer(Bytes data)
    {
        char* begin = const_cast<char*>(reinterpret_cast<const char*>(data.data()));
        setg(begin, begin, begin + data.size());
    }

protected:
    pos_type seekoff(off_type offset, std::ios_base::seekdir dir, std::ios_base::openmode) override
    {
        char* target = dir == std::ios_base::beg ? eback() + offset
                     : dir == std::ios_base::cur ? gptr() + offset
                                                 : egptr() + offset;
        if (target < eback() || target > egptr()) return pos_type(off_type(-1));
        setg(eback(), target, egptr());
        return pos_type(target - eback());
    }
    pos_type seekpos(pos_type position, std::ios_base::openmode mode) override
    {
        return seekoff(off_type(position), std::ios_base::beg, mode);
    }
};

struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    bool set = false;
};

Rgb toRgb(const Quantity_Color& color)
{
    double r, g, b;
    color.Values(r, g, b, Quantity_TOC_sRGB);
    const auto byte = [](double v) { return static_cast<std::uint8_t>(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0 + 0.5); };
    return { byte(r), byte(g), byte(b), true };
}

bool labelColor(const TDF_Label& label, Rgb& out)
{
    Quantity_Color color;
    if (XCAFDoc_ColorTool::GetColor(label, XCAFDoc_ColorSurf, color) ||
        XCAFDoc_ColorTool::GetColor(label, XCAFDoc_ColorGen, color)) {
        out = toRgb(color);
        return true;
    }
    return false;
}

constexpr std::size_t kMaxVertices = 30'000'000;

class MeshBuilder {
public:
    explicit MeshBuilder(Mesh& mesh) : mesh_(mesh) {}

    bool anyColor() const { return anyColor_; }

    // Appends the triangulation of one face. `placement` positions the shape
    // the face belongs to; the face's own location is added on top.
    void addFace(const TopoDS_Face& face, const TopLoc_Location& placement, const Rgb& color)
    {
        TopLoc_Location local;
        const Handle(Poly_Triangulation) triangulation = BRep_Tool::Triangulation(face, local);
        if (triangulation.IsNull() || triangulation->NbTriangles() == 0) return;
        if (mesh_.vertexCount() + triangulation->NbNodes() > kMaxVertices) return;

        const gp_Trsf transform = (placement * local).Transformation();
        const auto base = static_cast<std::uint32_t>(mesh_.vertexCount());

        for (int i = 1; i <= triangulation->NbNodes(); ++i) {
            const gp_Pnt p = triangulation->Node(i).Transformed(transform);
            mesh_.positions.push_back(static_cast<float>(p.X()));
            mesh_.positions.push_back(static_cast<float>(p.Y()));
            mesh_.positions.push_back(static_cast<float>(p.Z()));
            colors_.push_back(color.r);
            colors_.push_back(color.g);
            colors_.push_back(color.b);
            isSet_.push_back(color.set);
        }
        anyColor_ = anyColor_ || color.set;

        // keep the outward side consistent for reversed faces and mirrored parts
        const bool reversed = (face.Orientation() == TopAbs_REVERSED) != (transform.IsNegative());
        for (int i = 1; i <= triangulation->NbTriangles(); ++i) {
            int a, b, c;
            triangulation->Triangle(i).Get(a, b, c);
            if (reversed) std::swap(b, c);
            mesh_.indices.push_back(base + static_cast<std::uint32_t>(a - 1));
            mesh_.indices.push_back(base + static_cast<std::uint32_t>(b - 1));
            mesh_.indices.push_back(base + static_cast<std::uint32_t>(c - 1));
        }
    }

    void addShape(const TopoDS_Shape& shape, const TopLoc_Location& placement, const Rgb& color)
    {
        for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next())
            addFace(TopoDS::Face(faces.Current()), placement, color);
    }

    // Call once at the end. Faces without a colour of their own get
    // `fallback`; if nothing in the file was coloured the mesh stays plain
    // and the renderer uses the colour from the settings.
    void finish(Rgb fallback)
    {
        if (!anyColor_) return;
        for (std::size_t i = 0; i < isSet_.size(); ++i) {
            if (isSet_[i]) continue;
            colors_[i * 3] = fallback.r;
            colors_[i * 3 + 1] = fallback.g;
            colors_[i * 3 + 2] = fallback.b;
        }
        mesh_.colors = std::move(colors_);
    }

private:
    Mesh& mesh_;
    std::vector<std::uint8_t> colors_;
    std::vector<bool> isSet_;
    bool anyColor_ = false;
};

void quietMessages()
{
    // OpenCascade reports translation progress on stdout by default
    Message::DefaultMessenger()->ChangePrinters().Clear();
}

double diagonalOf(const TopoDS_Shape& shape)
{
    Bnd_Box box;
    BRepBndLib::Add(shape, box, false);
    if (box.IsVoid()) return 0;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    return std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0));
}

void tessellate(const TopoDS_Shape& shape, double relativeDeflection)
{
    const double diagonal = diagonalOf(shape);
    if (!(diagonal > 0)) return;

    IMeshTools_Parameters parameters;
    parameters.Deflection = diagonal * relativeDeflection;
    parameters.Angle = 0.35; // radians, about 20 degrees
    parameters.Relative = false;
    // Single threaded on purpose. The worker pool OpenCascade would spin up
    // outlives the call, and threads still parked inside a DLL that COM is
    // free to unload are a crash waiting to happen.
    parameters.InParallel = false;
    BRepMesh_IncrementalMesh mesher(shape, parameters);
}

// Walks the product structure of an XCAF document. Colours can sit on a part,
// on one particular placement of it, or on individual faces; the nearest one
// wins and anything without a colour inherits from the level above.
class DocumentWalker {
public:
    explicit DocumentWalker(MeshBuilder& builder) : builder_(builder) {}

    void walk(const TDF_Label& label, const TopLoc_Location& parent, Rgb inherited, int depth)
    {
        if (depth > 64) return;

        TDF_Label prototype = label;
        Rgb color = inherited;
        Rgb found;
        if (XCAFDoc_ShapeTool::IsReference(label)) {
            XCAFDoc_ShapeTool::GetReferredShape(label, prototype);
            if (labelColor(prototype, found)) color = found;
        }
        if (labelColor(label, found)) color = found;

        const TopLoc_Location placement = parent * XCAFDoc_ShapeTool::GetLocation(label);

        if (XCAFDoc_ShapeTool::IsAssembly(prototype)) {
            NCollection_Sequence<TDF_Label> components;
            XCAFDoc_ShapeTool::GetComponents(prototype, components, false);
            for (const TDF_Label& component : components) walk(component, placement, color, depth + 1);
            return;
        }

        const TopoDS_Shape shape = XCAFDoc_ShapeTool::GetShape(prototype);
        if (shape.IsNull()) return;

        // colours attached to parts of the shape: solids and shells first,
        // then single faces on top
        NCollection_DataMap<TopoDS_Shape, Rgb, TopTools_ShapeMapHasher> faceColors;
        NCollection_Sequence<TDF_Label> subShapes;
        XCAFDoc_ShapeTool::GetSubShapes(prototype, subShapes);
        for (const bool facesPass : { false, true }) {
            for (const TDF_Label& subLabel : subShapes) {
                Rgb subColor;
                if (!labelColor(subLabel, subColor)) continue;
                const TopoDS_Shape sub = XCAFDoc_ShapeTool::GetShape(subLabel);
                if (sub.IsNull() || (sub.ShapeType() == TopAbs_FACE) != facesPass) continue;
                if (facesPass) {
                    faceColors.Bind(sub, subColor);
                } else {
                    for (TopExp_Explorer faces(sub, TopAbs_FACE); faces.More(); faces.Next())
                        faceColors.Bind(faces.Current(), subColor);
                }
            }
        }

        for (TopExp_Explorer faces(shape, TopAbs_FACE); faces.More(); faces.Next()) {
            const Rgb* own = faceColors.Seek(faces.Current());
            builder_.addFace(TopoDS::Face(faces.Current()), placement, own ? *own : color);
        }
    }

private:
    MeshBuilder& builder_;
};

#ifdef _WIN32
// The IGES reader only takes a file name, so the buffer goes through a
// temporary file. Returns an empty string on failure.
std::string writeTempFile(Bytes data)
{
    wchar_t directory[MAX_PATH], path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, directory) || !GetTempFileNameW(directory, L"cth", 0, path)) return {};

    const HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    bool ok = true;
    for (std::size_t done = 0; ok && done < data.size();) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - done, 16u << 20));
        DWORD written = 0;
        ok = WriteFile(file, data.data() + done, chunk, &written, nullptr) && written == chunk;
        done += written;
    }
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(path);
        return {};
    }

    // OpenCascade takes file names as UTF-8
    const int length = WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8.data(), length, nullptr, nullptr);
    utf8.resize(std::strlen(utf8.c_str()));
    return utf8;
}

void removeTempFile(const std::string& utf8)
{
    wchar_t path[MAX_PATH];
    if (MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, path, MAX_PATH)) DeleteFileW(path);
}
#endif

bool loadDocument(Format format, Bytes data, Mesh& mesh, std::string& error, double relativeDeflection)
{
    Handle(TDocStd_Document) document = new TDocStd_Document("BinXCAF");

    if (format == Format::Step) {
        MemoryBuffer buffer(data);
        std::istream stream(&buffer);
        STEPCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(false);
        reader.SetLayerMode(false);
        if (reader.ReadStream("model.step", stream) != IFSelect_RetDone) {
            error = "not a valid STEP file";
            return false;
        }
        if (!reader.Transfer(document)) {
            error = "could not translate the STEP file";
            return false;
        }
    } else {
#ifdef _WIN32
        const std::string path = writeTempFile(data);
        if (path.empty()) {
            error = "cannot create a temporary file";
            return false;
        }
        IGESCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(false);
        reader.SetLayerMode(false);
        const bool read = reader.ReadFile(path.c_str()) == IFSelect_RetDone;
        removeTempFile(path);
        if (!read) {
            error = "not a valid IGES file";
            return false;
        }
        if (!reader.Transfer(document)) {
            error = "could not translate the IGES file";
            return false;
        }
#else
        error = "IGES import is only implemented on Windows";
        return false;
#endif
    }

    const Handle(XCAFDoc_ShapeTool) shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    NCollection_Sequence<TDF_Label> roots;
    shapes->GetFreeShapes(roots);
    if (roots.IsEmpty()) {
        error = "the file contains no shapes";
        return false;
    }

    // Mesh everything in one go so the deflection relates to the whole
    // model; instances of the same part share their triangulation anyway.
    TopoDS_Compound all;
    BRep_Builder compound;
    compound.MakeCompound(all);
    for (const TDF_Label& root : roots) {
        const TopoDS_Shape shape = XCAFDoc_ShapeTool::GetShape(root);
        if (!shape.IsNull()) compound.Add(all, shape);
    }
    tessellate(all, relativeDeflection);

    MeshBuilder builder(mesh);
    DocumentWalker walker(builder);
    for (const TDF_Label& root : roots) walker.walk(root, TopLoc_Location(), Rgb(), 0);
    // parts of a coloured assembly that have no colour: neutral light grey
    builder.finish({ 0xB4, 0xBA, 0xC2, true });
    return true;
}

bool loadBrep(Bytes data, Mesh& mesh, std::string& error, double relativeDeflection)
{
    MemoryBuffer buffer(data);
    std::istream stream(&buffer);
    TopoDS_Shape shape;
    BRep_Builder builder;
    BRepTools::Read(shape, stream, builder);
    if (shape.IsNull()) {
        error = "not a valid BREP file";
        return false;
    }
    tessellate(shape, relativeDeflection);
    MeshBuilder(mesh).addShape(shape, TopLoc_Location(), Rgb());
    return true;
}

} // namespace

bool cadSupportAvailable() { return true; }

bool loadCad(Format format, Bytes data, Mesh& mesh, std::string& error, double relativeDeflection)
{
#ifdef _WIN32
    // OpenCascade keeps a fair amount of global state. Once it has been used
    // the module stays loaded until the process ends, rather than being torn
    // down whenever COM feels like unloading idle DLLs.
    static const bool pinned = [] {
        HMODULE self = nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                  reinterpret_cast<LPCWSTR>(&cadSupportAvailable), &self) != 0;
    }();
    (void)pinned;
#endif

    try {
        quietMessages();
        const bool ok = format == Format::Brep ? loadBrep(data, mesh, error, relativeDeflection)
                                               : loadDocument(format, data, mesh, error, relativeDeflection);
        if (!ok) return false;
        if (mesh.indices.empty()) {
            error = "the file contains no surfaces";
            return false;
        }
        return true;
    } catch (const Standard_Failure& failure) {
        const char* message = failure.what();
        error = message && *message ? message : "the CAD kernel rejected the file";
    } catch (const std::exception& e) {
        error = e.what();
    } catch (...) {
        error = "the CAD kernel failed on this file";
    }
    return false;
}

} // namespace cadthumbs
