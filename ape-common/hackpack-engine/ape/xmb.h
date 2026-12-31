#pragma once

#include "../../xmbl.h"
#include "ape.h"
#include "apefs.h"

namespace ape {

// Loads the Hackpack installation's XMBL files through ApeFs.
class XmbDoc : public XmblDocument {
public:
    XmbDoc() = default;
    explicit XmbDoc(std::string_view path) : m_path(path) {}
    bool Load();
    bool LoadFromBytes(Bytes data);
    const std::string& Path() const { return m_path; }

private:
    std::string m_path;
};

} // namespace ape
