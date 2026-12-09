#pragma once

#include "bytes.h"

#include <map>
#include <string>

namespace hp {

std::map<std::string, std::string> parseSfo(const Bytes& b);

}  // namespace hp
