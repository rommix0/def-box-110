#pragma once
#include <string_view>

namespace defbox {

// The netlists in src/engine/circuits/, compiled in. name is the file stem ("sources"); "" if unknown.
std::string_view circuitText(std::string_view name);

} // namespace defbox
