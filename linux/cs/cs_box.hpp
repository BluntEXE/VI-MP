// SPDX-License-Identifier: GPL-3.0-or-later
// The box a server's C# runs in on Linux: the bwrap command line that starts vimp-linux-cs, and the frames on its
// pipes (linux/nui/nui_core.hpp's format). The game side is linux/core/cs_linux.cpp, the inside is cs_helper.cpp.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cs_box {

constexpr uint8_t kCall = 1, kReply = 2, kFail = 3;

// Nothing of the player is in it: /usr, the .NET folder, the C# API and the helper itself, all read only. No network,
// no display sockets, no environment.
inline std::vector<std::string> command(const std::string &helper, const std::string &hostfxr, const std::string &dotnet,
                                        const std::string &csDir, const std::string &mustNotSee) {
    std::vector<std::string> a = {"bwrap", "--unshare-all", "--unshare-user", "--disable-userns", "--die-with-parent",
                                  "--new-session", "--clearenv", "--cap-drop", "ALL", "--ro-bind", "/usr", "/usr",
                                  "--symlink", "usr/lib", "/lib", "--symlink", "usr/lib64", "/lib64", "--symlink",
                                  "usr/bin", "/bin", "--ro-bind-try", "/etc/ld.so.cache", "/etc/ld.so.cache",
                                  "--proc", "/proc", "--dev", "/dev",
                                  "--setenv", "DOTNET_EnableDiagnostics", "0",
                                  "--setenv", "DOTNET_GCHeapHardLimit", "0x80000000"};
    for (const std::string &p : {dotnet, csDir, helper}) a.insert(a.end(), {"--ro-bind", p, p});
    // Last, or the folders above could not be made: nothing in the box can be written.
    a.insert(a.end(), {"--remount-ro", "/dev", "--remount-ro", "/", helper, hostfxr, dotnet, csDir, mustNotSee});
    return a;
}

}  // namespace cs_box
