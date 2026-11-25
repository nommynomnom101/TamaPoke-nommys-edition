#pragma once
#include "save_authority.h"

// Read-only legacy projection. ID 0 in a validated non-egg projection
// means the old save legitimately lacks an ID. Only the staged plan assigns it.
enum class LegacyProjection : uint8_t { Current, BeforeRecovery };
SaveAuthorityStatus readLegacySave(SaveState &out, const char *&key,
                                   LegacyIvSource *ivSource = nullptr,
                                   LegacyProjection projection = LegacyProjection::Current);
