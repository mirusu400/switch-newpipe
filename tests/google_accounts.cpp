// Run in an empty temporary directory. No real Google credentials or network required.
#include "newpipe/google_device.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

using newpipe::GoogleDevice;

int main() {
    namespace fs = std::filesystem;
    if (fs::exists("sdmc:")) return 2;
    fs::create_directories("sdmc:/switch");
    const auto path = "sdmc:/switch/switch_newpipe_google_session.json";
    std::ofstream(path) << R"({"client_id":"test","refresh_token":"legacy"})";
    GoogleDevice a;
    a.id = "test";
    assert(a.restore() && a.refresh == "legacy");
    a.displayName = "A";
    a.channelId = "first";
    a.rememberProfile();
    GoogleDevice b;
    b.id = "test";
    b.displayName = "B";
    b.channelId = "second";
    b.refresh = "dummy";
    assert(b.save());
    int selected;
    assert(a.accounts(selected).size() == 2 && selected == 1);
    assert(a.selectAccount(0));
    GoogleDevice restored;
    restored.id = "test";
    assert(restored.restore() && restored.displayName == "A");
    b.refresh = "replacement";
    assert(b.save() && a.accounts(selected).size() == 2 && selected == 1);
    assert(!a.selectAccount(2));
    assert(a.selectAccount(-1) && !a.restore());
    assert(a.selectAccount(1) && a.restore() && a.refresh == "replacement");
    GoogleDevice other;
    other.id = "other";
    assert(!other.restore() && other.accounts(selected).empty());
    other.refresh = "separate";
    assert(other.save());
    assert(a.logout() && !a.restore() && a.accounts(selected).size() == 1);
    assert(a.selectAccount(0) && a.restore() && a.refresh == "legacy");
    assert(other.restore() && other.refresh == "separate");
    fs::rename(path, "sdmc:/switch/switch_newpipe_google_backup.json");
    assert(a.restore() && a.logout() && other.restore());
    std::ofstream(path) << "{";
    assert(!other.save());
    std::cout << "Account storage checks passed" << std::endl;
}
