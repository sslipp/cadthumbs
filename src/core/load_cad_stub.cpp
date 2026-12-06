// Used when the project is configured without OpenCascade: the mesh formats
// keep working and STEP / IGES / BREP files simply get no thumbnail.

#include "loaders.h"

namespace cadthumbs {

bool cadSupportAvailable() { return false; }

bool loadCad(Format, Bytes, Mesh&, std::string& error, double)
{
    error = "this build has no STEP/IGES support";
    return false;
}

} // namespace cadthumbs
