// Feed synthetic ELF notes to the same read-only callback as LoadPlugin.
// No firmware, process attachment or Qt runtime is used in this test.
#include "carplay_build.h"
#include <array>
#include <cassert>
#include <cstdio>

namespace {
struct Note {
    ElfW(Nhdr) header{4, build_id_bytes, NT_GNU_BUILD_ID};
    char vendor[4] = "GNU";
    std::array<unsigned char, build_id_bytes> id{};
};
int observe(Libraries &state, const char *expected, const char *path, bool mismatch = false) {
    Note note;
    for (size_t i = 0; i < note.id.size(); ++i)
        assert(std::sscanf(expected + i*2, "%2hhx", &note.id[i]) == 1);
    if (mismatch) note.id[0] ^= 1;
    ElfW(Phdr) ph{};
    ph.p_type = PT_NOTE;
    ph.p_filesz = sizeof(note);
    dl_phdr_info info{};
    info.dlpi_addr = reinterpret_cast<ElfW(Addr)>(&note);
    info.dlpi_name = path;
    info.dlpi_phdr = &ph;
    info.dlpi_phnum = 1;
    return check_build(&info, sizeof(info), &state);
}
}

int main() {
    for (const char *path : {"/host/libQtCarGUI.so.1.0.0", "/other/libQtCarGUI.so.1.0.0"}) {
        Libraries session{};
        assert(!observe(session, gui_id, path));
        assert(!observe(session, framework_id, "libQtCarUIFramework.so"));
        assert(observe(session, qtcore_id, "libQtCore.so.4"));
    }
    // The next load cannot inherit a successful result from the last session.
    Libraries reload{};
    assert(!observe(reload, framework_id, "libQtCarUIFramework.so"));
    assert(!observe(reload, qtcore_id, "libQtCore.so.4"));
    assert(!observe(reload, gui_id, "libQtCarGUI.so", true));
    assert(!reload.gui);
    assert(observe(reload, gui_id, "libQtCarGUI.so"));
}
