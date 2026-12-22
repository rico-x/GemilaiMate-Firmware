// Target descriptor of the Compact Standalone image (lib/OTA/src/DisplayImageTarget.h). The linker keeps it through
// -Wl,-u,compactImageTarget in env:compact-standalone; GitHubOTA reads it back from new images.
#include <DisplayImageTarget.h>

#define COMPACT_TARGET_LITERAL "GM-TARGET:compact-standalone:1"

extern "C" __attribute__((section(".rodata_custom_desc"), used)) const char compactImageTarget[gm_ota::IMAGE_TARGET_SIZE] =
    COMPACT_TARGET_LITERAL;

static constexpr bool matchesHeader() {
    constexpr char literal[] = COMPACT_TARGET_LITERAL;
    if (sizeof(literal) != sizeof(gm_ota::COMPACT_STANDALONE_TARGET))
        return false;
    for (size_t i = 0; i < sizeof(literal); ++i)
        if (literal[i] != gm_ota::COMPACT_STANDALONE_TARGET[i])
            return false;
    return true;
}
static_assert(matchesHeader(), "descriptor differs from DisplayImageTarget.h");
