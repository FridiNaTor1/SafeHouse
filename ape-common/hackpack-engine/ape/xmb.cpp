#include "xmb.h"

#include <cstring>
#include <utility>

namespace ape {

bool XmbDoc::LoadFromBytes(Bytes data) {
    if (data.size() >= 4 && std::memcmp(data.data(), "XMLB", 4) == 0)
        Log("%s: a big-endian XMB (the install converts them to XMBL: reinstall)", m_path.c_str());
    return XmblDocument::LoadFromBytes(std::move(data));
}

bool XmbDoc::Load() {
    TraceCall("Xmb_Load");
    // Xmb_Load: the requested name's extension becomes ".xmb" (the game asks for "Scripts/Tuning.xml")
    std::string path = m_path;
    const size_t slash = path.find_last_of("/\\");
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) path.resize(dot);
    path += ".xmb";
    auto f = ApeFile_Open(path, "rb");
    if (!f) return false;
    Bytes b = f->Data();
    return LoadFromBytes(std::move(b));
}

} // namespace ape
