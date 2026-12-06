#pragma once

#include <string_view>

namespace tipe {

// Ask the local UnimeType model to verify the tentative mixed-language result.
// The original LibIME result is written only when the model agrees.
bool confirmWithUnimeType(unsigned short port, std::string_view input,
                         std::string_view candidate) noexcept;

} // namespace tipe
