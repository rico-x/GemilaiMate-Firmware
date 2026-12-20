// Target descriptor of the GUITION JC3636W518C image (lib/OTA/src/DisplayImageTarget.h). The linker keeps it
// through -Wl,-u,guitionImageTarget in env:display-guition-jc3636w518c; GitHubOTA reads it back from new images.
#include <DisplayImageTarget.h>

#define GUITION_TARGET_LITERAL "GM-TARGET:guition-jc3636w518c:1"

extern "C" __attribute__((section(".rodata_custom_desc"), used)) const char guitionImageTarget[gm_ota::IMAGE_TARGET_SIZE] =
    GUITION_TARGET_LITERAL;

static constexpr bool matchesHeader() {
    constexpr char literal[] = GUITION_TARGET_LITERAL;
    if (sizeof(literal) != sizeof(gm_ota::GUITION_JC3636W518C_TARGET))
        return false;
    for (size_t i = 0; i < sizeof(literal); ++i)
        if (literal[i] != gm_ota::GUITION_JC3636W518C_TARGET[i])
            return false;
    return true;
}
static_assert(matchesHeader(), "descriptor differs from DisplayImageTarget.h");
