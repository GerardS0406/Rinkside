// Native startup accelerates unattended loading. NHL_FAST_BOOT overrides it.
#pragma once

#include <string_view>

namespace nhl::fast_boot {
// At module launch: speeds the guest clock up when enabled.
void Start();
// From the first native Start press to the first post-title frontend asset.
void SetTitleLoading(bool loading);
// Pause for language selection and restore normal timing before the title.
void OnAssetOpen(std::string_view path);
}  // namespace nhl::fast_boot
