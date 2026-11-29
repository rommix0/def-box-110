#include "Presets.h"

namespace defbox {

// Placeholder: 16 empty patterns until the presets are written.
const Pattern& presetPattern(int i)
{
    static const std::array<Pattern, 16> table{};
    return table[(size_t)(i & 15)];
}

} // namespace defbox
